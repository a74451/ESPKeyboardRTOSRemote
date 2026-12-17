#ifndef LINKENGINE_H
#define LINKENGINE_H

// =============================================================
//  LinkEngine.h — Link sem fio entre dois ESPKeys (ESP-NOW, pareado)
// -------------------------------------------------------------
//  Modos (System Config > Link):
//    CONTROLLER  envia macros (menu), texto e teclas; recebe so dados p/ a COM
//    RECEIVER    executa/digita o que chega; nao tem menu
//    DUPLEX      os dois papeis ao mesmo tempo (os dois lados enviam e recebem)
//  A antiga "ponte de clipboard" agora e: DUPLEX + agent.py rodando no PC.
//
//  PAREAMENTO (uma vez): os dois aparelhos entram em PAIR com ate 30 s de
//  diferenca. Trocam chaves publicas X25519 por broadcast; cada um calcula a
//  mesma chave secreta (que nunca passa pelo ar). Os dois mostram o mesmo
//  codigo de 4 digitos. O par fica na NVS ("clip", mesmo lugar da versao antiga).
//
//  ENVIO: so para o par (unicast), criptografado pelo ESP-NOW com a chave do
//  par. Mensagem de ate 16 KB em pedacos de 240 bytes; o outro lado responde
//  ACK (aceitou) ou NACK (recusou: bloqueado por PIN / modo nao aceita). Sem
//  resposta em 1,2 s, reenvia a mensagem inteira (ate 3 vezes).
//
//  PACOTE NO AR:
//    [0xC1][0xB0][versao=2][tipo][id lo][id hi][parte][total][dados...]
//    tipo: 1 DADOS (vao para a COM do outro lado)  2 ACK  3 PAREAMENTO
//          4 MACRO (o outro lado executa)  5 DIGITAR (texto literal)  6 NACK
//          7 SINAL DE VIDA (a cada 3 s; dados: [flags: 1 = COM aberta, 2 = bloqueado][modo])
//
//  O callback do radio so copia o pacote para uma fila; todo o resto roda
//  na linkTask. A tarefa do botao e a da serial so fazem pedidos.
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
#include <atomic>

// ---------------- Protocolo ----------------
static const uint8_t LK_MAGIC0 = 0xC1, LK_MAGIC1 = 0xB0, LK_VERSION = 2;
static const int    LK_HEADER   = 8;
static const int    LK_PAYLOAD  = 240;                  // 8 + 240 = 248 <= 250 (limite do ESP-NOW)
static const size_t LK_MAX_MSG  = LINK_MAX_MSG;         // 16 KB
static const int    LK_MAX_PARTS = (LK_MAX_MSG + LK_PAYLOAD - 1) / LK_PAYLOAD;
static const uint8_t LK_CHANNEL = 1;
static const unsigned long LK_ACK_TIMEOUT_MS = 1200;
static const int    LK_MAX_ATTEMPTS = 3;
static const unsigned long LK_PAIR_WINDOW_MS = 30000;
static const size_t LK_B64_MAX = ((LK_MAX_MSG + 2) / 3) * 4 + 32;
// Chave mestre do ESP-NOW (PMK). O segredo de verdade e a chave do par (LMK).
static const uint8_t LK_PMK[16] = {'E','S','P','K','e','y','C','l','i','p','P','M','K','v','0','2'};

// ---------------- Estado do par ----------------
static bool     lkPaired = false;
static uint8_t  lkPeer[6] = {0};
static uint8_t  lkLmk[16] = {0};
static uint16_t lkCode = 0;
static bool     lkReady = false;

bool linkIsPaired() { return lkPaired; }
uint16_t linkPairCode() { return lkCode; }

// ---------------- Etapa atual (tela do RECEIVER / rodape) ----------------
// Escrita e lida SO pela linkTask (sem disputa entre tarefas).
static String   lkStep = "Waiting...";
static uint16_t lkStepColor = ST77XX_DARKGREY;
static bool     lkRedraw = true;
static unsigned long lkFlashAt = 0;      // CONTROLLER/DUPLEX: aviso no rodape por 3 s
static void lkSetStep(const String& s, uint16_t color = ST77XX_WHITE) {
  lkStep = s;
  lkStepColor = color;
  lkRedraw = true;
  lkFlashAt = millis();
}
static String lkSize(size_t n) {
  return n < 1024 ? String(n) + " B" : String(n / 1024.0f, 1) + " KB";
}
volatile uint32_t linkRunCount = 0;      // macros/textos recebidos e executados
volatile bool linkScreenDirty = true;    // RECEIVER: redesenhar o status

