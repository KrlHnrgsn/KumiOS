// Widget-Verwaltung: Installation, Prüfung, Konfiguration, Ereignisse.
#include "manager.h"
#include <LittleFS.h>
#include <algorithm>
#include "esp_rom_crc.h"
#include "esp_heap_caps.h"
#include "../config.h"
#include "../ui/ui.h"
#include "../board/audio.h"
#include "../board/stream.h"
#include "../kernel/settings.h"
#include "runtime.h"
#include "http.h"
#include "../kernel/diag.h"

extern "C" {
#include "miniz.h"
}

void Widget::addLog(const String& s) {
  char ts[16];
  uint32_t t = millis() / 1000;
  snprintf(ts, sizeof(ts), "[%02lu:%02lu:%02lu] ", (unsigned long)(t / 3600), (unsigned long)(t / 60 % 60),
           (unsigned long)(t % 60));
  log.push_back(String(ts) + s.substring(0, 400));
  if (log.size() > 60) log.erase(log.begin());
}

color_t Widget::accent(bool lightTheme) const {
  const char* hex = (lightTheme && lightAccentHex.length()) ? lightAccentHex.c_str() : accentHex.c_str();
  return hexColor(hex, hexColor(g_settings.accent.c_str(), rgb(122, 162, 255)));
}

namespace wm {
namespace {
std::vector<Widget*> s_widgets;
bool s_safe = false;
uint32_t s_lastSave = 0;

bool validId(const String& id) {
  if (id.length() < 1 || id.length() > 40) return false;
  if (id[0] < 'a' || id[0] > 'z') return false;
  for (char c : id)
    if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '.' || c == '-')) return false;
  return true;
}

bool validVersion(const String& v) {
  int parts = 0, digits = 0;
  for (size_t i = 0; i <= v.length(); i++) {
    char c = i < v.length() ? v[i] : '.';
    if (c == '.') {
      if (digits < 1 || digits > 3) return false;
      parts++;
      digits = 0;
    } else if (c >= '0' && c <= '9') digits++;
    else return false;
  }
  return parts == 3;
}

bool printable(const String& s, size_t maxBytes, bool allowEmpty = false) {
  if (!allowEmpty && !s.length()) return false;
  if (s.length() > maxBytes) return false;
  for (char c : s)
    if ((uint8_t)c < 0x20 || c == 0x7f) return false;
  return true;
}

bool validHost(const String& h) {
  if (h.length() < 3 || h.length() > 253 || h.indexOf('.') < 0) return false;
  if (h.endsWith(".local") || h.endsWith(".localhost") || h.endsWith(".lan") || h.endsWith(".internal")) return false;
  for (char c : h)
    if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '.' || c == '-')) return false;
  return true;
}

WSource sourceFrom(const String& s, bool& ok) {
  ok = true;
  if (s == "script") return WSource::Script;
  if (s == "text") return WSource::Text;
  if (s == "time") return WSource::Time;
  if (s == "date") return WSource::Date;
  if (s == "calendar") return WSource::Calendar;
  if (s == "counter") return WSource::Counter;
  if (s == "stopwatch") return WSource::Stopwatch;
  if (s == "flow") return WSource::Flow;
  ok = false;
  return WSource::Text;
}

