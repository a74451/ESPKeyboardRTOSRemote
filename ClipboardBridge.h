#ifndef CLIPBOARDBRIDGE_H
#define CLIPBOARDBRIDGE_H

// =============================================================
//  ClipboardBridge.h  —  Ponte de Clipboard via ESP-NOW (Fase 1)
// -------------------------------------------------------------
//  Modo dedicado: dois ESPs (um por PC) trocam texto de clipboard
//  por ESP-NOW. Cada ESP faz relay bidirecional:
//    Serial (linha do agente) --> transmite por ESP-NOW
//    ESP-NOW (recebido)       --> imprime na Serial ("CLIP:...")
//
//  FASE 1: so o transporte, testavel pelo Serial Monitor.
//  Digite uma linha no Monitor de um ESP; ela aparece como
//  "CLIP:<seq>:<texto>" no Monitor do outro. O agente Python
//  (Fase 2) substituira a digitacao manual.
//
//  Protocolo (pacote ASCII <=250 bytes):
//    CBP:<seq>:<parte>:<total>:<dados>
//  O receptor junta as partes de um mesmo <seq> ate ter <total>.
//
//  Anti-eco (Fase 1): texto recebido via radio e SO impresso na
//  Serial; nunca re-entra no caminho de transmissao (que so dispara
//  por linha vinda da Serial). O <seq> viaja para uso do agente.
//
//  Enderecamento: broadcast (FF:FF:...). Simples para 2 devices.
// =============================================================

#include "Config.h"
#include <WiFi.h>
#include <esp_now.h>
#include <esp_wifi.h>

static const int CB_CHUNK    = 180;   // bytes de dados por pacote

// Contadores para a tela (volatile: tocados no callback de RX)
volatile uint32_t clipSentCount = 0;
volatile uint32_t clipRecvCount = 0;
volatile unsigned long clipLastActivityMs = 0;

// Sequencia de transmissao propria deste device
uint32_t clipTxSeq = 0;

// --- Remontagem de RX (em andamento) ---
static String   clipRxBuffer = "";
static uint32_t clipRxSeq = 0;
static int      clipRxExpectedParts = -1;
static int      clipRxReceivedParts = 0;
static bool     clipRxActive = false;

// --- Entrega deferida para a Serial (feita no laco, nao no callback) ---
volatile bool clipRxComplete = false;
String   clipRxReady = "";
uint32_t clipRxReadySeq = 0;

// Processa um pacote CBP recebido, remontando o texto fragmentado.
void handleClipboardPacket(const String& pkt) {
  if (!pkt.startsWith("CBP:")) return;

  // campos: CBP : <seq> : <parte> : <total> : <dados...>
  // <dados> pode conter ':', entao so fatiamos os 4 primeiros delimitadores.
  int c1 = pkt.indexOf(':');             // apos "CBP"
  int c2 = pkt.indexOf(':', c1 + 1);     // apos seq
  int c3 = pkt.indexOf(':', c2 + 1);     // apos parte
  int c4 = pkt.indexOf(':', c3 + 1);     // apos total
  if (c1 < 0 || c2 < 0 || c3 < 0 || c4 < 0) return;

  uint32_t seq = (uint32_t) pkt.substring(c1 + 1, c2).toInt();
  int parte    = pkt.substring(c2 + 1, c3).toInt();
  int total    = pkt.substring(c3 + 1, c4).toInt();
  String dados = pkt.substring(c4 + 1);

  // Nova transmissao? (seq diferente, primeira parte, ou nada em andamento)
  if (!clipRxActive || seq != clipRxSeq || parte == 0) {
    clipRxSeq = seq;
    clipRxExpectedParts = total;
    clipRxReceivedParts = 0;
    clipRxBuffer = "";
    clipRxActive = true;
  }

  // Espera as partes em ordem; fora de ordem = fragmento perdido -> descarta
  if (parte == clipRxReceivedParts) {
    clipRxBuffer += dados;
    clipRxReceivedParts++;

    if (clipRxBuffer.length() > CLIPBOARD_MAX_TEXT) { // protege contra estouro
      clipRxActive = false;
      clipRxBuffer = "";
      return;
    }

    if (clipRxReceivedParts >= clipRxExpectedParts) {
      // Completo: prepara entrega deferida (o laco imprime na Serial)
      clipRxReady = clipRxBuffer;
      clipRxReadySeq = clipRxSeq;
      clipRxComplete = true;

      clipRecvCount++;
      clipLastActivityMs = millis();
      clipRxActive = false;
      clipRxBuffer = "";
    }
  } else {
    clipRxActive = false;
    clipRxBuffer = "";
  }
}

// Callback de recepcao ESP-NOW especifico do clipboard (core 3.x)
void OnClipboardRecv(const esp_now_recv_info_t* recv_info, const uint8_t* data, int len) {
  if (!clipboardMode) return;
  char buf[251];
  int n = (len < 250) ? len : 250;
  memcpy(buf, data, n);
  buf[n] = '\0';
  handleClipboardPacket(String(buf));
}

// Fragmenta e transmite um texto pelo ESP-NOW.
void transmitClipboard(const String& text) {
  if (text.length() == 0) return;

  clipTxSeq++;
  int len = text.length();
  int total = (len + CB_CHUNK - 1) / CB_CHUNK;
  if (total == 0) total = 1;

  for (int parte = 0; parte < total; parte++) {
    int start = parte * CB_CHUNK;
    int end = start + CB_CHUNK;
    if (end > len) end = len;
    String dados = text.substring(start, end);

    String pkt = "CBP:" + String(clipTxSeq) + ":" + String(parte) + ":" + String(total) + ":" + dados;
    esp_now_send(broadcastAddress, (const uint8_t*)pkt.c_str(), pkt.length());
    delay(20); // respiro entre pacotes (reduz perda por rajada no ESP-NOW)
  }

  clipSentCount++;
  clipLastActivityMs = millis();
}

