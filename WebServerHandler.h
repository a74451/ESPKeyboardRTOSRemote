#ifndef WEBSERVERHANDLER_H
#define WEBSERVERHANDLER_H

#include "Config.h"
#include "WebHTML.h" 
#include "WebCSS.h" 
#include "WebJS.h" 
#include "ActionEngine.h" 
#include <WiFi.h>
#include <FS.h>
#include <LittleFS.h>
#include <esp_mac.h>
#include <ESPmDNS.h>

bool serverInitialized = false; 

// Handler da página raiz (Envia o HTML estático de forma direta, livre de conflitos de %)
void handleRoot(AsyncWebServerRequest *request) {
  if (isDeviceLocked) {
    request->send(200, "text/plain", "Device Locked. Unlock physically first.");
    return;
  }
  request->send_P(200, "text/html", INDEX_HTML);
}

// Endpoint API para entregar o JSON de configuração do LittleFS
void handleGetConfig(AsyncWebServerRequest *request) {
  if (isDeviceLocked) {
    request->send(403, "text/plain", "Device Locked. Unlock physically first.");
    return;
  }
  
  if (myFS->exists(activeConfigPath)) {
    request->send(*myFS, activeConfigPath, "application/json");
  } else {
    request->send(200, "application/json", "{}");
  }
}

// Endpoint de Depuração (Entrega os parâmetros físicos para o JavaScript ler ao carregar)
void handleDebug(AsyncWebServerRequest *request) {
  String json = "{";
  json += "\"status\":\"OK\",";
  json += "\"free_heap\":" + String(ESP.getFreeHeap()) + ",";
  json += "\"storage_mounted\":true,";
  json += "\"storage_type\":\"" + String(sdCardMounted ? "SD_CARD" : "LITTLEFS") + "\",";
  
  if (myFS->exists(activeConfigPath)) {
    File f = myFS->open(activeConfigPath, "r");
    json += "\"config_size\":" + String(f.size()) + ",";
    f.close();
  } else {
    json += "\"config_size\":-1,";
  }
  
  json += "\"is_locked\":" + String(isDeviceLocked ? "true" : "false") + ",";
  
  // --- Adiciona os valores do NVS para carga dinâmica na Web ---
  json += "\"typing_delay\":" + String(globalTypingDelay) + ",";
  json += "\"rotation\":" + String(rotationSetting) + ",";
  
  json += "\"active_ssid\":\"" + activeSSID + "\"";
  json += "}";
  
  request->send(200, "application/json", json);
}

// --- NOVA ROTA: SALVAMENTO EM TEMPO REAL EM BACKGROUND (Sem Reboot) ---
void handleSetSys(AsyncWebServerRequest *request) {
  if (isDeviceLocked) {
    request->send(403, "text/plain", "Locked");
    return;
  }
  
  bool hasChanges = false;
  
  if (request->hasParam("delay")) {
    int val = request->getParam("delay")->value().toInt();
    if (val >= 1 && val <= 50 && val != globalTypingDelay) {
      globalTypingDelay = val;
      hasChanges = true;
    }
  }
  
  if (request->hasParam("rotation")) {
    int val = request->getParam("rotation")->value().toInt();
    if (val >= 0 && val <= 3 && val != rotationSetting) {
      rotationSetting = val;
      tft.setRotation(rotationSetting); // Aplica a nova rotação no hardware
      hasChanges = true;
    }
  }
  
  if (hasChanges) {
    preferences.begin("system", false);
    preferences.putInt("typing_delay", globalTypingDelay);
    preferences.putInt("rotation", rotationSetting);
    preferences.end();
    
    // Atualiza os textos do menu com o spiMutex (a tela le esses textos ao mesmo tempo)
    if (xSemaphoreTake(spiMutex, portMAX_DELAY) == pdTRUE) {
      updateRadioMenuTexts();
      xSemaphoreGive(spiMutex);
    }

    // --- EVITA SOBREPOSIÇÃO: Limpa a tela física e força o redesenho ---
    if (xSemaphoreTake(spiMutex, portMAX_DELAY) == pdTRUE) {
      tft.fillScreen(ST77XX_BLACK); // Limpa o buffer de pixels antigo
      xSemaphoreGive(spiMutex);
    }
    
    resetScroll(); // Reseta o scroll lateral
    
    // Redesenha a tela ativa de forma limpa na nova orientação
    if (isDeviceLocked) {
      renderLockScreen();
    } else {
      renderDisplay();
    }
    
    Serial.println("[SYSTEM] Web background live update committed and screen clean-redrawn.");
  }
  
  request->send(200, "text/plain", "OK");
}

