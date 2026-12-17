#ifndef ACTIONENGINE_H
#define ACTIONENGINE_H
// =============================================================
//  ActionEngine.h — teclado e mouse USB por UMA fila e UMA tarefa
// -------------------------------------------------------------
//  Quem quer digitar ou mexer o mouse (menu, web, BLE, ESP-NOW,
//  instaladores) so coloca um pedido na fila (queueMacro, queueText,
//  queueKey, queueMouse...). A tarefa hidTask executa um de cada vez.
//  Assim:
//   - callbacks de rede/radio voltam na hora (nao digitam nem esperam);
//   - nada se mistura no USB (TinyUSB nao e thread-safe);
//   - cancelar e limpo: cada pedido tem um numero (geracao); cancelar
//     marca "tudo ate aqui esta cancelado" e o pedido sai sozinho no
//     proximo caractere ou espera. Nenhuma tarefa e morta a forca.
//
//  Digitacao: UMA rotina (typeText) para tudo, ciente do layout
//  (US ou ABNT2, com acentos por tecla morta). Teclas seguradas por
//  HOLD: continuam valendo enquanto se digita.
// =============================================================
#include "Config.h"
#include <ArduinoJson.h>
#include <atomic>
#include <new>
#include "mbedtls/base64.h"

extern void renderDisplay();
extern void renderReceiverScreen();
extern void showFeedbackAndReturn(String message, uint16_t color, int delayTime);

int activeLayout = LAYOUT_US;

// --- Buffers GLOBAIS do Create Agent (fora da stack) ---
static char    g_agentBlock[128];  // Create Agent Direct (Notepad)
static uint8_t g_b64_inbuf[300];   // encode streaming: entrada
static uint8_t g_b64_outbuf[420];  // encode streaming: saida
static char    g_b64_block[210];   // digitacao do b64

// =============================================================
//  FILA E CANCELAMENTO
// =============================================================
enum HidJobType : uint8_t {
  JOB_MACRO,         // JSON de macro (ou texto/tecla solto, como antes)
  JOB_REMOTE_MACRO,  // macro vinda do ESP-NOW (mostra "REMOTE TRIGGERED")
  JOB_TEXT,          // texto literal: sem interpretar KEY_, '+', H: etc.
  JOB_KEY,           // uma tecla pelo nome (KEY_RETURN, BACKSPACE...)
  JOB_MOUSE,         // comando de mouse (M:dx,dy  C:L  P:L:1  S:n)
  JOB_INSTALL_CMD,   // abre o CMD e digita um comando embutido
  JOB_AGENT_DIRECT,  // digita o agent.py no Notepad
  JOB_AGENT_B64      // digita o agent.py em base64 no PowerShell
};

struct HidJob {
  HidJobType type;
  uint32_t gen;        // numero do pedido (para cancelar)
  String payload;      // JSON, texto, nome da tecla ou comando de mouse
  String feedback;     // mensagem no fim (instaladores)
  const char* cmd;     // comando embutido (instaladores)
};

static QueueHandle_t hidQueue = NULL;
static TaskHandle_t hidTaskHandle = NULL;
static std::atomic<uint32_t> hidGenCounter(0);  // ultimo numero entregue
static std::atomic<uint32_t> hidAbortGen(0);    // tudo <= este numero esta cancelado
static volatile uint32_t hidCurrentGen = 0;     // pedido em execucao
static volatile bool hidRunning = false;

// O pedido atual foi cancelado? (checado a cada caractere e em cada espera)
inline bool abortRequested() { return hidCurrentGen <= hidAbortGen.load(); }

// Cancela tudo o que esta na fila e o que estiver rodando.
void cancelAllHid() { hidAbortGen.store(hidGenCounter.load()); }

// Ha algo rodando ou esperando na fila?
bool isHidBusy() {
  return hidRunning || (hidQueue && uxQueueMessagesWaiting(hidQueue) > 0);
}

// Espera em fatias de 20 ms; sai cedo se o pedido for cancelado.
void waitMs(uint32_t ms) {
  while (ms > 0 && !abortRequested()) {
    uint32_t s = ms > 20 ? 20 : ms;
    vTaskDelay(pdMS_TO_TICKS(s));
    ms -= s;
  }
}

static bool enqueueJob(HidJobType type, const String& payload, const char* cmd = nullptr, const String& feedback = "") {
  if (!hidQueue) return false;
  HidJob* j = new (std::nothrow) HidJob();
  if (!j) return false;
  j->type = type;
  j->gen = hidGenCounter.fetch_add(1) + 1;
  j->payload = payload;
  j->feedback = feedback;
  j->cmd = cmd;
  if (xQueueSend(hidQueue, &j, 0) != pdTRUE) { delete j; return false; }
  return true;
}

// =============================================================
//  CAMADA 1 — relatorios HID crus (com teclas seguradas)
// =============================================================
// Estado do que esta "segurado" por HOLD: (vale tambem durante a digitacao)
static uint8_t heldMods = 0;
static uint8_t heldKeys[6] = {0, 0, 0, 0, 0, 0};

static void sendReportWith(uint8_t mods, const uint8_t* extra, int nExtra) {
  KeyReport r = {};
  r.modifiers = heldMods | mods;
  int n = 0;
  for (int i = 0; i < 6 && n < 6; i++) if (heldKeys[i]) r.keys[n++] = heldKeys[i];
  for (int i = 0; i < nExtra && n < 6; i++) if (extra[i]) r.keys[n++] = extra[i];
  if (xSemaphoreTake(usbMutex, portMAX_DELAY) == pdTRUE) {
    Keyboard.sendReport(&r);
    xSemaphoreGive(usbMutex);
  }
}

