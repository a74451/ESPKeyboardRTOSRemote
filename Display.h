#ifndef DISPLAY_H
#define DISPLAY_H

#include "Config.h"
#include "FileSystem.h"
#include "ActionEngine.h" // Inclui o processador de automações
#include <WiFi.h>
#include <functional> // Suporte nativo a expressões lambda de alta performance
#include "qrcode.h"   // gerador de QR code do ESP-IDF (vem com o core esp32)

extern volatile bool linkScreenDirty; // LinkEngine.h: pede redesenho do status do RECEIVER
volatile bool menuOnScreen = false;   // o menu esta na tela (o link pode usar o rodape)
volatile bool menuGoBack = false;     // clique duplo: o clique curto volta um item em vez de avancar
volatile uint32_t uiEpoch = 0;        // muda a cada clique e macro: quem desenhou "por fora" nao redesenha por cima
volatile bool splashActive = false;   // tela "CONNECTED" na frente (nada desenha por cima)
String footerStatusText(int screenW);
void drawFooterStatus(int screenW, int y);

void handleHoldToggle(String title, bool initialState, std::function<void(bool)> onStep, std::function<void(bool)> onRelease);
void handleHoldCycle(String title, int initialState, int maxStates, const String* labels, const uint16_t* colors, std::function<void(int)> onStep, std::function<void(int)> onRelease);
void handleHoldTuner(String title, int initialState, int minVal, int maxVal, String unitLabel, uint16_t activeColor, std::function<void(int)> onStep, std::function<void(int)> onRelease);

// =========================================================================
// --- DECLARAÇÕES PRÉVIAS (Forward Declarations) para o compilador ---
// =========================================================================
void updateRadioMenuTexts();
void resetScroll();
void renderLockScreen();
void renderForgotPinScreen();       
void renderDisplay();
void showFeedbackAndReturn(String message, uint16_t color, int delayTime = 1000);
uint16_t getItemColor(const MenuItem& item);
void drawBaseScreenLayout(String headerText, uint16_t headerColor);
void displayQRCode();
void handleScrollText();
void renderReceiverScreen();
void refreshPinDigits();
void renderProfileList();

// Instancia um Canvas virtual na memória RAM de 145x16 pixels
GFXcanvas16 scrollCanvas(145, 16);

// Variáveis de controle do scroll lateral
int scrollOffset = 0;
unsigned long lastScrollTime = 0;
int scrollState = 0; // 0: Pausa inicial, 1: Deslocando, 2: Pausa final
unsigned long scrollPauseStart = 0;
int lastSelectedId = -99; // Detecta mudança de item selecionado para reiniciar o scroll

const int scrollSpeed = 60;          // Velocidade do scroll (ms por pixel)
const int startPauseDuration = 1800; // Tempo parado no início (ms)
const int endPauseDuration = 1500;   // Tempo parado no final antes de reiniciar (ms)

// --- Variáveis físicas de segurança ---
int enteredPin[4] = {0, 0, 0, 0};
int activeDigitIndex = 0;
int folderToEnterAfterUnlock = -1; // Guarda qual pasta acessar após descriptografar
bool isRegisteringPin = false;     // Identifica se estamos definindo um PIN novo
bool isShowingForgotPin = false;   
bool isEnablingPinProtection = false;    
bool isTuningSetting = false;      
bool isDebugging = false;      
int pinAttemptCount = 0;
bool isSelectingProfile = false;       // UI de selecao de perfil ativa
std::vector<String> availableProfiles; // Perfis lidos de /profiles/
int selectedProfileIndex = 0;          // Cursor na lista de perfis


// Matriz de dados estática do QR Code para a URL "https://infopreco.com/ble/help"
const uint8_t help_qr_matrix[25][25] PROGMEM = {
  {1,1,1,1,1,1,1,0,0,1,0,1,0,1,1,0,1,0,1,1,1,1,1,1,1},
  {1,0,0,0,0,0,1,0,1,1,1,0,0,1,1,0,1,0,1,0,0,0,0,0,1},
  {1,0,1,1,1,0,1,0,1,1,0,1,0,1,0,0,1,0,1,0,1,1,1,0,1},
  {1,0,1,1,1,0,1,0,0,1,1,1,1,0,1,1,1,0,1,0,1,1,1,0,1},
  {1,0,1,1,1,0,1,0,0,1,0,0,0,0,1,0,0,0,1,0,1,1,1,0,1},
  {1,0,0,0,0,0,1,0,1,0,0,0,1,0,0,1,1,0,1,0,0,0,0,0,1},
  {1,1,1,1,1,1,1,0,1,0,1,0,1,0,1,0,1,0,1,1,1,1,1,1,1},
  {0,0,0,0,0,0,0,0,1,0,0,1,1,0,0,0,0,0,0,0,0,0,0,0,0},
  {1,0,1,1,0,1,1,1,1,0,1,1,1,1,1,0,0,1,1,1,0,1,0,1,0},
  {0,0,0,1,0,0,0,0,0,1,1,0,0,1,0,1,1,0,1,1,0,0,0,1,1},
  {1,1,1,0,0,1,0,1,0,0,1,0,0,1,1,1,0,1,0,0,0,1,0,0,1},
  {1,0,0,1,1,1,1,0,1,1,1,1,0,1,0,1,0,1,0,1,1,1,1,1,0},
  {0,1,0,0,0,1,0,1,0,1,0,1,0,0,0,1,1,1,1,0,0,0,1,1,0},
  {0,1,1,0,1,1,1,0,1,0,0,0,1,1,1,0,0,1,1,0,1,0,0,1,1},
  {1,1,0,1,1,1,0,1,1,0,0,0,0,0,0,1,0,1,1,0,1,1,0,1,0},
  {0,1,0,0,1,1,0,0,0,1,0,0,0,0,1,1,0,0,1,0,1,0,1,0,0},
  {0,0,1,0,0,0,1,0,0,1,1,1,0,1,1,0,1,0,0,0,0,1,1,1,1},
  {0,0,0,0,0,0,0,0,1,1,0,1,0,1,1,1,1,1,1,0,1,0,1,0,1},
  {1,1,1,1,1,1,1,0,0,0,1,1,0,0,0,1,0,0,0,1,1,0,0,1,1},
  {1,0,0,0,0,0,1,0,1,1,0,1,1,0,0,1,1,1,0,1,0,1,1,0,0},
  {1,0,1,1,1,0,1,0,0,0,0,0,1,0,1,1,1,1,0,1,0,1,1,0,1},
  {1,0,1,1,1,0,1,0,1,0,1,0,1,0,0,1,0,0,0,1,1,1,1,0,1},
  {1,0,1,1,1,0,1,0,1,1,1,0,0,1,1,0,1,0,0,0,1,0,1,1,0},
  {1,0,0,0,0,0,1,0,0,1,1,1,0,0,0,1,1,1,0,1,0,0,0,1,1},
  {1,1,1,1,1,1,1,0,1,0,0,0,1,1,0,0,1,0,1,1,1,1,0,1,1}
};

void resetScroll() {
  scrollOffset = 0;
  scrollState = 0;
  scrollPauseStart = millis();
}

void drawMessageScreen(String message, uint16_t color, int textY, int textSize) {
  menuOnScreen = false;
  if (xSemaphoreTake(spiMutex, portMAX_DELAY) == pdTRUE) {
    tft.fillScreen(ST77XX_BLACK);
    tft.setTextSize(textSize);
    tft.setTextColor(color);
    
    // Se textY for -1 (padrão), calcula o centro vertical dinamicamente
    int y = (textY == -1) ? (tft.height() / 2 - (textSize * 4)) : textY;
    
    tft.setCursor(5, y);
    tft.println(message);
    xSemaphoreGive(spiMutex);
  }
}


void displayQRCode() {
  menuOnScreen = false;
  if (xSemaphoreTake(spiMutex, portMAX_DELAY) == pdTRUE) {
    tft.fillScreen(ST77XX_BLACK);
    
    int scale = 2; 
    int qrSize = 25 * scale;
    int offsetX = (80 - qrSize) / 2; 
    int offsetY = (80 - qrSize) / 2; 

    tft.fillRect(offsetX - 4, offsetY - 4, qrSize + 8, qrSize + 8, ST77XX_WHITE);

    for (uint8_t y = 0; y < 25; y++) {
      for (uint8_t x = 0; x < 25; x++) {
        if (pgm_read_byte(&(help_qr_matrix[y][x]))) {
          tft.fillRect(offsetX + (x * scale), offsetY + (y * scale), scale, scale, ST77XX_BLACK);
        }
      }
    }

    tft.setTextSize(1);
    tft.setTextColor(ST77XX_YELLOW);
    tft.setCursor(85, 10);
    tft.println("HELP ONLINE:");
    tft.drawFastHLine(85, 21, 70, ST77XX_DARKGREY);
    tft.setTextColor(ST77XX_WHITE);
    tft.setCursor(85, 28);
    tft.println("Link:");
    tft.setTextColor(ST77XX_CYAN);
    tft.setCursor(85, 40);
    tft.println("infopreco.com");
    tft.setCursor(85, 50);
    tft.println("/ble/help");
    tft.setTextColor(ST77XX_ORANGE);
    tft.setCursor(85, 66);
    tft.println("Press to exit");

    xSemaphoreGive(spiMutex);
  }
  
  while (digitalRead(BUTTON_PIN) == LOW) { vTaskDelay(pdMS_TO_TICKS(10)); }
  vTaskDelay(pdMS_TO_TICKS(150)); 
  while (digitalRead(BUTTON_PIN) == HIGH) { vTaskDelay(pdMS_TO_TICKS(50)); }
  while (digitalRead(BUTTON_PIN) == LOW) { vTaskDelay(pdMS_TO_TICKS(10)); }
  vTaskDelay(pdMS_TO_TICKS(200)); 
}

