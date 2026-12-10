#include "gfx.h"
#include <math.h>
#include <string.h>
#include <stdlib.h>
#include <ctype.h>
#include "esp_heap_caps.h"
#include "fonts_data.h"

// Framebuffer liegt in Big-Endian-Reihenfolge vor (so erwartet das Panel die Daten).
static inline uint16_t sw(uint16_t v) { return (uint16_t)((v >> 8) | (v << 8)); }

static inline uint16_t blend565(uint16_t bg, uint16_t fg, uint32_t a5) {
  uint32_t f = (fg | ((uint32_t)fg << 16)) & 0x07E0F81F;
  uint32_t b = (bg | ((uint32_t)bg << 16)) & 0x07E0F81F;
  uint32_t r = ((f * a5 + b * (32 - a5)) >> 5) & 0x07E0F81F;
  return (uint16_t)(r | (r >> 16));
}

static inline float clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }

color_t hexColor(const char* s, color_t fb) {
  if (!s) return fb;
  if (*s == '#') s++;
  if (strlen(s) < 6) return fb;
  char* end;
  char buf[7];
  memcpy(buf, s, 6);
  buf[6] = 0;
  unsigned long v = strtoul(buf, &end, 16);
  if (*end) return fb;
  return rgb((v >> 16) & 0xFF, (v >> 8) & 0xFF, v & 0xFF);
}

color_t mixColor(color_t a, color_t b, uint8_t t) { return blend565(a, b, ((uint32_t)t + 4) >> 3); }

void colorToRgb(color_t c, uint8_t& r, uint8_t& g, uint8_t& b) {
  r = ((c >> 11) & 0x1F) * 255 / 31;
  g = ((c >> 5) & 0x3F) * 255 / 63;
  b = (c & 0x1F) * 255 / 31;
}

uint32_t utf8Next(const char*& s) {
  const uint8_t* p = (const uint8_t*)s;
  uint32_t c = *p;
  if (c < 0x80) {
    s += 1;
    return c;
  }
  int n = 0;
  if ((c & 0xE0) == 0xC0) { c &= 0x1F; n = 1; }
  else if ((c & 0xF0) == 0xE0) { c &= 0x0F; n = 2; }
  else if ((c & 0xF8) == 0xF0) { c &= 0x07; n = 3; }
  else { s += 1; return 0xFFFD; }
  for (int i = 1; i <= n; i++) {
    if ((p[i] & 0xC0) != 0x80) { s += i; return 0xFFFD; }
    c = (c << 6) | (p[i] & 0x3F);
  }
  s += n + 1;
  return c;
}

const KGlyph* fontGlyph(const KFont& f, uint32_t cp) {
  int lo = 0, hi = f.count - 1;
  while (lo <= hi) {
    int mid = (lo + hi) >> 1;
    uint32_t v = f.cps[mid];
    if (v == cp) return &f.glyphs[mid];
    if (v < cp) lo = mid + 1;
    else hi = mid - 1;
  }
  return nullptr;
}

uint32_t iconByName(const char* name) {
  if (!name) return 0;
  for (int i = 0; i < kIconNameCount; i++)
    if (strcmp(kIconNames[i].name, name) == 0) return kIconNames[i].cp;
  return 0;
}

// ---------------------------------------------------------------------------
bool Canvas::begin(int w, int h) {
  w_ = w;
  h_ = h;
  fb_ = (uint16_t*)heap_caps_aligned_alloc(64, (size_t)w * h * 2, MALLOC_CAP_SPIRAM);
  if (!fb_) fb_ = (uint16_t*)heap_caps_malloc((size_t)w * h * 2, MALLOC_CAP_8BIT);
  if (!fb_) return false;
  memset(fb_, 0, (size_t)w * h * 2);
  resetClip();
  markAllDirty();
  return true;
}

