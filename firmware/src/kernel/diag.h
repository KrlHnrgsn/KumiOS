#pragma once
// Diagnose: Entwickler-Protokoll, Herzschlag, Hänger-Erkennung, serielle Konsole
#include <Arduino.h>

namespace diag {
void begin();                       // nach Serial.begin()
void log(const char* fmt, ...);     // Serial + Ringpuffer (abrufbar über /api/debug/log)
String logJson();                   // Ringpuffer als JSON-Array
void setVerbose(bool on);
bool verbose();

// Messwerte aus der UI-Schleife
extern volatile const char* uiStage;
extern volatile uint32_t uiLoops;
void frameStats(uint32_t renderUs, uint32_t flushUs, int rows);

// Absturz-Info vom letzten Start
const char* lastReset();
bool crashLoop();                   // mehrere Abstürze hintereinander -> abgesicherter Modus
}  // namespace diag