// Prüft das Manifest und füllt das Widget. Leerer String = ok.
String parseManifest(const String& json, Widget& w) {
  if (json.length() > MAX_MANIFEST_BYTES) return "widget.json ist zu groß";
  JsonDocument doc;
  DeserializationError e = deserializeJson(doc, json);
  if (e) return String("widget.json ist kein gültiges JSON: ") + e.c_str();
  JsonObjectConst o = doc.as<JsonObjectConst>();
  if (o.isNull()) return "widget.json muss ein Objekt sein";
  w.schema = o["schema"] | 0;
  if (w.schema != 1 && w.schema != 2) return "schema muss 1 oder 2 sein";
  w.id = o["id"] | "";
  if (!validId(w.id)) return "Die ID beginnt mit a–z und enthält maximal 40 Zeichen aus a–z, 0–9, Punkt und Bindestrich";
  w.version = o["version"] | "";
  if (!validVersion(w.version)) return "version braucht drei Zahlen, z. B. 1.0.0";
  w.name = o["name"] | "";
  if (!printable(w.name, 32)) return "name braucht 1–32 Bytes Text";
  w.subtitle = o["subtitle"] | "";
  if (!printable(w.subtitle, 56, true)) return "subtitle ist zu lang";
  w.theme = o["theme"] | "dark";
  if (w.theme != "dark" && w.theme != "system") return "theme muss \"dark\" oder \"system\" sein";
  w.accentHex = o["accent"] | "";
  w.lightAccentHex = o["lightAccent"] | "";
  for (const String* c : {&w.accentHex, &w.lightAccentHex}) {
    if (c->length() && (c->length() != 7 || (*c)[0] != '#')) return "Farben brauchen das Format #RRGGBB";
  }
  // KumiOS-Erweiterungen
  w.needSpeaker = w.needMic = false;
  for (JsonVariantConst r : o["requires"].as<JsonArrayConst>()) {
    String x = r | "";
    if (x == "speaker") w.needSpeaker = true;
    else if (x == "microphone") w.needMic = true;
    else return "Unbekannte Anforderung in requires: " + x;
  }
  w.iconName = o["icon"] | "";
  w.description = o["description"] | "";
  w.author = o["author"] | "";

  JsonObjectConst d = o["display"];
  if (d.isNull()) return "display fehlt";
  bool ok;
  w.src = sourceFrom(d["source"] | "", ok);
  if (!ok) return "Unbekannte Anzeigequelle (display.source)";
  if (w.schema == 2 && w.src != WSource::Script) return "Code-Widgets brauchen display.source = \"script\"";
  if (w.schema == 1 && w.src == WSource::Script) return "display.source = \"script\" braucht schema 2";
  if (w.schema == 2) {
    String entry = o["entry"] | "main.lua";
    if (entry != "main.lua") return "entry muss main.lua sein";
  }
  w.displayText = d["text"] | "";
  w.initial = o["initial"] | 0L;

  auto parseButtons = [&](JsonArrayConst arr, std::vector<WButton>& out, bool flow) -> String {
    out.clear();
    if (arr.isNull()) return "";
    if (arr.size() > 4) return "höchstens vier Buttons";
    for (JsonObjectConst b : arr) {
      WButton btn;
      btn.label = b["label"] | "";
      if (!printable(btn.label, 24)) return "Button-Beschriftung fehlt oder ist zu lang";
      btn.op = b["op"] | "";
      btn.value = b["value"] | 0L;
      btn.to = b["to"] | -1;
      btn.icon = b["icon"] | "";
      if (flow && btn.to < 0) return "flow-Buttons brauchen \"to\"";
      out.push_back(btn);
    }
    return "";
  };

  String err;
  if (w.src == WSource::Flow) {
    JsonArrayConst steps = d["steps"];
    if (steps.isNull() || steps.size() < 1 || steps.size() > 12) return "flow braucht 1–12 Schritte";
    w.steps.clear();
    for (JsonObjectConst s : steps) {
      WStep st;
      st.text = s["text"] | "";
      if (!printable(st.text, 160)) return "Jeder Schritt braucht text";
      err = parseButtons(s["next"], st.next, true);
      if (err.length()) return err;
      for (auto& b : st.next)
        if (b.to >= (int)steps.size()) return "to verweist auf einen fehlenden Schritt";
      w.steps.push_back(st);
    }
  } else {
    err = parseButtons(o["buttons"], w.buttons, false);
    if (err.length()) return err;
    if (w.schema == 1) {
      for (auto& b : w.buttons) {
        bool okOp = false;
        if (w.src == WSource::Counter) okOp = b.op == "add" || b.op == "set" || b.op == "reset";
        else if (w.src == WSource::Stopwatch) okOp = b.op == "toggle" || b.op == "reset";
        else if (w.src == WSource::Calendar) okOp = b.op == "prevMonth" || b.op == "nextMonth" || b.op == "thisMonth";
        if (!okOp) return "Aktion \"" + b.op + "\" passt nicht zu dieser Anzeige";
      }
    }
  }

  // Einstellungen & Berechtigungen (Schema 2)
  w.settings.clear();
  w.hosts.clear();
  w.wantMic = w.wantSpeaker = false;
  if (w.schema == 2) {
    JsonObjectConst perm = o["permissions"];
    if (!perm.isNull()) {
      w.wantMic = perm["microphone"] | false;
      w.wantSpeaker = perm["speaker"] | false;
      JsonArrayConst hosts = perm["hosts"];
      if (hosts.size() > 8) return "höchstens acht Hosts";
      for (JsonVariantConst h : hosts) {
        String hs = h | "";
        hs.toLowerCase();
        if (!validHost(hs)) return "Ungültiger Hostname: " + hs;
        w.hosts.push_back(hs);
      }
    }
    JsonArrayConst sets = o["settings"];
    if (sets.size() > 12) return "höchstens zwölf Einstellungen";
    for (JsonObjectConst s : sets) {
      WSetting st;
      st.key = s["key"] | "";
      st.label = s["label"] | "";
      st.type = s["type"] | "";
      if (!st.key.length() || st.key.length() > 24) return "Einstellungen brauchen einen Schlüssel (1–24 Zeichen)";
      for (auto& other : w.settings)
        if (other.key == st.key) return "Doppelter Einstellungsschlüssel: " + st.key;
      if (!printable(st.label, 48)) return "Einstellung " + st.key + " braucht label";
      if (st.type != "text" && st.type != "secret" && st.type != "boolean" && st.type != "number" && st.type != "select" &&
          st.type != "date" && st.type != "list")
        return "Unbekannter Einstellungstyp: " + st.type;
      if (st.type == "list") {
        // Liste mit Spalten, z. B. Sender: [["Name", "Adresse"], ...]
        for (JsonVariantConst c : s["columns"].as<JsonArrayConst>()) {
          String cs = c | "";
          if (!printable(cs, 40)) return "Einstellung " + st.key + ": Spaltenname fehlt oder zu lang";
          st.columns.push_back(cs);
        }
        if (st.columns.empty()) st.columns.push_back(st.label);
        if (st.columns.size() > 4) return "Einstellung " + st.key + ": höchstens vier Spalten";
        if (!s["max"].isNull()) st.maxItems = constrain(s["max"].as<int>(), 1, 50);
        st.search = s["search"] | "";
        if (st.search.length() && st.search != "audio") return "Einstellung " + st.key + ": search kennt nur \"audio\"";
        if (st.search == "audio" && st.columns.size() != 2) return "Einstellung " + st.key + ": search braucht zwei Spalten (Name, Adresse)";
        if (!s["default"].isNull()) {
          String d;
          for (JsonVariantConst row : s["default"].as<JsonArrayConst>()) {
            if (d.length()) d += '\n';
            if (row.is<JsonArrayConst>()) {
              size_t i = 0;
              for (JsonVariantConst cell : row.as<JsonArrayConst>()) {
                if (i++) d += '\t';
                d += cell.as<String>();
              }
            } else d += row.as<String>();
          }
          st.def = d;
          st.hasDef = true;
        }
        w.settings.push_back(st);
        continue;
      }
      if (!s["default"].isNull()) {
        if (st.type == "secret") return "secret darf keinen Standardwert haben";
        st.hasDef = true;
        JsonVariantConst dv = s["default"];
        if (dv.is<bool>()) st.def = dv.as<bool>() ? "true" : "false";
        else if (dv.is<const char*>()) st.def = dv.as<const char*>();
        else {
          char b[32];
          snprintf(b, sizeof(b), "%.10g", dv.as<double>());
          st.def = b;
        }
      }
      if (!s["min"].isNull()) st.min = s["min"].as<double>();
      if (!s["max"].isNull()) st.max = s["max"].as<double>();
      for (JsonVariantConst op : s["options"].as<JsonArrayConst>()) st.options.push_back(op | "");
      if (st.type == "select" && st.options.empty()) return "select braucht options";
      w.settings.push_back(st);
    }
  }
  return "";
}