// Aperta e solta uma tecla (uso HID + modificadores), respeitando o que esta segurado.
void tapUsage(uint8_t usage, uint8_t mods, int gapMs) {
  sendReportWith(mods, &usage, 1);
  vTaskDelay(pdMS_TO_TICKS(8));
  sendReportWith(0, nullptr, 0);
  vTaskDelay(pdMS_TO_TICKS(gapMs < 2 ? 2 : gapMs));
}

// Compatibilidade com o codigo antigo (mesma assinatura)
void sendRawKey(uint8_t keycode, uint8_t modifiers) { tapUsage(keycode, modifiers, 12); }

void releaseAllHid() {
  heldMods = 0;
  memset(heldKeys, 0, sizeof(heldKeys));
  sendReportWith(0, nullptr, 0);
  if (xSemaphoreTake(usbMutex, portMAX_DELAY) == pdTRUE) {
    Mouse.release(MOUSE_LEFT);
    Mouse.release(MOUSE_RIGHT);
    Mouse.release(MOUSE_MIDDLE);
    xSemaphoreGive(usbMutex);
  }
}

// =============================================================
//  CAMADA 2 — nomes de teclas e layouts
// =============================================================
// Modificadores no relatorio HID
static const uint8_t M_CTRL = 0x01, M_SHIFT = 0x02, M_ALT = 0x04, M_GUI = 0x08, M_ALTGR = 0x40;

// Codigos da biblioteca Arduino (KEY_*): >=136 = uso HID + 136; 128..135 = modificador.
// Converte para (uso HID, modificador). ASCII (<128) nao entra aqui.
static bool libCodeToUsage(uint8_t k, uint8_t& usage, uint8_t& mod) {
  usage = 0; mod = 0;
  if (k >= 136) { usage = k - 136; return true; }
  if (k >= 128) { mod = 1 << (k - 128); return true; }
  return false;
}

uint8_t getKeyCode(String keyName) {
  keyName.trim();
  String k = keyName;
  if (k.startsWith("KEY_")) k = k.substring(4);
  k.toUpperCase();
  if (keyName.length() == 1) return keyName[0];   // um caractere: ele mesmo
  if (k == "LEFT_CTRL")   return KEY_LEFT_CTRL;
  if (k == "LEFT_SHIFT")  return KEY_LEFT_SHIFT;
  if (k == "LEFT_ALT")    return KEY_LEFT_ALT;
  if (k == "LEFT_GUI")    return KEY_LEFT_GUI;
  if (k == "RIGHT_CTRL")  return KEY_RIGHT_CTRL;
  if (k == "RIGHT_SHIFT") return KEY_RIGHT_SHIFT;
  if (k == "RIGHT_ALT")   return KEY_RIGHT_ALT;
  if (k == "RIGHT_GUI")   return KEY_RIGHT_GUI;
  if (k == "UP_ARROW"    || k == "UP")    return KEY_UP_ARROW;
  if (k == "DOWN_ARROW"  || k == "DOWN")  return KEY_DOWN_ARROW;
  if (k == "LEFT_ARROW"  || k == "LEFT")  return KEY_LEFT_ARROW;
  if (k == "RIGHT_ARROW" || k == "RIGHT") return KEY_RIGHT_ARROW;
  if (k == "BACKSPACE")   return KEY_BACKSPACE;
  if (k == "TAB")         return KEY_TAB;
  if (k == "RETURN" || k == "ENTER") return KEY_RETURN;
  if (k == "ESC" || k == "ESCAPE")   return KEY_ESC;
  if (k == "INSERT")      return KEY_INSERT;
  if (k == "DELETE" || k == "DEL")   return KEY_DELETE;
  if (k == "PAGE_UP")     return KEY_PAGE_UP;
  if (k == "PAGE_DOWN")   return KEY_PAGE_DOWN;
  if (k == "HOME")        return KEY_HOME;
  if (k == "END")         return KEY_END;
  if (k == "CAPS_LOCK")   return KEY_CAPS_LOCK;
  if (k == "SPACE")       return ' ';
  if (k.length() >= 2 && k[0] == 'F') {
    int n = k.substring(1).toInt();
    if (n >= 1 && n <= 12) return KEY_F1 + (n - 1);
  }
  return 0;
}

// Um toque de tecla (uso HID + modificadores). Texto pode precisar de 2 (tecla morta).
struct Stroke { uint8_t usage; uint8_t mods; };

