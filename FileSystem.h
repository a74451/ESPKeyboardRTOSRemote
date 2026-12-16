#ifndef FILESYSTEM_H
#define FILESYSTEM_H

#include "Config.h"
#include <FS.h>
#include <LittleFS.h>
#include <ArduinoJson.h>

// Caminho do arquivo de config ativo. Resolvido no boot por
// resolveActiveConfigPath(). Fallback seguro ate la.
String activeConfigPath = CONFIG_FILE_PATH;

// Calcula o hash de integridade (FNV-1a 32-bit) do arquivo de configuração atual
uint32_t calculateConfigHash() {
  uint32_t hash = 2166136261U; // FNV-1a offset basis
  
  if (xSemaphoreTake(spiMutex, portMAX_DELAY) == pdTRUE) {
    File file = myFS->open(activeConfigPath, "r");
    if (file) {
      while (file.available()) {
        hash ^= (uint8_t)file.read();
        hash *= 16777619U; // FNV-1a prime
      }
      file.close();
    }
    xSemaphoreGive(spiMutex);
  }
  return hash;
}

// Função para atualizar a lista de itens visíveis na tela de acordo com a pasta atual
void updateVisibleItems() {
  currentVisibleItems.clear();
  
  // Adiciona apenas itens que pertencem ao nível atual (parentId correspondente)
  for (const auto& item : menuDatabase) {
    if (item.parentId == currentFolderId) {
      // Na raiz, o item do link (CONTROLLER) vai na frente de tudo
      if (item.content == "SYSTEM_LINK_PAIR") currentVisibleItems.insert(currentVisibleItems.begin(), item.id);
      else currentVisibleItems.push_back(item.id);
    }
  }
  
  // Se não estiver na raiz, adiciona a opção de voltar (ID especial -2)
  if (currentFolderId != -1) {
    currentVisibleItems.push_back(-2); 
  }
  
  selectedIndex = 0; // Reseta o cursor para o primeiro item
}

// Salva as configurações de segurança atuais na memória Flash (NVS)
void saveSecuritySettings() {
  preferences.begin("system", false);
  preferences.putBool("pin_enabled", pinEnabled);
  preferences.putInt("bypass_mode", bypassMode);
  preferences.putString("stored_pin", storedPin);
  preferences.putInt("typing_delay", globalTypingDelay); 
  preferences.end();
  Serial.println("[SECURITY] Settings updated and saved to NVS.");
}
// -------------------------------------------------------------
//  PERFIS MULTI-CONFIG (Fase 1: carregar)
//  Perfis .json vivem em /profiles/ no SD. loadProfile copia o
//  escolhido para /config.json via arquivo temporario + rename,
//  e reseta o folder_id salvo. Recurso so faz sentido com SD.
// -------------------------------------------------------------

// Varre /profiles/ e devolve os nomes dos .json (sem caminho, sem extensao).
// Cria a pasta se nao existir. Ignora subpastas e nao-json.
std::vector<String> listProfiles() {
  std::vector<String> profiles;

  if (xSemaphoreTake(spiMutex, portMAX_DELAY) == pdTRUE) {
    if (!myFS->exists("/profiles")) {
      myFS->mkdir("/profiles");
    }

    File dir = myFS->open("/profiles");
    if (dir && dir.isDirectory()) {
      File entry = dir.openNextFile();
      while (entry) {
        if (!entry.isDirectory()) {
          String name = String(entry.name());
          // Alguns FS retornam caminho completo em name(); isola o basename
          int slash = name.lastIndexOf('/');
          if (slash >= 0) name = name.substring(slash + 1);

          if (name.endsWith(".json")) {
            name = name.substring(0, name.length() - 5); // remove ".json"
            profiles.push_back(name);
          }
        }
        entry.close();
        entry = dir.openNextFile();
      }
    }
    if (dir) dir.close();
    xSemaphoreGive(spiMutex);
  }

  return profiles;
}

