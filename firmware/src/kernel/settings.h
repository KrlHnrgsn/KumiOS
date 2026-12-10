#pragma once
#include <Arduino.h>

// Persistente Systemeinstellungen (NVS)
struct Settings {
  String deviceName = "KumiOS";
  String wifiSsid;
  String wifiPass;
  String tz = "CET-1CEST,M3.5.0,M10.5.0/3";  // Europa/Berlin
  String tzName = "Europe/Berlin";
  String accent = "#7AA2FF";                  // Akzent-/Augenfarbe
  String theme = "dark";                      // dark | light | auto
  String webPassword;                         // leer = kein Passwort
  uint8_t brightness = 70;                    // 0..100
  uint8_t volume = 60;                        // 0..100
  bool sounds = true;                         // Systemtöne (Timer etc.)
  bool nightMode = true;                      // nachts gedimmt + schläfriges Gesicht
  uint8_t nightFrom = 22, nightTo = 7;
  uint8_t returnMinutes = 5;                  // zurück zum Gesicht nach X min (0 = nie)
  bool clock24 = true;
  bool showSeconds = false;
  String order;                               // Widget-Reihenfolge, kommagetrennt
  // Gesicht
  String faceStyle = "klassisch";             // aktueller Stil
  uint8_t faceAuto = 0;                       // 0 aus, 1 alle 10 min, 2 stündlich, 3 täglich
  uint16_t faceSet = 0xFFFF;                  // Bitmaske: Stile im automatischen Wechsel
  String faceMood = "auto";                   // Grundstimmung
  String faceWidgets;                         // Widgets unter den Augen (max. 2, kommagetrennt)
  bool faceClock = true;                      // Uhrzeit unter den Augen
  bool reduceMotion = false;                  // Bewegung reduzieren (keine Animationen/Effekte)
  bool airplay = true;                        // als AirPlay-Lautsprecher erreichbar
  uint8_t speaker = 0;                        // Lautsprecher: 0 = automatisch erkennen, 1 = vorhanden, 2 = keiner
  uint8_t setupDone = 0;

  void load();
  void save();
  void factoryReset();
};

extern Settings g_settings;
