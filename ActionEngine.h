#ifndef ACTIONENGINE_H
#define ACTIONENGINE_H
#include "Config.h"
#include <ArduinoJson.h>
#include "mbedtls/base64.h"

extern TaskHandle_t macroTaskHandle;
extern String activeMacroJson;
extern void renderDisplay();
extern void renderReceiverScreen();

// Flag global para aborto cooperativo de tarefas de macro
volatile bool macroAbortRequested = false;
int activeLayout = LAYOUT_US;

// --- Buffers GLOBAIS (fora da stack; buffer local estourava a task) ---
static char    g_agentBlock[128];  // Create Agent Direct (Notepad)
static uint8_t g_b64_inbuf[300];   // encode streaming: entrada
static uint8_t g_b64_outbuf[420];  // encode streaming: saida
static char    g_b64_block[210];   // digitacao do b64

// =============================================================
//  FORWARD DECLARATIONS (resolvem a ordem de declaracao)
// =============================================================
void   sendRawKey(uint8_t keycode, uint8_t modifiers);
bool   findBrSymbol(char c, uint8_t &kc, uint8_t &mods);
void   typeStringLayoutSafe(String text, int stepDelay = -1);
void   openCmdTerminal();
void   openPowerShell();
void   openNotepad();
void   runInstallCommand(const char* cmd);
uint8_t getKeyCode(String keyName);
bool   generateB64FileGlobal();
bool   typeB64FileGlobal();
bool   createAgentOffline();  // via base64 + PowerShell
bool   createAgentDirect();   // digita o .py no Notepad

// =============================================================
//  TABELA DE LAYOUT (excecoes BR vs US)
// =============================================================
struct KbKey { char c; uint8_t keycode; uint8_t mods; };
// mods: 0x00 normal, 0x02 Shift, 0x40 AltGr
const KbKey BR_SYMBOLS[] = {
  { '\\', 0x64, 0x00 }, { '|',  0x64, 0x02 },
  { '/',  0x87, 0x00 }, { '?',  0x87, 0x02 },
  { '"',  0x35, 0x02 }, { '\'', 0x35, 0x00 },
  { ':',  0x38, 0x02 }, { ';',  0x38, 0x00 },
  { '[',  0x30, 0x00 }, { ']',  0x31, 0x00 },
  { '{',  0x30, 0x02 }, { '}',  0x31, 0x02 },
};
const int BR_SYMBOLS_N = sizeof(BR_SYMBOLS) / sizeof(BR_SYMBOLS[0]);

const KbKey US_SYMBOLS[] = {
  { '!', 0x1E, 0x02 }, { '@', 0x1F, 0x02 }, { '#', 0x20, 0x02 },
  { '$', 0x21, 0x02 }, { '%', 0x22, 0x02 }, { '^', 0x23, 0x02 },
  { '&', 0x24, 0x02 }, { '*', 0x25, 0x02 }, { '(', 0x26, 0x02 },
  { ')', 0x27, 0x02 },
  { '-', 0x2D, 0x00 }, { '_', 0x2D, 0x02 },
  { '=', 0x2E, 0x00 }, { '+', 0x2E, 0x02 },
  { '[', 0x2F, 0x00 }, { '{', 0x2F, 0x02 },
  { ']', 0x30, 0x00 }, { '}', 0x30, 0x02 },
  { '\\', 0x31, 0x00 }, { '|', 0x31, 0x02 },
  { ';', 0x33, 0x00 }, { ':', 0x33, 0x02 },
  { '\'', 0x34, 0x00 }, { '"', 0x34, 0x02 },
  { '`', 0x35, 0x00 }, { '~', 0x35, 0x02 },
  { ',', 0x36, 0x00 }, { '<', 0x36, 0x02 },
  { '.', 0x37, 0x00 }, { '>', 0x37, 0x02 },
  { '/', 0x38, 0x00 }, { '?', 0x38, 0x02 },
};
const int US_SYMBOLS_N = sizeof(US_SYMBOLS) / sizeof(US_SYMBOLS[0]);
 