// Teclado US: caractere ASCII imprimivel -> tecla
static bool usAscii(uint32_t c, Stroke& s) {
  s.mods = 0;
  if (c >= 'a' && c <= 'z') { s.usage = 0x04 + (c - 'a'); return true; }
  if (c >= 'A' && c <= 'Z') { s.usage = 0x04 + (c - 'A'); s.mods = M_SHIFT; return true; }
  if (c >= '1' && c <= '9') { s.usage = 0x1E + (c - '1'); return true; }
  if (c == '0') { s.usage = 0x27; return true; }
  struct { char c; uint8_t u; uint8_t m; } t[] = {
    {' ', 0x2C, 0}, {'!', 0x1E, M_SHIFT}, {'@', 0x1F, M_SHIFT}, {'#', 0x20, M_SHIFT}, {'$', 0x21, M_SHIFT},
    {'%', 0x22, M_SHIFT}, {'^', 0x23, M_SHIFT}, {'&', 0x24, M_SHIFT}, {'*', 0x25, M_SHIFT}, {'(', 0x26, M_SHIFT},
    {')', 0x27, M_SHIFT}, {'-', 0x2D, 0}, {'_', 0x2D, M_SHIFT}, {'=', 0x2E, 0}, {'+', 0x2E, M_SHIFT},
    {'[', 0x2F, 0}, {'{', 0x2F, M_SHIFT}, {']', 0x30, 0}, {'}', 0x30, M_SHIFT}, {'\\', 0x31, 0}, {'|', 0x31, M_SHIFT},
    {';', 0x33, 0}, {':', 0x33, M_SHIFT}, {'\'', 0x34, 0}, {'"', 0x34, M_SHIFT}, {'`', 0x35, 0}, {'~', 0x35, M_SHIFT},
    {',', 0x36, 0}, {'<', 0x36, M_SHIFT}, {'.', 0x37, 0}, {'>', 0x37, M_SHIFT}, {'/', 0x38, 0}, {'?', 0x38, M_SHIFT},
  };
  for (auto& e : t) if ((uint32_t)(uint8_t)e.c == c) { s.usage = e.u; s.mods = e.m; return true; }
  return false;
}

// Teclado ABNT2 (Brasil): o que muda em relacao ao US, mais acentos por tecla morta.
// Devolve quantos toques (1 ou 2) foram preenchidos em out[]; 0 = nao sabe digitar.
static const Stroke DEAD_ACUTE = {0x2F, 0}, DEAD_GRAVE = {0x2F, M_SHIFT};
static const Stroke DEAD_TILDE = {0x34, 0}, DEAD_CIRC = {0x34, M_SHIFT}, DEAD_DIAER = {0x23, M_SHIFT};
static const Stroke KEY_SPACE_STROKE = {0x2C, 0};

static int abnt2(uint32_t c, Stroke out[2]) {
  switch (c) {
    case '\\': out[0] = {0x64, 0}; return 1;
    case '|':  out[0] = {0x64, M_SHIFT}; return 1;
    case '/':  out[0] = {0x87, 0}; return 1;
    case '?':  out[0] = {0x87, M_SHIFT}; return 1;
    case ';':  out[0] = {0x38, 0}; return 1;
    case ':':  out[0] = {0x38, M_SHIFT}; return 1;
    case '[':  out[0] = {0x30, 0}; return 1;
    case '{':  out[0] = {0x30, M_SHIFT}; return 1;
    case ']':  out[0] = {0x31, 0}; return 1;
    case '}':  out[0] = {0x31, M_SHIFT}; return 1;
    case '\'': out[0] = {0x35, 0}; return 1;
    case '"':  out[0] = {0x35, M_SHIFT}; return 1;
    case 0xE7: out[0] = {0x33, 0}; return 1;         // ç
    case 0xC7: out[0] = {0x33, M_SHIFT}; return 1;   // Ç
    // simbolos que no ABNT2 sao teclas mortas: tecla morta + espaco
    case '~':  out[0] = DEAD_TILDE; out[1] = KEY_SPACE_STROKE; return 2;
    case '^':  out[0] = DEAD_CIRC;  out[1] = KEY_SPACE_STROKE; return 2;
    case '`':  out[0] = DEAD_GRAVE; out[1] = KEY_SPACE_STROKE; return 2;
    case 0xB4: out[0] = DEAD_ACUTE; out[1] = KEY_SPACE_STROKE; return 2;  // ´
    case 0xA8: out[0] = DEAD_DIAER; out[1] = KEY_SPACE_STROKE; return 2;  // ¨
  }
  // vogais (e n) acentuadas: tecla morta + letra
  struct { uint16_t c; char base; Stroke dead; } acc[] = {
    {0xE1, 'a', DEAD_ACUTE}, {0xE9, 'e', DEAD_ACUTE}, {0xED, 'i', DEAD_ACUTE}, {0xF3, 'o', DEAD_ACUTE}, {0xFA, 'u', DEAD_ACUTE},
    {0xC1, 'A', DEAD_ACUTE}, {0xC9, 'E', DEAD_ACUTE}, {0xCD, 'I', DEAD_ACUTE}, {0xD3, 'O', DEAD_ACUTE}, {0xDA, 'U', DEAD_ACUTE},
    {0xE0, 'a', DEAD_GRAVE}, {0xE8, 'e', DEAD_GRAVE}, {0xEC, 'i', DEAD_GRAVE}, {0xF2, 'o', DEAD_GRAVE}, {0xF9, 'u', DEAD_GRAVE},
    {0xC0, 'A', DEAD_GRAVE}, {0xC8, 'E', DEAD_GRAVE}, {0xCC, 'I', DEAD_GRAVE}, {0xD2, 'O', DEAD_GRAVE}, {0xD9, 'U', DEAD_GRAVE},
    {0xE2, 'a', DEAD_CIRC},  {0xEA, 'e', DEAD_CIRC},  {0xEE, 'i', DEAD_CIRC},  {0xF4, 'o', DEAD_CIRC},  {0xFB, 'u', DEAD_CIRC},
    {0xC2, 'A', DEAD_CIRC},  {0xCA, 'E', DEAD_CIRC},  {0xCE, 'I', DEAD_CIRC},  {0xD4, 'O', DEAD_CIRC},  {0xDB, 'U', DEAD_CIRC},
    {0xE3, 'a', DEAD_TILDE}, {0xF5, 'o', DEAD_TILDE}, {0xF1, 'n', DEAD_TILDE},
    {0xC3, 'A', DEAD_TILDE}, {0xD5, 'O', DEAD_TILDE}, {0xD1, 'N', DEAD_TILDE},
    {0xE4, 'a', DEAD_DIAER}, {0xEB, 'e', DEAD_DIAER}, {0xEF, 'i', DEAD_DIAER}, {0xF6, 'o', DEAD_DIAER}, {0xFC, 'u', DEAD_DIAER},
    {0xC4, 'A', DEAD_DIAER}, {0xCB, 'E', DEAD_DIAER}, {0xCF, 'I', DEAD_DIAER}, {0xD6, 'O', DEAD_DIAER}, {0xDC, 'U', DEAD_DIAER},
  };
  for (auto& a : acc) {
    if (a.c == c) {
      out[0] = a.dead;
      usAscii((uint8_t)a.base, out[1]);
      return 2;
    }
  }
  // o resto do ASCII e igual ao US (letras, numeros, @ & * ( ) - _ = + , . < > ! # $ %)
  return usAscii(c, out[0]) ? 1 : 0;
}