// Handler para digitação direta em tempo real (Protegido contra Watchdog e concorrência)
void handleType(AsyncWebServerRequest *request) {
  if (isDeviceLocked) {
    request->send(403, "text/plain", "Device Locked. Unlock physically first.");
    return;
  }
  
  // Tudo vai para a fila do teclado (a tarefa da rede nunca digita nem espera)
  if (request->hasParam("c")) {
    String character = request->getParam("c")->value();
    int n = request->hasParam("n") ? request->getParam("n")->value().toInt() : 1;
    if (n < 1) n = 1;
    if (n > 200) n = 200;
    bool ok = true;
    if (character == "BACKSPACE") {
      for (int i = 0; i < n && ok; i++) ok = queueKey("KEY_BACKSPACE");
    } else if (character == "ENTER") {
      ok = queueKey("KEY_RETURN");
    } else {
      ok = queueText(character); // texto literal, no layout escolhido
    }
    request->send(ok ? 200 : 503, "text/plain", ok ? "OK" : "Busy");
  } 
  else if (request->hasParam("block", true)) {
    // Bloco de texto: digitado como TEXTO (sem interpretar KEY_, '+', H: etc.)
    String block = request->getParam("block", true)->value();
    bool ok = queueText(block);
    request->send(ok ? 200 : 503, "text/plain", ok ? "Queued" : "Busy");
  } 
  else {
    request->send(400, "text/plain", "Invalid Request");
  }
}

// Handler para execução de atalhos web
void handleExecuteShortcut(AsyncWebServerRequest *request) {
  if (isDeviceLocked) {
    request->send(403, "text/plain", "Device Locked. Unlock physically first.");
    return;
  }
  if (request->hasParam("id")) {
    int id = request->getParam("id")->value().toInt();
    String content;
    bool found = false;
    // O menu so muda com o spiMutex na mao (loadConfiguration): le uma copia protegida
    if (xSemaphoreTake(spiMutex, pdMS_TO_TICKS(500)) == pdTRUE) {
      if (id >= 0 && id < (int)menuDatabase.size() && !menuDatabase[id].isFolder) {
        content = menuDatabase[id].content;
        found = true;
      }
      xSemaphoreGive(spiMutex);
    }
    if (found) {
      executeAction(content);
      request->send(200, "text/plain", "OK");
      return;
    }
    request->send(400, "text/plain", "Invalid ID");
  } else {
    request->send(400, "text/plain", "Missing ID");
  }
}

// Handler de salvamento do JSON de macros
void handleSave(AsyncWebServerRequest *request) {
  if (isDeviceLocked) {
    request->send(403, "text/plain", "Device Locked. Unlock physically first.");
    return;
  }
  
  if (request->hasParam("jsonData", true)) {
    String jsonData = request->getParam("jsonData", true)->value();
    bool writeSuccess = false;
    
    if (xSemaphoreTake(spiMutex, portMAX_DELAY) == pdTRUE) {
      File file = myFS->open(activeConfigPath, "w");
      if (file) {
        file.print(jsonData);
        file.close();
        writeSuccess = true;
      }
      xSemaphoreGive(spiMutex);
    }
    
    if (writeSuccess) {
      // O menu e recarregado pela tarefa do botao (a mesma que navega nele). Antes isto
      // rodava aqui e travava: renderDisplay() pegava o spiMutex que ja estava na mao.
      configReloadRequested = true;
      xSemaphoreGive(buttonSemaphore);
      
      String redirectHtml = "<!DOCTYPE html><html><head><meta charset='utf-8'>";
      redirectHtml += "<meta name='viewport' content='width=device-width, initial-scale=1'>";
      redirectHtml += "<title>Updating Settings...</title>";
      redirectHtml += "<style>";
      redirectHtml += "body{background:#0f172a;color:#f8fafc;font-family:-apple-system,BlinkMacSystemFont,sans-serif;text-align:center;padding:50px 20px;margin:0;}";
      redirectHtml += ".card{max-width:400px;margin:10px auto;background:#1e293b;border:1px solid #334155;padding:30px;border-radius:12px;box-shadow:0 4px 10px rgba(0,0,0,0.3);}";
      redirectHtml += "h2{color:#10b981;margin-top:0;}";
      redirectHtml += "p{color:#94a3b8;font-size:14px;line-height:1.5;}";
      redirectHtml += ".spinner{border:4px solid #334155;border-top:4px solid #10b981;border-radius:50%;width:36px;height:36px;animation:spin 1s linear infinite;margin:25px auto 0 auto;}";
      redirectHtml += "@keyframes spin{0%{transform:rotate(0deg);}100%{transform:rotate(360deg);}}";
      redirectHtml += "</style>";
      redirectHtml += "<meta http-equiv='refresh' content='1.5; url=http://" + request->host() + "/'>";
      redirectHtml += "</head><body>";
      redirectHtml += "<div class='card'>";
      redirectHtml += "<h2>Settings Updated!</h2>";
      redirectHtml += "<p>The new shortcuts have been loaded. Reloading panel in 1.5 seconds...</p>";
      redirectHtml += "<div class='spinner'></div>";
      redirectHtml += "</div>";
      redirectHtml += "</body></html>";
      
      request->send(200, "text/html", redirectHtml);
      return;
    }
  }
  request->send(500, "text/plain", "Error: Failed to write configuration file.");
}

