#ifndef CLIPBOARDBRIDGE_H
#define CLIPBOARDBRIDGE_H

// =============================================================
//  ClipboardBridge.h — Ponte de Clipboard v2 (ESP-NOW, pareada)
// -------------------------------------------------------------
//  Dois ESPs (um em cada PC) trocam o texto do clipboard nos dois
//  sentidos. Em cada PC roda o agent.py, que conversa com o ESP pela
//  serial USB.
//
//  PAREAMENTO (uma vez): segure o botao 1,5 s e solte, nos DOIS
//  aparelhos, com ate 30 s de diferenca. Eles trocam chaves publicas
//  (X25519) por broadcast e cada um calcula a mesma chave secreta, que
//  nunca passa pelo ar. Os dois mostram o mesmo codigo de 4 digitos:
//  confira que e igual. O par fica gravado na NVS ("clip").
//
//  ENVIO: direto para o aparelho pareado (unicast), criptografado pelo
//  ESP-NOW com a chave do par. A mensagem vai em pedacos de 240 bytes;
//  o outro lado confirma (ACK) quando tem todos. Sem confirmacao em
//  1,2 s, reenvia a mensagem inteira (ate 3 vezes). Repetidas sao
//  ignoradas (mas confirmadas de novo).
//
//  PACOTE NO AR (binario):
//    [0xC1][0xB0][versao=2][tipo][id lo][id hi][parte][total][dados...]
//    tipo: 1 = dados, 2 = ACK (id), 3 = PAREAMENTO (dados = chave publica 32 bytes)
//
//  SERIAL COM O AGENTE (linhas de texto; o clipboard vai em base64,
//  para preservar quebras de linha, acentos e qualquer caractere):
//    agente -> ESP:  PING | SEND <base64>  (outra linha = texto puro, p/ teste manual)
//    ESP -> agente:  PONG v2 paired=<0|1> code=<nnnn> | RECV <id> <base64>
//                    SENT <id> OK | SENT <id> FAIL | ERR <motivo> | INFO <texto>
//
//  O callback de recepcao so copia o pacote para uma fila; todo o
//  resto (montagem, ACK, serial, tela) roda no laco deste modo.
// =============================================================

#include "Config.h"
#include <WiFi.h>
#include <esp_now.h>
#include <esp_wifi.h>
#include <esp_random.h>
#include "mbedtls/ecp.h"
#include "mbedtls/ecdh.h"
#include "mbedtls/sha256.h"
#include "mbedtls/base64.h"

// ---------------- Protocolo ----------------
static const uint8_t CB_MAGIC0 = 0xC1, CB_MAGIC1 = 0xB0, CB_VERSION = 2;
enum CbType : uint8_t { CB_DATA = 1, CB_ACK = 2, CB_PAIR = 3 };
static const int    CB_HEADER   = 8;
static const int    CB_PAYLOAD  = 240;                 // 8 + 240 = 248 <= 250 (limite do ESP-NOW)
static const size_t CB_MAX_MSG  = 16384;               // maior texto aceito (bytes UTF-8)
static const int    CB_MAX_PARTS = (CB_MAX_MSG + CB_PAYLOAD - 1) / CB_PAYLOAD;
static const uint8_t CB_CHANNEL = 1;
static const unsigned long CB_ACK_TIMEOUT_MS = 1200;
static const int    CB_MAX_ATTEMPTS = 3;
static const unsigned long CB_PAIR_WINDOW_MS = 30000;
// Chave mestre do ESP-NOW (PMK). O segredo de verdade e a chave do par (LMK), combinada no pareamento.
static const uint8_t CB_PMK[16] = {'E','S','P','K','e','y','C','l','i','p','P','M','K','v','0','2'};

// ---------------- Estado do par ----------------
static bool     cbPaired = false;
static uint8_t  cbPeer[6] = {0};
static uint8_t  cbLmk[16] = {0};
static uint16_t cbCode = 0;