// --- OPT 2: LAYOUT DE BASE UNIFICADO (DRY) ---
void drawBaseScreenLayout(String headerText, uint16_t headerColor) {
  menuOnScreen = false;
  tft.fillScreen(ST77XX_BLACK);
  tft.setTextWrap(false);
  tft.setTextSize(1);
  
  tft.setCursor(5, 5);
  tft.setTextColor(headerColor);
  tft.println(headerText);
  tft.drawFastHLine(0, 16, tft.width(), ST77XX_DARKGREY);
  tft.drawFastHLine(0, tft.height() - 15, tft.width(), ST77XX_DARKGREY);
}
// --- HELPER 1: GERENCIADOR DE CHAVES BINÁRIAS (ON/OFF) ---
void handleHoldToggle(String title, bool initialState, std::function<void(bool)> onStep, std::function<void(bool)> onRelease) {
  isTuningSetting = true;

  // Desenha o layout base UMA vez, com cabeçalho neutro (não pisca mais)
  if (xSemaphoreTake(spiMutex, portMAX_DELAY) == pdTRUE) {
    drawBaseScreenLayout(title, ST77XX_WHITE);
    xSemaphoreGive(spiMutex);
  }

  unsigned long lastIncrement = 0;
  bool state = initialState;

  while (digitalRead(BUTTON_PIN) == LOW) {
    unsigned long now = millis();
    if (now - lastIncrement >= 800) {
      lastIncrement = now;
      state = !state;

      onStep(state);

      if (xSemaphoreTake(spiMutex, portMAX_DELAY) == pdTRUE) {
        // Atualiza APENAS a área do texto de estado
        tft.fillRect(0, 30, tft.width(), 26, ST77XX_BLACK);
        tft.setCursor(5, 38);
        tft.setTextSize(2);
        tft.setTextColor(state ? ST77XX_GREEN : ST77XX_RED);
        tft.println(state ? "[ ON ]" : "[ OFF ]");

        // Barra de estado (indicador fino)
        tft.fillRect(0, tft.height() - 10, tft.width(), 6, state ? ST77XX_GREEN : ST77XX_RED);
        xSemaphoreGive(spiMutex);
      }
    }
    vTaskDelay(pdMS_TO_TICKS(10));
  }

  onRelease(state);
  xSemaphoreTake(buttonSemaphore, 0);
  isTuningSetting = false;
}

// --- HELPER 2: GERENCIADOR DE CICLOS DE ESTADO (ROLETAS) ---
void handleHoldCycle(String title, int initialState, int maxStates, const String* labels, const uint16_t* colors, std::function<void(int)> onStep, std::function<void(int)> onRelease) {
  isTuningSetting = true;

  // Cabeçalho neutro fixo, desenhado uma vez
  if (xSemaphoreTake(spiMutex, portMAX_DELAY) == pdTRUE) {
    drawBaseScreenLayout(title, ST77XX_WHITE);
    xSemaphoreGive(spiMutex);
  }

  unsigned long lastIncrement = 0;
  int state = initialState;

  while (digitalRead(BUTTON_PIN) == LOW) {
    unsigned long now = millis();
    if (now - lastIncrement >= 800) {
      lastIncrement = now;
      state = (state + 1) % maxStates;

      onStep(state);

      if (xSemaphoreTake(spiMutex, portMAX_DELAY) == pdTRUE) {
        // Atualiza APENAS o rótulo que está sendo ciclado (letra menor se não couber, ex.: tela em pé)
        tft.fillRect(0, 30, tft.width(), 26, ST77XX_BLACK);
        int tam = (int)labels[state].length() * 12 + 10 > tft.width() ? 1 : 2;
        tft.setCursor(5, tam == 2 ? 38 : 42);
        tft.setTextSize(tam);
        tft.setTextColor(colors[state]);
        tft.println(labels[state]);
        tft.setTextSize(1);

        // Barra de progresso proporcional (limpa e redesenha)
        tft.fillRect(0, tft.height() - 10, tft.width(), 6, ST77XX_BLACK);
        tft.fillRect(0, tft.height() - 10, ((state + 1) * tft.width()) / maxStates, 6, colors[state]);
        xSemaphoreGive(spiMutex);
      }
    }
    vTaskDelay(pdMS_TO_TICKS(10));
  }

  onRelease(state);
  xSemaphoreTake(buttonSemaphore, 0);
  isTuningSetting = false;
}

// --- HELPER 3: GERENCIADOR DE CONTROLE NUMÉRICO CONTINUO (SLIDERS) ---
void handleHoldTuner(String title, int initialState, int minVal, int maxVal, String unitLabel, uint16_t activeColor, std::function<void(int)> onStep, std::function<void(int)> onRelease) {
  isTuningSetting = true;

  // Layout base (título + divisória) desenhado uma vez
  if (xSemaphoreTake(spiMutex, portMAX_DELAY) == pdTRUE) {
    tft.fillScreen(ST77XX_BLACK);
    tft.setCursor(5, 14);
    tft.setTextColor(activeColor);
    tft.setTextSize(1);
    tft.println(title);
    tft.drawFastHLine(0, 26, tft.width(), ST77XX_DARKGREY);
    xSemaphoreGive(spiMutex);
  }

  unsigned long lastIncrement = 0;
  int val = initialState;

  while (digitalRead(BUTTON_PIN) == LOW) {
    unsigned long now = millis();
    if (now - lastIncrement >= 250) {
      lastIncrement = now;
      val++;
      if (val > maxVal) val = minVal;

      onStep(val);

      if (xSemaphoreTake(spiMutex, portMAX_DELAY) == pdTRUE) {
        // Atualiza apenas o valor numérico
        tft.fillRect(0, 34, tft.width(), 20, ST77XX_BLACK);
        tft.setCursor(5, 38);
        tft.setTextSize(2);
        tft.setTextColor(ST77XX_WHITE);
        tft.print(val);
        tft.print(" ");
        tft.println(unitLabel);

        // Barra enchendo (limpa e redesenha)
        int barWidth = ((val - minVal) * tft.width()) / (maxVal - minVal);
        tft.fillRect(0, tft.height() - 10, tft.width(), 6, ST77XX_BLACK);
        tft.fillRect(0, tft.height() - 10, barWidth, 6, activeColor);
        xSemaphoreGive(spiMutex);
      }
    }
    vTaskDelay(pdMS_TO_TICKS(10));
  }

  onRelease(val);
  xSemaphoreTake(buttonSemaphore, 0);
  isTuningSetting = false;
}

// Desenha apenas as 4 caixas de dígitos (assume que o spiMutex já foi obtido)
static void drawPinBoxes() {
  int digitW = 18;
  int digitH = 22;
  int spacing = 6;
  int totalW = (4 * digitW) + (3 * spacing);
  int startX = (tft.width() - totalW) / 2;
  int yPos = 36;

  for (int i = 0; i < 4; i++) {
    int xPos = startX + (i * (digitW + spacing));
    if (i == activeDigitIndex) {
      tft.drawRect(xPos, yPos, digitW, digitH, ST77XX_YELLOW);
      tft.setTextColor(ST77XX_YELLOW);
    } else {
      tft.drawRect(xPos, yPos, digitW, digitH, ST77XX_DARKGREY);
      tft.setTextColor(ST77XX_WHITE);
    }
    tft.setTextSize(2);
    tft.setCursor(xPos + 4, yPos + 4);
    tft.print(enteredPin[i]);
  }
}

// Atualiza só a faixa dos dígitos, sem repintar a tela toda (anti-flicker)
void refreshPinDigits() {
  if (xSemaphoreTake(spiMutex, portMAX_DELAY) == pdTRUE) {
    tft.fillRect(0, 34, tft.width(), 26, ST77XX_BLACK);
    drawPinBoxes();
    xSemaphoreGive(spiMutex);
  }
}

void renderLockScreen() {
  if (xSemaphoreTake(spiMutex, portMAX_DELAY) == pdTRUE) {
    String title = "ESPKEY SECURITY SYSTEM";
    uint16_t color = ST77XX_RED;

    if (isRegisteringPin) {
      title = "SET NEW 4-DIGIT PIN";
      color = ST77XX_YELLOW;
    } else if (isEnablingPinProtection) {
      title = "CONFIRM CURRENT PIN";
      color = ST77XX_CYAN;
    } else if (folderToEnterAfterUnlock != -1) {
      title = "UNLOCK SECURITY AREA";
      color = ST77XX_CYAN;
    }

    drawBaseScreenLayout(title, color);

    tft.setCursor(5, 24);
    tft.setTextColor(ST77XX_WHITE);
    tft.println("Enter PIN to unlock:");

    drawPinBoxes();

    tft.setTextSize(1);
    tft.setTextColor(ST77XX_ORANGE);
    tft.setCursor(5, tft.height() - 11);
    tft.println("Click:+1  Hold:Confirm");

    xSemaphoreGive(spiMutex);
  }
}

// --- DESENHA A TELA DE ESQUECI A SENHA ---
void renderForgotPinScreen() {
  if (xSemaphoreTake(spiMutex, portMAX_DELAY) == pdTRUE) {
    drawBaseScreenLayout("PIN RECOVERY OPTION", ST77XX_RED);

    tft.setTextColor(ST77XX_WHITE);
    tft.setCursor(5, 24);
    tft.println("PIN forgotten?");
    tft.setCursor(5, 34);
    tft.setTextColor(ST77XX_RED);
    tft.println("Hold 5s = ERASE PIN");
    tft.setCursor(5, 44);
    tft.println("AND ALL MACROS!");
    tft.setTextColor(ST77XX_WHITE);
    tft.setCursor(5, 54);
    tft.println("Click = try again");

    tft.setTextColor(ST77XX_ORANGE);
    tft.setCursor(5, tft.height() - 11);
    tft.println("Click:Retry Hold:WIPE ALL");

    xSemaphoreGive(spiMutex);
  }
}

void renderProfileList() {
  if (xSemaphoreTake(spiMutex, portMAX_DELAY) == pdTRUE) {
    drawBaseScreenLayout("LOAD PROFILE", ST77XX_CYAN);

    if (availableProfiles.empty()) {
      tft.setCursor(5, 30);
      tft.setTextColor(ST77XX_RED);
      tft.setTextSize(1);
      tft.println("No profiles found.");
      tft.setCursor(5, 44);
      tft.setTextColor(ST77XX_WHITE);
      tft.println("Add .json files to");
      tft.setCursor(5, 54);
      tft.println("/profiles/ via pendrive.");

      tft.setTextColor(ST77XX_ORANGE);
      tft.setCursor(5, tft.height() - 11);
      tft.println("Hold: Back");
      xSemaphoreGive(spiMutex);
      return;
    }

    String counter = String(selectedProfileIndex + 1) + "/" + String(availableProfiles.size());
    int counterW = counter.length() * 6;
    tft.setCursor(tft.width() - 5 - counterW, 5);
    tft.setTextColor(ST77XX_CYAN);
    tft.setTextSize(1);
    tft.print(counter);

    String name = availableProfiles[selectedProfileIndex];
    int maxChars = (tft.width() - 20) / 12;
    if (name.length() > (size_t)maxChars && maxChars > 3) {
      name = name.substring(0, maxChars - 1) + "~";
    }
    tft.setCursor(10, 30);
    tft.setTextSize(2);
    tft.setTextColor(ST77XX_WHITE);
    tft.print(name);

    tft.setTextSize(1);
    tft.setTextColor(ST77XX_ORANGE);
    tft.setCursor(5, tft.height() - 11);
    tft.println("Click:Next  Hold:Load");

    xSemaphoreGive(spiMutex);
  }
}

