#ifndef CONFIG_H
#define CONFIG_H

#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <freertos/semphr.h>
#include <freertos/queue.h>

#include <Adafruit_GFX.h>
#include <Arduino.h>
#include "USB.h"
#include "USBHIDKeyboard.h"
#include <USBHIDMouse.h>
#include <Adafruit_ST7735.h>
#include <ESPAsyncWebServer.h>
#include <DNSServer.h>
#include <vector>
#include <Preferences.h>
#include <FS.h>
#include <SD_MMC.h>
#include <LittleFS.h>
#include <esp_now.h>

// --- Hardware Pinout ---
#define TFT_SCLK               10
#define TFT_MOSI               11
#define TFT_CS                 12
#define TFT_DC                 13
#define TFT_RST                14
#define TFT_BL                 38 
#define BUTTON_PIN             0 

// --- Configurações Físicas Corretas do Cartão SD (SDMMC 4-Bit) ---
#define SD_CLK_PIN             17
#define SD_CMD_PIN             18  // CMD (MOSI no SPI)
#define SD_D0_PIN              16  // DAT0 (MISO no SPI)
#define SD_D1_PIN              15  // DAT1
#define SD_D2_PIN              48  // DAT2
#define SD_D3_PIN              47  // DAT3 / Card Detect / CS

// --- Configurações Gerais do Sistema ---
#define CONFIG_FILE_PATH       "/config.json"         
#define WIFI_SSID_PREFIX       "ESPKey"            
// Senha do WiFi: uma por aparelho, sorteada no primeiro boot e gravada na NVS
// ("system"/"wifi_pass"). Aparece na tela em System Config > WiFi Info.
#define PORTAL_IP_STR          "192.168.4.1"          
#define MDNS_HOSTNAME          "espkey"
#define ST77XX_DARKGREY        0x4208 

// --- Modos de Bypass de Segurança ---
#define BYPASS_DISABLED        0
#define BYPASS_GRACE           1
#define BYPASS_BLE             2
#define BYPASS_USB             3

// --- Estados de Modo de Link Remoto (ESP-NOW) ---
#define LINK_MODE_OFF          0
#define LINK_MODE_CONTROLLER   1
#define LINK_MODE_RECEIVER     2
#define LINK_MODE_DUPLEX       3   // envia e recebe (a ponte de clipboard e DUPLEX + agent.py)

// --- Link: tipos de mensagem no ar, limites e erros (LinkEngine.h) ---
enum LinkKind : uint8_t { LK_DATA = 1, LK_ACK = 2, LK_PAIR = 3, LK_MACRO = 4, LK_TYPE = 5, LK_NACK = 6, LK_HELLO = 7 };
#define LINK_MAX_MSG           16384
enum LinkErr { LINK_OK = 0, LINK_ERR_NOT_PAIRED, LINK_ERR_NO_LINK, LINK_ERR_BUSY, LINK_ERR_TOO_BIG, LINK_ERR_EMPTY };

// --- Comandos de texto (Commands.h): de onde veio ---
enum CmdSrc : uint8_t { SRC_BLE = 0, SRC_SERIAL = 1 };
#define SERIAL_LINE_MAX        22000 // maior linha aceita na COM (16 KB em base64 + comando)

// --- Definições de Memória e Transmissão ---
#define SERIAL_RX_BUF_SIZE     4096  // Tamanho do buffer circular da porta serial
#define CLIPBOARD_MAX_TEXT     16384 // Teto do texto da ponte de clipboard (CB_MAX_MSG em ClipboardBridge.h)
#define STACK_SIZE_HID         6144  // tarefa unica do teclado/mouse (macros, texto, instaladores)
#define STACK_SIZE_BUTTON      6144  // tambem recarrega o menu (JSON) quando a web salva
#define STACK_SIZE_DISPLAY     2048 

struct MenuItem {
  String name;
  String content;
  bool isFolder = false;
  int parentId = -1; // ID da pasta pai (-1 indica que está na raiz)
  int id = -1;       // ID próprio para mapeamento na árvore
};

