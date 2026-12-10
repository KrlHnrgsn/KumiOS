// Darstellung von Widget-Seiten
#include "internal.h"
#include <math.h>
#include <time.h>
#include "../config.h"
#include "../kernel/net.h"
#include "../kernel/settings.h"
#include "../widgets/runtime.h"
#include "../widgets/manager.h"

namespace ui {
volatile uint32_t g_luaDrawUs = 0;
namespace wview {
namespace {
constexpr int kHeaderH = 96;
constexpr int kBtnH = 54;
constexpr int kBottom = 446;  // darunter: Seitenpunkte

const std::vector<WButton>& buttonsOf(const Widget& w) {
  static const std::vector<WButton> empty;
  if (w.src == WSource::Flow) {
    if (w.step >= 0 && w.step < (int)w.steps.size()) return w.steps[w.step].next;
    return empty;
  }
  if (w.isScript() && (!w.L)) return empty;
  return w.buttons;
}

int rowsFor(int n) { return n == 0 ? 0 : (n <= 2 ? 1 : 2); }

const KFont& textFont(int size) {
  return size <= 1 ? font_body : (size == 2 ? font_title : font_h1);
}

void drawHeaderImpl(Canvas& cv, const Widget& w, const Theme& th, int ox) {
  uint32_t ic = iconByName(w.iconName.c_str());
  drawIconTile(cv, ox + 20, 30, 46, ic, w.name.c_str(), th.accentSoft, th.accent);
  int tx = ox + 80;
  int maxW = LCD_W - 80 - 20 - 56;
  if (w.subtitle.length()) {
    cv.textFit(tx, 50, maxW, w.name.c_str(), font_title, th.text);
    cv.textFit(tx, 70, maxW, w.subtitle.c_str(), font_cap, th.muted);
  } else {
    cv.textFit(tx, 60, maxW, w.name.c_str(), font_title, th.text);
  }
  char tb[12];
  formatTime(tb, sizeof(tb), false);
  cv.text(ox + LCD_W - 20, 50, tb, font_cap, th.muted, RIGHT);
  if (!net::connected()) cv.icon(ICON_WIFI_OFF, ox + LCD_W - 32, 70, icons_24, th.faint);
}

void drawPlot(Canvas& cv, const std::vector<float>& v, Rect r, const Theme& th) {
  cv.fillRoundRect(r.x, r.y, r.w, r.h, 18, th.surface);
  if (v.empty()) return;
  float mn = v[0], mx = v[0];
  for (float f : v) {
    mn = fminf(mn, f);
    mx = fmaxf(mx, f);
  }
  if (mx - mn < 1e-6f) {
    mx += 1;
    mn -= 1;
  }
  const int padX = 16, padT = 26, padB = 14;
  float x0 = r.x + padX, x1 = r.x + r.w - padX, y0 = r.y + padT, y1 = r.y + r.h - padB;
  int n = v.size();
  auto px = [&](int i) { return n == 1 ? (x0 + x1) / 2 : x0 + (x1 - x0) * i / (n - 1); };
  auto py = [&](float f) { return y1 - (y1 - y0) * (f - mn) / (mx - mn); };
  // Fläche mit Verlauf
  for (int x = (int)x0; x <= (int)x1; x++) {
    float t = n == 1 ? 0 : (x - x0) / (x1 - x0) * (n - 1);
    int i = (int)t;
    if (i >= n - 1) i = n - 2 < 0 ? 0 : n - 2;
    float f = n == 1 ? v[0] : lerpf(v[i], v[i + 1], t - i);
    int yy = (int)py(f);
    cv.gradientV(x, yy, 1, (int)y1 - yy, th.accent, th.accent, th.light ? 70 : 90, 0);
  }
  for (int i = 0; i + 1 < n; i++) cv.line(px(i), py(v[i]), px(i + 1), py(v[i + 1]), 3, th.accent);
  cv.fillCircle(px(n - 1), py(v[n - 1]), 5, th.accent);
  cv.fillCircle(px(n - 1), py(v[n - 1]), 2.2f, th.surface);
  char b[24];
  snprintf(b, sizeof(b), "max %.4g", mx);
  cv.text(r.x + 16, r.y + 18, b, font_cap, th.muted);
  snprintf(b, sizeof(b), "min %.4g", mn);
  cv.text(r.x + r.w - 16, r.y + 18, b, font_cap, th.muted, RIGHT);
}

void drawCentered(Canvas& cv, const char* s, Rect r, const Theme& th, color_t col) {
  // größte Schrift wählen, die passt
  const KFont* fonts[] = {&font_big, &font_h1, &font_title, &font_body};
  for (const KFont* f : fonts) {
    std::vector<Line> lines;
    wrapLines(s, *f, r.w, lines);
    int lh = f->lineH + 4;
    int maxLines = (f == &font_big) ? 3 : (f == &font_h1 ? 5 : 20);
    if ((int)lines.size() <= maxLines && (int)lines.size() * lh <= r.h) {
      int y = r.y + (r.h - (int)lines.size() * lh) / 2 + f->ascent + 2;
      for (auto& ln : lines) {
        int lw = Canvas::textWidthN(ln.s, ln.n, *f);
        cv.textN(r.x + (r.w - lw) / 2, y, ln.s, ln.n, *f, col);
        y += lh;
      }
      return;
    }
  }
  cv.textBox(r.x, r.y, r.w, s, font_body, col, CENTER, 4, r.h / (font_body.lineH + 4));
}

void drawPageBadge(Canvas& cv, Rect r, int page, int pages, const Theme& th) {
  if (pages <= 1) return;
  char b[16];
  snprintf(b, sizeof(b), "%d / %d", page, pages);
  int w = Canvas::textWidth(b, font_cap) + 20;
  cv.fillRoundRect(r.x + r.w - w, r.y + r.h - 24, w, 24, 12, th.surface2);
  cv.text(r.x + r.w - w / 2, r.y + r.h - 7, b, font_cap, th.muted, CENTER);
}

int paginateLines(const Widget& w, std::vector<Line>& lines, int& linesPerPage) {
  Rect r = contentRect(w);
  int h = r.h - 30;
  if (!w.plot.empty()) h -= 130;
  const KFont& f = textFont(w.textSize);
  wrapLines(w.text.c_str(), f, r.w - 8, lines);
  int lh = f.lineH + 6;
  linesPerPage = h / lh;
  if (linesPerPage < 1) linesPerPage = 1;
  int pages = ((int)lines.size() + linesPerPage - 1) / linesPerPage;
  return pages < 1 ? 1 : pages;
}

void drawText(Canvas& cv, Widget& w, Rect r, const Theme& th) {
  std::vector<Line> lines;
  int lpp;
  int pages = paginateLines(w, lines, lpp);
  w.textPages = pages;
  int page = constrain(w.textPage, 1, pages);
  const KFont& f = textFont(w.textSize);
  int lh = f.lineH + 6;
  int y = r.y + f.ascent + 4;
  for (int i = (page - 1) * lpp; i < (int)lines.size() && i < page * lpp; i++) {
    cv.textN(r.x + 4, y, lines[i].s, lines[i].n, f, th.text);
    y += lh;
  }
  if (!w.plot.empty()) drawPlot(cv, w.plot, {r.x, r.y + r.h - 156, r.w, 124}, th);
  drawPageBadge(cv, r, page, pages, th);
}

void drawCard(Canvas& cv, const Widget& w, Rect r, const Theme& th) {
  cv.fillRoundRect(r.x, r.y, r.w, r.h, 22, th.surface);
  int y = r.y + 22;
  for (size_t i = 0; i < w.card.size(); i++) {
    const KFont& f = i == 0 ? font_h1 : font_body;
    color_t c = i == 0 ? th.text : (i == 1 ? th.accent : th.muted);
    if (i == 1) y += 4;
    int h = cv.textBox(r.x + 20, y, r.w - 40, w.card[i].c_str(), f, c, LEFT, 3, i == 0 ? 2 : 3);
    y += h + (i == 0 ? 14 : 10);
    if (y > r.y + r.h - 20) break;
  }
}

color_t tileColor(const String& c, const Theme& th) {
  if (c == "green") return th.good;
  if (c == "yellow") return th.warn;
  if (c == "red") return th.bad;
  if (c == "blue") return th.blue;
  if (c == "teal") return th.teal;
  return th.gray;
}

void drawGrid(Canvas& cv, Widget& w, Rect r, const Theme& th) {
  int y = r.y;
  if (w.gridTitle.length()) {
    cv.textFit(r.x + 4, y + 16, r.w - 8, w.gridTitle.c_str(), font_bodyb, th.muted);
    y += 28;
  }
  const int gap = 10, cols = 2;
  int tileW = (r.w - gap) / cols;
  int tileH = 92;
  int perPage = ((r.y + r.h - y + gap) / (tileH + gap)) * cols;
  if (perPage < 2) perPage = 2;
  int pages = ((int)w.grid.size() + perPage - 1) / perPage;
  if (pages < 1) pages = 1;
  w.gridPage = constrain(w.gridPage, 0, pages - 1);
  for (int i = w.gridPage * perPage, k = 0; i < (int)w.grid.size() && k < perPage; i++, k++) {
    const WTile& t = w.grid[i];
    int tx = r.x + (k % cols) * (tileW + gap);
    int ty = y + (k / cols) * (tileH + gap);
    cv.fillRoundRect(tx, ty, tileW, tileH, 18, th.surface);
    color_t c = tileColor(t.color, th);
    cv.fillCircle(tx + 18, ty + 20, 5, c);
    cv.textFit(tx + 30, ty + 25, tileW - 40, t.title.c_str(), font_bodyb, th.text);
    cv.textFit(tx + 14, ty + 52, tileW - 24, t.status.c_str(), font_body, c);
    cv.textFit(tx + 14, ty + 76, tileW - 24, t.context.c_str(), font_cap, th.muted);
  }
  drawPageBadge(cv, r, w.gridPage + 1, pages, th);
}

// ISO-8601-Kalenderwoche
int isoWeek(int year, int month, int day) {
  struct tm t = {};
  t.tm_year = year - 1900;
  t.tm_mon = month - 1;
  t.tm_mday = day;
  t.tm_hour = 12;
  mktime(&t);
  int wday = (t.tm_wday + 6) % 7;  // Mo = 0
  int thursdayYday = t.tm_yday - wday + 3;
  int y = t.tm_year + 1900;
  if (thursdayYday < 0) {
    struct tm p = {};
    p.tm_year = y - 1 - 1900;
    p.tm_mon = 11;
    p.tm_mday = 31;
    p.tm_hour = 12;
    mktime(&p);
    thursdayYday += p.tm_yday + 1;
  } else {
    bool leap = (y % 4 == 0 && y % 100 != 0) || y % 400 == 0;
    if (thursdayYday >= (leap ? 366 : 365)) thursdayYday -= leap ? 366 : 365;
  }
  return thursdayYday / 7 + 1;
}

String wdata(const Widget& w, const char* k, const char* def) {
  auto it = w.data.find(k);
  return it == w.data.end() || it->second.length() < 2 ? String(def) : it->second.substring(2);
}

void drawAnalog(Canvas& cv, float cx, float cy, float R, const Theme& th, bool secs) {
  time_t now = time(nullptr);
  struct tm t;
  localtime_r(&now, &t);
  cv.fillCircle(cx, cy, R, th.surface);
  for (int i = 0; i < 60; i++) {
    float a = i * 6 * (float)M_PI / 180;
    bool big = i % 5 == 0;
    float r0 = R - (big ? 18 : 10), r1 = R - 6;
    float sx = sinf(a), cy0 = -cosf(a);
    cv.line(cx + sx * r0, cy + cy0 * r0, cx + sx * r1, cy + cy0 * r1, big ? 3.5f : 1.5f, big ? th.text : th.faint);
  }
  float hA = ((t.tm_hour % 12) + t.tm_min / 60.0f) * 30 * (float)M_PI / 180;
  float mA = (t.tm_min + t.tm_sec / 60.0f) * 6 * (float)M_PI / 180;
  cv.line(cx, cy, cx + sinf(hA) * R * 0.5f, cy - cosf(hA) * R * 0.5f, 8, th.text);
  cv.line(cx, cy, cx + sinf(mA) * R * 0.78f, cy - cosf(mA) * R * 0.78f, 5, th.text);
  if (secs) {
    float sA = t.tm_sec * 6 * (float)M_PI / 180;
    cv.line(cx - sinf(sA) * R * 0.15f, cy + cosf(sA) * R * 0.15f, cx + sinf(sA) * R * 0.86f, cy - cosf(sA) * R * 0.86f, 2.5f, th.accent);
  }
  cv.fillCircle(cx, cy, 7, th.accent);
  cv.fillCircle(cx, cy, 3, th.surface);
}

void drawSchema1(Canvas& cv, Widget& w, Rect r, const Theme& th) {
  char b[48];
  int cx = r.x + r.w / 2, cy = r.y + r.h / 2;
  switch (w.src) {
    case WSource::Counter: {
      snprintf(b, sizeof(b), "%ld", w.counter);
      int tw = Canvas::textWidth(b, font_huge);
      const KFont& f = tw <= r.w - 10 ? font_huge : font_num;
      cv.fillCircle(cx, cy, 118, th.accentSoft, 120);
      cv.text(cx, cy + f.ascent / 2 - 6, b, f, th.text, CENTER);
      break;
    }
    case WSource::Stopwatch: {
      uint32_t ms = w.swAccum + (w.swRunning ? millis() - w.swStart : 0);
      uint32_t s = ms / 1000;
      float frac = (ms % 60000) / 60000.0f;
      cv.arc(cx, cy, 112, 10, 0, 360, th.surface2);
      if (frac > 0.002f) cv.arc(cx, cy, 112, 10, 0, frac * 360, th.accent);
      if (s >= 3600) snprintf(b, sizeof(b), "%lu:%02lu:%02lu", (unsigned long)(s / 3600), (unsigned long)(s / 60 % 60), (unsigned long)(s % 60));
      else snprintf(b, sizeof(b), "%02lu:%02lu", (unsigned long)(s / 60), (unsigned long)(s % 60));
      const KFont& f = s >= 3600 ? font_big : font_num;
      cv.text(cx, cy + 20, b, f, th.text, CENTER);
      snprintf(b, sizeof(b), ",%lu", (unsigned long)(ms / 100 % 10));
      cv.text(cx, cy + 62, b, font_h1, w.swRunning ? th.accent : th.muted, CENTER);
      break;
    }
    case WSource::Time: {
      formatTime(b, sizeof(b), false);
      if (!b[0]) {
        drawCentered(cv, "Uhrzeit folgt mit WLAN", r, th, th.muted);
        break;
      }
      bool analog = wdata(w, "mode", "digital") == "analog";
      bool secs = g_settings.showSeconds;
      if (analog) {
        drawAnalog(cv, cx, cy - 14, fminf(r.w, r.h) / 2 - 22, th, secs);
        formatDate(b, sizeof(b), true);
        cv.text(cx, r.y + r.h - 6, b, font_body, th.muted, CENTER);
        break;
      }
      time_t now = time(nullptr);
      struct tm t;
      localtime_r(&now, &t);
      if (secs) {
        // Stunden:Minuten groß, Sekunden in Akzentfarbe daneben
        char s2[8];
        snprintf(s2, sizeof(s2), ":%02d", t.tm_sec);
        int w1 = Canvas::textWidth(b, font_num), w2 = Canvas::textWidth(s2, font_h1);
        int x0 = cx - (w1 + w2) / 2;
        cv.text(x0, cy + 22, b, font_num, th.text);
        cv.text(x0 + w1, cy + 22, s2, font_h1, th.accent);
      } else {
        cv.text(cx, cy + 10, b, font_huge, th.text, CENTER);
        float p = t.tm_sec / 60.0f;
        cv.fillRoundRect(cx - 80, cy + 50, 160, 6, 3, th.surface2);
        cv.fillRoundRect(cx - 80, cy + 50, 6 + 154 * p, 6, 3, th.accent);
      }
      formatDate(b, sizeof(b), true);
      cv.text(cx, cy + 96, b, font_body, th.muted, CENTER);
      cv.text(cx, r.y + r.h - 4, "Antippen: analog", font_cap, th.faint, CENTER);
      break;
    }
    case WSource::Date: {
      if (!net::timeValid()) {
        drawCentered(cv, "Uhrzeit wird synchronisiert …", r, th, th.muted);
        break;
      }
      time_t now = time(nullptr);
      struct tm t;
      localtime_r(&now, &t);
      cv.text(cx, cy - 78, kWeekdays[t.tm_wday], font_h1, th.accent, CENTER);
      snprintf(b, sizeof(b), "%d", t.tm_mday);
      cv.text(cx, cy + 48, b, font_huge, th.text, CENTER);
      snprintf(b, sizeof(b), "%s %d", kMonths[t.tm_mon], t.tm_year + 1900);
      cv.text(cx, cy + 92, b, font_title, th.muted, CENTER);
      break;
    }
    case WSource::Calendar: {
      time_t now = time(nullptr);
      struct tm t;
      localtime_r(&now, &t);
      int year = t.tm_year + 1900, month = t.tm_mon + w.calOffset;
      while (month < 0) { month += 12; year--; }
      while (month > 11) { month -= 12; year++; }
      snprintf(b, sizeof(b), "%s %d", kMonths[month], year);
      cv.text(r.x + 6, r.y + 22, b, font_title, th.text);
      // Info-Zeile: ausgewählter Tag (oder heute) mit Wochentag und Kalenderwoche
      {
        int sd = wdata(w, "selDay", "0").toInt(), sm = wdata(w, "selMon", "0").toInt(), sy = wdata(w, "selYear", "0").toInt();
        if (!(sy == year && sm == month + 1 && sd > 0)) { sd = net::timeValid() && w.calOffset == 0 ? t.tm_mday : 0; sm = month + 1; sy = year; }
        if (sd > 0) {
          struct tm q = {};
          q.tm_year = sy - 1900; q.tm_mon = sm - 1; q.tm_mday = sd; q.tm_hour = 12;
          mktime(&q);
          snprintf(b, sizeof(b), "%s, %d.%d. · KW %d", kWeekdays[q.tm_wday], sd, sm, isoWeek(sy, sm, sd));
          cv.text(r.x + 6, r.y + 44, b, font_cap, th.accent);
        }
      }
      struct tm first = {};
      first.tm_year = year - 1900;
      first.tm_mon = month;
      first.tm_mday = 1;
      first.tm_hour = 12;
      mktime(&first);
      int startCol = (first.tm_wday + 6) % 7;  // Montag = 0
      static const int dim[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
      int days = dim[month] + ((month == 1 && ((year % 4 == 0 && year % 100 != 0) || year % 400 == 0)) ? 1 : 0);
      // Spalte 0 = Kalenderwoche, Spalten 1..7 = Mo..So
      const int kwW = 30;
      int cw = (r.w - kwW) / 7;
      int gy = r.y + 54;
      cv.text(r.x + kwW / 2, gy + 14, "KW", font_cap, th.faint, CENTER);
      for (int i = 0; i < 7; i++)
        cv.text(r.x + kwW + i * cw + cw / 2, gy + 14, kWeekdaysShort[(i + 1) % 7], font_cap, i >= 5 ? th.faint : th.muted, CENTER);
      int rowH = (r.h - (gy - r.y) - 30) / 6;
      if (rowH > 40) rowH = 40;
      int selD = wdata(w, "selDay", "0").toInt(), selM = wdata(w, "selMon", "0").toInt(), selY = wdata(w, "selYear", "0").toInt();
      int lastRow = -1;
      for (int d = 1; d <= days; d++) {
        int idx = startCol + d - 1;
        int col = idx % 7, row = idx / 7;
        int dx = r.x + kwW + col * cw + cw / 2, dy = gy + 30 + row * rowH + rowH / 2;
        if (row != lastRow) {
          lastRow = row;
          snprintf(b, sizeof(b), "%d", isoWeek(year, month + 1, d));
          cv.text(r.x + kwW / 2, dy + 5, b, font_cap, th.faint, CENTER);
        }
        bool today = net::timeValid() && w.calOffset == 0 && d == t.tm_mday;
        bool sel = selD == d && selM == month + 1 && selY == year;
        snprintf(b, sizeof(b), "%d", d);
        if (today) {
          cv.fillCircle(dx, dy, 16, th.accent);
          cv.text(dx, dy + 6, b, font_bodyb, th.onAccent, CENTER);
        } else if (sel) {
          cv.strokeCircle(dx, dy, 15, 2.5f, th.accent);
          cv.text(dx, dy + 6, b, font_bodyb, th.text, CENTER);
        } else {
          cv.text(dx, dy + 6, b, font_body, col >= 5 ? th.muted : th.text, CENTER);
        }
      }
      break;
    }
    case WSource::Text:
      drawCentered(cv, w.displayText.c_str(), r, th, th.text);
      break;
    case WSource::Flow: {
      int n = w.steps.size();
      if (w.step < 0 || w.step >= n) w.step = 0;
      // Fortschritt als Text (Punkte sähen aus wie die Seitenpunkte zum Wischen)
      snprintf(b, sizeof(b), "Schritt %d von %d", w.step + 1, n);
      cv.text(cx, r.y + 16, b, font_cap, th.muted, CENTER);
      drawCentered(cv, w.steps[w.step].text.c_str(), {r.x, r.y + 24, r.w, r.h - 24}, th, th.text);
      break;
    }
    default: break;
  }
}

void drawEmptyState(Canvas& cv, Rect r, const Theme& th, uint32_t icon, const char* title, const char* text) {
  int cx = r.x + r.w / 2, cy = r.y + r.h / 2 - 30;
  cv.fillCircle(cx, cy - 20, 38, th.surface2);
  cv.icon(icon, cx, cy - 20, icons_32, th.muted);
  cv.text(cx, cy + 46, title, font_title, th.text, CENTER);
  cv.textBox(r.x + 10, cy + 60, r.w - 20, text, font_body, th.muted, CENTER, 4, 4);
}

}  // namespace

// Eine Reihe, wenn Symbol-Knöpfe (ohne Text) dabei sind und alles hineinpasst: Symbol-Knöpfe kompakt,
// beschriftete teilen sich den Rest (z. B. ⏮ · Abspielen · ⏭)
constexpr int kIconBtnW = 64;
bool oneRow(const std::vector<WButton>& bs) {
  int n = bs.size();
  if (n < 3 || n > 4) return false;
  int iconOnly = 0, need = 0;
  for (auto& b : bs) {
    if (!b.label.length()) iconOnly++;
    else need += Canvas::textWidth(b.label.c_str(), font_bodyb) + 32;
  }
  if (!iconOnly || iconOnly == n) return iconOnly == n;
  return need + iconOnly * kIconBtnW + (n - 1) * 10 <= LCD_W - 36;
}

int rowsOf(const Widget& w) {
  const auto& bs = buttonsOf(w);
  return oneRow(bs) ? 1 : rowsFor(bs.size());
}

int primaryButton(const Widget& w) {  // erster beschrifteter Knopf ist der Hauptknopf
  const auto& bs = buttonsOf(w);
  for (int i = 0; i < (int)bs.size(); i++)
    if (bs[i].label.length()) return i + 1;
  return 1;
}

Rect contentRect(const Widget& w) {
  int rows = rowsOf(w);
  int bottom = rows ? kBottom - rows * kBtnH - (rows - 1) * 10 - 14 : kBottom;
  return {18, kHeaderH + 8, LCD_W - 36, bottom - kHeaderH - 8};
}

Rect buttonRect(const Widget& w, int index) {
  const auto& bs = buttonsOf(w);
  int n = bs.size();
  int i = index - 1;
  if (oneRow(bs)) {
    int iconOnly = 0, labeled = 0;
    for (auto& b : bs) (b.label.length() ? labeled : iconOnly)++;
    int gap = 10, avail = LCD_W - 36 - (n - 1) * gap;
    int lw = labeled ? (avail - iconOnly * kIconBtnW) / labeled : 0;
    int iw = labeled ? kIconBtnW : avail / n;
    int x = 18;
    for (int k = 0; k < i; k++) x += (bs[k].label.length() ? lw : iw) + gap;
    return {x, kBottom - kBtnH, bs[i].label.length() ? lw : iw, kBtnH};
  }
  int rows = rowsFor(n);
  int perRow = n <= 2 ? n : 2;
  int row = n <= 2 ? 0 : i / 2;
  int col = n <= 2 ? i : i % 2;
  int inRow = (n > 2 && row == rows - 1 && (n % 2)) ? 1 : perRow;
  if (n == 3 && row == 1) inRow = 1;
  int gap = 10;
  int bw = (LCD_W - 36 - (inRow - 1) * gap) / inRow;
  int y = kBottom - rows * kBtnH - (rows - 1) * gap + row * (kBtnH + gap);
  return {18 + col * (bw + gap), y, bw, kBtnH};
}

int buttonAt(const Widget& w, int x, int y) {
  int n = buttonsOf(w).size();
  for (int i = 1; i <= n; i++) {
    Rect r = buttonRect(w, i);
    if (x >= r.x - 4 && x < r.x + r.w + 4 && y >= r.y - 6 && y < r.y + r.h + 6) return i;
  }
  return 0;
}

bool needsAnimation(const Widget& w) {
  if (w.animate && w.L) return true;
  if (w.src == WSource::Stopwatch && w.swRunning) return true;
  return false;
}

void swipeVertical(Widget& w, int dir) {
  if (w.view == WView::Text && w.textPages > 1) {
    w.textPage = constrain(w.textPage + dir, 1, w.textPages);
    w.dirty = true;
  } else if (w.view == WView::Grid) {
    w.gridPage = max(0, w.gridPage + dir);
    w.dirty = true;
  } else if (w.src == WSource::Calendar) {
    w.calOffset += dir;
    w.dirty = true;
  } else if (w.L && w.hasTouch) {
    // eigene Lua-Seiten: senkrechtes Wischen als on_touch(0, 0, "up"/"down") (z. B. für Listen)
    wm::touch(w, 0, 0, dir > 0 ? "up" : "down");
  }
}

bool tapContent(Widget& w, int x, int y) {
  Rect r = contentRect(w);
  if (!r.contains(x, y)) return false;
  if (!w.isScript() && w.src == WSource::Time) {
    bool analog = wdata(w, "mode", "digital") == "analog";
    w.data["mode"] = analog ? "s:digital" : "s:analog";
    w.dataDirty = true;
    w.dirty = true;
    return true;
  }
  if (!w.isScript() && w.src == WSource::Calendar) {
    time_t now = time(nullptr);
    struct tm t;
    localtime_r(&now, &t);
    int year = t.tm_year + 1900, month = t.tm_mon + w.calOffset;
    while (month < 0) { month += 12; year--; }
    while (month > 11) { month -= 12; year++; }
    struct tm first = {};
    first.tm_year = year - 1900; first.tm_mon = month; first.tm_mday = 1; first.tm_hour = 12;
    mktime(&first);
    int startCol = (first.tm_wday + 6) % 7;
    const int kwW = 30;
    int cw = (r.w - kwW) / 7, gy = r.y + 54, rowH = min(40, (r.h - 54 - 30) / 6);
    int col = (x - r.x - kwW) / cw, row = (y - (gy + 30)) / rowH;
    if (x < r.x + kwW || col < 0 || col > 6 || row < 0 || row > 5) return false;
    int d = row * 7 + col - startCol + 1;
    static const int dim[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    int days = dim[month] + ((month == 1 && ((year % 4 == 0 && year % 100 != 0) || year % 400 == 0)) ? 1 : 0);
    if (d < 1 || d > days) return false;
    w.data["selDay"] = "n:" + String(d);
    w.data["selMon"] = "n:" + String(month + 1);
    w.data["selYear"] = "n:" + String(year);
    w.dirty = true;
    return true;
  }
  if (w.L && w.hasTouch) {
    wm::touch(w, x - r.x, y - r.y, "tap");
    return true;
  }
  return false;
}

// Nur der Inhaltsbereich (ohne Kopfzeile und Buttons)
void drawContent(Canvas& cv, Widget& w, int ox, const Theme& th) {
  cv.setOrigin(0, 0);
  Rect r = contentRect(w);
  Rect sr = {r.x + ox, r.y, r.w, r.h};

  bool blocked = w.isScript() && !w.L;
  if (blocked) {
    if (wm::safeMode())
      drawEmptyState(cv, sr, th, ICON_WARNING, "Abgesicherter Modus", "Widgets sind beim Start mit gedrückter BOOT-Taste deaktiviert.");
    else if (w.needsGrant() && !w.granted)
      drawEmptyState(cv, sr, th, ICON_LOCK, "Freigabe nötig", "Tippe hier, um die Zugriffe dieses Widgets zu erlauben.");
    else
      drawEmptyState(cv, sr, th, ICON_ERROR, "Widget gestoppt",
                     w.error.length() ? w.error.c_str() : "Tippe hier, um es neu zu starten.");
  } else if (w.isScript()) {
    if (w.hasDraw) {
      DrawCtx& dc = drawCtx();
      Rect clip = cv.clip();
      cv.setClip(max(sr.x, clip.x), sr.y, min(sr.x + sr.w, clip.x + clip.w) - max(sr.x, clip.x), sr.h);
      cv.setOrigin(sr.x, sr.y);
      dc = {&cv, r, &th, true};
      uint32_t tl = micros();
      runtime::callDraw(w);
      g_luaDrawUs = micros() - tl;
      dc.active = false;
      cv.setOrigin(0, 0);
      cv.setClip(clip.x, clip.y, clip.w, clip.h);
    } else {
      switch (w.view) {
        case WView::Show: {
          Rect tr = sr;
          if (!w.plot.empty()) {
            tr.h -= 140;
            drawPlot(cv, w.plot, {sr.x, sr.y + sr.h - 130, sr.w, 124}, th);
          }
          drawCentered(cv, w.show.c_str(), tr, th, th.text);
          break;
        }
        case WView::Text: drawText(cv, w, sr, th); break;
        case WView::Card: drawCard(cv, w, sr, th); break;
        case WView::Grid: drawGrid(cv, w, sr, th); break;
        default: {
          // Ladeanimation
          float t = millis() / 1000.0f;
          for (int i = 0; i < 3; i++) {
            float a = 0.5f + 0.5f * sinf(t * 5 - i * 0.8f);
            cv.fillCircle(sr.x + sr.w / 2 - 20 + i * 20, sr.y + sr.h / 2, 5, th.accent, (uint8_t)(60 + 195 * a));
          }
          if (!w.plot.empty()) drawPlot(cv, w.plot, {sr.x, sr.y + sr.h - 130, sr.w, 124}, th);
        }
      }
    }
  } else {
    drawSchema1(cv, w, sr, th);
  }

  // Fehlerhinweis
  if (w.error.length() && !blocked) {
    int bh = 52;
    int by = sr.y + sr.h - bh;
    cv.fillRoundRect(sr.x, by, sr.w, bh, 16, mixColor(th.surface, th.bad, 50));
    cv.icon(ICON_ERROR, sr.x + 24, by + bh / 2, icons_24, th.bad);
    cv.textBox(sr.x + 44, by + 8, sr.w - 56, w.error.c_str(), font_cap, th.text, LEFT, 2, 2);
  }

}

void draw(Canvas& cv, Widget& w, int ox, const Theme& th, uint32_t pressedBtn) {
  cv.setOrigin(0, 0);
  drawHeaderImpl(cv, w, th, ox);
  drawContent(cv, w, ox, th);
  w.buttonsChanged = false;
  // Buttons
  const auto& bs = buttonsOf(w);
  for (int i = 1; i <= (int)bs.size(); i++) {
    Rect br = buttonRect(w, i);
    br.x += ox;
    uint32_t ic = bs[i - 1].icon.length() ? iconByName(bs[i - 1].icon.c_str()) : 0;
    drawButton(cv, br, bs[i - 1].label.c_str(), ic, i == primaryButton(w) ? BtnStyle::Primary : BtnStyle::Secondary, th,
               pressedBtn == (uint32_t)i);
  }
}

void drawContentOnly(Canvas& cv, Widget& w, const Theme& th) {
  Rect r = contentRect(w);
  cv.resetClip();
  cv.setClip(r.x - 2, r.y - 2, r.w + 4, r.h + 4);
  cv.setOrigin(0, 0);
  cv.fill(th.bg);
  drawContent(cv, w, 0, th);
  cv.resetClip();
}

bool needsTick(const Widget& w) {
  if (w.isScript()) return false;  // Lua-Widgets melden Änderungen selbst (kumiki.redraw)
  return w.src == WSource::Time || (w.src == WSource::Stopwatch && w.swRunning);
}

void drawHeader(Canvas& cv, const Widget& w, int ox, const Theme& th) { drawHeaderImpl(cv, w, th, ox); }

// Jedes aktive Widget kann unter den Augen erscheinen (eigene Kachel oder automatische Kurzansicht)
bool canShowOnFace(const Widget& w) { return w.enabled && (!w.isScript() || w.L); }

// Kurzansicht für Widgets ohne eigene Kachel
static void autoFace(const Widget& w, String& title, String& value) {
  char b[48];
  title = w.name;
  if (!w.isScript()) {
    switch (w.src) {
      case WSource::Counter: value = String(w.counter); break;
      case WSource::Stopwatch: {
        uint32_t ms = w.swAccum + (w.swRunning ? millis() - w.swStart : 0), sec = ms / 1000;
        snprintf(b, sizeof(b), "%02lu:%02lu", (unsigned long)(sec / 60), (unsigned long)(sec % 60));
        value = b;
        if (w.swRunning) title += " · läuft";
        break;
      }
      case WSource::Time: formatTime(b, sizeof(b), g_settings.showSeconds); value = b; break;
      case WSource::Date: formatDate(b, sizeof(b), false); value = b; break;
      case WSource::Calendar: {
        if (net::timeValid()) {
          time_t now = time(nullptr);
          struct tm t;
          localtime_r(&now, &t);
          snprintf(b, sizeof(b), "KW %d · %s", isoWeek(t.tm_year + 1900, t.tm_mon + 1, t.tm_mday), kWeekdaysShort[t.tm_wday]);
          value = b;
        }
        break;
      }
      case WSource::Text: value = w.displayText; break;
      case WSource::Flow:
        if (w.step >= 0 && w.step < (int)w.steps.size()) value = w.steps[w.step].text;
        break;
      default: break;
    }
    return;
  }
  if (w.view == WView::Show) value = w.show;
  else if (w.view == WView::Card && !w.card.empty()) value = w.card.size() > 1 ? w.card[1] : w.card[0];
  else if (w.view == WView::Text) {
    int nl = w.text.indexOf('\n');
    value = nl > 0 ? w.text.substring(0, nl) : w.text;
  } else if (w.view == WView::Grid) value = w.gridTitle;
}

void drawFaceCard(Canvas& cv, Widget& w, const Rect& r, const Theme& th) {
  cv.fillRoundRect(r.x, r.y, r.w, r.h, 22, th.surface);
  if (w.hasFace && w.L) {
    DrawCtx& dc = drawCtx();
    Rect clip = cv.clip();
    Rect in = {r.x + 12, r.y + 10, r.w - 24, r.h - 20};
    cv.setClip(max(in.x, clip.x), in.y, min(in.x + in.w, clip.x + clip.w) - max(in.x, clip.x), in.h);
    cv.setOrigin(in.x, in.y);
    dc = {&cv, in, &th, true};
    runtime::callFace(w);
    dc.active = false;
    cv.setOrigin(0, 0);
    cv.setClip(clip.x, clip.y, clip.w, clip.h);
    return;
  }
  // Tischuhr: kleine Analoguhr statt nur einer zweiten Digitalanzeige
  if (!w.isScript() && w.src == WSource::Time && net::timeValid()) {
    Theme t2 = th;
    t2.surface = th.surface2;
    char tb[16], db[48];
    formatTime(tb, sizeof(tb), g_settings.showSeconds);
    formatDate(db, sizeof(db), false);
    if (r.w < 200) {
      float R = fminf(r.w, r.h) / 2 - 12;
      drawAnalog(cv, r.x + r.w / 2, r.y + r.h / 2, R, t2, g_settings.showSeconds);
    } else {
      float R = fminf(r.h / 2 - 12, 52);
      drawAnalog(cv, r.x + 14 + R, r.y + r.h / 2, R, t2, g_settings.showSeconds);
      int x = r.x + 30 + 2 * R, tw = r.x + r.w - x - 12;
      cv.textFit(x, r.y + r.h / 2 - 6, tw, db, font_cap, th.muted);
      cv.textFit(x, r.y + r.h / 2 + 20, tw, tb, Canvas::textWidth(tb, font_h1) <= tw ? font_h1 : font_title, th.text);
    }
    return;
  }
  String autoTitle, autoValue;
  if (!w.faceData) autoFace(w, autoTitle, autoValue);
  uint32_t ic = iconByName((w.faceIcon.length() ? w.faceIcon : w.iconName).c_str());
  String title0 = w.faceData ? (w.faceTitle.length() ? w.faceTitle : w.name) : autoTitle;
  const String& value0 = w.faceData ? w.faceValue : autoValue;
  if (r.w < 200) {
    // schmale Kachel: Icon + Titel oben, Wert darunter – so groß wie möglich, als Block vertikal zentriert
    const char* v = value0.length() ? value0.c_str() : w.name.c_str();
    int vw = r.w - 26;
    bool tall = r.h > 140;
    const KFont* vf = &font_bodyb;
    if (tall && Canvas::textWidth(v, font_h1) <= vw) vf = &font_h1;
    else if (Canvas::textWidth(v, font_title) <= vw) vf = &font_title;
    int maxLines = tall ? 3 : 2;
    int vh = cv.textBox(r.x + 14, 0, vw, v, *vf, th.text, LEFT, 2, maxLines, false);
    int block = 24 + 8 + vh;
    int y = r.y + max(14, (r.h - block) / 2);
    int tx = r.x + 14;
    if (ic) {
      cv.icon(ic, r.x + 24, y + 10, icons_24, th.accent);
      tx = r.x + 42;
    }
    cv.textFit(tx, y + 15, r.x + r.w - tx - 10, title0.c_str(), font_cap, th.muted);
    cv.textBox(r.x + 14, y + 32, vw, v, *vf, th.text, LEFT, 2, maxLines);
    return;
  }
  int x = r.x + 16;
  if (ic) {
    cv.fillCircle(r.x + 34, r.y + r.h / 2, 20, th.accentSoft);
    cv.icon(ic, r.x + 34, r.y + r.h / 2, icons_24, th.accent);
    x = r.x + 64;
  }
  int tw = r.x + r.w - x - 12;
  String title = w.faceData ? (w.faceTitle.length() ? w.faceTitle : w.name) : autoTitle;
  const String& value = w.faceData ? w.faceValue : autoValue;
  if (value.length()) {
    // Wert so groß wie möglich, ohne abzuschneiden: H1 -> Titel -> zwei Zeilen fett
    const char* v = value.c_str();
    if (Canvas::textWidth(v, font_h1) <= tw) {
      cv.textFit(x, r.y + r.h / 2 - 6, tw, title.c_str(), font_cap, th.muted);
      cv.textFit(x, r.y + r.h / 2 + 20, tw, v, font_h1, th.text);
    } else if (Canvas::textWidth(v, font_title) <= tw) {
      cv.textFit(x, r.y + r.h / 2 - 4, tw, title.c_str(), font_cap, th.muted);
      cv.textFit(x, r.y + r.h / 2 + 18, tw, v, font_title, th.text);
    } else {
      int lines = Canvas::textWidth(v, font_bodyb) <= tw ? 1 : 2;
      int top = r.y + r.h / 2 - (17 + 4 + lines * 22) / 2;
      cv.textFit(x, top + 13, tw, title.c_str(), font_cap, th.muted);
      cv.textBox(x, top + 21, tw, v, font_bodyb, th.text, LEFT, 2, 2);
    }
  } else {
    cv.textFit(x, r.y + r.h / 2 + 7, tw, title.c_str(), font_title, th.text);
  }
}

}  // namespace wview

int paginate(Widget& w) {
  std::vector<Line> lines;
  int lpp;
  int pages = wview::paginateLines(w, lines, lpp);
  w.textPages = pages;
  return pages;
}

}  // namespace ui
