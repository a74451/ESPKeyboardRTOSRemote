#ifndef COMMANDS_H
#define COMMANDS_H

// =============================================================
//  Commands.h — Comandos de texto, iguais pela COM (USB) e pelo BLE
// -------------------------------------------------------------
//  Uma linha por comando (a pagina, o agente, o Monitor Serial ou o
//  PowerShell mandam; a resposta volta pelo mesmo caminho):
//
//  Neste PC (teclado/mouse do ESP):
//    T:<texto>   digita            K:<tecla ou combo>  ("KEY_LEFT_CTRL+c")
//    H:<mouse>   M:dx,dy | C:L | P:L:1 | S:n             M:<id>  roda o atalho <id>
//    STOP        para a macro      PING -> PONG v2 mode=<..> paired=<0|1> code=<nnnn>
//    REQ_HASH -> HASH:<n>          REQ_CONFIG -> CFG_START, CFG_PART:<..>, CFG_END | CFG_ERROR
//    RADIO -> RADIO wifi=<0|1> ap=<0|1> ssid=<..> ch=<n> clients=<n> ble=<0|1> init=<0|1> adv=<0|1>
//             phone=<0|1> name=<..> link=<..> heap=<bytes>   (o que esta no ar de verdade)
//
//  No OUTRO PC, pelo link (CONTROLLER/DUPLEX; pareado):
//    SEND <base64> | SENDTXT <texto>   dados para a COM de la (pagina/agente de la)
//    TYPE <texto>  | TYPE64 <base64>   o outro ESP digita
//    RKEY <combo>                      o outro ESP aperta as teclas
//    RMACRO <id>                       o outro ESP roda o atalho <id> DESTE menu
//    PAIR                              entra em pareamento (30 s)
//  Respostas: QUEUED <id> <bytes> | SENT <id> OK | SENT <id> FAIL | SENT <id> REFUSED <motivo>
//             ERR <motivo> | RECV <id> <base64> (dados que chegaram) | INFO <texto>
//  Andamento de macro: STEP <i>/<n> e DONE. Estado do outro ESP (link): PEER online=.. rssi=.. com=.. mode=.. locked=..
//  (depois do PONG e sempre que mudar).
//  Outras linhas (registros do firmware) podem aparecer: quem le ignora o que nao conhece.
// =============================================================

#include "Config.h"
#include "mbedtls/base64.h"

extern BLECharacteristic *pTxCharacteristic;
extern bool deviceConnected;
extern bool bleInitialized;
extern String getLeanJsonString();

// ---------------- Saida ----------------
// Linha de protocolo na COM. Sem ninguem com a porta aberta, nao escreve (nao trava).
void serialProtoLine(const String& s) {
  if (!Serial) return;
  String l = s;
  l += '\n';
  Serial.write((const uint8_t*)l.c_str(), l.length());
}

static void bleProtoLine(const String& s) {
  if (!bleInitialized || !pTxCharacteristic || !deviceConnected) return;
  pTxCharacteristic->setValue(s.c_str());
  pTxCharacteristic->notify();
}

// Para quem estiver conectado (COM e/ou BLE): andamento das macros etc.
void deviceProtoLine(const String& s) {
  serialProtoLine(s);
  bleProtoLine(s);
}

static void cmdReply(uint8_t src, const String& s) {
  if (src == SRC_SERIAL) serialProtoLine(s);
  else bleProtoLine(s);
}

static const char* modeNameOf(int m) {
  switch (m) {
    case LINK_MODE_CONTROLLER: return "CONTROLLER";
    case LINK_MODE_RECEIVER:   return "RECEIVER";
    case LINK_MODE_DUPLEX:     return "DUPLEX";
    default:                   return "OFF";
  }
}
static const char* linkModeName() { return modeNameOf(remoteLinkMode); }

// Estado do outro ESP para a pagina: PEER online=<0|1> rssi=<dBm> com=<0|1> mode=<..> locked=<0|1>
void serialPeerLine() {
  if (remoteLinkMode == LINK_MODE_OFF) return;
  char p[96];
  bool on = linkPeerOnline();
  snprintf(p, sizeof(p), "PEER online=%d rssi=%d com=%d mode=%s locked=%d", on ? 1 : 0, on ? linkPeerRssi() : 0,
           linkPeerCom() ? 1 : 0, on ? modeNameOf(linkPeerMode()) : "?", linkPeerLocked() ? 1 : 0);
  serialProtoLine(p);
}