// Alt + teclado numerico (Windows). Com zero na frente (Alt+0225) usa a tabela Windows-1252.
void typeAltCode(const String& digits, int gapMs) {
  uint8_t pad[10] = {0x62, 0x59, 0x5A, 0x5B, 0x5C, 0x5D, 0x5E, 0x5F, 0x60, 0x61}; // Keypad 0..9
  heldMods |= M_ALT;
  sendReportWith(0, nullptr, 0);
  vTaskDelay(pdMS_TO_TICKS(15));
  for (size_t i = 0; i < digits.length(); i++) {
    char d = digits[i];
    if (d < '0' || d > '9') continue;
    uint8_t u = pad[d - '0'];
    sendReportWith(0, &u, 1);
    vTaskDelay(pdMS_TO_TICKS(15));
    sendReportWith(0, nullptr, 0);
    vTaskDelay(pdMS_TO_TICKS(15));
  }
  heldMods &= ~M_ALT;
  sendReportWith(0, nullptr, 0);
  vTaskDelay(pdMS_TO_TICKS(gapMs));
}
void executeAltCode(int code) { typeAltCode(String(code), 15); }

// Proximo caractere de um texto UTF-8 (avanca i). Bytes invalidos viram '?'.
static uint32_t nextCodepoint(const String& s, size_t& i) {
  uint8_t b = s[i++];
  if (b < 0x80) return b;
  int extra = (b >= 0xF0) ? 3 : (b >= 0xE0) ? 2 : (b >= 0xC0) ? 1 : -1;
  if (extra < 0) return '?';
  uint32_t cp = b & (0x3F >> extra);
  for (int k = 0; k < extra; k++) {
    if (i >= s.length() || (s[i] & 0xC0) != 0x80) return '?';
    cp = (cp << 6) | (s[i++] & 0x3F);
  }
  return cp;
}

// =============================================================
//  CAMADA 3 — a rotina UNICA de digitacao
// =============================================================
// Digita texto UTF-8 no layout escolhido (Sistema > layout). Para no cancelamento.
//   ABNT2: tudo do teclado brasileiro, inclusive acentos (tecla morta).
//   US: ASCII direto; letras acentuadas por Alt+0nnn (so no Windows, NumLock ligado).
void typeText(const String& text, int delayMs = -1) {
  int d = (delayMs < 0) ? globalTypingDelay : delayMs;
  if (d < 6) d = 6;  // piso: rapido demais o PC perde teclas
  size_t i = 0;
  while (i < text.length()) {
    if (abortRequested()) break;
    uint32_t c = nextCodepoint(text, i);
    if (c == '\r') continue;
    if (c == '\n') { tapUsage(0x28, 0, d + 8); continue; }   // Enter
    if (c == '\t') { tapUsage(0x2B, 0, d); continue; }       // Tab
    Stroke st[2];
    int n = 0;
    if (activeLayout == LAYOUT_BR) n = abnt2(c, st);
    else if (usAscii(c, st[0])) n = 1;
    if (n > 0) {
      for (int k = 0; k < n; k++) tapUsage(st[k].usage, st[k].mods, k + 1 < n ? 6 : d);
    } else if (activeLayout == LAYOUT_US && c >= 0xA0 && c <= 0xFF) {
      typeAltCode("0" + String((int)c), d);  // á é ç ... no Windows US
    }
    // outros caracteres (emoji, etc.) sao ignorados
  }
}

// Nome antigo, mesma funcao (instaladores e codigo existente)
void typeStringLayoutSafe(String text, int stepDelay = -1) { typeText(text, stepDelay); }

// =============================================================
//  CAMADA 4 — terminais / editores (rodam DENTRO da hidTask)
// =============================================================
static void winR(const char* program, int waitAfterMs) {
  uint8_t r = 0x15; // 'r'
  sendReportWith(M_GUI, &r, 1);
  vTaskDelay(pdMS_TO_TICKS(30));
  sendReportWith(0, nullptr, 0);
  waitMs(500);
  typeText(String(program) + "\n");
  waitMs(waitAfterMs);
}
void openCmdTerminal() { winR("cmd", 2000); }
void openPowerShell()  { winR("powershell", 2200); }
void openNotepad()     { winR("notepad", 1500); }

void runInstallCommand(const char* cmd) {
  openCmdTerminal();
  if (!abortRequested()) typeText(String(cmd));
}

// Preenche 'want' bytes de um arquivo (lida com leituras parciais).
static size_t fillFromFile(File &f, uint8_t* buf, size_t want) {
  size_t got = 0;
  while (got < want && f.available()) {
    size_t n = f.read(buf + got, want - got);
    if (n == 0) break;
    got += n;
  }
  return got;
}