void Canvas::setClip(int x, int y, int w, int h) {
  cx0_ = x < 0 ? 0 : x;
  cy0_ = y < 0 ? 0 : y;
  cx1_ = x + w > w_ ? w_ : x + w;
  cy1_ = y + h > h_ ? h_ : y + h;
  if (cx1_ < cx0_) cx1_ = cx0_;
  if (cy1_ < cy0_) cy1_ = cy0_;
}

void Canvas::resetClip() {
  cx0_ = cy0_ = 0;
  cx1_ = w_;
  cy1_ = h_;
}

void Canvas::dirty(int y0, int y1) {
  if (y0 < dy0_) dy0_ = y0;
  if (y1 > dy1_) dy1_ = y1;
}

void Canvas::markAllDirty() {
  dy0_ = 0;
  dy1_ = h_;
}

void Canvas::takeDirty(int& y0, int& y1) {
  y0 = dy0_ < 0 ? 0 : dy0_;
  y1 = dy1_ > h_ ? h_ : dy1_;
  dy0_ = h_;
  dy1_ = 0;
}

inline void Canvas::blendPx(int sx, int sy, color_t c, uint32_t a5) {
  if (sx < cx0_ || sx >= cx1_ || sy < cy0_ || sy >= cy1_ || a5 == 0) return;
  uint16_t* p = fb_ + sy * w_ + sx;
  if (a5 >= 32) *p = sw(c);
  else *p = sw(blend565(sw(*p), c, a5));
}

inline void Canvas::spanSolid(int sy, int sx0, int sx1, color_t c, uint32_t a5) {
  if (sy < cy0_ || sy >= cy1_) return;
  if (sx0 < cx0_) sx0 = cx0_;
  if (sx1 > cx1_) sx1 = cx1_;
  if (sx1 <= sx0 || a5 == 0) return;
  uint16_t* p = fb_ + sy * w_ + sx0;
  int n = sx1 - sx0;
  if (a5 >= 32) {
    uint16_t v = sw(c);
    // 32-Bit-Schreibzugriffe wo möglich
    if (((uintptr_t)p & 2) && n) { *p++ = v; n--; }
    uint32_t vv = v | ((uint32_t)v << 16);
    uint32_t* q = (uint32_t*)p;
    for (int i = 0; i < (n >> 1); i++) q[i] = vv;
    if (n & 1) p[n - 1] = v;
  } else {
    for (int i = 0; i < n; i++) p[i] = sw(blend565(sw(p[i]), c, a5));
  }
}

static inline uint32_t a8to5(uint8_t a) { return ((uint32_t)a + 4) >> 3; }

void Canvas::pixel(int x, int y, color_t c, uint8_t a) {
  x += ox_;
  y += oy_;
  blendPx(x, y, c, a8to5(a));
  dirty(y, y + 1);
}

void Canvas::fill(color_t c) {
  int x0 = cx0_, x1 = cx1_;
  for (int y = cy0_; y < cy1_; y++) spanSolid(y, x0, x1, c, 32);
  dirty(cy0_, cy1_);
}

void Canvas::fillRect(int x, int y, int w, int h, color_t c, uint8_t a) {
  x += ox_;
  y += oy_;
  int y0 = y < cy0_ ? cy0_ : y, y1 = y + h > cy1_ ? cy1_ : y + h;
  uint32_t a5 = a8to5(a);
  for (int yy = y0; yy < y1; yy++) spanSolid(yy, x, x + w, c, a5);
  if (y1 > y0) dirty(y0, y1);
}

