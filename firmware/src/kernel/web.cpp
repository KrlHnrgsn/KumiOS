// Webserver: Geräteseite + REST-API (+ Kumiki-kompatible Widget-Endpunkte)
#include "web.h"
#include <Arduino.h>
#include <WebServer.h>
#include <WiFi.h>
#include <Update.h>
#include <ArduinoJson.h>
#include "esp_heap_caps.h"
#include "../config.h"
#include "settings.h"
#include "net.h"
#include "lock.h"
#include "../board/audio.h"
#include "../board/airplay.h"
#include "../board/stream.h"
#include "../ui/ui.h"
#include "../widgets/manager.h"
#include "../generated/webui.h"
#include "diag.h"

namespace web {
namespace {
WebServer s_srv(80);

// Upload-Puffer (ZIP-Installation)
uint8_t* s_up = nullptr;
size_t s_upLen = 0;
bool s_upTooBig = false;
String s_otaErr;
bool s_otaOk = false;

void sendJson(int code, JsonDocument& doc) {
  String out;
  serializeJson(doc, out);
  s_srv.sendHeader("Cache-Control", "no-store");
  s_srv.send(code, "application/json", out);
}

void ok(const char* msg = "ok") {
  JsonDocument d;
  d["ok"] = true;
  d["message"] = msg;
  sendJson(200, d);
}

void err(int code, const String& msg) {
  JsonDocument d;
  d["ok"] = false;
  d["error"] = msg;
  sendJson(code, d);
}

bool auth() {
  if (!g_settings.webPassword.length()) return true;
  if (s_srv.authenticate("kumi", g_settings.webPassword.c_str())) return true;
  s_srv.requestAuthentication(BASIC_AUTH, "KumiOS", "Passwort erforderlich");
  return false;
}

// Zustandsändernde Aufrufe brauchen einen eigenen Header (Schutz vor fremden Webseiten)
bool action() {
  if (!auth()) return false;
  if (s_srv.header("X-Kumi-Action") == "1" || s_srv.header("X-Buddy-Action") == "1") return true;
  err(403, "Header X-Kumi-Action: 1 fehlt");
  return false;
}

bool bodyJson(JsonDocument& doc) {
  DeserializationError e = deserializeJson(doc, s_srv.arg("plain"));
  if (e) {
    err(400, String("Ungültiges JSON: ") + e.c_str());
    return false;
  }
  return true;
}

String idArg(JsonDocument* doc = nullptr) {
  if (s_srv.hasArg("id")) return s_srv.arg("id");
  if (doc) return (*doc)["id"] | "";
  return "";
}

// ---------------------------------------------------------------- Handler
void hIndex() {
  if (!auth()) return;
  s_srv.sendHeader("Content-Encoding", "gzip");
  s_srv.sendHeader("Cache-Control", "no-cache");
  s_srv.send_P(200, "text/html; charset=utf-8", (const char*)kWebUi, sizeof(kWebUi));
}

// Arbeitszeit-Ansicht: Ziel der QR-Codes des Arbeitszeit-Widgets. Die Daten stecken nur im Link
// (#-Teil, wird nie an den Server geschickt) – die Seite selbst enthält nichts Privates, daher ohne Passwort.
void hZeit() {
  s_srv.sendHeader("Content-Encoding", "gzip");
  s_srv.sendHeader("Cache-Control", "max-age=86400");
  s_srv.send_P(200, "text/html; charset=utf-8", (const char*)kZeitUi, sizeof(kZeitUi));
}

void hStatus() {
  if (!auth()) return;
  JsonDocument d;
  {
    SysLock l;
    d["name"] = g_settings.deviceName;
    d["version"] = KUMIOS_VERSION;
    d["os"] = "KumiOS";
    d["connected"] = net::connected();
    d["ssid"] = net::ssid();
    d["ip"] = net::ip();
    d["rssi"] = net::rssi();
    d["host"] = net::hostname() + ".local";
    d["ap"] = net::apActive();
    d["apSsid"] = net::apSsid();
    d["timeValid"] = net::timeValid();
    d["time"] = (uint32_t)time(nullptr);
    d["uptime"] = millis() / 1000;
    d["heap"] = ESP.getFreeHeap();
    d["psram"] = ESP.getFreePsram();
    d["audio"] = audio::ok();
    d["safeMode"] = wm::safeMode();
    d["mood"] = ui::mood();
    d["theme"] = ui::isLight() ? "light" : "dark";
    {
      stream::Info si = stream::info();
      JsonObject st = d["stream"].to<JsonObject>();
      st["state"] = stream::stateName(si.state);
      st["name"] = si.name;
      st["station"] = si.station;
      st["title"] = si.title;
      st["date"] = si.date;
      st["error"] = si.error;
      st["live"] = si.live;
      st["pos"] = si.posSec;
      st["dur"] = si.durSec;
    }
    {
      airplay::Info ai = airplay::info();
      JsonObject ap = d["airplay"].to<JsonObject>();
      ap["enabled"] = airplay::enabled();
      ap["connected"] = ai.connected;
      ap["playing"] = ai.playing;
      ap["sender"] = ai.sender;
      ap["title"] = ai.title;
      ap["artist"] = ai.artist;
      ap["volume"] = ai.volume;
      ap["packets"] = ai.packets;
      ap["lost"] = ai.lost;
      ap["bad"] = ai.bad;
      ap["resent"] = ai.resent;
    }
    JsonObject s = d["settings"].to<JsonObject>();
    s["name"] = g_settings.deviceName;
    s["brightness"] = g_settings.brightness;
    s["volume"] = g_settings.volume;
    s["sounds"] = g_settings.sounds;
    s["airplay"] = g_settings.airplay;
    s["theme"] = g_settings.theme;
    s["accent"] = g_settings.accent;
    s["tz"] = g_settings.tz;
    s["tzName"] = g_settings.tzName;
    s["nightMode"] = g_settings.nightMode;
    s["nightFrom"] = g_settings.nightFrom;
    s["nightTo"] = g_settings.nightTo;
    s["returnMinutes"] = g_settings.returnMinutes;
    s["clock24"] = g_settings.clock24;
    s["showSeconds"] = g_settings.showSeconds;
    s["hasPassword"] = g_settings.webPassword.length() > 0;
    s["faceStyle"] = g_settings.faceStyle;
    s["faceAuto"] = g_settings.faceAuto;
    s["faceSet"] = g_settings.faceSet;
    s["faceMood"] = g_settings.faceMood;
    s["faceWidgets"] = g_settings.faceWidgets;
    s["faceClock"] = g_settings.faceClock;
    s["reduceMotion"] = g_settings.reduceMotion;
    s["speaker"] = g_settings.speaker;
    d["speakerDetected"] = audio::speakerState();
    d["lastReset"] = diag::lastReset();
  }
  sendJson(200, d);
}

void hSettings() {
  if (!action()) return;
  JsonDocument b;
  if (!bodyJson(b)) return;
  {
    SysLock l;
    if (b["name"].is<const char*>()) {
      String n = b["name"].as<String>();
      n.trim();
      if (n.length() && n.length() <= 32) g_settings.deviceName = n;
    }
    if (b["brightness"].is<int>()) g_settings.brightness = constrain(b["brightness"].as<int>(), 5, 100);
    if (b["volume"].is<int>()) {
      g_settings.volume = constrain(b["volume"].as<int>(), 0, 100);
      audio::setVolume(g_settings.volume);
    }
    if (b["sounds"].is<bool>()) g_settings.sounds = b["sounds"];
    if (b["airplay"].is<bool>()) {
      g_settings.airplay = b["airplay"];
      airplay::setEnabled(g_settings.airplay);
    }
    if (b["theme"].is<const char*>()) {
      String t = b["theme"].as<String>();
      if (t == "dark" || t == "light" || t == "auto") g_settings.theme = t;
    }
    if (b["accent"].is<const char*>()) {
      String a = b["accent"].as<String>();
      if (a.length() == 7 && a[0] == '#') g_settings.accent = a;
    }
    if (b["tz"].is<const char*>()) {
      g_settings.tz = b["tz"].as<String>();
      g_settings.tzName = b["tzName"] | g_settings.tz.c_str();
      net::applyTimezone();
    }
    if (b["nightMode"].is<bool>()) g_settings.nightMode = b["nightMode"];
    if (b["nightFrom"].is<int>()) g_settings.nightFrom = constrain(b["nightFrom"].as<int>(), 0, 23);
    if (b["nightTo"].is<int>()) g_settings.nightTo = constrain(b["nightTo"].as<int>(), 0, 23);
    if (b["returnMinutes"].is<int>()) g_settings.returnMinutes = constrain(b["returnMinutes"].as<int>(), 0, 120);
    if (b["clock24"].is<bool>()) g_settings.clock24 = b["clock24"];
    if (b["showSeconds"].is<bool>()) g_settings.showSeconds = b["showSeconds"];
    if (b["password"].is<const char*>()) g_settings.webPassword = b["password"].as<String>();
    bool faceChanged = false;
    if (b["faceStyle"].is<const char*>()) { g_settings.faceStyle = b["faceStyle"].as<String>(); faceChanged = true; }
    if (b["faceAuto"].is<int>()) g_settings.faceAuto = constrain(b["faceAuto"].as<int>(), 0, 3);
    if (b["faceSet"].is<int>()) g_settings.faceSet = b["faceSet"].as<int>();
    if (b["faceMood"].is<const char*>()) g_settings.faceMood = b["faceMood"].as<String>();
    if (b["faceWidgets"].is<const char*>()) g_settings.faceWidgets = b["faceWidgets"].as<String>();
    if (b["faceClock"].is<bool>()) g_settings.faceClock = b["faceClock"];
    if (b["reduceMotion"].is<bool>()) g_settings.reduceMotion = b["reduceMotion"];
    if (b["speaker"].is<int>()) {
      g_settings.speaker = constrain(b["speaker"].as<int>(), 0, 2);
      ui::widgetsChanged();
    }
    if (b["detectSpeaker"].is<bool>()) audio::detectSpeaker();
    if (faceChanged) ui::faceSettingsChanged();
    g_settings.save();
    ui::settingsChanged();
  }
  ok("Gespeichert");
}

void hWifiScan() {
  if (!auth()) return;
  String r = net::scanResultJson();
  if (s_srv.hasArg("start") || r == "[]") {
    net::startScan();
    if (!r.length() || s_srv.hasArg("start")) r = "";
  }
  if (!r.length()) {
    s_srv.send(200, "application/json", "{\"scanning\":true}");
    return;
  }
  s_srv.send(200, "application/json", "{\"scanning\":false,\"networks\":" + r + "}");
}

void hWifi() {
  if (!action()) return;
  JsonDocument b;
  if (!bodyJson(b)) return;
  String ssid = b["ssid"] | "";
  String pass = b["pass"] | "";
  if (!ssid.length() || ssid.length() > 32 || pass.length() > 63) {
    err(400, "Ungültige WLAN-Daten");
    return;
  }
  ok("Verbinde …");
  delay(300);
  SysLock l;
  net::connect(ssid, pass);
}

void hWidgets() {
  if (!auth()) return;
  String out;
  {
    SysLock l;
    out = wm::listJson();
  }
  s_srv.sendHeader("Cache-Control", "no-store");
  s_srv.send(200, "application/json", out);
}

void hWidgetGet() {
  if (!auth()) return;
  JsonDocument d;
  {
    SysLock l;
    Widget* w = wm::find(idArg());
    if (!w) {
      err(404, "Widget nicht gefunden");
      return;
    }
    wm::toJson(*w, d.to<JsonObject>(), true);
  }
  sendJson(200, d);
}

void hWidgetFile() {
  if (!auth()) return;
  String name = s_srv.arg("name");
  if (name != "widget.json" && name != "main.lua" && name != "README.md" && name != "LICENSE.txt") {
    err(400, "Datei nicht erlaubt");
    return;
  }
  String content;
  {
    SysLock l;
    Widget* w = wm::find(idArg());
    if (!w) {
      err(404, "Widget nicht gefunden");
      return;
    }
    content = wm::readFile(*w, name.c_str());
  }
  s_srv.send(200, "text/plain; charset=utf-8", content);
}

void hWidgetView() {
  if (!auth()) return;
  JsonDocument d;
  {
    SysLock l;
    Widget* w = wm::find(idArg());
    if (!w) {
      err(404, "Widget nicht gefunden");
      return;
    }
    d["id"] = w->id;
    d["value"] = w->view == WView::Text ? w->text : w->show;
    d["theme"] = ui::widgetTheme(*w).light ? "light" : "dark";
    JsonArray bs = d["buttons"].to<JsonArray>();
    for (auto& b : w->buttons) bs.add(b.label);
    d["error"] = w->error;
  }
  sendJson(200, d);
}

void hUploadChunk() {
  HTTPUpload& u = s_srv.upload();
  if (u.status == UPLOAD_FILE_START) {
    if (s_up) free(s_up);
    s_up = (uint8_t*)heap_caps_malloc(160 * 1024, MALLOC_CAP_SPIRAM);
    s_upLen = 0;
    s_upTooBig = false;
  } else if (u.status == UPLOAD_FILE_WRITE) {
    if (!s_up || s_upLen + u.currentSize > 160 * 1024) {
      s_upTooBig = true;
      return;
    }
    memcpy(s_up + s_upLen, u.buf, u.currentSize);
    s_upLen += u.currentSize;
  }
}

void hInstall() {
  if (!action()) return;
  String id, e;
  if (s_srv.hasArg("plain") && s_srv.arg("plain").startsWith("{")) {
    // JSON: {"files": {"widget.json": "...", "main.lua": "..."}}
    JsonDocument b;
    if (!bodyJson(b)) return;
    std::map<String, String> files;
    for (JsonPairConst kv : b["files"].as<JsonObjectConst>()) files[kv.key().c_str()] = kv.value().as<String>();
    SysLock l;
    e = wm::install(files, id);
  } else {
    if (s_upTooBig || !s_up) e = "Datei zu groß (max. 160 KiB)";
    else {
      SysLock l;
      e = wm::installZip(s_up, s_upLen, id);
    }
    if (s_up) {
      free(s_up);
      s_up = nullptr;
    }
  }
  if (e.length()) {
    err(400, e);
    return;
  }
  JsonDocument d;
  {
    SysLock l;
    Widget* w = wm::find(id);
    d["ok"] = true;
    d["id"] = id;
    if (w) {
      d["enabled"] = w->enabled;
      d["needsGrant"] = w->needsGrant() && !w->granted;
    }
  }
  sendJson(200, d);
}

void hEnable() {
  if (!action()) return;
  JsonDocument b;
  if (s_srv.hasArg("plain") && s_srv.arg("plain").startsWith("{")) deserializeJson(b, s_srv.arg("plain"));
  String id = idArg(&b);
  bool en = s_srv.hasArg("enabled") ? s_srv.arg("enabled") == "true" : (b["enabled"] | false);
  bool grant = s_srv.hasArg("grant") ? s_srv.arg("grant") == "true" : (b["grant"] | false);
  String e;
  {
    SysLock l;
    e = wm::setEnabled(id, en, grant);
  }
  if (e.length()) err(400, e);
  else ok();
}

void hConfig() {
  if (!action()) return;
  JsonDocument b;
  if (!bodyJson(b)) return;
  String e;
  {
    SysLock l;
    e = wm::setConfig(b["id"] | "", b["values"].as<JsonObjectConst>());
  }
  if (e.length()) err(400, e);
  else ok("Gespeichert");
}

void hOpen() {
  if (!action()) return;
  JsonDocument b;
  if (s_srv.hasArg("plain") && s_srv.arg("plain").startsWith("{")) deserializeJson(b, s_srv.arg("plain"));
  SysLock l;
  ui::openWidget(idArg(&b));
  ok();
}

void hRemove() {
  if (!action()) return;
  JsonDocument b;
  if (s_srv.hasArg("plain") && s_srv.arg("plain").startsWith("{")) deserializeJson(b, s_srv.arg("plain"));
  bool r;
  {
    SysLock l;
    r = wm::remove(idArg(&b));
  }
  if (r) ok("Entfernt");
  else err(404, "Widget nicht gefunden");
}

void hOrder() {
  if (!action()) return;
  JsonDocument b;
  if (!bodyJson(b)) return;
  std::vector<String> ids;
  for (JsonVariantConst v : b["ids"].as<JsonArrayConst>()) ids.push_back(v.as<String>());
  SysLock l;
  wm::setOrder(ids);
  ok();
}

void hButton() {
  if (!action()) return;
  JsonDocument b;
  if (s_srv.hasArg("plain") && s_srv.arg("plain").startsWith("{")) deserializeJson(b, s_srv.arg("plain"));
  int idx = s_srv.hasArg("index") ? s_srv.arg("index").toInt() : (b["index"] | 1);
  SysLock l;
  Widget* w = wm::find(idArg(&b));
  if (!w) {
    err(404, "Widget nicht gefunden");
    return;
  }
  wm::button(*w, idx);
  ui::requestRedraw();
  ok();
}

void hMood() {
  if (!action()) return;
  JsonDocument b;
  if (!bodyJson(b)) return;
  SysLock l;
  ui::setMood(b["mood"] | "froh", b["seconds"] | 10);
  ok();
}

// Wiedergabe (Radio/Podcast) steuern: {"action":"pause"|"resume"|"stop"}
void hStream() {
  if (!action()) return;
  JsonDocument b;
  if (!bodyJson(b)) return;
  String a = b["action"] | "";
  if (a == "pause") stream::pause();
  else if (a == "resume") stream::resume();
  else if (a == "stop") stream::stop();
  else if (a == "airplay-stop") airplay::stop();
  ok();
}

void hDebugLog() {
  if (!auth()) return;
  s_srv.sendHeader("Cache-Control", "no-store");
  s_srv.send(200, "application/json", diag::logJson());
}

void hDebugTouch() {
  if (!action()) return;
  JsonDocument b;
  if (!bodyJson(b)) return;
  ui::injectGesture(b["kind"] | "tap", b["x"] | 160, b["y"] | 240, b["x2"] | 160, b["y2"] | 240, b["ms"] | 300);
  ok();
}

void hRestart() {
  if (!action()) return;
  ok("Neustart …");
  delay(400);
  ESP.restart();
}

void hFactory() {
  if (!action()) return;
  ok("Zurückgesetzt – Neustart …");
  delay(400);
  g_settings.factoryReset();
  ESP.restart();
}

void hOtaChunk() {
  HTTPUpload& u = s_srv.upload();
  if (u.status == UPLOAD_FILE_START) {
    s_otaErr = "";
    s_otaOk = false;
    if (g_settings.webPassword.length() && !s_srv.authenticate("kumi", g_settings.webPassword.c_str())) {
      s_otaErr = "Nicht angemeldet";
      return;
    }
    if (!Update.begin(UPDATE_SIZE_UNKNOWN, U_FLASH)) s_otaErr = Update.errorString();
    else {
      SysLock l;
      ui::toast("Update wird installiert …", 0);
    }
  } else if (u.status == UPLOAD_FILE_WRITE) {
    if (s_otaErr.length()) return;
    if (u.totalSize == 0 && u.currentSize > 0 && u.buf[0] != 0xE9) {
      s_otaErr = "Keine ESP32-Firmware (.bin)";
      Update.abort();
      return;
    }
    if (Update.write(u.buf, u.currentSize) != u.currentSize) s_otaErr = Update.errorString();
  } else if (u.status == UPLOAD_FILE_END) {
    if (s_otaErr.length()) return;
    if (Update.end(true)) s_otaOk = true;
    else s_otaErr = Update.errorString();
  } else if (u.status == UPLOAD_FILE_ABORTED) {
    Update.abort();
    s_otaErr = "Abgebrochen";
  }
}

void hOta() {
  if (!action()) return;
  if (!s_otaOk) {
    err(400, s_otaErr.length() ? s_otaErr : String("Update fehlgeschlagen"));
    return;
  }
  ok("Update installiert – Neustart …");
  delay(600);
  ESP.restart();
}

void hScreenshot() {
  if (!auth()) return;
  const int W = LCD_W, H = LCD_H;
  const uint32_t dataSize = W * H * 2, off = 14 + 40 + 12;
  uint8_t hdr[66] = {0};
  auto p32 = [&](int o, uint32_t v) { hdr[o] = v; hdr[o + 1] = v >> 8; hdr[o + 2] = v >> 16; hdr[o + 3] = v >> 24; };
  hdr[0] = 'B';
  hdr[1] = 'M';
  p32(2, off + dataSize);
  p32(10, off);
  p32(14, 40);
  p32(18, W);
  p32(22, (uint32_t)(-H));  // von oben nach unten
  hdr[26] = 1;
  hdr[28] = 16;
  p32(30, 3);  // BI_BITFIELDS
  p32(34, dataSize);
  p32(54, 0xF800);
  p32(58, 0x07E0);
  p32(62, 0x001F);
  s_srv.setContentLength(off + dataSize);
  s_srv.sendHeader("Cache-Control", "no-store");
  s_srv.send(200, "image/bmp", "");
  s_srv.sendContent((const char*)hdr, sizeof(hdr));
  const int rows = 16;
  uint16_t* buf = (uint16_t*)malloc(W * rows * 2);
  if (!buf) return;
  for (int y = 0; y < H; y += rows) {
    {
      SysLock l;
      const uint16_t* fb = ui::canvas().buffer() + y * W;
      for (int i = 0; i < W * rows; i++) buf[i] = (uint16_t)((fb[i] >> 8) | (fb[i] << 8));
    }
    s_srv.sendContent((const char*)buf, W * rows * 2);
  }
  free(buf);
}

void hNotFound() {
  // Captive Portal: im Einrichtungs-WLAN alles auf die Geräteseite umleiten
  // nur für Geräte, die tatsächlich im Einrichtungs-WLAN hängen
  bool viaAp = net::apActive() && s_srv.client().localIP() == WiFi.softAPIP();
  if (viaAp && s_srv.hostHeader() != net::apIp()) {
    s_srv.sendHeader("Location", "http://" + net::apIp() + "/", true);
    s_srv.send(302, "text/plain", "");
    return;
  }
  if (s_srv.method() == HTTP_OPTIONS) {
    s_srv.send(204);
    return;
  }
  err(404, "Nicht gefunden");
}

void task(void*) {
  for (;;) {
    s_srv.handleClient();
    net::loop();
    delay(2);
  }
}
}  // namespace

void begin() {
  const char* hdrs[] = {"X-Kumi-Action", "X-Buddy-Action", "Authorization"};
  s_srv.collectHeaders(hdrs, 3);
  s_srv.on("/", HTTP_GET, hIndex);
  s_srv.on("/a", HTTP_GET, hZeit);
  s_srv.on("/index.html", HTTP_GET, hIndex);
  s_srv.on("/api/status", HTTP_GET, hStatus);
  s_srv.on("/api/settings", HTTP_POST, hSettings);
  s_srv.on("/api/wifi/scan", HTTP_GET, hWifiScan);
  s_srv.on("/api/wifi", HTTP_POST, hWifi);
  s_srv.on("/api/widgets", HTTP_GET, hWidgets);
  s_srv.on("/api/widgets/get", HTTP_GET, hWidgetGet);
  s_srv.on("/api/widgets/file", HTTP_GET, hWidgetFile);
  s_srv.on("/api/widgets/view", HTTP_GET, hWidgetView);
  s_srv.on("/api/widgets/install", HTTP_POST, hInstall, hUploadChunk);
  s_srv.on("/api/widgets/enable", HTTP_POST, hEnable);
  s_srv.on("/api/widgets/config", HTTP_POST, hConfig);
  s_srv.on("/api/widgets/open", HTTP_POST, hOpen);
  s_srv.on("/api/widgets/remove", HTTP_POST, hRemove);
  s_srv.on("/api/widgets/order", HTTP_POST, hOrder);
  s_srv.on("/api/widgets/button", HTTP_POST, hButton);
  s_srv.on("/api/mood", HTTP_POST, hMood);
  s_srv.on("/api/stream", HTTP_POST, hStream);
  s_srv.on("/api/restart", HTTP_POST, hRestart);
  s_srv.on("/api/debug/log", HTTP_GET, hDebugLog);
  s_srv.on("/api/debug/touch", HTTP_POST, hDebugTouch);
  s_srv.on("/api/factory-reset", HTTP_POST, hFactory);
  s_srv.on("/api/ota", HTTP_POST, hOta, hOtaChunk);
  s_srv.on("/api/screenshot", HTTP_GET, hScreenshot);
  s_srv.onNotFound(hNotFound);
  s_srv.begin();
  xTaskCreatePinnedToCore(task, "web", 20480, nullptr, 2, nullptr, 0);
}

}  // namespace web