void renderReceiverScreen() {
  if (xSemaphoreTake(spiMutex, portMAX_DELAY) == pdTRUE) {
    drawBaseScreenLayout("LINK: RECEIVER", ST77XX_GREEN);
    tft.setTextColor(ST77XX_ORANGE);
    tft.setCursor(5, tft.height() - 11);
    tft.println("Hold: options");
    xSemaphoreGive(spiMutex);
  }
  linkScreenDirty = true; // o status (par, contagem, etapa) e desenhado pela linkTask
}

// --- WIFI: duas telas. Texto (rede e senha grandes) e QR sozinho (para a camera do celular) ---
// Clique alterna entre as duas; segurar sai. Sem rolagem: a senha inteira fica parada na tela.
static int qrScreenW = 160, qrScreenH = 80;
static void drawQrOnTft(esp_qrcode_handle_t qr) {
  int n = esp_qrcode_get_size(qr);
  int margin = 4;                                 // margem branca padrao do QR (4 modulos)
  int scale = min(qrScreenW, qrScreenH) / (n + 2 * margin);
  while (scale < 1 && margin > 1) { margin--; scale = min(qrScreenW, qrScreenH) / (n + 2 * margin); }
  if (scale < 1) scale = 1;
  int side = (n + 2 * margin) * scale;
  int x0 = (qrScreenW - side) / 2, y0 = (qrScreenH - side) / 2;
  tft.fillRect(x0, y0, side, side, ST77XX_WHITE);
  for (int y = 0; y < n; y++)
    for (int x = 0; x < n; x++)
      if (esp_qrcode_get_module(qr, x, y))
        tft.fillRect(x0 + (x + margin) * scale, y0 + (y + margin) * scale, scale, scale, ST77XX_BLACK);
}

// Maior tamanho de letra (3, 2 ou 1) em que 'chars' caracteres cabem em 'width' pixels
static int fitTextSize(int chars, int width) {
  for (int s = 3; s > 1; s--) if (chars * 6 * s <= width) return s;
  return 1;
}

static void drawWifiTextView(int W, int H) {
  bool landscape = W >= H;
  tft.fillScreen(ST77XX_BLACK);
  tft.setTextWrap(false);
  tft.setTextSize(1);
  tft.setTextColor(ST77XX_YELLOW);
  tft.setCursor(4, 3);
  tft.print("WiFi");
  tft.setTextColor(ST77XX_DARKGREY);
  int ipLen = strlen(PORTAL_IP_STR);
  if (landscape) tft.setCursor(W - ipLen * 6 - 4, 3); else tft.setCursor(4, 15);
  tft.print(PORTAL_IP_STR);

  // Nome da rede: o maior que couber em uma linha
  int y = landscape ? 15 : 30;
  int ss = min(2, fitTextSize(activeSSID.length(), W - 8));
  tft.setTextSize(ss);
  tft.setTextColor(ST77XX_WHITE);
  tft.setCursor(4, y);
  tft.print(activeSSID);
  y += 8 * ss + (landscape ? 6 : 10);

  // Senha: deitada, uma linha; em pe, ate duas linhas (metade em cada). Centralizada.
  int len = wifiPassword.length();
  int lines = 1, ps = fitTextSize(len, W - 4);
  if (!landscape && ps < 3 && len > 1) {
    int half = (len + 1) / 2;
    int s2 = fitTextSize(half, W - 4);
    if (s2 > ps) { ps = s2; lines = 2; }
  }
  tft.setTextSize(ps);
  tft.setTextColor(ST77XX_CYAN);
  int per = (len + lines - 1) / lines;
  for (int l = 0; l < lines; l++) {
    String part = wifiPassword.substring(l * per, min(len, (l + 1) * per));
    tft.setCursor((W - (int)part.length() * 6 * ps) / 2, y);
    tft.print(part);
    y += 8 * ps + 4;
  }

  tft.setTextSize(1);
  tft.setTextColor(ST77XX_ORANGE);
  if (landscape) {
    tft.setCursor(4, H - 10);
    tft.print("Click: QR   Hold: exit");
  } else {
    tft.setCursor(4, H - 22); tft.print("Click: QR");
    tft.setCursor(4, H - 10); tft.print("Hold: exit");
  }
}

static void drawWifiQrView(int W, int H) {
  tft.fillScreen(ST77XX_BLACK);
  qrScreenW = W;
  qrScreenH = W >= H ? H : W;   // em pe: QR no quadrado de cima, dicas embaixo
  // Formato que a camera do celular entende ("Entrar na rede"). Correcao media: mesmo tamanho, le melhor.
  String payload = "WIFI:T:WPA;S:" + activeSSID + ";P:" + wifiPassword + ";;";
  esp_qrcode_config_t cfg = ESP_QRCODE_CONFIG_DEFAULT();
  cfg.display_func = drawQrOnTft;
  cfg.max_qrcode_version = 4;
  cfg.qrcode_ecc_level = ESP_QRCODE_ECC_MED;
  esp_qrcode_generate(&cfg, payload.c_str());

  // Dicas nas sobras ao lado (deitada) ou embaixo (em pe) do QR
  tft.setTextSize(1);
  tft.setTextWrap(false);
  if (W >= H) {
    // o QR ocupa no maximo a altura: sobra (W-H)/2 de cada lado (40 px na tela 160x80)
    if (W - H >= 2 * 38) {
      tft.setTextColor(ST77XX_YELLOW);
      tft.setCursor(2, 8);  tft.print("Scan");
      tft.setCursor(2, 18); tft.print("with");
      tft.setCursor(2, 28); tft.print("camera");
      tft.setTextColor(ST77XX_ORANGE);
      int xr = W - 38;
      tft.setCursor(xr, 8);  tft.print("Click:");
      tft.setCursor(xr, 18); tft.print("text");
      tft.setCursor(xr, 56); tft.print("Hold:");
      tft.setCursor(xr, 66); tft.print("exit");
    }
  } else {
    tft.setTextColor(ST77XX_YELLOW);
    tft.setCursor(4, W + 8);  tft.print("Scan with");
    tft.setCursor(4, W + 18); tft.print("the camera");
    tft.setTextColor(ST77XX_ORANGE);
    tft.setCursor(4, H - 22); tft.print("Click: text");
    tft.setCursor(4, H - 10); tft.print("Hold: exit");
  }
}

void showWifiInfoScreen() {
  isTuningSetting = true;  // a rolagem do menu nao desenha por cima
  menuOnScreen = false;
  int W = tft.width(), H = tft.height();
  int view = 0;            // 0 = texto, 1 = QR

  if (xSemaphoreTake(spiMutex, portMAX_DELAY) != pdTRUE) { isTuningSetting = false; return; }
  if (!wifiEnabled || !wifiApOk) {
    tft.fillScreen(ST77XX_BLACK);
    tft.setTextWrap(false);
    tft.setTextSize(1);
    tft.setCursor(5, 6);
    tft.setTextColor(ST77XX_RED);
    tft.println(wifiEnabled ? "WiFi FAILED to start" : "WiFi is OFF");
    tft.setTextColor(ST77XX_WHITE);
    tft.setCursor(5, 20);
    tft.println(wifiEnabled ? "Turn the ESP off/on" : "Turn it on first:");
    tft.setCursor(5, 30);
    if (!wifiEnabled) tft.println("System > WiFi");
    int ps = fitTextSize(wifiPassword.length(), W - 4);
    tft.setTextSize(ps);
    tft.setTextColor(ST77XX_CYAN);
    tft.setCursor(5, 44);
    tft.print(wifiPassword);
    tft.setTextSize(1);
    view = -1;             // sem QR: qualquer toque sai
  } else {
    drawWifiTextView(W, H);
  }
  xSemaphoreGive(spiMutex);

  // Clique alterna texto/QR; segurar (ou 2 minutos sem mexer) sai
  while (digitalRead(BUTTON_PIN) == LOW) vTaskDelay(pdMS_TO_TICKS(10));
  vTaskDelay(pdMS_TO_TICKS(100));
  unsigned long idle = millis();
  while (millis() - idle < 120000) {
    if (digitalRead(BUTTON_PIN) == HIGH) { vTaskDelay(pdMS_TO_TICKS(20)); continue; }
    unsigned long t0 = millis();
    while (digitalRead(BUTTON_PIN) == LOW && millis() - t0 < LONG_CLICK_TIME) vTaskDelay(pdMS_TO_TICKS(10));
    bool held = digitalRead(BUTTON_PIN) == LOW;
    while (digitalRead(BUTTON_PIN) == LOW) vTaskDelay(pdMS_TO_TICKS(10));
    vTaskDelay(pdMS_TO_TICKS(60));
    if (held || view < 0) break;
    view = 1 - view;
    if (xSemaphoreTake(spiMutex, portMAX_DELAY) == pdTRUE) {
      if (view == 1) drawWifiQrView(W, H); else drawWifiTextView(W, H);
      xSemaphoreGive(spiMutex);
    }
    idle = millis();
  }
  xSemaphoreTake(buttonSemaphore, 0);
  isTuningSetting = false;
  resetScroll();
  renderDisplay();
}