String path(const Widget& w, const char* name) { return w.dir() + "/" + name; }

bool writeFile(const String& p, const String& content) {
  File f = LittleFS.open(p, "w", true);
  if (!f) return false;
  size_t n = f.print(content);
  f.close();
  return n == content.length();
}

void saveConfig(Widget& w) {
  JsonDocument doc;
  doc["enabled"] = w.enabled;
  doc["granted"] = w.granted;
  doc["codeHash"] = w.codeHash;
  JsonObject v = doc["values"].to<JsonObject>();
  for (auto& kv : w.values) v[kv.first] = kv.second;
  String out;
  serializeJson(doc, out);
  writeFile(path(w, "config.json"), out);
}

void saveData(Widget& w) {
  JsonDocument doc;
  for (auto& kv : w.data) doc[kv.first] = kv.second;
  String out;
  serializeJson(doc, out);
  writeFile(path(w, "data.json"), out);
  w.dataDirty = false;
}

void loadConfig(Widget& w) {
  String s = readFile(w, "config.json");
  if (s.length()) {
    JsonDocument doc;
    if (!deserializeJson(doc, s)) {
      w.enabled = doc["enabled"] | false;
      w.granted = doc["granted"] | false;
      uint32_t h = doc["codeHash"] | 0u;
      for (JsonPairConst kv : doc["values"].as<JsonObjectConst>()) w.values[kv.key().c_str()] = kv.value().as<String>();
      if (w.isScript() && h != w.codeHash) {
        // Code wurde außerhalb geändert -> erneut freigeben
        w.granted = false;
        if (w.needsGrant()) w.enabled = false;
      }
    }
  }
  String d = readFile(w, "data.json");
  if (d.length()) {
    JsonDocument doc;
    if (!deserializeJson(doc, d))
      for (JsonPairConst kv : doc.as<JsonObjectConst>()) w.data[kv.key().c_str()] = kv.value().as<String>();
  }
}

