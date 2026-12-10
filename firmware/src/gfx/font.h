#pragma once
#include <stdint.h>

// 4-Bit-Antialiasing-Glyphen (erzeugt von tools/fontgen.py)
struct KGlyph {
  uint32_t off;   // Offset im Bitmap-Blob
  uint8_t w, h;   // Glyphengröße
  int8_t x, y;    // Versatz relativ zur Grundlinie (y negativ = nach oben)
  uint8_t adv;    // Vorschub
};

struct KFont {
  const uint8_t* bmp;
  const KGlyph* glyphs;
  const uint32_t* cps;   // sortierte Codepoints
  uint16_t count;
  uint8_t size;
  uint8_t lineH;
  int8_t ascent;
  int8_t descent;
};

struct KIconName {
  const char* name;
  uint32_t cp;
};

extern const KFont font_cap, font_body, font_bodyb, font_title, font_h1, font_big, font_num, font_huge;
extern const KFont icons_24, icons_32, icons_64;

const KGlyph* fontGlyph(const KFont& f, uint32_t cp);
uint32_t iconByName(const char* name);  // 0 wenn unbekannt
