// ============================================================================
//  KumiOS – ein eigenes Betriebssystem für die Kumiki-Hardware
//  ESP32-S3 · 3,5" 320×480 Touch · Lua-Widgets · Weboberfläche
// ============================================================================
#include <Arduino.h>
#include <Wire.h>
#include <LittleFS.h>
#include "esp_heap_caps.h"
#include "config.h"
#include "board/display.h"
#include "board/touch.h"
#include "board/audio.h"
#include "board/airplay.h"
#include "board/stream.h"
#include "mbedtls/platform.h"
#include "esp_task_wdt.h"
#include "kernel/settings.h"
#include "kernel/net.h"
#include "kernel/web.h"
#include "kernel/lock.h"
#include "ui/ui.h"
#include "widgets/manager.h"
#include "kernel/diag.h"

// Lua 5.4 nutzt den C-Stack auch für Lua-Aufrufe -> großzügiger Stack für den UI-/Widget-Task
SET_LOOP_TASK_STACK_SIZE(48 * 1024);

static void* tlsCalloc(size_t n, size_t size) {
  void* p = n * size >= 1024 ? heap_caps_calloc(n, size, MALLOC_CAP_SPIRAM) : nullptr;
  if (!p) p = heap_caps_calloc(n, size, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
  if (!p) p = heap_caps_calloc(n, size, MALLOC_CAP_SPIRAM);
  return p;
}
static void tlsFree(void* p) { heap_caps_free(p); }

void setup() {
  // Allgemeine Speicheranforderungen ab 256 Byte in den 8-MB-PSRAM legen: der knappe interne RAM
  // bleibt für WLAN und TLS (HTTPS braucht ~40 KB intern) frei
  heap_caps_malloc_extmem_enable(256);
  // TLS: große Puffer (Datensätze, Zertifikate) in den PSRAM, kleine Strukturen intern.
  // Sonst reicht der interne RAM nicht für zwei gleichzeitige HTTPS-Verbindungen (Radio + Wetter).
  mbedtls_platform_set_calloc_free(tlsCalloc, tlsFree);
  Serial.setRxBufferSize(16384);
  Serial.setTxBufferSize(8192);
  Serial.begin(115200);
  Serial.setTxTimeoutMs(0);  // nie blockieren, wenn niemand mitliest
  lockInit();
  diag::begin();
  pinMode(PIN_BOOT_BTN, INPUT_PULLUP);
  delay(20);
  // BOOT-Taste beim Start gedrückt -> abgesicherter Modus (keine Widgets)
  bool safeMode = digitalRead(PIN_BOOT_BTN) == LOW || diag::crashLoop();

  Wire.begin(PIN_I2C_SDA, PIN_I2C_SCL, 400000);
  rgbLedWrite(PIN_RGB_LED, 0, 0, 0);

  if (!display::begin()) diag::log("[KumiOS] Display-Init fehlgeschlagen");
  if (!LittleFS.begin(true)) diag::log("[KumiOS] Dateisystem-Fehler");
  g_settings.load();

  diag::log("[KumiOS] Touch: %s", touch::begin() ? "OK" : "nicht gefunden");
  if (audio::begin()) {
    audio::setVolume(g_settings.volume);
    diag::log("[KumiOS] Audio: OK");
    stream::begin();
  } else diag::log("[KumiOS] Audio: nicht gefunden");

  net::begin();
  if (audio::ok()) airplay::begin();  // braucht den Netzwerk-Stack
  {
    SysLock l;
    wm::begin(safeMode);
    ui::begin();
  }
  web::begin();
  audio::detectSpeaker(2500);  // asynchron nach 2,5 s: kurzer leiser Ton + Mikrofon
  // Hängt die UI-Schleife > 5 s, startet der Task-Watchdog das Gerät neu (mit Backtrace im Log)
  enableLoopWDT();
  // Kern 0 rechnet bei TLS-Handshakes (Zertifikate mit P-384) mehrere Sekunden am Stück, besonders wenn
  // Radio und ein Widget gleichzeitig verbinden. Der Leerlauf-Wächter von Kern 0 hielt das für einen
  // Hänger und startete neu. Echte Hänger erkennt weiter der Wächter der UI-Schleife (+ diag-Monitor).
  {
    esp_task_wdt_config_t c = {};
    c.timeout_ms = 5000;
    c.idle_core_mask = 0;      // Leerlauf-Tasks nicht mehr überwachen
    c.trigger_panic = true;
    esp_task_wdt_reconfigure(&c);
  }
  diag::log("[KumiOS] bereit%s", safeMode ? " (abgesicherter Modus)" : "");
}

void loop() { ui::loop(); }
