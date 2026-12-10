// ST77922-Treiber (QSPI) für das ES3C35P-Panel.
//
// Protokoll (vom Hersteller-Beispiel übernommen, auf der Platine verifiziert):
//   Register schreiben: 0x02 | 0x00 <reg> 0x00 | Parameter   – alles 1-Leitung
//   Pixel schreiben:    0x32 | 0x00 0x2C 0x00 | RGB565 BE      – Befehl 1-Leitung,
//                       Daten auf 4 Leitungen; Folgeblöcke mit 0x3C (Write Continue)
// Hinweise:
//   * Das Panel schreibt Spalten paarweise/vierfach -> wir übertragen immer volle
//     Zeilen (x = 0, Breite 320).
//   * LCD-Reset hängt an EN. Nach dem Flashen einer fremden Firmware einmal
//     Strom trennen (USB abziehen), sonst bleibt das Panel schwarz.
#include "display.h"
#include <Arduino.h>
#include <string.h>
#include "driver/spi_master.h"
#include "esp_heap_caps.h"
#include "../config.h"
#include "esp_system.h"
#include "../kernel/diag.h"

namespace display {

namespace {
spi_device_handle_t s_dev = nullptr;
uint8_t s_bl = 0;
constexpr int kChunkRows = 24;
constexpr size_t kChunkBytes = LCD_W * kChunkRows * 2;
uint8_t* s_dma[2] = {nullptr, nullptr};
spi_transaction_ext_t s_trans[2];

struct InitCmd {
  uint8_t cmd;
  uint8_t len;
  uint16_t delay;
  uint8_t data[16];
};

// Hersteller-Initialisierung (LCDwiki/QD electronic, Example_01_Simple_test, aktive Tabelle)
const InitCmd kInit[] = {
    {0xF1, 1, 0, {0x00}},
    {0x60, 3, 0, {0x00, 0x00, 0x00}},
    {0x65, 1, 0, {0x80}},
    {0x79, 1, 0, {0x06}},
    {0x7B, 3, 0, {0x00, 0x08, 0x08}},
    {0x80, 11, 0, {0x55, 0x62, 0x2F, 0x17, 0xF0, 0x52, 0x70, 0xD2, 0x52, 0x62, 0xEA}},
    {0x81, 4, 0, {0x26, 0x52, 0x72, 0x27}},
    {0x84, 2, 0, {0x92, 0x25}},
    {0x87, 6, 0, {0x10, 0x10, 0x58, 0x00, 0x02, 0x3A}},
    {0x88, 15, 0, {0x00, 0x00, 0x2C, 0x10, 0x04, 0x00, 0x00, 0x00, 0x01, 0x01, 0x01, 0x01, 0x01, 0x00, 0x06}},
    {0x89, 3, 0, {0x00, 0x00, 0x00}},
    {0x8A, 11, 0, {0x13, 0x00, 0x2C, 0x00, 0x00, 0x2C, 0x10, 0x10, 0x00, 0x3E, 0x19}},
    {0x8B, 9, 0, {0x15, 0xB1, 0xB1, 0x44, 0x96, 0x2C, 0x10, 0x97, 0x8E}},
    {0x8C, 13, 0, {0x1D, 0xB1, 0xB1, 0x44, 0x96, 0x2C, 0x10, 0x50, 0x0F, 0x01, 0xC5, 0x12, 0x09}},
    {0x8D, 1, 0, {0x0C}},
    {0x8E, 6, 0, {0x33, 0x01, 0x0C, 0x13, 0x01, 0x01}},
    {0xB3, 2, 0, {0x00, 0x30}},
    {0xF1, 1, 0, {0x00}},
    {0x71, 1, 0, {0xD0}},
    {0x66, 2, 0, {0x02, 0x3F}},
    {0xBE, 3, 0, {0x26, 0x00, 0x9D}},
    {0x70, 12, 0, {0x01, 0xA0, 0x11, 0x40, 0xE0, 0x00, 0x11, 0x69, 0x11, 0x00, 0x00, 0x1A}},
    {0x90, 9, 0, {0x04, 0x04, 0x55, 0x74, 0x00, 0x40, 0x43, 0x27, 0x27}},
    {0x91, 9, 0, {0x04, 0x04, 0x55, 0x75, 0x00, 0x40, 0x42, 0x27, 0x27}},
    {0x92, 10, 0, {0x04, 0x44, 0x55, 0xC0, 0x06, 0x00, 0x07, 0x05, 0x90, 0x27}},
    {0x93, 10, 0, {0x04, 0x43, 0x11, 0x00, 0x00, 0x00, 0x00, 0x05, 0x90, 0x27}},
    {0x94, 6, 0, {0x00, 0x00, 0x00, 0x00, 0x00, 0x00}},
    {0x95, 5, 0, {0x96, 0x16, 0x00, 0x00, 0xFF}},
    {0x96, 12, 0, {0x44, 0x53, 0x03, 0x12, 0x23, 0x24, 0x06, 0x05, 0x94, 0x27, 0x00, 0x44}},
    {0x97, 12, 0, {0x44, 0x53, 0x47, 0x56, 0x20, 0x20, 0x02, 0x01, 0x94, 0x27, 0x00, 0x44}},
    {0xBA, 5, 0, {0x55, 0x94, 0x2D, 0x94, 0x27}},
    {0x9A, 7, 0, {0x40, 0x00, 0x06, 0x00, 0x00, 0x00, 0x00}},
    {0x9B, 7, 0, {0x00, 0x00, 0x06, 0x00, 0x00, 0x00, 0x00}},
    {0x9C, 13, 0, {0x5C, 0x12, 0x00, 0x00, 0x10, 0x12, 0x00, 0x00, 0x10, 0x02, 0x00, 0x00, 0x00}},
    {0x9D, 8, 0, {0x8A, 0x51, 0x00, 0x00, 0x00, 0x80, 0x1E, 0x01}},
    {0x9E, 7, 0, {0x51, 0x00, 0x00, 0x00, 0x80, 0x1E, 0x01}},
    {0xB4, 12, 0, {0x1D, 0x1C, 0x1E, 0x0B, 0x14, 0x02, 0x13, 0x09, 0x1E, 0x00, 0x1E, 0x10}},
    {0xB5, 12, 0, {0x1D, 0x1C, 0x1E, 0x0A, 0x15, 0x03, 0x11, 0x08, 0x1E, 0x01, 0x1E, 0x12}},
    {0xB6, 7, 0, {0x77, 0x77, 0x00, 0x0A, 0xFF, 0x0A, 0xFF}},
    {0x86, 14, 0, {0xCD, 0x04, 0xB1, 0x02, 0x58, 0x12, 0x58, 0x0C, 0x13, 0x01, 0xA5, 0x00, 0xA5, 0xA5}},
    {0xB7, 16, 0, {0x07, 0x0A, 0x0E, 0x06, 0x05, 0x03, 0x2B, 0x03, 0x03, 0x42, 0x07, 0x10, 0x10, 0x2E, 0x3F, 0x0D}},
    {0xB8, 16, 0, {0x07, 0x0A, 0x0D, 0x05, 0x05, 0x02, 0x2B, 0x02, 0x03, 0x42, 0x06, 0x10, 0x0F, 0x2E, 0x3F, 0x0D}},
    {0xB9, 2, 0, {0x23, 0x23}},
    {0xBF, 6, 0, {0x10, 0x14, 0x14, 0x0B, 0x0B, 0x0B}},
    {0xF2, 1, 0, {0x00}},
    {0x73, 5, 0, {0x04, 0xDA, 0x12, 0x54, 0x47}},
    {0x77, 5, 0, {0x6B, 0x5B, 0xFD, 0xC3, 0xC5}},
    {0x7A, 2, 0, {0x15, 0x27}},
    {0x7B, 2, 0, {0x04, 0x57}},
    {0x7E, 2, 0, {0x01, 0x0E}},
    {0xBF, 1, 0, {0x36}},
    {0xE3, 2, 0, {0x40, 0x40}},
    {0xF0, 1, 0, {0x00}},
    {0xD0, 1, 0, {0x00}},
    {0x2A, 4, 0, {0x00, 0x00, 0x01, 0x3F}},
    {0x2B, 4, 0, {0x00, 0x00, 0x01, 0xDF}},
    {0x21, 0, 0, {0}},     // Invertierung an (IPS-Panel)
    {0x11, 0, 120, {0}},   // Sleep out
    {0x29, 0, 0, {0}},     // Display an
    {0x2C, 0, 0, {0}},
    {0x3A, 1, 0, {0x01}},  // RGB565
    {0x36, 1, 0, {0x00}},  // MADCTL: Hochformat, RGB
    {0x35, 1, 20, {0x01}}, // Tearing-Effect an
};

void writeReg(uint8_t reg, const uint8_t* data, size_t len) {
  spi_transaction_ext_t t;
  memset(&t, 0, sizeof(t));
  t.base.flags = SPI_TRANS_VARIABLE_CMD | SPI_TRANS_VARIABLE_ADDR;
  t.base.cmd = 0x02;
  t.base.addr = ((uint32_t)reg) << 8;
  t.command_bits = 8;
  t.address_bits = 24;
  if (len) {
    if (len <= 4) {
      t.base.flags |= SPI_TRANS_USE_TXDATA;
      memcpy(t.base.tx_data, data, len);
    } else {
      t.base.tx_buffer = data;
    }
    t.base.length = len * 8;
  }
  spi_device_polling_transmit(s_dev, (spi_transaction_t*)&t);
}

// Register lesen (einzeilig über D1). cmdByte 0x03/0x0B je nach Controller-Variante.
uint8_t readReg(uint8_t cmdByte, uint8_t reg, int dummy) {
  spi_transaction_ext_t t;
  memset(&t, 0, sizeof(t));
  t.base.flags = SPI_TRANS_VARIABLE_CMD | SPI_TRANS_VARIABLE_ADDR | SPI_TRANS_VARIABLE_DUMMY | SPI_TRANS_USE_RXDATA;
  t.base.cmd = cmdByte;
  t.base.addr = ((uint32_t)reg) << 8;
  t.command_bits = 8;
  t.address_bits = 24;
  t.dummy_bits = dummy;
  t.base.rxlength = 8;
  t.base.length = 0;
  spi_device_polling_transmit(s_dev, (spi_transaction_t*)&t);
  return t.base.rx_data[0];
}

void setWindowRows(int y0, int y1) {
  const uint8_t ca[4] = {0, 0, (uint8_t)((LCD_W - 1) >> 8), (uint8_t)((LCD_W - 1) & 0xFF)};
  const uint8_t ra[4] = {(uint8_t)(y0 >> 8), (uint8_t)(y0 & 0xFF), (uint8_t)((y1 - 1) >> 8),
                         (uint8_t)((y1 - 1) & 0xFF)};
  writeReg(0x2A, ca, 4);
  writeReg(0x2B, ra, 4);
}
// Power-Mode-Register (0x0A): Bit 4 = Sleep out, Bit 2 = Display an. Lesen: Befehl 0x0B ohne Dummy.
uint8_t powerMode() { return readReg(0x0B, 0x0A, 0); }
bool panelOn() { return (powerMode() & 0x14) == 0x14; }

bool initPanel() {
  writeReg(0x01, nullptr, 0);  // SWRESET
  delay(150);
  for (const auto& c : kInit) {
    writeReg(c.cmd, c.data, c.len);
    if (c.delay) delay(c.delay);
  }
  return panelOn();
}
}  // namespace

bool begin() {
  // Hintergrundbeleuchtung zuerst aus, damit kein Init-Müll sichtbar ist
  ledcAttach(PIN_LCD_BL, 20000, 8);
  ledcWrite(PIN_LCD_BL, 0);

  spi_bus_config_t bus = {};
  bus.data0_io_num = PIN_LCD_D0;
  bus.data1_io_num = PIN_LCD_D1;
  bus.sclk_io_num = PIN_LCD_SCLK;
  bus.data2_io_num = PIN_LCD_D2;
  bus.data3_io_num = PIN_LCD_D3;
  bus.data4_io_num = -1;
  bus.data5_io_num = -1;
  bus.data6_io_num = -1;
  bus.data7_io_num = -1;
  bus.max_transfer_sz = kChunkBytes + 64;
  // GPIO-Matrix erzwingen: umgeht den IOMUX-Quad/Octal-Fallstrick auf SPI2
  bus.flags = SPICOMMON_BUSFLAG_MASTER | SPICOMMON_BUSFLAG_GPIO_PINS;
  if (spi_bus_initialize(SPI2_HOST, &bus, SPI_DMA_CH_AUTO) != ESP_OK) return false;

  spi_device_interface_config_t dev = {};
  dev.command_bits = 0;
  dev.address_bits = 0;
  dev.mode = 0;
  dev.clock_speed_hz = LCD_SPI_HZ;
  dev.spics_io_num = PIN_LCD_CS;
  dev.flags = SPI_DEVICE_HALFDUPLEX;
  dev.queue_size = 4;
  if (spi_bus_add_device(SPI2_HOST, &dev, &s_dev) != ESP_OK) return false;

  for (int i = 0; i < 2; i++) {
    s_dma[i] = (uint8_t*)heap_caps_aligned_alloc(64, kChunkBytes, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
    if (!s_dma[i]) return false;
  }

  // Der LCD-Reset hängt an EN: Beim Neustart über USB/Software wird das Panel NICHT zurückgesetzt und
  // läuft im alten Zustand weiter, beim Einstecken startet es dagegen kalt (Versorgung steigt gerade erst).
  // Deshalb: dem Panel nach dem Einschalten Zeit geben, es per Software-Reset in einen definierten
  // Zustand bringen und danach nachlesen, ob es wirklich an ist (sonst erneut versuchen).
  if (esp_reset_reason() == ESP_RST_POWERON || esp_reset_reason() == ESP_RST_BROWNOUT) {
    uint32_t t = millis();
    if (t < 400) delay(400 - t);
  }
  bool ok = false;
  int tries = 0;
  while (!ok && tries < 4) {
    if (tries) delay(100 * tries);
    ok = initPanel();
    tries++;
  }
  diag::log("[LCD] Panel %s (Status %02X, Versuche %d)", ok ? "an" : "antwortet nicht", powerMode(), tries);
  return true;
}

// Synchrone Übertragung (läuft im Übertragungs-Task oder beim Start)
static void flushSync(const uint16_t* fb, int y0, int y1) {
  if (!s_dev) return;
  if (y0 < 0) y0 = 0;
  if (y1 > LCD_H) y1 = LCD_H;
  if (y1 <= y0) return;
  setWindowRows(y0, y1);

  int inflight = 0;
  int bufIdx = 0;
  bool first = true;
  for (int y = y0; y < y1; y += kChunkRows) {
    int rows = (y + kChunkRows <= y1) ? kChunkRows : (y1 - y);
    size_t bytes = (size_t)rows * LCD_W * 2;
    if (inflight == 2) {
      spi_transaction_t* done;
      spi_device_get_trans_result(s_dev, &done, portMAX_DELAY);
      inflight--;
    }
    memcpy(s_dma[bufIdx], fb + (size_t)y * LCD_W, bytes);
    spi_transaction_ext_t& t = s_trans[bufIdx];
    memset(&t, 0, sizeof(t));
    t.base.flags = SPI_TRANS_MODE_QIO | SPI_TRANS_VARIABLE_CMD | SPI_TRANS_VARIABLE_ADDR;
    t.base.cmd = 0x32;
    t.base.addr = (first ? 0x2C : 0x3C) << 8;
    t.command_bits = 8;
    t.address_bits = 24;
    t.base.tx_buffer = s_dma[bufIdx];
    t.base.length = bytes * 8;
    spi_device_queue_trans(s_dev, (spi_transaction_t*)&t, portMAX_DELAY);
    inflight++;
    first = false;
    bufIdx ^= 1;
  }
  while (inflight--) {
    spi_transaction_t* done;
    spi_device_get_trans_result(s_dev, &done, portMAX_DELAY);
  }
}

// ---------------------------------------------------------------- asynchron
// Die UI kopiert das fertige Bild in einen Frontpuffer; ein Task auf Kern 0 überträgt es,
// während die UI auf Kern 1 schon das nächste Bild zeichnet.
namespace {
uint16_t* s_front = nullptr;
SemaphoreHandle_t s_req = nullptr, s_idle = nullptr;
volatile int s_fy0 = 0, s_fy1 = 0;

volatile bool s_sleeping = false;
volatile bool s_testReset = false;

// Selbstprüfung alle 3 s: Hat das Panel seinen Zustand verloren (kalter Start, Spannungseinbruch,
// Störung), wird es neu initialisiert und das letzte Bild erneut übertragen – statt dunkel zu bleiben.
void healthCheck() {
  static uint32_t last = 0;
  static int fails = 0;
  if (s_testReset) {  // Test (KUMI LCD RESET): Panel in den Zustand nach dem Einschalten versetzen
    s_testReset = false;
    writeReg(0x01, nullptr, 0);
    diag::log("[LCD] Test: Panel zurückgesetzt (Status %02X)", powerMode());
    last = millis();
    return;
  }
  if (s_sleeping || millis() - last < 3000) return;
  last = millis();
  if (panelOn()) { fails = 0; return; }
  if (++fails > 5) return;  // Panel antwortet dauerhaft nicht (z. B. Lesen nicht möglich) -> aufgeben
  bool ok = initPanel();
  diag::log("[LCD] Panel war aus (Status %02X) -> neu gestartet: %s", powerMode(), ok ? "OK" : "fehlgeschlagen");
  if (ok) flushSync(s_front, 0, LCD_H);
}

void flushTask(void*) {
  for (;;) {
    if (xSemaphoreTake(s_req, pdMS_TO_TICKS(1000)) != pdTRUE) {
      // nichts zu übertragen: Prüfung nur, wenn gerade niemand das Display benutzt
      if (xSemaphoreTake(s_idle, 0) == pdTRUE) { healthCheck(); xSemaphoreGive(s_idle); }
      continue;
    }
    flushSync(s_front, s_fy0, s_fy1);
    healthCheck();
    xSemaphoreGive(s_idle);
  }
}
}  // namespace

bool beginAsync() {
  s_front = (uint16_t*)heap_caps_aligned_alloc(64, (size_t)LCD_W * LCD_H * 2, MALLOC_CAP_SPIRAM);
  if (!s_front) return false;
  s_req = xSemaphoreCreateBinary();
  s_idle = xSemaphoreCreateBinary();
  xSemaphoreGive(s_idle);
  xTaskCreatePinnedToCore(flushTask, "flush", 4096, nullptr, 6, nullptr, 0);
  return true;
}

void testReset() { s_testReset = true; }
uint8_t status() {
  if (!s_dev) return 0;
  if (s_idle) xSemaphoreTake(s_idle, portMAX_DELAY);
  uint8_t v = powerMode();
  if (s_idle) xSemaphoreGive(s_idle);
  return v;
}

void waitIdle() {
  if (!s_idle) return;
  xSemaphoreTake(s_idle, portMAX_DELAY);
  xSemaphoreGive(s_idle);
}

void flushAsync(const uint16_t* fb, int y0, int y1) {
  if (y0 < 0) y0 = 0;
  if (y1 > LCD_H) y1 = LCD_H;
  if (y1 <= y0) return;
  if (!s_front) {
    flushSync(fb, y0, y1);
    return;
  }
  xSemaphoreTake(s_idle, portMAX_DELAY);  // vorheriges Bild muss raus sein
  memcpy(s_front + (size_t)y0 * LCD_W, fb + (size_t)y0 * LCD_W, (size_t)(y1 - y0) * LCD_W * 2);
  s_fy0 = y0;
  s_fy1 = y1;
  xSemaphoreGive(s_req);
}

void flush(const uint16_t* fb, int y0, int y1) {
  waitIdle();
  flushSync(fb, y0, y1);
}

void setBacklight(uint8_t level) {
  s_bl = level;
  // leicht gamma-korrigiert, damit der Regler sich linear anfühlt
  uint32_t v = ((uint32_t)level * level + 254) / 255;
  if (level > 0 && v < 2) v = 2;
  ledcWrite(PIN_LCD_BL, v);
}

uint8_t backlight() { return s_bl; }

void sleep(bool on) {
  if (!s_dev) return;
  // Display exklusiv belegen, damit die Selbstprüfung im Übertragungs-Task nicht dazwischenfunkt
  if (s_idle) xSemaphoreTake(s_idle, portMAX_DELAY);
  if (on) {
    s_sleeping = true;
    ledcWrite(PIN_LCD_BL, 0);
    writeReg(0x28, nullptr, 0);
    writeReg(0x10, nullptr, 0);
    delay(5);
  } else {
    writeReg(0x11, nullptr, 0);
    delay(120);
    writeReg(0x29, nullptr, 0);
    s_sleeping = false;
    setBacklight(s_bl);
  }
  if (s_idle) xSemaphoreGive(s_idle);
}

}  // namespace display