// Inicializa ESP-NOW no modo clipboard (espelha setupESPNowLink com callback proprio).
void setupESPNowClipboard() {
  WiFi.mode(WIFI_STA);
  WiFi.disconnect();
  esp_wifi_set_channel(1, WIFI_SECOND_CHAN_NONE);

  if (esp_now_init() != ESP_OK) {
    drawMessageScreen("ESP-NOW ERROR\nClipboard init failed", ST77XX_RED, -1, 1);
    return;
  }

  esp_now_register_recv_cb(OnClipboardRecv);

  esp_now_peer_info_t peerInfo = {};
  memcpy(peerInfo.peer_addr, broadcastAddress, 6);
  peerInfo.channel = 1;
  peerInfo.encrypt = false;
  esp_now_add_peer(&peerInfo);
}

// Tela base do modo clipboard (cabecalho + rodape)
void renderClipboardScreen() {
  if (xSemaphoreTake(spiMutex, portMAX_DELAY) == pdTRUE) {
    tft.fillScreen(ST77XX_BLACK);
    tft.setTextWrap(false);
    tft.setTextSize(1);
    tft.setCursor(5, 5);
    tft.setTextColor(ST77XX_CYAN);
    tft.println("CLIPBOARD BRIDGE");
    tft.drawFastHLine(0, 16, tft.width(), ST77XX_DARKGREY);
    tft.drawFastHLine(0, tft.height() - 15, tft.width(), ST77XX_DARKGREY);
    tft.setCursor(5, tft.height() - 11);
    tft.setTextColor(ST77XX_ORANGE);
    tft.println("Hold 3s to exit");
    xSemaphoreGive(spiMutex);
  }
}

// Atualiza a faixa central (contadores + atividade)
void drawClipboardStatus() {
  if (xSemaphoreTake(spiMutex, portMAX_DELAY) == pdTRUE) {
    tft.fillRect(0, 20, tft.width(), tft.height() - 37, ST77XX_BLACK);
    tft.setTextSize(1);

    tft.setCursor(5, 24);
    tft.setTextColor(ST77XX_GREEN);
    tft.print("Sent: ");
    tft.print(clipSentCount);

    tft.setCursor(5, 36);
    tft.setTextColor(ST77XX_YELLOW);
    tft.print("Recv: ");
    tft.print(clipRecvCount);

    tft.setCursor(5, 50);
    tft.setTextColor(ST77XX_WHITE);
    if (millis() - clipLastActivityMs < 800) {
      tft.print("<< activity >>");
    } else {
      tft.print("waiting...");
    }
    xSemaphoreGive(spiMutex);
  }
}

// Laco dedicado do modo clipboard (chamado no boot; nunca retorna).
void setupClipboardMode() {
  renderClipboardScreen();

  String lineBuffer = "";
  unsigned long lastDraw = 0;

  while (true) {
    // --- Entrega deferida do RX para a Serial (fora do callback) ---
    if (clipRxComplete) {
      clipRxComplete = false;
      Serial.print("CLIP:");
      Serial.print(clipRxReadySeq);
      Serial.print(":");
      Serial.println(clipRxReady);
    }

    // --- Le a Serial: cada linha completa e transmitida ---
    while (Serial.available()) {
      char c = Serial.read();
      if (c == '\n') {
        if (lineBuffer.length() > 0) {
          transmitClipboard(lineBuffer);
          lineBuffer = "";
        }
      } else if (c != '\r') {
        if (lineBuffer.length() < CLIPBOARD_MAX_TEXT) lineBuffer += c;
      }
    }

    // --- Redesenha status periodicamente ---
    unsigned long now = millis();
    if (now - lastDraw >= 400) {
      lastDraw = now;
      drawClipboardStatus();
    }

    // --- Saida por retencao de 3s ---
    if (digitalRead(BUTTON_PIN) == LOW) {
      unsigned long holdStart = millis();
      bool doExit = false;

      if (xSemaphoreTake(spiMutex, portMAX_DELAY) == pdTRUE) {
        tft.fillRect(0, 20, tft.width(), tft.height() - 37, ST77XX_BLACK);
        tft.setCursor(5, 26);
        tft.setTextColor(ST77XX_RED);
        tft.println("Exiting... hold on");
        xSemaphoreGive(spiMutex);
      }

      while (digitalRead(BUTTON_PIN) == LOW) {
        unsigned long elapsed = millis() - holdStart;
        if (elapsed >= 3000) { doExit = true; break; }
        if (xSemaphoreTake(spiMutex, portMAX_DELAY) == pdTRUE) {
          int barW = (elapsed * tft.width()) / 3000;
          tft.fillRect(0, 44, barW, 6, ST77XX_RED);
          xSemaphoreGive(spiMutex);
        }
        vTaskDelay(pdMS_TO_TICKS(30));
      }

      if (doExit) {
        preferences.begin("system", false);
        preferences.putBool("clip_mode", false);
        preferences.end();
        drawMessageScreen("Exiting clipboard...\nRebooting...", ST77XX_GREEN, -1, 1);
        delay(1200);
        ESP.restart();
      } else {
        renderClipboardScreen();
        lastDraw = 0;
      }
    }

    vTaskDelay(pdMS_TO_TICKS(10));
  }
}

#endif