void resetSchema1(Widget& w) {
  w.counter = w.initial;
  w.swRunning = false;
  w.swAccum = 0;
  w.calOffset = 0;
  w.step = 0;
}

void startRuntime(Widget& w) {
  resetSchema1(w);
  if (!w.isScript() || !w.enabled || s_safe) return;
  if (w.needsGrant() && !w.granted) return;
  runtime::start(w);
}

Widget* loadWidget(const String& id) {
  Widget* w = new Widget();
  w->id = id;
  String m = readFile(*w, "widget.json");
  String err = parseManifest(m, *w);
  if (err.length() || w->id != id) {
    log_w("Widget %s ungültig: %s", id.c_str(), err.c_str());
    delete w;
    return nullptr;
  }
  if (w->isScript()) {
    String code = readFile(*w, "main.lua");
    w->codeSize = code.length();
    w->codeHash = esp_rom_crc32_le(0, (const uint8_t*)code.c_str(), code.length());
  }
  w->baseButtons = w->buttons;
  loadConfig(*w);
  return w;
}

void sortByOrder() {
  std::vector<String> order;
  String o = g_settings.order;
  int start = 0;
  while (start < (int)o.length()) {
    int c = o.indexOf(',', start);
    if (c < 0) c = o.length();
    order.push_back(o.substring(start, c));
    start = c + 1;
  }
  auto rank = [&](const Widget* w) {
    for (size_t i = 0; i < order.size(); i++)
      if (order[i] == w->id) return (int)i;
    return 1000;
  };
  std::stable_sort(s_widgets.begin(), s_widgets.end(), [&](Widget* a, Widget* b) { return rank(a) < rank(b); });
}

Widget* byToken(uint32_t token) {
  if (!token) return nullptr;
  for (auto* w : s_widgets)
    if (w->token == token && w->L) return w;
  return nullptr;
}
}  // namespace

bool safeMode() { return s_safe; }

String readFile(const Widget& w, const char* name) {
  File f = LittleFS.open(w.dir() + "/" + name, "r");
  if (!f) return "";
  String s = f.readString();
  f.close();
  return s;
}

void begin(bool safe) {
  s_safe = safe;
  httpq::begin();
  if (!LittleFS.exists("/w")) LittleFS.mkdir("/w");
  File root = LittleFS.open("/w");
  if (root) {
    File e = root.openNextFile();
    while (e) {
      if (e.isDirectory()) {
        String id = String(e.name());
        int sl = id.lastIndexOf('/');
        if (sl >= 0) id = id.substring(sl + 1);
        Widget* w = loadWidget(id);
        if (w) s_widgets.push_back(w);
      }
      e = root.openNextFile();
    }
  }
  sortByOrder();
  for (auto* w : s_widgets) startRuntime(*w);
}

const std::vector<Widget*>& all() { return s_widgets; }

bool hardwareOk(const Widget& w) {
  if (w.needSpeaker && !speakerAvailable()) return false;
  if (w.needMic && !audio::ok()) return false;
  return true;
}

std::vector<Widget*> pages() {
  std::vector<Widget*> out;
  for (auto* w : s_widgets)
    if (w->enabled && hardwareOk(*w)) out.push_back(w);
  return out;
}

bool speakerAvailable() {
  if (g_settings.speaker == 1) return true;
  if (g_settings.speaker == 2) return false;
  return audio::speakerState() == 1;
}

Widget* find(const String& id) {
  for (auto* w : s_widgets)
    if (w->id == id) return w;
  return nullptr;
}