// Procura o simbolo na tabela US. Retorna true se achou (todo simbolo
// imprimivel do teclado US esta aqui).
bool findUsSymbol(char c, uint8_t &kc, uint8_t &mods) {
  for (int i = 0; i < US_SYMBOLS_N; i++) {
    if (US_SYMBOLS[i].c == c) {
      kc = US_SYMBOLS[i].keycode;
      mods = US_SYMBOLS[i].mods;
      return true;
    }
  }
  return false;
}

bool findBrSymbol(char c, uint8_t &kc, uint8_t &mods) {
  if (activeLayout == LAYOUT_BR) {
    for (int i = 0; i < BR_SYMBOLS_N; i++) {
      if (BR_SYMBOLS[i].c == c) {
        kc = BR_SYMBOLS[i].keycode;
        mods = BR_SYMBOLS[i].mods;
        return true;
      }
    }
  }
  return false;
}

//  CAMADA 1 - baixo nivel
// =============================================================
void sendRawKey(uint8_t keycode, uint8_t modifiers) {
  KeyReport report = {0};
  report.modifiers = modifiers;
  report.keys[0] = keycode;
  Keyboard.sendReport(&report);
  vTaskDelay(pdMS_TO_TICKS(12));
  KeyReport empty = {0};
  Keyboard.sendReport(&empty);
  vTaskDelay(pdMS_TO_TICKS(12));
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

uint8_t getKeyCode(String keyName) {
  keyName.trim();
  if (keyName == "KEY_LEFT_CTRL")   return KEY_LEFT_CTRL;
  if (keyName == "KEY_LEFT_SHIFT")  return KEY_LEFT_SHIFT;
  if (keyName == "KEY_LEFT_ALT")    return KEY_LEFT_ALT;
  if (keyName == "KEY_LEFT_GUI")    return KEY_LEFT_GUI;
  if (keyName == "KEY_RIGHT_CTRL")  return KEY_RIGHT_CTRL;
  if (keyName == "KEY_RIGHT_SHIFT") return KEY_RIGHT_SHIFT;
  if (keyName == "KEY_RIGHT_ALT")   return KEY_RIGHT_ALT;
  if (keyName == "KEY_RIGHT_GUI")   return KEY_RIGHT_GUI;
  if (keyName == "KEY_UP_ARROW")    return KEY_UP_ARROW;
  if (keyName == "KEY_DOWN_ARROW")  return KEY_DOWN_ARROW;
  if (keyName == "KEY_LEFT_ARROW")  return KEY_LEFT_ARROW;
  if (keyName == "KEY_RIGHT_ARROW") return KEY_RIGHT_ARROW;
  if (keyName == "KEY_BACKSPACE")   return KEY_BACKSPACE;
  if (keyName == "KEY_TAB")         return KEY_TAB;
  if (keyName == "KEY_RETURN" || keyName == "KEY_ENTER") return KEY_RETURN;
  if (keyName == "KEY_ESC")         return KEY_ESC;
  if (keyName == "KEY_INSERT")      return KEY_INSERT;
  if (keyName == "KEY_DELETE")      return KEY_DELETE;
  if (keyName == "KEY_PAGE_UP")     return KEY_PAGE_UP;
  if (keyName == "KEY_PAGE_DOWN")   return KEY_PAGE_DOWN;
  if (keyName == "KEY_HOME")        return KEY_HOME;
  if (keyName == "KEY_END")         return KEY_END;
  if (keyName == "KEY_CAPS_LOCK")   return KEY_CAPS_LOCK;
  if (keyName == "KEY_F1")  return KEY_F1;   if (keyName == "KEY_F2")  return KEY_F2;
  if (keyName == "KEY_F3")  return KEY_F3;   if (keyName == "KEY_F4")  return KEY_F4;
  if (keyName == "KEY_F5")  return KEY_F5;   if (keyName == "KEY_F6")  return KEY_F6;
  if (keyName == "KEY_F7")  return KEY_F7;   if (keyName == "KEY_F8")  return KEY_F8;
  if (keyName == "KEY_F9")  return KEY_F9;   if (keyName == "KEY_F10") return KEY_F10;
  if (keyName == "KEY_F11") return KEY_F11;  if (keyName == "KEY_F12") return KEY_F12;
  if (keyName.length() == 1) return keyName[0];
  return 0;
}


// v5: letras/digitos por Keyboard.write; TODO simbolo por sendRawKey.
void typeStringLayoutSafe(String text, int stepDelay) {
  int d = (stepDelay < 0) ? globalTypingDelay : stepDelay;
  if (d < 6) d = 6; // piso medio (rapido demais perde, lento demais tb piora)
 
  if (xSemaphoreTake(usbMutex, portMAX_DELAY) == pdTRUE) {
    vTaskDelay(pdMS_TO_TICKS(300));
    for (size_t i = 0; i < text.length(); i++) {
      if (macroAbortRequested) break;
      char c = text[i];
 
      if (c == '\r') { continue; }
      if (c == '\n') { Keyboard.write(KEY_RETURN); vTaskDelay(pdMS_TO_TICKS(d + 8)); continue; }
 
      // Letras, digitos e espaco: Keyboard.write acerta.
      if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
          (c >= '0' && c <= '9') || c == ' ' || c == '\t') {
        Keyboard.write(c);
      } else {
        // Simbolo: sempre sendRawKey (Shift explicito).
        uint8_t kc, mods;
        bool found = false;
        // BR tem prioridade se o layout for BR
        if (activeLayout == LAYOUT_BR) {
          found = findBrSymbol(c, kc, mods);
        }
        // Se nao achou em BR (ou layout e US), usa a tabela US.
        if (!found) {
          found = findUsSymbol(c, kc, mods);
        }
        if (found) {
          sendRawKey(kc, mods);
        }
        // se nao achou em lugar nenhum, ignora (caractere nao imprimivel US)
      }
      vTaskDelay(pdMS_TO_TICKS(d));
    }
    xSemaphoreGive(usbMutex);
  }
}
// =============================================================
//  CAMADA 3 - terminais / editores
// =============================================================
void openCmdTerminal() {
  if (xSemaphoreTake(usbMutex, portMAX_DELAY) == pdTRUE) {
    Keyboard.press(KEY_LEFT_GUI); vTaskDelay(pdMS_TO_TICKS(30));
    Keyboard.press('r');          vTaskDelay(pdMS_TO_TICKS(30));
    Keyboard.releaseAll();
    xSemaphoreGive(usbMutex);
  }
  vTaskDelay(pdMS_TO_TICKS(500));
  typeStringLayoutSafe("cmd\n");
  vTaskDelay(pdMS_TO_TICKS(2000));
}