// ---------------- Lista de atalhos (sincronizacao da pagina) ----------------
void transmitConfig(uint8_t src) {
  bool usb = src == SRC_SERIAL;
  if (xSemaphoreTake(spiMutex, portMAX_DELAY) == pdTRUE) {
    drawBaseScreenLayout(usb ? "USB CONFIG SYNC" : "BLE CONFIG SYNC", ST77XX_YELLOW);
    tft.setCursor(5, 22);
    tft.setTextColor(ST77XX_WHITE);
    tft.println("Reading storage...");
    xSemaphoreGive(spiMutex);
  }

  String content;
  bool ok = false;
  if (xSemaphoreTake(spiMutex, portMAX_DELAY) == pdTRUE) {
    File file = myFS->open(activeConfigPath, "r");
    if (file) {
      file.close();
      content = getLeanJsonString();
      ok = true;
    }
    xSemaphoreGive(spiMutex);
  }
  if (!ok) {
    cmdReply(src, "CFG_ERROR");
    drawMessageScreen("Sync error:\nconfig.json missing", ST77XX_RED, -1, 1);
    delay(1500);
    returnToScreen();
    return;
  }

  cmdReply(src, "CFG_START");
  if (!usb) delay(150);
  int len = content.length();
  int chunk = usb ? 1024 : 100;   // BLE: pacotes pequenos e com pausa
  int total = (len + chunk - 1) / chunk;
  int sent = 0;
  for (int i = 0; i < len; i += chunk) {
    cmdReply(src, "CFG_PART:" + content.substring(i, i + chunk));
    sent++;
    if (sent == total || sent % (usb ? 8 : 4) == 0) {
      if (xSemaphoreTake(spiMutex, pdMS_TO_TICKS(20)) == pdTRUE) {
        tft.fillRect(0, 34, tft.width(), 12, ST77XX_BLACK);
        tft.setCursor(5, 36);
        tft.setTextColor(ST77XX_GREEN);
        tft.printf("Sending %d/%d", sent, total);
        xSemaphoreGive(spiMutex);
      }
    }
    if (!usb) delay(50);
  }
  cmdReply(src, "CFG_END");
  drawMessageScreen("Sync finished!", ST77XX_GREEN, -1, 1);
  delay(usb ? 500 : 1000);
  returnToScreen();
}

// ---------------- Link: erros em texto ----------------
static void replyLinkError(uint8_t src, int err) {
  switch (err) {
    case LINK_ERR_NOT_PAIRED: cmdReply(src, "ERR not_paired"); break;
    case LINK_ERR_NO_LINK:    cmdReply(src, "ERR no_link"); break;
    case LINK_ERR_BUSY:       cmdReply(src, "ERR busy"); break;
    case LINK_ERR_TOO_BIG:    cmdReply(src, "ERR too_big"); break;
    case LINK_ERR_EMPTY:      cmdReply(src, "ERR empty"); break;
    default:                  cmdReply(src, "ERR link"); break;
  }
}

// Decodifica base64 para texto (UTF-8 cru). false = invalido ou grande demais.
static bool decodeB64(const String& b64, String& out, bool& tooBig) {
  tooBig = false;
  size_t maxLen = LINK_MAX_MSG;
  uint8_t* buf = (uint8_t*)malloc(maxLen);
  if (!buf) return false;
  size_t olen = 0;
  int rc = mbedtls_base64_decode(buf, maxLen, &olen, (const unsigned char*)b64.c_str(), b64.length());
  if (rc == MBEDTLS_ERR_BASE64_BUFFER_TOO_SMALL) tooBig = true;
  if (rc == 0) { out = ""; out.concat((const char*)buf, olen); }
  free(buf);
  return rc == 0;
}

static void linkCmd(uint8_t src, uint8_t kind, const String& payload) {
  int err = linkRequest(kind, payload, nullptr);
  if (err != LINK_OK) replyLinkError(src, err);
  // sucesso: a linkTask responde QUEUED e depois SENT
}

static bool menuContent(int id, String& out) {
  bool found = false;
  if (xSemaphoreTake(spiMutex, pdMS_TO_TICKS(500)) == pdTRUE) {
    if (id >= 0 && id < (int)menuDatabase.size() && !menuDatabase[id].isFolder) {
      out = menuDatabase[id].content;
      found = true;
    }
    xSemaphoreGive(spiMutex);
  }
  return found;
}

// Estado real dos radios: ligado na configuracao (wifi/ble) e no ar de verdade (ap/adv)
static String radioStatusLine() {
  char b[220];
  bool wOn = wifiEnabled && remoteLinkMode == LINK_MODE_OFF;
  snprintf(b, sizeof(b), "RADIO wifi=%d ap=%d ssid=%s ch=%d clients=%d ble=%d init=%d adv=%d phone=%d name=%s link=%s heap=%u",
           wOn ? 1 : 0, wifiApOk ? 1 : 0, activeSSID.length() ? activeSSID.c_str() : "-",
           wOn ? (int)WiFi.channel() : 0, wOn ? (int)WiFi.softAPgetStationNum() : 0,
           bleEnabled ? 1 : 0, bleInitialized ? 1 : 0, bleAdvertisingActive() ? 1 : 0, deviceConnected ? 1 : 0,
           bleDeviceName.length() ? bleDeviceName.c_str() : "-", linkModeName(), (unsigned)ESP.getFreeHeap());
  return String(b);
}

