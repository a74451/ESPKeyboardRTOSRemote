#ifndef BLEHANDLER_H
#define BLEHANDLER_H

#include <BLEDevice.h>
#include <BLEUtils.h>
#include <BLEServer.h>
#include <LittleFS.h>
#include "Config.h"

#define SERVICE_UUID           "6E400001-B5A3-F393-E0A9-E50E24DCCA9E"
#define CHARACTERISTIC_UUID_RX "6E400002-B5A3-F393-E0A9-E50E24DCCA9E"
#define CHARACTERISTIC_UUID_TX "6E400003-B5A3-F393-E0A9-E50E24DCCA9E"

extern void executeAction(String jsonStr);
extern void renderDisplay(); 
extern String getLeanJsonString();

BLEServer *pServer = NULL;
BLECharacteristic *pTxCharacteristic = NULL;
bool deviceConnected = false;

void transmitConfigFile() {
  if (!pTxCharacteristic) return;

  // Protege a escrita gráfica e leitura do SD no mesmo SPI bus
  if (xSemaphoreTake(spiMutex, portMAX_DELAY) == pdTRUE) {
    tft.fillScreen(ST77XX_BLACK);
    tft.setCursor(5, 5);
    tft.setTextColor(ST77XX_YELLOW);
    tft.setTextSize(1);
    tft.println("BLE CONFIG SYNC");
    tft.drawFastHLine(0, 15, tft.width(), ST77XX_DARKGREY);

    tft.setCursor(5, 20);
    tft.setTextColor(ST77XX_WHITE);
    tft.println("Reading Storage...");
    xSemaphoreGive(spiMutex);
  }

  String fileContent = "";
  
  // Protege a transação de leitura do arquivo
  if (xSemaphoreTake(spiMutex, portMAX_DELAY) == pdTRUE) {
    File file = myFS->open(activeConfigPath, "r");
    if (!file) {
      tft.setTextColor(ST77XX_RED);
      tft.println("Error: config.json missing!");
      pTxCharacteristic->setValue("CFG_ERROR");
      pTxCharacteristic->notify();
      xSemaphoreGive(spiMutex);
      delay(2000);
      renderDisplay();
      return;
    }
    fileContent = getLeanJsonString();
    file.close();
    xSemaphoreGive(spiMutex);
  }

  if (xSemaphoreTake(spiMutex, portMAX_DELAY) == pdTRUE) {
    tft.setTextColor(ST77XX_GREEN);
    tft.print("Read OK: ");
    tft.print(fileContent.length());
    tft.println(" bytes.");
    xSemaphoreGive(spiMutex);
  }

  pTxCharacteristic->setValue("CFG_START");
  pTxCharacteristic->notify();
  delay(150); 

  int len = fileContent.length();
  int chunkSize = 100; 
  int packetsSent = 0;
  int totalPackets = (len + chunkSize - 1) / chunkSize;
  
  for (int i = 0; i < len; i += chunkSize) {
    String chunk = fileContent.substring(i, i + chunkSize);
    String packet = "CFG_PART:" + chunk;
    
    pTxCharacteristic->setValue(packet.c_str());
    pTxCharacteristic->notify();
    
    if (xSemaphoreTake(spiMutex, portMAX_DELAY) == pdTRUE) {
      tft.fillRect(0, 42, tft.width(), 26, ST77XX_BLACK); 
      tft.setCursor(5, 42);
      tft.setTextColor(ST77XX_GREEN);
      tft.print("Sending Pkt: ");
      tft.print(packetsSent + 1);
      tft.print("/");
      tft.println(totalPackets);
      xSemaphoreGive(spiMutex);
    }
    
    packetsSent++;
    delay(50); 
  }

  pTxCharacteristic->setValue("CFG_END");
  pTxCharacteristic->notify();
  
  if (xSemaphoreTake(spiMutex, portMAX_DELAY) == pdTRUE) {
    tft.setCursor(5, 70);
    tft.setTextColor(ST77XX_GREEN);
    tft.println("Sync Finished!");
    xSemaphoreGive(spiMutex);
  }
  
  delay(1200);
  renderDisplay(); 
}

class MyServerCallbacks: public BLEServerCallbacks {
    void onConnect(BLEServer* pServer) override {
      deviceConnected = true;
    };

    void onDisconnect(BLEServer* pServer) override {
      deviceConnected = false;
      BLEDevice::startAdvertising();
    }
};