void openPowerShell() {
  if (xSemaphoreTake(usbMutex, portMAX_DELAY) == pdTRUE) {
    Keyboard.press(KEY_LEFT_GUI); vTaskDelay(pdMS_TO_TICKS(30));
    Keyboard.press('r');          vTaskDelay(pdMS_TO_TICKS(30));
    Keyboard.releaseAll();
    xSemaphoreGive(usbMutex);
  }
  vTaskDelay(pdMS_TO_TICKS(500));
  typeStringLayoutSafe("powershell\n");
  vTaskDelay(pdMS_TO_TICKS(2200));
}

void openNotepad() {
  if (xSemaphoreTake(usbMutex, portMAX_DELAY) == pdTRUE) {
    Keyboard.press(KEY_LEFT_GUI); vTaskDelay(pdMS_TO_TICKS(30));
    Keyboard.press('r');          vTaskDelay(pdMS_TO_TICKS(30));
    Keyboard.releaseAll();
    xSemaphoreGive(usbMutex);
  }
  vTaskDelay(pdMS_TO_TICKS(500));
  typeStringLayoutSafe("notepad\n");
  vTaskDelay(pdMS_TO_TICKS(1500));
}

void runInstallCommand(const char* cmd) {
  openCmdTerminal();
  typeStringLayoutSafe(String(cmd));
}

// =============================================================
//  CAMADA 4 - Create Agent (duas versoes)
// =============================================================