// --- LINK: pareamento com o outro ESP (mostra o codigo de conferencia) ---
static void runLinkPairingScreen() {
  while (digitalRead(BUTTON_PIN) == LOW) vTaskDelay(pdMS_TO_TICKS(10));  // espera soltar
  vTaskDelay(pdMS_TO_TICKS(100));
  xSemaphoreTake(buttonSemaphore, 0);

  isTuningSetting = true;  // a tela e desta rotina (o status do RECEIVER espera)
  linkStartPairing();
  if (xSemaphoreTake(spiMutex, portMAX_DELAY) == pdTRUE) {
    drawBaseScreenLayout("PAIR LINK", ST77XX_YELLOW);
    tft.setTextColor(ST77XX_WHITE);
    tft.setCursor(5, 22); tft.println("Now choose PAIR on");
    tft.setCursor(5, 32); tft.println("the other ESP too.");
    tft.setTextColor(ST77XX_ORANGE);
    tft.setCursor(5, tft.height() - 11); tft.println("Press: cancel");
    xSemaphoreGive(spiMutex);
  }

  unsigned long start = millis();
  long lastLeft = -1;
  while (true) {
    int st = linkPairStatus();
    if (st == 2) {
      char code[8];
      snprintf(code, sizeof(code), "%04u", linkPairCode());
      if (xSemaphoreTake(spiMutex, portMAX_DELAY) == pdTRUE) {
        drawBaseScreenLayout("PAIRED!", ST77XX_GREEN);
        tft.setTextColor(ST77XX_WHITE);
        tft.setCursor(5, 22); tft.print("Code (same on both):");
        tft.setTextSize(2);
        tft.setTextColor(ST77XX_GREEN);
        tft.setCursor(5, 36); tft.print(code);
        tft.setTextSize(1);
        tft.setTextColor(ST77XX_ORANGE);
        tft.setCursor(5, tft.height() - 11); tft.println("Press: OK");
        xSemaphoreGive(spiMutex);
      }
      unsigned long t = millis();
      while (digitalRead(BUTTON_PIN) == HIGH && millis() - t < 8000) vTaskDelay(pdMS_TO_TICKS(20));
      while (digitalRead(BUTTON_PIN) == LOW) vTaskDelay(pdMS_TO_TICKS(10));
      break;
    }
    if (st == 3 || millis() - start > 35000) {
      linkCancelPairing();
      drawMessageScreen("No ESP answered.\nDo PAIR on both\nwithin 30 s.", ST77XX_RED, -1, 1);
      delay(2500);
      break;
    }
    if (digitalRead(BUTTON_PIN) == LOW) {
      linkCancelPairing();
      while (digitalRead(BUTTON_PIN) == LOW) vTaskDelay(pdMS_TO_TICKS(10));
      drawMessageScreen("Pairing cancelled", ST77XX_ORANGE, -1, 1);
      delay(1000);
      break;
    }
    long left = 30 - (long)(millis() - start) / 1000;
    if (left != lastLeft && xSemaphoreTake(spiMutex, pdMS_TO_TICKS(20)) == pdTRUE) {
      lastLeft = left;
      tft.fillRect(0, 44, tft.width(), 12, ST77XX_BLACK);
      tft.setCursor(5, 46);
      tft.setTextColor(ST77XX_YELLOW);
      tft.printf("Searching... %lds", left < 0 ? 0 : left);
      xSemaphoreGive(spiMutex);
    }
    vTaskDelay(pdMS_TO_TICKS(50));
  }
  vTaskDelay(pdMS_TO_TICKS(100));
  xSemaphoreTake(buttonSemaphore, 0);
  isTuningSetting = false;
  updateRadioMenuTexts(); // "LINK #codigo" no item do menu
  resetScroll();
  if (remoteLinkMode == LINK_MODE_RECEIVER) renderReceiverScreen();
  else renderDisplay();
}

// Retorna a cor com destaque especial para a pasta de configurações
uint16_t getItemColor(const MenuItem& item) {
  if (item.content == "SYSTEM_LINK_PAIR") return linkIsPaired() ? ST77XX_GREEN : ST77XX_YELLOW;
  if (item.isFolder) {
    if (item.name == "System Config") {
      return ST77XX_CYAN;
    }
    return ST77XX_ORANGE;
  }
  return ST77XX_WHITE;
}

void showFeedbackAndReturn(String message, uint16_t color, int delayTime) {
  drawMessageScreen(message, color);
  delay(delayTime);
  resetScroll();
  
  if (isDeviceLocked) {
    if (isShowingForgotPin) {
      renderForgotPinScreen();
    } else {
      renderLockScreen();
    }
  } else {
    renderDisplay();
  }
}

void renderDisplay() {
  if (xSemaphoreTake(spiMutex, portMAX_DELAY) == pdTRUE) {
    tft.fillScreen(ST77XX_BLACK);
    tft.setTextWrap(false);

    int screenW = tft.width();
    int screenH = tft.height();

    int headerY = 5;
    int footerLineY = screenH - 15;
    int footerTextY = screenH - 11;
    int hintY = footerLineY - 14;
    int itemY = 22;

    if (screenH > screenW) {
      itemY = screenH / 3;
      hintY = screenH - 45;
      footerLineY = screenH - 22;
      footerTextY = screenH - 16;
    }

    if (currentVisibleItems.empty()) {
      tft.setCursor(5, screenH / 2 - 5);
      tft.setTextColor(ST77XX_RED);
      tft.setTextSize(1);
      tft.println("Empty Level");
      xSemaphoreGive(spiMutex);
      return;
    }

    int targetId = currentVisibleItems[selectedIndex];
    
    if (targetId != lastSelectedId) {
      lastSelectedId = targetId;
      resetScroll();
    }

    tft.setTextSize(1);

    String counterStr = "";
    if (!currentVisibleItems.empty()) {
      counterStr = String(selectedIndex + 1) + "/" + String(currentVisibleItems.size());
    }
    
    int counterW = counterStr.length() * 6;
    int counterX = screenW - 5 - counterW;

    tft.setCursor(5, headerY);
    tft.setTextColor(ST77XX_YELLOW);
    
    if (currentFolderId != -1) {
      String folderName = menuDatabase[currentFolderId].name;
      int maxAvailableWidth = counterX - 12;
      int maxChars = maxAvailableWidth / 6;
      if (folderName.length() > (size_t)maxChars && maxChars > 3) {
        folderName = folderName.substring(0, maxChars - 3) + "...";
      }
      tft.print(folderName);
    } else {
      // Se for CONTROLLER, exibe indicação visual no topo
      if (remoteLinkMode == LINK_MODE_CONTROLLER) {
        tft.print("[CTRL] Main Menu:");
      } else if (remoteLinkMode == LINK_MODE_DUPLEX) {
        tft.print("[DUPLEX] Main Menu:");
      } else {
        tft.print("Main Menu:");
      }
    }

    if (counterStr.length() > 0) {
      tft.setCursor(counterX, headerY);
      tft.setTextColor(ST77XX_CYAN);
      tft.print(counterStr);
    }

    // Legenda de navegação: clique curto avança; dois cliques voltam um (só cabe na tela deitada)
    if (screenW >= 120) {
      tft.setTextSize(1);
      tft.setTextColor(ST77XX_DARKGREY);
      tft.setCursor(5, hintY - 10);
      tft.print(currentVisibleItems.size() > 1 ? "Click: next   2x: back" : "Click: next");
    }

    tft.setCursor(10 - scrollOffset, itemY);
    tft.setTextSize(2);
    
    if (targetId == -2) {
      tft.setTextColor(ST77XX_MAGENTA);
      tft.print("[ Back ]");
      
      tft.setTextSize(1);
      tft.setTextColor(ST77XX_GREEN);
      tft.setCursor(5, hintY);
      tft.print("Hold: Return 1 lvl");
    } else {
      MenuItem item = menuDatabase[targetId];
      int textWidth = item.name.length() * 12;
      int maxVisibleWidth = screenW - 15;

      uint16_t itemColor = getItemColor(item);

      if (textWidth <= maxVisibleWidth) {
        tft.setCursor(10, itemY);
        tft.setTextSize(2);
        tft.setTextColor(itemColor);
        tft.print(item.name);
      } else {
        scrollCanvas.fillScreen(ST77XX_BLACK);
        scrollCanvas.setCursor(0, 0);
        scrollCanvas.setTextSize(2);
        scrollCanvas.setTextColor(itemColor);
        scrollCanvas.print(item.name);
        
        tft.drawRGBBitmap(10, itemY, scrollCanvas.getBuffer(), 145, 16);
      }

      tft.setTextSize(1);
      tft.setTextColor(ST77XX_GREEN);
      tft.setCursor(5, hintY);
      if (item.isFolder) {
        if (item.content == "SYSTEM_SECURITY_FOLDER") {
          tft.print("Hold: Enter Security Folder");
        } else {
          tft.print("Hold: Enter Folder");
        }
      } else {
        if (item.content == "SYSTEM_ROTATE") {
          tft.print("Hold: Rotate display");
        } else if (item.content == "SYSTEM_TOGGLE_WIFI") {
          tft.print("Hold: Toggle WiFi AP");
        } else if (item.content == "SYSTEM_TOGGLE_BLE") {
          tft.print("Hold: Toggle Bluetooth BLE");
        } else if (item.content == "SYSTEM_TOGGLE_LINK") {
          tft.print("Hold: Change Remote Link");
        } else if (item.content == "SYSTEM_TOGGLE_SAVE_FOLDER") {
          tft.print("Hold: Toggle Folder Memory");
        } else if (item.content == "SYSTEM_TOGGLE_BOOT_DIAG") {
          tft.print("Hold: Toggle Boot Diags");
        } else if (item.content == "SYSTEM_TOGGLE_TYPING_DELAY") {
          tft.print("Hold: Tune Typing Speed");
        } else if (item.content == "SYSTEM_LOAD_PROFILE") {
          tft.print("Hold: Load a Profile");
        } else if (item.content == "SYSTEM_TOGGLE_PIN") {
          tft.print("Hold: Toggle PIN Protect");
        } else if (item.content == "SYSTEM_TOGGLE_BYPASS") {
          tft.print("Hold: Change Bypass Mode");
        } else if (item.content == "SYSTEM_CHANGE_PIN") {
          tft.print("Hold: Change Current PIN");
        } else if (item.content == "SYSTEM_VOLUNTARY_WIPE") {
          tft.print("Hold: FACTORY RESET!");
        } else if (item.content == "SYSTEM_USB_MSC") {
          tft.print("Hold: USB Pendrive Mode");
        } else if (item.content == "SYSTEM_HELP") {
          tft.print("Hold: Show Help QR Code");
        } else if (item.content == "SYSTEM_CLIPBOARD") {
          tft.print("Hold: Activate Bridge");
        } else if (item.content == "SYSTEM_INSTALL_PYTHON") {
          tft.print("Hold: Type Python installer");
        } else if (item.content == "SYSTEM_INSTALL_LIBS") {
          tft.print("Hold: Type libs installer");
        } else if (item.content == "SYSTEM_RUN_AGENT") {
          tft.print("Hold: Type run command");
        } else if (item.content == "SYSTEM_AGENT_DOWNLOAD") {
          tft.print("Hold: PC downloads agent");
        } else if (item.content == "SYSTEM_AGENT_OFFLINE") {
          tft.print("Hold: Type agent from SD");
        } else if (item.content == "SYSTEM_KB_LAYOUT") {
          tft.print("Hold: Choose PC layout");
        } else if (item.content == "SYSTEM_WIFI_INFO") {
          tft.print("Hold: Show WiFi password");
        } else if (item.content == "SYSTEM_LINK_PAIR") {
          tft.print(linkIsPaired() ? "Hold: pair again" : "Hold: pair with receiver");
        } else if (remoteLinkMode == LINK_MODE_CONTROLLER || remoteLinkMode == LINK_MODE_DUPLEX) {
          tft.print("Hold: run on other PC");
        } else {
          tft.print("Hold: Run Macro");
        }
      }
    }
    
    tft.drawFastHLine(0, footerLineY, screenW, ST77XX_DARKGREY);
    tft.setTextColor(ST77XX_ORANGE);
    drawFooterStatus(screenW, footerTextY);
    menuOnScreen = true;
    xSemaphoreGive(spiMutex);
  }
}

