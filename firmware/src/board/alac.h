#pragma once
// Apple-Lossless-Decoder (ALAC) für AirPlay: 16 Bit, 1–2 Kanäle. Reines C++ ohne Arduino-Abhängigkeiten,
// damit er sich auch am Computer testen lässt (tools/alac_test). Nach dem Verfahren des freien ALAC-Formats
// (Rice-Codierung, adaptive LPC-Vorhersage, Stereo-Dekorrelation).
#include <stdint.h>
#include <stddef.h>

namespace alac {

struct Config {
  uint32_t frameLength = 352;  // Abtastwerte je Kanal und Paket (AirPlay: 352)
  uint8_t bitDepth = 16;
  uint8_t pb = 40;             // rice_history_mult
  uint8_t mb = 10;             // rice_initial_history
  uint8_t kb = 14;             // rice_limit
  uint8_t channels = 2;
};

// Liest die Parameter aus der AirPlay-SDP-Zeile „a=fmtp:96 352 0 16 40 10 14 2 255 0 0 44100“
bool parseFmtp(const char* fmtp, Config& c, uint32_t* sampleRate = nullptr);

class Decoder {
 public:
  // Puffer für frameLength Werte je Kanal (int32); muss der Aufrufer bereitstellen (z. B. im PSRAM)
  void begin(const Config& c, int32_t* work /* 4 * frameLength */);
  // Dekodiert ein Paket. out: frames * channels Werte (verschränkt, 16 Bit). Liefert die Anzahl Frames oder -1.
  int decode(const uint8_t* in, size_t len, int16_t* out, size_t outFrames);

 private:
  Config c_;
  int32_t* err_[2] = {nullptr, nullptr};
  int32_t* out_[2] = {nullptr, nullptr};
};

}  // namespace alac
