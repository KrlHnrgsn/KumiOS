// Touch-Controller im ST77922-Paket (Sitronix, I2C 0x55, 16-Bit-Registeradressen).
// Registerkarte wie ESPHome "st7123":
//   0x0001 Status (untere 4 Bit 0 = bereit) · 0x0009 max. Punkte
//   0x0010 Info (Bit 3 = neue Koordinaten)  · 0x0014 Punktdaten, 7 Byte/Punkt
#include "touch.h"
#include <Arduino.h>
#include <Wire.h>
#include "../config.h"

namespace touch {
namespace {
bool s_ok = false;
uint8_t s_max = 5;
Point s_last = {false, 0, 0};
uint32_t s_lastReport = 0;

bool readReg(uint16_t reg, uint8_t* buf, size_t len) {
  Wire.beginTransmission(TOUCH_ADDR);
  Wire.write((uint8_t)(reg >> 8));
  Wire.write((uint8_t)(reg & 0xFF));
  if (Wire.endTransmission(false) != 0) return false;
  size_t n = Wire.requestFrom((uint16_t)TOUCH_ADDR, (size_t)len, true);
  if (n != len) return false;
  for (size_t i = 0; i < len; i++) buf[i] = Wire.read();
  return true;
}
}  // namespace

bool begin() {
  pinMode(PIN_TP_INT, INPUT_PULLUP);
  pinMode(PIN_TP_RST, OUTPUT);
  digitalWrite(PIN_TP_RST, HIGH);
  delay(5);
  digitalWrite(PIN_TP_RST, LOW);
  delay(20);
  digitalWrite(PIN_TP_RST, HIGH);
  delay(120);

  uint8_t st = 0xFF;
  uint32_t t0 = millis();
  bool ack = false;
  while (millis() - t0 < 600) {
    if (readReg(0x0001, &st, 1)) {
      ack = true;
      if ((st & 0x0F) == 0) break;
    }
    delay(10);
  }
  if (!ack) {
    s_ok = false;
    return false;
  }
  uint8_t mt = 0;
  if (readReg(0x0009, &mt, 1) && mt > 0 && mt <= 10) s_max = mt;
  s_ok = true;
  return true;
}

bool ok() { return s_ok; }

Point read() {
  if (!s_ok) return {false, 0, 0};
  uint32_t now = millis();
  uint8_t info = 0;
  if (readReg(0x0010, &info, 1) && (info & 0x08)) {
    uint8_t buf[7 * 10];
    if (readReg(0x0014, buf, 7 * s_max)) {
      bool found = false;
      for (uint8_t i = 0; i < s_max; i++) {
        const uint8_t* p = &buf[i * 7];
        if (!(p[0] & 0x80)) continue;
        int x = ((p[0] & 0x3F) << 8) | p[1];
        int y = ((p[2] & 0x3F) << 8) | p[3];
        if (x >= LCD_W) x = LCD_W - 1;
        if (y >= LCD_H) y = LCD_H - 1;
        s_last = {true, (int16_t)x, (int16_t)y};
        found = true;
        break;
      }
      if (!found) s_last.down = false;
      s_lastReport = now;
    }
  } else if (s_last.down && now - s_lastReport > 120) {
    s_last.down = false;  // keine frischen Daten mehr -> Finger gehoben
  }
  return s_last;
}

}  // namespace touch
