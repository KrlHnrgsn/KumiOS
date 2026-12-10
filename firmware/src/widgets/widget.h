#pragma once
// KumiOS-Widgets: Datenmodell.
// Kompatibel zum Kumiki-Widgetformat (Schema 1 = JSON-Seite, Schema 2 = Lua-Programm),
// erweitert um KumiOS-Funktionen (Icons, eigene Zeichenfläche, Speicher, mehr Buttons).
#include <Arduino.h>
#include <vector>
#include <map>
#include "../gfx/gfx.h"

struct lua_State;

struct WButton {
  String label;
  String op;      // Schema 1: add|set|reset|toggle|prevMonth|nextMonth|thisMonth
  long value = 0;
  int to = -1;    // flow: Zielschritt
  String icon;    // KumiOS: optionales Icon
};

struct WSetting {
  String key, label, type;  // text|secret|boolean|number|select|date|list
  String def;
  bool hasDef = false;
  double min = -1e9, max = 1e9;
  std::vector<String> options;
  std::vector<String> columns;  // list: Spaltenüberschriften (1–4)
  int maxItems = 20;            // list: höchstens so viele Einträge
  String search;                // list: "audio" = Weboberfläche bietet Sender-/Podcast-Suche an
};

// list-Werte werden als Text gespeichert: Einträge durch '\n', Spalten durch '\t' getrennt
inline void listRows(const String& v, std::vector<std::vector<String>>& out) {
  out.clear();
  int start = 0;
  while (start <= (int)v.length()) {
    int nl = v.indexOf('\n', start);
    if (nl < 0) nl = v.length();
    String line = v.substring(start, nl);
    if (line.length()) {
      std::vector<String> cells;
      int c0 = 0;
      for (;;) {
        int tab = line.indexOf('\t', c0);
        cells.push_back(line.substring(c0, tab < 0 ? line.length() : tab));
        if (tab < 0) break;
        c0 = tab + 1;
      }
      out.push_back(cells);
    }
    start = nl + 1;
  }
}

struct WStep {
  String text;
  std::vector<WButton> next;
};

struct WTile {
  String color, title, status, context, ident;
};

enum class WSource : uint8_t { Script, Text, Time, Date, Calendar, Counter, Stopwatch, Flow };
enum class WView : uint8_t { None, Show, Text, Card, Grid };

struct Widget {
  // ---- Manifest ----
  int schema = 1;
  String id, name, version, subtitle, theme, accentHex, lightAccentHex;
  String iconName, description, author;
  WSource src = WSource::Text;
  String displayText;
  long initial = 0;
  std::vector<WButton> buttons;
  std::vector<WButton> baseButtons;  // aus dem Manifest (kumiki.buttons kann buttons ändern)
  std::vector<WStep> steps;
  std::vector<WSetting> settings;
  std::vector<String> hosts;
  bool wantMic = false, wantSpeaker = false;
  bool needSpeaker = false, needMic = false;  // "requires": nur anzeigen, wenn vorhanden
  uint32_t codeHash = 0;
  size_t codeSize = 0;

  // ---- Konfiguration (persistiert) ----
  bool enabled = false;
  bool granted = false;
  std::map<String, String> values;

  // ---- Laufzeit ----
  lua_State* L = nullptr;
  uint32_t token = 0;     // eindeutig pro Laufzeit-Instanz (für asynchrone Ergebnisse)
  size_t mem = 0;
  String error;
  uint8_t errorCount = 0;
  uint32_t errorAt = 0;
  bool halted = false;
  bool hasDraw = false, hasTouch = false, animate = false;
  bool hasFace = false;              // on_face() vorhanden
  String faceTitle, faceValue, faceIcon;  // kumiki.face(…)
  bool faceData = false;
  uint8_t pendingHttp = 0;
  bool feedBusy = false;                // kumiki.podcast läuft
  std::vector<uint32_t> okUrls;         // Folgen-Adressen aus Podcast-Feeds der Einstellungen (FNV-1a), dürfen streamen
  uint32_t lastTick = 0;
  bool dirty = true;
  bool buttonsChanged = true;  // Buttons neu zeichnen (sonst reicht der Inhaltsbereich)

  // ---- Anzeige (Schema 2) ----
  WView view = WView::None;
  String show;
  String text;
  int textSize = 2, textPage = 1, textPages = 1;
  std::vector<float> plot;
  std::vector<String> card;
  String gridTitle;
  std::vector<WTile> grid;
  int gridPage = 0;

  // ---- Zustand (Schema 1) ----
  long counter = 0;
  bool swRunning = false;
  uint32_t swStart = 0, swAccum = 0;
  int calOffset = 0;
  int step = 0;

  // ---- Widget-Speicher (kumiki.save / kumiki.load) ----
  std::map<String, String> data;
  bool dataDirty = false;

  // ---- Protokoll für Entwickler ----
  std::vector<String> log;
  void addLog(const String& s);

  bool isScript() const { return schema == 2; }
  bool faceCapable() const { return hasFace || faceData; }
  bool needsGrant() const { return !hosts.empty() || wantMic || wantSpeaker; }
  String dir() const { return "/w/" + id; }
  color_t accent(bool lightTheme) const;
  bool followsSystemTheme() const { return theme == "system"; }
};