String install(const std::map<String, String>& files, String& outId) {
  auto mf = files.find("widget.json");
  if (mf == files.end()) return "widget.json fehlt";
  Widget tmp;
  String err = parseManifest(mf->second, tmp);
  if (err.length()) return err;
  String code;
  if (tmp.isScript()) {
    auto lf = files.find("main.lua");
    if (lf == files.end() || !lf->second.length()) return "main.lua fehlt";
    code = lf->second;
    if (code.length() > MAX_SCRIPT_BYTES) return "main.lua ist größer als 64 KiB";
    String serr;
    if (!runtime::checkSyntax(code, serr)) return "Lua-Fehler: " + serr;
  }
  for (auto& kv : files) {
    if (kv.first != "widget.json" && kv.first != "main.lua" && kv.first != "README.md" && kv.first != "LICENSE.txt")
      return "Unbekannte Datei im Paket: " + kv.first;
    if ((kv.first == "README.md" || kv.first == "LICENSE.txt") && kv.second.length() > 16384)
      return kv.first + " ist zu groß";
  }
  Widget* old = find(tmp.id);
  if (!old && s_widgets.size() >= MAX_WIDGETS) return "Maximal " + String(MAX_WIDGETS) + " Widgets installiert";

  // Dateien schreiben
  String dir = "/w/" + tmp.id;
  if (!LittleFS.exists(dir)) LittleFS.mkdir(dir);
  for (const char* n : {"main.lua", "README.md", "LICENSE.txt"})
    if (!files.count(n) && LittleFS.exists(dir + "/" + n)) LittleFS.remove(dir + "/" + n);
  for (auto& kv : files)
    if (!writeFile(dir + "/" + kv.first, kv.second)) return "Speichern fehlgeschlagen (Flash voll?)";

  Widget* w = loadWidget(tmp.id);
  if (!w) return "Widget konnte nicht geladen werden";
  uint32_t newHash = w->codeHash;
  if (old) {
    // Konfiguration übernehmen, wo sinnvoll
    w->enabled = old->enabled;
    bool samePerms = old->hosts == w->hosts && old->wantMic == w->wantMic && old->wantSpeaker == w->wantSpeaker;
    bool sameCode = old->codeHash == newHash;
    w->granted = old->granted && samePerms && sameCode;
    w->values.clear();
    for (auto& s : w->settings) {
      auto it = old->values.find(s.key);
      if (it == old->values.end()) continue;
      if (s.type == "secret" && !sameCode) continue;  // neue Logik bekommt keine alten Geheimnisse
      w->values[s.key] = it->second;
    }
    w->data = old->data;
    if (w->needsGrant() && !w->granted) w->enabled = false;
    runtime::stop(*old);
    auto it = std::find(s_widgets.begin(), s_widgets.end(), old);
    *it = w;
    delete old;
  } else {
    w->enabled = !w->isScript() || !w->needsGrant();
    w->granted = !w->needsGrant();
    s_widgets.push_back(w);
  }
  w->codeHash = newHash;
  saveConfig(*w);
  startRuntime(*w);
  outId = w->id;
  ui::widgetsChanged();
  return "";
}

String installZip(const uint8_t* data, size_t len, String& outId) {
  if (len < 22) return "Keine ZIP-Datei";
  // Ende des zentralen Verzeichnisses suchen
  long eocd = -1;
  for (long i = (long)len - 22; i >= 0 && i >= (long)len - 22 - 65535; i--) {
    if (data[i] == 0x50 && data[i + 1] == 0x4b && data[i + 2] == 0x05 && data[i + 3] == 0x06) {
      eocd = i;
      break;
    }
  }
  if (eocd < 0) return "Keine gültige ZIP-Datei";
  auto u16 = [&](size_t o) { return (uint32_t)data[o] | ((uint32_t)data[o + 1] << 8); };
  auto u32 = [&](size_t o) { return u16(o) | (u16(o + 2) << 16); };
  uint32_t count = u16(eocd + 10);
  uint32_t cdOff = u32(eocd + 16);
  if (cdOff >= len || count > 64) return "ZIP-Verzeichnis beschädigt";

  struct Entry { String name; uint32_t method, csize, usize, lho; };
  std::vector<Entry> entries;
  size_t p = cdOff;
  for (uint32_t i = 0; i < count; i++) {
    if (p + 46 > len || u32(p) != 0x02014b50) return "ZIP-Verzeichnis beschädigt";
    Entry e;
    uint32_t flags = u16(p + 8);
    e.method = u16(p + 10);
    e.csize = u32(p + 20);
    e.usize = u32(p + 24);
    uint32_t nlen = u16(p + 28), xlen = u16(p + 30), clen = u16(p + 32);
    e.lho = u32(p + 42);
    if (p + 46 + nlen > len) return "ZIP-Verzeichnis beschädigt";
    e.name = String((const char*)data + p + 46, nlen);
    p += 46 + nlen + xlen + clen;
    if (flags & 1) return "Verschlüsselte ZIP-Dateien werden nicht unterstützt";
    if (e.name.endsWith("/") || e.name.startsWith("__MACOSX") || e.name.endsWith(".DS_Store")) continue;
    entries.push_back(e);
  }
  // Gemeinsamen Ordner (z. B. "mein-widget/") entfernen
  String prefix;
  for (auto& e : entries)
    if (e.name.endsWith("widget.json")) prefix = e.name.substring(0, e.name.length() - 11);
  std::map<String, String> files;
  for (auto& e : entries) {
    if (prefix.length() && !e.name.startsWith(prefix)) continue;
    String name = e.name.substring(prefix.length());
    if (name.indexOf('/') >= 0) continue;
    if (e.usize > MAX_SCRIPT_BYTES + 1024) return name + " ist zu groß";
    if (e.lho + 30 > len || u32(e.lho) != 0x04034b50) return "ZIP-Eintrag beschädigt";
    size_t dataOff = e.lho + 30 + u16(e.lho + 26) + u16(e.lho + 28);
    if (dataOff + e.csize > len) return "ZIP-Eintrag abgeschnitten";
    char* out = (char*)heap_caps_malloc(e.usize + 1, MALLOC_CAP_SPIRAM);
    if (!out) return "kein Speicher";
    if (e.method == 0) {
      if (e.csize != e.usize) { free(out); return "ZIP-Größen passen nicht"; }
      memcpy(out, data + dataOff, e.usize);
    } else if (e.method == 8) {
      tinfl_decompressor* d = (tinfl_decompressor*)heap_caps_malloc(sizeof(tinfl_decompressor), MALLOC_CAP_8BIT);
      if (!d) { free(out); return "kein Speicher"; }
      tinfl_init(d);
      size_t inLen = e.csize, outLen = e.usize;
      tinfl_status st = tinfl_decompress(d, data + dataOff, &inLen, (mz_uint8*)out, (mz_uint8*)out, &outLen,
                                         TINFL_FLAG_USING_NON_WRAPPING_OUTPUT_BUF);
      free(d);
      if (st != TINFL_STATUS_DONE || outLen != e.usize) { free(out); return "Entpacken fehlgeschlagen: " + name; }
    } else {
      free(out);
      return "Nicht unterstützte ZIP-Kompression";
    }
    out[e.usize] = 0;
    files[name] = String(out, e.usize);
    free(out);
  }
  return install(files, outId);
}