// Contadores e tela
uint32_t clipSentCount = 0;
uint32_t clipRecvCount = 0;
unsigned long clipLastActivityMs = 0;
static unsigned long cbLastAgentMs = 0;   // ultima linha recebida do agente (PC)

// Etapa atual, mostrada no display (linha "o que esta acontecendo agora")
static String cbStep = "Waiting...";
static uint16_t cbStepColor = ST77XX_DARKGREY;
static bool cbRedraw = true;
static void cbSetStep(const String& s, uint16_t color = ST77XX_WHITE) {
  cbStep = s;
  cbStepColor = color;
  cbRedraw = true;
}
static String cbSize(size_t n) {
  return n < 1024 ? String(n) + " B" : String(n / 1024.0f, 1) + " KB";
}
static bool cbAgentOnline() { return cbLastAgentMs && millis() - cbLastAgentMs < 8000; }

// Barra de progresso dos pedaços (desenho rapido, nao espera a tela se ela estiver ocupada)
static void cbDrawProgress(int done, int total, uint16_t color) {
  if (total <= 0) return;
  if (xSemaphoreTake(spiMutex, pdMS_TO_TICKS(5)) != pdTRUE) return;
  int w = tft.width() - 10;
  int y = tft.height() - 20;
  tft.drawRect(5, y, w, 4, ST77XX_DARKGREY);
  tft.fillRect(6, y + 1, ((w - 2) * done) / total, 2, color);
  xSemaphoreGive(spiMutex);
}

void drawClipboardStatus();

// ---------------- Recepcao: callback -> fila ----------------
struct CbFrame { uint8_t mac[6]; uint8_t len; uint8_t data[250]; };
static QueueHandle_t cbRxQueue = NULL;

void OnClipboardRecv(const esp_now_recv_info_t* info, const uint8_t* data, int len) {
  if (!clipboardMode || !cbRxQueue) return;
  if (len < 4 || len > 250 || data[0] != CB_MAGIC0 || data[1] != CB_MAGIC1) return;
  CbFrame f;
  memcpy(f.mac, info->src_addr, 6);
  f.len = (uint8_t)len;
  memcpy(f.data, data, len);
  xQueueSend(cbRxQueue, &f, 0); // fila cheia: descarta (o reenvio cobre)
}

// ---------------- Buffers (alocados uma vez) ----------------
static uint8_t* cbTxBuf = NULL;    // mensagem sendo enviada
static uint8_t* cbPendBuf = NULL;  // proxima mensagem (a mais nova vence)
static uint8_t* cbRxBuf = NULL;    // mensagem sendo montada
static char*    cbB64 = NULL;      // base64 para a serial (entrada e saida)
static char*    cbLine = NULL;     // linha vinda da serial
static const size_t CB_B64_MAX = ((CB_MAX_MSG + 2) / 3) * 4 + 8;
static const size_t CB_LINE_MAX = CB_B64_MAX + 16;

// ---------------- Pareamento (X25519) ----------------
static mbedtls_ecp_group cbGrp;
static mbedtls_mpi       cbD;
static mbedtls_ecp_point cbQ;
static uint8_t cbMyPub[32];
static bool cbKeyReady = false;
static bool cbPairing = false;
static unsigned long cbPairUntil = 0, cbPairDoneAt = 0, cbLastBeacon = 0;

static int cbRng(void*, unsigned char* out, size_t len) { esp_fill_random(out, len); return 0; }

static void cbFreeKeypair() {
  if (!cbKeyReady) return;
  mbedtls_ecp_group_free(&cbGrp);
  mbedtls_mpi_free(&cbD);
  mbedtls_ecp_point_free(&cbQ);
  cbKeyReady = false;
}