// Le um bloco do agent.py para o buffer global (Direct).
static size_t readAgentBlockGlobal(size_t pos, size_t maxLen) {
  size_t got = 0;
  if (xSemaphoreTake(spiMutex, portMAX_DELAY) == pdTRUE) {
    File f = myFS->open("/agent/agent.py", "r");
    if (f) {
      if (f.seek(pos)) {
        int r = f.read((uint8_t*)g_agentBlock, maxLen);
        if (r > 0) got = (size_t)r;
      }
      f.close();
    }
    xSemaphoreGive(spiMutex);
  }
  return got;
}

// Le um bloco do agent.b64 para o buffer global (Offline).
static size_t readB64BlockGlobal(size_t pos, size_t maxLen) {
  size_t got = 0;
  if (xSemaphoreTake(spiMutex, portMAX_DELAY) == pdTRUE) {
    File f = myFS->open("/agent/agent.b64", "r");
    if (f) {
      if (f.seek(pos)) {
        int r = f.read((uint8_t*)g_b64_block, maxLen);
        if (r > 0) got = (size_t)r;
      }
      f.close();
    }
    xSemaphoreGive(spiMutex);
  }
  return got;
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
  size_t fsize = 0;
  if (xSemaphoreTake(spiMutex, portMAX_DELAY) == pdTRUE) {
    File f = myFS->open("/agent/agent.b64", "r");
    if (f) { fsize = f.size(); f.close(); }
    xSemaphoreGive(spiMutex);
  }
  if (fsize == 0) return false;

  openPowerShell();
  typeStringLayoutSafe("New-Item -ItemType Directory -Force -Path \"$env:USERPROFILE\\ESPKeyAgent\" | Out-Null\n");
  typeStringLayoutSafe("$b64 = \"");

  size_t pos = 0;
  while (pos < fsize) {
    if (macroAbortRequested) break;
    size_t want = (fsize - pos < 200) ? (fsize - pos) : 200;
    size_t got = readB64BlockGlobal(pos, want);
    if (got == 0) break;
    g_b64_block[got] = '\0';
    typeStringLayoutSafe(String(g_b64_block));
    pos += got;
    if (xSemaphoreTake(spiMutex, portMAX_DELAY) == pdTRUE) {
      int pct = (int)((pos * 100) / fsize);
      tft.fillRect(0, 40, tft.width(), 12, ST77XX_BLACK);
      tft.setCursor(5, 42); tft.setTextColor(ST77XX_CYAN); tft.setTextSize(1);
      tft.printf("Typing: %d%%", pct);
      xSemaphoreGive(spiMutex);
    }
    vTaskDelay(pdMS_TO_TICKS(15));
  }

  typeStringLayoutSafe("\"\n");
  typeStringLayoutSafe("[IO.File]::WriteAllBytes(\"$env:USERPROFILE\\ESPKeyAgent\\agent.py\",[Convert]::FromBase64String($b64))\n");
  typeStringLayoutSafe("(Get-Item \"$env:USERPROFILE\\ESPKeyAgent\\agent.py\").Length\n");
  return true;
}

// Create Agent OFFLINE: base64 do SD -> PowerShell.
bool createAgentOffline() {
  isDebugging = true;
  drawMessageScreen("Encoding to SD...", ST77XX_CYAN, -1, 1);
  delay(500);
  if (!generateB64FileGlobal()) {
    drawMessageScreen("FAIL: encode", ST77XX_RED, -1, 1);
    delay(2500); isDebugging = false; return false;
  }
  drawMessageScreen("Typing base64...\nCheck size at end!", ST77XX_CYAN, -1, 1);
  delay(800);
  bool ok = typeB64FileGlobal();
  drawMessageScreen(ok ? "Done!\nVerifique o tamanho\nno PowerShell" : "FAIL",
                    ok ? ST77XX_GREEN : ST77XX_RED, -1, 1);
  delay(4000);
  isDebugging = false;
  return ok;
}