bool remove(const String& id) {
  Widget* w = find(id);
  if (!w) return false;
  runtime::stop(*w);
  for (const char* n : {"widget.json", "main.lua", "README.md", "LICENSE.txt", "config.json", "data.json"})
    LittleFS.remove(w->dir() + "/" + n);
  LittleFS.rmdir(w->dir());
  s_widgets.erase(std::find(s_widgets.begin(), s_widgets.end(), w));
  delete w;
  ui::widgetsChanged();
  return true;
}

String setEnabled(const String& id, bool enabled, bool grant) {
  Widget* w = find(id);
  if (!w) return "Widget nicht gefunden";
  if (grant) w->granted = true;
  if (enabled && w->isScript() && w->needsGrant() && !w->granted) return "Bitte zuerst die Zugriffe freigeben";
  bool changed = w->enabled != enabled || grant;
  w->enabled = enabled;
  saveConfig(*w);
  if (changed) {
    if (enabled) startRuntime(*w);
    else runtime::stop(*w);
  }
  ui::widgetsChanged();
  return "";
}

String setConfig(const String& id, JsonObjectConst values) {
  Widget* w = find(id);
  if (!w) return "Widget nicht gefunden";
  for (auto& s : w->settings) {
    JsonVariantConst v = values[s.key];
    if (v.isNull()) continue;
    String sv = v.as<String>();
    if (s.type == "secret" && sv == "********") continue;  // unverändert
    if (s.type == "number") {
      double d = sv.toDouble();
      if (d < s.min || d > s.max) return s.label + ": Wert außerhalb " + String(s.min) + "–" + String(s.max);
    } else if (s.type == "select") {
      bool ok = false;
      for (auto& o : s.options)
        if (o == sv) ok = true;
      if (!ok) return s.label + ": ungültige Auswahl";
    } else if (s.type == "boolean") {
      sv = (sv == "true" || sv == "1") ? "true" : "false";
    } else if (s.type == "date") {
      bool ok = sv.length() == 0 || (sv.length() == 10 && sv[4] == '-' && sv[7] == '-');
      for (int i = 0; ok && i < (int)sv.length(); i++)
        if (i != 4 && i != 7 && !isdigit((unsigned char)sv[i])) ok = false;
      if (!ok) return s.label + ": Datum im Format JJJJ-MM-TT";
    } else if (s.type == "list") {
      // als Text ("a\tb\nc\td") oder als Array von Zeilen ([["a","b"],["c","d"]])
      String txt;
      if (v.is<JsonArrayConst>()) {
        for (JsonVariantConst row : v.as<JsonArrayConst>()) {
          if (txt.length()) txt += '\n';
          size_t i = 0;
          if (row.is<JsonArrayConst>())
            for (JsonVariantConst cell : row.as<JsonArrayConst>()) {
              if (i++) txt += '\t';
              txt += cell.as<String>();
            }
          else txt += row.as<String>();
        }
      } else txt = sv;
      txt.replace("\r", "");
      std::vector<std::vector<String>> rows;
      listRows(txt, rows);
      String clean;
      int n = 0;
      for (auto& r : rows) {
        bool empty = true;
        for (auto& c : r) { c.trim(); if (c.length()) empty = false; }
        if (empty) continue;
        if (++n > s.maxItems) return s.label + ": höchstens " + String(s.maxItems) + " Einträge";
        if (clean.length()) clean += '\n';
        for (size_t i = 0; i < s.columns.size(); i++) {
          String c = i < r.size() ? r[i] : String();
          if (!printable(c, 512, true)) return s.label + ": ungültiger oder zu langer Eintrag";
          if (i) clean += '\t';
          clean += c;
        }
      }
      if (clean.length() > 8192) return s.label + ": zu lang";
      sv = clean;
    } else if (sv.length() > 2048) return s.label + ": zu lang (höchstens 2048 Zeichen)";  // z. B. OAuth-Antwort-Adressen
    if (s.type == "secret" && !sv.length()) w->values.erase(s.key);
    else w->values[s.key] = sv;
  }
  saveConfig(*w);
  if (w->L) {
    runtime::call(*w, "on_config");
    w->dirty = true;
  }
  ui::requestRedraw();
  return "";
}

