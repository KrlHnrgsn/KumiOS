#pragma once
#include <stdint.h>

namespace display {
// Initialisiert QSPI-Bus, ST77922 und Hintergrundbeleuchtung (aus).
bool begin();
// Überträgt Zeilen [y0, y1) des Framebuffers (320 px breit, RGB565 big-endian) – blockierend.
void flush(const uint16_t* fb, int y0, int y1);
// Asynchron: kopiert die Zeilen und überträgt sie im Hintergrund (Kern 0)
bool beginAsync();
void flushAsync(const uint16_t* fb, int y0, int y1);
void waitIdle();
// 0..255
void setBacklight(uint8_t level);
uint8_t backlight();
void sleep(bool on);
// Power-Mode-Register des Panels (0x9C = an); testReset() simuliert ein kalt gestartetes Panel
uint8_t status();
void testReset();
}  // namespace display