// Texto do rodape do menu (radios, memoria, link)
String footerStatusText(int screenW) {
    String macSuffix = "0000";
    if (activeSSID.length() >= 4) {
      macSuffix = activeSSID.substring(activeSSID.length() - 4);
    }

    int ramPercent = 0;
    uint32_t heapSize = ESP.getHeapSize();
    if (heapSize > 0) {
      ramPercent = (ESP.getFreeHeap() * 100) / heapSize;
    }

    int activeConns = WiFi.softAPgetStationNum();
    String radioStatus = wifiEnabled ? "W:" + String(activeConns) : "W:OFF";
    radioStatus += bleEnabled ? " B:ON" : " B:OFF";
    if (remoteLinkMode == LINK_MODE_CONTROLLER || remoteLinkMode == LINK_MODE_DUPLEX) {
      char lk[16];
      if (linkIsPaired()) snprintf(lk, sizeof(lk), "LNK #%04u", linkPairCode());
      else snprintf(lk, sizeof(lk), "LNK:NO PAIR");
      radioStatus = lk;
    }
    if (pendingRebootTime > 0) {
      radioStatus += " [APPLY]";
    } else {
      radioStatus += sdCardMounted ? " SD" : " LS";
    }
    

    if (screenW < 120) return String(ramPercent) + "% " + radioStatus;
    return macSuffix + " " + String(ramPercent) + "% " + radioStatus;
}

// Aviso no rodape do menu (link: "Got 1.2 KB -> COM"...). "" = volta o rodape normal.
// So desenha se o menu estiver na tela e livre; devolve se desenhou.
bool drawFooterMessage(const String& s, uint16_t color) {
  if (!menuOnScreen || splashActive || isTuningSetting || isDeviceLocked || isHidBusy()) return false;
  if (xSemaphoreTake(spiMutex, pdMS_TO_TICKS(20)) != pdTRUE) return false;
  bool ok = false;
  if (menuOnScreen) {
    int screenW = tft.width(), screenH = tft.height();
    int footerTextY = screenH > screenW ? screenH - 16 : screenH - 11;
    tft.fillRect(0, footerTextY - 1, screenW, 10, ST77XX_BLACK);
    tft.setTextSize(1);
    tft.setCursor(5, footerTextY);
    if (s.length()) {
      tft.setTextColor(color);
      tft.print(s);
    } else {
      drawFooterStatus(screenW, footerTextY);
    }
    ok = true;
  }
  xSemaphoreGive(spiMutex);
  return ok;
}

// Rodape do menu. No link (CONTROLLER/DUPLEX): par, o outro ESP (barras de sinal ou OFF) e a COM
// deste PC (pagina/agente aberto). Fora do link: radios, memoria e armazenamento, como antes.
// PRE-CONDICAO: spiMutex obtido.
void drawFooterStatus(int screenW, int y) {
  tft.setTextSize(1);
  tft.setCursor(5, y);
  bool link = remoteLinkMode == LINK_MODE_CONTROLLER || remoteLinkMode == LINK_MODE_DUPLEX;
  if (!link) {
    tft.setTextColor(ST77XX_ORANGE);
    tft.print(footerStatusText(screenW));
    return;
  }
  bool largo = screenW >= 120;
  if (!linkIsPaired()) {
    tft.setTextColor(ST77XX_RED);
    tft.print(largo ? "LNK:NO PAIR" : "NO PAIR");
  } else {
    char cod[12];
    snprintf(cod, sizeof(cod), "#%04u ", linkPairCode());
    tft.setTextColor(ST77XX_ORANGE);
    tft.print(cod);
    if (largo) tft.print("ESP");
    if (linkPeerOnline()) {
      int lvl = linkSignalLevel(linkPeerRssi());
      int x = tft.getCursorX() + 1;
      for (int i = 0; i < 4; i++) tft.fillRect(x + i * 3, y + 7 - (2 + 2 * i), 2, 2 + 2 * i, i < lvl ? ST77XX_GREEN : ST77XX_DARKGREY);
      tft.setCursor(x + 13, y);
    } else {
      tft.setTextColor(ST77XX_RED);
      tft.print(largo ? ":OFF" : "OFF");
    }
  }
  bool com = (bool)Serial;
  tft.setTextColor(com ? ST77XX_GREEN : ST77XX_DARKGREY);
  tft.print(largo ? (com ? " PC:ON" : " PC:--") : " PC");
  if (pendingRebootTime > 0) { tft.setTextColor(ST77XX_ORANGE); tft.print(" [APPLY]"); }
}

// ---------------- Avisos curtos no rodape ----------------
// Qualquer tarefa pede (postNotice); so o loop() desenha (noticeTick), dentro do mutex da tela.
static portMUX_TYPE noticeMux = portMUX_INITIALIZER_UNLOCKED;
static char noticeBuf[40];
static uint16_t noticeColor = ST77XX_WHITE;
static volatile unsigned long noticeAt = 0;
static volatile bool noticeNew = false;
static bool noticeShowing = false;
static unsigned long noticeLastRefresh = 0;

void postNotice(const char* s, uint16_t color) {
  portENTER_CRITICAL(&noticeMux);
  strncpy(noticeBuf, s, sizeof(noticeBuf) - 1);
  noticeBuf[sizeof(noticeBuf) - 1] = '\0';
  noticeColor = color;
  noticeAt = millis();
  noticeNew = true;
  portEXIT_CRITICAL(&noticeMux);
}

void noticeTick() {
  char txt[40];
  uint16_t cor = 0;
  bool novo = false;
  portENTER_CRITICAL(&noticeMux);
  if (noticeNew) { memcpy(txt, noticeBuf, sizeof(txt)); cor = noticeColor; noticeNew = false; novo = true; }
  portEXIT_CRITICAL(&noticeMux);
  unsigned long agora = millis();
  if (novo) {
    noticeShowing = drawFooterMessage(String(txt), cor);   // menu fora da tela: o aviso e descartado
  } else if (noticeShowing && agora - noticeAt >= 3000) {
    if (drawFooterMessage("", 0) || !menuOnScreen) noticeShowing = false;
  } else if (!noticeShowing && agora - noticeLastRefresh >= 5000) {
    // de tempos em tempos redesenha o rodape (barras de sinal, PC:ON, W:n)
    noticeLastRefresh = agora;
    drawFooterMessage("", 0);
  }
}

// ---------------- "CONNECTED": primeiro contato com o outro ESP depois de ligar ----------------
// So aparece com o menu (ou a tela do RECEIVER) livre; se a pessoa mexer, sai na hora e nao volta por cima.
void showConnectedSplash() {
  bool recv = remoteLinkMode == LINK_MODE_RECEIVER;
  if (isTuningSetting || isDeviceLocked || isHidBusy() || (!recv && !menuOnScreen)) {
    postNotice("Other ESP connected", ST77XX_GREEN);
    return;
  }
  uint32_t epoca = uiEpoch;
  splashActive = true;
  if (xSemaphoreTake(spiMutex, portMAX_DELAY) == pdTRUE) {
    drawBaseScreenLayout("LINK", ST77XX_CYAN);
    tft.setTextSize(2);
    tft.setTextColor(ST77XX_GREEN);
    tft.setCursor(5, 24);
    tft.print("CONNECTED");
    tft.setTextSize(1);
    tft.setTextColor(ST77XX_WHITE);
    tft.setCursor(5, 46);
    tft.printf("to the other ESP #%04u", linkPairCode());
    int lvl = linkSignalLevel(linkPeerRssi());
    tft.setCursor(5, 56);
    tft.print("Signal ");
    int x = tft.getCursorX();
    for (int i = 0; i < 4; i++) tft.fillRect(x + i * 3, 56 + 7 - (2 + 2 * i), 2, 2 + 2 * i, i < lvl ? ST77XX_GREEN : ST77XX_DARKGREY);
    xSemaphoreGive(spiMutex);
  }
  for (int t = 0; t < 30 && uiEpoch == epoca; t++) vTaskDelay(pdMS_TO_TICKS(50));
  splashActive = false;
  if (uiEpoch != epoca) return;  // a pessoa ja mexeu: a tela agora e dela
  resetScroll();
  if (recv) renderReceiverScreen(); else renderDisplay();
}

void handleScrollText() {
  // Impede que a tarefa em segundo plano desenhe a rolagem por cima das telas de bloqueio ou recuperação
  if (isDeviceLocked || isShowingForgotPin || isTuningSetting || isRegisteringPin || isDebugging || splashActive) return;
  if (remoteLinkMode == LINK_MODE_RECEIVER) return;

  if (currentVisibleItems.empty()) return;
  
  int targetId = currentVisibleItems[selectedIndex];
  if (targetId == -2) return;
  
  MenuItem item = menuDatabase[targetId];
  String text = item.name;
  
  int screenW = tft.width();
  int screenH = tft.height();
  
  int itemY = (screenH > screenW) ? (screenH / 3) : 22;
  int textWidth = text.length() * 12;
  int maxVisibleWidth = screenW - 15;
  
  if (textWidth <= maxVisibleWidth) return;
  
  unsigned long now = millis();
  
  switch (scrollState) {
    case 0: 
      if (now - scrollPauseStart >= startPauseDuration) {
        scrollState = 1;
        lastScrollTime = now;
      }
      break;
      
    case 1: 
      if (now - lastScrollTime >= scrollSpeed) {
        lastScrollTime = now;
        scrollOffset++;
        
        int maxOffset = textWidth - maxVisibleWidth + 10;
        if (scrollOffset >= maxOffset) {
          scrollState = 2;
          scrollPauseStart = now;
        }
        
        scrollCanvas.fillScreen(ST77XX_BLACK);
        scrollCanvas.setCursor(-scrollOffset, 0);
        scrollCanvas.setTextSize(2);
        scrollCanvas.setTextColor(getItemColor(item)); 
        scrollCanvas.print(text);

        tft.drawRGBBitmap(10, itemY, scrollCanvas.getBuffer(), 145, 16);
      }
      break;
      
    case 2: 
      if (now - scrollPauseStart >= endPauseDuration) {
        resetScroll();
      }
      break;
  }
}

