#include <SPI.h> 

// O ESP precisa ser teclado/mouse USB E porta COM ao mesmo tempo (pagina, agente, link).
// Isso so funciona com a pilha USB "OTG (TinyUSB)". No modo "Hardware CDC" a COM some
// quando o teclado liga.
#if ARDUINO_USB_MODE
#error "ESPKey: em Ferramentas (Tools), escolha  USB Mode: USB-OTG (TinyUSB)  e  USB CDC On Boot: Enabled"
#endif
#include <DNSServer.h>
#include <Preferences.h>

#include "Config.h"
#include "FileSystem.h"
#include "WebServerHandler.h"
#include "Display.h"
#include "BleHandler.h"
#include "RadioManager.h"
#include "MassStorage.h"
#include "LinkEngine.h"
#include "Commands.h"

// Inicialização de hardware
Adafruit_ST7735 tft = Adafruit_ST7735(TFT_CS, TFT_DC, TFT_RST);
USBHIDKeyboard Keyboard;
USBHIDMouse Mouse;
AsyncWebServer server(80);
DNSServer dnsServer;

// Banco de dados do Menu
std::vector<MenuItem> menuDatabase;     
std::vector<int> currentVisibleItems;   
int currentFolderId = -1;              
int selectedIndex = 0;                 

// Controle das preferências e rotação
Preferences preferences;
int rotationSetting = 1; 
String activeSSID = ""; 
String wifiPassword ="";

// Gerenciadores de Tarefas e Sinais do FreeRTOS
TaskHandle_t displayTaskHandle = NULL;
volatile bool macroPaused = false;
volatile bool configReloadRequested = false;
volatile bool stopRequested = false;

SemaphoreHandle_t buttonSemaphore = NULL;
QueueHandle_t bleCommandQueue = NULL;
SemaphoreHandle_t spiMutex = NULL; // Instancia o Mutex de Hardware
SemaphoreHandle_t usbMutex = NULL; 

FS* myFS = NULL;
bool sdCardMounted = false;
bool usbMscMode = false;

// INTERRUPÇÃO POR HARDWARE (ISR): Executada instantaneamente ao clicar no botão físico
void IRAM_ATTR buttonISR() {
  BaseType_t xHigherPriorityTaskWoken = pdFALSE;
  // Entrega o semáforo liberando a tarefa do botão
  xSemaphoreGiveFromISR(buttonSemaphore, &xHigherPriorityTaskWoken);
  if (xHigherPriorityTaskWoken) {
    portYIELD_FROM_ISR();
  }
}

// TAREFA ASSÍNCRONA 1: Gerenciador de cliques com debounce e pânico (Consumo de CPU: 0% em espera)
void buttonTask(void *pvParameters) {
  unsigned long lastPressTime = 0;
  unsigned long lastShortRelease = 0;  // para detectar o clique duplo (voltar um item)
  bool longClickExecuted = false;

  while (true) {
    // Dorme profundamente até receber o sinal da interrupção física
    if (xSemaphoreTake(buttonSemaphore, portMAX_DELAY) == pdTRUE) {
      // Pedido da web (configuracao salva): o menu e recarregado AQUI, na mesma tarefa
      // que navega nele, para a lista nunca mudar no meio de um clique.
      if (configReloadRequested) {
        configReloadRequested = false;
        stopActiveMacro();
        loadConfiguration();
        resetScroll();
        renderDisplay();
        continue;
      }

      // Pedido de parar vindo da pagina BLE (mesmo efeito do botao de panico)
      if (stopRequested) {
        stopRequested = false;
        stopActiveMacro();
        continue;
      }

      // Filtro de Debounce por Hardware (150ms)
      if (millis() - lastPressTime < 150) continue;
      lastPressTime = millis();

      // Botão de Pânico: se houver macro ou digitação em andamento, qualquer toque cancela tudo
      if (isHidBusy()) {
        stopActiveMacro();
        continue;
      }

      longClickExecuted = false;
      // Monitora se o botão continua pressionado para detectar clique longo.
      // Enquanto segura, uma barra cresce no rodapé do menu (avisa que vai confirmar).
      while (digitalRead(BUTTON_PIN) == LOW) {
        unsigned long held = millis() - lastPressTime;
        if (held >= LONG_CLICK_TIME) {
          lastShortRelease = 0;      // segurou: não conta como parte de um clique duplo
          executeLongClick();
          longClickExecuted = true;
          break;
        }
        drawHoldProgress((int)held);
        vTaskDelay(pdMS_TO_TICKS(20));
      }
      if (!longClickExecuted) clearHoldProgress();

      // --- FILTRO DE ESTABILIZAÇÃO DE SUBIDA ---
      // O botão foi solto! Aguarda 100ms para os contatos elétricos estabilizarem
      vTaskDelay(pdMS_TO_TICKS(100));
      
      // Limpa do semáforo qualquer sinal espúrio de ruído gerado ao soltar o botão
      xSemaphoreTake(buttonSemaphore, 0);

      // Se o botão foi solto antes do tempo limite, executa clique curto.
      // Dois cliques curtos seguidos (dentro de DOUBLE_CLICK_TIME) = voltar um item no menu.
      if (!longClickExecuted) {
        menuGoBack = lastShortRelease && (millis() - lastShortRelease < DOUBLE_CLICK_TIME);
        executeShortClick();
        // depois de voltar, zera: o próximo clique avança de novo (não encadeia vários "voltar")
        lastShortRelease = menuGoBack ? 0 : millis();
        menuGoBack = false;
      }
    }
  }
}