// Create Agent DIRECT: digita o .py no Notepad (salvar manual).
bool createAgentDirect() {
  isDebugging = true;
  size_t fsize = 0;
  if (xSemaphoreTake(spiMutex, portMAX_DELAY) == pdTRUE) {
    File f = myFS->open("/agent/agent.py", "r");
    if (f) { fsize = f.size(); f.close(); }
    xSemaphoreGive(spiMutex);
  }
  if (fsize == 0) {
    drawMessageScreen("agent.py\nausente/vazio", ST77XX_RED, -1, 1);
    delay(2500); isDebugging = false; return false;
  }
  drawMessageScreen("Abrindo Notepad...\nNAO use auto-indent!", ST77XX_CYAN, -1, 1);
  delay(1000);
  openNotepad();

  size_t pos = 0;
  while (pos < fsize) {
    if (macroAbortRequested) break;
    size_t want = (fsize - pos < 120) ? (fsize - pos) : 120;
    size_t got = readAgentBlockGlobal(pos, want);
    if (got == 0) break;
    g_agentBlock[got] = '\0';
    typeStringLayoutSafe(String(g_agentBlock));
    pos += got;
    if (xSemaphoreTake(spiMutex, portMAX_DELAY) == pdTRUE) {
      int pct = (int)((pos * 100) / fsize);
      tft.fillRect(0, 40, tft.width(), 12, ST77XX_BLACK);
      tft.setCursor(5, 42); tft.setTextColor(ST77XX_CYAN); tft.setTextSize(1);
      tft.printf("Typing: %d%%", pct);
      xSemaphoreGive(spiMutex);
    }
    vTaskDelay(pdMS_TO_TICKS(20));
  }
  drawMessageScreen("Pronto!\nSalve como agent.py", ST77XX_GREEN, -1, 1);
  delay(4000);
  isDebugging = false;
  return true;
}

// =============================================================
//  CAMADA 5 - MOTOR DE MACROS
// =============================================================
void executeCombo(String comboStr) {
  if (xSemaphoreTake(usbMutex, portMAX_DELAY) == pdTRUE) {
    std::vector<uint8_t> pressedKeys;
    int startIdx = 0;
    int plusIdx = comboStr.indexOf('+');
    while (plusIdx != -1) {
      String part = comboStr.substring(startIdx, plusIdx);
      uint8_t code = getKeyCode(part);
      if (code != 0) { Keyboard.press(code); pressedKeys.push_back(code); }
      startIdx = plusIdx + 1;
      plusIdx = comboStr.indexOf('+', startIdx);
    }
    String finalPart = comboStr.substring(startIdx);
    uint8_t code = getKeyCode(finalPart);
    if (code != 0) { Keyboard.press(code); pressedKeys.push_back(code); }
    vTaskDelay(pdMS_TO_TICKS(50));
    for (auto it = pressedKeys.rbegin(); it != pressedKeys.rend(); ++it) {
      Keyboard.release(*it);
    }
    xSemaphoreGive(usbMutex);
  }
}

void executeSingleText(String str, int delayMs) {
  str.replace("\\n", "\n");
  str.replace("\\r", "\r");
  str.replace("\\t", "\t");
  if (xSemaphoreTake(usbMutex, portMAX_DELAY) == pdTRUE) {
    for (size_t i = 0; i < str.length(); i++) {
      if (macroAbortRequested) break;
      if (str[i] == '\n') {
        Keyboard.write(KEY_RETURN);
      }
      else if (str[i] == '@') {
        Keyboard.press(KEY_LEFT_ALT); delay(15);
        Keyboard.press(230); delay(15); Keyboard.release(230); delay(15);
        Keyboard.press(228); delay(15); Keyboard.release(228); delay(15);
        Keyboard.release(KEY_LEFT_ALT); delay(15);
      }
      else {
        Keyboard.write(str[i]);
      }
      vTaskDelay(pdMS_TO_TICKS(delayMs == 0 ? 1 : delayMs));
    }
    xSemaphoreGive(usbMutex);
  }
}

void executeLocalMouseCommand(String mouseCmd) {
  if (xSemaphoreTake(usbMutex, portMAX_DELAY) == pdTRUE) {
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
      if (button == 'L') Mouse.click(MOUSE_LEFT);
      else if (button == 'R') Mouse.click(MOUSE_RIGHT);
    }
    else if (mouseCmd.startsWith("P:")) {
      char button = mouseCmd.charAt(2);
      char state = mouseCmd.charAt(4);
      uint8_t mBtn = (button == 'R') ? MOUSE_RIGHT : MOUSE_LEFT;
      if (state == '1') Mouse.press(mBtn);
      else Mouse.release(mBtn);
    }
    else if (mouseCmd.startsWith("S:")) {
      int scroll = mouseCmd.substring(2).toInt();
      Mouse.move(0, 0, scroll);
    }
    xSemaphoreGive(usbMutex);
  }
}