// Abgerundetes Rechteck über Distanzfeld je Zeile; Mittelteil als Vollspanne
void Canvas::fillRoundRect(float x, float y, float w, float h, float r, color_t c, uint8_t a) {
  if (w <= 0 || h <= 0) return;
  x += ox_;
  y += oy_;
  r = clampf(r, 0, fminf(w, h) * 0.5f);
  int iy0 = (int)floorf(y), iy1 = (int)ceilf(y + h);
  if (iy0 < cy0_) iy0 = cy0_;
  if (iy1 > cy1_) iy1 = cy1_;
  int ix0 = (int)floorf(x), ix1 = (int)ceilf(x + w);
  const float A = (float)a;
  for (int py = iy0; py < iy1; py++) {
    float fy = py + 0.5f;
    // vertikale Abdeckung (für Ober-/Unterkante)
    float vcov = clampf(fminf(fy - y + 0.5f, y + h - fy + 0.5f), 0, 1);
    float dyc = 0;
    if (fy < y + r) dyc = y + r - fy;
    else if (fy > y + h - r) dyc = fy - (y + h - r);
    if (dyc <= 0) {
      // gerader Mittelteil: nur linke/rechte Kante glätten
      // voll gedeckter Bereich analytisch: px >= x und px + 1 <= x + w
      int s0 = (int)ceilf(x), s1 = (int)floorf(x + w);
      if (vcov < 0.999f || s1 <= s0) s0 = s1 = ix1;
      for (int px = ix0; px < ix1; px++) {
        if (px == s0) {
          spanSolid(py, s0, s1, c, a8to5(a));
          px = s1 - 1;  // s1 > s0 -> Fortschritt garantiert
          continue;
        }
        float fx = px + 0.5f;
        float cov = clampf(fminf(fx - x + 0.5f, x + w - fx + 0.5f), 0, 1) * vcov;
        if (cov > 0) blendPx(px, py, c, a8to5((uint8_t)(A * cov)));
      }
      continue;
    }
    // Eckbereich
    float inner = r - 0.5f > dyc ? sqrtf((r - 0.5f) * (r - 0.5f) - dyc * dyc) : -1;
    float lx = x + r, rx = x + w - r;  // Kreismittelpunkte
    int solid0 = inner >= 0 ? (int)ceilf(lx - inner) : 0x7fff;
    int solid1 = inner >= 0 ? (int)floorf(rx + inner) : -0x7fff;
    for (int px = ix0; px < ix1; px++) {
      if (px >= solid0 && px < solid1) {
        spanSolid(py, px, solid1, c, a8to5(a));
        px = solid1 - 1;
        continue;
      }
      float fx = px + 0.5f;
      float dx = 0;
      if (fx < lx) dx = lx - fx;
      else if (fx > rx) dx = fx - rx;
      float d = sqrtf(dx * dx + dyc * dyc);
      float cov = clampf(r - d + 0.5f, 0, 1);
      if (cov > 0) blendPx(px, py, c, a8to5((uint8_t)(A * cov)));
    }
  }
  if (iy1 > iy0) dirty(iy0, iy1);
}

void Canvas::strokeRoundRect(float x, float y, float w, float h, float r, float t, color_t c, uint8_t a) {
  x += ox_;
  y += oy_;
  r = clampf(r, 0, fminf(w, h) * 0.5f);
  int iy0 = (int)floorf(y) - 1, iy1 = (int)ceilf(y + h) + 1;
  int ix0 = (int)floorf(x) - 1, ix1 = (int)ceilf(x + w) + 1;
  if (iy0 < cy0_) iy0 = cy0_;
  if (iy1 > cy1_) iy1 = cy1_;
  float hx = w * 0.5f, hy = h * 0.5f, mx = x + hx, my = y + hy;
  for (int py = iy0; py < iy1; py++) {
    float qy = fabsf(py + 0.5f - my) - (hy - r);
    for (int px = ix0; px < ix1; px++) {
      float qx = fabsf(px + 0.5f - mx) - (hx - r);
      float ox = fmaxf(qx, 0), oy = fmaxf(qy, 0);
      float sd = sqrtf(ox * ox + oy * oy) + fminf(fmaxf(qx, qy), 0) - r;  // <0 innen
      float cov = clampf(0.5f - fabsf(sd + t * 0.5f) + t * 0.5f, 0, 1);
      if (cov > 0) blendPx(px, py, c, a8to5((uint8_t)(a * cov)));
    }
  }
  if (iy1 > iy0) dirty(iy0, iy1);
}