// Copia /profiles/{name}.json -> /config.json de forma segura.
// Retorna true no sucesso. Em falha de origem/copia, o config atual
// e preservado (nada e removido). Reseta folder_id para -1 (raiz).
bool loadProfile(String name) {
  String srcPath = "/profiles/" + name + ".json";
  String tmpPath = "/config.tmp";
  bool copyOk = false;

  // Buffer estatico: loadProfile so e chamado pela navegacao fisica
  // (buttonTask), nunca concorrente, entao evita pressao de pilha.
  static uint8_t copyBuf[512];

  if (xSemaphoreTake(spiMutex, portMAX_DELAY) == pdTRUE) {
    File src = myFS->open(srcPath, "r");

    if (src && src.size() > 0) {
      size_t expected = src.size();

      if (myFS->exists(tmpPath)) myFS->remove(tmpPath); // limpa sobra antiga

      File tmp = myFS->open(tmpPath, "w");
      if (tmp) {
        size_t total = 0;
        bool writeError = false;

        while (src.available()) {
          size_t n = src.read(copyBuf, sizeof(copyBuf));
          if (n == 0) break;
          if (tmp.write(copyBuf, n) != n) { writeError = true; break; }
          total += n;
        }
        tmp.close();

        // So valida se a copia bateu byte a byte com a origem
        if (!writeError && total == expected) {
          copyOk = true;
        }
      }
    }
    if (src) src.close();

    if (copyOk) {
      // Troca (quase) atomica: remove o config antigo e renomeia o tmp.
      // Se o rename falhar apos o remove, o config some -> mas o
      // loadConfiguration recria o padrao de fabrica no proximo boot,
      // entao o pior caso e "voltei ao default", nunca device travado.
      myFS->remove(CONFIG_FILE_PATH);
      if (!myFS->rename(tmpPath, CONFIG_FILE_PATH)) {
        copyOk = false;
      }
    } else {
      if (myFS->exists(tmpPath)) myFS->remove(tmpPath); // descarta tmp parcial
    }

    xSemaphoreGive(spiMutex);
  }

  // Reseta a pasta lembrada: a arvore mudou, o id antigo nao vale mais.
  // Fora do spiMutex (NVS nao usa o barramento SPI).
  if (copyOk) {
    preferences.begin("system", false);
    preferences.putInt("folder_id", -1);
    preferences.end();
  }

  return copyOk;
}

// Mapeador recursivo para carregar a hierarquia do JSON no banco de dados de menus
void parseJsonItem(int parentId, JsonObject obj) {
  for (JsonPair p : obj) {
    int currentId = menuDatabase.size();
    
    if (p.value().is<JsonObject>()) {
      // Cria a pasta no banco
      MenuItem m;
      m.name = p.key().c_str();
      m.content = "";
      m.isFolder = true;
      m.parentId = parentId;
      m.id = currentId;
      menuDatabase.push_back(m);
      
      // Varre os filhos dessa pasta recursivamente
      parseJsonItem(currentId, p.value().as<JsonObject>());
    } 
    else {
      MenuItem m;
      m.name = p.key().c_str();
      
      // Serializa a ação (seja um array de passos ou texto puro) para string
      serializeJson(p.value(), m.content);
      
      m.isFolder = false;
      m.parentId = parentId;
      m.id = currentId;
      menuDatabase.push_back(m);
    }
  }
}