void executeAltCode(int code) {
  if (xSemaphoreTake(usbMutex, portMAX_DELAY) == pdTRUE) {
    Keyboard.press(KEY_LEFT_ALT);
    vTaskDelay(pdMS_TO_TICKS(15));
    String codeStr = String(code);
    for (size_t i = 0; i < codeStr.length(); i++) {
      char c = codeStr[i];
      uint8_t key = 0;
      if (c == '0') key = 234;
      else if (c >= '1' && c <= '9') key = 224 + (c - '0');
      if (key != 0) {
        Keyboard.press(key);   vTaskDelay(pdMS_TO_TICKS(15));
        Keyboard.release(key); vTaskDelay(pdMS_TO_TICKS(15));
      }
    }
    Keyboard.release(KEY_LEFT_ALT);
    vTaskDelay(pdMS_TO_TICKS(15));
    xSemaphoreGive(usbMutex);
  }
}

void executeStepElement(String element, int delayMs) {
  if (element.startsWith("H:")) {
    executeLocalMouseCommand(element.substring(2));
  }
  else if (element.startsWith("ALT:")) {
    int code = element.substring(4).toInt();
    if (code > 0) executeAltCode(code);
  }
  else if (element.startsWith("HOLD:")) {
    String key = element.substring(5);
    uint8_t code = getKeyCode(key);
    if (code != 0) {
      if (xSemaphoreTake(usbMutex, portMAX_DELAY) == pdTRUE) {
        Keyboard.press(code);
        xSemaphoreGive(usbMutex);
      }
    }
  }
  else if (element.startsWith("RELEASE:")) {
    String key = element.substring(8);
    if (xSemaphoreTake(usbMutex, portMAX_DELAY) == pdTRUE) {
      if (key == "ALL") Keyboard.releaseAll();
      else {
        uint8_t code = getKeyCode(key);
        if (code != 0) Keyboard.release(code);
      }
      xSemaphoreGive(usbMutex);
    }
  }
  else if (element.indexOf('+') != -1) {
    executeCombo(element);
  }
  else {
    uint8_t code = getKeyCode(element);
    if (code != 0 && element.startsWith("KEY_")) {
      if (xSemaphoreTake(usbMutex, portMAX_DELAY) == pdTRUE) {
        Keyboard.press(code);
        vTaskDelay(pdMS_TO_TICKS(50));
        Keyboard.release(code);
        xSemaphoreGive(usbMutex);
      }
    } else {
      executeSingleText(element, delayMs);
    }
  }
}