// Definição dos comandos síncronos da Fila BLE
enum BleCommand {
  CMD_NONE = 0,
  CMD_SYNC_CONFIG = 1
};


// Mutex de proteção do barramento SPI compartilhado
extern SemaphoreHandle_t spiMutex;
extern SemaphoreHandle_t usbMutex;

// Gerenciadores do FreeRTOS globais
extern SemaphoreHandle_t buttonSemaphore;
extern QueueHandle_t bleCommandQueue;
extern TaskHandle_t displayTaskHandle;

// Assinaturas de controle de tarefas
void IRAM_ATTR buttonISR();

// Controle de Automações em Segundo Plano (fila unica em ActionEngine.h)
extern volatile bool macroPaused;
extern volatile bool configReloadRequested; // web salvou o JSON: a tarefa do botao recarrega o menu
extern volatile bool stopRequested;         // pagina BLE pediu STOP: a tarefa do botao cancela tudo

// Declaração de variáveis globais
extern Adafruit_ST7735 tft;
extern USBHIDKeyboard Keyboard;
extern USBHIDMouse Mouse;
extern AsyncWebServer server;
extern DNSServer dnsServer;

// Gerenciadores da Árvore de Menus
extern std::vector<MenuItem> menuDatabase;     // Armazena todos os itens e pastas estruturados
extern std::vector<int> currentVisibleItems;   // IDs dos itens visíveis no nível atual
extern int currentFolderId;                    // ID da pasta em que o usuário está no momento (-1 = raiz)
extern int selectedIndex;                      // Índice do cursor focado na lista visível

extern bool longClickExecuted;
const unsigned long DEBOUNCE_TIME = 50;
const unsigned long LONG_CLICK_TIME = 800; 
const unsigned long DOUBLE_CLICK_TIME = 320; // dois cliques dentro deste tempo = voltar um item

extern Preferences preferences;
extern int rotationSetting;
extern String activeSSID;
extern String wifiPassword;
extern volatile bool menuOnScreen;   // Display.h: o menu esta na tela
extern int globalTypingDelay;

// Controle de estado das interfaces de rádio
extern bool wifiEnabled;
extern bool bleEnabled;
extern bool saveFolderEnabled; 
extern bool bootDiagEnabled;

extern bool pinEnabled;
extern int bypassMode;
extern String storedPin;
extern bool isDeviceLocked;
extern bool isDebugging;

// Ponteiro global para o sistema de arquivos ativo
extern FS* myFS;
extern bool sdCardMounted;
extern bool usbMscMode;
extern String activeConfigPath; 

extern int remoteLinkMode;
extern uint8_t broadcastAddress[6]; 
extern unsigned long pendingRebootTime; 

enum KbLayout { LAYOUT_US = 0, LAYOUT_BR = 1 };
extern int activeLayout;

// Comando embutido do Create Agent - Download (o PC baixa da URL)
const char* CMD_CREATE_AGENT_DOWNLOAD_WIN =
  "mkdir \"%USERPROFILE%\\ESPKeyAgent\" 2>nul\n"
  "cd /d \"%USERPROFILE%\\ESPKeyAgent\" && curl -L -s -S -o agent.py https://infopreco.com/ble/agent/agent.py\n";

const char* CMD_INSTALL_PYTHON_WIN =
  "mkdir \"%USERPROFILE%\\ESPKeyAgent\\python\" 2>nul\n"
  "cd /d \"%USERPROFILE%\\ESPKeyAgent\" && curl -L -s -S -o python.zip https://www.python.org/ftp/python/3.12.7/python-3.12.7-embed-amd64.zip\n"
  "tar -xf python.zip -C \"python\" && del python.zip\n"
  "cd python\n"
  "echo python312.zip>python312._pth\n"
  "echo.>>python312._pth\n"
  "echo import site>>python312._pth\n"
  "curl -L -s -S -o get-pip.py https://bootstrap.pypa.io/get-pip.py\n"
  "python.exe get-pip.py && del get-pip.py\n";
 
