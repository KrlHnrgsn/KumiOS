#pragma once
#include <Arduino.h>
#include <map>
#include <vector>
#include <ArduinoJson.h>
#include "widget.h"

namespace wm {
void begin(bool safeMode);
void loop();                                   // Ticks, asynchrone Ergebnisse, Speichern
const std::vector<Widget*>& all();
std::vector<Widget*> pages();                  // aktive Widgets in Anzeigereihenfolge
Widget* find(const String& id);

// Installation aus Einzeldateien (widget.json, main.lua, README.md, LICENSE.txt)
String install(const std::map<String, String>& files, String& outId);
// Installation aus ZIP (Store/Deflate, auch mit Daten-Deskriptor)
String installZip(const uint8_t* data, size_t len, String& outId);
bool remove(const String& id);
String setEnabled(const String& id, bool enabled, bool grant);
String setConfig(const String& id, JsonObjectConst values);
void setOrder(const std::vector<String>& ids);

void button(Widget& w, int index);  // 1-basiert
void opened(Widget& w);
void closed(Widget& w);   // Seite verlassen (on_close)
void themeChanged();
void touch(Widget& w, int x, int y, const char* kind);

String readFile(const Widget& w, const char* name);
void toJson(const Widget& w, JsonObject o, bool full);
String listJson();
bool safeMode();
bool hardwareOk(const Widget& w);   // nötige Hardware (z. B. Lautsprecher) vorhanden?
bool speakerAvailable();
}  // namespace wm