static bool cbMakeKeypair() {
  cbFreeKeypair();
  mbedtls_ecp_group_init(&cbGrp);
  mbedtls_mpi_init(&cbD);
  mbedtls_ecp_point_init(&cbQ);
  cbKeyReady = true;
  if (mbedtls_ecp_group_load(&cbGrp, MBEDTLS_ECP_DP_CURVE25519) != 0) { cbFreeKeypair(); return false; }
  if (mbedtls_ecdh_gen_public(&cbGrp, &cbD, &cbQ, cbRng, NULL) != 0) { cbFreeKeypair(); return false; }
  if (mbedtls_mpi_write_binary_le(&cbQ.MBEDTLS_PRIVATE(X), cbMyPub, 32) != 0) { cbFreeKeypair(); return false; }
  return true;
}

static void cbHash(const uint8_t* a, size_t alen, const char* label, uint8_t out[32]) {
  uint8_t buf[64];
  size_t llen = strlen(label);
  memcpy(buf, a, alen);
  memcpy(buf + alen, label, llen);
  mbedtls_sha256(buf, alen + llen, out, 0);
}

// Chave do par (LMK) e codigo de conferencia a partir da chave publica do outro lado.
static bool cbDerive(const uint8_t peerPub[32], uint8_t lmk[16], uint16_t& code) {
  if (!cbKeyReady) return false;
  mbedtls_ecp_point qp;
  mbedtls_mpi z;
  mbedtls_ecp_point_init(&qp);
  mbedtls_mpi_init(&z);
  bool ok = mbedtls_mpi_read_binary_le(&qp.MBEDTLS_PRIVATE(X), peerPub, 32) == 0
         && mbedtls_mpi_lset(&qp.MBEDTLS_PRIVATE(Z), 1) == 0
         && mbedtls_ecdh_compute_shared(&cbGrp, &z, &qp, &cbD, cbRng, NULL) == 0;
  uint8_t shared[32];
  if (ok) ok = mbedtls_mpi_write_binary_le(&z, shared, 32) == 0;
  if (ok) {
    uint8_t h[32];
    cbHash(shared, 32, "ESPKey-clip-lmk", h);
    memcpy(lmk, h, 16);
    cbHash(shared, 32, "ESPKey-clip-code", h);
    code = (uint16_t)(((h[0] << 8) | h[1]) % 10000);
  }
  memset(shared, 0, sizeof(shared));
  mbedtls_ecp_point_free(&qp);
  mbedtls_mpi_free(&z);
  return ok;
}

static String cbMacStr(const uint8_t* m) {
  char s[18];
  snprintf(s, sizeof(s), "%02X:%02X:%02X:%02X:%02X:%02X", m[0], m[1], m[2], m[3], m[4], m[5]);
  return String(s);
}

static void cbLoadPairing() {
  preferences.begin("clip", true);
  cbPaired = preferences.getBytes("peer", cbPeer, 6) == 6 && preferences.getBytes("lmk", cbLmk, 16) == 16;
  cbCode = preferences.getUShort("code", 0);
  preferences.end();
}

static void cbSavePairing() {
  preferences.begin("clip", false);
  preferences.putBytes("peer", cbPeer, 6);
  preferences.putBytes("lmk", cbLmk, 16);
  preferences.putUShort("code", cbCode);
  preferences.end();
}

// Broadcast (pareamento, aberto) + o par (criptografado com a LMK).
static void cbSetupPeers() {
  if (!esp_now_is_peer_exist(broadcastAddress)) {
    esp_now_peer_info_t b = {};
    memcpy(b.peer_addr, broadcastAddress, 6);
    b.channel = CB_CHANNEL;
    b.encrypt = false;
    esp_now_add_peer(&b);
  }
  if (cbPaired) {
    if (esp_now_is_peer_exist(cbPeer)) esp_now_del_peer(cbPeer);
    esp_now_peer_info_t p = {};
    memcpy(p.peer_addr, cbPeer, 6);
    p.channel = CB_CHANNEL;
    p.encrypt = true;
    memcpy(p.lmk, cbLmk, 16);
    esp_now_add_peer(&p);
  }
}