void appendSystemMenu(){
  int configFolderId = menuDatabase.size();
  menuDatabase.push_back({"System Config", "", true, -1, configFolderId});

  int helpId = menuDatabase.size();
  menuDatabase.push_back({"Help", "SYSTEM_HELP", false, configFolderId, helpId});
    
  // Load Profile: so aparece com cartao SD montado (perfis vivem no SD)
  if (sdCardMounted) {
    int loadProfileId = menuDatabase.size();
    menuDatabase.push_back({"Load Profile", "SYSTEM_LOAD_PROFILE", false, configFolderId, loadProfileId});
  }
  
  // Chave WiFi (parentId = configFolderId)
  int wifiToggleId = menuDatabase.size();
  menuDatabase.push_back({wifiEnabled ? "WiFi: [ON]" : "WiFi: [OFF]", "SYSTEM_TOGGLE_WIFI", false, configFolderId, wifiToggleId});

  // Nome da rede, senha e QR code para entrar pelo celular
  int wifiInfoId = menuDatabase.size();
  menuDatabase.push_back({"WiFi Info", "SYSTEM_WIFI_INFO", false, configFolderId, wifiInfoId});

  // Chave BLE (parentId = configFolderId)
  int bleToggleId = menuDatabase.size();
  menuDatabase.push_back({bleEnabled ? "BLE: [ON]" : "BLE: [OFF]", "SYSTEM_TOGGLE_BLE", false, configFolderId, bleToggleId});

  // REMOTE LINK (Inserido exatamente após o Bluetooth no mesmo nível raiz!) ---
  int linkSelectId = menuDatabase.size();
  String linkLabel = "Link: ";
  if (remoteLinkMode == LINK_MODE_OFF) linkLabel += "[OFF]";
  else if (remoteLinkMode == LINK_MODE_CONTROLLER) linkLabel += "[CTRL]";
  else if (remoteLinkMode == LINK_MODE_RECEIVER) linkLabel += "[RECV]";
  else if (remoteLinkMode == LINK_MODE_DUPLEX) linkLabel += "[DUPLEX]";
  menuDatabase.push_back({linkLabel, "SYSTEM_TOGGLE_LINK", false, configFolderId, linkSelectId});

  // CONTROLLER/DUPLEX: item de pareamento na RAIZ do menu (updateVisibleItems o coloca em primeiro).
  // O texto mostra o estado ("LINK: PAIR NOW!" / "LINK #1234 (re-pair)"). O par vale tambem para o clipboard.
  if (remoteLinkMode == LINK_MODE_CONTROLLER || remoteLinkMode == LINK_MODE_DUPLEX) {
    int linkPairId = menuDatabase.size();
    menuDatabase.push_back({"LINK: PAIR NOW!", "SYSTEM_LINK_PAIR", false, -1, linkPairId});
  }

  // Layout do teclado do PC (vale para tudo que o ESP digita)
  int layoutId = menuDatabase.size();
  String layoutLabel = "Layout: " + String(activeLayout == LAYOUT_BR ? "[BR]" : "[US]");
  menuDatabase.push_back({layoutLabel, "SYSTEM_KB_LAYOUT", false, configFolderId, layoutId});

  // 8. Sub-pasta CLIPBOARD (dentro do System Config) - so com SD
  if (sdCardMounted) {
    int clipFolderId = menuDatabase.size();
    menuDatabase.push_back({"Clipboard", "FOLDER", true, configFolderId, clipFolderId});

    // 8.1 Activate Bridge (o mais usado -> primeiro)
    int actBridgeId = menuDatabase.size();
    menuDatabase.push_back({"Bridge: Link DUPLEX", "SYSTEM_CLIPBOARD", false, clipFolderId, actBridgeId});

    // 8.2 Install Python (Win)
    int instPyId = menuDatabase.size();
    menuDatabase.push_back({"Install Python", "SYSTEM_INSTALL_PYTHON", false, clipFolderId, instPyId});

    // 8.3 Install Libs
    int instLibId = menuDatabase.size();
    menuDatabase.push_back({"Install Libs", "SYSTEM_INSTALL_LIBS", false, clipFolderId, instLibId});

    // 8.4 Run Agent
    int runAgentId = menuDatabase.size();
    menuDatabase.push_back({"Run Agent", "SYSTEM_RUN_AGENT", false, clipFolderId, runAgentId});
    // Create Agent - Download (PC baixa)
    int agentDlId = menuDatabase.size();
    menuDatabase.push_back({"Agent: Download", "SYSTEM_AGENT_DOWNLOAD", false, clipFolderId, agentDlId});
 
    // Create Agent - Offline (Base64 do SD)
    int agentOffId = menuDatabase.size();
    menuDatabase.push_back({"Agent: Offline txt", "SYSTEM_AGENT_OFFLINE", false, clipFolderId, agentOffId});
    
    int agentOffId64 = menuDatabase.size();
    menuDatabase.push_back({"Agent: Offline b64", "SYSTEM_AGENT_OFFLINE64", false, clipFolderId, agentOffId64});
    
  }

  // Rotação do Visor (parentId = configFolderId)
  int systemRotateId = menuDatabase.size();
  menuDatabase.push_back({"Rotate Display", "SYSTEM_ROTATE", false, configFolderId, systemRotateId});
  

  // Salvar Pasta de Memória (parentId = configFolderId)
  int saveFolderToggleId = menuDatabase.size();
  menuDatabase.push_back({saveFolderEnabled ? "Save Menu: [ON]" : "Save Menu: [OFF]", "SYSTEM_TOGGLE_SAVE_FOLDER", false, configFolderId, saveFolderToggleId});

  // Diagnósticos de Boot (parentId = configFolderId)
  int bootDiagId = menuDatabase.size();
  menuDatabase.push_back({bootDiagEnabled ? "Diagnostics: [ON]" : "Diagnostics: [OFF]", "SYSTEM_TOGGLE_BOOT_DIAG", false, configFolderId, bootDiagId});
  
  // Velocidade Global de Digitação (parentId = configFolderId)
  int typingDelayId = menuDatabase.size();
  menuDatabase.push_back({"Type Speed: [" + String(globalTypingDelay) + "ms]", "SYSTEM_TOGGLE_TYPING_DELAY", false, configFolderId, typingDelayId});


  // SUB-PASTA: SECURITY (Criada dentro do System Config) ---
  int securityFolderId = menuDatabase.size();
  menuDatabase.push_back({"Security", "SYSTEM_SECURITY_FOLDER", true, configFolderId, securityFolderId});

    // Itens DENTRO da pasta Security (parentId = securityFolderId)
    // USB Pendrive: so aparece se houver cartao SD montado (LittleFS nao serve)
    if (sdCardMounted) {
      int usbMscId = menuDatabase.size();
      menuDatabase.push_back({"USB Pendrive", "SYSTEM_USB_MSC", false, securityFolderId, usbMscId});
    }

    int pinToggleId = menuDatabase.size();
    menuDatabase.push_back({pinEnabled ? "PIN Prot: [ON]" : "PIN Prot: [OFF]", "SYSTEM_TOGGLE_PIN", false, securityFolderId, pinToggleId});

    int changePinId = menuDatabase.size();
    menuDatabase.push_back({"Change PIN", "SYSTEM_CHANGE_PIN", false, securityFolderId, changePinId});

    int bypassSelectId = menuDatabase.size();
    String bypassLabel = "Bypass: ";
    if (bypassMode == BYPASS_DISABLED) bypassLabel += "[OFF]";
    else if (bypassMode == BYPASS_GRACE) bypassLabel += "[GRACE]";
    else if (bypassMode == BYPASS_BLE) bypassLabel += "[BLE]";
    else if (bypassMode == BYPASS_USB) bypassLabel += "[USB]";
    menuDatabase.push_back({bypassLabel, "SYSTEM_TOGGLE_BYPASS", false, securityFolderId, bypassSelectId});

    int voluntaryWipeId = menuDatabase.size();
    menuDatabase.push_back({"Factory Wipe", "SYSTEM_VOLUNTARY_WIPE", false, securityFolderId, voluntaryWipeId});
    // ----------------------------

}

