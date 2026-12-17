// =============================================================
//  RadioTest — teste isolado do radio do ESPKey (WiFi + BLE)
// -------------------------------------------------------------
//  Serve para descobrir se o modo USB atrapalha o radio. Grave DUAS vezes
//  e, em cada uma, veja se o celular encontra o aparelho:
//
//   A) Tools > USB Mode: "Hardware CDC and JTAG"
//   B) Tools > USB Mode: "USB-OTG (TinyUSB)" e USB CDC On Boot: "Enabled"
//      (igual ao ESPKey; aqui o teclado/mouse USB tambem liga, como no firmware)
//
//  No celular procure:
//   - WiFi: rede aberta "ESPKey_TEST" (so precisa aparecer na lista)
//   - BLE:  "ESPKey_BLE_TEST" pela pagina ESPKey Remote (Connect via Bluetooth)
//           ou por um app de BLE (ex.: nRF Connect). Conectar nao e preciso.
//
//  A tela mostra o modo USB e se cada radio esta no ar. Depois do teste,
//  grave o ESPKey de novo (com USB-OTG).
// =============================================================
#include <SPI.h>
#include <Adafruit_GFX.h>
#include <Adafruit_ST7735.h>
#include <WiFi.h>
#include <BLEDevice.h>
#include <BLEServer.h>
#if !ARDUINO_USB_MODE
#include "USB.h"
#include "USBHIDKeyboard.h"
#include "USBHIDMouse.h"
USBHIDKeyboard Keyboard;
USBHIDMouse Mouse;
#endif

// Mesmos pinos do ESPKey (Config.h)
#define TFT_SCLK 10
#define TFT_MOSI 11
#define TFT_CS   12
#define TFT_DC   13
#define TFT_RST  14
#define TFT_BL   38

#define ST77XX_DARKGREY 0x4208
#define SERVICE_UUID "6E400001-B5A3-F393-E0A9-E50E24DCCA9E"

Adafruit_ST7735 tft = Adafruit_ST7735(TFT_CS, TFT_DC, TFT_RST);
bool apOk = false, bleInit = false, phone = false;

class Cb : public BLEServerCallbacks {
  void onConnect(BLEServer*) override { phone = true; }
  void onDisconnect(BLEServer*) override { phone = false; BLEDevice::startAdvertising(); }
};

static bool advOn() {
  if (!BLEDevice::getInitialized()) return false;
#if defined(CONFIG_NIMBLE_ENABLED)
  return BLEDevice::getAdvertising()->isAdvertising();
#else
  return true;  // Bluedroid nao informa
#endif
}

static const char* usbMode() {
#if ARDUINO_USB_MODE
  return "HW CDC/JTAG";
#else
  return "USB-OTG TinyUSB";
#endif
}

void setup() {
  pinMode(TFT_CS, OUTPUT); digitalWrite(TFT_CS, HIGH);
  pinMode(TFT_BL, OUTPUT); digitalWrite(TFT_BL, HIGH);
  SPI.begin(TFT_SCLK, -1, TFT_MOSI, -1);
  tft.initR(INITR_MINI160x80);
  tft.setRotation(1);
  tft.invertDisplay(true);
  tft.fillScreen(ST77XX_BLACK);
  tft.setTextSize(1);
  tft.setTextColor(ST77XX_YELLOW);
  tft.setCursor(2, 2); tft.print("RADIO TEST: starting");
  Serial.begin(115200);

  // WiFi (rede aberta, so para aparecer na lista)
  apOk = WiFi.softAP("ESPKey_TEST");

  // BLE como no ESPKey: servico + anuncio com resposta de scan
  BLEDevice::init("ESPKey_BLE_TEST");
  bleInit = BLEDevice::getInitialized();
  if (bleInit) {
    BLEServer* s = BLEDevice::createServer();
    s->setCallbacks(new Cb());
    s->createService(SERVICE_UUID)->start();
    BLEAdvertising* a = BLEDevice::getAdvertising();
    a->addServiceUUID(SERVICE_UUID);
    a->setScanResponse(true);
    a->setMinPreferred(0x06);
    a->setMaxPreferred(0x12);
    BLEDevice::startAdvertising();
  }

#if !ARDUINO_USB_MODE
  // Igual ao firmware: o radio sobe antes, depois o teclado/mouse USB
  Keyboard.begin();
  Mouse.begin();
  USB.begin();
#endif
}

void loop() {
  static unsigned long t = 0;
  if (millis() - t < 1000) { delay(10); return; }
  t = millis();
  bool adv = advOn();
  int sta = WiFi.softAPgetStationNum();

  tft.fillScreen(ST77XX_BLACK);
  tft.setTextColor(ST77XX_YELLOW);
  tft.setCursor(2, 2);  tft.print("RADIO TEST");
  tft.setTextColor(ST77XX_CYAN);
  tft.setCursor(2, 14); tft.print("USB: "); tft.print(usbMode());

  tft.setCursor(2, 28);
  tft.setTextColor(apOk ? ST77XX_GREEN : ST77XX_RED);
  tft.printf("WiFi %s ch%d n%d", apOk ? "OK" : "FAIL", (int)WiFi.channel(), sta);
  tft.setCursor(2, 38);
  tft.setTextColor(ST77XX_WHITE); tft.print(" ESPKey_TEST");

  tft.setCursor(2, 50);
  tft.setTextColor(!bleInit ? ST77XX_RED : (adv || phone) ? ST77XX_GREEN : ST77XX_RED);
  tft.printf("BLE %s", !bleInit ? "INIT FAIL" : phone ? "phone conn." : adv ? "OK" : "NOT ADV");
  tft.setCursor(2, 60);
  tft.setTextColor(ST77XX_WHITE); tft.print(" ESPKey_BLE_TEST");

  tft.setCursor(2, 71);
  tft.setTextColor(ST77XX_DARKGREY);
  tft.printf("heap %u  %lus", (unsigned)ESP.getFreeHeap(), millis() / 1000);

  Serial.printf("RADIOTEST usb=%s wifi=%d ch=%d clients=%d bleinit=%d adv=%d phone=%d heap=%u\n",
                usbMode(), apOk, (int)WiFi.channel(), sta, bleInit, adv, phone, (unsigned)ESP.getFreeHeap());
}
