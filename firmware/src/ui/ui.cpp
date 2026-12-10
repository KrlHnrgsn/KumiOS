// KumiOS-Oberfläche: Seiten, Gesten, Kontrollzentrum, Einstellungen, Einrichtung.
#include "internal.h"
#include <functional>
#include <math.h>
#include <time.h>
#include <WiFi.h>
#include "../config.h"
#include "../board/display.h"
#include "../board/touch.h"
#include "../board/audio.h"
#include "../kernel/settings.h"
#include "../kernel/net.h"
#include "../kernel/lock.h"
#include "../widgets/manager.h"
#include "../widgets/runtime.h"
#include "../kernel/diag.h"
#include "esp_heap_caps.h"

namespace ui {

Canvas g_cv;

namespace {
// ------------------------------------------------------------------ Zustand
enum class Scr : uint8_t { Pages, Settings, Setup };
enum class Gest : uint8_t { None, Pending, HSwipe, VSwipe, PullDown, CcDrag, Slider, Consumed };

Theme s_theme;
bool s_light = false;
DrawCtx s_draw = {nullptr, {0, 0, 0, 0}, nullptr, false};
volatile bool s_redraw = true;
volatile bool s_pagesChanged = true;
volatile bool s_settingsChanged = false;
volatile bool s_themeDirty = true;
Scr s_scr = Scr::Pages;

std::vector<String> s_pages;  // Widget-IDs, Seite 0 = Gesicht
float s_pagePos = 0;          // aktuelle Position (in Seiten)
int s_pageTarget = 0;
float s_dragPx = 0;

// Geste
struct {
  bool down = false;
  int sx, sy, x, y;
  uint32_t t0;
  Gest mode = Gest::None;
  int slider = 0;       // aktiver Regler
  uint32_t pressedBtn = 0;
  int pressedRow = -1;
  float vy = 0, vx = 0;
  int lastX, lastY;
  uint32_t lastT;
  bool longFired = false;
} g;

// Kontrollzentrum
float s_cc = 0, s_ccTarget = 0;
constexpr int kCcH = 400;

// Toast
String s_toast;
uint32_t s_toastIcon = 0;
uint32_t s_toastUntil = 0;
float s_toastA = 0;

// Dialog
struct Dialog {
  bool open = false;
  String title, text, ok, cancel;
  uint32_t icon = 0;
  bool danger = false;
  std::function<void()> onOk;
} s_dlg;
float s_dlgA = 0;

// Einstellungen
enum View : uint8_t { V_MAIN, V_WIFI, V_DISPLAY, V_SOUND, V_TIME, V_TZ, V_WIDGETS, V_WIDGET, V_FACE, V_ABOUT, V_SYSTEM, V_MOOD };
std::vector<uint8_t> s_stack;
String s_viewWidget;
float s_scroll = 0, s_scrollV = 0, s_scrollMax = 0;
float s_viewAnim = 1;  // Einblend-Animation

uint32_t s_lastInput = 0;
uint32_t s_lastSec = 0;
int s_appliedBl = -1;  // -1 = noch nie gesetzt (255 wäre gültig: 100 %)
uint32_t s_lastFrame = 0;
uint32_t s_renderUs = 0;
volatile bool s_tick = false;
bool s_redrawAll = false;  // erzwingt komplette Neuzeichnung (z. B. nach Overlays)
int s_lastMinute = -1;
// Teil-Rendering des Gesichts (nur Augenbereich zwischen den Sekunden)
float s_eyesY = 196, s_eyesScale = 1;
bool s_fullNext = true;
bool s_setupConnectedShown = false;

// Kacheln unter den Augen (für Antippen)
std::vector<std::pair<Rect, String>> s_faceCards;

// Aktionsblatt (langes Drücken auf einer Widget-Seite)
struct SheetItem {
  String label;
  uint32_t icon;
  bool danger;
  std::function<void()> fn;
};
std::vector<SheetItem> s_sheet;
String s_sheetTitle;
bool s_sheetOpen = false;
float s_sheetA = 0;

// Eingespeiste Gesten (Entwicklung/Tests)
struct InjPt {
  uint32_t t;
  bool down;
  int x, y;
};
std::vector<InjPt> s_inj;
size_t s_injIdx = 0;
uint32_t s_injStart = 0;
touch::Point s_injCur = {false, 0, 0};

// ------------------------------------------------------------------ Design
bool computeLight() {
  if (g_settings.theme == "light") return true;
  if (g_settings.theme == "dark") return false;
  if (!net::timeValid()) return false;
  time_t now = time(nullptr);
  struct tm t;
  localtime_r(&now, &t);
  return t.tm_hour >= 7 && t.tm_hour < 19;
}

void refreshTheme() {
  bool light = computeLight();
  color_t acc = hexColor(g_settings.accent.c_str(), rgb(122, 162, 255));
  bool changed = light != s_light;
  s_light = light;
  s_theme = makeTheme(light, acc);
  if (changed) wm::themeChanged();
  s_redraw = true;
}

bool isNight() {
  if (!g_settings.nightMode || !net::timeValid()) return false;
  time_t now = time(nullptr);
  struct tm t;
  localtime_r(&now, &t);
  int h = t.tm_hour;
  return g_settings.nightFrom > g_settings.nightTo ? (h >= g_settings.nightFrom || h < g_settings.nightTo)
                                                   : (h >= g_settings.nightFrom && h < g_settings.nightTo);
}

void applyBacklight() {
  // Helligkeit in Prozent (wahrgenommen); die Gamma-Kurve wendet setBacklight() an.
  // Nachts nach 30 s ohne Berührung: halbe Helligkeit, aber nie unter 30 % (sonst wirkt das
  // Display aus – vorher blieben durch /4 plus Gamma nur 1–6 % der Leuchtkraft übrig).
  int pct = g_settings.brightness;
  if (isNight() && millis() - s_lastInput > 30000) pct = max(pct / 2, min((int)g_settings.brightness, 30));
  int b = max(pct, 5) * 255 / 100;
  if (b != s_appliedBl) {
    s_appliedBl = b;
    display::setBacklight(b);
    diag::log("[Licht] %d %%%s", pct, isNight() && millis() - s_lastInput > 30000 ? " (Nachtmodus)" : "");
  }
}

// ------------------------------------------------------------------ Seiten
void rebuildPages() {
  String current = (s_pageTarget > 0 && s_pageTarget < (int)s_pages.size()) ? s_pages[s_pageTarget] : String();
  s_pages.clear();
  s_pages.push_back("");  // Gesicht
  for (auto* w : wm::pages()) s_pages.push_back(w->id);
  int idx = 0;
  for (size_t i = 0; i < s_pages.size(); i++)
    if (current.length() && s_pages[i] == current) idx = i;
  s_pageTarget = idx;
  s_pagePos = idx;
  s_redraw = true;
}

// Seitenindex mit Rundlauf: nach dem letzten Widget kommt wieder das Gesicht
int wrapPage(int i) {
  int n = s_pages.size();
  if (n <= 0) return 0;
  return ((i % n) + n) % n;
}

Widget* pageWidget(int i) {
  i = wrapPage(i);
  if (i <= 0 || i >= (int)s_pages.size()) return nullptr;
  return wm::find(s_pages[i]);
}

void normalizePage() {
  int n = s_pages.size();
  if (n > 0 && (s_pageTarget < 0 || s_pageTarget >= n) && s_pagePos == s_pageTarget) {
    s_pageTarget = wrapPage(s_pageTarget);
    s_pagePos = s_pageTarget;
  }
}

void goPage(int i) {
  int n = s_pages.size();
  if (n <= 1) i = 0;
  else i = constrain(i, -1, n);  // -1 / n = über den Rand hinaus (Rundlauf)
  if (wrapPage(i) != wrapPage(s_pageTarget)) {
    Widget* old = pageWidget(s_pageTarget);
    if (old) wm::closed(*old);
    Widget* w = pageWidget(i);
    if (w) wm::opened(*w);
  }
  s_pageTarget = i;
  if (g_settings.reduceMotion) {
    s_pagePos = i;
    normalizePage();
  }
}

// Widgets unter den Augen
std::vector<Widget*> faceWidgets() {
  std::vector<Widget*> out;
  String o = g_settings.faceWidgets;
  int start = 0;
  while (start < (int)o.length() && out.size() < 2) {
    int c = o.indexOf(',', start);
    if (c < 0) c = o.length();
    Widget* w = wm::find(o.substring(start, c));
    if (w && wview::canShowOnFace(*w)) out.push_back(w);
    start = c + 1;
  }
  return out;
}

bool isOnFace(const String& id) {
  String o = "," + g_settings.faceWidgets + ",";
  return o.indexOf("," + id + ",") >= 0;
}

void toggleFaceWidget(const String& id) {
  std::vector<String> ids;
  String o = g_settings.faceWidgets;
  int start = 0;
  while (start < (int)o.length()) {
    int c = o.indexOf(',', start);
    if (c < 0) c = o.length();
    String x = o.substring(start, c);
    if (x.length() && x != id) ids.push_back(x);
    start = c + 1;
  }
  if (!isOnFace(id)) {
    ids.push_back(id);
    while (ids.size() > 2) ids.erase(ids.begin());  // höchstens zwei Kacheln
  }
  String n;
  for (auto& x : ids) n += (n.length() ? "," : "") + x;
  g_settings.faceWidgets = n;
  g_settings.save();
}

// ------------------------------------------------------------------ Dialoge & Toasts
void showDialog(const String& title, const String& text, const String& ok, const String& cancel, uint32_t icon,
                bool danger, std::function<void()> onOk) {
  s_dlg.open = true;
  s_dlg.title = title;
  s_dlg.text = text;
  s_dlg.ok = ok;
  s_dlg.cancel = cancel;
  s_dlg.icon = icon;
  s_dlg.danger = danger;
  s_dlg.onOk = onOk;
}

void grantDialog(Widget* w) {
  String t = "„" + w->name + "“ möchte Folgendes nutzen:\n";
  for (auto& h : w->hosts) t += "• Internet: " + h + "\n";
  if (w->wantMic) t += "• Mikrofon\n";
  if (w->wantSpeaker) t += "• Lautsprecher\n";
  String id = w->id;
  showDialog("Zugriff erlauben?", t, "Erlauben", "Abbrechen", ICON_LOCK, false, [id]() {
    String err = wm::setEnabled(id, true, true);
    toast(err.length() ? err : String("Freigegeben"), err.length() ? ICON_ERROR : ICON_CHECK_CIRCLE);
  });
}

void openWidgetSheet(Widget* w) {
  String id = w->id;
  s_sheet.clear();
  s_sheetTitle = w->name;
  s_sheet.push_back({"Ausblenden", ICON_VISIBILITY, false, [id]() {
                       wm::setEnabled(id, false, false);
                       toast("Ausgeblendet – in Einstellungen › Widgets wieder einschalten", ICON_VISIBILITY);
                     }});
  if (w->faceCapable())
    s_sheet.push_back({isOnFace(id) ? "Von den Augen entfernen" : "Unter den Augen zeigen", ICON_MOOD, false, [id]() {
                         toggleFaceWidget(id);
                         toast(isOnFace(id) ? "Wird unter den Augen angezeigt" : "Entfernt", ICON_MOOD);
                       }});
  s_sheet.push_back({"Einstellungen", ICON_TUNE, false, [id]() {
                       s_viewWidget = id;
                       s_stack.clear();
                       s_stack.push_back(V_MAIN);
                       s_stack.push_back(V_WIDGETS);
                       s_stack.push_back(V_WIDGET);
                       s_scroll = 0;
                       s_scr = Scr::Settings;
                     }});
  s_sheet.push_back({"Löschen", ICON_DELETE, true, [id]() {
                       Widget* ww = wm::find(id);
                       String name = ww ? ww->name : id;
                       showDialog("„" + name + "“ löschen?", "Das Widget und seine gespeicherten Daten werden entfernt.",
                                  "Löschen", "Abbrechen", ICON_DELETE, true, [id]() {
                                    wm::remove(id);
                                    toast("Gelöscht", ICON_DELETE);
                                  });
                     }});
  s_sheet.push_back({"Kontrollzentrum", ICON_TUNE, false, []() { s_ccTarget = 1; }});
  s_sheetOpen = true;
}

const int kSheetItemH = 56;
Rect sheetRect() {
  int h = 64 + (int)s_sheet.size() * kSheetItemH + 18;
  float y = LCD_H - h * easeOut(s_sheetA) + 0.5f;
  return {8, (int)y, LCD_W - 16, h};
}
Rect sheetItem(int i) {
  Rect r = sheetRect();
  return {r.x + 8, r.y + 56 + i * kSheetItemH, r.w - 16, kSheetItemH};
}

Rect dlgRect() {
  int h = 168 + Canvas().textBox(0, 0, 240, s_dlg.text.c_str(), font_body, 0, CENTER, 4, 8, false);
  return {20, (LCD_H - h) / 2, LCD_W - 40, h};
}
Rect dlgBtn(int i) {  // 0 = Abbrechen, 1 = OK
  Rect r = dlgRect();
  bool two = s_dlg.cancel.length() > 0;
  int bw = two ? (r.w - 40 - 10) / 2 : r.w - 40;
  int x = r.x + 20 + (two && i == 1 ? bw + 10 : 0);
  return {x, r.y + r.h - 70, bw, 50};
}

// ------------------------------------------------------------------ Einstellungen: Zeilen
enum RowT : uint8_t { R_FACEGRID, R_SECTION, R_NAV, R_TOGGLE, R_SLIDER, R_VALUE, R_ACTION, R_DANGER, R_SWATCH, R_SEGMENT, R_QR, R_NOTE };
struct Row {
  RowT t;
  int id;
  uint32_t icon;
  String label, value;
  bool on;
  float f;
  int sel;
  std::vector<String> opts;
};
std::vector<Row> s_rows;
std::vector<Rect> s_rowRects;

enum RowId {
  ID_NONE, ID_WIFI, ID_DISPLAY, ID_SOUND, ID_TIME, ID_WIDGETS, ID_FACE, ID_ABOUT, ID_SYSTEM,
  ID_BRIGHT, ID_THEME, ID_ACCENT, ID_NIGHT, ID_VOLUME, ID_SOUNDS, ID_TESTTONE, ID_24H, ID_SECS, ID_TZ,
  ID_RETURN, ID_WIFI_SETUP, ID_RESTART, ID_FACTORY, ID_WIDGET_BASE = 1000, ID_TZ_BASE = 2000, ID_MOOD_BASE = 3000,
  ID_W_ENABLE = 4000, ID_W_GRANT, ID_W_RESTART, ID_W_REMOVE, ID_W_OPEN, ID_W_FACE,
  ID_MOTION = 4900, ID_SPKMODE, ID_SPKCHECK,
  ID_FACEGRID = 5000, ID_FACEAUTO, ID_FACEMOOD, ID_FACECLOCK, ID_FACESET_BASE = 5100, ID_FACEW_BASE = 5200
};

const char* kAccents[] = {"#7AA2FF", "#99DECA", "#F7C78B", "#F6AD90", "#C7B6FA", "#E1FA86", "#8ABDF6", "#FF8FB1"};
struct Tz { const char* name; const char* posix; };
const Tz kTz[] = {
    {"Europe/Berlin", "CET-1CEST,M3.5.0,M10.5.0/3"}, {"Europe/Vienna", "CET-1CEST,M3.5.0,M10.5.0/3"},
    {"Europe/Zurich", "CET-1CEST,M3.5.0,M10.5.0/3"}, {"Europe/London", "GMT0BST,M3.5.0/1,M10.5.0"},
    {"Europe/Lisbon", "WET0WEST,M3.5.0/1,M10.5.0"},  {"Europe/Helsinki", "EET-2EEST,M3.5.0/3,M10.5.0/4"},
    {"Europe/Istanbul", "<+03>-3"},                  {"Asia/Dubai", "<+04>-4"},
    {"Asia/Kolkata", "IST-5:30"},                    {"Asia/Bangkok", "<+07>-7"},
    {"Asia/Shanghai", "CST-8"},                      {"Asia/Tokyo", "JST-9"},
    {"Australia/Sydney", "AEST-10AEDT,M10.1.0,M4.1.0/3"}, {"Pacific/Auckland", "NZST-12NZDT,M9.5.0,M4.1.0/3"},
    {"America/New_York", "EST5EDT,M3.2.0,M11.1.0"}, {"America/Chicago", "CST6CDT,M3.2.0,M11.1.0"},
    {"America/Denver", "MST7MDT,M3.2.0,M11.1.0"},   {"America/Los_Angeles", "PST8PDT,M3.2.0,M11.1.0"},
    {"America/Sao_Paulo", "<-03>3"},                {"UTC", "UTC0"}};
const char* kMoods[] = {"auto", "neugierig", "froh", "fokussiert", "schlaefrig", "erstaunt", "skeptisch", "verspielt"};
const char* kMoodLabels[] = {"Automatik", "Neugierig", "Froh", "Fokussiert", "Schläfrig", "Erstaunt", "Skeptisch", "Verspielt"};

void addRow(RowT t, int id, uint32_t icon, const String& label, const String& value = "", bool on = false,
            float f = 0) {
  Row r;
  r.t = t;
  r.id = id;
  r.icon = icon;
  r.label = label;
  r.value = value;
  r.on = on;
  r.f = f;
  r.sel = 0;
  s_rows.push_back(r);
}

String viewTitle(uint8_t v) {
  switch (v) {
    case V_MAIN: return "Einstellungen";
    case V_WIFI: return "WLAN";
    case V_DISPLAY: return "Anzeige";
    case V_SOUND: return "Ton";
    case V_TIME: return "Datum & Uhrzeit";
    case V_TZ: return "Zeitzone";
    case V_WIDGETS: return "Widgets";
    case V_WIDGET: {
      Widget* w = wm::find(s_viewWidget);
      return w ? w->name : String("Widget");
    }
    case V_FACE: return "Gesicht";
    case V_MOOD: return "Stimmung";
    case V_ABOUT: return "Über KumiOS";
    case V_SYSTEM: return "System";
  }
  return "";
}

String webUrl() {
  if (net::connected()) return "http://" + net::hostname() + ".local";
  return "http://" + net::apIp();
}

void buildRows() {
  s_rows.clear();
  uint8_t v = s_stack.empty() ? V_MAIN : s_stack.back();
  char b[64];
  switch (v) {
    case V_MAIN: {
      addRow(R_NAV, ID_WIFI, ICON_WIFI, "WLAN", net::connected() ? net::ssid() : String("Nicht verbunden"));
      addRow(R_NAV, ID_DISPLAY, ICON_LIGHT_MODE, "Anzeige");
      addRow(R_NAV, ID_SOUND, ICON_VOLUME_UP, "Ton");
      addRow(R_NAV, ID_TIME, ICON_SCHEDULE, "Datum & Uhrzeit");
      addRow(R_SECTION, 0, 0, "Persönlich");
      addRow(R_NAV, ID_FACE, ICON_MOOD, "Gesicht", face::styleLabel(face::styleIndex(g_settings.faceStyle)));
      snprintf(b, sizeof(b), "%d aktiv", (int)wm::pages().size());
      addRow(R_NAV, ID_WIDGETS, ICON_WIDGETS, "Widgets", b);
      addRow(R_SECTION, 0, 0, "Gerät");
      addRow(R_NAV, ID_ABOUT, ICON_INFO, "Über KumiOS", KUMIOS_VERSION);
      addRow(R_NAV, ID_SYSTEM, ICON_TUNE, "System");
      break;
    }
    case V_WIFI: {
      if (net::connected()) {
        addRow(R_VALUE, 0, ICON_WIFI, "Netzwerk", net::ssid());
        int q = constrain(2 * (net::rssi() + 100), 0, 100);
        addRow(R_VALUE, 0, ICON_BOLT, "Signal", String(q) + " %");
        addRow(R_VALUE, 0, ICON_ROUTER, "IP-Adresse", net::ip());
        addRow(R_VALUE, 0, ICON_LANGUAGE, "Adresse", net::hostname() + ".local");
        addRow(R_SECTION, 0, 0, "Geräteseite im Browser");
        Row q2;
        q2.t = R_QR;
        q2.id = 0;
        q2.icon = 0;
        q2.label = webUrl();
        q2.value = "http://" + net::ip();
        s_rows.push_back(q2);
      } else {
        addRow(R_VALUE, 0, ICON_WIFI_OFF, "Status", g_settings.wifiSsid.length() ? "Verbinde …" : "Nicht eingerichtet");
      }
      addRow(R_SECTION, 0, 0, "");
      addRow(R_ACTION, ID_WIFI_SETUP, ICON_SYNC, net::connected() ? "Anderes WLAN einrichten" : "WLAN einrichten");
      break;
    }
    case V_DISPLAY: {
      addRow(R_SLIDER, ID_BRIGHT, ICON_LIGHT_MODE, "Helligkeit", "", false, g_settings.brightness / 100.0f);
      Row seg;
      seg.t = R_SEGMENT;
      seg.id = ID_THEME;
      seg.icon = 0;
      seg.label = "Design";
      seg.opts = {"Dunkel", "Hell", "Auto"};
      seg.sel = g_settings.theme == "light" ? 1 : (g_settings.theme == "auto" ? 2 : 0);
      addRow(R_SECTION, 0, 0, "Design");
      s_rows.push_back(seg);
      addRow(R_SECTION, 0, 0, "Akzent- und Augenfarbe");
      addRow(R_SWATCH, ID_ACCENT, 0, "Akzent");
      addRow(R_SECTION, 0, 0, "");
      addRow(R_TOGGLE, ID_MOTION, ICON_SELF_IMPROVEMENT, "Bewegung reduzieren", "", g_settings.reduceMotion);
      addRow(R_NOTE, 0, 0, "Keine Animationen: Seiten wechseln sofort, das Gesicht blinzelt und schaut nicht umher.");
      addRow(R_SECTION, 0, 0, "");
      addRow(R_TOGGLE, ID_NIGHT, ICON_BEDTIME, "Nachtmodus", "", g_settings.nightMode);
      snprintf(b, sizeof(b), "Von %d bis %d Uhr wird das Display gedimmt und das Gesicht wird schläfrig.",
               g_settings.nightFrom, g_settings.nightTo);
      addRow(R_NOTE, 0, 0, b);
      Row ret;
      ret.t = R_SEGMENT;
      ret.id = ID_RETURN;
      ret.icon = 0;
      ret.label = "Zurück zum Gesicht";
      ret.opts = {"1 min", "5 min", "15 min", "Nie"};
      ret.sel = g_settings.returnMinutes == 1 ? 0 : (g_settings.returnMinutes == 5 ? 1 : (g_settings.returnMinutes == 15 ? 2 : 3));
      addRow(R_SECTION, 0, 0, "Zurück zum Gesicht nach");
      s_rows.push_back(ret);
      break;
    }
    case V_SOUND: {
      addRow(R_SLIDER, ID_VOLUME, ICON_VOLUME_UP, "Lautstärke", "", false, g_settings.volume / 100.0f);
      addRow(R_SECTION, 0, 0, "");
      addRow(R_TOGGLE, ID_SOUNDS, ICON_NOTIFICATIONS, "Systemtöne", "", g_settings.sounds);
      addRow(R_ACTION, ID_TESTTONE, ICON_MUSIC_NOTE, "Testton abspielen");
      addRow(R_SECTION, 0, 0, "Lautsprecher");
      {
        uint8_t st = audio::speakerState();
        const char* v = g_settings.speaker == 1 ? "vorhanden (fest)" : g_settings.speaker == 2 ? "keiner (fest)"
                        : st == 1 ? "erkannt" : st == 2 ? "nicht erkannt" : "wird geprüft …";
        addRow(R_VALUE, 0, ICON_VOLUME_UP, "Status", v);
        Row seg;
        seg.t = R_SEGMENT;
        seg.id = ID_SPKMODE;
        seg.icon = 0;
        seg.opts = {"Automatisch", "Vorhanden", "Keiner"};
        seg.sel = constrain(g_settings.speaker, 0, 2);
        s_rows.push_back(seg);
        addRow(R_ACTION, ID_SPKCHECK, ICON_SYNC, "Erneut prüfen");
        addRow(R_NOTE, 0, 0, "KumiOS spielt beim Start kurz einen leisen Ton und hört mit dem Mikrofon mit. Widgets, die einen Lautsprecher brauchen, erscheinen nur, wenn einer gefunden wurde.");
      }
      if (!audio::ok()) addRow(R_NOTE, 0, 0, "Audio-Codec nicht gefunden.");
      break;
    }
    case V_TIME: {
      addRow(R_NAV, ID_TZ, ICON_PUBLIC, "Zeitzone", g_settings.tzName);
      addRow(R_TOGGLE, ID_24H, ICON_SCHEDULE, "24-Stunden-Format", "", g_settings.clock24);
      addRow(R_TOGGLE, ID_SECS, ICON_TIMER, "Sekunden anzeigen", "", g_settings.showSeconds);
      addRow(R_NOTE, 0, 0, net::timeValid() ? "Die Uhrzeit wird automatisch über das Internet gestellt."
                                             : "Die Uhrzeit wird gestellt, sobald WLAN verbunden ist.");
      break;
    }
    case V_TZ: {
      int n = sizeof(kTz) / sizeof(kTz[0]);
      for (int i = 0; i < n; i++)
        addRow(R_ACTION, ID_TZ_BASE + i, g_settings.tzName == kTz[i].name ? ICON_CHECK : 0, kTz[i].name);
      break;
    }
    case V_FACE: {
      addRow(R_FACEGRID, ID_FACEGRID, 0, "Stil");
      addRow(R_SECTION, 0, 0, "Automatisch wechseln");
      Row seg;
      seg.t = R_SEGMENT;
      seg.id = ID_FACEAUTO;
      seg.icon = 0;
      seg.opts = {"Aus", "10 Min", "Stündl.", "Täglich"};
      seg.sel = constrain(g_settings.faceAuto, 0, 3);
      s_rows.push_back(seg);
      if (g_settings.faceAuto) {
        addRow(R_SECTION, 0, 0, "Diese Stile wechseln sich ab");
        for (int i = 0; i < face::styleCount(); i++)
          addRow(R_TOGGLE, ID_FACESET_BASE + i, 0, face::styleLabel(i), "", (g_settings.faceSet >> i) & 1);
      }
      addRow(R_SECTION, 0, 0, "Ausdruck");
      String ml = kMoodLabels[0];
      for (int i = 0; i < 8; i++)
        if (g_settings.faceMood == kMoods[i]) ml = kMoodLabels[i];
      addRow(R_NAV, ID_FACEMOOD, ICON_MOOD, "Stimmung", ml);
      addRow(R_SECTION, 0, 0, "Unter den Augen");
      addRow(R_TOGGLE, ID_FACECLOCK, ICON_SCHEDULE, "Uhrzeit & Datum", "", g_settings.faceClock);
      {
        auto& ws = wm::all();
        int n = 0;
        for (size_t i = 0; i < ws.size(); i++) {
          Widget* w = ws[i];
          if (!wview::canShowOnFace(*w)) continue;
          uint32_t ic = iconByName(w->iconName.c_str());
          addRow(R_TOGGLE, ID_FACEW_BASE + i, ic ? ic : ICON_WIDGETS, w->name, "", isOnFace(w->id));
          n++;
        }
        addRow(R_NOTE, 0, 0, n ? "Bis zu zwei Widgets erscheinen als Kacheln unter den Augen. Antippen öffnet das Widget."
                               : "Aktiviere zuerst ein Widget, dann kannst du es hier unter den Augen anzeigen.");
      }
      break;
    }
    case V_MOOD: {
      for (int i = 0; i < 8; i++)
        addRow(R_ACTION, ID_MOOD_BASE + i, g_settings.faceMood == kMoods[i] ? ICON_CHECK : 0, kMoodLabels[i]);
      addRow(R_NOTE, 0, 0, "Automatik: tagsüber neugierig, nachts schläfrig. Widgets können kurzzeitig eine Stimmung anfordern.");
      break;
    }
    case V_WIDGETS: {
      auto& ws = wm::all();
      if (ws.empty()) {
        addRow(R_NOTE, 0, 0, "Noch keine Widgets installiert. Öffne " + webUrl() +
                                 " im Browser, um Widgets zu installieren oder selbst zu schreiben.");
      }
      for (size_t i = 0; i < ws.size(); i++) {
        Widget* w = ws[i];
        String st = w->enabled ? (w->error.length() ? "Fehler" : "Aktiv") : (w->needsGrant() && !w->granted ? "Freigabe nötig" : "Aus");
        uint32_t ic = iconByName(w->iconName.c_str());
        addRow(R_NAV, ID_WIDGET_BASE + i, ic ? ic : ICON_WIDGETS, w->name, st);
      }
      addRow(R_NOTE, 0, 0, "Neue Widgets installierst und schreibst du im Browser: " + webUrl());
      break;
    }
    case V_WIDGET: {
      Widget* w = wm::find(s_viewWidget);
      if (!w) break;
      addRow(R_TOGGLE, ID_W_ENABLE, ICON_CHECK_CIRCLE, "Aktiv", "", w->enabled);
      if (w->enabled) addRow(R_ACTION, ID_W_OPEN, ICON_VISIBILITY, "Anzeigen");
      if (wview::canShowOnFace(*w)) addRow(R_TOGGLE, ID_W_FACE, ICON_MOOD, "Unter den Augen zeigen", "", isOnFace(w->id));
      if (w->needsGrant()) {
        addRow(R_SECTION, 0, 0, "Zugriffe");
        for (auto& h : w->hosts) addRow(R_VALUE, 0, ICON_PUBLIC, h, w->granted ? "erlaubt" : "");
        if (w->wantMic) addRow(R_VALUE, 0, ICON_MIC, "Mikrofon", w->granted ? "erlaubt" : "");
        if (w->wantSpeaker) addRow(R_VALUE, 0, ICON_VOLUME_UP, "Lautsprecher", w->granted ? "erlaubt" : "");
        if (!w->granted) addRow(R_ACTION, ID_W_GRANT, ICON_LOCK, "Zugriffe erlauben");
      }
      addRow(R_SECTION, 0, 0, "Info");
      addRow(R_VALUE, 0, ICON_INFO, "Version", w->version);
      addRow(R_VALUE, 0, ICON_CODE, "Typ", w->isScript() ? "Lua-Programm" : "JSON-Seite");
      if (w->isScript()) {
        snprintf(b, sizeof(b), "%u KB", (unsigned)(w->mem / 1024));
        addRow(R_VALUE, 0, ICON_MEMORY, "Speicher", b);
      }
      if (w->error.length()) addRow(R_NOTE, 0, 0, "Fehler: " + w->error);
      addRow(R_SECTION, 0, 0, "");
      if (w->isScript()) addRow(R_ACTION, ID_W_RESTART, ICON_RESTART_ALT, "Neu starten");
      addRow(R_DANGER, ID_W_REMOVE, ICON_DELETE, "Entfernen");
      if (w->settings.size()) addRow(R_NOTE, 0, 0, "Einstellungen und Zugangsdaten dieses Widgets änderst du im Browser.");
      break;
    }
    case V_ABOUT: {
      addRow(R_VALUE, 0, ICON_INFO, "Version", KUMIOS_VERSION);
      addRow(R_VALUE, 0, ICON_PERSON, "Gerätename", g_settings.deviceName);
      uint32_t up = millis() / 1000;
      snprintf(b, sizeof(b), "%lu h %02lu min", (unsigned long)(up / 3600), (unsigned long)(up / 60 % 60));
      addRow(R_VALUE, 0, ICON_TIMER, "Laufzeit", b);
      snprintf(b, sizeof(b), "%u KB frei", (unsigned)(ESP.getFreeHeap() / 1024));
      addRow(R_VALUE, 0, ICON_MEMORY, "Arbeitsspeicher", b);
      snprintf(b, sizeof(b), "%u KB frei", (unsigned)(ESP.getFreePsram() / 1024));
      addRow(R_VALUE, 0, ICON_MEMORY, "PSRAM", b);
      addRow(R_VALUE, 0, ICON_TOUCH_APP, "Touch", touch::ok() ? "OK" : "nicht gefunden");
      addRow(R_VALUE, 0, ICON_VOLUME_UP, "Audio", audio::ok() ? "OK" : "nicht gefunden");
      addRow(R_NOTE, 0, 0, "KumiOS – ein eigenes Betriebssystem für die Kumiki-Hardware (ESP32-S3, 3,5\" Touch). Lua 5.4 · Inter · Material Symbols.");
      break;
    }
    case V_SYSTEM: {
      addRow(R_ACTION, ID_RESTART, ICON_RESTART_ALT, "Neu starten");
      addRow(R_DANGER, ID_FACTORY, ICON_DELETE, "Auf Werkseinstellungen zurücksetzen");
      addRow(R_NOTE, 0, 0, "Firmware-Updates spielst du über die Geräteseite im Browser oder per USB mit ./kumi flash ein.");
      break;
    }
  }
}

int rowHeight(const Row& r) {
  switch (r.t) {
    case R_FACEGRID: return 3 * 112 + 12;
    case R_SECTION: return r.label.length() ? 40 : 18;
    case R_SLIDER: return 76;
    case R_SWATCH: return 72;
    case R_SEGMENT: return 60;
    case R_QR: return 250;
    case R_NOTE: return 16 + Canvas().textBox(0, 0, LCD_W - 56, r.label.c_str(), font_cap, 0, LEFT, 3, 0, false);
    default: return 56;
  }
}

bool grouped(const Row& r) { return r.t != R_SECTION && r.t != R_NOTE && r.t != R_FACEGRID; }

Rect faceTile(const Rect& area, int i) {
  int w = (area.w - 12) / 2;
  return {area.x + (i % 2) * (w + 12), area.y + 6 + (i / 2) * 112, w, 102};
}

void drawSettings(const Theme& th) {
  buildRows();
  Canvas& cv = g_cv;
  cv.fill(th.bg);
  const int top = 72;
  int y = top + 44 - (int)s_scroll;
  // Großer Titel
  String title = viewTitle(s_stack.empty() ? V_MAIN : s_stack.back());
  cv.text(20, y, title.c_str(), font_h1, th.text);
  y += 22;
  s_rowRects.assign(s_rows.size(), {0, 0, 0, 0});
  const int gx = 16, gw = LCD_W - 32;
  size_t i = 0;
  while (i < s_rows.size()) {
    const Row& r = s_rows[i];
    if (!grouped(r)) {
      int h = rowHeight(r);
      if (r.t == R_SECTION && r.label.length()) cv.text(gx + 6, y + 30, r.label.c_str(), font_cap, th.muted);
      if (r.t == R_NOTE) cv.textBox(gx + 6, y + 6, gw - 12, r.label.c_str(), font_cap, th.muted, LEFT, 3);
      if (r.t == R_FACEGRID) {
        Rect area = {gx, y, gw, h};
        s_rowRects[i] = area;
        int cur = face::styleIndex(g_settings.faceStyle);
        for (int k = 0; k < face::styleCount(); k++) {
          Rect t = faceTile(area, k);
          if (t.y + t.h < 0 || t.y > LCD_H) continue;
          bool sel = k == cur;
          cv.fillRoundRect(t.x, t.y, t.w, t.h, 18, th.surface);
          if (sel) cv.strokeRoundRect(t.x, t.y, t.w, t.h, 18, 3, th.accent);
          Rect clip = cv.clip();
          cv.setClip(t.x + 3, t.y + 3, t.w - 6, t.h - 26);
          Theme mini = th;
          mini.bg = th.surface;
          face::drawPreview(cv, mini, k, t.x + t.w / 2, t.y + 35, 0.33f);
          cv.setClip(clip.x, clip.y, clip.w, clip.h);
          cv.text(t.x + t.w / 2, t.y + t.h - 12, face::styleLabel(k), font_cap, sel ? th.accent : th.text, CENTER);
        }
      }
      y += h;
      i++;
      continue;
    }
    // Gruppe bestimmen
    size_t j = i;
    int gh = 0;
    while (j < s_rows.size() && grouped(s_rows[j])) gh += rowHeight(s_rows[j++]);
    if (y + gh > 0 && y < LCD_H) cv.fillRoundRect(gx, y, gw, gh, 18, th.surface);
    for (size_t k = i; k < j; k++) {
      const Row& rr = s_rows[k];
      int h = rowHeight(rr);
      Rect rect = {gx, y, gw, h};
      s_rowRects[k] = rect;
      if (y + h > 0 && y < LCD_H) {
        bool pressed = g.pressedRow == (int)k && g.mode == Gest::Pending;
        if (pressed && (rr.t == R_NAV || rr.t == R_ACTION || rr.t == R_DANGER || rr.t == R_TOGGLE)) {
          bool first = k == i, last = k == j - 1;
          cv.fillRoundRect(gx, y, gw, h, (first || last) ? 18 : 0, th.surface2);
          if (!first && last) cv.fillRect(gx, y, gw, 18, th.surface2);
          if (first && !last) cv.fillRect(gx, y + h - 18, gw, 18, th.surface2);
        }
        if (k > i) cv.fillRect(gx + (rr.icon ? 52 : 16), y, gw - (rr.icon ? 52 : 16), 1, th.border);
        int tx = gx + 16;
        int mid = y + h / 2;
        color_t lc = rr.t == R_DANGER ? th.bad : th.text;
        if (rr.icon && rr.t != R_SLIDER) {
          cv.icon(rr.icon, gx + 28, mid, icons_24, rr.t == R_DANGER ? th.bad : th.accent);
          tx = gx + 52;
        }
        switch (rr.t) {
          case R_NAV: {
            int lw = min(Canvas::textWidth(rr.label.c_str(), font_body), 170);
            cv.textFit(tx, mid + 6, lw, rr.label.c_str(), font_body, lc);
            cv.textFit(gx + gw - 34, mid + 6, gx + gw - 34 - (tx + lw + 14), rr.value.c_str(), font_body, th.muted, RIGHT);
            cv.icon(ICON_CHEVRON_RIGHT, gx + gw - 18, mid, icons_24, th.faint);
            break;
          }
          case R_VALUE: {
            int lw = min(Canvas::textWidth(rr.label.c_str(), font_body), 160);
            cv.textFit(tx, mid + 6, lw, rr.label.c_str(), font_body, lc);
            cv.textFit(gx + gw - 16, mid + 6, gx + gw - 16 - (tx + lw + 14), rr.value.c_str(), font_body, th.muted, RIGHT);
            break;
          }
          case R_TOGGLE:
            cv.textFit(tx, mid + 6, gw - (tx - gx) - 80, rr.label.c_str(), font_body, lc);
            drawToggle(cv, gx + gw - 66, mid - 15, rr.on, th);
            break;
          case R_ACTION:
          case R_DANGER:
            cv.textFit(tx, mid + 6, gw - (tx - gx) - 20, rr.label.c_str(), font_body,
                       rr.t == R_DANGER ? th.bad : (rr.icon == ICON_CHECK || rr.id >= ID_TZ_BASE ? th.text : th.accent));
            break;
          case R_SLIDER:
            drawSlider(cv, {gx + 14, y + 12, gw - 28, 52}, rr.f, rr.icon, th);
            break;
          case R_SWATCH: {
            int n = sizeof(kAccents) / sizeof(kAccents[0]);
            int step = (gw - 24) / n;
            for (int s = 0; s < n; s++) {
              color_t c = hexColor(kAccents[s], 0);
              int cx = gx + 12 + step * s + step / 2;
              bool sel = g_settings.accent.equalsIgnoreCase(kAccents[s]);
              if (sel) cv.strokeCircle(cx, mid, 15, 2.5f, th.text);
              cv.fillCircle(cx, mid, sel ? 11 : 13, c);
            }
            break;
          }
          case R_SEGMENT: {
            int n = rr.opts.size();
            Rect sr = {gx + 10, y + 10, gw - 20, h - 20};
            cv.fillRoundRect(sr.x, sr.y, sr.w, sr.h, sr.h / 2.0f, th.surface2);
            int sw = sr.w / n;
            cv.fillRoundRect(sr.x + 3 + sw * rr.sel, sr.y + 3, sw - 6, sr.h - 6, (sr.h - 6) / 2.0f, th.accent);
            for (int s = 0; s < n; s++)
              cv.text(sr.x + sw * s + sw / 2, sr.y + sr.h / 2 + 5, rr.opts[s].c_str(), font_bodyb,
                      s == rr.sel ? th.onAccent : th.text, CENTER);
            break;
          }
          case R_QR:
            drawQr(cv, rr.value.c_str(), gx + gw / 2, y + 112, 180, rgb(0, 0, 0), rgb(255, 255, 255));
            cv.text(gx + gw / 2, y + 232, rr.label.c_str(), font_bodyb, th.accent, CENTER);
            break;
          default: break;
        }
      }
      y += h;
    }
    i = j;
  }
  y += 40;
  s_scrollMax = fmaxf(0, y + s_scroll - LCD_H);
  // Kopfzeile mit Zurück-Knopf (bleibt stehen)
  cv.fillRect(0, 0, LCD_W, top - 8, th.bg);
  cv.gradientV(0, top - 8, LCD_W, 14, th.bg, th.bg, 255, 0);
  // Pfeil auf die Mitte der Großbuchstaben ausrichten (Grundlinie 45, Versalhöhe ~11 px)
  cv.icon(ICON_CHEVRON_LEFT, 25, 39, icons_32, th.accent);
  cv.text(37, 45, s_stack.size() > 1 ? "Zurück" : "Fertig", font_body, th.accent);
  if (s_scroll > 40) cv.text(LCD_W / 2 + 30, 45, title.c_str(), font_bodyb, th.text, CENTER);
}

void openView(uint8_t v) {
  s_stack.push_back(v);
  s_scroll = 0;
  s_scrollV = 0;
  s_viewAnim = 0;
}

void backView() {
  if (s_stack.size() > 1) {
    s_stack.pop_back();
    s_scroll = 0;
    s_viewAnim = 0;
  } else {
    s_scr = Scr::Pages;
    s_stack.clear();
  }
}

void openSettings(uint8_t v = V_MAIN) {
  s_stack.clear();
  s_stack.push_back(V_MAIN);
  if (v != V_MAIN) s_stack.push_back(v);
  s_scroll = 0;
  s_scr = Scr::Settings;
  s_ccTarget = 0;
}

void startWifiSetup() {
  net::startAp();
  s_setupConnectedShown = false;
  s_scr = Scr::Setup;
  s_ccTarget = 0;
}

void rowSliderSet(int id, float v) {
  v = clamp01(v);
  if (id == ID_BRIGHT) {
    g_settings.brightness = max(5, (int)roundf(v * 100));
    s_appliedBl = -1;
    applyBacklight();
  } else if (id == ID_VOLUME) {
    g_settings.volume = (uint8_t)roundf(v * 100);
    audio::setVolume(g_settings.volume);
  }
  s_redraw = true;
}

void tapRow(size_t k, int x, int y) {
  if (k >= s_rows.size()) return;
  Row r = s_rows[k];
  Rect rect = s_rowRects[k];
  auto& ws = wm::all();
  switch (r.id) {
    case ID_WIFI: openView(V_WIFI); return;
    case ID_DISPLAY: openView(V_DISPLAY); return;
    case ID_SOUND: openView(V_SOUND); return;
    case ID_TIME: openView(V_TIME); return;
    case ID_TZ: openView(V_TZ); return;
    case ID_WIDGETS: openView(V_WIDGETS); return;
    case ID_FACE: openView(V_FACE); return;
    case ID_FACEMOOD: openView(V_MOOD); return;
    case ID_FACECLOCK: g_settings.faceClock = !g_settings.faceClock; g_settings.save(); return;
    case ID_FACEGRID: {
      for (int k = 0; k < face::styleCount(); k++)
        if (faceTile(rect, k).contains(x, y)) {
          g_settings.faceStyle = face::styleId(k);
          g_settings.save();
          face::setStyle(g_settings.faceStyle, true);
        }
      return;
    }
    case ID_FACEAUTO: {
      int sw = (rect.w - 20) / 4;
      g_settings.faceAuto = constrain((x - rect.x - 10) / sw, 0, 3);
      g_settings.save();
      return;
    }
    case ID_W_FACE: toggleFaceWidget(s_viewWidget); return;
    case ID_ABOUT: openView(V_ABOUT); return;
    case ID_SYSTEM: openView(V_SYSTEM); return;
    case ID_NIGHT: g_settings.nightMode = !g_settings.nightMode; g_settings.save(); s_appliedBl = -1; return;
    case ID_SPKCHECK: audio::detectSpeaker(); toast("Lautsprecher wird geprüft …", ICON_VOLUME_UP); return;
    case ID_SPKMODE: {
      int sw = (rect.w - 20) / 3;
      g_settings.speaker = constrain((x - rect.x - 10) / sw, 0, 2);
      g_settings.save();
      widgetsChanged();
      return;
    }
    case ID_MOTION: g_settings.reduceMotion = !g_settings.reduceMotion; g_settings.save(); s_redraw = true; return;
    case ID_SOUNDS: g_settings.sounds = !g_settings.sounds; g_settings.save(); return;
    case ID_24H: g_settings.clock24 = !g_settings.clock24; g_settings.save(); return;
    case ID_SECS: g_settings.showSeconds = !g_settings.showSeconds; g_settings.save(); return;
    case ID_TESTTONE: audio::tone(0, 880, 180); return;
    case ID_WIFI_SETUP: startWifiSetup(); return;
    case ID_RESTART:
      showDialog("Neu starten?", "Das Gerät startet in wenigen Sekunden wieder.", "Neu starten", "Abbrechen",
                 ICON_RESTART_ALT, false, []() { delay(200); ESP.restart(); });
      return;
    case ID_FACTORY:
      showDialog("Alles zurücksetzen?", "WLAN, Einstellungen und alle Widgets werden gelöscht.", "Zurücksetzen",
                 "Abbrechen", ICON_WARNING, true, []() {
                   g_settings.factoryReset();
                   delay(200);
                   ESP.restart();
                 });
      return;
    case ID_THEME: {
      int sw = (rect.w - 20) / 3;
      int s = constrain((x - rect.x - 10) / sw, 0, 2);
      g_settings.theme = s == 0 ? "dark" : (s == 1 ? "light" : "auto");
      g_settings.save();
      s_themeDirty = true;
      return;
    }
    case ID_RETURN: {
      int sw = (rect.w - 20) / 4;
      int s = constrain((x - rect.x - 10) / sw, 0, 3);
      const uint8_t vals[] = {1, 5, 15, 0};
      g_settings.returnMinutes = vals[s];
      g_settings.save();
      return;
    }
    case ID_ACCENT: {
      int n = sizeof(kAccents) / sizeof(kAccents[0]);
      int step = (rect.w - 24) / n;
      int s = constrain((x - rect.x - 12) / step, 0, n - 1);
      g_settings.accent = kAccents[s];
      g_settings.save();
      s_themeDirty = true;
      return;
    }
    case ID_W_ENABLE: {
      Widget* w = wm::find(s_viewWidget);
      if (!w) return;
      if (!w->enabled && w->needsGrant() && !w->granted) {
        grantDialog(w);
        return;
      }
      wm::setEnabled(w->id, !w->enabled, false);
      return;
    }
    case ID_W_GRANT: {
      Widget* w = wm::find(s_viewWidget);
      if (w) grantDialog(w);
      return;
    }
    case ID_W_RESTART: {
      Widget* w = wm::find(s_viewWidget);
      if (w && w->enabled) {
        wm::setEnabled(w->id, false, false);
        wm::setEnabled(w->id, true, false);
        toast("Neu gestartet", ICON_RESTART_ALT);
      }
      return;
    }
    case ID_W_OPEN: openWidget(s_viewWidget); return;
    case ID_W_REMOVE: {
      String id = s_viewWidget;
      showDialog("Widget entfernen?", "Das Widget und seine Daten werden gelöscht.", "Entfernen", "Abbrechen",
                 ICON_DELETE, true, [id]() {
                   wm::remove(id);
                   backView();
                   toast("Entfernt", ICON_DELETE);
                 });
      return;
    }
    default: break;
  }
  if (r.id >= ID_FACEW_BASE) {
    int i = r.id - ID_FACEW_BASE;
    if (i < (int)ws.size()) toggleFaceWidget(ws[i]->id);
    return;
  }
  if (r.id >= ID_FACESET_BASE) {
    g_settings.faceSet ^= (1 << (r.id - ID_FACESET_BASE));
    g_settings.save();
    return;
  }
  if (r.id >= ID_W_ENABLE) return;
  if (r.id >= ID_MOOD_BASE) {
    face::setBaseMood(kMoods[r.id - ID_MOOD_BASE]);
    g_settings.save();
    return;
  }
  if (r.id >= ID_TZ_BASE) {
    const Tz& tz = kTz[r.id - ID_TZ_BASE];
    g_settings.tz = tz.posix;
    g_settings.tzName = tz.name;
    g_settings.save();
    net::applyTimezone();
    backView();
    return;
  }
  if (r.id >= ID_WIDGET_BASE && r.id - ID_WIDGET_BASE < (int)ws.size()) {
    s_viewWidget = ws[r.id - ID_WIDGET_BASE]->id;
    openView(V_WIDGET);
  }
  (void)y;
}

// ------------------------------------------------------------------ Kontrollzentrum
Rect ccSlider(int i, float sheetY) { return {20, (int)sheetY + 108 + i * 68, LCD_W - 40, 56}; }
Rect ccTile(int i, float sheetY) {
  int w = (LCD_W - 40 - 20) / 3;
  return {20 + i * (w + 10), (int)sheetY + 248, w, 72};
}
Rect ccBtn(int i, float sheetY) {
  int w = (LCD_W - 40 - 10) / 2;
  return {20 + i * (w + 10), (int)sheetY + 332, w, 48};
}
float ccSheetY() { return -kCcH + s_cc * kCcH; }

void drawCc(const Theme& th) {
  if (s_cc < 0.005f) return;
  Canvas& cv = g_cv;
  // ganz offen: Abdunkeln als eine vorgemischte Füllung statt Pixel-für-Pixel-Transparenz (viel schneller)
  if (s_cc >= 1) cv.fill(mixColor(th.bg, rgb(0, 0, 0), 150));
  else cv.fillRect(0, 0, LCD_W, LCD_H, rgb(0, 0, 0), (uint8_t)(150 * s_cc));
  float y0 = ccSheetY();
  cv.fillRoundRect(0, y0 - 40, LCD_W, kCcH + 40, 30, th.surface);
  char b[48];
  formatTime(b, sizeof(b), false);
  if (!b[0]) snprintf(b, sizeof(b), "KumiOS");
  cv.text(22, (int)y0 + 62, b, font_h1, th.text);
  formatDate(b, sizeof(b), false);
  cv.text(22, (int)y0 + 86, b, font_cap, th.muted);
  // WLAN-Chip
  String ws = net::connected() ? net::ssid() : (net::apActive() ? String("Einrichtung") : String("Offline"));
  int cw = min(150, Canvas::textWidth(ws.c_str(), font_cap) + 44);
  Rect chip = {LCD_W - 20 - cw, (int)y0 + 44, cw, 30};
  cv.fillRoundRect(chip.x, chip.y, chip.w, chip.h, 15, th.surface2);
  cv.icon(net::connected() ? ICON_WIFI : ICON_WIFI_OFF, chip.x + 18, chip.y + 15, icons_24,
          net::connected() ? th.accent : th.muted);
  cv.textFit(chip.x + 34, chip.y + 20, chip.w - 42, ws.c_str(), font_cap, th.text);

  drawSlider(cv, ccSlider(0, y0), g_settings.brightness / 100.0f, ICON_LIGHT_MODE, th);
  drawSlider(cv, ccSlider(1, y0), g_settings.volume / 100.0f, g_settings.volume ? ICON_VOLUME_UP : ICON_VOLUME_OFF, th);

  struct T { uint32_t icon; const char* label; bool on; } tiles[3] = {
      {s_light ? ICON_LIGHT_MODE : ICON_DARK_MODE, s_light ? "Hell" : "Dunkel", true},
      {ICON_BEDTIME, "Nacht", g_settings.nightMode},
      {g_settings.sounds ? ICON_NOTIFICATIONS : ICON_VOLUME_OFF, "Töne", g_settings.sounds}};
  for (int i = 0; i < 3; i++) {
    Rect r = ccTile(i, y0);
    bool on = tiles[i].on && i != 0;
    cv.fillRoundRect(r.x, r.y, r.w, r.h, 20, on ? th.accent : th.surface2);
    color_t fg = on ? th.onAccent : th.text;
    cv.icon(tiles[i].icon, r.x + r.w / 2, r.y + 27, icons_24, fg);
    cv.text(r.x + r.w / 2, r.y + 58, tiles[i].label, font_cap, fg, CENTER);
  }
  drawButton(cv, ccBtn(0, y0), "Widgets", ICON_WIDGETS, BtnStyle::Secondary, th, g.pressedBtn == 101);
  drawButton(cv, ccBtn(1, y0), "Einstellungen", ICON_SETTINGS, BtnStyle::Secondary, th, g.pressedBtn == 102);
  cv.fillRoundRect(LCD_W / 2 - 22, y0 + kCcH - 14, 44, 5, 2.5f, th.faint);
}

// ------------------------------------------------------------------ Einrichtung
Rect setupBtn() { return {24, LCD_H - 84, LCD_W - 48, 54}; }
Rect setupSkipBtn() { return {60, LCD_H - 50, LCD_W - 120, 40}; }

void drawSetup(const Theme& th) {
  Canvas& cv = g_cv;
  cv.fill(th.bg);
  int cx = LCD_W / 2;
  if (net::connected()) {
    s_setupConnectedShown = true;
    cv.fillCircle(cx, 92, 40, th.accentSoft);
    cv.icon(ICON_CHECK, cx, 92, icons_32, th.accent);
    cv.text(cx, 170, "Verbunden!", font_h1, th.text, CENTER);
    String s = "mit „" + net::ssid() + "“";
    cv.textFit(cx, 196, LCD_W - 40, s.c_str(), font_body, th.muted, CENTER);
    String url = "http://" + net::ip();
    drawQr(cv, url.c_str(), cx, 300, 150, rgb(0, 0, 0), rgb(255, 255, 255));
    String host = net::hostname() + ".local";
    cv.text(cx, 400 - 8, "Geräteseite für Widgets & Einstellungen:", font_cap, th.muted, CENTER);
    cv.text(cx, 400 + 14, url.c_str(), font_bodyb, th.accent, CENTER);
    drawButton(cv, setupBtn(), "Los geht's", ICON_CHEVRON_RIGHT, BtnStyle::Primary, th, g.pressedBtn == 201);
    // Knopf liegt über dem Text -> Text kompakt halten
    (void)host;
    return;
  }
  cv.text(24, 62, "Hallo!", font_h1, th.text);
  cv.textBox(24, 78, LCD_W - 48, "Verbinde dein Handy mit meinem WLAN, um mich einzurichten.", font_body, th.muted,
             LEFT, 4);
  String qr = "WIFI:T:WPA;S:" + net::apSsid() + ";P:" + net::apPass() + ";;";
  drawQr(cv, qr.c_str(), cx, 212, 146, rgb(0, 0, 0), rgb(255, 255, 255));
  int y = 302;
  cv.fillRoundRect(16, y, LCD_W - 32, 68, 18, th.surface);
  cv.icon(ICON_WIFI, 40, y + 34, icons_24, th.accent);
  cv.text(64, y + 27, net::apSsid().c_str(), font_bodyb, th.text);
  String pw = "Passwort: " + net::apPass();
  cv.text(64, y + 51, pw.c_str(), font_body, th.muted);
  cv.textBox(24, y + 78, LCD_W - 48, "Danach öffnet sich die Einrichtung automatisch (sonst 192.168.4.1).",
             font_cap, th.muted, CENTER, 3, 2);
  if (g_settings.wifiSsid.length() && !net::connected()) {
    String s = "Verbinde mit „" + g_settings.wifiSsid + "“ …";
    cv.textFit(cx, 38, LCD_W - 40, s.c_str(), font_cap, th.warn, CENTER);
  }
  drawButton(cv, setupSkipBtn(), "Später einrichten", 0, BtnStyle::Secondary, th, g.pressedBtn == 202);
}

// ------------------------------------------------------------------ Gesicht-Seite
void drawFacePage(const Theme& th, int ox) {
  Canvas& cv = g_cv;
  auto cards = faceWidgets();
  bool clock = g_settings.faceClock;
  float eyesY = 196, scale = 1;
  if (!cards.empty()) {
    eyesY = clock ? 146 : 168;
    scale = 0.84f;
  } else if (!clock) {
    eyesY = 226;
  }
  face::draw(cv, th, ox + LCD_W / 2, eyesY, scale);
  if (ox == 0) {
    s_eyesY = eyesY;
    s_eyesScale = scale;
  }
  char b[48];
  bool hasTime = net::timeValid();
  if (cards.empty()) {
    if (clock && hasTime) {
      formatTime(b, sizeof(b), g_settings.showSeconds);
      cv.text(ox + LCD_W / 2, 372, b, font_big, th.text, CENTER);
      formatDate(b, sizeof(b), true);
      cv.text(ox + LCD_W / 2, 402, b, font_body, th.muted, CENTER);
    } else if (clock) {
      cv.icon(ICON_WIFI_OFF, ox + LCD_W / 2, 360, icons_24, th.faint);
      cv.text(ox + LCD_W / 2, 396, net::connected() ? "Uhrzeit wird geladen …" : "Uhrzeit folgt mit WLAN", font_body, th.muted, CENTER);
    }
  } else {
    int top = 268;
    if (clock && !hasTime) {
      cv.text(ox + LCD_W / 2, 306, net::connected() ? "Uhrzeit wird geladen …" : "Uhrzeit folgt mit WLAN", font_cap, th.muted, CENTER);
      top = 324;
    } else if (clock) {
      formatTime(b, sizeof(b), g_settings.showSeconds);
      cv.text(ox + LCD_W / 2, 296, b, font_h1, th.text, CENTER);
      formatDate(b, sizeof(b), true);
      cv.text(ox + LCD_W / 2, 318, b, font_cap, th.muted, CENTER);
      top = 332;
    }
    int h = 448 - top;
    int n = cards.size();
    int w = n == 1 ? LCD_W - 32 : (LCD_W - 32 - 10) / 2;
    if (ox == 0) s_faceCards.clear();
    for (int i = 0; i < n; i++) {
      Rect r = {ox + 16 + i * (w + 10), top, w, h};
      wview::drawFaceCard(cv, *cards[i], r, widgetTheme(*cards[i]).light == th.light ? widgetTheme(*cards[i]) : th);
      if (ox == 0) s_faceCards.push_back({r, cards[i]->id});
    }
  }
  int ix = ox + LCD_W - 22;
  if (!net::connected()) {
    cv.icon(ICON_WIFI_OFF, ix, 26, icons_24, th.faint);
    ix -= 30;
  }
  if (wm::safeMode()) cv.icon(ICON_WARNING, ix, 26, icons_24, th.warn);
}

void drawSheet(const Theme& th) {
  if (s_sheetA < 0.01f) return;
  Canvas& cv = g_cv;
  cv.fillRect(0, 0, LCD_W, LCD_H, rgb(0, 0, 0), (uint8_t)(140 * s_sheetA));
  Rect r = sheetRect();
  cv.fillRoundRect(r.x, r.y, r.w, r.h + 30, 26, th.surface);
  cv.fillRoundRect(LCD_W / 2 - 20, r.y + 8, 40, 5, 2.5f, th.faint);
  cv.textFit(r.x + 22, r.y + 40, r.w - 44, s_sheetTitle.c_str(), font_title, th.text);
  for (size_t i = 0; i < s_sheet.size(); i++) {
    Rect it = sheetItem(i);
    if (g.mode == Gest::Pending && g.pressedBtn == 400 + i) cv.fillRoundRect(it.x, it.y, it.w, it.h, 14, th.surface2);
    color_t c = s_sheet[i].danger ? th.bad : th.text;
    cv.icon(s_sheet[i].icon, it.x + 26, it.y + it.h / 2, icons_24, s_sheet[i].danger ? th.bad : th.accent);
    cv.text(it.x + 54, it.y + it.h / 2 + 6, s_sheet[i].label.c_str(), font_body, c);
  }
}

void drawPageDots(const Theme& th) {
  int n = s_pages.size();
  if (n <= 1) return;
  const int gap = 14;
  int total = (n - 1) * gap + 18;
  int x = LCD_W / 2 - total / 2;
  float pos = s_pagePos;
  for (int i = 0; i < n; i++) {
    float d = fminf(fabsf(pos - i), fminf(fabsf(pos - (i + n)), fabsf(pos - (i - n))));
    float act = clamp01(1 - d);
    float w = 7 + 11 * act;
    color_t c = mixColor(th.faint, th.text, (uint8_t)(255 * act));
    g_cv.fillRoundRect(x, 462, w, 7, 3.5f, c);
    x += (int)w + gap - 7;
  }
}

// ------------------------------------------------------------------ Toast & Dialog
void drawToast(const Theme& th) {
  if (s_toastA < 0.01f) return;
  Canvas& cv = g_cv;
  int tw = Canvas::textWidth(s_toast.c_str(), font_bodyb);
  int w = min(LCD_W - 24, tw + (s_toastIcon ? 82 : 44));
  int h = 48;
  float y = LCD_H - 120 + (1 - easeOut(s_toastA)) * 30;
  uint8_t a = (uint8_t)(255 * s_toastA);
  color_t bg = th.light ? rgb(28, 30, 38) : rgb(52, 56, 70);
  cv.fillRoundRect((LCD_W - w) / 2, y, w, h, h / 2, bg, a);
  int x = (LCD_W - w) / 2 + 22;
  if (s_toastIcon) {
    cv.icon(s_toastIcon, x + 8, (int)y + h / 2, icons_24, th.accent, a);
    x += 30;
  }
  cv.textFit(x, (int)y + 30, w - (x - (LCD_W - w) / 2) - 18, s_toast.c_str(), font_bodyb, rgb(255, 255, 255), LEFT, a);
}

void drawDialog(const Theme& th) {
  if (s_dlgA < 0.01f) return;
  Canvas& cv = g_cv;
  cv.fillRect(0, 0, LCD_W, LCD_H, rgb(0, 0, 0), (uint8_t)(160 * s_dlgA));
  if (!s_dlg.open && s_dlgA < 0.5f) return;
  Rect r = dlgRect();
  float s = 0.94f + 0.06f * easeOut(s_dlgA);
  float dw = r.w * s, dh = r.h * s;
  float dx = r.x + (r.w - dw) / 2, dy = r.y + (r.h - dh) / 2;
  cv.fillRoundRect(dx, dy, dw, dh, 26, th.surface);
  int cx = LCD_W / 2;
  if (s_dlg.icon) {
    cv.fillCircle(cx, r.y + 44, 24, s_dlg.danger ? mixColor(th.surface, th.bad, 60) : th.accentSoft);
    cv.icon(s_dlg.icon, cx, r.y + 44, icons_24, s_dlg.danger ? th.bad : th.accent);
  }
  cv.text(cx, r.y + 100, s_dlg.title.c_str(), font_title, th.text, CENTER);
  cv.textBox(r.x + 20, r.y + 112, r.w - 40, s_dlg.text.c_str(), font_body, th.muted, CENTER, 4, 8);
  if (s_dlg.cancel.length()) drawButton(cv, dlgBtn(0), s_dlg.cancel.c_str(), 0, BtnStyle::Secondary, th, g.pressedBtn == 301);
  drawButton(cv, dlgBtn(1), s_dlg.ok.c_str(), 0, s_dlg.danger ? BtnStyle::Danger : BtnStyle::Primary, th,
             g.pressedBtn == 302);
}

// ------------------------------------------------------------------ Rendern
// Eine Seite (Gesicht oder Widget) mit Versatz ox zeichnen
void drawPage(int k, int ox) {
  const Theme& th = s_theme;
  Canvas& cv = g_cv;
  int idx = wrapPage(k);
  int cx0 = max(0, ox), cx1 = min(LCD_W, ox + LCD_W);
  if (cx1 <= cx0) return;
  cv.setClip(cx0, 0, cx1 - cx0, LCD_H);
  if (idx == 0) {
    cv.fill(th.bg);
    drawFacePage(th, ox);
  } else {
    Widget* w = pageWidget(idx);
    if (!w) return;
    Theme wt = widgetTheme(*w);
    cv.fill(wt.bg);
    uint32_t pressed = (g.mode == Gest::Pending && idx == wrapPage(s_pageTarget)) ? g.pressedBtn : 0;
    wview::draw(cv, *w, ox, wt, pressed);
    w->dirty = false;
  }
  cv.resetClip();
  cv.setOrigin(0, 0);
}

// Seitenwechsel ruckelfrei: beide Seiten einmal in Schnappschüsse zeichnen, danach nur noch verschieben
struct Snap {
  int page = -1;
  uint16_t* buf = nullptr;
  uint32_t at = 0;  // Zeitpunkt der Aufnahme
};
Snap s_snap[3];
bool s_screenIsPage = false;  // Bildschirm zeigt gerade genau eine ruhende Seite (für Kopie statt Neuzeichnen)
int s_screenPage = -1;

bool inTransition() {
  return s_scr == Scr::Pages && s_pages.size() > 1 && (s_pagePos != (float)s_pageTarget || (g.down && g.mode == Gest::HSwipe)) &&
         fabsf(s_pagePos - roundf(s_pagePos)) > 0.0005f;
}

Snap* snapSlot(int keepA, int keepB) {
  // ältesten Platz nehmen, der nicht gerade gebraucht wird
  Snap* slot = nullptr;
  for (auto& sn : s_snap)
    if (sn.page != keepA && sn.page != keepB && (!slot || sn.page < 0 || sn.at < slot->at)) slot = &sn;
  if (!slot) slot = &s_snap[0];
  if (!slot->buf) slot->buf = (uint16_t*)heap_caps_aligned_alloc(64, (size_t)LCD_W * LCD_H * 2, MALLOC_CAP_SPIRAM);
  return slot->buf ? slot : nullptr;
}

Snap* findSnap(int idx) {
  for (auto& sn : s_snap)
    if (sn.page == idx && sn.buf && millis() - sn.at < 20000) return &sn;
  return nullptr;
}

uint16_t* snapFor(int idx, int keep) {
  if (Snap* sn = findSnap(idx)) return sn->buf;
  Snap* slot = snapSlot(keep, -1);
  if (!slot) return nullptr;
  if (s_screenIsPage && s_screenPage == idx) {
    // aktuelle Seite steht schon auf dem Bildschirm: kopieren statt neu zeichnen,
    // nur den Bereich der Seitenpunkte in der Hintergrundfarbe leeren
    memcpy(slot->buf, g_cv.buffer(), (size_t)LCD_W * LCD_H * 2);
    Widget* w = pageWidget(idx);
    color_t bg = w ? widgetTheme(*w).bg : s_theme.bg;
    uint16_t v = (uint16_t)((bg >> 8) | (bg << 8));
    for (int y = 452; y < 476; y++)
      for (int x = 0; x < LCD_W; x++) slot->buf[y * LCD_W + x] = v;
  } else {
    uint16_t* old = g_cv.setBuffer(slot->buf);
    drawPage(idx, 0);
    g_cv.setBuffer(old);
  }
  slot->page = idx;
  slot->at = millis();
  return slot->buf;
}

void dropSnapshots() {
  for (auto& sn : s_snap) sn.page = -1;
}

// Im Leerlauf die Nachbarseiten vorzeichnen, damit der Seitenwechsel sofort flüssig startet
bool prerenderNeighbor() {
  if (s_scr != Scr::Pages || s_pages.size() < 2 || s_pagePos != (float)s_pageTarget || g.down) return false;
  int cur = wrapPage(s_pageTarget);
  for (int d : {1, -1}) {
    int nb = wrapPage(cur + d);
    if (nb == cur || findSnap(nb)) continue;
    Snap* slot = snapSlot(wrapPage(cur + 1), wrapPage(cur - 1));
    if (!slot) return false;
    // Nicht die Nachbarn gegenseitig verdrängen
    if (slot->page == wrapPage(cur + 1) || slot->page == wrapPage(cur - 1)) return false;
    uint16_t* old = g_cv.setBuffer(slot->buf);
    drawPage(nb, 0);
    g_cv.setBuffer(old);
    slot->page = nb;
    slot->at = millis();
    return true;
  }
  return false;
}

bool renderTransition() {
  int first = (int)floorf(s_pagePos);
  int a = wrapPage(first), b = wrapPage(first + 1);
  uint16_t* sa = snapFor(a, b);
  uint16_t* sb = snapFor(b, a);
  if (!sa || !sb) return false;
  int ox = (int)roundf((first - s_pagePos) * LCD_W);  // -W..0
  if (ox <= -LCD_W) ox = -LCD_W + 1;
  int wa = LCD_W + ox;  // sichtbarer Teil von Seite a
  uint16_t* fb = g_cv.buffer();
  for (int y = 0; y < LCD_H; y++) {
    uint16_t* d = fb + y * LCD_W;
    memcpy(d, sa + y * LCD_W - ox, wa * 2);
    memcpy(d + wa, sb + y * LCD_W, (LCD_W - wa) * 2);
  }
  g_cv.markAllDirty();
  return true;
}

void render() {
  const Theme& th = s_theme;
  Canvas& cv = g_cv;
  cv.resetClip();
  cv.setOrigin(0, 0);
  if (s_scr == Scr::Pages && s_cc >= 1) {
    // Seite ist vom Kontrollzentrum verdeckt -> nicht zeichnen
  } else if (s_scr == Scr::Pages) {
    bool done = false;
    if (inTransition()) done = renderTransition();
    s_screenIsPage = false;
    if (!done) {
      int first = (int)floorf(s_pagePos);
      if (s_pagePos == (float)s_pageTarget) {
        s_screenIsPage = true;
        s_screenPage = wrapPage(first);
      }
      for (int k = first; k <= first + 1; k++) {
        int ox = (int)roundf((k - s_pagePos) * LCD_W);
        if (ox <= -LCD_W || ox >= LCD_W) continue;
        drawPage(k, ox);
      }
    }
    cv.resetClip();
    cv.setOrigin(0, 0);
    drawPageDots(th);
  } else if (s_scr == Scr::Settings) {
    drawSettings(th);
  } else {
    drawSetup(th);
  }
  if (s_cc > 0 || s_sheetA > 0 || s_toastA > 0 || s_dlgA > 0) s_screenIsPage = false;
  drawCc(th);
  drawSheet(th);
  drawToast(th);
  drawDialog(th);
}

// Nur den Augenbereich neu zeichnen (spart ~2/3 Zeichen- und Übertragungszeit)
void renderFaceFast() {
  Canvas& cv = g_cv;
  cv.resetClip();
  cv.setOrigin(0, 0);
  int y0 = max(0, (int)(s_eyesY - 140 * s_eyesScale)), y1 = min(LCD_H, (int)(s_eyesY + 124 * s_eyesScale));
  cv.setClip(0, y0, LCD_W, y1 - y0);
  cv.fill(s_theme.bg);
  face::draw(cv, s_theme, LCD_W / 2, s_eyesY, s_eyesScale);
  cv.resetClip();
}

// Nur die Kopfzeile einer Widget-Seite aktualisieren (Uhrzeit), Rest bleibt stehen
void renderHeaderOnly(Widget& w) {
  Canvas& cv = g_cv;
  Theme wt = widgetTheme(w);
  cv.resetClip();
  cv.setOrigin(0, 0);
  cv.setClip(0, 0, LCD_W, 96);
  cv.fill(wt.bg);
  wview::drawHeader(cv, w, 0, wt);
  cv.resetClip();
}

// Ist das Gesicht (Seite 0) gerade ganz oder teilweise zu sehen?
bool faceOnScreen() {
  if (s_scr != Scr::Pages) return false;
  int first = (int)floorf(s_pagePos);
  float frac = s_pagePos - first;
  return wrapPage(first) == 0 || (frac > 0.001f && wrapPage(first + 1) == 0);
}

// ------------------------------------------------------------------ Eingabe

void onDown(int x, int y) {
  g.down = true;
  g.sx = g.x = g.lastX = x;
  g.sy = g.y = g.lastY = y;
  g.t0 = g.lastT = millis();
  g.mode = Gest::Pending;
  g.pressedBtn = 0;
  g.pressedRow = -1;
  g.longFired = false;
  g.vx = g.vy = 0;
  s_scrollV = 0;
  s_lastInput = millis();

  if (s_dlg.open) {
    if (dlgBtn(0).contains(x, y) && s_dlg.cancel.length()) g.pressedBtn = 301;
    else if (dlgBtn(1).contains(x, y)) g.pressedBtn = 302;
    return;
  }
  if (s_sheetOpen) {
    for (size_t i = 0; i < s_sheet.size(); i++)
      if (sheetItem(i).contains(x, y)) g.pressedBtn = 400 + i;
    return;
  }
  if (s_cc > 0.5f) {
    float y0 = ccSheetY();
    for (int i = 0; i < 2; i++)
      if (ccSlider(i, y0).contains(x, y)) {
        g.mode = Gest::Slider;
        g.slider = i == 0 ? ID_BRIGHT : ID_VOLUME;
        Rect r = ccSlider(i, y0);
        rowSliderSet(g.slider, (float)(x - r.x) / r.w);
        return;
      }
    if (ccBtn(0, y0).contains(x, y)) g.pressedBtn = 101;
    if (ccBtn(1, y0).contains(x, y)) g.pressedBtn = 102;
    return;
  }
  if (s_scr == Scr::Pages) {
    Widget* w = pageWidget(s_pageTarget);
    if (w) g.pressedBtn = wview::buttonAt(*w, x, y);
    else face::lookAt(x, y, true);
  } else if (s_scr == Scr::Settings) {
    for (size_t k = 0; k < s_rowRects.size(); k++)
      if (s_rowRects[k].contains(x, y) && s_rowRects[k].w) {
        g.pressedRow = k;
        if (s_rows[k].t == R_SLIDER) {
          g.mode = Gest::Slider;
          g.slider = s_rows[k].id;
          Rect r = s_rowRects[k];
          rowSliderSet(g.slider, (float)(x - r.x - 14) / (r.w - 28));
        }
      }
  } else if (s_scr == Scr::Setup) {
    if (net::connected() && setupBtn().contains(x, y)) g.pressedBtn = 201;
    if (!net::connected() && setupSkipBtn().contains(x, y)) g.pressedBtn = 202;
  }
}

void onMove(int x, int y) {
  uint32_t now = millis();
  float dt = (now - g.lastT) / 1000.0f;
  if (dt > 0.001f) {
    g.vx = g.vx * 0.5f + 0.5f * (x - g.lastX) / dt;
    g.vy = g.vy * 0.5f + 0.5f * (y - g.lastY) / dt;
  }
  g.lastX = x;
  g.lastY = y;
  g.lastT = now;
  g.x = x;
  g.y = y;
  int dx = x - g.sx, dy = y - g.sy;
  s_lastInput = now;

  if (g.mode == Gest::Slider) {
    if (s_cc > 0.5f) {
      Rect r = ccSlider(g.slider == ID_BRIGHT ? 0 : 1, ccSheetY());
      rowSliderSet(g.slider, (float)(x - r.x) / r.w);
    } else if (g.pressedRow >= 0 && g.pressedRow < (int)s_rowRects.size()) {
      Rect r = s_rowRects[g.pressedRow];
      rowSliderSet(g.slider, (float)(x - r.x - 14) / (r.w - 28));
    }
    return;
  }
  if (g.mode == Gest::Pending && (abs(dx) > 10 || abs(dy) > 10)) {
    g.pressedBtn = 0;
    if (s_dlg.open || s_sheetOpen) {
      g.mode = Gest::Consumed;
      return;
    }
    if (s_cc > 0.01f) g.mode = Gest::CcDrag;
    else if (s_scr == Scr::Pages && g.sy < 44 && dy > 0 && abs(dy) > abs(dx)) g.mode = Gest::PullDown;
    else if (abs(dx) > abs(dy)) g.mode = Gest::HSwipe;
    else g.mode = Gest::VSwipe;
    face::lookAt(0, 0, false);
  }
  switch (g.mode) {
    case Gest::HSwipe:
      if (s_scr == Scr::Pages) {
        float p = s_pageTarget - dx / (float)LCD_W;
        if (s_pages.size() <= 1) p = s_pageTarget + (p - s_pageTarget) * 0.3f;  // nur Gummiband
        else p = constrain(p, s_pageTarget - 1.0f, s_pageTarget + 1.0f);       // Rundlauf
        if (!g_settings.reduceMotion) s_pagePos = p;
      }
      break;
    case Gest::VSwipe:
      break;  // Scrollen der Einstellungen passiert in handleTouch()
    case Gest::PullDown:
      s_cc = clamp01(dy / (float)kCcH);
      s_ccTarget = s_cc;
      break;
    case Gest::CcDrag:
      s_cc = clamp01((s_ccTarget > 0.5f ? 1.0f : 0.0f) + dy / (float)kCcH);
      break;
    default:
      if (s_scr == Scr::Pages && pageWidget(s_pageTarget) == nullptr) face::lookAt(x, y, true);
      break;
  }
}

void onUp() {
  g.down = false;
  s_fullNext = true;  // gedrückte Darstellung (Buttons) vollständig zurücksetzen
  face::lookAt(0, 0, false);
  int x = g.x, y = g.y;
  int dx = x - g.sx, dy = y - g.sy;
  uint32_t pressed = g.pressedBtn;
  g.pressedBtn = 0;
  Gest mode = g.mode;
  g.mode = Gest::None;
  if (diag::verbose()) {
    static const char* names[] = {"keine", "Tipp", "Wischen-H", "Wischen-V", "Herunterziehen", "Menü-Ziehen", "Regler", "verbraucht"};
    diag::log("[GESTE] %s %s dx=%d dy=%d vx=%.0f seite=%d/%d pos=%.2f scr=%d cc=%.2f", names[(int)mode],
              g.longFired ? "(lang)" : "", dx, dy, g.vx, s_pageTarget, (int)s_pages.size(), s_pagePos, (int)s_scr, s_cc);
  }
  if (g.longFired) return;

  if (mode == Gest::Slider) {
    g_settings.save();
    return;
  }
  if (mode == Gest::Pending) {  // Tipp
    if (s_dlg.open) {
      if (pressed == 301) s_dlg.open = false;
      else if (pressed == 302) {
        s_dlg.open = false;
        if (s_dlg.onOk) s_dlg.onOk();
      } else if (!dlgRect().contains(x, y) && s_dlg.cancel.length()) s_dlg.open = false;
      return;
    }
    if (s_sheetOpen) {
      s_sheetOpen = false;
      if (pressed >= 400 && pressed < 400 + s_sheet.size()) {
        auto fn = s_sheet[pressed - 400].fn;
        if (fn) fn();
      }
      return;
    }
    if (s_cc > 0.5f) {
      float y0 = ccSheetY();
      if (pressed == 101) {
        openSettings(V_WIDGETS);
        return;
      }
      if (pressed == 102) {
        openSettings(V_MAIN);
        return;
      }
      for (int i = 0; i < 3; i++)
        if (ccTile(i, y0).contains(x, y)) {
          if (i == 0) g_settings.theme = s_light ? "dark" : "light";
          if (i == 1) {
            g_settings.nightMode = !g_settings.nightMode;
            s_appliedBl = -1;
          }
          if (i == 2) g_settings.sounds = !g_settings.sounds;
          g_settings.save();
          s_themeDirty = true;
          return;
        }
      if (y > y0 + kCcH) s_ccTarget = 0;  // Tipp auf den abgedunkelten Bereich
      return;
    }
    if (s_scr == Scr::Pages) {
      Widget* w = pageWidget(s_pageTarget);
      if (!w) {
        for (auto& fc : s_faceCards)
          if (fc.first.contains(x, y)) {
            openWidget(fc.second);
            return;
          }
        face::poke(x, y);
        return;
      }
      if (pressed) {
        wm::button(*w, pressed);
        return;
      }
      if (w->isScript() && !w->L && wview::contentRect(*w).contains(x, y)) {
        if (w->needsGrant() && !w->granted) grantDialog(w);
        else if (!wm::safeMode()) {
          wm::setEnabled(w->id, false, false);
          wm::setEnabled(w->id, true, false);
        }
        return;
      }
      wview::tapContent(*w, x, y);
      return;
    }
    if (s_scr == Scr::Settings) {
      if (y < 64 && x < 140) {
        backView();
        return;
      }
      for (size_t k = 0; k < s_rowRects.size(); k++)
        if (s_rowRects[k].w && s_rowRects[k].contains(x, y)) {
          tapRow(k, x, y);
          return;
        }
      return;
    }
    if (s_scr == Scr::Setup) {
      if (pressed == 201) {
        g_settings.setupDone = 1;
        g_settings.save();
        net::stopApIfConnected();
        s_scr = Scr::Pages;
      } else if (pressed == 202) {
        g_settings.setupDone = 1;
        g_settings.save();
        s_scr = Scr::Pages;
      }
      return;
    }
    return;
  }
  if (mode == Gest::HSwipe) {
    if (s_scr == Scr::Pages) {
      int target = s_pageTarget;
      if (dx < -60 || g.vx < -500) target++;
      else if (dx > 60 || g.vx > 500) target--;
      goPage(target);
    } else if (s_scr == Scr::Settings && dx > 70) {
      backView();
    }
    return;
  }
  if (mode == Gest::VSwipe) {
    if (s_scr == Scr::Pages) {
      Widget* w = pageWidget(s_pageTarget);
      if (w && abs(dy) > 40) wview::swipeVertical(*w, dy < 0 ? 1 : -1);
      else if (!w && dy > 60) s_ccTarget = 1;  // auf dem Gesicht: nach unten wischen öffnet Menü
    } else if (s_scr == Scr::Settings) {
      s_scrollV = -g.vy;
    }
    return;
  }
  if (mode == Gest::PullDown || mode == Gest::CcDrag) {
    if (mode == Gest::PullDown) s_ccTarget = (s_cc > 0.25f || g.vy > 400) ? 1 : 0;
    else s_ccTarget = (s_cc > 0.6f && g.vy > -400) ? 1 : 0;
    return;
  }
}

void handleTouch() {
  touch::Point p = touch::read();
  if (!s_inj.empty()) {
    int32_t t = (int32_t)(millis() - s_injStart);
    // pro Durchlauf höchstens einen Wechsel Drücken/Loslassen ausliefern
    while (t >= 0 && s_injIdx < s_inj.size() && (int32_t)s_inj[s_injIdx].t <= t) {
      bool change = s_inj[s_injIdx].down != s_injCur.down;
      // vor dem Loslassen erst die Endposition als Bewegung liefern (sonst gehen Wischgesten
      // bei niedriger Bildrate als Tipp durch)
      if (change && s_injCur.down && (s_injCur.x != s_inj[s_injIdx].x || s_injCur.y != s_inj[s_injIdx].y)) {
        s_injCur = {true, (int16_t)s_inj[s_injIdx].x, (int16_t)s_inj[s_injIdx].y};
        break;
      }
      s_injCur = {s_inj[s_injIdx].down, (int16_t)s_inj[s_injIdx].x, (int16_t)s_inj[s_injIdx].y};
      s_injIdx++;
      if (change) break;
    }
    p = s_injCur;
    if (s_injIdx >= s_inj.size() && !p.down) s_inj.clear();
  }
  if (p.down && !g.down) onDown(p.x, p.y);
  else if (p.down && g.down) {
    int prevY = g.y;
    onMove(p.x, p.y);
    if (g.mode == Gest::VSwipe && s_scr == Scr::Settings) {
      s_scroll = constrain(s_scroll - (p.y - prevY), -60.0f, s_scrollMax + 60);
    }
  } else if (!p.down && g.down) onUp();

  // Langes Drücken -> Kontrollzentrum
  if (g.down && g.mode == Gest::Pending && !g.longFired && millis() - g.t0 > 600 && s_scr == Scr::Pages &&
      !s_dlg.open && !s_sheetOpen && s_cc < 0.01f && g.pressedBtn == 0) {
    g.longFired = true;
    face::lookAt(0, 0, false);
    Widget* w = pageWidget(s_pageTarget);
    if (w && fabsf(s_pagePos - s_pageTarget) < 0.01f && !inTransition()) openWidgetSheet(w);
    else s_ccTarget = 1;
  }
}

// ------------------------------------------------------------------ Animationen
bool animate(float dt) {
  bool busy = false;
  const bool rm = g_settings.reduceMotion;
  if (!(g.down && g.mode == Gest::HSwipe)) {
    float np = rm ? (float)s_pageTarget : approach(s_pagePos, (float)s_pageTarget, 16, dt);
    if (fabsf(np - s_pageTarget) < 0.002f) np = s_pageTarget;
    if (np != s_pagePos) busy = true;
    s_pagePos = np;
    normalizePage();
  } else busy = true;
  if (!(g.down && (g.mode == Gest::PullDown || g.mode == Gest::CcDrag))) {
    float nc = rm ? s_ccTarget : approach(s_cc, s_ccTarget, 16, dt);
    if (fabsf(nc - s_ccTarget) < 0.003f) nc = s_ccTarget;
    if (nc != s_cc) busy = true;
    s_cc = nc;
  } else busy = true;
  float ta = (int32_t)(s_toastUntil - millis()) > 0 ? 1.0f : 0.0f;
  float nt = rm ? ta : approach(s_toastA, ta, 12, dt);
  if (fabsf(nt - ta) < 0.01f) nt = ta;
  if (nt != s_toastA) busy = true;
  s_toastA = nt;
  float sa = s_sheetOpen ? 1.0f : 0.0f;
  float ns = rm ? sa : approach(s_sheetA, sa, 16, dt);
  if (fabsf(ns - sa) < 0.01f) ns = sa;
  if (ns != s_sheetA) busy = true;
  s_sheetA = ns;
  float da = s_dlg.open ? 1.0f : 0.0f;
  float nd = rm ? da : approach(s_dlgA, da, 16, dt);
  if (fabsf(nd - da) < 0.01f) nd = da;
  if (nd != s_dlgA) busy = true;
  s_dlgA = nd;
  if (s_scr == Scr::Settings && !g.down) {
    if (fabsf(s_scrollV) > 5) {
      s_scroll += s_scrollV * dt;
      s_scrollV *= expf(-4 * dt);
      busy = true;
    }
    float lim = constrain(s_scroll, 0.0f, s_scrollMax);
    if (fabsf(lim - s_scroll) > 0.5f) {
      s_scroll = approach(s_scroll, lim, 14, dt);
      s_scrollV = 0;
      busy = true;
    }
  }
  return busy;
}

}  // namespace

// ================================================================== Öffentliche API
Canvas& canvas() { return g_cv; }
const Theme& theme() { return s_theme; }
bool isLight() { return s_light; }
DrawCtx& drawCtx() { return s_draw; }

Theme widgetTheme(const Widget& w) {
  bool light = w.followsSystemTheme() && s_light;
  color_t acc = w.accentHex.length() ? w.accent(light) : hexColor(g_settings.accent.c_str(), rgb(122, 162, 255));
  return makeTheme(light, acc);
}

void requestRedraw() { s_redraw = true; }
void toast(const String& text, uint32_t icon) {
  s_toast = text;
  s_toastIcon = icon;
  s_toastUntil = millis() + 2600;
  s_redraw = true;
}
void setMood(const String& name, int seconds) { face::setMood(name, seconds); }
String mood() { return face::mood(); }
void widgetsChanged() {
  s_pagesChanged = true;
  dropSnapshots();
}
void settingsChanged() {
  s_settingsChanged = true;
  s_themeDirty = true;
}
void wake() { s_lastInput = millis(); }

void injectGesture(const String& kind, int x, int y, int x2, int y2, int ms) {
  SysLock l;
  s_inj.clear();
  s_injIdx = 0;
  s_injCur = {false, 0, 0};
  s_injStart = millis() + 20;
  if (kind == "tap") {
    s_inj.push_back({0, true, x, y});
    s_inj.push_back({90, false, x, y});
  } else if (kind == "hold") {
    s_inj.push_back({0, true, x, y});
    s_inj.push_back({(uint32_t)max(ms, 700), false, x, y});
  } else {  // swipe
    int steps = max(4, ms / 16);
    for (int i = 0; i <= steps; i++)
      s_inj.push_back({(uint32_t)(i * ms / steps), true, x + (x2 - x) * i / steps, y + (y2 - y) * i / steps});
    s_inj.push_back({(uint32_t)ms + 20, false, x2, y2});
  }
}

uint32_t benchPage(uint32_t& luaUs) {
  uint16_t* tmp = (uint16_t*)heap_caps_malloc(LCD_W * LCD_H * 2, MALLOC_CAP_SPIRAM);
  if (!tmp) return 0;
  uint16_t* old = g_cv.setBuffer(tmp);
  uint32_t t0 = micros();
  drawPage(s_pageTarget, 0);
  uint32_t us = micros() - t0;
  g_cv.setBuffer(old);
  free(tmp);
  luaUs = g_luaDrawUs;
  return us;
}

void faceSettingsChanged() {
  SysLock l;
  face::setStyle(g_settings.faceStyle, true);
  s_redraw = true;
}

void openWidget(const String& id) {
  s_pagesChanged = true;
  rebuildPages();
  for (size_t i = 0; i < s_pages.size(); i++)
    if (s_pages[i] == id) {
      s_scr = Scr::Pages;
      s_ccTarget = 0;
      goPage(i);
    }
  if (id == "" || id == "face") {  // zum Gesicht
    s_scr = Scr::Pages;
    s_ccTarget = 0;
    goPage(0);
  }
  s_lastInput = millis();
}

void begin() {
  g_cv.begin(LCD_W, LCD_H);
  refreshTheme();
  face::setStyle(g_settings.faceStyle, false);
  rebuildPages();
  s_lastInput = millis();
  if (!g_settings.setupDone && !g_settings.wifiSsid.length()) s_scr = Scr::Setup;
  render();
  int y0, y1;
  g_cv.takeDirty(y0, y1);
  display::flush(g_cv.buffer(), 0, LCD_H);
  display::beginAsync();
  applyBacklight();
}

void loop() {
  uint32_t now = millis();
  float dt = (now - s_lastFrame) / 1000.0f;
  if (dt > 0.1f) dt = 0.1f;
  bool frame = false;
  diag::uiLoops++;
  diag::uiStage = "warte auf Sperre";
  {
    SysLock lock;
    if (s_pagesChanged) {
      s_pagesChanged = false;
      rebuildPages();
    }
    if (s_themeDirty) {
      s_themeDirty = false;
      dropSnapshots();
      refreshTheme();
      s_appliedBl = -1;
    }
    diag::uiStage = "touch";
    handleTouch();
    diag::uiStage = "widgets";
    wm::loop();
    diag::uiStage = "logik";

    // Einrichtung automatisch zeigen, wenn eine Verbindung im Setup zustande kommt
    if (s_scr == Scr::Setup && net::connected() && !s_setupConnectedShown) s_redraw = true;

    uint32_t sec = now / 1000;
    if (sec != s_lastSec) {
      s_lastSec = sec;
      s_tick = true;  // Sekundentakt: nur was sich wirklich ändert, wird neu gezeichnet
      if (sec % 30 == 0) refreshTheme();
      applyBacklight();
      face::autoSwitchTick();
      // Zurück zum Gesicht bei Inaktivität
      // frisch gemessen: s_lastInput kann in diesem Durchlauf NACH "now" gesetzt worden sein (Unterlauf!)
      uint32_t idle = millis() - s_lastInput;
      if (g_settings.returnMinutes && !g.down && idle > g_settings.returnMinutes * 60000UL) {
        if (s_scr == Scr::Settings) {
          s_scr = Scr::Pages;
          s_stack.clear();
        }
        if (s_scr == Scr::Pages && wrapPage(s_pageTarget) != 0) goPage(0);
        s_ccTarget = 0;
      }
    }

    bool anim = animate(dt);
    // Ist ein Overlay vollständig offen und ruhig, muss das Gesicht darunter nicht animiert werden
    bool overlayStatic = s_cc >= 1 || s_sheetA >= 1 || s_dlgA >= 1;
    bool rm = g_settings.reduceMotion;
    bool faceVisible = faceOnScreen() && !overlayStatic;
    bool faceAnim = faceVisible && !rm;  // mit "Bewegung reduzieren" steht das Gesicht still
    Widget* cw = s_scr == Scr::Pages ? pageWidget(s_pageTarget) : nullptr;
    // Ladeanimation nur bei Widgets, die (noch) nichts anzeigen – nicht bei selbstzeichnenden (on_draw)
    bool widgetAnim = cw && (wview::needsAnimation(*cw) || cw->dirty ||
                             (cw->isScript() && cw->view == WView::None && cw->L && !cw->hasDraw));
    if (faceVisible) face::update(dt);
    // Sekundentakt auf einer ruhenden Widget-Seite: nur Kopfzeile (Uhrzeit), und nur wenn die Minute wechselt
    bool settledWidget = cw && s_scr == Scr::Pages && s_pagePos == (float)s_pageTarget && !overlayStatic && s_cc == 0 &&
                         s_sheetA == 0 && s_dlgA == 0 && s_toastA == 0 && !g.down;
    bool headerOnly = false;
    if (s_tick && !s_redraw && settledWidget && !widgetAnim) {
      if (wview::needsTick(*cw)) s_redraw = true;
      else {
        time_t tt = time(nullptr);
        int minute = (int)(tt / 60);
        if (minute != s_lastMinute) {
          s_lastMinute = minute;
          headerOnly = true;
        }
      }
      s_tick = false;
    } else if (s_tick) {
      s_redraw = true;
      s_tick = false;
    }
    bool needFull = s_redraw;
    frame = s_redraw || anim || faceAnim || widgetAnim || g.down || headerOnly;
    // Bildrate begrenzen (~30 fps)
    if (frame && now - s_lastFrame >= 30) {
      s_lastFrame = now;
      s_redraw = false;
      diag::uiStage = "zeichnen";
      uint32_t t0 = micros();
      bool overlays = s_cc > 0 || s_sheetA > 0 || s_dlgA > 0 || s_toastA > 0;
      bool faceSettled = s_scr == Scr::Pages && s_pagePos == 0 && !overlays;
      // Ruhende Widget-Seite, deren Inhalt sich geändert hat (z. B. laufende Zeit): nur den Inhalt neu
      bool contentOnly = settledWidget && cw->dirty && !cw->buttonsChanged && !s_fullNext && !anim && !g.down &&
                         s_screenIsPage && s_screenPage == wrapPage(s_pageTarget) && !s_redrawAll;
      if (headerOnly && !needFull && !anim) renderHeaderOnly(*cw);
      else if (contentOnly) {
        wview::drawContentOnly(g_cv, *cw, widgetTheme(*cw));
        cw->dirty = false;
        s_redraw = false;
      } else {
        bool full = s_fullNext || anim || !faceSettled || widgetAnim || needFull;
        s_fullNext = false;
        if (full) render();
        else renderFaceFast();
      }
      s_renderUs = micros() - t0;
    } else {
      frame = false;
    }
  }
  if (frame) {
    int y0, y1;
    g_cv.takeDirty(y0, y1);
    diag::uiStage = "übertragen";
    uint32_t t0 = micros();
    if (y1 > y0) display::flushAsync(g_cv.buffer(), y0, y1);
    diag::frameStats(s_renderUs, micros() - t0, y1 - y0);
  } else {
    diag::uiStage = "leerlauf";
    bool did = false;
    {
      SysLock lock;
      did = prerenderNeighbor();
    }
    if (!did) delay(8);
  }
}

}  // namespace ui