static size_t readFileBlock(const char* path, size_t pos, char* dst, size_t maxLen) {
  size_t got = 0;
  if (xSemaphoreTake(spiMutex, portMAX_DELAY) == pdTRUE) {
    File f = myFS->open(path, "r");
    if (f) {
      if (f.seek(pos)) {
        int r = f.read((uint8_t*)dst, maxLen);
        if (r > 0) got = (size_t)r;
      }
      f.close();
    }
    xSemaphoreGive(spiMutex);
  }
  return got;
}

static size_t fileSizeOf(const char* path) {
  size_t fsize = 0;
  if (xSemaphoreTake(spiMutex, portMAX_DELAY) == pdTRUE) {
    File f = myFS->open(path, "r");
    if (f) { fsize = f.size(); f.close(); }
    xSemaphoreGive(spiMutex);
  }
  return fsize;
}

static void drawTypingProgress(size_t pos, size_t total) {
  if (xSemaphoreTake(spiMutex, portMAX_DELAY) == pdTRUE) {
    int pct = (int)((pos * 100) / total);
    tft.fillRect(0, 40, tft.width(), 12, ST77XX_BLACK);
    tft.setCursor(5, 42); tft.setTextColor(ST77XX_CYAN); tft.setTextSize(1);
    tft.printf("Typing: %d%%", pct);
    xSemaphoreGive(spiMutex);
  }
}

// Gera /agent/agent.b64 a partir de /agent/agent.py (streaming, buffers globais).
bool generateB64FileGlobal() {
  bool ok = false;
  if (xSemaphoreTake(spiMutex, portMAX_DELAY) == pdTRUE) {
    File in = myFS->open("/agent/agent.py", "r");
    if (in) {
      if (myFS->exists("/agent/agent.b64")) myFS->remove("/agent/agent.b64");
      File out = myFS->open("/agent/agent.b64", "w");
      if (out) {
        ok = true;
        while (in.available()) {
          size_t n = fillFromFile(in, g_b64_inbuf, 300);
          if (n == 0) break;
          size_t olen = 0;
          int rc = mbedtls_base64_encode(g_b64_outbuf, sizeof(g_b64_outbuf), &olen, g_b64_inbuf, n);
          if (rc != 0) { ok = false; break; }
          out.write(g_b64_outbuf, olen);
        }
        out.close();
      }
      in.close();
    }
    xSemaphoreGive(spiMutex);
  }
  return ok;
}

// Digita o b64 no PowerShell + verificacao de tamanho no fim.
bool typeB64FileGlobal() {
  size_t fsize = fileSizeOf("/agent/agent.b64");
  if (fsize == 0) return false;

  openPowerShell();
  typeText("New-Item -ItemType Directory -Force -Path \"$env:USERPROFILE\\ESPKeyAgent\" | Out-Null\n");
  typeText("$b64 = \"");

  size_t pos = 0;
  while (pos < fsize && !abortRequested()) {
    size_t want = (fsize - pos < 200) ? (fsize - pos) : 200;
    size_t got = readFileBlock("/agent/agent.b64", pos, g_b64_block, want);
    if (got == 0) break;
    g_b64_block[got] = '\0';
    typeText(String(g_b64_block));
    pos += got;
    drawTypingProgress(pos, fsize);
    waitMs(15);
  }
  if (abortRequested()) return false;
  typeText("\"\n");
  typeText("[IO.File]::WriteAllBytes(\"$env:USERPROFILE\\ESPKeyAgent\\agent.py\",[Convert]::FromBase64String($b64))\n");
  typeText("(Get-Item \"$env:USERPROFILE\\ESPKeyAgent\\agent.py\").Length\n");
  return true;
}

// Create Agent OFFLINE: base64 do SD -> PowerShell.
bool createAgentOffline() {
  isDebugging = true;
  drawMessageScreen("Encoding to SD...", ST77XX_CYAN, -1, 1);
  waitMs(500);
  if (!generateB64FileGlobal()) {
    drawMessageScreen("FAIL: encode", ST77XX_RED, -1, 1);
    waitMs(2500); isDebugging = false; return false;
  }
  drawMessageScreen("Typing base64...\nCheck size at end!", ST77XX_CYAN, -1, 1);
  waitMs(800);
  bool ok = typeB64FileGlobal();
  isDebugging = false;
  return ok;
}

// Create Agent DIRECT: digita o .py no Notepad (salvar manual).
bool createAgentDirect() {
  isDebugging = true;
  size_t fsize = fileSizeOf("/agent/agent.py");
  if (fsize == 0) {
    drawMessageScreen("agent.py\nausente/vazio", ST77XX_RED, -1, 1);
    waitMs(2500); isDebugging = false; return false;
  }
  drawMessageScreen("Abrindo Notepad...\nNAO use auto-indent!", ST77XX_CYAN, -1, 1);
  waitMs(1000);
  openNotepad();

  size_t pos = 0;
  while (pos < fsize && !abortRequested()) {
    size_t want = (fsize - pos < 120) ? (fsize - pos) : 120;
    size_t got = readFileBlock("/agent/agent.py", pos, g_agentBlock, want);
    if (got == 0) break;
    g_agentBlock[got] = '\0';
    typeText(String(g_agentBlock));
    pos += got;
    drawTypingProgress(pos, fsize);
    waitMs(20);
  }
  isDebugging = false;
  return !abortRequested();
}

