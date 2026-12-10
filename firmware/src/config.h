#pragma once
// ============================================================================
//  KumiOS – Board-Konfiguration für Hosyond / LCDwiki ES3C35P
//  ESP32-S3 N16R8 · 3,5" IPS 320×480 · ST77922 (QSPI) · kapazitiver Touch
// ============================================================================

#define KUMIOS_NAME     "KumiOS"
#define KUMIOS_VERSION  "1.1.0"

// ---- Display: ST77922 über QSPI (SPI2/FSPI) --------------------------------
#define PIN_LCD_CS    10
#define PIN_LCD_SCLK  12
#define PIN_LCD_D0    11
#define PIN_LCD_D1    13
#define PIN_LCD_D2    14
#define PIN_LCD_D3     9
#define PIN_LCD_BL    41      // Hintergrundbeleuchtung, aktiv HIGH, PWM
// LCD-Reset hängt an EN (Chip-Reset) – kein GPIO.
#define LCD_W 320
#define LCD_H 480
#define LCD_SPI_HZ 40000000   // 40 MHz: auf dieser Platine verifiziert

// ---- Touch (im ST77922-Paket integriert, I2C 0x55) --------------------------
#define PIN_I2C_SDA   38
#define PIN_I2C_SCL   39
#define PIN_TP_RST    48
#define PIN_TP_INT    47
#define TOUCH_ADDR    0x55

// ---- Audio: ES8311 (I2C 0x18) + Verstärker ---------------------------------
#define PIN_I2S_MCLK  17
#define PIN_I2S_BCLK  18
#define PIN_I2S_WS    21
#define PIN_I2S_DOUT  15      // ESP32 -> Codec (Lautsprecher)
#define PIN_I2S_DIN   16      // Codec -> ESP32 (Mikrofon)
#define PIN_AMP_EN     1      // Verstärker, aktiv LOW
#define ES8311_ADDR   0x18
#define AUDIO_RATE    16000

// ---- Sonstiges --------------------------------------------------------------
#define PIN_RGB_LED   40      // WS2812
#define PIN_BAT_ADC    8
#define PIN_BOOT_BTN   0      // beim Start gedrückt halten = abgesicherter Modus

// ---- Widget-Grenzen --------------------------------------------------------
#define MAX_WIDGETS         16
#define MAX_MANIFEST_BYTES  8192
#define MAX_SCRIPT_BYTES    65536
#define MAX_TEXT_BYTES      4096
#define MAX_HTTP_BYTES      32768
#define LUA_MEM_LIMIT       (384 * 1024)
#define LUA_EVENT_BUDGET_MS 400
