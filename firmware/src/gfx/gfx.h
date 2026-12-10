#pragma once
// KumiOS-Grafik: RGB565-Framebuffer mit Kantenglättung, Alpha und Unicode-Text.
#include <stdint.h>
#include <stddef.h>
#include "font.h"

typedef uint16_t color_t;  // RGB565 (native Byte-Reihenfolge)

constexpr color_t rgb(uint8_t r, uint8_t g, uint8_t b) {
  return (color_t)(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
}
color_t hexColor(const char* s, color_t fallback);  // "#RRGGBB"
color_t mixColor(color_t a, color_t b, uint8_t t);   // t=0 -> a, 255 -> b
void colorToRgb(color_t c, uint8_t& r, uint8_t& g, uint8_t& b);

enum Align : uint8_t { LEFT = 0, CENTER = 1, RIGHT = 2 };

struct Rect {
  int x, y, w, h;
  bool contains(int px, int py) const { return px >= x && py >= y && px < x + w && py < y + h; }
};

class Canvas {
 public:
  bool begin(int w, int h);
  uint16_t* buffer() { return fb_; }
  // Zeichenziel umschalten (z. B. auf einen Seiten-Schnappschuss); liefert das alte Ziel
  uint16_t* setBuffer(uint16_t* b) {
    uint16_t* o = fb_;
    fb_ = b;
    return o;
  }
  int width() const { return w_; }
  int height() const { return h_; }

  // Ursprung (Verschiebung) und Clipping – für Seitenübergänge und Widget-Bereiche
  void setOrigin(int x, int y) { ox_ = x; oy_ = y; }
  int originX() const { return ox_; }
  int originY() const { return oy_; }
  void setClip(int x, int y, int w, int h);  // in Bildschirmkoordinaten
  void resetClip();
  Rect clip() const { return {cx0_, cy0_, cx1_ - cx0_, cy1_ - cy0_}; }

  // Schmutzbereich (Zeilen) für partielles Übertragen
  void takeDirty(int& y0, int& y1);
  void markAllDirty();

  // ---- Grundformen (Koordinaten relativ zum Ursprung) ----
  void fill(color_t c);
  void fillRect(int x, int y, int w, int h, color_t c, uint8_t a = 255);
  void fillRoundRect(float x, float y, float w, float h, float r, color_t c, uint8_t a = 255);
  void strokeRoundRect(float x, float y, float w, float h, float r, float t, color_t c, uint8_t a = 255);
  void fillCircle(float cx, float cy, float r, color_t c, uint8_t a = 255);
  void strokeCircle(float cx, float cy, float r, float t, color_t c, uint8_t a = 255);
  // Bogen: Winkel in Grad, 0 = oben, im Uhrzeigersinn; runde Enden
  void arc(float cx, float cy, float r, float t, float a0, float a1, color_t c, uint8_t a = 255);
  void line(float x0, float y0, float x1, float y1, float t, color_t c, uint8_t a = 255);
  void fillTriangle(float x0, float y0, float x1, float y1, float x2, float y2, color_t c, uint8_t a = 255);
  // Füllt im Rechteck alle Pixel mit nx*x + ny*y > d (Halbebene, geglättet)
  void fillHalfPlane(int x, int y, int w, int h, float nx, float ny, float d, color_t c, uint8_t a = 255);
  void gradientV(int x, int y, int w, int h, color_t top, color_t bottom, uint8_t aTop = 255, uint8_t aBottom = 255);
  void shadow(float x, float y, float w, float h, float r, float spread, color_t c, uint8_t a);

  // Beliebige Form über ein Distanzfeld: sdf(x, y) < 0 = innen. Kantengeglättet.
  template <typename F>
  void fillSDF(int x, int y, int w, int h, F sdf, color_t c, uint8_t a = 255) {
    int x0 = x + ox_, y0 = y + oy_;
    int sy0 = y0 < cy0_ ? cy0_ : y0, sy1 = y0 + h > cy1_ ? cy1_ : y0 + h;
    int sx0 = x0 < cx0_ ? cx0_ : x0, sx1 = x0 + w > cx1_ ? cx1_ : x0 + w;
    for (int py = sy0; py < sy1; py++)
      for (int px = sx0; px < sx1; px++) {
        float d = sdf(px - ox_ + 0.5f, py - oy_ + 0.5f);
        if (d >= 0.5f) continue;
        float cov = d <= -0.5f ? 1.0f : 0.5f - d;
        blendPx(px, py, c, ((uint32_t)(a * cov) + 4) >> 3);
      }
    if (sy1 > sy0) dirty(sy0, sy1);
  }

  // ---- Text (UTF-8). y = Grundlinie. Rückgabe: Breite ----
  int text(int x, int y, const char* s, const KFont& f, color_t c, Align al = LEFT, uint8_t a = 255);
  int textN(int x, int y, const char* s, size_t n, const KFont& f, color_t c, uint8_t a = 255);
  static int textWidth(const char* s, const KFont& f);
  static int textWidthN(const char* s, size_t n, const KFont& f);
  // Umbrechender Text in Box; liefert benötigte Höhe. draw=false nur messen.
  int textBox(int x, int y, int w, const char* s, const KFont& f, color_t c, Align al = LEFT, int lineGap = 4,
              int maxLines = 0, bool draw = true, uint8_t a = 255);
  // Text auf Breite kürzen mit "…"
  int textFit(int x, int y, int w, const char* s, const KFont& f, color_t c, Align al = LEFT, uint8_t a = 255);
  // Icon (Codepoint) zentriert auf (cx, cy)
  void icon(uint32_t cp, int cx, int cy, const KFont& f, color_t c, uint8_t a = 255);

  void pixel(int x, int y, color_t c, uint8_t a = 255);
  void blitRGB565(int x, int y, int w, int h, const uint16_t* src);

 private:
  inline void blendPx(int sx, int sy, color_t c, uint32_t a5);
  inline void spanSolid(int sy, int sx0, int sx1, color_t c, uint32_t a5);
  void drawGlyph(int x, int y, const KGlyph* g, const KFont& f, color_t c, uint8_t a);
  void dirty(int y0, int y1);

  uint16_t* fb_ = nullptr;
  int w_ = 0, h_ = 0;
  int ox_ = 0, oy_ = 0;
  int cx0_ = 0, cy0_ = 0, cx1_ = 0, cy1_ = 0;
  int dy0_ = 0, dy1_ = 0;
};

uint32_t utf8Next(const char*& s);  // dekodiert ein Zeichen und rückt vor
