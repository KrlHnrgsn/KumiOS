#pragma once
// Gemeinsame UI-Bausteine (nur innerhalb von src/ui verwenden)
#include <Arduino.h>
#include <vector>
#include "ui.h"
#include "../gfx/gfx.h"
#include "../gfx/icons.h"
#include "../widgets/widget.h"

namespace ui {

extern Canvas g_cv;

// ---- Mathe / Animation ----
inline float clamp01(float v) { return v < 0 ? 0 : (v > 1 ? 1 : v); }
inline float lerpf(float a, float b, float t) { return a + (b - a) * t; }
inline float easeOut(float t) { t = clamp01(t); return 1 - (1 - t) * (1 - t) * (1 - t); }
inline float easeInOut(float t) { t = clamp01(t); return t < 0.5f ? 4 * t * t * t : 1 - powf(-2 * t + 2, 3) / 2; }
// exponentielles Annähern (bildratenunabhängig)
inline float approach(float cur, float target, float speed, float dt) {
  float k = 1 - expf(-speed * dt);
  return cur + (target - cur) * k;
}

Theme makeTheme(bool light, color_t accent);

// ---- Komponenten ----
enum class BtnStyle : uint8_t { Primary, Secondary, Ghost, Danger };
void drawButton(Canvas& cv, const Rect& r, const char* label, uint32_t icon, BtnStyle st, const Theme& th,
                bool pressed);
void drawSlider(Canvas& cv, const Rect& r, float v, uint32_t icon, const Theme& th);
void drawToggle(Canvas& cv, int x, int y, bool on, const Theme& th);
void drawQr(Canvas& cv, const char* text, int cx, int cy, int size, color_t fg, color_t bg);
void drawIconTile(Canvas& cv, int x, int y, int size, uint32_t icon, const char* fallback, color_t bg, color_t fg);
void formatTime(char* buf, size_t n, bool withSeconds);
void formatDate(char* buf, size_t n, bool longForm);
extern const char* kWeekdays[7];      // Sonntag..Samstag
extern const char* kWeekdaysShort[7];
extern const char* kMonths[12];

// Zeilenumbruch (bricht notfalls auch mitten im Wort)
struct Line { const char* s; size_t n; };
void wrapLines(const char* s, const KFont& f, int width, std::vector<Line>& out);

// ---- Gesicht ----
namespace face {
void update(float dt);
void draw(Canvas& cv, const Theme& th, float cx, float cy, float scale);
void drawPreview(Canvas& cv, const Theme& th, int style, float cx, float cy, float scale);
void poke(int x, int y);          // Antippen
void lookAt(int x, int y, bool active);
void setMood(const String& name, int seconds);
String mood();
void setBaseMood(const String& name);
void setStyle(const String& id, bool animated);
String style();
void autoSwitchTick();
int styleCount();
const char* styleId(int i);
const char* styleLabel(int i);
int styleIndex(const String& id);
}

// ---- Widget-Seiten ----
namespace wview {
void draw(Canvas& cv, Widget& w, int ox, const Theme& th, uint32_t pressedBtn);
Rect contentRect(const Widget& w);
// Liefert Button-Index (1..n) an Position oder 0
int buttonAt(const Widget& w, int x, int y);
Rect buttonRect(const Widget& w, int index);
bool needsAnimation(const Widget& w);
void swipeVertical(Widget& w, int dir);
// Tipp in den Inhalt; true = verarbeitet
bool tapContent(Widget& w, int x, int y);
// Braucht die Seite einen Sekundentakt (Uhr, laufende Stoppuhr)?
bool needsTick(const Widget& w);
void drawContentOnly(Canvas& cv, Widget& w, const Theme& th);  // nur Inhaltsbereich neu
void drawHeader(Canvas& cv, const Widget& w, int ox, const Theme& th);
// Kachel unter den Augen
void drawFaceCard(Canvas& cv, Widget& w, const Rect& r, const Theme& th);
bool canShowOnFace(const Widget& w);
}

}  // namespace ui