// ---------------- Envio no ar ----------------
static bool cbSendFrame(const uint8_t* mac, const uint8_t* f, size_t len) {
  for (int t = 0; t < 40; t++) {
    esp_err_t r = esp_now_send(mac, f, len);
    if (r == ESP_OK) return true;
    if (r != ESP_ERR_ESPNOW_NO_MEM) return false;
    vTaskDelay(pdMS_TO_TICKS(5)); // fila de envio cheia: espera e tenta de novo
  }
  return false;
}

static void cbHeader(uint8_t* f, CbType type, uint16_t id, uint8_t part, uint8_t total) {
  f[0] = CB_MAGIC0; f[1] = CB_MAGIC1; f[2] = CB_VERSION; f[3] = type;
  f[4] = id & 0xFF; f[5] = id >> 8; f[6] = part; f[7] = total;
}

static void cbSendAck(uint16_t id) {
  uint8_t f[CB_HEADER];
  cbHeader(f, CB_ACK, id, 0, 0);
  cbSendFrame(cbPeer, f, sizeof(f));
}

static void cbSendPairBeacon() {
  uint8_t f[CB_HEADER + 32];
  cbHeader(f, CB_PAIR, 0, 0, 0);
  memcpy(f + CB_HEADER, cbMyPub, 32);
  cbSendFrame(broadcastAddress, f, sizeof(f));
}

// Mensagem em andamento (uma por vez) e a proxima na espera
static bool cbTxActive = false;
static uint16_t cbTxId = 0, cbNextId = 0;
static size_t cbTxLen = 0;
static int cbTxAttempt = 0;
static unsigned long cbTxDeadline = 0;
static bool cbPendActive = false;
static size_t cbPendLen = 0;

static void cbSendAllParts() {
  int total = (int)((cbTxLen + CB_PAYLOAD - 1) / CB_PAYLOAD);
  cbSetStep("Sending " + cbSize(cbTxLen) + (cbTxAttempt ? " try " + String(cbTxAttempt + 1) + "/" + String(CB_MAX_ATTEMPTS) : String("")), ST77XX_CYAN);
  drawClipboardStatus();
  uint8_t f[CB_HEADER + CB_PAYLOAD];
  for (int part = 0; part < total; part++) {
    if (part % 6 == 0 || part == total - 1) cbDrawProgress(part + 1, total, ST77XX_CYAN);
    size_t start = (size_t)part * CB_PAYLOAD;
    size_t n = cbTxLen - start < (size_t)CB_PAYLOAD ? cbTxLen - start : (size_t)CB_PAYLOAD;
    cbHeader(f, CB_DATA, cbTxId, (uint8_t)part, (uint8_t)total);
    memcpy(f + CB_HEADER, cbTxBuf + start, n);
    cbSendFrame(cbPeer, f, CB_HEADER + n);
    vTaskDelay(pdMS_TO_TICKS(3));
  }
  cbTxAttempt++;
  cbTxDeadline = millis() + CB_ACK_TIMEOUT_MS;
  cbSetStep("Waiting confirmation...", ST77XX_CYAN);
}

static void cbStartTx(const uint8_t* data, size_t len) {
  memcpy(cbTxBuf, data, len);
  cbTxLen = len;
  cbTxId = ++cbNextId;
  cbTxAttempt = 0;
  cbTxActive = true;
  cbSendAllParts();
  clipLastActivityMs = millis();
}

// Pedido do agente: envia agora, ou guarda como proxima (a mais nova substitui a que esperava).
static void cbQueueSend(const uint8_t* data, size_t len) {
  if (len == 0) return;
  if (!cbPaired) { Serial.println("ERR not_paired"); cbSetStep("Not paired! Hold 1.5s", ST77XX_RED); return; }
  if (!cbTxActive) { cbStartTx(data, len); return; }
  memcpy(cbPendBuf, data, len);
  cbPendLen = len;
  cbPendActive = true;
  cbSetStep("Next queued: " + cbSize(len), ST77XX_YELLOW);
}