// ---------------- Recepcao: callback -> fila ----------------
struct LkFrame { uint8_t mac[6]; uint8_t len; int8_t rssi; uint8_t data[250]; };
static QueueHandle_t lkRxQueue = NULL;

static void OnLinkRecv(const esp_now_recv_info_t* info, const uint8_t* data, int len) {
  if (remoteLinkMode == LINK_MODE_OFF || !lkRxQueue) return;
  if (len < 4 || len > 250 || data[0] != LK_MAGIC0 || data[1] != LK_MAGIC1) return;
  LkFrame f;
  memcpy(f.mac, info->src_addr, 6);
  f.len = (uint8_t)len;
  f.rssi = info->rx_ctrl ? (int8_t)info->rx_ctrl->rssi : 0;
  memcpy(f.data, data, len);
  xQueueSend(lkRxQueue, &f, 0); // fila cheia: descarta (o reenvio cobre)
}

// ---------------- Buffers (alocados uma vez) ----------------
static uint8_t* lkTxBuf = NULL;   // mensagem sendo enviada
static uint8_t* lkRxBuf = NULL;   // mensagem sendo montada
static char*    lkOut = NULL;     // linha "RECV <id> <base64>" para a COM
static String   lkHeld;           // dado recebido sem ninguem lendo a COM (entregue depois)
static uint16_t lkHeldId = 0;

// ---------------- Pareamento (X25519) ----------------
static mbedtls_ecp_group lkGrp;
static mbedtls_mpi       lkD;
static mbedtls_ecp_point lkQ;
static uint8_t lkMyPub[32];
static bool lkKeyReady = false;
static bool lkPairing = false;
static unsigned long lkPairUntil = 0, lkPairDoneAt = 0, lkLastBeacon = 0;
static volatile bool lkPairReq = false, lkPairCancelReq = false;
static volatile int  lkPairState = 0;  // 0 parado, 1 procurando, 2 pareado agora, 3 tempo esgotado

static int lkRng(void*, unsigned char* out, size_t len) { esp_fill_random(out, len); return 0; }

static void lkFreeKeypair() {
  if (!lkKeyReady) return;
  mbedtls_ecp_group_free(&lkGrp);
  mbedtls_mpi_free(&lkD);
  mbedtls_ecp_point_free(&lkQ);
  lkKeyReady = false;
}

static bool lkMakeKeypair() {
  lkFreeKeypair();
  mbedtls_ecp_group_init(&lkGrp);
  mbedtls_mpi_init(&lkD);
  mbedtls_ecp_point_init(&lkQ);
  lkKeyReady = true;
  if (mbedtls_ecp_group_load(&lkGrp, MBEDTLS_ECP_DP_CURVE25519) != 0) { lkFreeKeypair(); return false; }
  if (mbedtls_ecdh_gen_public(&lkGrp, &lkD, &lkQ, lkRng, NULL) != 0) { lkFreeKeypair(); return false; }
  if (mbedtls_mpi_write_binary_le(&lkQ.MBEDTLS_PRIVATE(X), lkMyPub, 32) != 0) { lkFreeKeypair(); return false; }
  return true;
}

static void lkHash(const uint8_t* a, size_t alen, const char* label, uint8_t out[32]) {
  uint8_t buf[64];
  size_t llen = strlen(label);
  memcpy(buf, a, alen);
  memcpy(buf + alen, label, llen);
  mbedtls_sha256(buf, alen + llen, out, 0);
}

