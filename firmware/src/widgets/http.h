#pragma once
#include <Arduino.h>
#include <string>
#include <vector>
#include <utility>

namespace httpq {
struct Result {
  uint32_t token;
  int status;
  char* body;     // heap_caps (PSRAM), Empfänger gibt mit free() frei
  size_t len;
  char err[64];   // leer = ok
};

void begin();
// Reiht eine Anfrage ein. Headers als (Name, Wert)-Paare.
bool enqueue(uint32_t token, const String& method, const String& url, const std::string& body,
             const std::vector<std::pair<String, String>>& headers, String& err);
bool poll(Result& r);
}  // namespace httpq
