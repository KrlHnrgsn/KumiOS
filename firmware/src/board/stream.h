#pragma once
// Internetradio und Podcasts: MP3 über HTTP(S) streamen und über den Lautsprecher abspielen.
// Versteht direkte MP3-Streams (inkl. ICY-Titel), Playlists (.m3u/.pls) und Podcast-Feeds (RSS:
// neueste Folge). Podcasts lassen sich pausieren und an derselben Stelle fortsetzen.
#include <Arduino.h>

namespace stream {
enum State : uint8_t { Idle, Connecting, Buffering, Playing, Paused, Error };

struct Info {
  State state = Idle;
  uint32_t owner = 0;      // Widget-Token (0 = System)
  String url;              // wie angefragt
  String name;             // Anzeigename vom Widget
  String station;          // icy-name bzw. Titel des Podcasts
  String title;            // laufender Titel bzw. Folgentitel
  String error;
  String date;             // Podcast: Erscheinungsdatum der Folge („1. Dezember 2026, 21:53 Uhr“)
  bool live = true;        // Radio (true) oder Datei/Podcast (false)
  uint32_t posSec = 0, durSec = 0, kbps = 0, rate = 0;
  uint8_t buffer = 0;      // Füllstand 0..100 %
};

void begin();
bool start(uint32_t owner, const String& url, const String& name, String& err);
void stop();
void pause();    // Podcast: Position bleibt erhalten; Radio: wie stop, aber fortsetzbar
void resume();
Info info();
const char* stateName(State s);
uint32_t owner();
uint32_t changes();  // Zähler: erhöht sich bei jeder Statusänderung (für Redraws/Ereignisse)
}  // namespace stream