// Chave do par (LMK) e codigo de conferencia a partir da chave publica do outro lado.
static bool lkDerive(const uint8_t peerPub[32], uint8_t lmk[16], uint16_t& code) {
  if (!lkKeyReady) return false;
  mbedtls_ecp_point qp;
  mbedtls_mpi z;
  mbedtls_ecp_point_init(&qp);
  mbedtls_mpi_init(&z);
  bool ok = mbedtls_mpi_read_binary_le(&qp.MBEDTLS_PRIVATE(X), peerPub, 32) == 0
         && mbedtls_mpi_lset(&qp.MBEDTLS_PRIVATE(Z), 1) == 0
         && mbedtls_ecdh_compute_shared(&lkGrp, &z, &qp, &lkD, lkRng, NULL) == 0;
  uint8_t shared[32];
  if (ok) ok = mbedtls_mpi_write_binary_le(&z, shared, 32) == 0;
  if (ok) {
    uint8_t h[32];
    lkHash(shared, 32, "ESPKey-clip-lmk", h);   // rotulos da v2: pares ja feitos continuam validos
    memcpy(lmk, h, 16);
    lkHash(shared, 32, "ESPKey-clip-code", h);
    code = (uint16_t)(((h[0] << 8) | h[1]) % 10000);
  }
  memset(shared, 0, sizeof(shared));
  mbedtls_ecp_point_free(&qp);
  mbedtls_mpi_free(&z);
  return ok;
}

static String lkMacStr(const uint8_t* m) {
  char s[18];
  snprintf(s, sizeof(s), "%02X:%02X:%02X:%02X:%02X:%02X", m[0], m[1], m[2], m[3], m[4], m[5]);
  return String(s);
}

static void lkLoadPairing() {
  preferences.begin("clip", true);
  lkPaired = preferences.getBytes("peer", lkPeer, 6) == 6 && preferences.getBytes("lmk", lkLmk, 16) == 16;
  lkCode = preferences.getUShort("code", 0);
  preferences.end();
}

static void lkSavePairing() {
  preferences.begin("clip", false);
  preferences.putBytes("peer", lkPeer, 6);
  preferences.putBytes("lmk", lkLmk, 16);
  preferences.putUShort("code", lkCode);
  preferences.end();
}

// Broadcast (pareamento, aberto) + o par (criptografado com a LMK).
static void lkSetupPeers() {
  if (!esp_now_is_peer_exist(broadcastAddress)) {
    esp_now_peer_info_t b = {};
    memcpy(b.peer_addr, broadcastAddress, 6);
    b.channel = LK_CHANNEL;
    b.encrypt = false;
    esp_now_add_peer(&b);
  }
  if (lkPaired) {
    if (esp_now_is_peer_exist(lkPeer)) esp_now_del_peer(lkPeer);
    esp_now_peer_info_t p = {};
    memcpy(p.peer_addr, lkPeer, 6);
    p.channel = LK_CHANNEL;
    p.encrypt = true;
    memcpy(p.lmk, lkLmk, 16);
    esp_now_add_peer(&p);
  }
}

// ---------------- Envio no ar ----------------
static bool lkSendFrame(const uint8_t* mac, const uint8_t* f, size_t len) {
  for (int t = 0; t < 40; t++) {
    esp_err_t r = esp_now_send(mac, f, len);
    if (r == ESP_OK) return true;
    if (r != ESP_ERR_ESPNOW_NO_MEM) return false;
    vTaskDelay(pdMS_TO_TICKS(5)); // fila de envio cheia: espera e tenta de novo
  }
  return false;
}

static void lkHeader(uint8_t* f, uint8_t type, uint16_t id, uint8_t part, uint8_t total) {
  f[0] = LK_MAGIC0; f[1] = LK_MAGIC1; f[2] = LK_VERSION; f[3] = type;
  f[4] = id & 0xFF; f[5] = id >> 8; f[6] = part; f[7] = total;
}

static void lkSendAck(uint16_t id) {
  uint8_t f[LK_HEADER];
  lkHeader(f, LK_ACK, id, 0, 0);
  lkSendFrame(lkPeer, f, sizeof(f));
}

static void lkSendNack(uint16_t id, uint8_t reason) {
  uint8_t f[LK_HEADER + 1];
  lkHeader(f, LK_NACK, id, 0, 0);
  f[LK_HEADER] = reason;
  lkSendFrame(lkPeer, f, sizeof(f));
}

static void lkSendPairBeacon() {
  uint8_t f[LK_HEADER + 32];
  lkHeader(f, LK_PAIR, 0, 0, 0);
  memcpy(f + LK_HEADER, lkMyPub, 32);
  lkSendFrame(broadcastAddress, f, sizeof(f));
}

// ---------------- O outro ESP: sinal de vida ----------------
static volatile unsigned long lkPeerSeen = 0;   // ultimo pacote dele (millis)
static volatile int8_t  lkPeerRssi = 0;
static volatile uint8_t lkPeerFlags = 0;       // 1 = COM aberta la, 2 = bloqueado por PIN
static volatile uint8_t lkPeerMode = 0;
static volatile bool    lkHelloNow = false;
static unsigned long    lkLastHello = 0;