void macroTask(void *pvParameters) {
  JsonDocument doc;
  DeserializationError error = deserializeJson(doc, activeMacroJson);
  int currentTypingDelay = globalTypingDelay;
  if (error) {
    executeStepElement(activeMacroJson, currentTypingDelay);
    macroTaskHandle = NULL;
    vTaskDelete(NULL);
    return;
  }
  if (doc.is<String>()) {
    executeStepElement(doc.as<String>(), currentTypingDelay);
  }
  else if (doc.is<JsonArray>()) {
    JsonArray arr = doc.as<JsonArray>();
    bool isInfinite = false;
    int loopCount = 1;
    for (JsonVariant val : arr) {
      if (val.is<JsonObject>()) {
        JsonObject obj = val.as<JsonObject>();
        if (obj.containsKey("loop")) {
          if (obj["loop"].is<String>() && obj["loop"].as<String>() == "infinite") isInfinite = true;
          else loopCount = obj["loop"].as<int>();
        }
      }
    }
    int currentLoop = 0;
    while ((isInfinite || currentLoop < loopCount) && !macroAbortRequested) {
      if (xSemaphoreTake(spiMutex, portMAX_DELAY) == pdTRUE) {
        tft.fillRect(0, 52, tft.width(), 24, ST77XX_BLACK);
        tft.setCursor(5, 52);
        tft.setTextSize(1);
        if (isInfinite) {
          tft.setTextColor(ST77XX_CYAN);
          tft.print("Looping: [INFINITE] (");
          tft.print(currentLoop + 1);
          tft.println(")");
        } else {
          tft.setTextColor(ST77XX_MAGENTA);
          tft.print("Loop: ");
          tft.print(currentLoop + 1);
          tft.print(" / ");
          tft.println(loopCount);
        }
        xSemaphoreGive(spiMutex);
      }
      for (JsonVariant val : arr) {
        if (macroAbortRequested) break;
        while (macroPaused && !macroAbortRequested) vTaskDelay(pdMS_TO_TICKS(100));
        if (val.is<String>()) {
          executeStepElement(val.as<String>(), currentTypingDelay);
        }
        else if (val.is<JsonObject>()) {
          JsonObject stepObj = val.as<JsonObject>();
          if (stepObj.containsKey("delay")) {
            vTaskDelay(pdMS_TO_TICKS(stepObj["delay"].as<int>()));
          }
          else if (stepObj.containsKey("delay_random")) {
            JsonArray range = stepObj["delay_random"].as<JsonArray>();
            if (range.size() == 2) {
              int d = random(range[0].as<int>(), range[1].as<int>() + 1);
              vTaskDelay(pdMS_TO_TICKS(d));
            }
          }
          else if (stepObj.containsKey("typing_delay")) {
            currentTypingDelay = stepObj["typing_delay"].as<int>();
          }
        }
      }
      currentLoop++;
      vTaskDelay(pdMS_TO_TICKS(10));
    }
  }
  if (xSemaphoreTake(usbMutex, portMAX_DELAY) == pdTRUE) {
    Keyboard.releaseAll();
    Mouse.release(MOUSE_LEFT);
    Mouse.release(MOUSE_RIGHT);
    xSemaphoreGive(usbMutex);
  }
  macroTaskHandle = NULL;
  macroAbortRequested = false;
  if (remoteLinkMode == LINK_MODE_RECEIVER) renderReceiverScreen();
  else renderDisplay();
  vTaskDelete(NULL);
}

void executeAction(String jsonStr) {
  if (macroTaskHandle != NULL) {
    macroAbortRequested = true;
    int timeout = 0;
    while (macroTaskHandle != NULL && timeout < 50) { vTaskDelay(pdMS_TO_TICKS(10)); timeout++; }
    if (macroTaskHandle != NULL) { vTaskDelete(macroTaskHandle); macroTaskHandle = NULL; }
  }
  activeMacroJson = jsonStr;
  macroPaused = false;
  macroAbortRequested = false;
  if (xSemaphoreTake(spiMutex, portMAX_DELAY) == pdTRUE) {
    tft.fillScreen(ST77XX_BLACK);
    tft.setCursor(5, 30);
    tft.setTextColor(ST77XX_YELLOW);
    tft.setTextSize(1);
    tft.println("RUNNING ASYNC MACRO");
    tft.setTextColor(ST77XX_WHITE);
    tft.println("Press button to Abort.");
    xSemaphoreGive(spiMutex);
  }
  xTaskCreatePinnedToCore(
    macroTask, "macroTask", STACK_SIZE_MACRO, NULL, 1, &macroTaskHandle, 1
  );
}

void stopActiveMacro() {
  if (macroTaskHandle != NULL) {
    macroAbortRequested = true;
    int timeout = 0;
    while (macroTaskHandle != NULL && timeout < 100) { vTaskDelay(pdMS_TO_TICKS(10)); timeout++; }
    if (macroTaskHandle != NULL) { vTaskDelete(macroTaskHandle); macroTaskHandle = NULL; }
    if (xSemaphoreTake(usbMutex, portMAX_DELAY) == pdTRUE) {
      Keyboard.releaseAll();
      Mouse.release(MOUSE_LEFT);
      Mouse.release(MOUSE_RIGHT);
      xSemaphoreGive(usbMutex);
    }
    drawMessageScreen("MACRO ABORTED!\nPanic Cutoff Activated.", ST77XX_RED, 30);
    delay(1200);
    renderDisplay();
  }
}

#endif