void Canvas::fillCircle(float cx, float cy, float r, color_t c, uint8_t a) {
  if (r <= 0) return;
  cx += ox_;
  cy += oy_;
  int iy0 = (int)floorf(cy - r - 1), iy1 = (int)ceilf(cy + r + 1);
  if (iy0 < cy0_) iy0 = cy0_;
  if (iy1 > cy1_) iy1 = cy1_;
  float ro = r + 0.5f, ri = r - 0.5f;
  for (int py = iy0; py < iy1; py++) {
    float dy = py + 0.5f - cy;
    if (fabsf(dy) >= ro) continue;
    float outer = sqrtf(ro * ro - dy * dy);
    float inner = (ri > 0 && fabsf(dy) < ri) ? sqrtf(ri * ri - dy * dy) : 0;
    int ox0 = (int)floorf(cx - outer), ox1 = (int)ceilf(cx + outer);
    int is0 = inner > 0 ? (int)ceilf(cx - inner) : 0x7fff, is1 = inner > 0 ? (int)floorf(cx + inner) : -0x7fff;
    for (int px = ox0; px < ox1; px++) {
      if (px >= is0 && px < is1) {
        spanSolid(py, px, is1, c, a8to5(a));
        px = is1 - 1;
        continue;
      }
      float dx = px + 0.5f - cx;
      float cov = clampf(r - sqrtf(dx * dx + dy * dy) + 0.5f, 0, 1);
      if (cov > 0) blendPx(px, py, c, a8to5((uint8_t)(a * cov)));
    }
  }
  if (iy1 > iy0) dirty(iy0, iy1);
}

void Canvas::strokeCircle(float cx, float cy, float r, float t, color_t c, uint8_t a) {
  arc(cx, cy, r, t, 0, 360, c, a);
}