bool linkPeerOnline() { return lkReady && lkPeerSeen && millis() - lkPeerSeen < 10000; }
int  linkPeerRssi() { return lkPeerRssi; }
int  linkSignalLevel(int rssi) { return rssi >= -60 ? 4 : rssi >= -70 ? 3 : rssi >= -80 ? 2 : 1; }
bool linkPeerCom() { return linkPeerOnline() && (lkPeerFlags & 1); }
bool linkPeerLocked() { return linkPeerOnline() && (lkPeerFlags & 2); }
int  linkPeerMode() { return lkPeerMode; }
void linkHelloSoon() { lkHelloNow = true; }

static void lkSendHello() {
  uint8_t f[LK_HEADER + 2];
  lkHeader(f, LK_HELLO, 0, 0, 0);
  f[LK_HEADER] = (Serial ? 1 : 0) | (isDeviceLocked ? 2 : 0);
  f[LK_HEADER + 1] = (uint8_t)remoteLinkMode;
  lkSendFrame(lkPeer, f, sizeof(f));
}

// ---------------- Pedidos de envio (de qualquer tarefa) ----------------
struct LinkReq { uint8_t kind; uint32_t seq; String* s; };
static QueueHandle_t lkReqQueue = NULL;
static std::atomic<uint32_t> lkSeqNext{1};   // pedidos vem de tarefas diferentes
// Resultado dos ultimos pedidos (por numero): 0 pendente, 2 entregue, 3 sem resposta, 4 recusado
static volatile uint32_t lkResSeq[8] = {0};
static volatile int      lkResVal[8] = {0};
static volatile uint8_t  lkResWhy[8] = {0};

static const char* lkKindName(uint8_t k) {
  return k == LK_MACRO ? "Macro" : k == LK_TYPE ? "Text" : "Data";
}

int linkRequest(uint8_t kind, const String& payload, uint32_t* seqOut) {
  if (!lkReady || !lkReqQueue) return LINK_ERR_NO_LINK;
  if (!lkPaired) return LINK_ERR_NOT_PAIRED;
  if (payload.length() == 0) return LINK_ERR_EMPTY;
  if (payload.length() > LK_MAX_MSG) return LINK_ERR_TOO_BIG;
  LinkReq r;
  r.kind = kind;
  r.seq = lkSeqNext++;
  r.s = new String(payload);
  lkResSeq[r.seq % 8] = r.seq;
  lkResVal[r.seq % 8] = 0;
  if (xQueueSend(lkReqQueue, &r, 0) != pdTRUE) { delete r.s; return LINK_ERR_BUSY; }
  if (seqOut) *seqOut = r.seq;
  return LINK_OK;
}

// 0 pendente, 2 entregue, 3 sem resposta, 4 recusado (why: 1 bloqueado, 2 modo nao aceita)
int linkResult(uint32_t seq, uint8_t* why) {
  if (lkResSeq[seq % 8] != seq) return 3;  // muito antigo
  if (why) *why = lkResWhy[seq % 8];
  return lkResVal[seq % 8];
}

// Mensagem em andamento (uma por vez)
static bool lkTxActive = false;
static uint16_t lkTxId = 0, lkNextId = 0;
static size_t lkTxLen = 0;
static uint8_t lkTxKind = LK_DATA;
static uint32_t lkTxSeq = 0;
static int lkTxAttempt = 0;
static unsigned long lkTxDeadline = 0;

static void lkSendAllParts() {
  int total = (int)((lkTxLen + LK_PAYLOAD - 1) / LK_PAYLOAD);
  uint8_t f[LK_HEADER + LK_PAYLOAD];
  for (int part = 0; part < total; part++) {
    size_t start = (size_t)part * LK_PAYLOAD;
    size_t n = lkTxLen - start < (size_t)LK_PAYLOAD ? lkTxLen - start : (size_t)LK_PAYLOAD;
    lkHeader(f, lkTxKind, lkTxId, (uint8_t)part, (uint8_t)total);
    memcpy(f + LK_HEADER, lkTxBuf + start, n);
    lkSendFrame(lkPeer, f, LK_HEADER + n);
    vTaskDelay(pdMS_TO_TICKS(3));
  }
  lkTxAttempt++;
  lkTxDeadline = millis() + LK_ACK_TIMEOUT_MS;
}

