#pragma once
#include <stdint.h>

namespace touch {
struct Point {
  bool down;
  int16_t x, y;
};
bool begin();
// Liest den aktuellen Zustand (Polling, ~60 Hz aufrufen).
Point read();
bool ok();
}  // namespace touch
