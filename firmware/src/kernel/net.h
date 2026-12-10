#pragma once
#include <Arduino.h>

namespace net {
void begin();
void loop();
bool connected();
bool apActive();
String ip();
String apIp();
String ssid();
int rssi();
String apSsid();
String apPass();
String hostname();
bool timeValid();
// Neue Zugangsdaten übernehmen und verbinden
void connect(const String& ssid, const String& pass);
void startAp();
void stopApIfConnected();
// Asynchroner WLAN-Scan; liefert JSON-Array oder "" solange er läuft
void startScan();
String scanResultJson();
void applyTimezone();
}  // namespace net