static void lkStartTx(const LinkReq& r) {
  size_t n = r.s->length();
  memcpy(lkTxBuf, r.s->c_str(), n);
  lkTxLen = n;
  lkTxKind = r.kind;
  lkTxSeq = r.seq;
  lkTxId = ++lkNextId;
  lkTxAttempt = 0;
  lkTxActive = true;
  lkSetStep("Sending " + lkSize(n) + "...", ST77XX_CYAN);
  serialProtoLine("QUEUED " + String(lkTxId) + " " + String(n));
  lkSendAllParts();
}

// result: 2 entregue, 3 sem resposta, 4 recusado
static void lkFinishTx(int result, uint8_t why = 0) {
  lkTxActive = false;
  lkResWhy[lkTxSeq % 8] = why;
  lkResVal[lkTxSeq % 8] = result;
  // Resposta na COM (agente e pagina): SENT <id> OK | FAIL | REFUSED <motivo>
  if (result == 2) serialProtoLine("SENT " + String(lkTxId) + " OK");
  else if (result == 4) serialProtoLine("SENT " + String(lkTxId) + " REFUSED " + (why == 1 ? "locked" : "mode"));
  else serialProtoLine("SENT " + String(lkTxId) + " FAIL");
  if (result == 2) lkSetStep(String(lkKindName(lkTxKind)) + " delivered", ST77XX_GREEN);
  else if (result == 4) lkSetStep(why == 1 ? "Refused: other locked" : "Refused: other's mode", ST77XX_RED);
  else lkSetStep("No reply from other ESP", ST77XX_RED);
}

static void lkCheckTxTimeout() {
  if (!lkTxActive || (long)(millis() - lkTxDeadline) < 0) return;
  if (lkTxAttempt < LK_MAX_ATTEMPTS) {
    lkSetStep("No reply, resending", ST77XX_YELLOW);
    lkSendAllParts();
  } else lkFinishTx(3);
}

// ---------------- Recepcao (na linkTask) ----------------
static bool lkRxActive = false;
static uint16_t lkRxId = 0;
static uint8_t lkRxTotal = 0, lkRxKind = 0;
static uint8_t lkRxGot[LK_MAX_PARTS];
static int lkRxGotCount = 0;
static size_t lkRxLen = 0;
static unsigned long lkRxStarted = 0;
static uint16_t lkDoneIds[8] = {0};
static int lkDoneNext = 0;
static bool lkDoneValid[8] = {false};

static bool lkAlreadyDone(uint16_t id) {
  for (int i = 0; i < 8; i++) if (lkDoneValid[i] && lkDoneIds[i] == id) return true;
  return false;
}

// Quem aceita o que: DADOS (p/ a COM) qualquer modo; MACRO e DIGITAR so RECEIVER e DUPLEX.
// Devolve 0 = aceita, 1 = bloqueado por PIN, 2 = este modo nao aceita.
static uint8_t lkRefuseReason(uint8_t kind) {
  if (kind == LK_DATA) return 0;
  if (remoteLinkMode != LINK_MODE_RECEIVER && remoteLinkMode != LINK_MODE_DUPLEX) return 2;
  if (isDeviceLocked) return 1;
  return 0;
}

// Entrega na COM: uma linha so ("RECV <id> <base64>"), escrita de uma vez.
// 1 = entregue, 0 = ninguem com a porta aberta (guardar), -1 = escrita cortada (perdida)
static int lkWriteRecv(uint16_t id, const uint8_t* data, size_t len) {
  if (!Serial) return 0;
  int head = snprintf(lkOut, 16, "RECV %u ", id);
  size_t olen = 0;
  if (mbedtls_base64_encode((unsigned char*)lkOut + head, LK_B64_MAX - head - 2, &olen, data, len) != 0) return -1;
  lkOut[head + olen] = '\n';
  size_t total = head + olen + 1;
  size_t w = Serial.write((const uint8_t*)lkOut, total);
  if (w == total) return 1;
  if (w == 0) return 0;
  Serial.write((const uint8_t*)"\n", 1);  // fecha a linha cortada (quem le descarta)
  return -1;
}