// TAREFA ASSÍNCRONA 2: Controle de Scroll protegido por Mutex SPI
void displayTask(void *pvParameters) {
  TickType_t xLastWakeTime = xTaskGetTickCount();
  const TickType_t xFrequency = pdMS_TO_TICKS(30);

  while (true) {
    // Tenta obter o barramento SPI. Se livre, atualiza o scroll
    if (xSemaphoreTake(spiMutex, pdMS_TO_TICKS(25)) == pdTRUE) {
      handleScrollText();
      xSemaphoreGive(spiMutex);
    }
    vTaskDelayUntil(&xLastWakeTime, xFrequency);
  }
}

// Função Auxiliar de Desenho de Log na Tela
void printDiagnosticStep(String stepTitle, String detail, uint16_t color, int delayTime) {
  if (bootDiagEnabled) {
    tft.fillScreen(ST77XX_BLACK);
    tft.setCursor(5, 5);
    tft.setTextColor(ST77XX_YELLOW);
    tft.setTextSize(1);
    tft.println("ESPKEY BOOT SYSTEM");
    tft.drawFastHLine(0, 18, tft.width(), ST77XX_DARKGREY);
    
    tft.setCursor(5, 25);
    tft.setTextColor(ST77XX_WHITE);
    tft.println(stepTitle);
    
    tft.setCursor(5, 45);
    tft.setTextColor(color);
    tft.println(detail);
    
    delay(delayTime);
  }
}

