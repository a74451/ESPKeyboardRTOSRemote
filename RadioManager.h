#ifndef RADIOMANAGER_H
#define RADIOMANAGER_H

#include "Config.h"
#include <WiFi.h>
#include <BLEDevice.h>
#include <esp_now.h>
#include <esp_wifi.h>

// Definição das variáveis de rádio padrão
bool wifiEnabled = true;
bool bleEnabled = false;
bool bleInitialized = false; 
bool saveFolderEnabled = true;
bool bootDiagEnabled = false; 

// --- Variáveis Físicas do Link Remoto ---
int remoteLinkMode = LINK_MODE_OFF;
uint8_t broadcastAddress[6] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF}; // Endereço de transmissão geral
unsigned long pendingRebootTime = 0; 
bool clipboardMode = false; // Persistido na NVS como "clip_mode"

extern void setupBLE();
extern void setupWiFiAndServer();
extern BLEServer *pServer;
extern bool deviceConnected;

bool pinEnabled = false;
int bypassMode = BYPASS_DISABLED;
String storedPin = "1234";        // PIN padrão de fábrica
bool isDeviceLocked = false;  
int globalTypingDelay = 5; // Fallback padrão de 5ms

void setWiFiState(bool enable);
void setBLEState(bool enable);

// --- FUNÇÃO RECEPTORA ESP-NOW (Roda no Dongle alvo plugged no PC) ---
void OnDataRecv(const esp_now_recv_info_t * recv_info, const uint8_t *incomingData, int len) {
  if (remoteLinkMode != LINK_MODE_RECEIVER) return;
  // Pacotes da ponte de clipboard (comecam com 0xC1 0xB0) nao sao macros: ignora
  if (len >= 2 && incomingData[0] == 0xC1 && incomingData[1] == 0xB0) return;
  
  char message[len + 1];
  memcpy(message, incomingData, len);
  message[len] = '\0'; 

  String receivedPayload = String(message);
  Serial.print("[ESP-NOW] Received Remote Macro: ");
  Serial.println(receivedPayload);

  // Bloqueado por PIN: nao executa nada vindo do ar
  if (isDeviceLocked) return;

  // Este callback roda na tarefa do Wi-Fi: so entrega o pedido para a fila do teclado
  // (a tela "REMOTE TRIGGERED" e a digitacao acontecem na hidTask).
  if (receivedPayload.length() > 0) {
    queueRemoteMacro(receivedPayload);
  }
}

// --- INICIALIZAÇÃO DA PILHA DE RÁDIO ESP-NOW ---
void setupESPNowLink() {
  WiFi.mode(WIFI_STA); // Configura Wi-Fi em modo estação (silencioso e leve)
  WiFi.disconnect();
  esp_wifi_set_channel(1, WIFI_SECOND_CHAN_NONE);  

  if (esp_now_init() != ESP_OK) {
    Serial.println("[ESP-NOW] Error initializing stack.");
    drawMessageScreen("ESP-NOW ERROR\nInitialization Failed", ST77XX_RED, -1, 1);
    return;
  }

  // Se formos o RECEPTOR (Dongle), registra a função para capturar os dados do ar
  if (remoteLinkMode == LINK_MODE_RECEIVER) {
    esp_now_register_recv_cb(OnDataRecv);
    Serial.println("[ESP-NOW] Receiver Callback registered.");
  }

  // Registra o peer de comunicação para permitir o envio se formos CONTROLLER
  esp_now_peer_info_t peerInfo = {};
  memcpy(peerInfo.peer_addr, broadcastAddress, 6);
  peerInfo.channel = 1;  
  peerInfo.encrypt = false; // AES-128 desativado para teste inicial aberto
  
  if (esp_now_add_peer(&peerInfo) != ESP_OK) {
    Serial.println("[ESP-NOW] Error adding Peer.");
    return;
  }
  Serial.println("[ESP-NOW] Wireless Link successfully initialized.");
}