static void lkDeliver() {
  lkDoneIds[lkDoneNext] = lkRxId;
  lkDoneValid[lkDoneNext] = true;
  lkDoneNext = (lkDoneNext + 1) % 8;
  if (lkRxKind == LK_DATA) {
    int w = lkWriteRecv(lkRxId, lkRxBuf, lkRxLen);
    if (w == 1) {
      lkSetStep("Got " + lkSize(lkRxLen) + " -> COM", ST77XX_GREEN);
    } else if (w < 0) {
      lkSetStep("COM write failed", ST77XX_RED);
    } else {
      lkHeld = "";
      lkHeld.concat((const char*)lkRxBuf, lkRxLen);
      lkHeldId = lkRxId;
      lkSetStep("Got " + lkSize(lkRxLen) + ": open COM", ST77XX_ORANGE);
    }
    return;
  }
  String s;
  s.concat((const char*)lkRxBuf, lkRxLen);
  linkRunCount = linkRunCount + 1;
  if (lkRxKind == LK_MACRO) {
    queueRemoteMacro(s);
    lkSetStep("Running macro", ST77XX_GREEN);
  } else {
    queueText(s);
    lkSetStep("Typing " + lkSize(lkRxLen), ST77XX_GREEN);
  }
  serialProtoLine(String("INFO remote_") + (lkRxKind == LK_MACRO ? "macro " : "text ") + String(lkRxLen));
}

static void lkOnPairFrame(const LkFrame& f) {
  if (!lkPairing || lkPairDoneAt || f.len < LK_HEADER + 32) return;
  uint8_t lmk[16];
  uint16_t code;
  if (!lkDerive(f.data + LK_HEADER, lmk, code)) return;
  memcpy(lkPeer, f.mac, 6);
  memcpy(lkLmk, lmk, 16);
  lkCode = code;
  lkPaired = true;
  lkSavePairing();
  lkSetupPeers();
  lkPairDoneAt = millis(); // continua anunciando ~3 s para o outro lado tambem terminar
  char codeTxt[32];
  snprintf(codeTxt, sizeof(codeTxt), "PAIRED! Code %04u", lkCode);
  lkSetStep(codeTxt, ST77XX_GREEN);
  char info[64];
  snprintf(info, sizeof(info), "INFO paired %s code=%04u", lkMacStr(lkPeer).c_str(), lkCode);
  serialProtoLine(info);
}

static void lkOnFrame(const LkFrame& f) {
  if (f.len < LK_HEADER || f.data[2] != LK_VERSION) return;
  uint8_t type = f.data[3];
  uint16_t id = f.data[4] | (f.data[5] << 8);
  if (type == LK_PAIR) { lkOnPairFrame(f); return; }
  if (!lkPaired || memcmp(f.mac, lkPeer, 6) != 0) return;  // so o aparelho pareado

  // qualquer pacote do par mostra que ele esta ai (e a forca do sinal)
  bool estavaFora = !linkPeerOnline();
  lkPeerRssi = f.rssi;
  lkPeerSeen = millis();
  if (type == LK_HELLO) {
    if (f.len >= LK_HEADER + 2) { lkPeerFlags = f.data[LK_HEADER]; lkPeerMode = f.data[LK_HEADER + 1]; }
    if (estavaFora) lkHelloNow = true;  // ele acabou de aparecer: responde ja, para os dois saberem logo
    return;
  }

  if (type == LK_ACK) {
    if (lkTxActive && id == lkTxId) lkFinishTx(2);
    return;
  }
  if (type == LK_NACK) {
    if (lkTxActive && id == lkTxId) lkFinishTx(4, f.len > LK_HEADER ? f.data[LK_HEADER] : 2);
    return;
  }
  if (type != LK_DATA && type != LK_MACRO && type != LK_TYPE) return;
  uint8_t part = f.data[6], total = f.data[7];
  if (total == 0 || total > LK_MAX_PARTS || part >= total) return;
  if (lkAlreadyDone(id)) { lkSendAck(id); return; }  // repetida: so confirma de novo

  uint8_t why = lkRefuseReason(type);
  if (why) {  // recusa na hora (o outro lado nao fica esperando as 3 tentativas)
    if (part == 0) lkSendNack(id, why);
    return;
  }

  if (!lkRxActive || id != lkRxId || total != lkRxTotal || type != lkRxKind) {
    lkRxActive = true;
    lkRxId = id;
    lkRxTotal = total;
    lkRxKind = type;
    lkRxGotCount = 0;
    lkRxLen = 0;
    memset(lkRxGot, 0, sizeof(lkRxGot));
    lkRxStarted = millis();
    lkSetStep("Receiving...", ST77XX_YELLOW);
  }
  if (lkRxGot[part]) return;
  size_t n = f.len - LK_HEADER;
  size_t start = (size_t)part * LK_PAYLOAD;
  if (start + n > LK_MAX_MSG) { lkRxActive = false; return; }
  memcpy(lkRxBuf + start, f.data + LK_HEADER, n);
  lkRxGot[part] = 1;
  lkRxGotCount++;
  if (part == total - 1) lkRxLen = start + n;
  if (lkRxGotCount == total) {
    lkRxActive = false;
    lkDeliver();
    lkSendAck(id);
  }
}

