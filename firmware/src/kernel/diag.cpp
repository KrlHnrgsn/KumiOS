#include "diag.h"
#include <functional>
#include "../gfx/gfx.h"
#include <stdarg.h>
#include <ArduinoJson.h>
#include <WiFi.h>
#include "esp_system.h"
#include "esp_heap_caps.h"
#include "mbedtls/base64.h"
#include "lock.h"
#include "../board/display.h"
#include "net.h"
#include "settings.h"
#include "../config.h"
#include "../ui/ui.h"
#include "../widgets/manager.h"
#include "../board/audio.h"
#include "../board/stream.h"

namespace diag {

volatile const char* uiStage = "start";
volatile uint32_t uiLoops = 0;

namespace {
constexpr int kRing = 120, kLineLen = 200;
char* s_ring = nullptr;  // fester Ringpuffer im PSRAM (kein interner RAM, keine Fragmentierung)
int s_head = 0, s_count = 0;
portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;
SemaphoreHandle_t s_logLock = nullptr;
bool s_verbose = true;

volatile uint32_t s_frames = 0, s_renderMax = 0, s_flushMax = 0, s_renderSum = 0, s_rowsSum = 0;

RTC_NOINIT_ATTR uint32_t s_crashMagic;
RTC_NOINIT_ATTR uint32_t s_crashCount;
const char* s_reset = "?";
bool s_crashLoop = false;

const char* resetName(esp_reset_reason_t r) {
  switch (r) {
    case ESP_RST_POWERON: return "Einschalten";
    case ESP_RST_SW: return "Neustart (Software)";
    case ESP_RST_PANIC: return "Absturz (Panic)";
    case ESP_RST_INT_WDT: return "Interrupt-Watchdog";
    case ESP_RST_TASK_WDT: return "Task-Watchdog (Hänger)";
    case ESP_RST_WDT: return "Neustart (RTC/Flash-Werkzeug)";
    case ESP_RST_BROWNOUT: return "Unterspannung";
    case ESP_RST_USB: return "USB-Reset";
    case ESP_RST_JTAG: return "JTAG-Reset";
    case ESP_RST_DEEPSLEEP: return "Aufwachen";
    default: return "anderer Grund";
  }
}

// ---------------------------------------------------------------- Konsole

void reply(const String& s) {
  Serial.print("KUMI ");
  Serial.println(s);
}

bool decodeB64(const String& in, String& out) {
  size_t olen = 0;
  mbedtls_base64_decode(nullptr, 0, &olen, (const unsigned char*)in.c_str(), in.length());
  char* buf = (char*)heap_caps_malloc(olen + 1, MALLOC_CAP_SPIRAM);
  if (!buf) return false;
  if (mbedtls_base64_decode((unsigned char*)buf, olen + 1, &olen, (const unsigned char*)in.c_str(), in.length()) != 0) {
    free(buf);
    return false;
  }
  buf[olen] = 0;
  out = String(buf, olen);
  free(buf);
  return true;
}

void command(String line) {
  line.trim();
  if (!line.length()) return;
  bool machine = line.startsWith("KUMI ");
  if (machine) line = line.substring(5);
  int sp = line.indexOf(' ');
  String cmd = sp < 0 ? line : line.substring(0, sp);
  String arg = sp < 0 ? String() : line.substring(sp + 1);
  cmd.toUpperCase();

  if (cmd == "PING") {
    reply("OK " KUMIOS_VERSION);
  } else if (cmd == "HELP") {
    Serial.println("Befehle: STATUS, LOG ON|OFF, LIST, REMOVE <id>, REBOOT, TOUCH tap|hold|swipe x y [x2 y2 ms],"
                   " INSTALL <base64-json>, WIFI <base64-json>, SETUPDONE");
  } else if (cmd == "STATUS") {
    reply(String("OK up=") + millis() / 1000 + " heap=" + ESP.getFreeHeap() + " min=" + ESP.getMinFreeHeap() +
          " psram=" + ESP.getFreePsram() + " wifi=" + (net::connected() ? net::ip() : String("-")) +
          " reset=" + s_reset);
  } else if (cmd == "LOG") {
    arg.toUpperCase();
    s_verbose = arg != "OFF";
    reply(String("OK log ") + (s_verbose ? "an" : "aus"));
  } else if (cmd == "LIST") {
    SysLock l;
    reply("OK " + wm::listJson());
  } else if (cmd == "REMOVE") {
    SysLock l;
    reply(wm::remove(arg) ? "OK" : "ERR nicht gefunden");
  } else if (cmd == "REBOOT") {
    reply("OK");
    delay(100);
    ESP.restart();
  } else if (cmd == "INSTALL") {
    String json;
    if (!decodeB64(arg, json)) {
      reply("ERR Base64 ungültig");
      return;
    }
    JsonDocument d;
    if (deserializeJson(d, json)) {
      reply("ERR JSON ungültig");
      return;
    }
    std::map<String, String> files;
    for (JsonPairConst kv : d["files"].as<JsonObjectConst>()) files[kv.key().c_str()] = kv.value().as<String>();
    bool enable = d["enable"] | true;
    String id, e;
    {
      SysLock l;
      e = wm::install(files, id);
      // Über USB installiert = vom Besitzer gewollt -> Zugriffe gleich freigeben
      if (!e.length() && enable) wm::setEnabled(id, true, true);
    }
    reply(e.length() ? "ERR " + e : "OK " + id);
  } else if (cmd == "WIFI") {
    String json;
    JsonDocument d;
    if (!decodeB64(arg, json) || deserializeJson(d, json)) {
      reply("ERR ungültig");
      return;
    }
    String ssid = d["ssid"] | "", pass = d["pass"] | "";
    if (!ssid.length()) {
      reply("ERR ssid fehlt");
      return;
    }
    {
      SysLock l;
      g_settings.setupDone = 1;
      net::connect(ssid, pass);
    }
    reply("OK");
  } else if (cmd == "SETUPDONE") {
    SysLock l;
    g_settings.setupDone = 1;
    g_settings.save();
    reply("OK");
  } else if (cmd == "BENCH") {
    // Zeichenoperationen auf einem Schattenpuffer messen (Bildschirm bleibt unberührt)
    SysLock l;
    Canvas& cv = ui::canvas();
    uint16_t* tmp = (uint16_t*)heap_caps_malloc(LCD_W * LCD_H * 2, MALLOC_CAP_SPIRAM);
    if (!tmp) { reply("ERR kein Speicher"); return; }
    uint16_t* old = cv.setBuffer(tmp);
    cv.resetClip();
    cv.setOrigin(0, 0);
    auto t = [&](const char* name, std::function<void()> f) {
      uint32_t t0 = micros();
      for (int i = 0; i < 5; i++) f();
      log("[BENCH] %-22s %6.2f ms", name, (micros() - t0) / 5000.0f);
    };
    t("fill 320x480", [&] { cv.fill(0x1234); });
    t("fillRect 300x200", [&] { cv.fillRect(10, 10, 300, 200, 0x4321); });
    t("fillRect alpha", [&] { cv.fillRect(10, 10, 300, 200, 0x4321, 128); });
    t("roundRect 284x56", [&] { cv.fillRoundRect(18, 100, 284, 56, 28, 0x7BEF); });
    t("circle r100", [&] { cv.fillCircle(160, 240, 100, 0x07E0); });
    t("ring voll r88", [&] { cv.arc(160, 240, 88, 13, 0, 360, 0x7BEF); });
    t("ring 0-270 r88", [&] { cv.arc(160, 240, 88, 13, 0, 270, 0xF800); });
    t("text huge 0:00", [&] { cv.text(160, 300, "0:00", font_huge, 0xFFFF, CENTER); });
    t("text num 0:00", [&] { cv.text(160, 300, "0:00", font_num, 0xFFFF, CENTER); });
    t("text body 40 Zeichen", [&] { cv.text(10, 300, "Noch 8:00 h bis zum Soll, Woche 0:01 / 40", font_body, 0xFFFF); });
    t("line 200px", [&] { cv.line(20, 20, 220, 300, 4, 0xFFFF); });
    t("os.time/mktime", [&] { struct tm q = {}; q.tm_year = 126; q.tm_mon = 11; q.tm_mday = 1; mktime(&q); });
    t("localtime", [&] { time_t n = time(nullptr); struct tm q; localtime_r(&n, &q); });
    cv.setBuffer(old);
    free(tmp);
    uint32_t lua = 0, pg = ui::benchPage(lua);
    log("[BENCH] aktuelle Seite          %6.2f ms (davon Lua on_draw %.2f ms)", pg / 1000.0f, lua / 1000.0f);
    reply("OK");
  } else if (cmd == "CODEC") {
    // CODEC <reg> [wert] (hex) – lesen oder schreiben
    unsigned reg = 0, val = 0;
    int n = sscanf(arg.c_str(), "%x %x", &reg, &val);
    if (n == 2) audio::codecWrite(reg, val);
    char b[48];
    snprintf(b, sizeof(b), "OK reg %02X = %02X", reg, audio::codecRead(reg) & 0xFF);
    reply(b);
  } else if (cmd == "MIC") {
    audio::record(0xFFFFFFFF, 500);  // Ergebnis protokolliert der Widget-Manager
    reply("OK Aufnahme läuft");
  } else if (cmd == "TONE") {
    int hz = arg.length() ? arg.toInt() : 1000;
    audio::tone(0, hz, 600);
    reply("OK");
  } else if (cmd == "LCD") {
    if (arg == "RESET") { display::testReset(); reply("OK lcd reset"); }
    else { char b[40]; snprintf(b, sizeof(b), "LCD %02X bl=%u", display::status(), display::backlight()); reply(b); }
  } else if (cmd == "PAGE") {
    // PAGE face | <widget-id> – Seite direkt öffnen (Entwicklung)
    {
      SysLock l;
      ui::openWidget(arg.length() ? arg : String("face"));
    }
    reply("OK");
  } else if (cmd == "STREAM") {
    // STREAM <url> | STOP | PAUSE | RESUME | INFO – Radio/Podcast testen
    String a = arg;
    a.trim();
    String up = a;
    up.toUpperCase();
    if (up == "STOP") stream::stop();
    else if (up == "PAUSE") stream::pause();
    else if (up == "RESUME") stream::resume();
    else if (up.length() && up != "INFO") {
      String err;
      if (!stream::start(0, a, "Konsole", err)) {
        reply(("ERR " + err).c_str());
        return;
      }
    }
    stream::Info i = stream::info();
    char b[400];
    snprintf(b, sizeof(b), "OK %s | %s | %s | %s | %s | %u/%u s | %u kbit/s | %u Hz | Puffer %u %%", stream::stateName(i.state),
             i.station.c_str(), i.title.c_str(), i.live ? "live" : "Datei", i.error.c_str(), (unsigned)i.posSec, (unsigned)i.durSec,
             (unsigned)i.kbps, (unsigned)i.rate, (unsigned)i.buffer);
    reply(b);
  } else if (cmd == "SPK") {
    arg.toUpperCase();
    audio::setDetectNoAmp(arg == "NOAMP");
    audio::detectSpeaker();
    reply("OK Messung läuft");
  } else if (cmd == "FACE") {
    {
      SysLock l;
      g_settings.faceStyle = arg;
      g_settings.save();
    }
    ui::faceSettingsChanged();
    reply("OK");
  } else if (cmd == "MOOD") {
    char m[24] = {0};
    int sec = 30;
    sscanf(arg.c_str(), "%23s %d", m, &sec);
    {
      SysLock l;
      ui::setMood(m, sec);
    }
    reply("OK");
  } else if (cmd == "SHOT") {
    // Bildschirmfoto in zwei Schritten: "SHOT" friert ein Abbild ein, "ROW y" liefert 8 Zeilen als Base64
    static uint8_t* snap = nullptr;
    const int w = LCD_W, rows = 8;
    const size_t total = (size_t)w * LCD_H * 2;
    arg.trim();
    if (arg.startsWith("ROW")) {
      int y = arg.substring(3).toInt();
      if (!snap || y < 0 || y + rows > LCD_H) {
        reply("ERR keine Aufnahme");
        return;
      }
      static unsigned char enc[w * rows * 2 * 4 / 3 + 8];
      size_t olen = 0;
      mbedtls_base64_encode(enc, sizeof(enc), &olen, snap + (size_t)y * w * 2, w * rows * 2);
      Serial.setTxTimeoutMs(500);
      Serial.print("KUMI ROW ");
      Serial.print(y);
      Serial.print(' ');
      Serial.write(enc, olen);
      Serial.write('\n');
      Serial.flush();
      Serial.setTxTimeoutMs(0);
      return;
    }
    if (arg == "END") {
      free(snap);
      snap = nullptr;
      reply("OK");
      return;
    }
    if (!snap) snap = (uint8_t*)heap_caps_malloc(total, MALLOC_CAP_SPIRAM);
    if (!snap) {
      reply("ERR kein Speicher");
      return;
    }
    {
      SysLock l;
      memcpy(snap, ui::canvas().buffer(), total);
    }
    reply(String("OK ") + w + " " + LCD_H);
  } else if (cmd == "TOUCH") {
    // TOUCH tap x y | hold x y ms | swipe x y x2 y2 ms
    char kind[8] = {0};
    int a = 0, b = 0, c = 0, e = 0, f = 300;
    int n = sscanf(arg.c_str(), "%7s %d %d %d %d %d", kind, &a, &b, &c, &e, &f);
    if (n < 3) {
      reply("ERR TOUCH tap|hold|swipe x y [x2 y2 ms]");
      return;
    }
    ui::injectGesture(String(kind), a, b, c, e, n >= 4 && !strcmp(kind, "hold") ? c : f);
    reply("OK");
  } else {
    reply("ERR unbekannter Befehl (HELP)");
  }
}

void consoleTask(void*) {
  // fester Zeilenpuffer im PSRAM: Anhängen ist O(1), große INSTALL-Zeilen laufen nicht über
  const size_t cap = 262144;
  char* line = (char*)heap_caps_malloc(cap, MALLOC_CAP_SPIRAM);
  size_t len = 0;
  uint8_t chunk[512];
  for (;;) {
    int avail = Serial.available();
    if (avail <= 0) {
      vTaskDelay(pdMS_TO_TICKS(2));
      continue;
    }
    size_t n = Serial.readBytes(chunk, min((int)sizeof(chunk), avail));
    for (size_t i = 0; i < n; i++) {
      char ch = (char)chunk[i];
      if (ch == '\n') {
        line[len] = 0;
        String l(line);
        len = 0;
        command(l);
      } else if (ch != '\r' && len < cap - 1) {
        line[len++] = ch;
      }
    }
  }
}

// ---------------------------------------------------------------- Überwachung
void monitorTask(void*) {
  uint32_t lastLoops = uiLoops, lastChange = millis(), lastBeat = millis();
  bool reported = false;
  for (;;) {
    vTaskDelay(pdMS_TO_TICKS(500));
    uint32_t now = millis();
    if (uiLoops != lastLoops) {
      lastLoops = uiLoops;
      lastChange = now;
      if (reported) log("[OK] UI läuft wieder");
      reported = false;
    } else if (!reported && now - lastChange > 2500) {
      reported = true;
      TaskHandle_t holder = xSemaphoreGetMutexHolder(g_lock);
      log("[HÄNGER] UI-Schleife steht seit %lu ms in '%s', Sperre gehalten von: %s", (unsigned long)(now - lastChange),
          (const char*)uiStage, holder ? pcTaskGetName(holder) : "niemand");
    }
    if (s_verbose && now - lastBeat >= 5000) {
      float secs = (now - lastBeat) / 1000.0f;
      lastBeat = now;
      uint32_t fr = s_frames;
      log("[HB] up=%lus fps=%.1f render=%luus(max %lu) flush=max %luus rows/frame=%lu heap=%u(min %u) psram=%uK wifi=%s stage=%s",
          (unsigned long)(now / 1000), fr / secs, (unsigned long)(fr ? s_renderSum / fr : 0), (unsigned long)s_renderMax,
          (unsigned long)s_flushMax, (unsigned long)(fr ? s_rowsSum / fr : 0), (unsigned)ESP.getFreeHeap(),
          (unsigned)ESP.getMinFreeHeap(), (unsigned)(ESP.getFreePsram() / 1024),
          net::connected() ? net::ip().c_str() : (net::apActive() ? "AP" : "-"), (const char*)uiStage);
      s_frames = s_renderMax = s_flushMax = s_renderSum = s_rowsSum = 0;
    }
    // stabil gelaufen -> Absturzzähler zurücksetzen
    if (now > 60000 && s_crashCount) s_crashCount = 0;
  }
}
}  // namespace

void begin() {
  s_logLock = xSemaphoreCreateMutex();
  s_ring = (char*)heap_caps_calloc(kRing, kLineLen, MALLOC_CAP_SPIRAM);
  esp_reset_reason_t r = esp_reset_reason();
  s_reset = resetName(r);
  if (s_crashMagic != 0x4B554D49) {
    s_crashMagic = 0x4B554D49;
    s_crashCount = 0;
  }
  // Nur echte Abstürze zählen. ESP_RST_WDT (RTC-Watchdog) entsteht auch beim Neustart durch Flash-Werkzeuge.
  if (r == ESP_RST_PANIC || r == ESP_RST_TASK_WDT || r == ESP_RST_INT_WDT) s_crashCount++;
  else s_crashCount = 0;
  s_crashLoop = s_crashCount >= 3;
  log("[KumiOS] %s – Start nach: %s%s", KUMIOS_VERSION, s_reset, s_crashLoop ? " (mehrfach -> abgesicherter Modus)" : "");
  xTaskCreatePinnedToCore(monitorTask, "diag", 4096, nullptr, 4, nullptr, 0);
  // höhere Priorität als die Bildübertragung, damit große Zeilen (Widget-Installation) nicht überlaufen
  xTaskCreatePinnedToCore(consoleTask, "console", 8192, nullptr, 7, nullptr, 0);
}

const char* lastReset() { return s_reset; }
bool crashLoop() { return s_crashLoop; }
void setVerbose(bool on) { s_verbose = on; }
bool verbose() { return s_verbose; }

void frameStats(uint32_t renderUs, uint32_t flushUs, int rows) {
  s_frames++;
  s_renderSum += renderUs;
  s_rowsSum += rows;
  if (renderUs > s_renderMax) s_renderMax = renderUs;
  if (flushUs > s_flushMax) s_flushMax = flushUs;
}

void log(const char* fmt, ...) {
  char buf[256];
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(buf, sizeof(buf), fmt, ap);
  va_end(ap);
  Serial.println(buf);
  if (!s_logLock || !s_ring) return;
  if (xSemaphoreTake(s_logLock, pdMS_TO_TICKS(50)) != pdTRUE) return;
  char ts[16];
  uint32_t t = millis() / 1000;
  snprintf(ts, sizeof(ts), "%02lu:%02lu:%02lu ", (unsigned long)(t / 3600), (unsigned long)(t / 60 % 60), (unsigned long)(t % 60));
  snprintf(s_ring + s_head * kLineLen, kLineLen, "%s%s", ts, buf);
  s_head = (s_head + 1) % kRing;
  if (s_count < kRing) s_count++;
  xSemaphoreGive(s_logLock);
}

String logJson() {
  JsonDocument d;
  JsonArray a = d.to<JsonArray>();
  if (s_ring && xSemaphoreTake(s_logLock, pdMS_TO_TICKS(200)) == pdTRUE) {
    for (int i = 0; i < s_count; i++) a.add((const char*)(s_ring + ((s_head - s_count + i + kRing) % kRing) * kLineLen));
    xSemaphoreGive(s_logLock);
  }
  String out;
  serializeJson(d, out);
  return out;
}

}  // namespace diag