// Senha do WiFi deste aparelho: sorteada uma vez e guardada na NVS. Letras minusculas
// e numeros sem os parecidos (0/o, 1/l/i), para digitar facil no celular.
bool wifiApOk = false;  // a rede do aparelho subiu de verdade (conferido em setupWiFiAndServer)

void loadOrCreateWifiPassword() {
  preferences.begin("system", false);
  wifiPassword = preferences.getString("wifi_pass", "");
  if (wifiPassword.length() < 8) {
    static const char alphabet[] = "abcdefghjkmnpqrstuvwxyz23456789";
    wifiPassword = "";
    for (int i = 0; i < 8; i++) wifiPassword += alphabet[esp_random() % (sizeof(alphabet) - 1)];
    preferences.putString("wifi_pass", wifiPassword);
  }
  preferences.end();
}

void setupWiFiAndServer() {
  uint8_t mac[6];
  esp_read_mac(mac, ESP_MAC_WIFI_STA); 
  
  char suffix[5];
  sprintf(suffix, "%02X%02X", mac[4], mac[5]);
  activeSSID = String(WIFI_SSID_PREFIX) + "_" + String(suffix);

  // Sobe a rede e confere; se nao subiu, desliga o WiFi e tenta mais uma vez
  wifiApOk = WiFi.softAP(activeSSID.c_str(), wifiPassword.c_str());
  if (!wifiApOk) {
    Serial.println("[WiFi] AP did not start, trying again...");
    WiFi.mode(WIFI_OFF);
    delay(300);
    wifiApOk = WiFi.softAP(activeSSID.c_str(), wifiPassword.c_str());
  }
  if (wifiApOk) Serial.printf("[WiFi] AP on the air: %s (channel %d)\n", activeSSID.c_str(), WiFi.channel());
  else Serial.println("[WiFi] ERROR: AP did not start (phones will not find the network)");
  WiFi.setSleep(false);
  dnsServer.start(53, "*", WiFi.softAPIP());

  if (!serverInitialized) {
    server.on("/", HTTP_GET, handleRoot);
    server.on("/get-config", HTTP_GET, handleGetConfig); 
    server.on("/debug", HTTP_GET, handleDebug);           
    server.on("/set-sys", HTTP_GET, handleSetSys); 
    server.on("/type", HTTP_ANY, handleType);
    server.on("/execute", HTTP_GET, handleExecuteShortcut); 
    server.on("/save", HTTP_POST, handleSave);

    server.on("/style.css", HTTP_GET, [](AsyncWebServerRequest *request){
      request->send_P(200, "text/css", STYLE_CSS);
    });

    server.on("/script.js", HTTP_GET, [](AsyncWebServerRequest *request){
      request->send_P(200, "application/javascript", SCRIPT_JS);
    });
    
    server.on("/favicon.ico", HTTP_GET, [](AsyncWebServerRequest *request) {
      request->send(204);
    });

    server.onNotFound([](AsyncWebServerRequest *request) {
      request->redirect("http://" PORTAL_IP_STR "/");
    });
    
    server.begin();
    serverInitialized = true;

    // --- INICIALIZAÇÃO DO RESPONDER mDNS ---
    if (MDNS.begin(MDNS_HOSTNAME)) {
      MDNS.addService("http", "tcp", 80); // Registra o serviço HTTP na porta 80
      Serial.println("[mDNS] Responder started successfully. Domain: http://" + String(MDNS_HOSTNAME) + ".local");
    } else {
      Serial.println("[mDNS] Error setting up responder.");
    }
  }
}

#endif