static void cbFinishTx(bool ok) {
  Serial.printf("SENT %u %s\n", cbTxId, ok ? "OK" : "FAIL");
  if (ok) clipSentCount++;
  if (ok) cbSetStep("Delivered " + cbSize(cbTxLen), ST77XX_GREEN);
  else cbSetStep("FAILED: peer silent", ST77XX_RED);
  cbTxActive = false;
  if (cbPendActive) {
    cbPendActive = false;
    cbStartTx(cbPendBuf, cbPendLen);
  }
}

static void cbCheckTxTimeout() {
  if (!cbTxActive || (long)(millis() - cbTxDeadline) < 0) return;
  if (cbTxAttempt < CB_MAX_ATTEMPTS) {
    cbSetStep("No reply, resending", ST77XX_YELLOW);
    cbSendAllParts();
  } else cbFinishTx(false);
}

// ---------------- Recepcao (no laco) ----------------
static bool cbRxActive = false;
static uint16_t cbRxId = 0;
static uint8_t cbRxTotal = 0;
static uint8_t cbRxGot[CB_MAX_PARTS];
static int cbRxGotCount = 0;
static size_t cbRxLen = 0;
static unsigned long cbRxStarted = 0;
static uint16_t cbDoneIds[8] = {0};
static int cbDoneNext = 0;
static bool cbDoneValid[8] = {false};

static bool cbAlreadyDone(uint16_t id) {
  for (int i = 0; i < 8; i++) if (cbDoneValid[i] && cbDoneIds[i] == id) return true;
  return false;
}

static void cbDeliver() {
  size_t olen = 0;
  if (mbedtls_base64_encode((unsigned char*)cbB64, CB_B64_MAX, &olen, cbRxBuf, cbRxLen) == 0) {
    cbB64[olen] = '\0';
    Serial.printf("RECV %u ", cbRxId);
    Serial.println(cbB64);
  }
  cbDoneIds[cbDoneNext] = cbRxId;
  cbDoneValid[cbDoneNext] = true;
  cbDoneNext = (cbDoneNext + 1) % 8;
  clipRecvCount++;
  clipLastActivityMs = millis();
  // Sem o agente no PC, o texto chegou mas nao foi para o clipboard: avisa na tela
  if (cbAgentOnline()) cbSetStep("Received " + cbSize(cbRxLen) + " -> PC", ST77XX_GREEN);
  else cbSetStep("Got " + cbSize(cbRxLen) + ": PC agent OFF!", ST77XX_ORANGE);
}

static void cbOnPairFrame(const CbFrame& f) {
  if (!cbPairing || cbPairDoneAt || f.len < CB_HEADER + 32) return;
  uint8_t lmk[16];
  uint16_t code;
  if (!cbDerive(f.data + CB_HEADER, lmk, code)) return;
  memcpy(cbPeer, f.mac, 6);
  memcpy(cbLmk, lmk, 16);
  cbCode = code;
  cbPaired = true;
  cbSavePairing();
  cbSetupPeers();
  cbPairDoneAt = millis(); // continua anunciando ~3 s para o outro lado tambem terminar
  char codeTxt[32];
  snprintf(codeTxt, sizeof(codeTxt), "PAIRED! Check code %04u", cbCode);
  cbSetStep(codeTxt, ST77XX_GREEN);
  Serial.printf("INFO paired %s code=%04u\n", cbMacStr(cbPeer).c_str(), cbCode);
}