void executeShortClick() {
  uiEpoch = uiEpoch + 1;
  if (pendingRebootTime > 0) {
    pendingRebootTime = millis() + 4000; // Adia o reinício se o usuário ainda está ativo!
  }
  // --- INTERCEPTACAO DA SELECAO DE PERFIL ---
  if (isSelectingProfile) {
    if (!availableProfiles.empty()) {
      selectedProfileIndex = (selectedProfileIndex + 1) % availableProfiles.size();
      renderProfileList();
    }
    return;
  }
  // --- INTERCEPTAÇÃO DE BLOQUEIO ---
  if (isDeviceLocked) {
    if (isShowingForgotPin) {
      isShowingForgotPin = false;
      refreshPinDigits();
      return;
    }

    enteredPin[activeDigitIndex] = (enteredPin[activeDigitIndex] + 1) % 10;
    refreshPinDigits();
    return;
  }

  // RECEIVER nao tem menu: o toque curto nao faz nada (as opcoes ficam no segurar)
  if (remoteLinkMode == LINK_MODE_RECEIVER) { linkScreenDirty = true; return; }

  if (currentVisibleItems.empty()) return;
  int n = currentVisibleItems.size();
  // clique duplo volta um: desfaz o +1 que o primeiro clique ja fez e recua mais um
  selectedIndex = menuGoBack ? (selectedIndex + 2 * n - 2) % n : (selectedIndex + 1) % n;
  resetScroll();
  renderDisplay();
}

// Barra fina crescendo no rodape enquanto segura o botao no menu: avisa "continue segurando"
// e separa um toque de um segurar. So no menu (nao em PIN, receiver, ciclos ou telas cheias).
void drawHoldProgress(int elapsedMs) {
  if (!menuOnScreen || splashActive || isTuningSetting || isDeviceLocked || isSelectingProfile) return;
  if (xSemaphoreTake(spiMutex, pdMS_TO_TICKS(5)) != pdTRUE) return;
  int w = tft.width(), y = tft.height() - 2;
  int fill = (int)((long)elapsedMs * w / (long)LONG_CLICK_TIME);
  if (fill > w) fill = w;
  tft.fillRect(0, y, fill, 2, ST77XX_CYAN);
  tft.fillRect(fill, y, w - fill, 2, ST77XX_BLACK);
  xSemaphoreGive(spiMutex);
}
void clearHoldProgress() {
  if (!menuOnScreen) return;
  if (xSemaphoreTake(spiMutex, pdMS_TO_TICKS(5)) != pdTRUE) return;
  tft.fillRect(0, tft.height() - 2, tft.width(), 2, ST77XX_BLACK);
  xSemaphoreGive(spiMutex);
}

// Grava o modo do link e reinicia nele. O link usa o radio sozinho: WiFi e BLE desligam.
static void applyLinkMode(int state) {
  preferences.begin("system", false);
  preferences.putBool("wifi_on", state == LINK_MODE_OFF);
  preferences.putBool("ble_on", false);
  preferences.putInt("link_mode", state);
  preferences.end();
  const char* msg = state == LINK_MODE_CONTROLLER ? "LINK: CONTROLLER\nRestarting...\nThen: LINK: PAIR NOW"
                  : state == LINK_MODE_RECEIVER   ? "LINK: RECEIVER\nRestarting...\nThen: Hold > PAIR"
                  : state == LINK_MODE_DUPLEX     ? "LINK: DUPLEX\nRestarting...\nThen: LINK: PAIR NOW"
                                                  : "LINK OFF\nRestarting with WiFi...";
  drawMessageScreen(msg, ST77XX_CYAN, -1, 1);
  delay(1800);
  ESP.restart();
}