// ---------------- Pareamento (passo a passo, na linkTask) ----------------
static void lkStartPairing() {
  if (!lkMakeKeypair()) { lkSetStep("Pair: key error", ST77XX_RED); lkPairState = 3; return; }
  lkPairing = true;
  lkPairDoneAt = 0;
  lkPairUntil = millis() + LK_PAIR_WINDOW_MS;
  lkLastBeacon = 0;
  lkSetStep("Pairing: PAIR the other", ST77XX_YELLOW);
  serialProtoLine("INFO pairing");
}

static void lkStepPairing() {
  if (!lkPairing) return;
  unsigned long now = millis();
  if (lkPairDoneAt) {
    if (lkPairState == 1) lkPairState = 2;
    if (now - lkPairDoneAt > 3000) { lkPairing = false; lkFreeKeypair(); }  // para de anunciar
    return;
  }
  if ((long)(now - lkPairUntil) >= 0) {  // ninguem respondeu
    lkPairing = false;
    lkFreeKeypair();
    lkPairState = 3;
    lkSetStep("Pairing timed out", ST77XX_RED);
    serialProtoLine("INFO pairing_timeout");
    return;
  }
  if (now - lkLastBeacon >= 400) {
    lkLastBeacon = now;
    lkSendPairBeacon();
  }
}

void linkStartPairing() { lkPairState = 1; lkPairReq = true; }
void linkCancelPairing() { lkPairCancelReq = true; }
int  linkPairStatus() { return lkPairState; }

// ---------------- Telas ----------------
// Status do RECEIVER (desenhado so pela linkTask, so quando a tela esta livre)
static void lkDrawReceiverStatus() {
  if (splashActive) return;
  if (xSemaphoreTake(spiMutex, pdMS_TO_TICKS(20)) != pdTRUE) return;
  tft.fillRect(0, 18, tft.width(), tft.height() - 34, ST77XX_BLACK);
  tft.setTextSize(1);
  tft.setCursor(5, 21);
  if (lkPairing && !lkPairDoneAt) {
    long left = (long)(lkPairUntil - millis()) / 1000;
    tft.setTextColor(ST77XX_YELLOW);
    tft.printf("PAIRING... %lds", left < 0 ? 0 : left);
  } else if (lkPaired) {
    tft.setTextColor(ST77XX_GREEN);
    tft.printf("Paired #%04u", lkCode);
  } else {
    tft.setTextColor(ST77XX_RED);
    tft.print("NOT PAIRED");
  }
  tft.setCursor(5, 31);
  if (linkPeerOnline()) {
    tft.setTextColor(ST77XX_GREEN);
    tft.print("Other ESP: online ");
    int lvl = linkSignalLevel(lkPeerRssi);
    int x = tft.getCursorX();
    for (int i = 0; i < 4; i++) tft.fillRect(x + i * 3, 31 + 8 - (2 + 2 * i), 2, 2 + 2 * i, i < lvl ? ST77XX_GREEN : ST77XX_DARKGREY);
  } else {
    tft.setTextColor(lkPaired ? ST77XX_ORANGE : ST77XX_DARKGREY);
    tft.print("Other ESP: off / far");
  }
  tft.setCursor(5, 42);
  tft.setTextColor(ST77XX_WHITE);
  tft.printf("Received: %lu", (unsigned long)linkRunCount);
  tft.setCursor(5, 53);
  tft.setTextColor(lkStepColor);
  tft.print(lkStep);
  xSemaphoreGive(spiMutex);
}

