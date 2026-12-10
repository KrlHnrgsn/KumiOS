// Das Gesicht: mehrere Stile, Stimmungen, Blinzeln, Blickbewegung, automatischer Wechsel.
#include "internal.h"
#include "../config.h"
#include <math.h>
#include <time.h>
#include "../kernel/settings.h"
#include "../kernel/net.h"

namespace ui {
namespace face {

struct StyleInfo { const char* id; const char* label; };
static const StyleInfo kStyles[] = {
    {"klassisch", "Klassisch"}, {"knopf", "Knopfaugen"}, {"pixel", "Pixel"},
    {"minimal", "Minimal"},     {"roboter", "Roboter"},  {"katze", "Katze"},
};
constexpr int kStyleCount = sizeof(kStyles) / sizeof(kStyles[0]);

int styleCount() { return kStyleCount; }
const char* styleId(int i) { return kStyles[constrain(i, 0, kStyleCount - 1)].id; }
const char* styleLabel(int i) { return kStyles[constrain(i, 0, kStyleCount - 1)].label; }
int styleIndex(const String& id) {
  for (int i = 0; i < kStyleCount; i++)
    if (id == kStyles[i].id) return i;
  return 0;
}

namespace {

struct Eye {
  float open = 1;   // Blinzeln
  float scale = 1;  // Größe
  float round = 0;  // 0 = Grundform, 1 = rund/erstaunt
  float happy = 0;  // ^ ^
  float lid = 0;    // oberes Lid
  float tilt = 0;   // Neigung des Lids (+ = außen tiefer)
  float lower = 0;  // unteres Lid
  float dy = 0;
};

struct State {
  Eye l, r;
  float lx = 0, ly = 0;
  float bounce = 0;
};

State cur, tgt;
int s_style = 0;
int s_pendingStyle = -1;
uint32_t s_switchStart = 0;
String s_override;
uint32_t s_overrideUntil = 0;
uint32_t s_nextBlink = 0, s_blinkStart = 0;
bool s_doubleBlink = false;
uint32_t s_nextLook = 0;
float s_lookX = 0, s_lookY = 0;
bool s_touchLook = false;
float s_t = 0;
int s_lastAutoKey = -1;

String effective() {
  if (s_override.length() && (int32_t)(s_overrideUntil - millis()) > 0) return s_override;
  s_override = "";
  if (g_settings.faceMood.length() && g_settings.faceMood != "auto") return g_settings.faceMood;
  if (g_settings.nightMode && net::timeValid()) {
    time_t now = time(nullptr);
    struct tm t;
    localtime_r(&now, &t);
    int h = t.tm_hour;
    bool night = g_settings.nightFrom > g_settings.nightTo ? (h >= g_settings.nightFrom || h < g_settings.nightTo)
                                                           : (h >= g_settings.nightFrom && h < g_settings.nightTo);
    if (night) return "schlaefrig";
  }
  return "neugierig";
}

void moodTargets(const String& m) {
  Eye e;
  tgt.l = e;
  tgt.r = e;
  if (m == "froh") {
    tgt.l.happy = tgt.r.happy = 1;
    tgt.l.dy = tgt.r.dy = -6;
  } else if (m == "fokussiert") {
    tgt.l.lid = tgt.r.lid = 0.30f;
    tgt.l.tilt = tgt.r.tilt = -0.55f;
    tgt.l.lower = tgt.r.lower = 0.12f;
  } else if (m == "schlaefrig") {
    tgt.l.lid = tgt.r.lid = 0.58f;
    tgt.l.tilt = tgt.r.tilt = 0.25f;
    tgt.l.dy = tgt.r.dy = 8;
  } else if (m == "erstaunt") {
    tgt.l.scale = tgt.r.scale = 1.14f;
    tgt.l.round = tgt.r.round = 1;
  } else if (m == "skeptisch") {
    tgt.l.lid = 0.42f;
    tgt.l.tilt = 0.6f;
    tgt.l.lower = 0.1f;
    tgt.r.scale = 1.06f;
    tgt.r.dy = -6;
  } else if (m == "verspielt") {
    tgt.l.happy = 1;
    tgt.l.dy = -4;
    tgt.r.dy = 4;
    tgt.r.scale = 1.04f;
  }
}

void approachEye(Eye& c, const Eye& t, float dt) {
  const float sp = 10;
  c.scale = approach(c.scale, t.scale, sp, dt);
  c.round = approach(c.round, t.round, sp, dt);
  c.happy = approach(c.happy, t.happy, sp, dt);
  c.lid = approach(c.lid, t.lid, sp, dt);
  c.tilt = approach(c.tilt, t.tilt, sp, dt);
  c.lower = approach(c.lower, t.lower, sp, dt);
  c.dy = approach(c.dy, t.dy, 8, dt);
}

// Grundgeometrie eines Auges (Pillenform), für mehrere Stile genutzt
struct Geo {
  float x, y, w, h, r, cx, cy;
};
Geo pillGeo(const Eye& e, float cx, float cy, float s, float bw = 86, float bh = 124) {
  Geo g;
  float w = bw * e.scale * s;
  float h = bh * e.scale * s;
  w = lerpf(w, h * 0.92f, e.round);
  float eh = fmaxf(h * clamp01(e.open), 6 * s);
  g.w = w;
  g.h = eh;
  g.r = fminf(w, eh) * lerpf(0.42f, 0.5f, e.round);
  g.cx = cx;
  g.cy = cy + e.dy * s;
  g.x = cx - w / 2;
  g.y = g.cy - eh / 2;
  return g;
}

// Lider, Fröhlich-Bogen usw. in der Hintergrundfarbe "ausschneiden"
void cutMood(Canvas& cv, const Eye& e, const Geo& g, bool left, color_t cut, float s, float pad = 12) {
  int bx = (int)floorf(g.x - pad * s), by = (int)floorf(g.y - pad * s);
  int bw = (int)ceilf(g.w + 2 * pad * s), bh = (int)ceilf(g.h + 2 * pad * s);
  if (e.lid > 0.01f) {
    float edgeY = g.y + g.h * e.lid;
    float slope = e.tilt * 0.45f * (left ? -1 : 1);
    cv.fillHalfPlane(bx, by, bw, (int)(edgeY - by + g.w * 0.5f) + 2, slope, -1, -edgeY + slope * g.cx, cut);
  }
  if (e.lower > 0.01f) {
    float edgeY = g.y + g.h * (1 - e.lower);
    cv.fillHalfPlane(bx, (int)edgeY - 2, bw, by + bh - (int)edgeY + 2, 0, 1, edgeY, cut);
  }
  if (e.happy > 0.01f) {
    float R = g.w * 0.78f;
    float ccy = g.y + g.h + R * lerpf(1.25f, 0.35f, e.happy);
    cv.fillCircle(g.cx, ccy, R, cut);
  }
}

// Gehört Punkt (px, py) zum Auge? (für den Pixel-Stil)
bool insideEye(const Eye& e, const Geo& g, bool left, float px, float py) {
  float qx = fabsf(px - g.cx) - (g.w / 2 - g.r), qy = fabsf(py - (g.y + g.h / 2)) - (g.h / 2 - g.r);
  float ox = fmaxf(qx, 0), oy = fmaxf(qy, 0);
  if (sqrtf(ox * ox + oy * oy) + fminf(fmaxf(qx, qy), 0) - g.r > 0) return false;
  if (e.lid > 0.01f) {
    float edgeY = g.y + g.h * e.lid;
    float slope = e.tilt * 0.45f * (left ? -1 : 1);
    if (py < edgeY + slope * (px - g.cx)) return false;
  }
  if (e.lower > 0.01f && py > g.y + g.h * (1 - e.lower)) return false;
  if (e.happy > 0.01f) {
    float R = g.w * 0.78f;
    float ccy = g.y + g.h + R * lerpf(1.25f, 0.35f, e.happy);
    if ((px - g.cx) * (px - g.cx) + (py - ccy) * (py - ccy) < R * R) return false;
  }
  return true;
}

void drawMouth(Canvas& cv, const Eye& a, const Eye& b, float cx, float y, float s, color_t c, float t) {
  float happy = fmaxf(a.happy, b.happy);
  float round = (a.round + b.round) / 2;
  float lid = (a.lid + b.lid) / 2;
  if (round > 0.5f) {
    cv.strokeCircle(cx, y, 11 * s, t * s, c);
  } else if (happy > 0.5f) {
    cv.arc(cx, y - 14 * s, 24 * s, t * s, 112, 248, c);
  } else if (lid > 0.4f) {
    cv.line(cx - 14 * s, y, cx + 14 * s, y, t * s, c);
  } else if (a.lid > 0.3f && b.lid < 0.1f) {  // skeptisch: schiefer Mund
    cv.line(cx - 14 * s, y + 3 * s, cx + 14 * s, y - 3 * s, t * s, c);
  } else {
    cv.arc(cx, y - 12 * s, 18 * s, t * s, 128, 232, c);
  }
}

// ---------------------------------------------------------------- Stile
void drawClassic(Canvas& cv, const Theme& th, const Eye& e, float cx, float cy, float s, bool left) {
  Geo g = pillGeo(e, cx, cy, s);
  // weicher Schein in zwei Stufen: vorgemischte Vollfarben statt Transparenz -> schnell
  cv.fillRoundRect(g.x - 14 * s, g.y - 14 * s, g.w + 28 * s, g.h + 28 * s, g.r + 14 * s, mixColor(th.bg, th.accent, th.light ? 14 : 16));
  cv.fillRoundRect(g.x - 7 * s, g.y - 7 * s, g.w + 14 * s, g.h + 14 * s, g.r + 7 * s, mixColor(th.bg, th.accent, th.light ? 30 : 38));
  cv.fillRoundRect(g.x, g.y, g.w, g.h, g.r, th.accent);
  cutMood(cv, e, g, left, th.bg, s);
}

void drawButtonEye(Canvas& cv, const Theme& th, const Eye& e, float cx, float cy, float s, bool left, float lx, float ly) {
  float R = 50 * s * e.scale;
  float ecy = cy + e.dy * s;
  color_t sclera = th.light ? rgb(255, 255, 255) : rgb(238, 240, 246);
  if (th.light) cv.fillCircle(cx, ecy, R + 3.5f * s, rgb(28, 30, 38));
  cv.fillCircle(cx, ecy, R, sclera);
  float ir = R * lerpf(0.56f, 0.5f, e.round);
  float ix = cx + constrain(lx * 0.9f * s, -R + ir + 4 * s, R - ir - 4 * s);
  float iy = ecy + constrain(ly * 0.9f * s, -R + ir + 4 * s, R - ir - 4 * s);
  cv.fillCircle(ix, iy, ir, th.accent);
  cv.fillCircle(ix, iy, ir * lerpf(0.5f, 0.36f, e.round), rgb(14, 16, 22));
  cv.fillCircle(ix - ir * 0.38f, iy - ir * 0.42f, ir * 0.2f, rgb(255, 255, 255), 230);
  // Blinzeln: Ober- und Unterlid schließen sich
  float open = clamp01(e.open);
  float bw = R * 2 + 12 * s;
  if (open < 0.999f) {
    float top0 = ecy - R - 6 * s, bot1 = ecy + R + 6 * s;
    float topY = ecy - R - 4 * s + (1 - open) * (R + 4 * s);
    float botY = ecy + R + 4 * s - (1 - open) * (R + 4 * s);
    cv.fillRect((int)(cx - bw / 2), (int)top0, (int)bw, (int)(topY - top0) + 1, th.bg);
    cv.fillRect((int)(cx - bw / 2), (int)botY, (int)bw, (int)(bot1 - botY) + 1, th.bg);
  }
  Geo g = {cx - R, ecy - R, 2 * R, 2 * R, R, cx, ecy};
  Eye m = e;
  m.happy *= 0.85f;
  cutMood(cv, m, g, left, th.bg, s, 8);
}

void drawPixel(Canvas& cv, const Theme& th, const Eye& e, float cx, float cy, float s, bool left) {
  Geo full = pillGeo(Eye(), cx, cy, s, 92, 124);
  Geo g = pillGeo(e, cx, cy, s, 92, 124);
  float cell = 12 * s, gap = 2.2f * s;
  int cols = (int)ceilf(full.w / cell) + 1, rows = (int)ceilf(full.h * 1.15f / cell) + 1;
  float x0 = cx - cols * cell / 2, y0 = cy - rows * cell / 2;
  for (int r = 0; r < rows; r++)
    for (int c = 0; c < cols; c++) {
      float px = x0 + c * cell + cell / 2, py = y0 + r * cell + cell / 2;
      float qx = px - cell / 2 + gap / 2, qy = py - cell / 2 + gap / 2, qs = cell - gap;
      if (insideEye(e, g, left, px, py)) cv.fillRoundRect(qx, qy, qs, qs, 2.5f * s, th.accent);
      else if (insideEye(Eye(), full, left, px, py)) cv.fillRoundRect(qx, qy, qs, qs, 2.5f * s, th.accent, 26);
    }
}

void drawMinimal(Canvas& cv, const Theme& th, const Eye& e, float cx, float cy, float s, bool left) {
  float R = 17 * s * lerpf(e.scale, e.scale * 1.25f, e.round);
  float ecy = cy + e.dy * s;
  if (e.happy > 0.5f) {
    cv.arc(cx, ecy + 8 * s, R + 2 * s, 7 * s, -68, 68, th.accent);
  } else if (e.lid > 0.4f) {
    float k = e.tilt * (left ? 5 : -5) * s;
    cv.line(cx - R - 2 * s, ecy + 4 * s + k, cx + R + 2 * s, ecy + 4 * s - k, 7 * s, th.accent);
  } else {
    float h = fmaxf(2 * R * clamp01(e.open), 6 * s);
    if (e.round > 0.5f) cv.strokeCircle(cx, ecy, R, 6 * s, th.accent);
    else cv.fillRoundRect(cx - R, ecy - h / 2, 2 * R, h, fminf(R, h / 2), th.accent);
  }
}

void drawRobot(Canvas& cv, const Theme& th, const Eye& e, float cx, float cy, float s, bool left, color_t visor) {
  Geo g = pillGeo(e, cx, cy, s, 96, 70);
  g.r = fminf(g.r, 12 * s);
  cv.fillRoundRect(g.x, g.y, g.w, g.h, g.r, th.accent);
  for (float yy = g.y + 3 * s; yy < g.y + g.h; yy += 6 * s) cv.fillRect((int)g.x, (int)yy, (int)ceilf(g.w), 1, visor, 70);
  // Stimmungs-Ausschnitte (z. B. die Kreise beim Lächeln) nur innerhalb des Auges zeichnen – sonst ragen
  // sie in Visierfarbe unten aus dem Visier heraus und sehen aus wie Hände
  Rect old = cv.clip();
  int x0 = max(old.x, (int)floorf(g.x) - 1), y0 = max(old.y, (int)floorf(g.y) - 1);
  int x1 = min(old.x + old.w, (int)ceilf(g.x + g.w) + 1), y1 = min(old.y + old.h, (int)ceilf(g.y + g.h) + 1);
  if (x1 > x0 && y1 > y0) {
    cv.setClip(x0, y0, x1 - x0, y1 - y0);
    cutMood(cv, e, g, left, visor, s, 10);
    cv.setClip(old.x, old.y, old.w, old.h);
  }
}

void drawCat(Canvas& cv, const Theme& th, const Eye& e, float cx, float cy, float s, bool left, float lx, float ly) {
  // Mandelform = Schnittmenge zweier Kreise, außen leicht nach oben gedreht
  float W = 112 * s * e.scale, H = fmaxf(78 * s * e.scale * lerpf(1, 1.25f, e.round) * clamp01(e.open), 5 * s);
  float a = W / 2, R = (a * a + H * H / 4) / H, d = R - H / 2;
  float ecy = cy + e.dy * s;
  float ang = (left ? 1 : -1) * 0.21f;
  float ca = cosf(ang), sa = sinf(ang);
  auto lens = [=](float px, float py) {
    float x = (px - cx) * ca + (py - ecy) * sa, y = -(px - cx) * sa + (py - ecy) * ca;
    float d1 = sqrtf(x * x + (y - d) * (y - d)) - R;  // Kreis unten (oberer Bogen)
    float d2 = sqrtf(x * x + (y + d) * (y + d)) - R;  // Kreis oben (unterer Bogen)
    return fmaxf(d1, d2);
  };
  int bx = (int)(cx - W / 2 - 4), by = (int)(ecy - W / 2 - 4);
  cv.fillSDF(bx, by, (int)W + 8, (int)W + 8, lens, th.accent);
  // Schlitzpupille (wird bei Überraschung rund)
  float pw = lerpf(12, 34, e.round) * s, ph = fminf(H * 0.86f, 64 * s);
  float px = cx + constrain(lx * 0.7f * s, -W * 0.22f, W * 0.22f), py = ecy + ly * 0.3f * s;
  if (ph > 6 * s) {
    cv.fillRoundRect(px - pw / 2, py - ph / 2, pw, ph, pw / 2, rgb(14, 16, 22));
    cv.fillCircle(px - pw * 0.15f, py - ph * 0.22f, 3.2f * s, rgb(255, 255, 255), 210);
  }
  Geo g = {cx - W / 2, ecy - H / 2, W, H, H / 2, cx, ecy};
  cutMood(cv, e, g, left, th.bg, s);
}

void drawStyle(Canvas& cv, const Theme& th, int style, const Eye& le, const Eye& re, float lx, float ly, float cx,
               float cy, float s) {
  switch (style) {
    case 1:
      drawButtonEye(cv, th, le, cx - 72 * s, cy, s, true, lx, ly);
      drawButtonEye(cv, th, re, cx + 72 * s, cy, s, false, lx, ly);
      drawMouth(cv, le, re, cx, cy + 96 * s, s, th.text, 6);
      break;
    case 2:
      drawPixel(cv, th, le, cx - 74 * s, cy, s, true);
      drawPixel(cv, th, re, cx + 74 * s, cy, s, false);
      break;
    case 3:
      drawMinimal(cv, th, le, cx - 58 * s, cy - 10 * s, s, true);
      drawMinimal(cv, th, re, cx + 58 * s, cy - 10 * s, s, false);
      drawMouth(cv, le, re, cx, cy + 46 * s, s, th.accent, 6);
      break;
    case 4: {
      color_t visor = th.light ? rgb(28, 30, 38) : rgb(30, 33, 42);
      // Visier bleibt stehen, nur die Augen folgen dem Blick
      float vx = cx - lx * s, vy = cy - ly * s;
      cv.fillRoundRect(vx - 146 * s, vy - 66 * s, 292 * s, 132 * s, 34 * s, visor);
      drawRobot(cv, th, le, cx - 66 * s, cy, s, true, visor);
      drawRobot(cv, th, re, cx + 66 * s, cy, s, false, visor);
      break;
    }
    case 5:
      drawCat(cv, th, le, cx - 76 * s, cy, s, true, lx, ly);
      drawCat(cv, th, re, cx + 76 * s, cy, s, false, lx, ly);
      break;
    default:
      drawClassic(cv, th, le, cx - 70 * s, cy, s, true);
      drawClassic(cv, th, re, cx + 70 * s, cy, s, false);
  }
}

}  // namespace

void setMood(const String& name, int seconds) {
  static const char* valid[] = {"neugierig", "froh", "fokussiert", "schlaefrig", "erstaunt", "skeptisch", "verspielt"};
  for (auto v : valid)
    if (name == v) {
      s_override = name;
      s_overrideUntil = millis() + (uint32_t)seconds * 1000;
      return;
    }
}

String mood() { return effective(); }
void setBaseMood(const String& name) { g_settings.faceMood = name.length() ? name : "auto"; }

void setStyle(const String& id, bool animated) {
  int i = styleIndex(id);
  if (!animated) {
    s_style = i;
    s_pendingStyle = -1;
    return;
  }
  if (i == s_style && s_pendingStyle < 0) return;
  s_pendingStyle = i;
  s_switchStart = millis();
}

String style() { return styleId(s_pendingStyle >= 0 ? s_pendingStyle : s_style); }

void poke(int x, int y) {
  setMood(random(4) == 0 ? "verspielt" : "froh", 3);
  cur.bounce = 1;
  (void)x;
  (void)y;
}

void lookAt(int x, int y, bool active) {
  s_touchLook = active;
  if (active) {
    s_lookX = constrain((x - LCD_W / 2) * 0.12f, -22.0f, 22.0f);
    s_lookY = constrain((y - 200) * 0.08f, -14.0f, 14.0f);
  }
}

// Automatischer Stilwechsel (einmal pro Sekunde aufrufen)
void autoSwitchTick() {
  if (!g_settings.faceAuto) return;
  int key;
  if (g_settings.faceAuto == 1) key = millis() / 600000;
  else {
    if (!net::timeValid()) return;
    time_t now = time(nullptr);
    struct tm t;
    localtime_r(&now, &t);
    key = g_settings.faceAuto == 2 ? t.tm_hour : t.tm_yday;
  }
  if (s_lastAutoKey < 0) {
    s_lastAutoKey = key;
    return;
  }
  if (key == s_lastAutoKey) return;
  s_lastAutoKey = key;
  int candidates[kStyleCount], n = 0;
  for (int i = 0; i < kStyleCount; i++)
    if ((g_settings.faceSet & (1 << i)) && i != s_style) candidates[n++] = i;
  if (!n) return;
  int next = candidates[random(n)];
  g_settings.faceStyle = styleId(next);
  g_settings.save();
  setStyle(g_settings.faceStyle, true);
}

void update(float dt) {
  s_t += dt;
  uint32_t now = millis();
  String m = effective();
  moodTargets(m);
  bool sleepy = m == "schlaefrig";

  const bool rm = g_settings.reduceMotion;
  if (rm) {
    // Bewegung reduzieren: ruhiges Gesicht, Stimmungen sofort, kein Blinzeln/Umherschauen
    cur.lx = cur.ly = 0;
    cur.bounce = 0;
    cur.l = tgt.l;
    cur.r = tgt.r;
    cur.l.open = cur.r.open = 1;
    if (s_pendingStyle >= 0) {
      s_style = s_pendingStyle;
      s_pendingStyle = -1;
    }
    return;
  }
  if (!s_touchLook && now >= s_nextLook) {
    if (random(3) == 0) {
      s_lookX = 0;
      s_lookY = 0;
    } else {
      s_lookX = random(-20, 21);
      s_lookY = random(-10, 9);
    }
    if (m == "fokussiert") s_lookX *= 0.3f, s_lookY *= 0.3f;
    s_nextLook = now + (sleepy ? random(4000, 9000) : random(1400, 4200));
  }
  float lookSpeed = sleepy ? 3 : 14;
  cur.lx = approach(cur.lx, s_lookX, lookSpeed, dt);
  cur.ly = approach(cur.ly, s_lookY, lookSpeed, dt);

  if (now >= s_nextBlink) {
    s_blinkStart = now;
    s_doubleBlink = random(5) == 0;
    s_nextBlink = now + (sleepy ? random(2500, 5000) : random(2600, 6500));
  }
  float bt = (now - s_blinkStart) / 1000.0f;
  float dur = sleepy ? 0.42f : 0.18f;
  auto blinkCurve = [&](float t) {
    if (t < 0 || t > dur) return 1.0f;
    float p = t / dur;
    return p < 0.45f ? 1 - p / 0.45f : (p - 0.45f) / 0.55f;
  };
  float open = blinkCurve(bt);
  if (s_doubleBlink) open = fminf(open, blinkCurve(bt - dur - 0.08f));

  // Stilwechsel: Augen schließen, Stil tauschen, wieder öffnen
  if (s_pendingStyle >= 0) {
    float st = (now - s_switchStart) / 1000.0f;
    const float half = 0.16f;
    if (st < half) open = fminf(open, 1 - st / half);
    else {
      s_style = s_pendingStyle;
      float o = (st - half) / (half * 1.4f);
      open = fminf(open, clamp01(o));
      if (o >= 1) s_pendingStyle = -1;
    }
  }
  cur.l.open = cur.r.open = fmaxf(open, 0.04f);

  approachEye(cur.l, tgt.l, dt);
  approachEye(cur.r, tgt.r, dt);
  cur.bounce = approach(cur.bounce, 0, 4, dt);
}

void draw(Canvas& cv, const Theme& th, float cx, float cy, float scale) {
  float breathe = g_settings.reduceMotion ? 0 : sinf(s_t * 1.6f) * 1.5f * scale;
  float bounce = -sinf(cur.bounce * (float)M_PI) * 14 * scale;
  Eye l = cur.l, r = cur.r;
  l.scale *= 1 - cur.lx * 0.0035f;
  r.scale *= 1 + cur.lx * 0.0035f;
  cv.setOrigin(0, 0);
  drawStyle(cv, th, s_style, l, r, cur.lx, cur.ly, cx + cur.lx * scale, cy + breathe + bounce + cur.ly * scale, scale);
}

void drawPreview(Canvas& cv, const Theme& th, int style, float cx, float cy, float scale) {
  Eye e;
  drawStyle(cv, th, style, e, e, 0, 0, cx, cy, scale);
}

}  // namespace face
}  // namespace ui