void executeLongClick() {
  uiEpoch = uiEpoch + 1;
  menuOnScreen = false;  // qualquer acao longa tira o menu da tela (volta com renderDisplay)
  if (pendingRebootTime > 0) {
    pendingRebootTime = millis() + 4000; 
  }
  
  // --- CONFIRMACAO DA SELECAO DE PERFIL (retencao 3s) ---
  if (isSelectingProfile) {
    if (availableProfiles.empty()) {
      isSelectingProfile = false;
      resetScroll();
      renderDisplay();
      return;
    }

    String chosen = availableProfiles[selectedProfileIndex];

    // Mesmo padrão das outras confirmações: segurando passa [BACK] -> [LOAD], soltando escolhe.
    // Um toque rápido cai em BACK (não carrega nada por engano).
    static const String labels[2] = {"[ BACK ]", "[ LOAD ]"};
    static const uint16_t colors[2] = {ST77XX_WHITE, ST77XX_GREEN};
    int pick = -1;
    handleHoldCycle("Load? Replaces macros", -1, 2, labels, colors,
      [](int) {},
      [&pick](int state) { pick = state; });
    if (pick == 1) {
      if (loadProfile(chosen)) {
        drawMessageScreen("PROFILE LOADED!\nRebooting device...", ST77XX_GREEN, -1, 1);
        delay(1200);
        ESP.restart();
      } else {
        isSelectingProfile = false;
        showFeedbackAndReturn("LOAD FAILED!", ST77XX_RED, 1500);
      }
    } else {
      renderProfileList();
    }
    return;
  }

  // RECEIVER: segurando, as opcoes passam (BACK -> PAIR -> EXIT); soltando, vale a da tela.
  if (remoteLinkMode == LINK_MODE_RECEIVER && !isDeviceLocked) {
    static const String labels[3] = {"[ BACK ]", "[ PAIR ]", "[ EXIT LINK ]"};
    static const uint16_t colors[3] = {ST77XX_WHITE, ST77XX_YELLOW, ST77XX_RED};
    int chosen = 0;
    handleHoldCycle("RELEASE TO CHOOSE", -1, 3, labels, colors,
      [](int) {},
      [&chosen](int state) { chosen = state; });
    if (chosen == 1) { runLinkPairingScreen(); return; }
    if (chosen == 2) {
      preferences.begin("system", false);
      preferences.putInt("link_mode", LINK_MODE_OFF);
      preferences.end();
      drawMessageScreen("Exiting link...\nRestarting...", ST77XX_ORANGE, -1, 1);
      delay(1200);
      ESP.restart();
    }
    renderReceiverScreen();
    return;
  }
  
  if (isDeviceLocked) {
    if (isShowingForgotPin) {
      // Rotina de Hard Reset mantida por 5s
      if (xSemaphoreTake(spiMutex, portMAX_DELAY) == pdTRUE) {
        tft.fillScreen(ST77XX_BLACK);
        tft.setCursor(5, 10);
        tft.setTextColor(ST77XX_RED);
        tft.setTextSize(1);
        tft.println("!!! FULL RESET !!!");
        tft.setTextColor(ST77XX_WHITE);
        tft.setCursor(5, 28);
        tft.println("Keep holding to erase");
        tft.println("PIN + ALL MACROS...");
        xSemaphoreGive(spiMutex);
      }

      unsigned long startHold = millis();
      bool success = false;

      while (digitalRead(BUTTON_PIN) == LOW) {
        unsigned long elapsed = millis() - startHold;
        if (elapsed >= 5000) { success = true; break; }
        if (xSemaphoreTake(spiMutex, portMAX_DELAY) == pdTRUE) {
          int barWidth = (elapsed * tft.width()) / 5000;
          tft.fillRect(0, tft.height() - 15, barWidth, 10, ST77XX_RED);
          xSemaphoreGive(spiMutex);
        }
        delay(50);
      }

      if (success) {
        drawMessageScreen("WIPING PIN + MACROS...", ST77XX_RED);
        pinEnabled = false;
        bypassMode = BYPASS_DISABLED;
        storedPin = "1234";
        isDeviceLocked = false;
        isShowingForgotPin = false;
        pinAttemptCount = 0;
        saveSecuritySettings();

        LittleFS.begin(true);
        LittleFS.remove(activeConfigPath);
        SD_MMC.begin("/sdcard", false, false, 20000);
        SD_MMC.remove(activeConfigPath);

        delay(1500);
        ESP.restart();
      } else {
        renderForgotPinScreen();
      }
      return;
    }

    // --- DECISÃO POR RETENÇÃO: soltar rápido = confirmar; segurar = apagar/cancelar ---
    unsigned long holdStart = millis();
    const unsigned long BACK_HOLD = 1500; // segurar +1.5s aciona apagar/cancelar
    bool doBack = false;

    if (xSemaphoreTake(spiMutex, portMAX_DELAY) == pdTRUE) {
      tft.fillRect(0, tft.height() - 11, tft.width(), 11, ST77XX_BLACK);
      tft.setTextSize(1);
      tft.setTextColor(ST77XX_ORANGE);
      tft.setCursor(5, tft.height() - 11);
      tft.print("Release:OK  Hold:Del");
      xSemaphoreGive(spiMutex);
    }

    while (digitalRead(BUTTON_PIN) == LOW) {
      if (millis() - holdStart >= BACK_HOLD) { doBack = true; break; }
      vTaskDelay(pdMS_TO_TICKS(10));
    }

    if (doBack) {
      while (digitalRead(BUTTON_PIN) == LOW) vTaskDelay(pdMS_TO_TICKS(10)); // espera soltar

      bool canCancel = isRegisteringPin || isEnablingPinProtection || (folderToEnterAfterUnlock != -1);

      if (activeDigitIndex > 0) {
        // Apaga o dígito anterior e volta o cursor
        activeDigitIndex--;
        enteredPin[activeDigitIndex] = 0;
        renderLockScreen();
      } else if (canCancel) {
        // Cancela registro / ativação / entrada na pasta Security
        isRegisteringPin = false;
        isEnablingPinProtection = false;
        folderToEnterAfterUnlock = -1;
        isDeviceLocked = false;
        enteredPin[0] = enteredPin[1] = enteredPin[2] = enteredPin[3] = 0;
        showFeedbackAndReturn("Cancelled", ST77XX_ORANGE, 800);
      } else {
        // Bloqueio de boot: não há para onde cancelar; reinicia a entrada
        enteredPin[0] = enteredPin[1] = enteredPin[2] = enteredPin[3] = 0;
        renderLockScreen();
      }
      return;
    }

    // --- CONFIRMA O DÍGITO ATUAL E AVANÇA ---
    activeDigitIndex++;
    if (activeDigitIndex >= 4) {
      String enteredStr = String(enteredPin[0]) + String(enteredPin[1]) + String(enteredPin[2]) + String(enteredPin[3]);

      if (isRegisteringPin) {
        storedPin = enteredStr;
        saveSecuritySettings();
        isRegisteringPin = false;
        isDeviceLocked = false;
        activeDigitIndex = 0;
        enteredPin[0] = enteredPin[1] = enteredPin[2] = enteredPin[3] = 0;

        if (folderToEnterAfterUnlock != -1) {
          currentFolderId = folderToEnterAfterUnlock;
          folderToEnterAfterUnlock = -1;
          updateVisibleItems();
        }

        showFeedbackAndReturn("NEW PIN SAVED!", ST77XX_GREEN, 1200);
        return;
      }

      if (enteredStr == storedPin) {
        isDeviceLocked = false;
        activeDigitIndex = 0;
        enteredPin[0] = enteredPin[1] = enteredPin[2] = enteredPin[3] = 0;
        pinAttemptCount = 0; // sucesso zera o contador

        if (isEnablingPinProtection) {
          pinEnabled = true;
          isEnablingPinProtection = false;
          saveSecuritySettings();
          updateRadioMenuTexts();
          showFeedbackAndReturn("PIN Protection ON!", ST77XX_GREEN, 1200);
          return;
        }

        if (folderToEnterAfterUnlock != -1) {
          currentFolderId = folderToEnterAfterUnlock;
          folderToEnterAfterUnlock = -1;
          updateVisibleItems();
        }

        showFeedbackAndReturn("ACCESS GRANTED!", ST77XX_GREEN, 1000);
      } else {
        if (isEnablingPinProtection) {
          isDeviceLocked = false;
          isEnablingPinProtection = false;
          activeDigitIndex = 0;
          enteredPin[0] = enteredPin[1] = enteredPin[2] = enteredPin[3] = 0;
          showFeedbackAndReturn("WRONG PIN! Aborted.", ST77XX_RED, 1500);
          return;
        }

        pinAttemptCount++;
        isShowingForgotPin = true;
        activeDigitIndex = 0;
        enteredPin[0] = enteredPin[1] = enteredPin[2] = enteredPin[3] = 0;

        // Penalidade progressiva a partir da 3ª tentativa (3s, 6s, 9s... teto 30s)
        if (pinAttemptCount >= 3) {
          int penalty = (pinAttemptCount - 2) * 3;
          if (penalty > 30) penalty = 30;
          for (int s = penalty; s > 0; s--) {
            drawMessageScreen("TOO MANY TRIES\nWait " + String(s) + "s", ST77XX_RED, -1, 1);
            delay(1000);
          }
        }

        showFeedbackAndReturn("INVALID PIN!", ST77XX_RED, 1200);
      }
    } else {
      renderLockScreen();
    }
    return;
  }

  if (currentVisibleItems.empty()) return;
  int targetId = currentVisibleItems[selectedIndex];

  if (targetId == -2) {
    if (currentFolderId != -1) {
      int folderWeAreExiting = currentFolderId;
      int parentFolderId = menuDatabase[currentFolderId].parentId;
      currentFolderId = parentFolderId; 
      if (saveFolderEnabled) {
        preferences.begin("system", false);
        preferences.putInt("folder_id", currentFolderId);
        preferences.end();
      }
      updateVisibleItems(); 
      for (size_t i = 0; i < currentVisibleItems.size(); i++) {
        if (currentVisibleItems[i] == folderWeAreExiting) {
          selectedIndex = i;
          break;
        }
      }
      resetScroll();
      renderDisplay();
    }
    return;
  }

  MenuItem targetItem = menuDatabase[targetId];

  if (targetItem.isFolder) {
    currentFolderId = targetItem.id;
    if (saveFolderEnabled) {
      preferences.begin("system", false);
      preferences.putInt("folder_id", currentFolderId);
      preferences.end();
    }
    updateVisibleItems();
    resetScroll();
    renderDisplay();
    return;
  }

  // --- CONTROLLER/DUPLEX: a macro vai para o outro ESP e espera a confirmacao ---
  if ((remoteLinkMode == LINK_MODE_CONTROLLER || remoteLinkMode == LINK_MODE_DUPLEX)
      && !targetItem.content.startsWith("SYSTEM_")) {
    uint32_t seq = 0;
    int err = linkRequest(LK_MACRO, targetItem.content, &seq);
    if (err == LINK_ERR_NOT_PAIRED) { showFeedbackAndReturn("NOT PAIRED!\nHold the first item\nLINK: PAIR NOW!", ST77XX_RED, 2500); return; }
    if (err == LINK_ERR_BUSY) { showFeedbackAndReturn("LINK BUSY\nTry again", ST77XX_ORANGE, 1200); return; }
    if (err != LINK_OK) { showFeedbackAndReturn("LINK NOT READY\nRestart the ESP", ST77XX_RED, 2000); return; }
    if (xSemaphoreTake(spiMutex, portMAX_DELAY) == pdTRUE) {
      drawBaseScreenLayout("LINK: SENDING", ST77XX_CYAN);
      tft.setTextColor(ST77XX_WHITE);
      tft.setCursor(5, 24);
      tft.print(targetItem.name);
      xSemaphoreGive(spiMutex);
    }
    unsigned long t0 = millis();
    int dots = 0;
    while (linkResult(seq, nullptr) == 0 && millis() - t0 < 10000) {
      if (xSemaphoreTake(spiMutex, pdMS_TO_TICKS(20)) == pdTRUE) {
        tft.fillRect(0, 40, tft.width(), 10, ST77XX_BLACK);
        tft.setCursor(5, 40);
        tft.setTextColor(ST77XX_CYAN);
        tft.print("Waiting other ESP");
        for (int i = 0; i < dots % 4; i++) tft.print('.');
        xSemaphoreGive(spiMutex);
      }
      dots++;
      vTaskDelay(pdMS_TO_TICKS(150));
    }
    uint8_t why = 0;
    int res = linkResult(seq, &why);
    if (res == 2) showFeedbackAndReturn("DELIVERED!\nOther PC is running it", ST77XX_GREEN, 1200);
    else if (res == 4 && why == 1) showFeedbackAndReturn("REFUSED!\nOther ESP is locked\n(PIN)", ST77XX_RED, 2500);
    else if (res == 4) showFeedbackAndReturn("REFUSED!\nOther ESP is a\nCONTROLLER", ST77XX_RED, 2500);
    else showFeedbackAndReturn("NO REPLY!\nOther ESP off,\nfar or not paired?", ST77XX_RED, 2500);
    return;
  }

  // INSTALL PYTHON (WIN)
  if (targetItem.content == "SYSTEM_INSTALL_PYTHON") {
    drawMessageScreen("Opening terminal...\nTyping installer.\nPress to cancel.", ST77XX_CYAN, -1, 1);
    queueInstallCommand(CMD_INSTALL_PYTHON_WIN, "Python cmd sent");
    return;
  }
  // INSTALL LIBS (WIN)
  if (targetItem.content == "SYSTEM_INSTALL_LIBS") {
    drawMessageScreen("Opening terminal...\nInstalling libs.\nPress to cancel.", ST77XX_CYAN, -1, 1);
    queueInstallCommand(CMD_INSTALL_LIBS_WIN, "Libs cmd sent");
    return;
  }
  // RUN AGENT (WIN)
  if (targetItem.content == "SYSTEM_RUN_AGENT") {
    drawMessageScreen("Opening terminal...\nStarting agent.\nPress to cancel.", ST77XX_CYAN, -1, 1);
    queueInstallCommand(CMD_RUN_AGENT_WIN, "Agent started");
    return;
  }
  // CREATE AGENT - DOWNLOAD (o PC baixa da URL)
  if (targetItem.content == "SYSTEM_AGENT_DOWNLOAD") {
    drawMessageScreen("Opening terminal...\nPC will download agent.\nPress to cancel.", ST77XX_CYAN, -1, 1);
    queueInstallCommand(CMD_CREATE_AGENT_DOWNLOAD_WIN, "Download cmd sent");
    return;
  }
  // CREATE AGENT - OFFLINE (Base64 do SD)
  if (targetItem.content == "SYSTEM_AGENT_OFFLINE") {
    queueAgentDirect();
    return;
  }
  if (targetItem.content == "SYSTEM_AGENT_OFFLINE64") {
    drawMessageScreen("Opening PowerShell...\nTyping agent (~50s).\nPress to cancel.", ST77XX_CYAN, -1, 1);
    queueAgentOffline();
    return;
  }
  // KEYBOARD LAYOUT: segurando, os layouts passam; soltando, fica o da tela (salvo na NVS)
  if (targetItem.content == "SYSTEM_KB_LAYOUT") {
    static const String labels[2] = {"[ US ]", "[ BR ABNT2 ]"};
    static const uint16_t colors[2] = {ST77XX_CYAN, ST77XX_GREEN};
    handleHoldCycle("PC KEYBOARD LAYOUT", activeLayout, 2, labels, colors,
      [](int) {},
      [](int state) {
        activeLayout = state;
        preferences.begin("system", false);
        preferences.putInt("kb_layout", activeLayout);
        preferences.end();
        updateRadioMenuTexts(); // atualiza o label do item
        showFeedbackAndReturn(activeLayout == LAYOUT_BR ? "Layout saved: BR" : "Layout saved: US", ST77XX_GREEN, 1200);
      });
    return;
  }
  // WIFI INFO: nome da rede, senha e QR code
  if (targetItem.content == "SYSTEM_WIFI_INFO") {
    showWifiInfoScreen();
    return;
  }
  // PAIR LINK (CONTROLLER/RECEIVER)
  if (targetItem.content == "SYSTEM_LINK_PAIR") {
    runLinkPairingScreen();
    return;
  }
  // HELP QR
  if (targetItem.content == "SYSTEM_HELP") {
    displayQRCode();
    resetScroll();
    renderDisplay();
    return;
  }
  // LOAD PROFILE: le /profiles/, entra no modo de selecao
  if (targetItem.content == "SYSTEM_LOAD_PROFILE") {
    availableProfiles = listProfiles();
    selectedProfileIndex = 0;
    isSelectingProfile = true;
    renderProfileList();
    return;
  }
  // CLIPBOARD: agora e o Link DUPLEX + agent.py nos dois PCs
  if (targetItem.content == "SYSTEM_CLIPBOARD") {
    static const String labels[2] = {"[ BACK ]", "[ GO DUPLEX ]"};
    static const uint16_t colors[2] = {ST77XX_WHITE, ST77XX_CYAN};
    int chosen = 0;
    handleHoldCycle("CLIPBOARD = LINK DUPLEX", -1, 2, labels, colors,
      [](int) {},
      [&chosen](int state) { chosen = state; });
    if (chosen == 1) applyLinkMode(LINK_MODE_DUPLEX);
    else showFeedbackAndReturn("Cancelled", ST77XX_ORANGE, 800);
    return;
  }
  // ROTAÇÃO
  if (targetItem.content == "SYSTEM_ROTATE") {
    String labels[4] = {"[0 deg]", "[90 deg]", "[180 deg]", "[270 deg]"};
    uint16_t colors[4] = {ST77XX_CYAN, ST77XX_CYAN, ST77XX_CYAN, ST77XX_CYAN};
    handleHoldCycle("TUNING ROTATION", rotationSetting, 4, labels, colors,
      [](int state) {
        // girar muda largura e altura: limpa a tela toda e redesenha o cabecalho na orientacao nova
        // (o ciclo desenha o rotulo logo depois)
        rotationSetting = state;
        if (xSemaphoreTake(spiMutex, portMAX_DELAY) == pdTRUE) {
          tft.setRotation(rotationSetting);
          drawBaseScreenLayout("TUNING ROTATION", ST77XX_WHITE);
          xSemaphoreGive(spiMutex);
        }
      },
      [](int state) {
        preferences.begin("system", false);
        preferences.putInt("rotation", rotationSetting);
        preferences.end();
        showFeedbackAndReturn("Rotation Saved!", ST77XX_GREEN, 1000);
      }
    );
    return;
  }
  // WIFI AP
  if (targetItem.content == "SYSTEM_TOGGLE_WIFI") {
    handleHoldToggle("TUNING WIFI AP", wifiEnabled,
      [](bool state) {
        wifiEnabled = state;
        updateRadioMenuTexts();
      },
      [](bool state) {
        wifiEnabled = !state; 
        setWiFiState(state);  
        if (state && wifiEnabled && wifiApOk) {
          showWifiInfoScreen();  // ligou: mostra rede, senha e QR para entrar
        } else if (state && wifiEnabled) {
          showFeedbackAndReturn("WiFi FAILED to start\nPhones won't see it.\nTurn the ESP off/on", ST77XX_RED, 3500);
        } else if (state) {
          showFeedbackAndReturn("WiFi ON after restart\nThen: WiFi Info", ST77XX_GREEN, 2000);
        } else {
          showFeedbackAndReturn("WiFi AP OFF!", ST77XX_RED, 1000);
        }
      }
    );
    return;
  }
  // BLE
  if (targetItem.content == "SYSTEM_TOGGLE_BLE") {
    handleHoldToggle("TUNING BLUETOOTH BLE", bleEnabled,
      [](bool state) {
        bleEnabled = state;
        updateRadioMenuTexts();
      },
      [](bool state) {
        bleEnabled = !state;
        setBLEState(state);
        if (!state) showFeedbackAndReturn("Bluetooth OFF!", ST77XX_RED, 1000);
        else if (!bleEnabled) showFeedbackAndReturn("BLE ON after restart", ST77XX_GREEN, 2000);   // estava no Link: reinicia
        else if (bleRadioOk) showFeedbackAndReturn("BLE ON. On the phone\nlook for:\n" + bleDeviceName, ST77XX_GREEN, 3000);
        else showFeedbackAndReturn("BLE FAILED to start\nPhones won't see it.\nTurn the ESP off/on", ST77XX_RED, 3500);
      }
    );
    return;
  }
  // LINK MODE: segurando passam OFF, CONTROLLER, RECEIVER, DUPLEX; soltando, reinicia no modo da tela
  if (targetItem.content == "SYSTEM_TOGGLE_LINK") {
    String labels[4] = {"[OFF]", "[CONTROLLER]", "[RECEIVER]", "[DUPLEX]"};
    uint16_t colors[4] = {ST77XX_RED, ST77XX_CYAN, ST77XX_GREEN, ST77XX_YELLOW};
    handleHoldCycle("TUNING WIRELESS LINK", remoteLinkMode, 4, labels, colors,
      [](int) {},
      [](int state) {
        if (state == remoteLinkMode) { showFeedbackAndReturn("No change", ST77XX_ORANGE, 800); return; }
        applyLinkMode(state);
      }
    );
    return;
  }
  // SAVE FOLDER
  if (targetItem.content == "SYSTEM_TOGGLE_SAVE_FOLDER") {
    handleHoldToggle("TUNING MEMORY FOLDER", saveFolderEnabled,
      [](bool state) {
        saveFolderEnabled = state;
        updateRadioMenuTexts();
      },
      [](bool state) {
        saveFolderEnabled = !state;
        setSaveFolderState(state);
        showFeedbackAndReturn(state ? "Folder Memory ON!" : "Folder Memory OFF!", state ? ST77XX_GREEN : ST77XX_RED, 1000);
      }
    );
    return;
  }
  // DIAGNOSTICS
  if (targetItem.content == "SYSTEM_TOGGLE_BOOT_DIAG") {
    handleHoldToggle("TUNING DIAGNOSTICS", bootDiagEnabled,
      [](bool state) {
        bootDiagEnabled = state;
        updateRadioMenuTexts();
      },
      [](bool state) {
        bootDiagEnabled = state;
        preferences.begin("system", false);
        preferences.putBool("boot_diag", bootDiagEnabled);
        preferences.end();
        showFeedbackAndReturn("Diags Saved!", ST77XX_GREEN, 1000);
      }
    );
    return;
  }
  // PIN PROTECTION
  if (targetItem.content == "SYSTEM_TOGGLE_PIN") {
    if (!pinEnabled) {
      isEnablingPinProtection = true;
      isDeviceLocked = true;
      activeDigitIndex = 0;
      enteredPin[0] = enteredPin[1] = enteredPin[2] = enteredPin[3] = 0;
      renderLockScreen();
    } else {
      handleHoldToggle("TUNING PIN PROTECTION", pinEnabled,
        [](bool state) {
          pinEnabled = state;
          updateRadioMenuTexts();
        },
        [](bool state) {
          pinEnabled = state;
          saveSecuritySettings();
          showFeedbackAndReturn("PIN Protection OFF!", ST77XX_RED, 1000);
        }
      );
    }
    return;
  }
  // BYPASS MODE (Tuning Handler adicionado para corrigir o bypass de segurança)
  if (targetItem.content == "SYSTEM_TOGGLE_BYPASS") {
    String labels[4] = {"[OFF]", "[GRACE]", "[BLE ONLY]", "[USB ONLY]"};
    uint16_t colors[4] = {ST77XX_RED, ST77XX_YELLOW, ST77XX_CYAN, ST77XX_GREEN};
    handleHoldCycle("TUNING BYPASS MODE", bypassMode, 4, labels, colors,
      [](int state) {
        bypassMode = state;
        updateRadioMenuTexts();
      },
      [](int state) {
        bypassMode = state;
        saveSecuritySettings();
        showFeedbackAndReturn("Bypass Configured!", ST77XX_GREEN, 1000);
      }
    );
    return;
  }
  // TYPING DELAY
  if (targetItem.content == "SYSTEM_TOGGLE_TYPING_DELAY") {
    handleHoldTuner("TUNING TYPING SPEED", globalTypingDelay, 1, 50, "ms", ST77XX_YELLOW,
      [](int val) {
        globalTypingDelay = val;
        updateRadioMenuTexts();
      },
      [](int val) {
        globalTypingDelay = val;
        saveSecuritySettings();
        showFeedbackAndReturn("Saved Speed: " + String(globalTypingDelay) + "ms", ST77XX_GREEN, 1000);
      }
    );
    return;
  }
  // CHANGE PIN
  if (targetItem.content == "SYSTEM_CHANGE_PIN") {
    isRegisteringPin = true;
    isDeviceLocked = true;
    activeDigitIndex = 0;
    enteredPin[0] = enteredPin[1] = enteredPin[2] = enteredPin[3] = 0;
    renderLockScreen();
    return;
  }
  // FACTORY WIPE
  if (targetItem.content == "SYSTEM_VOLUNTARY_WIPE") {
    if (xSemaphoreTake(spiMutex, portMAX_DELAY) == pdTRUE) {
      tft.fillScreen(ST77XX_BLACK);
      tft.setCursor(5, 10);
      tft.setTextColor(ST77XX_RED);
      tft.setTextSize(1);
      tft.println("!!! FACTORY WIPE !!!");
      tft.setTextColor(ST77XX_WHITE);
      tft.setCursor(5, 30);
      tft.println("Hold button for 3s");
      tft.println("to wipe everything.");
      xSemaphoreGive(spiMutex);
    }
    
    unsigned long startHold = millis();
    bool success = false;
    
    while (digitalRead(BUTTON_PIN) == LOW) {
      unsigned long elapsed = millis() - startHold;
      if (elapsed >= 3000) {
        success = true;
        break;
      }
      if (xSemaphoreTake(spiMutex, portMAX_DELAY) == pdTRUE) {
        tft.fillRect(5, 60, (elapsed * 150) / 3000, 8, ST77XX_RED);
        xSemaphoreGive(spiMutex);
      }
      delay(50);
    }
    
    if (success) {
      drawMessageScreen("RESETTING MACROS...", ST77XX_RED);
      if (xSemaphoreTake(spiMutex, portMAX_DELAY) == pdTRUE) {
        myFS->remove(activeConfigPath);
        xSemaphoreGive(spiMutex);
      }
      delay(1500);
      ESP.restart(); 
    } else {
      showFeedbackAndReturn("Reset Aborted!", ST77XX_GREEN, 1000);
    }
    return;
  }
  // USB PENDRIVE (MSC): confirma, grava a flag e reinicia como pendrive
  if (targetItem.content == "SYSTEM_USB_MSC") {
    if (xSemaphoreTake(spiMutex, portMAX_DELAY) == pdTRUE) {
      tft.fillScreen(ST77XX_BLACK);
      tft.setCursor(5, 8);
      tft.setTextColor(ST77XX_CYAN);
      tft.setTextSize(1);
      tft.println("ENTER PENDRIVE MODE?");
      tft.setTextColor(ST77XX_WHITE);
      tft.setCursor(5, 28);
      tft.println("Keyboard will be OFF.");
      tft.setCursor(5, 40);
      tft.println("Hold 3s to confirm.");
      xSemaphoreGive(spiMutex);
    }

    unsigned long startHold = millis();
    bool success = false;

    while (digitalRead(BUTTON_PIN) == LOW) {
      unsigned long elapsed = millis() - startHold;
      if (elapsed >= 3000) { success = true; break; }
      if (xSemaphoreTake(spiMutex, portMAX_DELAY) == pdTRUE) {
        tft.fillRect(5, 60, (elapsed * 150) / 3000, 8, ST77XX_CYAN);
        xSemaphoreGive(spiMutex);
      }
      delay(50);
    }

    if (success) {
      preferences.begin("system", false);
      preferences.putBool("usb_msc", true);
      preferences.end();

      drawMessageScreen("ENTERING PENDRIVE...\nRebooting device...", ST77XX_CYAN, -1, 1);
      delay(1200);
      ESP.restart();
    } else {
      showFeedbackAndReturn("Cancelled", ST77XX_ORANGE, 1000);
    }
    return;
  }

  if (xSemaphoreTake(spiMutex, portMAX_DELAY) == pdTRUE) {
    tft.fillScreen(ST77XX_BLACK);
    tft.setCursor(5, 10);
    tft.setTextColor(ST77XX_YELLOW);
    tft.setTextSize(1);
    tft.println("Running Macro...");
    tft.setCursor(5, tft.height() / 2 - 8);
    tft.setTextColor(ST77XX_WHITE);
    tft.setTextSize(2);
    tft.print(targetItem.name);
    xSemaphoreGive(spiMutex);
  }

  executeAction(targetItem.content);
}

#endif