// =============================================================
//  CAMADA 5 — motor de macros
// =============================================================
// "KEY_LEFT_GUI+r": combinacao so se TODAS as partes forem teclas e houver
// pelo menos um KEY_. Assim "1+1=2" ou "C++" sao digitados como texto.
static bool parseCombo(const String& combo, uint8_t& mods, uint8_t usages[6], int& nUsages) {
  mods = 0; nUsages = 0;
  bool hasKeyName = false;
  int start = 0;
  while (true) {
    int plus = combo.indexOf('+', start);
    String part = (plus == -1) ? combo.substring(start) : combo.substring(start, plus);
    part.trim();
    if (part.length() == 0) return false;
    if (part.startsWith("KEY_")) hasKeyName = true;
    uint8_t code = getKeyCode(part);
    if (code == 0) return false;
    uint8_t u, m;
    if (code < 128) {
      Stroke s;
      if (!usAscii(code >= 'A' && code <= 'Z' ? code + 32 : code, s)) return false;
      u = s.usage; m = 0;  // em combinacao a tecla vale pela posicao (Ctrl+c, Win+r)
    } else if (!libCodeToUsage(code, u, m)) return false;
    mods |= m;
    if (u && nUsages < 6) usages[nUsages++] = u;
    if (plus == -1) break;
    start = plus + 1;
  }
  return hasKeyName;
}

static void executeCombo(uint8_t mods, uint8_t* usages, int n) {
  sendReportWith(mods, usages, n);
  vTaskDelay(pdMS_TO_TICKS(50));
  sendReportWith(0, nullptr, 0);
  vTaskDelay(pdMS_TO_TICKS(20));
}

// Uma tecla pelo nome (KEY_TAB, KEY_F5, BACKSPACE...): aperta e solta.
static bool tapNamedKey(const String& name) {
  uint8_t code = getKeyCode(name);
  if (code == 0) return false;
  uint8_t u, m;
  if (code < 128) {
    Stroke st[2];
    int n = (activeLayout == LAYOUT_BR) ? abnt2(code, st) : (usAscii(code, st[0]) ? 1 : 0);
    for (int k = 0; k < n; k++) tapUsage(st[k].usage, st[k].mods, 20);
    return n > 0;
  }
  if (!libCodeToUsage(code, u, m)) return false;
  sendReportWith(m, u ? &u : nullptr, u ? 1 : 0);
  vTaskDelay(pdMS_TO_TICKS(50));
  sendReportWith(0, nullptr, 0);
  vTaskDelay(pdMS_TO_TICKS(20));
  return true;
}

static void holdKey(const String& name, bool press) {
  uint8_t code = getKeyCode(name);
  if (code == 0) return;
  uint8_t u = 0, m = 0;
  if (code < 128) {
    Stroke s;
    if (!usAscii(code, s)) return;
    u = s.usage;
  } else if (!libCodeToUsage(code, u, m)) return;
  if (press) {
    heldMods |= m;
    if (u) { for (int i = 0; i < 6; i++) if (heldKeys[i] == 0) { heldKeys[i] = u; break; } }
  } else {
    heldMods &= ~m;
    if (u) { for (int i = 0; i < 6; i++) if (heldKeys[i] == u) heldKeys[i] = 0; }
  }
  sendReportWith(0, nullptr, 0);
}

void executeLocalMouseCommand(String mouseCmd) {
  if (xSemaphoreTake(usbMutex, portMAX_DELAY) != pdTRUE) return;
  if (mouseCmd.startsWith("M:")) {
    String coords = mouseCmd.substring(2);
    int commaIdx = coords.indexOf(',');
    if (commaIdx != -1) {
      int dx = coords.substring(0, commaIdx).toInt();
      int dy = coords.substring(commaIdx + 1).toInt();
      Mouse.move(dx, dy, 0);
    }
  } else if (mouseCmd.startsWith("C:")) {
    char button = mouseCmd.charAt(2);
    if (button == 'L') Mouse.click(MOUSE_LEFT);
    else if (button == 'R') Mouse.click(MOUSE_RIGHT);
    else if (button == 'M') Mouse.click(MOUSE_MIDDLE);
  } else if (mouseCmd.startsWith("P:")) {
    char button = mouseCmd.charAt(2);
    char state = mouseCmd.charAt(4);
    uint8_t mBtn = (button == 'R') ? MOUSE_RIGHT : (button == 'M') ? MOUSE_MIDDLE : MOUSE_LEFT;
    if (state == '1') Mouse.press(mBtn);
    else Mouse.release(mBtn);
  } else if (mouseCmd.startsWith("S:")) {
    int scroll = mouseCmd.substring(2).toInt();
    Mouse.move(0, 0, scroll);
  }
  xSemaphoreGive(usbMutex);
}

// Texto de macro: aceita \n \r \t escritos no JSON, depois digita.
void executeSingleText(String str, int delayMs) {
  str.replace("\\n", "\n");
  str.replace("\\r", "\r");
  str.replace("\\t", "\t");
  typeText(str, delayMs);
}

void executeStepElement(String element, int delayMs) {
  if (element.startsWith("H:")) {
    executeLocalMouseCommand(element.substring(2));
  } else if (element.startsWith("ALT:")) {
    String digits = element.substring(4);
    digits.trim();
    if (digits.length() > 0) typeAltCode(digits, 15);
  } else if (element.startsWith("HOLD:")) {
    holdKey(element.substring(5), true);
  } else if (element.startsWith("RELEASE:")) {
    String key = element.substring(8);
    key.trim();
    if (key == "ALL") releaseAllHid();
    else holdKey(key, false);
  } else {
    uint8_t mods, usages[6];
    int n;
    if (element.indexOf('+') > 0 && parseCombo(element, mods, usages, n)) {
      executeCombo(mods, usages, n);
    } else if (element.startsWith("KEY_") && tapNamedKey(element)) {
      // tecla avulsa
    } else {
      executeSingleText(element, delayMs);
    }
  }
}

