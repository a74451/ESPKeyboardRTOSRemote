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

extern bool setupBLE();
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

// O link remoto (ESP-NOW) agora fica em ClipboardBridge.h (setupLinkMode): usa o mesmo
// pareamento criptografado da ponte de clipboard, com confirmacao de entrega.

void updateRadioMenuTexts() {
  for (size_t i = 0; i < menuDatabase.size(); i++) {
    if (menuDatabase[i].content == "SYSTEM_TOGGLE_WIFI") {
      // [FAIL] = ligado mas a rede nao subiu (no modo Link o WiFi fica desligado de qualquer jeito)
      bool on = wifiEnabled && remoteLinkMode == LINK_MODE_OFF;
      menuDatabase[i].name = !on ? "WiFi: [OFF]" : (wifiApOk ? "WiFi: [ON]" : "WiFi: [FAIL]");
    } else if (menuDatabase[i].content == "SYSTEM_TOGGLE_BLE") {
      bool on = bleEnabled && remoteLinkMode == LINK_MODE_OFF;
      menuDatabase[i].name = !on ? "BLE: [OFF]" : (bleRadioOk ? "BLE: [ON]" : "BLE: [FAIL]");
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
      else if (remoteLinkMode == LINK_MODE_DUPLEX) linkLabel += "[DUPLEX]";
      menuDatabase[i].name = linkLabel;
    } else if (menuDatabase[i].content == "SYSTEM_LINK_PAIR") {
      char lk[28];
      if (linkIsPaired()) snprintf(lk, sizeof(lk), "LINK #%04u (re-pair)", linkPairCode());
      else snprintf(lk, sizeof(lk), "LINK: PAIR NOW!");
      menuDatabase[i].name = lk;
    } else if (menuDatabase[i].content == "SYSTEM_KB_LAYOUT") {
      menuDatabase[i].name = String("Layout: ") + (activeLayout == LAYOUT_BR ? "[BR]" : "[US]");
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
      bleRadioOk = false;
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
    wifiApOk = false;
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
      wifiApOk = false;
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
      bleInitialized = BLEDevice::getInitialized();
    } else if (bleStartAdvertisingChecked()) {
      Serial.println("[BLE] Advertising reativado.");
    } else {
      Serial.println("[BLE] ERROR: advertising did not come back");
    }
    bleEnabled = true;
  } else {
    Serial.println("[RF] Desabilitando BLE...");
    if (bleInitialized) {
      BLEDevice::getAdvertising()->stop();
    }
    bleEnabled = false;
    bleRadioOk = false;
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