void setup() {
  Serial.setRxBufferSize(SERIAL_RX_BUF_SIZE); 
  Serial.begin(115200);
  
  // Inicializa o gerador interno usando ruído real de hardware do ESP32
  randomSeed(esp_random()); 

  // Criação dos Gerenciadores do FreeRTOS
  spiMutex = xSemaphoreCreateMutex();
  usbMutex = xSemaphoreCreateMutex();
  buttonSemaphore = xSemaphoreCreateBinary();
  bleCommandQueue = xQueueCreate(10, sizeof(BleCommand)); 
  setupHidQueue(); // fila do teclado/mouse: existe antes de qualquer radio poder pedir algo
  
  // Configuração física das linhas de controle do Display e Botão
  pinMode(TFT_CS, OUTPUT);
  digitalWrite(TFT_CS, HIGH); 
  pinMode(TFT_BL, OUTPUT);
  digitalWrite(TFT_BL, HIGH); 
  pinMode(BUTTON_PIN, INPUT_PULLUP);

  // --- 1. CARREGAMENTO PRECOCE DAS PREFERÊNCIAS (NVS) ---
  // Lemos as configurações primeiro para saber a rotação e o estado do PIN imediatamente
  preferences.begin("system", false);
  rotationSetting   = preferences.getInt("rotation", 1); 
  wifiEnabled       = preferences.getBool("wifi_on", true);
  bleEnabled        = preferences.getBool("ble_on", false);
  saveFolderEnabled = preferences.getBool("save_folder", true);
  bootDiagEnabled   = preferences.getBool("boot_diag", false);

  pinEnabled        = preferences.getBool("pin_enabled", false);
  bypassMode        = preferences.getInt("bypass_mode", BYPASS_DISABLED);
  storedPin         = preferences.getString("stored_pin", "1234");
  remoteLinkMode    = preferences.getInt("link_mode", LINK_MODE_OFF);
  globalTypingDelay = preferences.getInt("typing_delay", 5);

  usbMscMode        = preferences.getBool("usb_msc", false);
  // Versao antiga tinha um modo "clipboard" separado: agora e o Link DUPLEX (+ agent.py)
  if (preferences.getBool("clip_mode", false)) {
    preferences.putBool("clip_mode", false);
    preferences.putInt("link_mode", LINK_MODE_DUPLEX);
    remoteLinkMode = LINK_MODE_DUPLEX;
  }
  activeLayout      = preferences.getInt("kb_layout", LAYOUT_US);

  preferences.end(); // Fecha transacao NVS de leitura de boot
  loadOrCreateWifiPassword(); // senha do WiFi deste aparelho (sorteada no primeiro boot)
  
  // Se a proteção por PIN estiver ativa, o dispositivo inicia bloqueado por padrão
  isDeviceLocked = pinEnabled;

  // --- 2. INICIALIZAÇÃO ÚNICA DO DISPLAY (Usa a rotação carregada da NVS) ---
  SPI.begin(TFT_SCLK, -1, TFT_MOSI, -1); 
  tft.initR(INITR_MINI160x80); 
  tft.setRotation(rotationSetting); // Aplica a rotação correta desde o início do boot sem flickering
  tft.invertDisplay(true); 
  tft.setTextWrap(true);

  // --- 3. SEGUIMENTO DA INICIALIZAÇÃO PADRÃO (Sem telas de espera!) ---
  
  // --- ETAPA 1: ARMAZENAMENTO ---
  printDiagnosticStep("ETAPA 1/4: STORAGE", "Initializing SD Card...", ST77XX_WHITE, 500);
  SD_MMC.setPins(SD_CLK_PIN, SD_CMD_PIN, SD_D0_PIN, SD_D1_PIN, SD_D2_PIN, SD_D3_PIN);
  
  if (SD_MMC.begin("/sdcard", false, false, 20000)) {
    myFS = &SD_MMC;
    sdCardMounted = true;
    printDiagnosticStep("ETAPA 1/4: STORAGE", "SUCCESS:\nSD Card (4-bit mode)", ST77XX_GREEN, 2000);
  } else {
    if (LittleFS.begin(true)) {
      myFS = &LittleFS;
      sdCardMounted = false;
      printDiagnosticStep("ETAPA 1/4: STORAGE", "FALLBACK:\nInternal Flash (LittleFS)", ST77XX_YELLOW, 2000);
    } else {
      printDiagnosticStep("ETAPA 1/4: STORAGE", "CRITICAL ERROR:\nNo Storage Mounted!", ST77XX_RED, 3000);
    }
  }

  // --- DESVIO PARA MODO PENDRIVE (USB MSC) ---
  // Neste ponto o SD ja foi montado (ETAPA 1) mas nada de USB/HID subiu
  // ainda. Se a flag estiver ligada e houver SD, assumimos a persona de
  // armazenamento e NAO seguimos para config/radio/HID/menu.
  if (usbMscMode && sdCardMounted) {
    setupMassStorageMode(); // nao retorna: laco ate a saida por retencao
    return;                 // defensivo
  }
  // Fail-safe: flag ligada mas sem SD (caiu no LittleFS) -> limpa e segue normal
  if (usbMscMode && !sdCardMounted) {
    preferences.begin("system", false);
    preferences.putBool("usb_msc", false);
    preferences.end();
    usbMscMode = false;
  }

  // --- ETAPA 2: CONFIGURAÇÃO ---
  printDiagnosticStep("ETAPA 2/4: CONFIGURATION", "Reading config.json...", ST77XX_WHITE, 500);
  resolveActiveConfigPath(); 
  loadConfiguration();
  printDiagnosticStep("ETAPA 2/4: CONFIGURATION", "SUCCESS:\nMenu parsed to RAM", ST77XX_GREEN, 2000);

  // --- ETAPA 3: PROTOCOLO DE RÁDIO ---
  if (remoteLinkMode != LINK_MODE_OFF) {
    printDiagnosticStep("ETAPA 3/4: RF PROTOCOL", "Mode: ESP-NOW Link\nInitializing wireless link...", ST77XX_BLUE, 1500);
    setupLinkMode();
    bleInitialized = false;
  }
  else if (bleEnabled) {
    printDiagnosticStep("ETAPA 3/4: RF PROTOCOL", "Mode: Bluetooth (BLE)\nInitializing stack...", ST77XX_BLUE, 1500);
    bool ok = setupBLE();
    bleInitialized = BLEDevice::getInitialized();
    if (ok) printDiagnosticStep("ETAPA 3/4: RF PROTOCOL", "SUCCESS:\nPhone list shows:\n" + bleDeviceName, ST77XX_GREEN, 3000);
    else    printDiagnosticStep("ETAPA 3/4: RF PROTOCOL", "FAILED:\nBLE is not visible", ST77XX_RED, 3000);
  } else {
    printDiagnosticStep("ETAPA 3/4: RF PROTOCOL", "Mode: Wi-Fi AP\nInitializing Access Point...", ST77XX_CYAN, 1500);
    setupWiFiAndServer();
    if (wifiApOk) printDiagnosticStep("ETAPA 3/4: RF PROTOCOL", "SUCCESS:\nSSID: " + activeSSID + "\nPass: " + wifiPassword, ST77XX_GREEN, 3000);
    else          printDiagnosticStep("ETAPA 3/4: RF PROTOCOL", "FAILED:\nWiFi network is not up", ST77XX_RED, 3000);
  }
  updateRadioMenuTexts();  // menu mostra [FAIL] se o radio nao subiu

  // Retorno no rodape: o nome que o celular vai mostrar, ou a falha
  if (remoteLinkMode == LINK_MODE_OFF) {
    char aviso[40];
    if (bleEnabled) {
      if (bleRadioOk) snprintf(aviso, sizeof(aviso), "BLE: %s", bleDeviceName.c_str());
      else snprintf(aviso, sizeof(aviso), "BLE failed to start");
      postNotice(aviso, bleRadioOk ? ST77XX_CYAN : ST77XX_RED);
    } else if (wifiEnabled) {
      if (wifiApOk) snprintf(aviso, sizeof(aviso), "WiFi: %s", activeSSID.c_str());
      else snprintf(aviso, sizeof(aviso), "WiFi failed to start");
      postNotice(aviso, wifiApOk ? ST77XX_CYAN : ST77XX_RED);
    }
  }
  
  // --- ETAPA 4: PILHA USB ---
  printDiagnosticStep("ETAPA 4/4: USB HID STACK", "Initializing USB Devices...", ST77XX_WHITE, 500);
  Keyboard.begin();
  Mouse.begin();
  USB.begin();
  startHidTask(); // a unica tarefa que fala com o teclado/mouse USB
  startSerialCommands(); // comandos pela COM (pagina web, agente, Monitor Serial)
  printDiagnosticStep("ETAPA 4/4: USB HID STACK", "SUCCESS:\nUSB Controller active", ST77XX_GREEN, 2000);


  // Inicializa tarefas físicas em segundo plano
  attachInterrupt(digitalPinToInterrupt(BUTTON_PIN), buttonISR, FALLING);
  xTaskCreatePinnedToCore(buttonTask, "buttonTask", STACK_SIZE_BUTTON, NULL, 3, NULL, 1); 
  xTaskCreatePinnedToCore(displayTask, "displayTask", STACK_SIZE_DISPLAY, NULL, 1, &displayTaskHandle, 1);

  // Decide qual tela renderizar com base no bloqueio (O Mutex agora é tratado de forma limpa e interna pelas funções)
  if (isDeviceLocked) {
    renderLockScreen();
  } else if (remoteLinkMode == LINK_MODE_RECEIVER) {
    renderReceiverScreen(); // Abre a tela passiva se o dongle for o receptor plugado no PC
  } else if (remoteLinkMode == LINK_MODE_CONTROLLER || remoteLinkMode == LINK_MODE_DUPLEX) {
    // Aviso claro do papel deste aparelho, e se ja esta pareado
    updateRadioMenuTexts();
    currentFolderId = -1;   // comeca na raiz, com o item do link em primeiro
    updateVisibleItems();
    bool paired = linkIsPaired();
    char code[24];
    snprintf(code, sizeof(code), "Paired #%04u", linkPairCode());
    if (xSemaphoreTake(spiMutex, portMAX_DELAY) == pdTRUE) {
      drawBaseScreenLayout(remoteLinkMode == LINK_MODE_DUPLEX ? "LINK: DUPLEX" : "LINK: CONTROLLER", ST77XX_CYAN);
      tft.setCursor(5, 22);
      tft.setTextColor(paired ? ST77XX_GREEN : ST77XX_RED);
      tft.print(paired ? code : "NOT PAIRED");
      tft.setTextColor(ST77XX_WHITE);
      tft.setCursor(5, 34);
      tft.print(paired ? "Hold a macro: it runs" : "Hold the first item");
      tft.setCursor(5, 44);
      tft.print(paired ? "on the other PC." : "'LINK: PAIR NOW!'");
      if (remoteLinkMode == LINK_MODE_DUPLEX) {
        tft.setCursor(5, 56);
        tft.setTextColor(ST77XX_DARKGREY);
        tft.print("COM: web page / agent");
      }
      xSemaphoreGive(spiMutex);
    }
    delay(3000);
    renderDisplay();
  } else {
    renderDisplay();
  }

} // Fim da função setup()