// ---------------- Tarefa do link ----------------
static void linkTask(void*) {
  unsigned long lastDraw = 0;
  while (true) {
    LkFrame f;
    if (xQueueReceive(lkRxQueue, &f, pdMS_TO_TICKS(5)) == pdTRUE) {
      lkOnFrame(f);
      while (xQueueReceive(lkRxQueue, &f, 0) == pdTRUE) lkOnFrame(f);
    }
    if (lkRxActive && millis() - lkRxStarted > 5000) lkRxActive = false;  // incompleta e velha

    // Pedidos de envio (botao, COM)
    LinkReq r;
    if (!lkTxActive && xQueueReceive(lkReqQueue, &r, 0) == pdTRUE) {
      if (lkPaired) lkStartTx(r);
      else lkResVal[r.seq % 8] = 3;
      delete r.s;
    }
    if (lkPairReq) { lkPairReq = false; lkStartPairing(); }
    if (lkPairCancelReq) {
      lkPairCancelReq = false;
      if (lkPairing && !lkPairDoneAt) { lkPairing = false; lkFreeKeypair(); lkSetStep("Pairing cancelled", ST77XX_ORANGE); }
      lkPairState = 0;
    }
    lkCheckTxTimeout();
    lkStepPairing();

    // sinal de vida para o par: a cada 3 s, ou ja (quando ele aparece ou a COM daqui muda)
    if (lkPaired && !lkPairing && (lkHelloNow || millis() - lkLastHello >= 3000)) {
      lkHelloNow = false;
      lkLastHello = millis();
      lkSendHello();
    }

    // Dado recebido quando ninguem lia a COM: entrega assim que alguem abrir a porta
    if (lkHeld.length() && Serial) {
      int w = lkWriteRecv(lkHeldId, (const uint8_t*)lkHeld.c_str(), lkHeld.length());
      if (w != 0) {
        lkHeld = "";
        lkSetStep(w > 0 ? "Delivered to COM" : "COM write failed", w > 0 ? ST77XX_GREEN : ST77XX_RED);
      }
    }

    // Tela: RECEIVER tem status proprio; CONTROLLER/DUPLEX usam o rodape do menu
    unsigned long now = millis();
    if (remoteLinkMode == LINK_MODE_RECEIVER) {
      if (!isHidBusy() && !isTuningSetting && !isDeviceLocked
          && ((lkRedraw || linkScreenDirty) ? now - lastDraw >= 100 : now - lastDraw >= 1000)) {
        lastDraw = now;
        lkRedraw = false;
        linkScreenDirty = false;
        lkDrawReceiverStatus();
      }
    } else if (lkRedraw) {
      // CONTROLLER/DUPLEX: o que aconteceu vira aviso no rodape do menu
      lkRedraw = false;
      if (lkFlashAt) postNotice(lkStep.c_str(), lkStepColor);
    }
  }
}

// ---------------- Inicializacao (boot, com o link ligado) ----------------
void setupLinkMode() {
  WiFi.mode(WIFI_STA);
  WiFi.disconnect();
  esp_wifi_set_channel(LK_CHANNEL, WIFI_SECOND_CHAN_NONE);

  lkRxQueue = xQueueCreate(32, sizeof(LkFrame));
  lkReqQueue = xQueueCreate(4, sizeof(LinkReq));
  lkTxBuf = (uint8_t*)malloc(LK_MAX_MSG);
  lkRxBuf = (uint8_t*)malloc(LK_MAX_MSG);
  lkOut = (char*)malloc(LK_B64_MAX);
  if (!lkRxQueue || !lkReqQueue || !lkTxBuf || !lkRxBuf || !lkOut) {
    drawMessageScreen("LINK ERROR\nOut of memory", ST77XX_RED, -1, 1);
    return;
  }
  if (esp_now_init() != ESP_OK) {
    drawMessageScreen("ESP-NOW ERROR\nLink init failed", ST77XX_RED, -1, 1);
    return;
  }
  esp_now_set_pmk(LK_PMK);
  esp_now_register_recv_cb(OnLinkRecv);
  lkLoadPairing();
  lkSetupPeers();
  lkNextId = (uint16_t)esp_random();
  lkSetStep(lkPaired ? "Ready" : "Not paired yet", lkPaired ? ST77XX_DARKGREY : ST77XX_ORANGE);
  lkFlashAt = 0;
  lkReady = true;
  xTaskCreatePinnedToCore(linkTask, "linkTask", 8192, NULL, 2, NULL, 1);
}

#endif