void setOrder(const std::vector<String>& ids) {
  String o;
  for (auto& id : ids) {
    if (o.length()) o += ",";
    o += id;
  }
  g_settings.order = o;
  g_settings.save();
  sortByOrder();
  ui::widgetsChanged();
}

void button(Widget& w, int index) {
  if (w.isScript()) {
    if (w.L) runtime::callInt(w, "on_button", index);
    w.dirty = true;
    return;
  }
  if (w.src == WSource::Flow) {
    if (w.step < 0 || w.step >= (int)w.steps.size()) w.step = 0;
    auto& next = w.steps[w.step].next;
    if (index >= 1 && index <= (int)next.size()) w.step = next[index - 1].to;
    w.dirty = true;
    return;
  }
  if (index < 1 || index > (int)w.buttons.size()) return;
  const WButton& b = w.buttons[index - 1];
  if (b.op == "add") w.counter = constrain(w.counter + b.value, -999999L, 999999L);
  else if (b.op == "set") w.counter = b.value;
  else if (b.op == "reset") {
    if (w.src == WSource::Stopwatch) {
      w.swRunning = false;
      w.swAccum = 0;
    } else w.counter = w.initial;
  } else if (b.op == "toggle") {
    if (w.swRunning) {
      w.swAccum += millis() - w.swStart;
      w.swRunning = false;
    } else {
      w.swStart = millis();
      w.swRunning = true;
    }
  } else if (b.op == "prevMonth") w.calOffset--;
  else if (b.op == "nextMonth") w.calOffset++;
  else if (b.op == "thisMonth") w.calOffset = 0;
  w.dirty = true;
}

void opened(Widget& w) {
  if (w.L) runtime::call(w, "on_open");
}

void closed(Widget& w) {
  if (w.L) runtime::call(w, "on_close");
}

void touch(Widget& w, int x, int y, const char* kind) {
  if (w.L && w.hasTouch) runtime::callTouch(w, x, y, kind);
}

void themeChanged() {
  for (auto* w : s_widgets)
    if (w->L && w->followsSystemTheme()) runtime::callStr(*w, "on_theme", ui::isLight() ? "light" : "dark");
}

