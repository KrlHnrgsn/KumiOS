#include "internal.h"
#include <time.h>
#include "qrcode.h"
#include "../kernel/settings.h"
#include "../kernel/net.h"

namespace ui {

const char* kWeekdays[7] = {"Sonntag", "Montag", "Dienstag", "Mittwoch", "Donnerstag", "Freitag", "Samstag"};
const char* kWeekdaysShort[7] = {"So", "Mo", "Di", "Mi", "Do", "Fr", "Sa"};
const char* kMonths[12] = {"Januar", "Februar", "März", "April", "Mai", "Juni",
                           "Juli", "August", "September", "Oktober", "November", "Dezember"};

static uint32_t luma(color_t c) {
  uint8_t r, g, b;
  colorToRgb(c, r, g, b);
  return (r * 54 + g * 183 + b * 19) >> 8;
}

Theme makeTheme(bool light, color_t accent) {
  Theme t;
  t.light = light;
  if (light) {
    t.bg = rgb(242, 243, 247);
    t.surface = rgb(255, 255, 255);
    t.surface2 = rgb(230, 232, 238);
    t.border = rgb(216, 219, 227);
    t.text = rgb(17, 19, 24);
    t.muted = rgb(92, 99, 114);
    t.faint = rgb(160, 166, 178);
    // zu helle Akzente im hellen Design abdunkeln (Kontrast)
    if (luma(accent) > 150) accent = mixColor(accent, rgb(0, 0, 0), 90);
  } else {
    t.bg = rgb(9, 10, 14);
    t.surface = rgb(23, 25, 32);
    t.surface2 = rgb(35, 38, 48);
    t.border = rgb(44, 48, 60);
    t.text = rgb(243, 245, 249);
    t.muted = rgb(155, 163, 180);
    t.faint = rgb(92, 100, 117);
    if (luma(accent) < 60) accent = mixColor(accent, rgb(255, 255, 255), 110);
  }
  t.accent = accent;
  t.onAccent = luma(accent) > 150 ? rgb(12, 14, 18) : rgb(255, 255, 255);
  t.accentSoft = mixColor(t.bg, accent, light ? 40 : 55);
  t.good = light ? rgb(22, 163, 74) : rgb(74, 222, 128);
  t.warn = light ? rgb(202, 138, 4) : rgb(251, 191, 36);
  t.bad = light ? rgb(220, 38, 38) : rgb(248, 113, 113);
  t.blue = light ? rgb(37, 99, 235) : rgb(96, 165, 250);
  t.teal = light ? rgb(13, 148, 136) : rgb(45, 212, 191);
  t.gray = t.muted;
  return t;
}

void drawButton(Canvas& cv, const Rect& r, const char* label, uint32_t icon, BtnStyle st, const Theme& th,
                bool pressed) {
  color_t bg, fg;
  switch (st) {
    case BtnStyle::Primary: bg = th.accent; fg = th.onAccent; break;
    case BtnStyle::Danger: bg = mixColor(th.surface2, th.bad, 60); fg = th.bad; break;
    case BtnStyle::Ghost: bg = th.bg; fg = th.accent; break;
    default: bg = th.surface2; fg = th.text; break;
  }
  if (pressed) bg = mixColor(bg, th.light ? rgb(0, 0, 0) : rgb(255, 255, 255), 40);
  float inset = pressed ? 1.5f : 0;
  if (st != BtnStyle::Ghost)
    cv.fillRoundRect(r.x + inset, r.y + inset, r.w - 2 * inset, r.h - 2 * inset, (r.h - 2 * inset) / 2, bg);
  const KFont& f = font_bodyb;
  int tw = label ? Canvas::textWidth(label, f) : 0;
  // Icon weglassen, wenn sonst der Text abgeschnitten würde
  if (icon && label && *label && tw + 26 > r.w - 16) icon = 0;
  int iw = icon ? 26 : 0;
  int total = tw + iw;
  if (total > r.w - 16) total = r.w - 16;
  int x = r.x + (r.w - total) / 2;
  int base = r.y + r.h / 2 + 6;
  if (icon) {
    cv.icon(icon, x + 11, r.y + r.h / 2, icons_24, fg);
    x += iw;
  }
  if (label) cv.textFit(x, base, r.w - 16 - iw, label, f, fg);
}

void drawSlider(Canvas& cv, const Rect& r, float v, uint32_t icon, const Theme& th) {
  v = clamp01(v);
  float rad = r.h / 2.0f;
  cv.fillRoundRect(r.x, r.y, r.w, r.h, rad, th.surface2);
  float fw = rad * 2 + (r.w - rad * 2) * v;
  cv.fillRoundRect(r.x, r.y, fw, r.h, rad, th.accent);
  if (icon) {
    // Icon-Farbe passt sich an, je nachdem ob es auf dem Akzent liegt
    color_t ic = fw > 44 ? th.onAccent : th.muted;
    cv.icon(icon, r.x + 26, r.y + r.h / 2, icons_24, ic);
  }
  char b[8];
  snprintf(b, sizeof(b), "%d%%", (int)roundf(v * 100));
  color_t tc = (r.x + fw > r.x + r.w - 50) ? th.onAccent : th.muted;
  cv.text(r.x + r.w - 18, r.y + r.h / 2 + 5, b, font_cap, tc, RIGHT);
}

void drawToggle(Canvas& cv, int x, int y, bool on, const Theme& th) {
  const int w = 50, h = 30;
  cv.fillRoundRect(x, y, w, h, h / 2.0f, on ? th.accent : th.surface2);
  float kx = on ? x + w - h / 2.0f : x + h / 2.0f;
  cv.fillCircle(kx, y + h / 2.0f, h / 2.0f - 3, on ? th.onAccent : (th.light ? rgb(255, 255, 255) : th.muted));
}

void drawQr(Canvas& cv, const char* text, int cx, int cy, int size, color_t fg, color_t bg) {
  struct Ctx { Canvas* cv; int cx, cy, size; color_t fg, bg; };
  static Ctx ctx;
  ctx = {&cv, cx, cy, size, fg, bg};
  esp_qrcode_config_t cfg = ESP_QRCODE_CONFIG_DEFAULT();
  cfg.max_qrcode_version = 10;
  cfg.qrcode_ecc_level = ESP_QRCODE_ECC_MED;
  cfg.display_func = [](esp_qrcode_handle_t q) {
    int n = esp_qrcode_get_size(q);
    int quiet = 2;
    int px = ctx.size / (n + 2 * quiet);
    if (px < 1) px = 1;
    int total = px * (n + 2 * quiet);
    int x0 = ctx.cx - total / 2, y0 = ctx.cy - total / 2;
    ctx.cv->fillRoundRect(x0 - 6, y0 - 6, total + 12, total + 12, 14, ctx.bg);
    for (int y = 0; y < n; y++)
      for (int x = 0; x < n; x++)
        if (esp_qrcode_get_module(q, x, y))
          ctx.cv->fillRect(x0 + (x + quiet) * px, y0 + (y + quiet) * px, px, px, ctx.fg);
  };
  esp_qrcode_generate(&cfg, text);
}

void drawIconTile(Canvas& cv, int x, int y, int size, uint32_t icon, const char* fallback, color_t bg, color_t fg) {
  cv.fillRoundRect(x, y, size, size, size * 0.32f, bg);
  if (icon) {
    cv.icon(icon, x + size / 2, y + size / 2, size >= 52 ? icons_32 : icons_24, fg);
  } else if (fallback && *fallback) {
    const char* p = fallback;
    uint32_t cp = utf8Next(p);
    char buf[5] = {0};
    // erstes Zeichen als Monogramm
    size_t n = p - fallback;
    memcpy(buf, fallback, n < 4 ? n : 4);
    (void)cp;
    for (char* c = buf; *c; c++) *c = toupper(*c);
    cv.text(x + size / 2, y + size / 2 + 8, buf, font_title, fg, CENTER);
  }
}

void formatTime(char* buf, size_t n, bool withSeconds) {
  if (!net::timeValid()) {
    buf[0] = 0;  // keine Uhrzeit bekannt -> nichts anzeigen
    return;
  }
  time_t now = time(nullptr);
  struct tm t;
  localtime_r(&now, &t);
  int h = t.tm_hour;
  if (!g_settings.clock24) {
    h %= 12;
    if (h == 0) h = 12;
  }
  if (withSeconds) snprintf(buf, n, "%d:%02d:%02d", h, t.tm_min, t.tm_sec);
  else snprintf(buf, n, g_settings.clock24 ? "%02d:%02d" : "%d:%02d", h, t.tm_min);
}

void formatDate(char* buf, size_t n, bool longForm) {
  if (!net::timeValid()) {
    snprintf(buf, n, "%s", net::connected() ? "Uhrzeit wird geladen …" : "Offline");
    return;
  }
  time_t now = time(nullptr);
  struct tm t;
  localtime_r(&now, &t);
  if (longForm) snprintf(buf, n, "%s, %d. %s", kWeekdays[t.tm_wday], t.tm_mday, kMonths[t.tm_mon]);
  else snprintf(buf, n, "%s, %d. %s", kWeekdaysShort[t.tm_wday], t.tm_mday, kMonths[t.tm_mon]);
}

void wrapLines(const char* s, const KFont& f, int width, std::vector<Line>& out) {
  out.clear();
  if (!s) return;
  const char* p = s;
  while (*p) {
    const char* start = p;
    const char* lastSpace = nullptr;
    int w = 0;
    const char* q = p;
    while (*q && *q != '\n') {
      const char* r = q;
      uint32_t cp = utf8Next(r);
      const KGlyph* g = fontGlyph(f, cp);
      int adv = g ? g->adv : (f.size / 2);
      if (w + adv > width && q != start) break;
      if (cp == ' ') lastSpace = q;
      w += adv;
      q = r;
    }
    const char* end = q;
    const char* next = q;
    if (*q && *q != '\n') {
      if (lastSpace && lastSpace > start) {
        end = lastSpace;
        next = lastSpace + 1;
      }
    } else if (*q == '\n') {
      next = q + 1;
    }
    out.push_back({start, (size_t)(end - start)});
    p = next;
    if (out.size() > 400) break;
  }
}

}  // namespace ui