// ---------- Retorno no display: a etapa atual da macro ----------
// So para macros (texto tecla a tecla da web/BLE nao mexe na tela). Desenho limitado a
// ~8 por segundo e sem esperar: se a tela estiver ocupada, pula (nao atrasa a digitacao).
static bool hidShowSteps = false;
static unsigned long hidLastStepDraw = 0;

static void showStep(const String& text, bool force = false) {
  if (!hidShowSteps) return;
  if (!force && millis() - hidLastStepDraw < 120) return;
  // Andamento para a pagina (COM/BLE): so o contador, nunca o texto (pode ter senha)
  if (text.startsWith("Step ")) {
    int c = text.indexOf(':');
    deviceProtoLine("STEP " + text.substring(5, c > 5 ? c : text.length()));
  }
  if (xSemaphoreTake(spiMutex, pdMS_TO_TICKS(5)) != pdTRUE) return;
  hidLastStepDraw = millis();
  String t = text;
  t.replace("\n", " ");    // quebra de linha real
  t.replace("\\n", " ");   // \n escrito no JSON da macro
  int maxChars = tft.width() / 6 - 1;
  if ((int)t.length() > maxChars) t = t.substring(0, maxChars - 1) + ">";
  tft.fillRect(0, 64, tft.width(), 10, ST77XX_BLACK);
  tft.setCursor(5, 64);
  tft.setTextSize(1);
  tft.setTextColor(ST77XX_GREEN);
  tft.print(t);
  xSemaphoreGive(spiMutex);
}

// Descricao curta de um passo da macro, para a tela
static String describeStep(JsonVariant v) {
  if (v.is<const char*>()) {
    String e = v.as<String>();
    if (e.startsWith("H:")) return "Mouse " + e.substring(2);
    if (e.startsWith("ALT:")) return "Alt code " + e.substring(4);
    if (e.startsWith("HOLD:") || e.startsWith("RELEASE:")) return e;
    if (e.startsWith("KEY_")) return e.substring(4);
    return "Type \"" + e + "\"";
  }
  if (v.is<JsonObject>()) {
    if (!v["delay"].isNull()) return "Wait " + String(v["delay"].as<int>()) + " ms";
    if (!v["delay_random"].isNull()) return "Wait (random)";
    if (!v["typing_delay"].isNull()) return "Speed " + String(v["typing_delay"].as<int>()) + " ms";
    if (!v["loop"].isNull()) return "Loop";
  }
  return "...";
}

static void drawMacroRunning(bool remote) {
  menuOnScreen = false;
  uiEpoch = uiEpoch + 1;
  if (xSemaphoreTake(spiMutex, portMAX_DELAY) == pdTRUE) {
    tft.fillScreen(ST77XX_BLACK);
    tft.setCursor(5, 30);
    tft.setTextColor(ST77XX_YELLOW);
    tft.setTextSize(1);
    tft.println(remote ? "REMOTE TRIGGERED!" : "RUNNING ASYNC MACRO");
    tft.setTextColor(ST77XX_WHITE);
    tft.println("Press button to Abort.");
    xSemaphoreGive(spiMutex);
  }
}

static void runMacroJson(const String& json) {
  JsonDocument doc;
  DeserializationError error = deserializeJson(doc, json);
  int currentTypingDelay = globalTypingDelay;
  if (error) { showStep("Run: " + json, true); executeStepElement(json, currentTypingDelay); return; }
  if (doc.is<const char*>()) { showStep("Run: " + doc.as<String>(), true); executeStepElement(doc.as<String>(), currentTypingDelay); return; }
  if (!doc.is<JsonArray>()) return;

  JsonArray arr = doc.as<JsonArray>();
  bool isInfinite = false;
  int loopCount = 1;
  for (JsonVariant val : arr) {
    if (val.is<JsonObject>() && !val["loop"].isNull()) {
      if (val["loop"].is<const char*>() && val["loop"].as<String>() == "infinite") isInfinite = true;
      else loopCount = val["loop"].as<int>();
    }
  }
  int currentLoop = 0;
  while ((isInfinite || currentLoop < loopCount) && !abortRequested()) {
    if (xSemaphoreTake(spiMutex, portMAX_DELAY) == pdTRUE) {
      tft.fillRect(0, 52, tft.width(), 24, ST77XX_BLACK);
      tft.setCursor(5, 52);
      tft.setTextSize(1);
      if (isInfinite) {
        tft.setTextColor(ST77XX_CYAN);
        tft.printf("Looping: [INFINITE] (%d)", currentLoop + 1);
      } else {
        tft.setTextColor(ST77XX_MAGENTA);
        tft.printf("Loop: %d / %d", currentLoop + 1, loopCount);
      }
      xSemaphoreGive(spiMutex);
    }
    int stepNum = 0, stepTotal = arr.size();
    for (JsonVariant val : arr) {
      if (abortRequested()) break;
      while (macroPaused && !abortRequested()) vTaskDelay(pdMS_TO_TICKS(100));
      stepNum++;
      showStep("Step " + String(stepNum) + "/" + String(stepTotal) + ": " + describeStep(val), stepNum == 1);
      if (val.is<const char*>()) {
        executeStepElement(val.as<String>(), currentTypingDelay);
      } else if (val.is<JsonObject>()) {
        JsonObject stepObj = val.as<JsonObject>();
        if (!stepObj["delay"].isNull()) {
          waitMs(stepObj["delay"].as<int>());
        } else if (!stepObj["delay_random"].isNull()) {
          JsonArray range = stepObj["delay_random"].as<JsonArray>();
          if (range.size() == 2) waitMs(random(range[0].as<int>(), range[1].as<int>() + 1));
        } else if (!stepObj["typing_delay"].isNull()) {
          currentTypingDelay = stepObj["typing_delay"].as<int>();
        }
      }
    }
    currentLoop++;
    vTaskDelay(pdMS_TO_TICKS(10));
  }
}