static void cbOnFrame(const CbFrame& f) {
  if (f.len < CB_HEADER || f.data[2] != CB_VERSION) return;
  uint8_t type = f.data[3];
  uint16_t id = f.data[4] | (f.data[5] << 8);
  if (type == CB_PAIR) { cbOnPairFrame(f); return; }
  if (!cbPaired || memcmp(f.mac, cbPeer, 6) != 0) return;  // so o aparelho pareado

  if (type == CB_ACK) {
    if (cbTxActive && id == cbTxId) cbFinishTx(true);
    return;
  }
  if (type != CB_DATA) return;
  uint8_t part = f.data[6], total = f.data[7];
  if (total == 0 || total > CB_MAX_PARTS || part >= total) return;
  if (cbAlreadyDone(id)) { cbSendAck(id); return; }  // repetida: so confirma de novo (sem mudar a tela)

  if (!cbRxActive || id != cbRxId || total != cbRxTotal) {
    cbRxActive = true;
    cbRxId = id;
    cbRxTotal = total;
    cbRxGotCount = 0;
    cbRxLen = 0;
    memset(cbRxGot, 0, sizeof(cbRxGot));
    cbRxStarted = millis();
    cbSetStep("Receiving from peer...", ST77XX_YELLOW);
  }
  if (cbRxGot[part]) return;
  size_t n = f.len - CB_HEADER;
  size_t start = (size_t)part * CB_PAYLOAD;
  if (start + n > CB_MAX_MSG) { cbRxActive = false; return; }
  memcpy(cbRxBuf + start, f.data + CB_HEADER, n);
  cbRxGot[part] = 1;
  cbRxGotCount++;
  if (part == total - 1) cbRxLen = start + n;
  if (cbRxGotCount % 6 == 0 || cbRxGotCount == total) cbDrawProgress(cbRxGotCount, total, ST77XX_YELLOW);
  if (cbRxGotCount == total) {
    cbRxActive = false;
    cbDeliver();
    cbSendAck(id);
  }
}

// ---------------- Serial com o agente ----------------
static size_t cbLineLen = 0;
static bool cbLineOverflow = false;

static void cbHandleLine() {
  cbLine[cbLineLen] = '\0';
  cbLastAgentMs = millis();
  if (strcmp(cbLine, "PING") == 0) {
    Serial.printf("PONG v2 paired=%d code=%04u\n", cbPaired ? 1 : 0, cbCode);
    return;
  }
  if (strncmp(cbLine, "SEND ", 5) == 0) {
    if (!cbPaired) { Serial.println("ERR not_paired"); cbSetStep("Not paired! Hold 1.5s", ST77XX_RED); return; }
    // Decodifica direto no buffer da "proxima mensagem": se nada estiver sendo enviado, ela
    // sai agora; senao fica esperando (e uma mais nova a substitui: no clipboard vale a ultima).
    size_t olen = 0;
    int rc = mbedtls_base64_decode(cbPendBuf, CB_MAX_MSG, &olen, (const unsigned char*)cbLine + 5, cbLineLen - 5);
    if (rc != 0) {
      bool big = rc == MBEDTLS_ERR_BASE64_BUFFER_TOO_SMALL;
      Serial.println(big ? "ERR too_big" : "ERR bad_base64");
      cbSetStep(big ? "PC text too big (>16KB)" : "Bad data from PC", ST77XX_RED);
      return;
    }
    if (olen == 0) return;
    if (!cbTxActive) cbStartTx(cbPendBuf, olen);
    else { cbPendLen = olen; cbPendActive = true; }
    return;
  }
  // Linha comum (teste manual pelo Monitor Serial): envia o texto como esta
  if (cbLineLen > 0) cbQueueSend((const uint8_t*)cbLine, cbLineLen);
}

static void cbReadSerial() {
  while (Serial.available()) {
    char c = Serial.read();
    if (c == '\n') {
      if (cbLineOverflow) { Serial.println("ERR too_big"); cbSetStep("PC text too big (>16KB)", ST77XX_RED); }
      else cbHandleLine();
      cbLineLen = 0;
      cbLineOverflow = false;
    } else if (c != '\r') {
      if (cbLineLen < CB_LINE_MAX - 1) cbLine[cbLineLen++] = c;
      else cbLineOverflow = true;
    }
  }
}