void Canvas::arc(float cx, float cy, float r, float t, float a0, float a1, color_t c, uint8_t a) {
  if (a1 < a0) { float tmp = a0; a0 = a1; a1 = tmp; }
  float sweep = a1 - a0;
  bool full = sweep >= 359.99f;
  cx += ox_;
  cy += oy_;
  const float ht = t * 0.5f;
  const float ro = r + ht + 1, ri = r - ht - 1;          // Suchbereich inkl. Kantenglättung
  const float so = r + ht - 0.5f, si = r - ht + 0.5f;    // voll gedeckter Kern
  int iy0 = (int)floorf(cy - ro), iy1 = (int)ceilf(cy + ro);
  if (iy0 < cy0_) iy0 = cy0_;
  if (iy1 > cy1_) iy1 = cy1_;
  const float D2R = (float)M_PI / 180.0f;
  // Winkeltest ohne atan2: Richtungsvektoren von Anfang und Ende (0° = oben, im Uhrzeigersinn)
  float sx0 = sinf(a0 * D2R), sy0 = -cosf(a0 * D2R), sx1 = sinf(a1 * D2R), sy1 = -cosf(a1 * D2R);
  bool small = sweep <= 180.0f;
  auto inWedge = [&](float dx, float dy) {
    if (full) return true;
    // im Uhrzeigersinn (y nach unten): cross(a, p) = a.x*p.y - a.y*p.x >= 0 heißt "p liegt nach a"
    bool afterStart = sx0 * dy - sy0 * dx >= 0;
    bool beforeEnd = dx * sy1 - dy * sx1 >= 0;
    return small ? (afterStart && beforeEnd) : (afterStart || beforeEnd);
  };
  float e0x = cx + r * sx0, e0y = cy + r * sy0, e1x = cx + r * sx1, e1y = cy + r * sy1;
  const uint32_t aFull = a8to5(a);
  for (int py = iy0; py < iy1; py++) {
    float dy = py + 0.5f - cy;
    float dy2 = dy * dy;
    if (dy2 > ro * ro) continue;
    float xo = sqrtf(ro * ro - dy2);
    float xi = (ri > 0 && dy2 < ri * ri) ? sqrtf(ri * ri - dy2) : 0;
    // voll gedeckte Spannen (nur Vollkreis): ohne Wurzel pro Pixel
    float ko = so * so > dy2 ? sqrtf(so * so - dy2) : -1;
    float ki = (si > 0 && si * si > dy2) ? sqrtf(si * si - dy2) : 0;
    int segs[2][2] = {{(int)floorf(cx - xo), (int)ceilf(cx - xi)}, {(int)floorf(cx + xi), (int)ceilf(cx + xo)}};
    if (xi <= 0) segs[0][1] = segs[1][0] = segs[0][0];
    for (int sgi = 0; sgi < 2; sgi++) {
      int sxa = segs[sgi][0], sxb = segs[sgi][1];
      if (sxa < cx0_) sxa = cx0_;
      if (sxb > cx1_) sxb = cx1_;
      for (int px = sxa; px < sxb; px++) {
        float dx = px + 0.5f - cx;
        if (full && ko > 0) {
          // innerhalb des Kerns? -> ganze Spanne am Stück
          int k0 = (int)ceilf(cx + (dx < 0 ? -ko : ki) - 0.5f), k1 = (int)floorf(cx + (dx < 0 ? -ki : ko) - 0.5f);
          if (px >= k0 && px <= k1 && k1 >= k0) {
            spanSolid(py, px, k1 + 1, c, aFull);
            px = k1;
            continue;
          }
        }
        float d2 = dx * dx + dy2;
        if (d2 > ro * ro || (ri > 0 && d2 < ri * ri)) continue;
        float cov = 0;
        if (inWedge(dx, dy)) {
          if (d2 >= si * si && d2 <= so * so) cov = 1;
          else cov = clampf(ht - fabsf(sqrtf(d2) - r) + 0.5f, 0, 1);
        }
        if (!full && cov < 1) {
          // runde Enden
          float fx = px + 0.5f, fy = py + 0.5f;
          float q0 = (fx - e0x) * (fx - e0x) + (fy - e0y) * (fy - e0y);
          float q1 = (fx - e1x) * (fx - e1x) + (fy - e1y) * (fy - e1y);
          float qm = fminf(q0, q1);
          if (qm < (ht + 1) * (ht + 1)) cov = fmaxf(cov, clampf(ht - sqrtf(qm) + 0.5f, 0, 1));
        }
        if (cov > 0) blendPx(px, py, c, cov >= 1 ? aFull : a8to5((uint8_t)(a * cov)));
      }
    }
  }
  if (iy1 > iy0) dirty(iy0, iy1);
}

void Canvas::line(float x0, float y0, float x1, float y1, float t, color_t c, uint8_t a) {
  x0 += ox_; y0 += oy_; x1 += ox_; y1 += oy_;
  float ht = t * 0.5f;
  float vx = x1 - x0, vy = y1 - y0;
  float len2 = vx * vx + vy * vy;
  float len = sqrtf(len2);
  int by0 = (int)floorf(fminf(y0, y1) - ht - 1), by1 = (int)ceilf(fmaxf(y0, y1) + ht + 1);
  if (by0 < cy0_) by0 = cy0_;
  if (by1 > cy1_) by1 = cy1_;
  float ex = ht + 1.5f;  // Rand für Kantenglättung
  for (int py = by0; py < by1; py++) {
    float fy = py + 0.5f;
    // nur den schmalen Streifen der Zeile besuchen, in dem die Linie liegt
    float xa, xb;
    if (fabsf(vy) < 1e-3f) {
      xa = fminf(x0, x1) - ex;
      xb = fmaxf(x0, x1) + ex;
    } else {
      float ta = (fy - ex * (len / fabsf(vy)) - y0) / vy, tb = (fy + ex * (len / fabsf(vy)) - y0) / vy;
      if (ta > tb) { float tt = ta; ta = tb; tb = tt; }
      ta = clampf(ta, 0, 1);
      tb = clampf(tb, 0, 1);
      float xA = x0 + vx * ta, xB = x0 + vx * tb;
      xa = fminf(xA, xB) - ex;
      xb = fmaxf(xA, xB) + ex;
    }
    int px0 = (int)floorf(xa), px1 = (int)ceilf(xb);
    if (px0 < cx0_) px0 = cx0_;
    if (px1 > cx1_) px1 = cx1_;
    for (int px = px0; px < px1; px++) {
      float fx = px + 0.5f - x0, fyy = fy - y0;
      float h = len2 > 0 ? clampf((fx * vx + fyy * vy) / len2, 0, 1) : 0;
      float ddx = fx - vx * h, ddy = fyy - vy * h;
      float d2 = ddx * ddx + ddy * ddy;
      if (d2 > (ht + 1) * (ht + 1)) continue;
      float cov = d2 <= (ht - 0.5f) * (ht - 0.5f) ? 1.0f : clampf(ht - sqrtf(d2) + 0.5f, 0, 1);
      if (cov > 0) blendPx(px, py, c, a8to5((uint8_t)(a * cov)));
    }
  }
  if (by1 > by0) dirty(by0, by1);
}

