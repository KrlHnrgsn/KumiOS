#pragma once
#include <Arduino.h>
#include <string>
#include <vector>
#include <utility>

namespace httpq {
struct Result {
  uint32_t token;
  uint8_t kind;   // 0 = Anfrage (on_http), 1 = Podcast-Feed (on_podcast)
  int status;
  char* body;     // heap_caps (PSRAM), Empfänger gibt mit free() frei
  size_t len;
  char err[64];   // leer = ok
};

void begin();
// Reiht eine Anfrage ein. Headers als (Name, Wert)-Paare.
bool enqueue(uint32_t token, const String& method, const String& url, const std::string& body,
             const std::vector<std::pair<String, String>>& headers, String& err);
// Podcast-Feed laden und die Folgen herausziehen (Weiterleitungen erlaubt, auch http://).
// Ergebnis (kind = 1): body = Datensätze, getrennt durch \x1e, Felder durch \x1f:
//   erster Datensatz: Feed-Adresse, Titel des Podcasts; danach je Folge: id, Titel, Datum, Adresse, Dauer (s)
bool enqueueFeed(uint32_t token, const String& url, String& err);
constexpr int FEED_MAX_EPISODES = 100;
bool poll(Result& r);
}  // namespace httpq