// ---------------- Inicializacao do radio ----------------
void setupESPNowClipboard() {
  WiFi.mode(WIFI_STA);
  WiFi.disconnect();
  esp_wifi_set_channel(CB_CHANNEL, WIFI_SECOND_CHAN_NONE);

  if (!cbRxQueue) cbRxQueue = xQueueCreate(32, sizeof(CbFrame));
  if (esp_now_init() != ESP_OK) {
    drawMessageScreen("ESP-NOW ERROR\nClipboard init failed", ST77XX_RED, -1, 1);
    return;
  }
  esp_now_set_pmk(CB_PMK);
  esp_now_register_recv_cb(OnClipboardRecv);
  cbLoadPairing();
  cbSetupPeers();
}

// ---------------- Tela ----------------
void renderClipboardScreen() {
  if (xSemaphoreTake(spiMutex, portMAX_DELAY) == pdTRUE) {
    tft.fillScreen(ST77XX_BLACK);
    tft.setTextWrap(false);
    tft.setTextSize(1);
    tft.setCursor(5, 5);
    tft.setTextColor(ST77XX_CYAN);
    tft.println("CLIPBOARD BRIDGE v2");
    tft.drawFastHLine(0, 16, tft.width(), ST77XX_DARKGREY);
    tft.drawFastHLine(0, tft.height() - 15, tft.width(), ST77XX_DARKGREY);
    tft.setCursor(5, tft.height() - 11);
    tft.setTextColor(ST77XX_ORANGE);
    tft.println("1.5s:Pair  3s:Exit");
    xSemaphoreGive(spiMutex);
  }
}

void drawClipboardStatus() {
  if (xSemaphoreTake(spiMutex, portMAX_DELAY) == pdTRUE) {
    tft.fillRect(0, 18, tft.width(), tft.height() - 38, ST77XX_BLACK);  // texto; a barra de progresso fica
    tft.setTextSize(1);

    tft.setCursor(5, 20);
    if (cbPairing && !cbPairDoneAt) {
      tft.setTextColor(ST77XX_YELLOW);
      long left = (long)(cbPairUntil - millis()) / 1000;
      tft.printf("PAIRING... %lds", left < 0 ? 0 : left);
    } else if (cbPaired) {
      tft.setTextColor(ST77XX_GREEN);
      tft.printf("Peer %s #%04u", cbMacStr(cbPeer).substring(9).c_str(), cbCode);
    } else {
      tft.setTextColor(ST77XX_RED);
      tft.print("NOT PAIRED");
    }

    tft.setCursor(5, 30);
    tft.setTextColor(ST77XX_WHITE);
    tft.printf("Sent:%lu  Recv:%lu", (unsigned long)clipSentCount, (unsigned long)clipRecvCount);

    tft.setCursor(5, 40);
    bool agentOn = cbAgentOnline();
    tft.setTextColor(agentOn ? ST77XX_GREEN : ST77XX_ORANGE);
    tft.print(agentOn ? "PC agent: ON" : "PC agent: OFF");

    // o que esta acontecendo agora
    tft.setCursor(5, 50);
    tft.setTextColor(cbStepColor);
    tft.print(cbStep);
    xSemaphoreGive(spiMutex);
  }
}

static void cbStartPairing() {
  if (!cbMakeKeypair()) { cbSetStep("Pair: key error", ST77XX_RED); return; }
  cbPairing = true;
  cbPairDoneAt = 0;
  cbPairUntil = millis() + CB_PAIR_WINDOW_MS;
  cbLastBeacon = 0;
  cbSetStep("Now pair the other one", ST77XX_YELLOW);
  Serial.println("INFO pairing");
}

static void cbStepPairing() {
  if (!cbPairing) return;
  unsigned long now = millis();
  if (cbPairDoneAt && now - cbPairDoneAt > 3000) {       // terminou: para de anunciar
    cbPairing = false;
    cbFreeKeypair();
    return;
  }
  if (!cbPairDoneAt && (long)(now - cbPairUntil) >= 0) {  // ninguem respondeu
    cbPairing = false;
    cbFreeKeypair();
    cbSetStep("Pairing timed out", ST77XX_RED);
    Serial.println("INFO pairing_timeout");
    return;
  }
  if (now - cbLastBeacon >= 400) {
    cbLastBeacon = now;
    cbSendPairBeacon();
  }
}