// Vigia de conexoes: quando algo liga ou desliga, aviso no rodape (e na pagina, pela COM).
// Primeiro contato com o outro ESP depois de ligar: tela "CONNECTED" por 1,5 s.
extern bool deviceConnected;
static void connectionWatch() {
  static bool iniciado = false, firstContact = false;
  static bool wCom = false, wPeer = false, wPeerCom = false, wBle = false;
  static int wSta = 0;
  bool link = remoteLinkMode != LINK_MODE_OFF;
  bool com = (bool)Serial;
  bool peer = link && linkPeerOnline();
  bool peerCom = peer && linkPeerCom();
  bool ble = bleEnabled && bleInitialized && deviceConnected;
  int sta = wifiEnabled ? WiFi.softAPgetStationNum() : 0;
  if (!iniciado) {
    iniciado = true;
    // o outro ESP comeca como "ainda nao visto": se ja estiver ligado, o primeiro contato aparece
    wCom = com; wBle = ble; wSta = sta;
    return;
  }
  if (com != wCom) {
    postNotice(com ? "PC app connected (USB)" : "PC app closed (USB)", com ? ST77XX_GREEN : ST77XX_ORANGE);
    if (link) linkHelloSoon();  // o outro lado fica sabendo na hora
  }
  if (peer != wPeer) {
    if (peer && !firstContact) { firstContact = true; showConnectedSplash(); }
    else postNotice(peer ? "Other ESP connected" : "Other ESP lost (off/far)", peer ? ST77XX_GREEN : ST77XX_RED);
    linkScreenDirty = true;
    serialPeerLine();
  } else if (peer && peerCom != wPeerCom) {
    postNotice(peerCom ? "Other PC opened the app" : "Other PC closed the app", peerCom ? ST77XX_GREEN : ST77XX_ORANGE);
    linkScreenDirty = true;
    serialPeerLine();
  }
  if (ble != wBle) postNotice(ble ? "Phone connected (BLE)" : "BLE disconnected", ble ? ST77XX_GREEN : ST77XX_ORANGE);
  if (sta != wSta) postNotice(sta > wSta ? "WiFi: device joined" : "WiFi: device left", sta > wSta ? ST77XX_GREEN : ST77XX_ORANGE);
  wCom = com; wPeer = peer; wPeerCom = peerCom; wBle = ble; wSta = sta;
}