// Grava a configuracao de fabrica no caminho indicado.
// PRE-CONDICAO: o chamador ja deve possuir o spiMutex.
void writeDefaultConfig(String path) {
  File writeFile = myFS->open(path, "w");
  if (writeFile) {
    String defaultJson = "{\n"
                         "  \"Lock Screen\": \"KEY_LEFT_GUI+l\",\n"
                         "  \"Diagnostics\": {\n"
                         "    \"Flush DNS\": \"ipconfig /flushdns\\\\n\",\n"
                         "    \"Ping Google\": \"ping 8.8.8.8\\\\n\"\n"
                         "  },\n"
                         "  \"Sysadmin Options\": {\n"
                         "    \"List Active Users\": \"query session\\\\n\"\n"
                         "  }\n"
                         "}";
    writeFile.print(defaultJson);
    writeFile.close();
  }
}

// Resolve qual arquivo e a config ativa. Chamada UMA vez no boot,
// apos montar o storage e ANTES de loadConfiguration.
//  - Sem SD: /config.json fixo no LittleFS (perfis dormentes).
//  - Com SD: /profiles/{active_profile}.json, com migracao do
//    /config.json legado e cascata de fallback para "default".
void resolveActiveConfigPath() {
  // Contingencia LittleFS: caminho fixo, sem maquinaria de perfis.
  if (!sdCardMounted) {
    activeConfigPath = CONFIG_FILE_PATH; // "/config.json"
    return;
  }

  // Le o ponteiro do perfil ativo (NVS). Default: "default".
  preferences.begin("system", true);
  String activeName = preferences.getString("active_profile", "default");
  preferences.end();

  bool needRepointToDefault = false;

  if (xSemaphoreTake(spiMutex, portMAX_DELAY) == pdTRUE) {
    // Garante a pasta /profiles/
    if (!myFS->exists("/profiles")) {
      myFS->mkdir("/profiles");
    }

    // Migracao unica: /config.json legado -> /profiles/default.json
    // (preserva as macros que ja existiam antes deste modelo)
    if (myFS->exists(CONFIG_FILE_PATH) && !myFS->exists("/profiles/default.json")) {
      myFS->rename(CONFIG_FILE_PATH, "/profiles/default.json");
    }

    String candidate = "/profiles/" + activeName + ".json";

    // Se o perfil apontado nao existe, cai no default
    if (!myFS->exists(candidate)) {
      activeName = "default";
      candidate = "/profiles/default.json";
      needRepointToDefault = true;

      // Garante que o default exista (cria de fabrica se preciso)
      if (!myFS->exists(candidate)) {
        writeDefaultConfig(candidate);
      }
    }

    activeConfigPath = candidate;
    xSemaphoreGive(spiMutex);
  }

  // Se caiu no default, reaponta o ponteiro na NVS (fora do spiMutex)
  if (needRepointToDefault) {
    preferences.begin("system", false);
    preferences.putString("active_profile", "default");
    preferences.end();
  }
}