const char* CMD_INSTALL_LIBS_WIN =
  "cd /d \"%USERPROFILE%\\ESPKeyAgent\\python\" && python.exe -m pip install -q pyserial pyperclip\n";

const char* CMD_RUN_AGENT_WIN =
  "cd /d \"%USERPROFILE%\\ESPKeyAgent\" && \"python\\python.exe\" agent.py\n";

// Assinatura de Funções
void setWiFiState(bool enable);
void setBLEState(bool enable);
void setSaveFolderState(bool enable); 
void drawMessageScreen(String message, uint16_t color, int textY = -1, int textSize = 1);
void executeAction(String jsonStr);   // macro: substitui a que estiver rodando
void stopActiveMacro();               // cancela tudo (botao de panico)
bool isHidBusy();
void cancelAllHid();
bool queueText(const String& text);   // texto literal, na ordem
bool queueKey(const String& keyName);
bool queueMouse(const String& cmd);
void queueRemoteMacro(const String& jsonStr);
void queueInstallCommand(const char* cmd, const String& feedback);
void queueAgentDirect();
void queueAgentOffline();
void setupHidQueue();
void startHidTask();
void updateRadioMenuTexts();
void resetScroll();
void renderLockScreen();
void renderDisplay();
void setupLinkMode();        // link sem fio (LinkEngine.h): pareado, criptografado, com confirmacao
bool linkIsPaired();
uint16_t linkPairCode();
int  linkRequest(uint8_t kind, const String& payload, uint32_t* seqOut); // LinkErr
int  linkResult(uint32_t seq, uint8_t* why); // 0 pendente, 2 entregue, 3 sem resposta, 4 recusado
void linkStartPairing();
void linkCancelPairing();
int  linkPairStatus();                // 0 parado, 1 procurando, 2 pareado agora, 3 tempo esgotado
// O outro ESP (sinal de vida a cada 3 s; sem noticia por 10 s = fora)
bool linkPeerOnline();
int  linkPeerRssi();                  // dBm do ultimo pacote dele
int  linkSignalLevel(int rssi);       // 1..4 barras
bool linkPeerCom();                   // o PC dele esta com a pagina/agente aberto
bool linkPeerLocked();
int  linkPeerMode();
void linkHelloSoon();                 // manda o sinal de vida ja (ex.: a COM daqui abriu)
void serialPeerLine();                // "PEER ..." na COM (pagina)
// Avisos curtos no rodape do menu (qualquer tarefa pode pedir; o loop() desenha)
void postNotice(const char* s, uint16_t color);
// Radios conferidos de verdade (nao so "ligados na configuracao"):
extern bool wifiApOk;         // a rede WiFi do aparelho subiu (WebServerHandler.h)
extern bool bleRadioOk;       // o anuncio BLE subiu (BleHandler.h)
extern String bleDeviceName;  // nome que o celular mostra na lista
bool bleAdvertisingActive();
bool bleStartAdvertisingChecked();
void noticeTick();
void showConnectedSplash();
extern volatile uint32_t uiEpoch;     // muda quando a tela troca por acao do usuario ou macro
extern volatile bool splashActive;
void showWifiInfoScreen();
void serialProtoLine(const String& s);  // linha de protocolo na COM (nao trava sem ninguem lendo)
void deviceProtoLine(const String& s);  // COM + BLE
bool drawFooterMessage(const String& s, uint16_t color); // rodape do menu ("" = normal)
void drawHoldProgress(int elapsedMs);  // barra crescendo enquanto segura (menu)
void clearHoldProgress();
extern volatile bool menuGoBack;       // o proximo clique curto no menu volta um item
void handleCommand(String msg, uint8_t src);
void startSerialCommands();
void transmitConfig(uint8_t src);
void loadOrCreateWifiPassword();
void renderReceiverScreen(); 
void setupMassStorageMode(); 
#endif
