#ifndef MASSTORAGE_H
#define MASSTORAGE_H

// =============================================================
//  MassStorage.h  —  Modo "Pendrive" (USB Mass Storage Class)
// -------------------------------------------------------------
//  Expoe o cartao SD (SDMMC 4-bit) ao PC como unidade removivel.
//  Enquanto ativo, o teclado/mouse HID ficam DESLIGADOS: a
//  persona USB (HID x MSC) e fixada no boot.
//
//  Entrada: item de menu grava a flag NVS "usb_msc" e reinicia.
//  No proximo boot o .ino desvia para setupMassStorageMode()
//  antes de subir HID/radio/menu.
//
//  TELA INFORMATIVA (padrao produtor-consumidor):
//   - Os callbacks mscOnRead/mscOnWrite rodam na task USB e sao
//     mantidos LEVES: apenas incrementam contadores 'volatile'.
//     Nunca desenham (evita colisao SPI e atraso na transferencia).
//   - O laco de setupMassStorageMode() LE esses contadores a cada
//     500ms, calcula velocidade e redesenha a area de status.
//
//  Regra critica: aqui NUNCA se faz acesso a arquivo no SD
//  (myFS->open). Somente os callbacks tocam o cartao, via setor
//  bruto (readRAW/writeRAW). Saida sempre reinicia -> SD remonta limpo.
// =============================================================

#include "Config.h"
#include "USBMSC.h"

USBMSC msc;

static const uint32_t MSC_SECTOR_SIZE = 512;

// --- Estado compartilhado entre callbacks (produtor) e tela (consumidor) ---
// 0 = IDLE, 1 = READ, 2 = WRITE
volatile int      mscActivityType = 0;
volatile uint32_t mscBytesTotal   = 0;          // acumulado de bytes transferidos
volatile unsigned long mscLastActivityMs = 0;   // ultimo instante de atividade

// -------------------------------------------------------------
//  CALLBACKS DO USBMSC  (mantidos leves: so setor + contadores)
// -------------------------------------------------------------
static int32_t mscOnRead(uint32_t lba, uint32_t offset, void* buffer, uint32_t bufsize) {
  uint32_t count = bufsize / MSC_SECTOR_SIZE;
  uint8_t* dst = (uint8_t*)buffer;

  for (uint32_t i = 0; i < count; i++) {
    if (!SD_MMC.readRAW(dst + (i * MSC_SECTOR_SIZE), lba + i)) {
      return -1;
    }
  }

  // Producao de estado (barato, sem desenho)
  mscActivityType = 1; // READ
  mscBytesTotal += bufsize;
  mscLastActivityMs = millis();
  return bufsize;
}

static int32_t mscOnWrite(uint32_t lba, uint32_t offset, uint8_t* buffer, uint32_t bufsize) {
  uint32_t count = bufsize / MSC_SECTOR_SIZE;

  for (uint32_t i = 0; i < count; i++) {
    if (!SD_MMC.writeRAW(buffer + (i * MSC_SECTOR_SIZE), lba + i)) {
      return -1;
    }
  }

  mscActivityType = 2; // WRITE
  mscBytesTotal += bufsize;
  mscLastActivityMs = millis();
  return bufsize;
}

static bool mscOnStartStop(uint8_t power_condition, bool start, bool load_eject) {
  return true; // saida so pelo botao fisico
}

// -------------------------------------------------------------
//  DESENHO DA TELA
// -------------------------------------------------------------

// Layout fixo (cabecalho, divisorias, rodape) desenhado uma vez.
static void drawMscBaseLayout() {
  if (xSemaphoreTake(spiMutex, portMAX_DELAY) == pdTRUE) {
    tft.fillScreen(ST77XX_BLACK);
    tft.setTextWrap(false);
    tft.setTextSize(1);

    tft.setCursor(5, 5);
    tft.setTextColor(ST77XX_CYAN);
    tft.println("USB PENDRIVE");
    tft.drawFastHLine(0, 16, tft.width(), ST77XX_DARKGREY);

    tft.drawFastHLine(0, tft.height() - 15, tft.width(), ST77XX_DARKGREY);
    tft.setCursor(5, tft.height() - 11);
    tft.setTextColor(ST77XX_ORANGE);
    tft.println("Hold 3s to exit");

    xSemaphoreGive(spiMutex);
  }
}

// Formata bytes/segundo em string curta (B/s, KB/s, MB/s)
static String formatSpeed(float bytesPerSec) {
  if (bytesPerSec >= 1048576.0f) {
    return String(bytesPerSec / 1048576.0f, 1) + " MB/s";
  } else if (bytesPerSec >= 1024.0f) {
    return String(bytesPerSec / 1024.0f, 1) + " KB/s";
  }
  return String((int)bytesPerSec) + " B/s";
}