// ---------------- Interpretador ----------------
void handleCommand(String msg, uint8_t src) {
  while (msg.length() > 0 && (msg[msg.length() - 1] == '\r' || msg[msg.length() - 1] == '\n')) msg.remove(msg.length() - 1);
  if (msg.length() == 0) return;

  if (msg == "PING") {
    char p[80];
    snprintf(p, sizeof(p), "PONG v2 mode=%s paired=%d code=%04u layout=%s locked=%d",
             linkModeName(), linkIsPaired() ? 1 : 0, linkPairCode(),
             activeLayout == LAYOUT_BR ? "BR" : "US", isDeviceLocked ? 1 : 0);
    cmdReply(src, p);
    if (src == SRC_SERIAL) serialPeerLine();
    return;
  }
  if (msg == "RADIO") { cmdReply(src, radioStatusLine()); return; }
  if (msg == "REQ_HASH") { cmdReply(src, "HASH:" + String(calculateConfigHash())); return; }
  if (msg.indexOf("REQ_CONFIG") != -1) {
    if (src == SRC_BLE) {  // o callback do BLE nao pode demorar: o loop() envia
      BleCommand cmd = CMD_SYNC_CONFIG;
      xQueueSend(bleCommandQueue, &cmd, 0);
    } else {
      transmitConfig(SRC_SERIAL);
    }
    return;
  }
  // Parar: quem para e a tarefa do botao (parar espera a macro terminar e redesenha a tela)
  if (msg == "STOP") {
    stopRequested = true;
    xSemaphoreGive(buttonSemaphore);
    return;
  }

  // Daqui para baixo tudo age em algum PC: bloqueado por PIN, nada passa
  if (isDeviceLocked) { cmdReply(src, "ERR locked"); return; }

  // ----- Neste PC -----
  if (msg.startsWith("M:")) {
    String content;
    if (menuContent(msg.substring(2).toInt(), content)) executeAction(content);
    else cmdReply(src, "ERR no_shortcut");
    return;
  }
  if (msg.startsWith("T:")) { String t = msg.substring(2); if (t.length()) queueText(t); return; }
  if (msg.startsWith("K:")) { queueKey(msg.substring(2)); return; }
  if (msg.startsWith("H:")) { queueMouse(msg.substring(2)); return; }

  // ----- No outro PC (link) -----
  if (msg == "PAIR") {
    if (remoteLinkMode == LINK_MODE_OFF) { cmdReply(src, "ERR no_link"); return; }
    linkStartPairing();
    return;
  }
  if (msg.startsWith("SEND ") || msg.startsWith("TYPE64 ")) {
    bool type = msg.startsWith("TYPE64 ");
    String data;
    bool tooBig;
    if (!decodeB64(msg.substring(type ? 7 : 5), data, tooBig)) { cmdReply(src, tooBig ? "ERR too_big" : "ERR bad_base64"); return; }
    linkCmd(src, type ? LK_TYPE : LK_DATA, data);
    return;
  }
  if (msg.startsWith("SENDTXT ")) { linkCmd(src, LK_DATA, msg.substring(8)); return; }
  if (msg.startsWith("TYPE "))    { linkCmd(src, LK_TYPE, msg.substring(5)); return; }
  if (msg.startsWith("RKEY "))    { linkCmd(src, LK_MACRO, msg.substring(5)); return; }
  if (msg.startsWith("RMACRO ")) {
    String content;
    if (!menuContent(msg.substring(7).toInt(), content)) { cmdReply(src, "ERR no_shortcut"); return; }
    linkCmd(src, LK_MACRO, content);
    return;
  }
  cmdReply(src, "ERR unknown");
}

// ---------------- Leitura da COM ----------------
static char* serLine = NULL;

static void serialTask(void*) {
  size_t len = 0;
  bool overflow = false;
  while (true) {
    while (Serial.available()) {
      char c = Serial.read();
      if (c == '\n') {
        if (overflow) serialProtoLine("ERR too_big");
        else {
          serLine[len] = '\0';
          handleCommand(String(serLine), SRC_SERIAL);
        }
        len = 0;
        overflow = false;
      } else if (c != '\r') {
        if (len < SERIAL_LINE_MAX - 1) serLine[len++] = c;
        else overflow = true;
      }
    }
    vTaskDelay(pdMS_TO_TICKS(5));
  }
}

void startSerialCommands() {
  serLine = (char*)malloc(SERIAL_LINE_MAX);
  if (!serLine) return;
  xTaskCreatePinnedToCore(serialTask, "serialTask", 8192, NULL, 2, NULL, 1);
}

#endif
