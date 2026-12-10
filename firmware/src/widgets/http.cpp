#include <algorithm>
#include "http.h"
#include "esp_http_client.h"
#include "esp_crt_bundle.h"
#include "esp_heap_caps.h"
#include "../config.h"

namespace httpq {
namespace {
struct Job {
  uint32_t token;
  uint8_t kind;  // 0 Anfrage, 1 Feed
  String* method;
  String* url;
  std::string* body;
  std::vector<std::pair<String, String>>* headers;
};
QueueHandle_t s_jobs = nullptr;
QueueHandle_t s_results = nullptr;

esp_http_client_method_t toMethod(const String& m) {
  if (m == "POST") return HTTP_METHOD_POST;
  if (m == "PUT") return HTTP_METHOD_PUT;
  if (m == "PATCH") return HTTP_METHOD_PATCH;
  if (m == "DELETE") return HTTP_METHOD_DELETE;
  return HTTP_METHOD_GET;
}

void finish(Job& j, Result& r) {
  delete j.method;
  delete j.url;
  delete j.body;
  delete j.headers;
  if (xQueueSend(s_results, &r, pdMS_TO_TICKS(1000)) != pdTRUE && r.body) free(r.body);
}

void run(Job& j) {
  Result r = {};
  r.token = j.token;
  esp_http_client_config_t cfg = {};
  cfg.url = j.url->c_str();
  cfg.method = toMethod(*j.method);
  cfg.timeout_ms = 15000;
  cfg.crt_bundle_attach = esp_crt_bundle_attach;
  cfg.disable_auto_redirect = true;
  cfg.buffer_size = 2048;
  cfg.buffer_size_tx = 2048;
  cfg.user_agent = "KumiOS/" KUMIOS_VERSION;
  esp_http_client_handle_t c = esp_http_client_init(&cfg);
  if (!c) {
    strlcpy(r.err, "HTTP-Client nicht verfügbar", sizeof(r.err));
    finish(j, r);
    return;
  }
  for (auto& h : *j.headers) esp_http_client_set_header(c, h.first.c_str(), h.second.c_str());
  esp_err_t e = esp_http_client_open(c, j.body->size());
  if (e != ESP_OK) {
    snprintf(r.err, sizeof(r.err), "Verbindung fehlgeschlagen (%s)", esp_err_to_name(e));
    esp_http_client_cleanup(c);
    finish(j, r);
    return;
  }
  if (!j.body->empty()) {
    int w = esp_http_client_write(c, j.body->data(), j.body->size());
    if (w < 0) {
      strlcpy(r.err, "Senden fehlgeschlagen", sizeof(r.err));
      esp_http_client_cleanup(c);
      finish(j, r);
      return;
    }
  }
  int64_t cl = esp_http_client_fetch_headers(c);
  r.status = esp_http_client_get_status_code(c);
  if (cl > MAX_HTTP_BYTES) {
    strlcpy(r.err, "Antwort größer als 32 KiB", sizeof(r.err));
  } else {
    char* buf = (char*)heap_caps_malloc(MAX_HTTP_BYTES + 1, MALLOC_CAP_SPIRAM);
    size_t got = 0;
    if (!buf) {
      strlcpy(r.err, "kein Speicher", sizeof(r.err));
    } else {
      for (;;) {
        int n = esp_http_client_read(c, buf + got, MAX_HTTP_BYTES - got);
        if (n < 0) {
          strlcpy(r.err, "Lesefehler", sizeof(r.err));
          break;
        }
        if (n == 0) break;
        got += n;
        if (got >= MAX_HTTP_BYTES) {
          // Rest prüfen: wenn noch Daten kommen, ist die Antwort zu groß
          char probe[16];
          if (esp_http_client_read(c, probe, sizeof(probe)) > 0) strlcpy(r.err, "Antwort größer als 32 KiB", sizeof(r.err));
          break;
        }
      }
      if (r.err[0]) {
        free(buf);
      } else {
        buf[got] = 0;
        r.body = buf;
        r.len = got;
      }
    }
  }
  esp_http_client_close(c);
  esp_http_client_cleanup(c);
  finish(j, r);
}

// ---------------------------------------------------------------- Podcast-Feeds
// Feeds sind oft mehrere MB groß (lange Shownotes). Gelesen wird in Blöcken; jede vollständige <item>…</item>
// wird ausgewertet und verworfen. Alles liegt im PSRAM.
constexpr size_t FEED_BUF = 96 * 1024;   // Lesepuffer (eine Folge muss hineinpassen, sonst wird sie gekürzt)
constexpr size_t FEED_SLOT = 768;        // Platz je Folge (Kennung, Titel, Datum, Adresse, Dauer)
constexpr size_t FEED_OUT = FEED_MAX_EPISODES * FEED_SLOT + 1024;  // Ergebnis
constexpr uint32_t FEED_MAX_MS = 45000;

// Inhalt von <tag …>…</tag> innerhalb [a, e); CDATA und die üblichen Entities werden aufgelöst
String feedTag(const char* a, const char* e, const char* tag, size_t maxLen) {
  size_t tl = strlen(tag);
  const char* p = a;
  while (p && p < e) {
    p = strstr(p, "<");
    if (!p || p >= e) return String();
    if (!strncmp(p + 1, tag, tl) && (p[1 + tl] == '>' || p[1 + tl] == ' ')) break;
    p++;
  }
  if (!p || p >= e) return String();
  const char* v = strchr(p, '>');
  if (!v || v >= e) return String();
  v++;
  String close = String("</") + tag + ">";
  const char* z = strstr(v, close.c_str());
  if (!z || z > e) return String();
  if (!strncmp(v, "<![CDATA[", 9)) {
    v += 9;
    const char* ce = strstr(v, "]]>");
    if (ce && ce < z) z = ce;
  }
  while (v < z && isspace((uint8_t)*v)) v++;
  while (z > v && isspace((uint8_t)z[-1])) z--;
  String out;
  out.reserve(min((size_t)(z - v), maxLen) + 4);
  for (const char* q = v; q < z && out.length() < maxLen; q++) {
    char c = *q;
    if (c == '&') {
      static const struct { const char* e; char c; } ents[] = {{"&amp;", '&'}, {"&lt;", '<'}, {"&gt;", '>'}, {"&quot;", '"'},
                                                              {"&apos;", '\''}, {"&#39;", '\''}, {"&#x27;", '\''}};
      bool hit = false;
      for (auto& en : ents) {
        size_t n = strlen(en.e);
        if (q + n <= z && !strncmp(q, en.e, n)) {
          out += en.c;
          q += n - 1;
          hit = true;
          break;
        }
      }
      if (hit) continue;
    }
    if (c == '\x1e' || c == '\x1f' || c == '\r' || c == '\n' || c == '\t') c = ' ';
    out += c;
  }
  // nicht mitten in einem UTF-8-Zeichen abschneiden
  if (out.length() >= maxLen) {
    size_t n = out.length();
    while (n > 0 && ((uint8_t)out[n - 1] & 0xC0) == 0x80) n--;
    if (n > 0 && ((uint8_t)out[n - 1] & 0xC0) == 0xC0) n--;
    out = out.substring(0, n) + "…";
  }
  return out;
}

// Attribut name="…" im ersten <tag …> innerhalb [a, e)
String feedAttr(const char* a, const char* e, const char* tag, const char* name) {
  String open = String("<") + tag;
  const char* p = strstr(a, open.c_str());
  if (!p || p >= e) return String();
  const char* gt = strchr(p, '>');
  if (!gt || gt > e) return String();
  String key = String(name) + "=";
  for (const char* q = p; q && q < gt; q++) {
    q = strstr(q, key.c_str());
    if (!q || q >= gt) break;
    if (isspace((uint8_t)q[-1])) {
      char quote = q[key.length()];
      if (quote != '"' && quote != '\'') break;
      const char* v = q + key.length() + 1;
      const char* z = strchr(v, quote);
      if (!z || z > gt) break;
      String r(v, z - v);
      r.replace("&amp;", "&");
      return r;
    }
  }
  return String();
}

// „Tue, 01 Dec 2026 21:53:00 +0100“ -> „1. Dez. 2026“ (Jahr nur, wenn nicht das aktuelle)
String shortDate(const String& rfc) {
  static const char* en[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
  static const char* de[] = {"Jan.", "Feb.", "März", "Apr.", "Mai", "Juni", "Juli", "Aug.", "Sep.", "Okt.", "Nov.", "Dez."};
  int d = 0, y = 0;
  char mon[4] = {0};
  const char* p = rfc.c_str();
  const char* comma = strchr(p, ',');
  if (comma) p = comma + 1;
  if (sscanf(p, " %d %3s %d", &d, mon, &y) < 3) return String();
  for (int i = 0; i < 12; i++)
    if (!strcasecmp(mon, en[i])) {
      time_t now = time(nullptr);
      struct tm lt;
      localtime_r(&now, &lt);
      char b[32];
      if (lt.tm_year + 1900 != y) snprintf(b, sizeof(b), "%d. %s %d", d, de[i], y);
      else snprintf(b, sizeof(b), "%d. %s", d, de[i]);
      return b;
    }
  return String();
}

// pubDate (RFC 822, „Wed, 10 Oct 2018 12:44:21 +0000“) -> Sekunden seit 1970 (0 = unbekannt); nur zum Sortieren
uint32_t feedEpoch(const String& rfc) {
  static const char* en[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
  int d = 0, y = 0, hh = 0, mm = 0, ss = 0;
  char mon[4] = {0};
  const char* p = rfc.c_str();
  const char* comma = strchr(p, ',');
  if (comma) p = comma + 1;
  if (sscanf(p, " %d %3s %d %d:%d:%d", &d, mon, &y, &hh, &mm, &ss) < 3 || y < 1970 || y > 2200) return 0;
  int m = -1;
  for (int i = 0; i < 12; i++)
    if (!strcasecmp(mon, en[i])) m = i;
  if (m < 0) return 0;
  // Tage seit 1970 (proleptischer Gregorianischer Kalender)
  int yy = y - (m < 2);
  int era = yy / 400;
  int yoe = yy - era * 400;
  int mp = (m + 10) % 12;  // März = 0
  int doy = (153 * mp + 2) / 5 + d - 1;
  int doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  long days = (long)era * 146097 + doe - 719468;
  return (uint32_t)(days * 86400L + hh * 3600L + mm * 60L + ss);
}

// <itunes:duration>: „1:02:03“, „62:03“ oder Sekunden
uint32_t parseDuration(const String& s) {
  uint32_t parts[3] = {0, 0, 0};
  int n = 0;
  const char* p = s.c_str();
  while (*p && n < 3) {
    parts[n++] = strtoul(p, (char**)&p, 10);
    if (*p == ':') p++;
    else break;
  }
  if (n == 3) return parts[0] * 3600 + parts[1] * 60 + parts[2];
  if (n == 2) return parts[0] * 60 + parts[1];
  return n == 1 ? parts[0] : 0;
}

uint32_t fnv1a(const String& s) {
  uint32_t h = 2166136261u;
  for (size_t i = 0; i < s.length(); i++) {
    h ^= (uint8_t)s[i];
    h *= 16777619u;
  }
  return h;
}

struct Out {
  char* p;
  size_t len = 0;
  size_t cap = FEED_OUT;
  bool add(const String& field, char sep) {
    if (len + field.length() + 2 > cap) return false;
    memcpy(p + len, field.c_str(), field.length());
    len += field.length();
    p[len++] = sep;
    return true;
  }
};

// Die neuesten FEED_MAX_EPISODES Folgen behalten – egal ob der Feed neueste oder älteste zuerst liefert.
struct Slot {
  uint32_t epoch;
  uint32_t seq;  // Reihenfolge im Feed (bei gleichem oder fehlendem Datum gilt sie)
  uint16_t len;
  char data[FEED_SLOT];
};
// a ist neuer (soll weiter oben stehen) als b
inline bool newer(uint32_t ea, uint32_t sa, uint32_t eb, uint32_t sb) { return ea != eb ? ea > eb : sa < sb; }

void runFeed(Job& j) {
  Result r = {};
  r.token = j.token;
  r.kind = 1;
  char* buf = (char*)heap_caps_malloc(FEED_BUF + 1, MALLOC_CAP_SPIRAM);
  Slot* slots = (Slot*)heap_caps_malloc(sizeof(Slot) * FEED_MAX_EPISODES, MALLOC_CAP_SPIRAM);
  Out out;
  out.p = (char*)heap_caps_malloc(FEED_OUT + 1, MALLOC_CAP_SPIRAM);
  if (!buf || !out.p || !slots) {
    strlcpy(r.err, "kein Speicher", sizeof(r.err));
    if (buf) free(buf);
    if (out.p) free(out.p);
    if (slots) free(slots);
    finish(j, r);
    return;
  }
  esp_http_client_config_t cfg = {};
  cfg.url = j.url->c_str();
  cfg.timeout_ms = 15000;
  cfg.crt_bundle_attach = esp_crt_bundle_attach;
  cfg.max_redirection_count = 8;
  cfg.buffer_size = 4096;
  cfg.buffer_size_tx = 1024;
  cfg.user_agent = "KumiOS/" KUMIOS_VERSION;
  esp_http_client_handle_t c = esp_http_client_init(&cfg);
  int status = 0;
  bool opened = false;
  if (c) {
    esp_http_client_set_header(c, "Accept", "application/rss+xml, application/xml, text/xml, */*");
    for (int hop = 0; hop < 8; hop++) {
      if (esp_http_client_open(c, 0) != ESP_OK) break;
      esp_http_client_fetch_headers(c);
      status = esp_http_client_get_status_code(c);
      if (status == 301 || status == 302 || status == 303 || status == 307 || status == 308) {
        if (esp_http_client_set_redirection(c) != ESP_OK) break;
        esp_http_client_close(c);
        continue;
      }
      opened = true;
      break;
    }
  }
  r.status = status;
  if (!c || !opened) strlcpy(r.err, "Verbindung fehlgeschlagen", sizeof(r.err));
  else if (status != 200) snprintf(r.err, sizeof(r.err), "Server antwortet mit %d", status);
  if (r.err[0]) {
    if (c) esp_http_client_cleanup(c);
    free(buf);
    free(out.p);
    free(slots);
    finish(j, r);
    return;
  }

  out.add(*j.url, '\x1f');
  String channel;
  bool chanDone = false, skipping = false, sawRss = false;
  int count = 0;        // belegte Plätze
  uint32_t seq = 0;     // Folgen im Feed
  int rejected = 0;     // nacheinander verworfene (ältere) Folgen
  bool done = false;
  size_t got = 0;
  uint32_t t0 = millis();
  for (;;) {
    if (millis() - t0 > FEED_MAX_MS) break;
    int n = esp_http_client_read(c, buf + got, FEED_BUF - got);
    if (n < 0) {
      if (n == -ESP_ERR_HTTP_EAGAIN) continue;
      break;
    }
    bool eof = n == 0;
    got += n;
    buf[got] = 0;
    if (!sawRss && (strstr(buf, "<rss") || strstr(buf, "<channel"))) sawRss = true;
    // Kopf des Feeds: Titel des Podcasts (vor der ersten Folge)
    const char* first = strstr(buf, "<item");
    if (!chanDone && (first || eof || got > 16384)) {
      const char* e = first ? first : buf + got;
      channel = feedTag(buf, e, "title", 80);
      chanDone = true;
    }
    // vollständige Folgen auswerten
    size_t used = 0;
    for (;;) {
      if (skipping) {  // zu lange Folge: bis zu ihrem Ende überspringen
        const char* z = strstr(buf + used, "</item>");
        if (!z) {
          used = got > 8 ? got - 8 : used;
          break;
        }
        used = z + 7 - buf;
        skipping = false;
        continue;
      }
      const char* a = strstr(buf + used, "<item");
      if (!a) {
        if (chanDone) used = got > 8 ? got - 8 : used;  // Kopf ohne Folgen verwerfen (Rest könnte „<ite“ sein)
        break;
      }
      const char* z = strstr(a, "</item>");
      if (!z) {
        used = a - buf;
        if (got - used >= FEED_BUF - 4096) {  // passt nicht in den Puffer: mit dem auswerten, was da ist
          z = buf + got;
          skipping = true;
        } else break;
      }
      String url = feedAttr(a, z, "enclosure", "url");
      if (url.length()) {
        String pub = feedTag(a, z, "pubDate", 40);
        uint32_t ep = feedEpoch(pub);
        uint32_t sq = seq++;
        // Platz suchen: frei, oder die älteste behaltene Folge, falls diese neuer ist
        int at = -1;
        if (count < FEED_MAX_EPISODES) at = count;
        else {
          int old = 0;
          for (int k = 1; k < count; k++)
            if (newer(slots[old].epoch, slots[old].seq, slots[k].epoch, slots[k].seq)) old = k;
          if (newer(ep, sq, slots[old].epoch, slots[old].seq)) at = old;
        }
        if (at < 0) {
          // Feed mit neuesten Folgen zuerst: der Rest ist älter – nicht bis zum Ende laden
          if (++rejected >= 10) {
            done = true;
            break;
          }
        } else {
          rejected = 0;
          String title = feedTag(a, z, "title", 120);
          uint32_t dur = parseDuration(feedTag(a, z, "itunes:duration", 16));
          String guid = feedTag(a, z, "guid", 200);
          char id[12];
          snprintf(id, sizeof(id), "%08x", (unsigned)fnv1a(guid.length() ? guid : url));
          Out rec;
          rec.p = slots[at].data;
          rec.cap = FEED_SLOT;
          if (rec.add(id, '\x1f') && rec.add(title, '\x1f') && rec.add(shortDate(pub), '\x1f') && rec.add(url, '\x1f') &&
              rec.add(String(dur), '\x1e')) {
            slots[at].epoch = ep;
            slots[at].seq = sq;
            slots[at].len = rec.len;
            if (at == count) count++;
          }  // zu lange Adresse: Folge auslassen
        }
      }
      used = skipping ? got : (z + 7 - buf);
    }
    if (done || eof) break;
    if (used > 0 && used <= got) {
      memmove(buf, buf + used, got - used);
      got -= used;
      buf[got] = 0;
    }
  }
  esp_http_client_close(c);
  esp_http_client_cleanup(c);
  free(buf);
  // Kopf: Feed-Adresse und Titel des Podcasts; dann die Folgen, neueste zuerst
  out.add(channel, '\x1e');
  std::vector<uint8_t> order(count);
  for (int k = 0; k < count; k++) order[k] = k;
  std::sort(order.begin(), order.end(), [&](uint8_t a, uint8_t b) {
    return newer(slots[a].epoch, slots[a].seq, slots[b].epoch, slots[b].seq);
  });
  for (uint8_t k : order) {
    if (out.len + slots[k].len > FEED_OUT) break;
    memcpy(out.p + out.len, slots[k].data, slots[k].len);
    out.len += slots[k].len;
  }
  free(slots);
  if (!count) {
    strlcpy(r.err, sawRss ? "Im Feed wurde keine Folge gefunden" : "Das ist kein Podcast-Feed", sizeof(r.err));
    free(out.p);
  } else {
    out.p[out.len] = 0;
    r.body = out.p;
    r.len = out.len;
  }
  finish(j, r);
}

void task(void*) {
  Job j;
  for (;;) {
    if (xQueueReceive(s_jobs, &j, portMAX_DELAY) == pdTRUE) {
      if (j.kind == 1) runFeed(j);
      else run(j);
    }
  }
}
}  // namespace

void begin() {
  s_jobs = xQueueCreate(8, sizeof(Job));
  s_results = xQueueCreate(8, sizeof(Result));
  xTaskCreatePinnedToCore(task, "http", 10240, nullptr, 3, nullptr, 0);
}

bool enqueue(uint32_t token, const String& method, const String& url, const std::string& body,
             const std::vector<std::pair<String, String>>& headers, String& err) {
  if (!s_jobs) {
    err = "Netzwerk nicht bereit";
    return false;
  }
  Job j = {token, 0, new String(method), new String(url), new std::string(body),
           new std::vector<std::pair<String, String>>(headers)};
  if (xQueueSend(s_jobs, &j, 0) != pdTRUE) {
    delete j.method;
    delete j.url;
    delete j.body;
    delete j.headers;
    err = "zu viele Anfragen gleichzeitig";
    return false;
  }
  return true;
}

bool enqueueFeed(uint32_t token, const String& url, String& err) {
  if (!s_jobs) {
    err = "Netzwerk nicht bereit";
    return false;
  }
  Job j = {token, 1, new String("GET"), new String(url), new std::string(), new std::vector<std::pair<String, String>>()};
  if (xQueueSend(s_jobs, &j, 0) != pdTRUE) {
    delete j.method;
    delete j.url;
    delete j.body;
    delete j.headers;
    err = "zu viele Anfragen gleichzeitig";
    return false;
  }
  return true;
}

bool poll(Result& r) { return s_results && xQueueReceive(s_results, &r, 0) == pdTRUE; }

}  // namespace httpq