void loadConfiguration() {
  JsonDocument doc; 
  bool readSuccess = false;

  // Protege a abertura e decodificação do JSON de configuração contra concorrência SPI
  if (xSemaphoreTake(spiMutex, portMAX_DELAY) == pdTRUE) {
    File file = myFS->open(activeConfigPath, "r");
    
    // Se o arquivo não existir OU se estiver totalmente vazio (0 bytes)
    if (!file || file.size() == 0) {
      if (file) file.close();
      
      // Cria e grava a configuração padrão para recuperar o sistema
      File writeFile = myFS->open(activeConfigPath, "w");
      if (writeFile) {
        String defaultJson = "{\n"
                             "  \"Lock Screen\": \"KEY_LEFT_GUI+l\",\n"
                             "  \"Diagnostics\": {\n"
                             "    \"Flush DNS\": \"ipconfig /flushdns\\\\n\",\n"
                             "    \"Ping Google\": \"ping 8.8.8.8\\\\n\"\n"
                             "  },\n"
                             "  \"Sysadmin Options\": {\n"
                             "    \"List Active Users\": \"query session\\\\n\"\n"
                             "  }\n"
                             "}";
        writeFile.print(defaultJson);
        writeFile.close();
      }
      // Reabre o arquivo agora com o conteúdo padrão gravado
      file = myFS->open(activeConfigPath, "r");
    }

    if (file) {
      DeserializationError error = deserializeJson(doc, file);
      file.close();
      if (!error) {
        readSuccess = true;
      }
    }
    xSemaphoreGive(spiMutex);
  }

  // A lista do menu so muda com o spiMutex na mao: a tela (scroll), o renderDisplay e a
  // web (/execute) leem o menu com ele. Assim ninguem le a lista no meio da troca.
  int savedFolder = -1;
  if (saveFolderEnabled) {
    preferences.begin("system", true);
    savedFolder = preferences.getInt("folder_id", -1);
    preferences.end();
  }
  if (xSemaphoreTake(spiMutex, portMAX_DELAY) == pdTRUE) {
    menuDatabase.clear();
    currentFolderId = -1;

    if (!readSuccess) {
      menuDatabase.push_back({"JSON Error", "", false, -1, 0});
      appendSystemMenu();
    } else {
      JsonObject rootObj = doc.as<JsonObject>();
      parseJsonItem(-1, rootObj);
      appendSystemMenu();
      // Se o recurso de salvar pasta estiver ativo, volta para a pasta anterior (se ainda existir)
      if (savedFolder >= 0 && (size_t)savedFolder < menuDatabase.size() && menuDatabase[savedFolder].isFolder) {
        currentFolderId = savedFolder;
      }
    }
    updateVisibleItems();
    xSemaphoreGive(spiMutex);
  }
}

// Função recursiva para substituir as ações (folhas) pelos IDs de banco correspondentes
void serializeLeanJson(JsonVariant var, int &idCounter) {
  if (var.is<JsonObject>()) {
    JsonObject obj = var.as<JsonObject>();
    for (JsonPair p : obj) {
      int folderOrLeafId = idCounter;
      idCounter++; // Incrementa o ID para este item
      
      if (p.value().is<JsonObject>()) {
        // Se for uma pasta, continua a varredura recursiva
        serializeLeanJson(p.value(), idCounter);
      } else {
        // Se for um atalho (folha), substitui o valor original pelo ID numérico
        p.value().set(folderOrLeafId);
      }
    }
  }
}

// Retorna o JSON estrutural leve para transmissão via BLE
String getLeanJsonString() {
  File file = myFS->open(activeConfigPath, "r");
  if (!file) {
    Serial.println("[FS] Erro ao abrir arquivo para JSON leve.");
    return "{}";
  }
  
  JsonDocument doc;
  DeserializationError error = deserializeJson(doc, file);
  file.close();
  
  if (error) {
    Serial.println("[FS] Erro ao parsear JSON para versao leve.");
    return "{}";
  }
  
  int idCounter = 0;
  serializeLeanJson(doc.as<JsonVariant>(), idCounter);
  
  String leanJson;
  serializeJson(doc, leanJson);
  return leanJson;
}

#endif
