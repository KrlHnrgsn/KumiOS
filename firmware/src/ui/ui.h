#pragma once
#include <Arduino.h>
#include "../gfx/gfx.h"

struct Widget;

namespace ui {

struct Theme {
  bool light;
  color_t bg, surface, surface2, border, text, muted, faint;
  color_t accent, onAccent, accentSoft;
  color_t good, warn, bad, blue, teal, gray;
};

void begin();
void loop();

const Theme& theme();                  // Systemdesign
Theme widgetTheme(const Widget& w);    // Design einer Widget-Seite
bool isLight();
Canvas& canvas();

void requestRedraw();
void toast(const String& text, uint32_t icon = 0);
void setMood(const String& name, int seconds);
String mood();
void openWidget(const String& id);  // "face" = Gesicht
void widgetsChanged();
void settingsChanged();
void wake();

// Entwickler: Gesten einspeisen (tap, hold, swipe) – für Tests über USB/WLAN
void injectGesture(const String& kind, int x, int y, int x2, int y2, int ms);
// Gesichtsstil von außen (Web) setzen
void faceSettingsChanged();

// Entwicklung: aktuelle Seite in einen Schattenpuffer zeichnen und Zeit messen
uint32_t benchPage(uint32_t& luaUs);
extern volatile uint32_t g_luaDrawUs;

// Text-Paginierung für kumiki.text – liefert Seitenzahl
int paginate(Widget& w);

// Zeichenkontext für ui.* (nur während on_draw gültig)
struct DrawCtx {
  Canvas* cv;
  Rect area;          // Inhaltsbereich (Bildschirmkoordinaten ohne Seitenversatz)
  const Theme* th;
  bool active;
};
DrawCtx& drawCtx();

}  // namespace ui