// Atualiza apenas a area dinamica (status, velocidade, ocupacao)
static void drawMscStatus(int activity, String speedStr, int usedPercent) {
  if (xSemaphoreTake(spiMutex, portMAX_DELAY) == pdTRUE) {
    // Limpa a faixa central de conteudo
    tft.fillRect(0, 20, tft.width(), tft.height() - 37, ST77XX_BLACK);

    // Linha de status (acao)
    tft.setTextSize(2);
    tft.setCursor(5, 24);
    if (activity == 1) {
      tft.setTextColor(ST77XX_GREEN);
      tft.print("READ");
    } else if (activity == 2) {
      tft.setTextColor(ST77XX_YELLOW);
      tft.print("WRITE");
    } else {
      tft.setTextColor(ST77XX_DARKGREY);
      tft.print("IDLE");
    }

    // Velocidade
    tft.setTextSize(1);
    tft.setTextColor(ST77XX_WHITE);
    tft.setCursor(5, 44);
    tft.print(speedStr);

    // Barra de ocupacao do cartao
    int barY = 54;
    int barW = tft.width() - 10;
    tft.setTextColor(ST77XX_DARKGREY);
    tft.drawRect(5, barY, barW, 7, ST77XX_DARKGREY);
    int fill = (usedPercent * (barW - 2)) / 100;
    tft.fillRect(6, barY + 1, fill, 5, ST77XX_CYAN);

    xSemaphoreGive(spiMutex);
  }
}

// -------------------------------------------------------------
//  ENTRADA DO MODO (chamada pelo .ino no boot, apos montar o SD)
// -------------------------------------------------------------
void setupMassStorageMode() {
  drawMscBaseLayout();

  uint32_t sectorCount = (uint32_t)SD_MMC.numSectors();
  uint16_t sectorSz    = (uint16_t)SD_MMC.sectorSize();

  msc.vendorID("ESPKey");
  msc.productID("SD Storage");
  msc.productRevision("1.0");
  msc.onStartStop(mscOnStartStop);
  msc.onRead(mscOnRead);
  msc.onWrite(mscOnWrite);
  msc.mediaPresent(true);
  msc.begin(sectorCount, sectorSz);

  USB.begin();

  // Ocupacao do cartao lida UMA vez, antes do PC comecar a gravar setores direto.
  // (Ler o FAT durante a gravacao do PC disputa o cartao e pode ser lento em cartoes grandes.)
  uint64_t totalBytes = SD_MMC.totalBytes();
  int usedPercentAtStart = totalBytes > 0 ? (int)((SD_MMC.usedBytes() * 100ULL) / totalBytes) : 0;

  // Amostragem de velocidade
  uint32_t lastBytes = 0;
  unsigned long lastSample = millis();

  while (true) {
    unsigned long now = millis();

    // --- Atualiza status a cada 500ms ---
    if (now - lastSample >= 500) {
      float dt = (now - lastSample) / 1000.0f;
      uint32_t curBytes = mscBytesTotal; // le o contador volatile
      float speed = (dt > 0) ? ((curBytes - lastBytes) / dt) : 0.0f;
      lastBytes = curBytes;
      lastSample = now;

      // Se nao ha atividade ha >1s, volta a IDLE e zera a velocidade
      int activity = mscActivityType;
      if (now - mscLastActivityMs > 1000) {
        activity = 0;
        speed = 0.0f;
      }

      drawMscStatus(activity, formatSpeed(speed), usedPercentAtStart);
    }

    // --- Deteccao de retencao para sair do modo ---
    if (digitalRead(BUTTON_PIN) == LOW) {
      unsigned long holdStart = millis();
      bool doExit = false;

      if (xSemaphoreTake(spiMutex, portMAX_DELAY) == pdTRUE) {
        tft.fillRect(0, 20, tft.width(), tft.height() - 37, ST77XX_BLACK);
        tft.setCursor(5, 26);
        tft.setTextSize(1);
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
        preferences.putBool("usb_msc", false);
        preferences.end();

        if (xSemaphoreTake(spiMutex, portMAX_DELAY) == pdTRUE) {
          tft.fillScreen(ST77XX_BLACK);
          tft.setCursor(5, 30);
          tft.setTextColor(ST77XX_GREEN);
          tft.setTextSize(1);
          tft.println("Exiting pendrive...");
          tft.println("Rebooting as ESPKey.");
          xSemaphoreGive(spiMutex);
        }
        delay(1200);
        ESP.restart();
      } else {
        // Soltou antes: redesenha o layout base e volta ao ciclo
        drawMscBaseLayout();
        lastSample = millis();
        lastBytes = mscBytesTotal;
      }
    }

    vTaskDelay(pdMS_TO_TICKS(20));
  }
}

#endif