void Canvas::fillTriangle(float x0, float y0, float x1, float y1, float x2, float y2, color_t c, uint8_t a) {
  x0 += ox_; y0 += oy_; x1 += ox_; y1 += oy_; x2 += ox_; y2 += oy_;
  float area = (x1 - x0) * (y2 - y0) - (x2 - x0) * (y1 - y0);
  if (fabsf(area) < 0.01f) return;
  if (area < 0) { float tx = x1, ty = y1; x1 = x2; y1 = y2; x2 = tx; y2 = ty; }
  int bx0 = (int)floorf(fminf(x0, fminf(x1, x2))), bx1 = (int)ceilf(fmaxf(x0, fmaxf(x1, x2)));
  int by0 = (int)floorf(fminf(y0, fminf(y1, y2))), by1 = (int)ceilf(fmaxf(y0, fmaxf(y1, y2)));
  if (by0 < cy0_) by0 = cy0_;
  if (by1 > cy1_) by1 = cy1_;
  float ex[3] = {x1 - x0, x2 - x1, x0 - x2}, ey[3] = {y1 - y0, y2 - y1, y0 - y2};
  float px0[3] = {x0, x1, x2}, py0[3] = {y0, y1, y2};
  float il[3];
  for (int i = 0; i < 3; i++) il[i] = 1.0f / sqrtf(ex[i] * ex[i] + ey[i] * ey[i]);
  for (int py = by0; py < by1; py++)
    for (int px = bx0; px < bx1; px++) {
      float cov = 1;
      for (int i = 0; i < 3; i++) {
        float d = ((px + 0.5f - px0[i]) * ey[i] - (py + 0.5f - py0[i]) * ex[i]) * il[i];  // >0 außen
        cov = fminf(cov, clampf(0.5f - d, 0, 1));
      }
      if (cov > 0) blendPx(px, py, c, a8to5((uint8_t)(a * cov)));
    }
  if (by1 > by0) dirty(by0, by1);
}

void Canvas::fillHalfPlane(int x, int y, int w, int h, float nx, float ny, float d, color_t c, uint8_t a) {
  x += ox_;
  y += oy_;
  d += nx * ox_ + ny * oy_;
  float l = sqrtf(nx * nx + ny * ny);
  if (l <= 0) return;
  nx /= l; ny /= l; d /= l;
  int y0 = y < cy0_ ? cy0_ : y, y1 = y + h > cy1_ ? cy1_ : y + h;
  for (int py = y0; py < y1; py++)
    for (int px = x; px < x + w; px++) {
      float s = nx * (px + 0.5f) + ny * (py + 0.5f) - d;
      float cov = clampf(s + 0.5f, 0, 1);
      if (cov > 0) blendPx(px, py, c, a8to5((uint8_t)(a * cov)));
    }
  if (y1 > y0) dirty(y0, y1);
}