class MyCallbacks: public BLECharacteristicCallbacks {
    void onWrite(BLECharacteristic *pCharacteristic) override {
      // --- TRAVA DE SEGURANÇA BLE NO BOOT ---
      if (isDeviceLocked) {
        Serial.println("[BLE] Command rejected. Device is physically locked.");
        return; // Descarta o pacote silenciosamente antes de chegar à pilha USB
      }
      String msg = pCharacteristic->getValue();
      
      while (msg.length() > 0 && (msg[msg.length() - 1] == '\r' || msg[msg.length() - 1] == '\n')) {
        msg.remove(msg.length() - 1);
      }

      if (msg.length() > 0) {
        if (msg == "REQ_HASH") {
          uint32_t currentHash = calculateConfigHash();
          String hashMsg = "HASH:" + String(currentHash);
          pTxCharacteristic->setValue(hashMsg.c_str());
          pTxCharacteristic->notify();
          return;
        }

        if (msg == "PING") {
          pTxCharacteristic->setValue("PONG");
          pTxCharacteristic->notify();
          return;
        }

        if (msg.indexOf("REQ_CONFIG") != -1) {
          BleCommand cmd = CMD_SYNC_CONFIG;
          xQueueSend(bleCommandQueue, &cmd, 0);
          return;
        }

        if (msg.startsWith("T:")) {
          String text = msg.substring(2);
          if (xSemaphoreTake(usbMutex, pdMS_TO_TICKS(50)) == pdTRUE) {
            if (msg == "T: ") {
              Keyboard.print(" ");
            } else if (text.length() > 0) {
              Keyboard.print(text);
            }
            xSemaphoreGive(usbMutex); // Correção: Mantenha o liberação do mutex USB
          }
        } 
        else if (msg.startsWith("K:")) {
          String key = msg.substring(2);
          uint8_t code = getKeyCode(key);
          if (code != 0) {
            if (xSemaphoreTake(usbMutex, pdMS_TO_TICKS(50)) == pdTRUE) {
              Keyboard.press(code);
              delay(20); 
              Keyboard.release(code);
              xSemaphoreGive(usbMutex);
            }
          }
          return;
        }
        else if (msg.startsWith("H:")) {
          String mouseCmd = msg.substring(2);
          
          if (xSemaphoreTake(usbMutex, pdMS_TO_TICKS(50)) == pdTRUE) {
            if (mouseCmd.startsWith("M:")) {
              String coords = mouseCmd.substring(2);
              int commaIdx = coords.indexOf(',');
              if (commaIdx != -1) {
                int dx = coords.substring(0, commaIdx).toInt();
                int dy = coords.substring(commaIdx + 1).toInt();
                Mouse.move(dx, dy, 0); 
              }
            }
            else if (mouseCmd.startsWith("C:")) {
              char button = mouseCmd.charAt(2);
              if (button == 'L') { Mouse.click(MOUSE_LEFT); }
              else if (button == 'R') { Mouse.click(MOUSE_RIGHT); }
              else if (button == 'M') { Mouse.click(MOUSE_MIDDLE); }
            }
            else if (mouseCmd.startsWith("P:")) {
              char button = mouseCmd.charAt(2);
              char state = mouseCmd.charAt(4);
              uint8_t mBtn = (button == 'R') ? MOUSE_RIGHT : MOUSE_LEFT;
              
              if (state == '1') { Mouse.press(mBtn); }
              else { Mouse.release(mBtn); }
            }
            else if (mouseCmd.startsWith("S:")) {
              int scroll = mouseCmd.substring(2).toInt();
              Mouse.move(0, 0, scroll);
            }
            xSemaphoreGive(usbMutex);
          }
          return;
        }
        // renderDisplay(); 
      }
    }
};

void setupBLE() {
  Serial.println("[BLE] Starting Native BLE setup...");
  uint8_t mac[6];
  esp_read_mac(mac, ESP_MAC_WIFI_STA);
  char bleName[20];
  sprintf(bleName, "ESPKey_BLE_%02X%02X", mac[4], mac[5]);
  Serial.print("[BLE] Device Name configured as: ");
  Serial.println(bleName);

  BLEDevice::init(bleName);
  
  pServer = BLEDevice::createServer();
  pServer->setCallbacks(new MyServerCallbacks());

  BLEService *pService = pServer->createService(SERVICE_UUID);

  pTxCharacteristic = pService->createCharacteristic(
                        CHARACTERISTIC_UUID_TX,
                        BLECharacteristic::PROPERTY_NOTIFY
                      );

  BLECharacteristic *pRxCharacteristic = pService->createCharacteristic(
                                           CHARACTERISTIC_UUID_RX,
                                           BLECharacteristic::PROPERTY_WRITE
                                         );
  pRxCharacteristic->setCallbacks(new MyCallbacks());

  pService->start();
  Serial.println("[BLE] GATT Service started.");
  
  BLEAdvertising *pAdvertising = BLEDevice::getAdvertising();
  pAdvertising->addServiceUUID(SERVICE_UUID);
  pAdvertising->setScanResponse(true);
  
  pAdvertising->setMinPreferred(0x06);  
  pAdvertising->setMaxPreferred(0x12);
  
  BLEDevice::startAdvertising();
  Serial.println("[BLE] Advertising started successfully!");
}

#endif