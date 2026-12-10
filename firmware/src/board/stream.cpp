// Internetradio und Podcasts.
// Zwei Aufgaben arbeiten Hand in Hand:
//  - Leser (Kern 0): HTTP(S)-Verbindung, Weiterleitungen, Playlists/Feeds auflösen, ICY-Titel
//    herausfiltern und die reinen MP3-Daten in einen großen Puffer im PSRAM schreiben.
//  - Decoder (Kern 1): MP3 -> PCM (libhelix), Stereo -> Mono, an den Codec (I2S).
// Töne, Aufnahmen und die Lautsprecher-Erkennung haben Vorrang: der Stream pausiert dann.
#include "stream.h"
#include "airplay.h"
#include "audio.h"
#include <WiFi.h>
#include "esp_http_client.h"
#include "esp_crt_bundle.h"
#include "esp_heap_caps.h"
#include "freertos/stream_buffer.h"
#include "freertos/idf_additions.h"
#include <new>
#include "mp3dec.h"
#include "../config.h"
#include "../kernel/diag.h"

namespace stream {
namespace {
constexpr size_t RING = 192 * 1024;        // ~12 s bei 128 kbit/s
constexpr size_t PREBUF = 48 * 1024;       // vor dem Start (~3 s)
constexpr size_t REBUF = 32 * 1024;        // nach einem Aussetzer
constexpr size_t IN_SZ = 4096;             // linearer Eingabepuffer des Decoders
constexpr size_t LIST_MAX = 256 * 1024;    // Playlists/Feeds höchstens so viel lesen

StreamBufferHandle_t s_ring = nullptr;
StaticStreamBuffer_t s_ringCtl;
uint8_t* s_ringMem = nullptr;

struct Cmd {
  enum K : uint8_t { Start, Stop, Pause, Resume } k;
  uint32_t owner;
  String* url;
  String* name;
  uint32_t at;
  String* title;
  String* date;
};
QueueHandle_t s_cmds = nullptr;
TaskHandle_t s_reader = nullptr, s_decoder = nullptr;
SemaphoreHandle_t s_mux = nullptr;
Info s_info;
volatile uint32_t s_changes = 0;

// Sitzung (eine laufende Verbindung)
volatile bool s_decRun = false;     // Decoder soll arbeiten
volatile bool s_decActive = false;  // Decoder arbeitet (hält ggf. das Audiogerät)
volatile bool s_eof = false;        // Leser fertig: es kommen keine Daten mehr
volatile bool s_halt = false;       // Decoder hat abgebrochen
volatile bool s_haltPreempt = false;
volatile bool s_finished = false;   // Datei zu Ende gespielt
volatile uint32_t s_consumed = 0;   // vom Decoder verarbeitete Bytes dieser Sitzung
volatile uint32_t s_bitrate = 0;
String s_haltErr;
uint32_t s_decErr = 0, s_decUnder = 0;  // Messwerte: Dekodierfehler, Daten fehlten
uint32_t s_decUs = 0, s_decWin = 0;  // Messung der Decoder-Last
uint32_t s_ringBase = 0;            // Dateiposition des ersten Bytes im Puffer
uint32_t s_total = 0;               // Dateigröße (0 = unbekannt)
uint32_t s_resumeAt = 0;            // Podcast: hier geht es nach „Pause“ weiter
String s_audioUrl;                  // aufgelöste Adresse (für Fortsetzen)
String s_reqUrl;

void lock() { xSemaphoreTake(s_mux, portMAX_DELAY); }
void unlock() { xSemaphoreGive(s_mux); }

template <class F>
void edit(F f) {
  lock();
  f(s_info);
  unlock();
  s_changes++;
}

void setState(State st, const String& err = String()) {
  edit([&](Info& i) {
    i.state = st;
    i.error = err;
  });
}

State curState() {
  lock();
  State s = s_info.state;
  unlock();
  return s;
}

bool cmdPending() { return uxQueueMessagesWaiting(s_cmds) > 0; }

// ---------------------------------------------------------------- Text-Hilfen
bool validUtf8(const String& s) {
  const uint8_t* p = (const uint8_t*)s.c_str();
  while (*p) {
    uint8_t c = *p++;
    int n = c < 0x80 ? 0 : (c >> 5) == 6 ? 1 : (c >> 4) == 14 ? 2 : (c >> 3) == 30 ? 3 : -1;
    if (n < 0) return false;
    while (n--)
      if ((*p++ & 0xC0) != 0x80) return false;
  }
  return true;
}

String toUtf8(const String& s) {  // ICY-Titel sind oft Latin-1
  if (validUtf8(s)) return s;
  String o;
  for (size_t i = 0; i < s.length(); i++) {
    uint8_t c = s[i];
    if (c < 0x80) o += (char)c;
    else {
      o += (char)(0xC0 | (c >> 6));
      o += (char)(0x80 | (c & 0x3F));
    }
  }
  return o;
}

String xmlText(String s) {
  s.trim();
  if (s.startsWith("<![CDATA[")) {
    int e = s.indexOf("]]>");
    s = s.substring(9, e < 0 ? s.length() : e);
  }
  s.replace("&amp;", "&");
  s.replace("&lt;", "<");
  s.replace("&gt;", ">");
  s.replace("&quot;", "\"");
  s.replace("&apos;", "'");
  s.replace("&#39;", "'");
  s.replace("&#x27;", "'");
  s.trim();
  return s;
}

String tagText(const char* from, const char* tag) {  // Inhalt von <tag>…</tag> ab from
  String open = String("<") + tag + ">", close = String("</") + tag + ">";
  const char* a = strstr(from, open.c_str());
  if (!a) return String();
  a += open.length();
  const char* b = strstr(a, close.c_str());
  if (!b) return String();
  return xmlText(String(a).substring(0, b - a));
}

String clip(const String& s, size_t n) {
  if (s.length() <= n) return s;
  size_t c = n;
  while (c > 0 && ((uint8_t)s[c] & 0xC0) == 0x80) c--;
  return s.substring(0, c) + "…";
}

// RFC-822-Datum aus dem Feed („Tue, 01 Dec 2026 21:53:00 +0100“) -> „1. Dezember 2026, 21:53 Uhr“
String germanDate(const String& rfc) {
  static const char* en[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
  static const char* de[] = {"Januar", "Februar", "März", "April", "Mai", "Juni", "Juli", "August", "September", "Oktober", "November", "Dezember"};
  int d = 0, y = 0, hh = -1, mm = -1;
  char mon[4] = {0};
  const char* p = rfc.c_str();
  const char* comma = strchr(p, ',');
  if (comma) p = comma + 1;
  if (sscanf(p, " %d %3s %d %d:%d", &d, mon, &y, &hh, &mm) < 3) return String();
  for (int i = 0; i < 12; i++)
    if (!strcasecmp(mon, en[i])) {
      time_t now = time(nullptr);
      struct tm lt;
      localtime_r(&now, &lt);
      char yr[8] = "";
      if (lt.tm_year + 1900 != y) snprintf(yr, sizeof(yr), " %d", y);  // Jahr nur, wenn nicht das aktuelle
      char b[64];
      if (hh >= 0) snprintf(b, sizeof(b), "%d. %s%s, %02d:%02d Uhr", d, de[i], yr, hh, mm);
      else snprintf(b, sizeof(b), "%d. %s%s", d, de[i], yr);
      return b;
    }
  return String();
}

// ---------------------------------------------------------------- HTTP
struct Conn {
  esp_http_client_handle_t c = nullptr;
  String ctype, icyName;
  uint32_t metaint = 0, rangeTotal = 0;
  int64_t len = -1;
  int status = 0;
  uint8_t pre[1024];
  int preLen = 0;
};

esp_err_t onEvent(esp_http_client_event_t* e) {
  if (e->event_id != HTTP_EVENT_ON_HEADER || !e->user_data) return ESP_OK;
  Conn* k = (Conn*)e->user_data;
  if (!strcasecmp(e->header_key, "Content-Type")) k->ctype = e->header_value;
  else if (!strcasecmp(e->header_key, "icy-metaint")) k->metaint = strtoul(e->header_value, nullptr, 10);
  else if (!strcasecmp(e->header_key, "icy-name")) k->icyName = e->header_value;
  else if (!strcasecmp(e->header_key, "Content-Range")) {
    const char* sl = strrchr(e->header_value, '/');
    if (sl && sl[1] != '*') k->rangeTotal = strtoul(sl + 1, nullptr, 10);
  }
  return ESP_OK;
}

void closeConn(Conn& k) {
  if (!k.c) return;
  esp_http_client_close(k.c);
  esp_http_client_cleanup(k.c);
  k.c = nullptr;
}

bool openConn(Conn& k, const String& url, uint32_t offset, String& err) {
  closeConn(k);
  esp_http_client_config_t cfg = {};
  cfg.url = url.c_str();
  cfg.crt_bundle_attach = esp_crt_bundle_attach;
  cfg.timeout_ms = 8000;
  cfg.buffer_size = 4096;
  cfg.buffer_size_tx = 1024;
  cfg.event_handler = onEvent;
  cfg.user_data = &k;
  cfg.user_agent = "KumiOS/" KUMIOS_VERSION;
  cfg.max_redirection_count = 8;
  cfg.keep_alive_enable = false;
  k.c = esp_http_client_init(&cfg);
  if (!k.c) {
    err = "kein Speicher";
    return false;
  }
  esp_http_client_set_header(k.c, "Icy-MetaData", "1");
  esp_http_client_set_header(k.c, "Accept", "*/*");
  if (offset) {
    char r[32];
    snprintf(r, sizeof(r), "bytes=%u-", (unsigned)offset);
    esp_http_client_set_header(k.c, "Range", r);
  }
  for (int hop = 0; hop < 8; hop++) {
    k.ctype = "";
    k.icyName = "";
    k.metaint = k.rangeTotal = 0;
    if (esp_http_client_open(k.c, 0) != ESP_OK) {
      err = "Verbindung fehlgeschlagen";
      closeConn(k);
      return false;
    }
    k.len = esp_http_client_fetch_headers(k.c);
    k.status = esp_http_client_get_status_code(k.c);
    if (k.status == 301 || k.status == 302 || k.status == 303 || k.status == 307 || k.status == 308) {
      if (esp_http_client_set_redirection(k.c) != ESP_OK) break;
      esp_http_client_close(k.c);
      continue;
    }
    break;
  }
  if (k.status == 200 || k.status == 206) return true;
  err = k.status == 404 ? "Adresse nicht gefunden (404)" : (k.status >= 300 && k.status < 400 ? "Zu viele Weiterleitungen" : "Server antwortet mit " + String(k.status));
  closeConn(k);
  return false;
}

// liest; 0 = Ende, <0 = Fehler, -2 = gerade nichts da
int readSome(Conn& k, uint8_t* buf, int n) {
  int r = esp_http_client_read(k.c, (char*)buf, n);
  if (r == -ESP_ERR_HTTP_EAGAIN) return -2;
  if (r == 0 && !esp_http_client_is_complete_data_received(k.c) && k.len <= 0) return -1;  // Verbindung weg
  return r;
}

// ---------------------------------------------------------------- Format erkennen
enum Kind { K_Audio, K_M3U, K_PLS, K_Feed, K_Bad };

bool startsWithI(const uint8_t* p, int n, const char* s) {
  int l = strlen(s);
  if (n < l) return false;
  for (int i = 0; i < l; i++)
    if (tolower(p[i]) != tolower((uint8_t)s[i])) return false;
  return true;
}

Kind classify(Conn& k, const String& url, String& err) {
  String ct = k.ctype;
  ct.toLowerCase();
  String u = url;
  u.toLowerCase();
  int q = u.indexOf('?');
  if (q > 0) u = u.substring(0, q);
  const uint8_t* p = k.pre;
  int n = k.preLen;
  int skip = 0;
  while (skip < n && (p[skip] == ' ' || p[skip] == '\r' || p[skip] == '\n' || p[skip] == '\t' || p[skip] == 0xEF || p[skip] == 0xBB || p[skip] == 0xBF)) skip++;
  const uint8_t* t = p + skip;
  int tn = n - skip;
  String head((const char*)p, n > 600 ? 600 : n);
  if (head.indexOf("#EXT-X-") >= 0) {
    err = "HLS-Streams werden nicht unterstützt – bitte eine MP3-Adresse verwenden";
    return K_Bad;
  }
  if (ct.indexOf("mpegurl") >= 0 || u.endsWith(".m3u") || u.endsWith(".m3u8") || startsWithI(t, tn, "#EXTM3U")) return K_M3U;
  if (ct.indexOf("scpls") >= 0 || u.endsWith(".pls") || startsWithI(t, tn, "[playlist]")) return K_PLS;
  if (ct.indexOf("xml") >= 0 || ct.indexOf("rss") >= 0 || startsWithI(t, tn, "<?xml") || startsWithI(t, tn, "<rss")) return K_Feed;
  if (n >= 3 && (memcmp(p, "ID3", 3) == 0 || (p[0] == 0xFF && (p[1] & 0xE0) == 0xE0))) return K_Audio;
  if (ct.indexOf("mpeg") >= 0 || ct.indexOf("mp3") >= 0) return K_Audio;
  if (ct.indexOf("html") >= 0 || startsWithI(t, tn, "<!doctype") || startsWithI(t, tn, "<html")) {
    err = "Das ist eine Webseite, keine Audio-Adresse";
    return K_Bad;
  }
  if (ct.indexOf("aac") >= 0 || ct.indexOf("mp4") >= 0 || ct.indexOf("m4a") >= 0 || ct.indexOf("ogg") >= 0 || ct.indexOf("opus") >= 0 ||
      ct.indexOf("flac") >= 0) {
    err = "Format " + k.ctype + " wird nicht unterstützt – nur MP3";
    return K_Bad;
  }
  if (ct.startsWith("audio/")) return K_Audio;
  err = "Unbekanntes Format" + (k.ctype.length() ? " (" + k.ctype + ")" : String());
  return K_Bad;
}

// Playlist/Feed vollständig (bis LIST_MAX) lesen und die nächste Adresse herausziehen
String extractNext(Conn& k, Kind kind, String& station, String& title, String& date, String& err) {
  char* buf = (char*)heap_caps_malloc(LIST_MAX + 1, MALLOC_CAP_SPIRAM);
  if (!buf) {
    err = "kein Speicher";
    return String();
  }
  size_t got = k.preLen;
  memcpy(buf, k.pre, got);
  buf[got] = 0;
  size_t scanFrom = 0;
  uint32_t t0 = millis();
  while (got < LIST_MAX && millis() - t0 < 15000 && !cmdPending()) {
    if (kind == K_Feed) {  // Feeds: aufhören, sobald die erste Folge komplett ist
      const char* enc = strstr(buf + scanFrom, "<enclosure");
      if (enc && strchr(enc, '>')) break;
      scanFrom = got > 16 ? got - 16 : 0;
    }
    int r = readSome(k, (uint8_t*)buf + got, min((size_t)4096, LIST_MAX - got));
    if (r == -2) continue;
    if (r <= 0) break;
    got += r;
    buf[got] = 0;
  }
  String next;
  if (kind == K_M3U || kind == K_PLS) {
    char* line = buf;
    while (line && *line) {
      char* end = strpbrk(line, "\r\n");
      String l = end ? String(line).substring(0, end - line) : String(line);
      l.trim();
      if (kind == K_PLS) {
        String low = l;
        low.toLowerCase();
        int eq = l.indexOf('=');
        if (low.startsWith("file") && eq > 0) next = l.substring(eq + 1);
        else if (low.startsWith("title") && eq > 0 && !station.length()) station = l.substring(eq + 1);
      } else if (l.startsWith("http")) next = l;
      next.trim();
      if (next.length()) break;
      line = end ? end + 1 : nullptr;
      while (line && (*line == '\r' || *line == '\n')) line++;
    }
    if (!next.length()) err = "Die Playlist enthält keine Adresse";
  } else {
    const char* item = strstr(buf, "<item");
    const char* chanEnd = item ? item : buf + got;
    String ch = tagText(buf, "title");
    if (ch.length() && strstr(buf, "<title>") < chanEnd) station = ch;
    if (item) {
      title = tagText(item, "title");
      date = germanDate(tagText(item, "pubDate"));
      const char* enc = strstr(item, "<enclosure");
      if (enc) {
        const char* u = strstr(enc, "url=");
        const char* stop = strchr(enc, '>');
        if (u && (!stop || u < stop)) {
          char quote = u[4];
          const char* a = u + 5;
          const char* b = strchr(a, quote);
          if (b) next = xmlText(String(a).substring(0, b - a));
        }
      }
    }
    if (!next.length()) err = "Im Feed wurde keine Folge gefunden";
  }
  heap_caps_free(buf);
  return next;
}

// Adresse auflösen, bis eine MP3-Verbindung offen ist
bool resolve(String url, uint32_t offset, Conn& k, String& err) {
  for (int depth = 0; depth < 4; depth++) {
    if (!openConn(k, url, depth == 0 ? offset : 0, err)) return false;
    k.preLen = 0;
    uint32_t t0 = millis();
    while (k.preLen < (int)sizeof(k.pre) && millis() - t0 < 8000) {
      int r = readSome(k, k.pre + k.preLen, sizeof(k.pre) - k.preLen);
      if (r == -2) continue;
      if (r <= 0) break;
      k.preLen += r;
      if (k.preLen >= 256) break;
    }
    if (k.preLen == 0) {
      err = "Keine Daten empfangen";
      closeConn(k);
      return false;
    }
    Kind kind = classify(k, url, err);
    if (kind == K_Audio) {
      s_audioUrl = url;
      return true;
    }
    if (kind == K_Bad) {
      closeConn(k);
      return false;
    }
    String station, title, date;
    String next = extractNext(k, kind, station, title, date, err);
    closeConn(k);
    if (!next.length()) return false;
    diag::log("[Radio] %s -> %s", kind == K_Feed ? "Feed" : "Playlist", next.c_str());
    edit([&](Info& i) {
      if (station.length()) i.station = clip(station, 80);
      if (title.length()) i.title = clip(title, 120);
      if (date.length()) i.date = date;
      if (kind == K_Feed) i.live = false;
    });
    url = next;
  }
  err = "Zu viele verschachtelte Playlists";
  return false;
}

// ---------------------------------------------------------------- Puffer
bool push(const uint8_t* p, size_t n) {
  while (n) {
    if (cmdPending() || s_halt) return false;
    size_t w = xStreamBufferSend(s_ring, p, n, pdMS_TO_TICKS(50));
    p += w;
    n -= w;
  }
  return true;
}

// ---------------------------------------------------------------- Decoder
void decodeSession(HMP3Decoder h, uint8_t* in, int16_t* pcm) {
  size_t have = 0;
  uint8_t* rp = in;
  bool acquired = false, buffering = true;
  uint32_t rate = 0, lastInfo = 0;
  int errs = 0;
  s_consumed = 0;
  auto halt = [&](const char* why, bool preempt) {
    s_haltErr = why ? why : "";
    s_haltPreempt = preempt;
    s_halt = true;
  };
  while (s_decRun) {
    if (audio::streamPreempted()) {
      halt(nullptr, true);
      break;
    }
    size_t avail = xStreamBufferBytesAvailable(s_ring);
    if (buffering) {
      size_t need = rate ? REBUF : PREBUF;
      if (avail + have < need && !s_eof) {
        if (millis() - lastInfo > 250) {
          lastInfo = millis();
          edit([&](Info& i) { i.buffer = (avail + have) * 100 / need; });
        }
        vTaskDelay(pdMS_TO_TICKS(30));
        continue;
      }
      buffering = false;
    }
    if (rp != in && have) memmove(in, rp, have);
    rp = in;
    while (have < IN_SZ) {
      size_t n = xStreamBufferReceive(s_ring, in + have, IN_SZ - have, 0);
      if (!n) break;
      have += n;
    }
    if (have < MAINBUF_SIZE && !s_eof) {  // Aussetzer: neu puffern
      if (rate) diag::log("[Radio] Puffer leer – warte auf Daten");
      buffering = true;
      setState(Buffering);
      continue;
    }
    if (have == 0) {
      s_finished = true;
      break;
    }
    int off = MP3FindSyncWord(rp, have);
    if (off < 0) {
      s_consumed += have;
      have = 0;
      continue;
    }
    rp += off;
    have -= off;
    s_consumed += off;
    unsigned char* p = rp;
    int left = have;
    uint32_t tDec = micros();
    int r = MP3Decode(h, &p, &left, pcm, 0);
    s_decUs += micros() - tDec;
    if (millis() - s_decWin >= 10000) {
      uint32_t ovf, minMs;
      audio::streamStats(ovf, minMs, true);
      diag::log("[Radio] Decoder %.1f %% CPU, Netzpuffer %u KB, Tonpuffer min %u ms, Aussetzer %u, Fehler %u",
                s_decUs / 10.0f / (millis() - s_decWin), (unsigned)(xStreamBufferBytesAvailable(s_ring) / 1024),
                (unsigned)minMs, (unsigned)ovf, (unsigned)s_decErr);
      s_decErr = s_decUnder = 0;
      s_decUs = 0;
      s_decWin = millis();
    }
    int used = have - left;
    if (r == ERR_MP3_INDATA_UNDERFLOW) {
      s_decUnder++;
      if (s_eof && xStreamBufferBytesAvailable(s_ring) == 0) {
        s_finished = true;
        break;
      }
      if (have >= IN_SZ) {  // passt nie – ein Byte überspringen
        rp++;
        have--;
        s_consumed++;
      } else vTaskDelay(pdMS_TO_TICKS(5));
      continue;
    }
    if (r == ERR_MP3_MAINDATA_UNDERFLOW) {  // nach einem Sprung: Bit-Reservoir füllt sich erst
      rp = p;
      have = left;
      s_consumed += used;
      continue;
    }
    if (r != ERR_MP3_NONE) {
      s_decErr++;
      rp++;
      have--;
      s_consumed++;
      if (++errs > 400) {
        halt("Kein abspielbarer MP3-Stream", false);
        break;
      }
      continue;
    }
    errs = 0;
    rp = p;
    have = left;
    s_consumed += used;
    MP3FrameInfo fi;
    MP3GetLastFrameInfo(h, &fi);
    int n = fi.outputSamps;
    if (n <= 0 || fi.samprate < 8000) continue;
    if (fi.nChans == 2) {
      n /= 2;
      for (int i = 0; i < n; i++) pcm[i] = (int16_t)(((int32_t)pcm[2 * i] + pcm[2 * i + 1]) / 2);
    }
    if (!acquired || (uint32_t)fi.samprate != rate) {
      if (!audio::streamAcquire(fi.samprate, 3000)) {
        if (audio::streamPreempted()) halt(nullptr, true);
        else halt("Lautsprecher ist belegt", false);
        break;
      }
      if (!acquired) diag::log("[Radio] spielt: %d Hz, %d kbit/s, %s", fi.samprate, fi.bitrate / 1000, fi.nChans == 2 ? "Stereo" : "Mono");
      acquired = true;
      rate = fi.samprate;
    }
    if (fi.bitrate > 0) s_bitrate = fi.bitrate;
    audio::streamWrite(pcm, n);
    if (millis() - lastInfo > 500 || curState() != Playing) {
      lastInfo = millis();
      size_t fill = xStreamBufferBytesAvailable(s_ring);
      uint32_t kbps = s_bitrate / 1000;
      edit([&](Info& i) {
        i.state = Playing;
        i.error = "";
        i.rate = rate;
        i.kbps = kbps;
        i.buffer = fill * 100 / RING;
        if (!i.live) i.bytePos = s_ringBase + s_consumed;
        if (!i.live && kbps) {
          i.posSec = (uint64_t)(s_ringBase + s_consumed) * 8 / (kbps * 1000);
          i.durSec = s_total ? (uint64_t)s_total * 8 / (kbps * 1000) : 0;
        }
      });
    }
  }
  if (acquired) audio::streamRelease();
}

void decoderTask(void*) {
  // Ein-/Ausgabepuffer im schnellen internen RAM
  HMP3Decoder h = MP3InitDecoder();  // ~34 KB, im PSRAM (interner RAM bleibt für WLAN/TLS)
  uint8_t* in = (uint8_t*)heap_caps_malloc(IN_SZ, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
  int16_t* pcm = (int16_t*)heap_caps_malloc(MAX_NSAMP * MAX_NGRAN * MAX_NCHAN * 2, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
  if (!h || !in || !pcm) diag::log("[Radio] Decoder: kein Speicher");
  for (;;) {
    ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
    if (!s_decRun) continue;
    s_decActive = true;
    if (h && in && pcm) decodeSession(h, in, pcm);
    else {
      s_haltErr = "kein Speicher für den Decoder";
      s_halt = true;
    }
    s_decActive = false;
  }
}

// ---------------------------------------------------------------- Leser
void stopDecoder() {
  s_decRun = false;
  uint32_t t0 = millis();
  while (s_decActive && millis() - t0 < 3000) vTaskDelay(pdMS_TO_TICKS(5));
  xStreamBufferReset(s_ring);
  s_eof = false;
}

uint32_t playedPos() { return s_ringBase + s_consumed; }

// eine Sitzung: verbinden, lesen, bis Ende/Befehl/Abbruch
void runSession(const String& url, uint32_t offset) {
  s_halt = s_haltPreempt = s_finished = false;
  s_haltErr = "";
  s_eof = false;
  s_consumed = 0;
  s_bitrate = 0;
  setState(Connecting);
  if (WiFi.status() != WL_CONNECTED) {
    setState(Error, "Kein WLAN");
    return;
  }
  Conn* kp = new (heap_caps_malloc(sizeof(Conn), MALLOC_CAP_SPIRAM)) Conn();
  Conn& k = *kp;
  String err;
  bool resumeAudio = offset > 0 && s_audioUrl.length();
  if (!resolve(resumeAudio ? s_audioUrl : url, offset, k, err)) {
    diag::log("[Radio] Fehler: %s", err.c_str());
    if (!cmdPending()) setState(Error, err);
    kp->~Conn();
    heap_caps_free(kp);
    return;
  }
  bool ranged = k.status == 206;
  if (offset && !ranged) offset = 0;  // Server kann nicht springen: von vorn
  s_total = ranged ? k.rangeTotal : (k.len > 0 ? (uint32_t)k.len : 0);
  bool live = s_total == 0 || k.metaint > 0;
  s_ringBase = offset;
  diag::log("[Radio] verbunden: %s, %s, %u Bytes%s", k.ctype.c_str(), live ? "live" : "Datei", (unsigned)s_total,
            offset ? (" ab " + String(offset)).c_str() : "");
  edit([&](Info& i) {
    i.live = live;
    if (k.icyName.length()) i.station = clip(toUtf8(k.icyName), 80);
    i.state = Buffering;
    i.buffer = 0;
  });

  // Verarbeitung der Rohdaten: ID3 überspringen, ICY-Metadaten herausfiltern
  uint32_t filePos = offset;  // Position des nächsten Bytes in der Datei
  bool started = false;
  uint32_t id3Skip = 0;
  uint32_t metaLeft = k.metaint;
  int metaState = 0, metaLen = 0, metaGot = 0;  // 0 Audio, 1 Längenbyte, 2 Metadaten
  char* meta = (char*)heap_caps_malloc(4081, MALLOC_CAP_SPIRAM);
  uint32_t metaint = k.metaint;
  auto feed = [&](const uint8_t* p, size_t n) -> bool {
    size_t i = 0;
    while (i < n) {
      if (metaint && metaState == 1) {
        metaLen = p[i++] * 16;
        metaGot = 0;
        metaState = metaLen ? 2 : 0;
        if (!metaLen) metaLeft = metaint;
        continue;
      }
      if (metaint && metaState == 2) {
        size_t take = min((size_t)(metaLen - metaGot), n - i);
        if (meta) memcpy(meta + metaGot, p + i, take);
        metaGot += take;
        i += take;
        if (metaGot >= metaLen) {
          metaState = 0;
          metaLeft = metaint;
          if (meta) {
            meta[metaLen] = 0;
            const char* a = strstr(meta, "StreamTitle='");
            if (a) {
              a += 13;
              const char* b = strstr(a, "';");
              String t = String(a).substring(0, b ? b - a : strlen(a));
              t.trim();
              t = clip(toUtf8(t), 120);
              lock();
              bool changed = s_info.title != t;
              unlock();
              if (changed && t.length()) {
                diag::log("[Radio] Titel: %s", t.c_str());
                edit([&](Info& inf) { inf.title = t; });
              }
            }
          }
        }
        continue;
      }
      size_t take = n - i;
      if (metaint && take > metaLeft) take = metaLeft;
      const uint8_t* a = p + i;
      size_t an = take;
      if (!started && filePos == 0 && an >= 10 && memcmp(a, "ID3", 3) == 0) {
        id3Skip = 10 + (((a[6] & 0x7F) << 21) | ((a[7] & 0x7F) << 14) | ((a[8] & 0x7F) << 7) | (a[9] & 0x7F)) + ((a[5] & 0x10) ? 10 : 0);
        diag::log("[Radio] ID3-Kopf übersprungen (%u Bytes)", (unsigned)id3Skip);
      }
      if (id3Skip) {
        size_t s = min((size_t)id3Skip, an);
        id3Skip -= s;
        a += s;
        an -= s;
        filePos += s;
      }
      if (an) {
        if (!started) {
          started = true;
          s_ringBase = filePos;
        }
        if (!push(a, an)) return false;
        filePos += an;
      }
      i += take;
      if (metaint) {
        metaLeft -= take;
        if (!metaLeft) metaState = 1;
      }
    }
    return true;
  };

  s_decRun = true;
  xTaskNotifyGive(s_decoder);
  uint8_t* buf = (uint8_t*)heap_caps_malloc(4096, MALLOC_CAP_SPIRAM);
  bool ok = buf && feed(k.pre, k.preLen);
  int retries = 0, stalls = 0;
  while (ok) {
    if (cmdPending() || s_halt) break;
    int r = readSome(k, buf, 4096);
    if (r == -2 && ++stalls < 3) continue;  // 3 × 8 s nichts: als Abbruch behandeln
    if (r > 0) {
      retries = 0;
      stalls = 0;
      if (!feed(buf, r)) break;
      continue;
    }
    // Verbindung zu Ende
    closeConn(k);
    if (!live && s_total && filePos >= s_total) {
      s_eof = true;
      diag::log("[Radio] Datei vollständig geladen");
      while (s_decActive && !cmdPending() && !s_halt) vTaskDelay(pdMS_TO_TICKS(100));
      break;
    }
    if (++retries > 5) {
      s_eof = true;
      while (s_decActive && !cmdPending() && !s_halt) vTaskDelay(pdMS_TO_TICKS(100));
      if (!cmdPending()) s_haltErr = "Verbindung verloren";
      s_halt = true;
      break;
    }
    diag::log("[Radio] Verbindung unterbrochen – neuer Versuch %d", retries);
    for (int w = 0; w < retries * 10 && !cmdPending() && !s_halt; w++) vTaskDelay(pdMS_TO_TICKS(100));
    if (cmdPending() || s_halt) break;
    // Live: neu verbinden (ICY-Zähler neu); Datei: an der Stelle weiter
    String e2;
    if (openConn(k, s_audioUrl, live ? 0 : filePos, e2) && (live || k.status == 206)) {
      metaint = k.metaint;
      metaLeft = metaint;
      metaState = 0;
    } else closeConn(k);
  }
  closeConn(k);
  kp->~Conn();
  heap_caps_free(kp);
  if (buf) heap_caps_free(buf);
  if (meta) heap_caps_free(meta);

  if (cmdPending()) return;  // der nächste Befehl räumt auf
  // Ende ohne neuen Befehl: Decoder fertig spielen lassen bzw. Abbruch auswerten
  if (!s_halt) {
    s_eof = true;
    while (s_decActive && !cmdPending() && !s_halt) vTaskDelay(pdMS_TO_TICKS(100));
  }
  uint32_t pos = playedPos();
  stopDecoder();
  if (s_haltPreempt) {
    s_resumeAt = live ? 0 : pos;
    diag::log("[Radio] pausiert (Ton hat Vorrang)");
    setState(Paused);
  } else if (s_halt && s_haltErr.length()) {
    diag::log("[Radio] Fehler: %s", s_haltErr.c_str());
    s_resumeAt = live ? 0 : pos;
    setState(Error, s_haltErr);
  } else {
    diag::log("[Radio] zu Ende");
    s_resumeAt = 0;
    edit([&](Info& i) {
      i.state = Idle;
      i.posSec = i.durSec;
      i.ended = !i.live;
    });
  }
}

void readerTask(void*) {
  Cmd c;
  for (;;) {
    if (xQueueReceive(s_cmds, &c, portMAX_DELAY) != pdTRUE) continue;
    State before = curState();
    bool active = before == Connecting || before == Buffering || before == Playing;
    uint32_t pos = playedPos();
    bool live;
    lock();
    live = s_info.live;
    unlock();
    stopDecoder();
    switch (c.k) {
      case Cmd::Start: {
        String url = *c.url, name = *c.name;
        String title = c.title ? *c.title : String(), date = c.date ? *c.date : String();
        delete c.url;
        delete c.name;
        delete c.title;
        delete c.date;
        s_reqUrl = url;
        s_audioUrl = "";
        s_resumeAt = 0;
        edit([&](Info& i) {
          i = Info();
          i.owner = c.owner;
          i.url = url;
          i.name = name;
          i.title = title;
          i.date = date;
          i.live = c.at == 0 && !title.length();
          i.bytePos = c.at;
          i.state = Connecting;
        });
        diag::log("[Radio] starte %s%s", url.c_str(), c.at ? (" ab Byte " + String(c.at)).c_str() : "");
        runSession(url, c.at);
        break;
      }
      case Cmd::Pause:
        if (active) {
          s_resumeAt = live ? 0 : pos;
          diag::log("[Radio] Pause%s", live ? "" : (" bei Byte " + String(pos)).c_str());
          edit([&](Info& i) {
            if (!live) i.bytePos = pos;
            i.state = Paused;
            i.error = "";
            i.buffer = 0;
          });
        }
        break;
      case Cmd::Resume:
        if (before == Paused || before == Error || before == Idle) {
          if (!s_reqUrl.length()) break;
          diag::log("[Radio] weiter%s", s_resumeAt ? (" ab Byte " + String(s_resumeAt)).c_str() : "");
          runSession(s_reqUrl, s_resumeAt);
        }
        break;
      case Cmd::Stop:
        s_resumeAt = 0;
        if (before != Idle) diag::log("[Radio] gestoppt");
        edit([&](Info& i) {
          i.state = Idle;
          i.error = "";
          i.posSec = 0;
          i.buffer = 0;
        });
        break;
    }
  }
}

bool ensureTasks() {
  if (s_reader) return true;
  s_ringMem = (uint8_t*)heap_caps_malloc(RING + 1, MALLOC_CAP_SPIRAM);
  if (!s_ringMem) return false;
  s_ring = xStreamBufferCreateStatic(RING, 1, s_ringMem, &s_ringCtl);
  s_cmds = xQueueCreate(4, sizeof(Cmd));
  // Kern 0: dort laufen nur Netzwerk und die Display-Übertragung (wartet meist auf DMA) – die
  // Anzeige auf Kern 1 bleibt so flüssig
  xTaskCreatePinnedToCore(decoderTask, "mp3dec", 6144, nullptr, 4, &s_decoder, 0);
  // Der Leser (TLS, viel Stack) bekommt seinen Stack im PSRAM – interner RAM bleibt für TLS-Puffer frei
  xTaskCreatePinnedToCoreWithCaps(readerTask, "radio", 10240, nullptr, 3, &s_reader, 0, MALLOC_CAP_SPIRAM);
  return s_reader && s_decoder;
}

void send(Cmd::K k, uint32_t owner = 0, const String* url = nullptr, const String* name = nullptr, uint32_t at = 0,
          const String* title = nullptr, const String* date = nullptr) {
  Cmd c = {k,  owner, url ? new String(*url) : nullptr, name ? new String(*name) : nullptr,
           at, title && title->length() ? new String(*title) : nullptr, date && date->length() ? new String(*date) : nullptr};
  if (xQueueSend(s_cmds, &c, pdMS_TO_TICKS(200)) != pdTRUE) {
    delete c.url;
    delete c.name;
    delete c.title;
    delete c.date;
  }
}
}  // namespace

void begin() {
  if (!s_mux) s_mux = xSemaphoreCreateMutex();
}

bool start(uint32_t owner, const String& url, const String& name, String& err, uint32_t at, const String& title,
           const String& date) {
  if (!audio::ok()) {
    err = "kein Audio";
    return false;
  }
  if (!url.startsWith("http://") && !url.startsWith("https://")) {
    err = "Adresse muss mit http:// oder https:// beginnen";
    return false;
  }
  if (WiFi.status() != WL_CONNECTED) {
    err = "kein WLAN";
    return false;
  }
  begin();
  if (!ensureTasks()) {
    err = "kein Speicher";
    return false;
  }
  airplay::stop();  // Radio hat Vorrang vor einer laufenden AirPlay-Wiedergabe
  // sofort sichtbar machen (der Leser übernimmt gleich)
  edit([&](Info& i) {
    i = Info();
    i.owner = owner;
    i.url = url;
    i.name = name;
    i.title = title;
    i.date = date;
    i.live = at == 0 && !title.length();
    i.bytePos = at;
    i.state = Connecting;
  });
  send(Cmd::Start, owner, &url, &name, at, &title, &date);
  return true;
}

void stop() {
  if (!s_reader) return;
  send(Cmd::Stop);
}

void pause() {
  if (!s_reader) return;
  send(Cmd::Pause);
}

void resume() {
  if (!s_reader) return;
  send(Cmd::Resume);
}

Info info() {
  if (!s_mux) return Info();
  lock();
  Info i = s_info;
  unlock();
  return i;
}

uint32_t owner() {
  if (!s_mux) return 0;
  lock();
  uint32_t o = s_info.owner;
  unlock();
  return o;
}

const char* stateName(State s) {
  switch (s) {
    case Connecting: return "connecting";
    case Buffering: return "buffering";
    case Playing: return "playing";
    case Paused: return "paused";
    case Error: return "error";
    default: return "idle";
  }
}

uint32_t changes() { return s_changes; }
}  // namespace stream