void Canvas::gradientV(int x, int y, int w, int h, color_t top, color_t bottom, uint8_t aTop, uint8_t aBottom) {
  if (h <= 0) return;
  for (int i = 0; i < h; i++) {
    uint8_t t = (uint8_t)(i * 255 / (h > 1 ? h - 1 : 1));
    color_t c = mixColor(top, bottom, t);
    uint8_t al = (uint8_t)(aTop + ((int)aBottom - aTop) * i / (h > 1 ? h - 1 : 1));
    fillRect(x, y + i, w, 1, c, al);
  }
}

void Canvas::shadow(float x, float y, float w, float h, float r, float spread, color_t c, uint8_t a) {
  // weicher Schatten aus mehreren transparenten Lagen
  const int steps = 4;
  for (int i = steps; i >= 1; i--) {
    float s = spread * i / steps;
    fillRoundRect(x - s, y - s + spread * 0.4f, w + 2 * s, h + 2 * s, r + s, c, (uint8_t)(a / (steps + 1)));
  }
}

void Canvas::drawGlyph(int x, int y, const KGlyph* g, const KFont& f, color_t c, uint8_t a) {
  if (!g->w || !g->h) return;
  int gx = x + ox_ + g->x, gy = y + oy_ + g->y;
  if (gx >= cx1_ || gy >= cy1_ || gx + g->w <= cx0_ || gy + g->h <= cy0_) return;
  const uint8_t* bmp = f.bmp + g->off;
  uint32_t idx = 0;
  const uint32_t aa = a;
  for (int row = 0; row < g->h; row++) {
    int sy = gy + row;
    bool rowVis = sy >= cy0_ && sy < cy1_;
    uint16_t* line = fb_ + sy * w_;
    for (int col = 0; col < g->w; col++, idx++) {
      if (!rowVis) continue;
      uint8_t byte = bmp[idx >> 1];
      uint32_t v = (idx & 1) ? (byte & 0x0F) : (byte >> 4);
      if (!v) continue;
      int sx = gx + col;
      if (sx < cx0_ || sx >= cx1_) continue;
      uint32_t a5 = (v * 34 * aa) >> 12;  // 0..31(32)
      if (v == 15 && aa == 255) a5 = 32;
      if (a5 >= 32) line[sx] = sw(c);
      else if (a5) line[sx] = sw(blend565(sw(line[sx]), c, a5));
    }
  }
  dirty(gy < 0 ? 0 : gy, gy + g->h);
}

int Canvas::textWidthN(const char* s, size_t n, const KFont& f) {
  if (!s) return 0;
  const char* end = s + n;
  int w = 0;
  while (s < end && *s) {
    uint32_t cp = utf8Next(s);
    if (cp == '\n') break;
    const KGlyph* g = fontGlyph(f, cp);
    if (!g) g = fontGlyph(f, '?');
    if (g) w += g->adv;
  }
  return w;
}

int Canvas::textWidth(const char* s, const KFont& f) { return textWidthN(s, s ? strlen(s) : 0, f); }

int Canvas::textN(int x, int y, const char* s, size_t n, const KFont& f, color_t c, uint8_t a) {
  if (!s) return 0;
  const char* end = s + n;
  int x0 = x;
  while (s < end && *s) {
    uint32_t cp = utf8Next(s);
    const KGlyph* g = fontGlyph(f, cp);
    if (!g) g = fontGlyph(f, '?');
    if (!g) continue;
    drawGlyph(x, y, g, f, c, a);
    x += g->adv;
  }
  return x - x0;
}

int Canvas::text(int x, int y, const char* s, const KFont& f, color_t c, Align al, uint8_t a) {
  if (!s) return 0;
  int w = textWidth(s, f);
  if (al == CENTER) x -= w / 2;
  else if (al == RIGHT) x -= w;
  textN(x, y, s, strlen(s), f, c, a);
  return w;
}