// ---------------- Laco dedicado (chamado no boot; nunca retorna) ----------------
void setupClipboardMode() {
  cbTxBuf = (uint8_t*)malloc(CB_MAX_MSG);
  cbPendBuf = (uint8_t*)malloc(CB_MAX_MSG);
  cbRxBuf = (uint8_t*)malloc(CB_MAX_MSG);
  cbB64 = (char*)malloc(CB_B64_MAX + 1);
  cbLine = (char*)malloc(CB_LINE_MAX);
  if (!cbTxBuf || !cbPendBuf || !cbRxBuf || !cbB64 || !cbLine) {
    drawMessageScreen("CLIPBOARD ERROR\nOut of memory", ST77XX_RED, -1, 1);
    while (true) vTaskDelay(pdMS_TO_TICKS(1000));
  }
  cbNextId = (uint16_t)esp_random();
  renderClipboardScreen();
  Serial.printf("PONG v2 paired=%d code=%04u\n", cbPaired ? 1 : 0, cbCode);

  unsigned long lastDraw = 0;
  while (true) {
    // 1) pacotes recebidos (o callback so os colocou na fila)
    CbFrame f;
    while (xQueueReceive(cbRxQueue, &f, 0) == pdTRUE) cbOnFrame(f);
    if (cbRxActive && millis() - cbRxStarted > 5000) cbRxActive = false;  // mensagem incompleta velha

    // 2) linhas do agente
    cbReadSerial();

    // 3) envio: sem confirmacao no prazo, reenvia; pareamento em andamento
    cbCheckTxTimeout();
    cbStepPairing();

    // 4) tela
    unsigned long now = millis();
    if (now - lastDraw >= 400 || (cbRedraw && now - lastDraw >= 100)) {
      lastDraw = now;
      cbRedraw = false;
      drawClipboardStatus();
    }

    // 5) botao: soltar entre 1,5 e 3 s = parear; segurar 3 s = sair
    if (digitalRead(BUTTON_PIN) == LOW) {
      unsigned long holdStart = millis();
      bool doExit = false;
      int label = -1;
      while (digitalRead(BUTTON_PIN) == LOW) {
        unsigned long elapsed = millis() - holdStart;
        if (elapsed >= 3000) { doExit = true; break; }
        int want = elapsed >= 1500 ? 1 : 0;
        if (xSemaphoreTake(spiMutex, portMAX_DELAY) == pdTRUE) {
          if (want != label) {
            label = want;
            tft.fillRect(0, 18, tft.width(), tft.height() - 34, ST77XX_BLACK);
            tft.setCursor(5, 24);
            tft.setTextColor(want ? ST77XX_YELLOW : ST77XX_WHITE);
            tft.println(want ? "Release: PAIR" : "Hold...");
            tft.setCursor(5, 36);
            tft.setTextColor(ST77XX_RED);
            tft.println("Keep holding: EXIT");
          }
          tft.fillRect(0, 50, (elapsed * tft.width()) / 3000, 6, want ? ST77XX_YELLOW : ST77XX_RED);
          xSemaphoreGive(spiMutex);
        }
        // nao deixa a fila de pacotes encher enquanto o botao esta apertado
        while (xQueueReceive(cbRxQueue, &f, 0) == pdTRUE) cbOnFrame(f);
        vTaskDelay(pdMS_TO_TICKS(30));
      }

      if (doExit) {
        preferences.begin("system", false);
        preferences.putBool("clip_mode", false);
        preferences.end();
        drawMessageScreen("Exiting clipboard...\nRebooting...", ST77XX_GREEN, -1, 1);
        delay(1200);
        ESP.restart();
      }
      if (millis() - holdStart >= 1500) cbStartPairing();
      renderClipboardScreen();
      lastDraw = 0;
    }

    vTaskDelay(pdMS_TO_TICKS(5));
  }
}

#endif