void updateRadioMenuTexts() {
  for (size_t i = 0; i < menuDatabase.size(); i++) {
    if (menuDatabase[i].content == "SYSTEM_TOGGLE_WIFI") {
      menuDatabase[i].name = wifiEnabled ? "WiFi: [ON]" : "WiFi: [OFF]";
    } else if (menuDatabase[i].content == "SYSTEM_TOGGLE_BLE") {
      menuDatabase[i].name = bleEnabled ? "BLE: [ON]" : "BLE: [OFF]";
    } else if (menuDatabase[i].content == "SYSTEM_TOGGLE_SAVE_FOLDER") {
      menuDatabase[i].name = saveFolderEnabled ? "Save Menu: [ON]" : "Save Menu: [OFF]";
    } else if (menuDatabase[i].content == "SYSTEM_TOGGLE_BOOT_DIAG") {
      menuDatabase[i].name = bootDiagEnabled ? "Diagnostics: [ON]" : "Diagnostics: [OFF]";
    } else if (menuDatabase[i].content == "SYSTEM_TOGGLE_PIN") {
      menuDatabase[i].name = pinEnabled ? "PIN Prot: [ON]" : "PIN Prot: [OFF]";
    } else if (menuDatabase[i].content == "SYSTEM_TOGGLE_BYPASS") {
      String bypassLabel = "Bypass: ";
      if (bypassMode == BYPASS_DISABLED) bypassLabel += "[OFF]";
      else if (bypassMode == BYPASS_GRACE) bypassLabel += "[GRACE]";
      else if (bypassMode == BYPASS_BLE) bypassLabel += "[BLE]";
      else if (bypassMode == BYPASS_USB) bypassLabel += "[USB]";
      menuDatabase[i].name = bypassLabel;
    } else if (menuDatabase[i].content == "SYSTEM_TOGGLE_TYPING_DELAY") {
      menuDatabase[i].name = "Type Speed: [" + String(globalTypingDelay) + "ms]";
    } else if (menuDatabase[i].content == "SYSTEM_TOGGLE_LINK") {
      String linkLabel = "Link: ";
      if (remoteLinkMode == LINK_MODE_OFF) linkLabel += "[OFF]";
      else if (remoteLinkMode == LINK_MODE_CONTROLLER) linkLabel += "[CTRL]";
      else if (remoteLinkMode == LINK_MODE_RECEIVER) linkLabel += "[RECV]";
      menuDatabase[i].name = linkLabel;
    }
  }
}

void setWiFiState(bool enable) {
  if (enable == wifiEnabled) return;
  
  if (enable) {
    bool needRestart = false;
    
    if (bleEnabled) {
      Serial.println("[RF] Desabilitando BLE antes de iniciar Wi-Fi...");
      if (bleInitialized) {
        BLEDevice::getAdvertising()->stop();
      }
      bleEnabled = false;
      preferences.begin("system", false);
      preferences.putBool("ble_on", false);
      preferences.end();
    }

    if (remoteLinkMode != LINK_MODE_OFF) {
      Serial.println("[RF] Desabilitando Remote Link antes de iniciar Wi-Fi...");
      remoteLinkMode = LINK_MODE_OFF;
      preferences.begin("system", false);
      preferences.putInt("link_mode", LINK_MODE_OFF);
      preferences.end();
      needRestart = true;
    }

    if (needRestart) {
      preferences.begin("system", false);
      preferences.putBool("wifi_on", true);
      preferences.end();
      
      // Agenda o reinício para 4 segundos de inatividade
      pendingRebootTime = millis() + 4000; 
      updateRadioMenuTexts();
      return;
    }
    
    setupWiFiAndServer();
    wifiEnabled = true;
  } else {
    Serial.println("[RF] Desabilitando Wi-Fi...");
    dnsServer.stop();
    WiFi.softAPdisconnect(true);
    WiFi.mode(WIFI_OFF);
    wifiEnabled = false;
  }

  preferences.begin("system", false);
  preferences.putBool("wifi_on", wifiEnabled);
  preferences.end();
  updateRadioMenuTexts();
}

void setBLEState(bool enable) {
  if (enable == bleEnabled) return;

  if (enable) {
    bool needRestart = false;
    
    if (wifiEnabled) {
      Serial.println("[RF] Desabilitando Wi-Fi antes de iniciar BLE...");
      dnsServer.stop();
      WiFi.softAPdisconnect(true);
      WiFi.mode(WIFI_OFF);
      wifiEnabled = false;
      preferences.begin("system", false);
      preferences.putBool("wifi_on", false);
      preferences.end();
    }

    if (remoteLinkMode != LINK_MODE_OFF) {
      Serial.println("[RF] Desabilitando Remote Link antes de iniciar BLE...");
      remoteLinkMode = LINK_MODE_OFF;
      preferences.begin("system", false);
      preferences.putInt("link_mode", LINK_MODE_OFF);
      preferences.end();
      needRestart = true;
    }

    Serial.println("[RF] Habilitando BLE...");
    if (needRestart) {
      preferences.begin("system", false);
      preferences.putBool("ble_on", true);
      preferences.end();
      
      // Agenda o reinício para 4 segundos de inatividade
      pendingRebootTime = millis() + 4000;
      updateRadioMenuTexts();
      return;
    }

    if (!bleInitialized) {
      setupBLE();
      bleInitialized = true; 
    } else {
      BLEDevice::startAdvertising();
      Serial.println("[BLE] Advertising reativado.");
    }
    bleEnabled = true;
  } else {
    Serial.println("[RF] Desabilitando BLE...");
    if (bleInitialized) {
      BLEDevice::getAdvertising()->stop();
    }
    bleEnabled = false;
  }

  preferences.begin("system", false);
  preferences.putBool("ble_on", bleEnabled);
  preferences.end();
  updateRadioMenuTexts();
}


void setSaveFolderState(bool enable) {
  if (enable == saveFolderEnabled) return;
  saveFolderEnabled = enable;
  preferences.begin("system", false);
  preferences.putBool("save_folder", saveFolderEnabled);
  
  if (!saveFolderEnabled) {
    preferences.putInt("folder_id", -1);
  }
  preferences.end();
  updateRadioMenuTexts();
}

#endif