static void returnToScreen() {
  if (remoteLinkMode == LINK_MODE_RECEIVER) renderReceiverScreen();
  else renderDisplay();
}

// A tarefa que fala com o USB. Pega um pedido por vez, na ordem.
void hidTask(void* pv) {
  while (true) {
    HidJob* j = nullptr;
    if (xQueueReceive(hidQueue, &j, portMAX_DELAY) != pdTRUE || !j) continue;
    if (j->gen <= hidAbortGen.load()) { delete j; continue; }  // cancelado antes de comecar

    hidCurrentGen = j->gen;
    hidRunning = true;
    switch (j->type) {
      case JOB_MACRO:
      case JOB_REMOTE_MACRO:
        drawMacroRunning(j->type == JOB_REMOTE_MACRO);
        hidShowSteps = true;
        runMacroJson(j->payload);
        hidShowSteps = false;
        releaseAllHid();
        if (abortRequested()) {
          deviceProtoLine("DONE aborted");
          // cancelado: o stopActiveMacro (botao) mostra a mensagem e volta ao menu
        } else {
          deviceProtoLine("DONE ok");
          returnToScreen();
        }
        break;
      case JOB_TEXT:
        typeText(j->payload);
        break;
      case JOB_KEY: {
        // "KEY_LEFT_CTRL+c" = combinacao; senao, uma tecla so
        uint8_t mods, usages[6];
        int n;
        if (j->payload.indexOf('+') > 0 && parseCombo(j->payload, mods, usages, n)) executeCombo(mods, usages, n);
        else tapNamedKey(j->payload);
        break;
      }
      case JOB_MOUSE:
        executeLocalMouseCommand(j->payload);
        break;
      case JOB_INSTALL_CMD:
        runInstallCommand(j->cmd);
        releaseAllHid();
        showFeedbackAndReturn(abortRequested() ? String("Cancelled") : j->feedback, abortRequested() ? ST77XX_ORANGE : ST77XX_GREEN, 1500);
        break;
      case JOB_AGENT_DIRECT: {
        bool ok = createAgentDirect();
        releaseAllHid();
        showFeedbackAndReturn(ok ? "Pronto! Salve como agent.py" : "Cancelled", ok ? ST77XX_GREEN : ST77XX_ORANGE, 2500);
        break;
      }
      case JOB_AGENT_B64: {
        bool ok = createAgentOffline();
        releaseAllHid();
        showFeedbackAndReturn(ok ? "Agent typed" : "agent.py missing / cancelled", ok ? ST77XX_GREEN : ST77XX_RED, 2000);
        break;
      }
    }
    hidRunning = false;
    hidCurrentGen = 0;
    delete j;
  }
}

// Cria a fila (cedo, no setup, antes de qualquer radio) e a tarefa (depois do USB).
void setupHidQueue() {
  if (!hidQueue) hidQueue = xQueueCreate(64, sizeof(HidJob*));
}
void startHidTask() {
  setupHidQueue();
  if (!hidTaskHandle) xTaskCreatePinnedToCore(hidTask, "hidTask", STACK_SIZE_HID, NULL, 2, &hidTaskHandle, 1);
}

// =============================================================
//  API publica (chamada de qualquer tarefa ou callback: nunca bloqueia)
// =============================================================
// Macro do menu/web: substitui o que estiver rodando (como antes).
void executeAction(String jsonStr) { cancelAllHid(); enqueueJob(JOB_MACRO, jsonStr); }
// Macro vinda do radio (ESP-NOW): idem, com tela de "remote".
void queueRemoteMacro(const String& jsonStr) { cancelAllHid(); enqueueJob(JOB_REMOTE_MACRO, jsonStr); }
// Texto literal (web, BLE): entra na fila, na ordem, sem cancelar nada.
bool queueText(const String& text) { return enqueueJob(JOB_TEXT, text); }
bool queueKey(const String& keyName) { return enqueueJob(JOB_KEY, keyName); }
bool queueMouse(const String& cmd) { return enqueueJob(JOB_MOUSE, cmd); }
void queueInstallCommand(const char* cmd, const String& feedback) { cancelAllHid(); enqueueJob(JOB_INSTALL_CMD, "", cmd, feedback); }
void queueAgentDirect() { cancelAllHid(); enqueueJob(JOB_AGENT_DIRECT, ""); }
void queueAgentOffline() { cancelAllHid(); enqueueJob(JOB_AGENT_B64, ""); }

// Botao de panico / recarga: cancela tudo e espera a tarefa ficar livre (sem mata-la).
void stopActiveMacro() {
  if (!isHidBusy()) return;
  cancelAllHid();
  for (int t = 0; t < 200 && isHidBusy(); t++) vTaskDelay(pdMS_TO_TICKS(10));
  releaseAllHid();
  drawMessageScreen("MACRO ABORTED!\nPanic Cutoff Activated.", ST77XX_RED, 30);
  delay(1200);
  returnToScreen(); // no RECEIVER volta para a tela do link, nao para o menu
}

#endif
