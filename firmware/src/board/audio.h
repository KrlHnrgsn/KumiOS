#pragma once
#include <stdint.h>
#include <stddef.h>

namespace audio {
// Ergebnisse asynchroner Aufträge (werden im UI-Task abgeholt)
struct Result {
  enum Kind : uint8_t { Played, Recorded } kind;
  uint32_t owner;      // Widget-Token (0 = System)
  int16_t* pcm;        // nur bei Recorded (heap_caps, Empfänger gibt frei)
  size_t samples;
  float level;         // 0..1 (RMS)
  const char* err;     // nullptr = ok
};

bool begin();
bool ok();
void setVolume(uint8_t v);  // 0..100
uint8_t volume();

// Asynchron. owner kennzeichnet, wer das Ergebnis bekommt.
bool tone(uint32_t owner, float hz, uint32_t ms);
bool play(uint32_t owner, const int16_t* pcm, size_t samples);  // kopiert die Daten
bool record(uint32_t owner, uint32_t ms);

bool pollResult(Result& r);
void codecWrite(uint8_t reg, uint8_t val);  // Entwicklung: Codec-Register direkt setzen
int codecRead(uint8_t reg);

// Lautsprecher-Erkennung: spielt kurz einen leisen Ton und hört mit dem eingebauten Mikrofon mit.
// 0 = noch unbekannt, 1 = Lautsprecher gefunden, 2 = keiner
void detectSpeaker(uint32_t delayMs = 0);
void setDetectNoAmp(bool v);
uint8_t speakerState();
float detectRatio();
float detectLoud();
float detectQuiet();  // Messwert der letzten Erkennung (für das Entwickler-Protokoll)

// Stream-Wiedergabe (nur für den Stream-Dienst): Gerät belegen, I2S auf die Abtastrate des Streams
// umstellen, PCM (mono) schreiben, wieder freigeben. Ein wartender Ton/eine Aufnahme hat Vorrang:
// streamPreempted() wird dann true und der Stream muss streamRelease() aufrufen.
bool streamAcquire(uint32_t rate, uint32_t waitMs = 50);
void streamWrite(const int16_t* pcm, size_t samples);
void streamRelease();
bool streamPreempted();
// Messwerte der Wiedergabe: Aussetzer (I2S-DMA leergelaufen) und kleinster Füllstand des Stream-Puffers in ms
void streamStats(uint32_t& ovf, uint32_t& minFillMs, bool reset);
}  // namespace audio
