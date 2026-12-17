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


BLEServer *pServer = NULL;
BLECharacteristic *pTxCharacteristic = NULL;
bool deviceConnected = false;
bool bleRadioOk = false;      // o anuncio BLE ficou no ar de verdade (o celular consegue achar)
String bleDeviceName = "";

// O anuncio esta no ar agora? (com um celular conectado ele para, e volta ao desconectar)
bool bleAdvertisingActive() {
  if (!BLEDevice::getInitialized()) return false;
#if defined(CONFIG_NIMBLE_ENABLED)
  return BLEDevice::getAdvertising()->isAdvertising();
#else
  return bleRadioOk;  // a pilha Bluedroid nao informa: vale o resultado do inicio
#endif
}

// Liga o anuncio e confere se ficou no ar; tenta de novo algumas vezes antes de desistir.
bool bleStartAdvertisingChecked() {
  if (!BLEDevice::getInitialized()) { bleRadioOk = false; return false; }
  for (int i = 0; i < 4; i++) {
    BLEDevice::startAdvertising();
    delay(150);
#if defined(CONFIG_NIMBLE_ENABLED)
    if (BLEDevice::getAdvertising()->isAdvertising() || deviceConnected) { bleRadioOk = true; return true; }
    Serial.printf("[BLE] Advertising is not on the air (try %d of 4)\n", i + 1);
    delay(350);
#else
    bleRadioOk = true;
    return true;
#endif
  }
  bleRadioOk = false;
  return false;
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
      // Mesmos comandos da COM (Commands.h). O bloqueio por PIN e tratado la.
      handleCommand(String(pCharacteristic->getValue()), SRC_BLE);
    }
};

// Liga a pilha BLE e o anuncio. Retorna true so se o aparelho ficou visivel para o celular.
bool setupBLE() {
  Serial.println("[BLE] Starting Native BLE setup...");
  uint8_t mac[6];
  esp_read_mac(mac, ESP_MAC_WIFI_STA);
  char bleName[20];
  sprintf(bleName, "ESPKey_BLE_%02X%02X", mac[4], mac[5]);
  bleDeviceName = bleName;
  Serial.print("[BLE] Device Name configured as: ");
  Serial.println(bleName);

  BLEDevice::init(bleName);
  if (!BLEDevice::getInitialized()) {
    Serial.println("[BLE] ERROR: the Bluetooth stack did not start");
    bleRadioOk = false;
    return false;
  }
  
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
  
  if (bleStartAdvertisingChecked()) {
    Serial.printf("[BLE] Advertising on the air as %s\n", bleName);
    return true;
  }
  Serial.println("[BLE] ERROR: advertising did not start (phones will not find the device)");
  return false;
}

#endif