void loop() {
  uint32_t now = millis();
  // Lautsprecher-Erkennung abgeschlossen? -> Widget-Liste aktualisieren
  static uint8_t lastSpk = 255;
  uint8_t spk = audio::speakerState();
  if (spk != lastSpk) {
    lastSpk = spk;
    if (spk) diag::log("[Audio] Lautsprecher %s (Ton min %.0f / Pause max %.0f = %.1f)", spk == 1 ? "erkannt" : "nicht erkannt",
                       audio::detectLoud(), audio::detectQuiet(), audio::detectRatio());
    ui::widgetsChanged();
  }
  // Radio/Podcast: Statuswechsel an das besitzende Widget melden
  static uint32_t lastStream = 0;
  uint32_t sc = stream::changes();
  if (sc != lastStream) {
    lastStream = sc;
    static stream::State lastState = stream::Idle;
    static String lastSig;
    stream::Info si = stream::info();
    String sig = si.title + "|" + si.station + "|" + si.error + "|" + si.name;
    Widget* w = si.owner ? byToken(si.owner) : nullptr;
    if (w && (si.state != lastState || sig != lastSig)) {
      if (si.state != lastState) runtime::callStr(*w, "on_stream", stream::stateName(si.state));
      w->dirty = true;
    }
    lastState = si.state;
    lastSig = sig;
  }
  // Asynchrone HTTP-Antworten
  httpq::Result hr;
  while (httpq::poll(hr)) {
    Widget* w = byToken(hr.token);
    if (w && hr.kind == 1) {
      // Podcast-Feed: Folgen ausliefern; ohne on_podcast trotzdem die Folgen-Adressen freigeben
      if (!runtime::callPodcast(*w, hr.body, hr.len, hr.err[0] ? hr.err : nullptr)) w->feedBusy = false;
    } else if (w) {
      if (w->pendingHttp) w->pendingHttp--;
      runtime::callHttp(*w, hr.status, hr.body, hr.len, hr.err[0] ? hr.err : nullptr);
    }
    if (hr.body) free(hr.body);
  }
  // Audio-Ergebnisse
  audio::Result ar;
  while (audio::pollResult(ar)) {
    if (ar.owner == 0xFFFFFFFF && ar.kind == audio::Result::Recorded && ar.pcm) {
      // Diagnose-Aufnahme (Konsole: KUMI MIC)
      int16_t mn = 32767, mx = -32768;
      size_t nz = 0;
      double sum = 0;
      for (size_t i = 0; i < ar.samples; i++) {
        int16_t v = ar.pcm[i];
        if (v < mn) mn = v;
        if (v > mx) mx = v;
        if (v) nz++;
        sum += v;
      }
      diag::log("[Mikro] %u Werte, Pegel %.3f, min %d, max %d, ungleich 0: %u, Mittel %.0f", (unsigned)ar.samples, ar.level, mn, mx,
                (unsigned)nz, ar.samples ? sum / ar.samples : 0);
      heap_caps_free(ar.pcm);
      continue;
    }
    Widget* w = byToken(ar.owner);
    if (w) {
      if (ar.kind == audio::Result::Recorded) runtime::callRecord(*w, ar.pcm, ar.samples, ar.level, ar.err);
      else runtime::callPlay(*w, ar.err);
    }
    if (ar.pcm) heap_caps_free(ar.pcm);
  }
  // Sekündliche Ticks
  for (auto* w : s_widgets) {
    if (w->halted && w->L) {
      runtime::stop(*w);
      w->error = "Angehalten nach wiederholten Fehlern – siehe Protokoll";
      w->dirty = true;
    }
    if (!w->L) continue;
    if (now - w->lastTick >= 1000) {
      w->lastTick = now;
      runtime::call(*w, "on_tick");
    }
  }
  // Widget-Speicher verzögert sichern
  if (now - s_lastSave > 5000) {
    s_lastSave = now;
    for (auto* w : s_widgets)
      if (w->dataDirty) saveData(*w);
  }
}

void toJson(const Widget& w, JsonObject o, bool full) {
  o["id"] = w.id;
  o["name"] = w.name;
  o["version"] = w.version;
  o["schema"] = w.schema;
  o["subtitle"] = w.subtitle;
  o["enabled"] = w.enabled;
  o["granted"] = w.granted;
  o["needsGrant"] = w.needsGrant();
  o["running"] = w.L != nullptr;
  o["icon"] = w.iconName;
  o["accent"] = w.accentHex;
  o["error"] = w.error;
  o["memory"] = (uint32_t)w.mem;
  o["face"] = true;
  o["hidden"] = !hardwareOk(w);
  if (w.needSpeaker) o["requires"] = "speaker";
  if (!full) return;
  o["description"] = w.description;
  o["author"] = w.author;
  o["theme"] = w.theme;
  JsonObject perm = o["permissions"].to<JsonObject>();
  JsonArray hosts = perm["hosts"].to<JsonArray>();
  for (auto& h : w.hosts) hosts.add(h);
  perm["microphone"] = w.wantMic;
  perm["speaker"] = w.wantSpeaker;
  JsonArray sets = o["settings"].to<JsonArray>();
  for (auto& s : w.settings) {
    JsonObject so = sets.add<JsonObject>();
    so["key"] = s.key;
    so["label"] = s.label;
    so["type"] = s.type;
    if (s.hasDef) so["default"] = s.def;
    if (s.min > -1e9) so["min"] = s.min;
    if (s.max < 1e9) so["max"] = s.max;
    if (!s.options.empty()) {
      JsonArray op = so["options"].to<JsonArray>();
      for (auto& x : s.options) op.add(x);
    }
    if (s.type == "list") {
      JsonArray co = so["columns"].to<JsonArray>();
      for (auto& x : s.columns) co.add(x);
      so["maxItems"] = s.maxItems;
      if (s.search.length()) so["search"] = s.search;
    }
    auto it = w.values.find(s.key);
    if (s.type == "secret") so["isSet"] = it != w.values.end() && it->second.length() > 0;
    else if (it != w.values.end()) so["value"] = it->second;
  }
  JsonArray logs = o["log"].to<JsonArray>();
  for (auto& l : w.log) logs.add(l);
}

String listJson() {
  JsonDocument doc;
  JsonArray arr = doc.to<JsonArray>();
  for (auto* w : s_widgets) toJson(*w, arr.add<JsonObject>(), false);
  String out;
  serializeJson(doc, out);
  return out;
}

}  // namespace wm