// O loop() principal agora fica extremamente limpo e livre de processamento inútil
void loop() {
  // Processa as requisições de DNS pendentes (Portal Cativo)
  dnsServer.processNextRequest();

  // --- VERIFICAÇÃO DE REBOOT AGENDADO (INATIVIDADE) ---
  if (pendingRebootTime > 0 && millis() >= pendingRebootTime) {
    pendingRebootTime = 0; // Evita loop de chamadas
    
    // Bloqueia e exibe a mensagem final de carregamento
    if (xSemaphoreTake(spiMutex, portMAX_DELAY) == pdTRUE) {
      tft.fillScreen(ST77XX_BLACK);
      tft.setCursor(5, 30);
      tft.setTextColor(ST77XX_GREEN);
      tft.setTextSize(1);
      tft.println("APPLYING SETTINGS...");
      tft.println("Rebooting device...");
      xSemaphoreGive(spiMutex);
    }
    delay(1500);
    ESP.restart(); // Reinicia o hardware limpo
  }

  // Verifica de forma segura se há comandos síncronos na Fila do BLE
  BleCommand cmd;
  if (xQueueReceive(bleCommandQueue, &cmd, 0) == pdTRUE) {
    if (cmd == CMD_SYNC_CONFIG) {
      transmitConfig(SRC_BLE);
    }
  }

  // Conexoes e avisos no rodape (a cada 200 ms; o desenho dos avisos a cada 100 ms)
  static unsigned long ultimoVigia = 0, ultimoAviso = 0;
  if (millis() - ultimoVigia >= 200) { ultimoVigia = millis(); connectionWatch(); }
  if (millis() - ultimoAviso >= 100) { ultimoAviso = millis(); noticeTick(); }

  delay(1);
}