int Canvas::textFit(int x, int y, int w, const char* s, const KFont& f, color_t c, Align al, uint8_t a) {
  if (!s) return 0;
  int tw = textWidth(s, f);
  if (tw <= w) return text(x, y, s, f, c, al, a);
  const char* ell = "\xE2\x80\xA6";
  int ew = textWidth(ell, f);
  const char* p = s;
  const char* lastFit = s;
  int acc = 0;
  while (*p) {
    const char* q = p;
    uint32_t cp = utf8Next(q);
    const KGlyph* g = fontGlyph(f, cp);
    int adv = g ? g->adv : 0;
    if (acc + adv + ew > w) break;
    acc += adv;
    p = q;
    lastFit = p;
  }
  int total = acc + ew;
  int sx = al == CENTER ? x - total / 2 : (al == RIGHT ? x - total : x);
  textN(sx, y, s, lastFit - s, f, c, a);
  textN(sx + acc, y, ell, strlen(ell), f, c, a);
  return total;
}

int Canvas::textBox(int x, int y, int w, const char* s, const KFont& f, color_t c, Align al, int lineGap,
                    int maxLines, bool draw, uint8_t a) {
  if (!s) return 0;
  const int lh = f.lineH + lineGap;
  int lines = 0;
  int baseline = y + f.ascent;
  const char* p = s;
  while (*p) {
    // eine Zeile bestimmen
    const char* lineStart = p;
    const char* lastBreak = nullptr;
    int width = 0;
    const char* q = p;
    while (*q && *q != '\n') {
      const char* r = q;
      uint32_t cp = utf8Next(r);
      const KGlyph* g = fontGlyph(f, cp);
      int adv = g ? g->adv : 0;
      if (width + adv > w && q != lineStart) break;
      width += adv;
      if (cp == ' ' || cp == '-' || cp == '/') lastBreak = r;
      q = r;
    }
    const char* lineEnd = q;
    if (*q && *q != '\n' && lastBreak && lastBreak > lineStart) lineEnd = lastBreak;
    // Leerzeichen am Ende nicht zeichnen
    const char* drawEnd = lineEnd;
    while (drawEnd > lineStart && drawEnd[-1] == ' ') drawEnd--;
    bool last = maxLines > 0 && lines == maxLines - 1 && *lineEnd && *lineEnd != '\n';
    if (draw) {
      if (last) {
        // letzte erlaubte Zeile mit Auslassungszeichen
        char tmp[256];
        size_t n = strlen(lineStart);
        if (n > sizeof(tmp) - 1) n = sizeof(tmp) - 1;
        memcpy(tmp, lineStart, n);
        tmp[n] = 0;
        for (char* t = tmp; *t; t++) if (*t == '\n') { *t = 0; break; }
        textFit(al == CENTER ? x + w / 2 : (al == RIGHT ? x + w : x), baseline, w, tmp, f, c, al, a);
      } else {
        int lw = textWidthN(lineStart, drawEnd - lineStart, f);
        int sx = al == CENTER ? x + (w - lw) / 2 : (al == RIGHT ? x + w - lw : x);
        textN(sx, baseline, lineStart, drawEnd - lineStart, f, c, a);
      }
    }
    lines++;
    baseline += lh;
    p = lineEnd;
    while (*p == ' ') p++;
    if (*p == '\n') p++;
    if (maxLines > 0 && lines >= maxLines) break;
  }
  return lines * lh - lineGap;
}

void Canvas::icon(uint32_t cp, int cx, int cy, const KFont& f, color_t c, uint8_t a) {
  const KGlyph* g = fontGlyph(f, cp);
  if (!g) return;
  // Glyph mittig auf (cx, cy) setzen
  int x = cx - g->w / 2 - g->x;
  int y = cy - g->h / 2 - g->y;
  drawGlyph(x, y, g, f, c, a);
}

void Canvas::blitRGB565(int x, int y, int w, int h, const uint16_t* src) {
  x += ox_;
  y += oy_;
  for (int row = 0; row < h; row++) {
    int sy = y + row;
    if (sy < cy0_ || sy >= cy1_) continue;
    for (int col = 0; col < w; col++) {
      int sx = x + col;
      if (sx < cx0_ || sx >= cx1_) continue;
      fb_[sy * w_ + sx] = sw(src[row * w + col]);
    }
  }
  dirty(y, y + h);
}
