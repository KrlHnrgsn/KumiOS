// AirPlay-Empfänger (AirPlay 1 / RAOP). Aufbau:
//  - rtspTask: nimmt Verbindungen auf TCP 5000 an und handelt die Sitzung aus (OPTIONS, ANNOUNCE, SETUP, RECORD,
//    SET_PARAMETER, FLUSH, TEARDOWN), meldet den Dienst per mDNS (_raop._tcp) an und ab.
//  - rtpTask: empfängt Audiopakete (UDP), entschlüsselt (AES-128-CBC), dekodiert ALAC, mischt auf Mono und legt
//    die Pakete nach Sequenznummer in einen Ringpuffer (PSRAM). Fehlende Pakete werden beim Sender nachgefordert.
//  - playerTask: spielt den Puffer gleichmäßig über den Lautsprecher ab (44,1 kHz) und gleicht die kleine
//    Taktabweichung zwischen Sender und Kumiki aus (einzelne Abtastwerte weglassen/verdoppeln).
#include "airplay.h"
#include <sys/time.h>
#include <math.h>
#include "lwip/sockets.h"
#include "lwip/netdb.h"
#include "mdns.h"
#include "esp_mac.h"
#include "esp_heap_caps.h"
#include "mbedtls/base64.h"
#include "psa/crypto.h"
#include "aes/esp_aes.h"
#include "alac.h"
#include "audio.h"
#include "stream.h"
#include "airplay_key.h"
#include "../kernel/settings.h"
#include "../kernel/lock.h"
#include "../kernel/net.h"
#include "../ui/ui.h"
#include "../widgets/manager.h"

namespace airplay {
namespace {
constexpr uint16_t RTSP_PORT = 5000;
constexpr int FRAMES = 352;            // Abtastwerte je Paket (AirPlay-Standard)
constexpr int SLOTS = 512;             // Ringpuffer: ~4 s
constexpr int START_FILL = 100;        // vor dem Abspielen puffern: ~0,8 s
constexpr int DRIFT_BAND = 40;         // Pakete Abweichung, ab der der Takt nachgeführt wird
constexpr size_t RTSP_BUF = 8192;

struct Slot {
  uint16_t seq;
  uint16_t frames;
  bool valid;
  int16_t pcm[FRAMES];  // Mono
};

// ---- Zustand ----
SemaphoreHandle_t s_mx = nullptr;       // schützt Ringpuffer und Sitzungsdaten
Slot* s_ring = nullptr;
bool s_haveSeq = false;
uint16_t s_next = 0, s_last = 0;        // nächstes abzuspielendes / höchstes empfangenes Paket
bool s_flushActive = false;
uint32_t s_flushRtp = 0;
volatile bool s_restart = false;        // Spieler soll neu puffern (FLUSH, Start)

volatile bool s_enabled = true;
volatile bool s_kick = false;           // laufende Verbindung beenden
volatile bool s_recording = false;      // Audio erwartet
volatile bool s_udpActive = false;      // UDP-Sockets offen
volatile bool s_rtpIdle = true;
volatile bool s_playing = false;
volatile uint32_t s_changes = 0;
volatile int32_t s_gainQ15 = 32768;     // Lautstärke des Senders
volatile uint8_t s_volPct = 100;
volatile uint32_t s_stPackets = 0, s_stLost = 0, s_stBad = 0, s_stResent = 0;

int s_audioSock = -1, s_ctrlSock = -1, s_timeSock = -1;
uint16_t s_audioPort = 0, s_ctrlPort = 0, s_timePort = 0;
sockaddr_in s_peer = {};
uint16_t s_peerCtrl = 0, s_peerTime = 0;
uint16_t s_resendSeq = 0;

bool s_encrypted = false;
uint8_t s_aesKey[16], s_aesIv[16];
esp_aes_context s_aes;
bool s_pcmL16 = false;                  // Sender schickt unkomprimiertes PCM (L16) statt ALAC
alac::Config s_cfg;
alac::Decoder s_dec;
int32_t* s_decWork = nullptr;

String s_sender, s_title, s_artist;
psa_key_id_t s_keySign = 0, s_keyDecrypt = 0;
uint8_t s_mac[6];
bool s_announced = false;
String s_annName;

struct Lock {
  Lock() { xSemaphoreTake(s_mx, portMAX_DELAY); }
  ~Lock() { xSemaphoreGive(s_mx); }
};

void changed() { s_changes = s_changes + 1; }

// ---- Hilfen ----
size_t b64decode(const String& in, uint8_t* out, size_t cap) {
  String s = in;
  s.trim();
  while (s.length() % 4) s += '=';  // AirPlay lässt die Auffüllzeichen weg
  size_t olen = 0;
  if (mbedtls_base64_decode(out, cap, &olen, (const unsigned char*)s.c_str(), s.length()) != 0) return 0;
  return olen;
}

String b64encode(const uint8_t* in, size_t n) {
  unsigned char out[400];
  size_t olen = 0;
  if (mbedtls_base64_encode(out, sizeof(out) - 1, &olen, in, n) != 0) return String();
  while (olen && out[olen - 1] == '=') olen--;
  out[olen] = 0;
  return String((const char*)out);
}

// Wert einer Kopfzeile (ohne Groß-/Kleinschreibung) aus dem Anfragekopf
String header(const char* head, size_t hlen, const char* name) {
  size_t nl = strlen(name);
  const char* p = head;
  const char* end = head + hlen;
  while (p < end) {
    const char* eol = (const char*)memchr(p, '\n', end - p);
    if (!eol) eol = end;
    if ((size_t)(eol - p) > nl + 1 && strncasecmp(p, name, nl) == 0 && p[nl] == ':') {
      const char* v = p + nl + 1;
      while (v < eol && *v == ' ') v++;
      const char* ve = eol;
      while (ve > v && (ve[-1] == '\r' || ve[-1] == ' ')) ve--;
      return String(v, ve - v);
    }
    p = eol + 1;
  }
  return String();
}

uint32_t param(const String& s, const char* key) {  // „control_port=6001“ in einer Transport-Zeile
  int i = s.indexOf(key);
  if (i < 0) return 0;
  return strtoul(s.c_str() + i + strlen(key), nullptr, 10);
}

void ntpNow(uint8_t* out) {  // 8 Byte NTP-Zeit (Sekunden seit 1900 + Bruchteil)
  timeval tv;
  gettimeofday(&tv, nullptr);
  uint32_t sec = (uint32_t)tv.tv_sec + 2208988800u;
  uint32_t frac = (uint32_t)(((uint64_t)tv.tv_usec << 32) / 1000000);
  for (int i = 0; i < 4; i++) {
    out[i] = sec >> (24 - 8 * i);
    out[4 + i] = frac >> (24 - 8 * i);
  }
}

int udpSock(uint16_t& port) {
  int s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
  if (s < 0) return -1;
  sockaddr_in a = {};
  a.sin_family = AF_INET;
  a.sin_addr.s_addr = htonl(INADDR_ANY);
  a.sin_port = 0;
  if (bind(s, (sockaddr*)&a, sizeof(a)) != 0) {
    close(s);
    return -1;
  }
  socklen_t l = sizeof(a);
  getsockname(s, (sockaddr*)&a, &l);
  port = ntohs(a.sin_port);
  int rcv = 16 * 1024;
  setsockopt(s, SOL_SOCKET, SO_RCVBUF, &rcv, sizeof(rcv));
  return s;
}

void resetRing() {
  for (int i = 0; i < SLOTS; i++) s_ring[i].valid = false;
  s_haveSeq = false;
  s_restart = true;
}

// ---- Sitzung ----
void closeUdp() {
  s_udpActive = false;
  for (int i = 0; i < 30 && !s_rtpIdle; i++) vTaskDelay(pdMS_TO_TICKS(10));
  if (s_audioSock >= 0) close(s_audioSock);
  if (s_ctrlSock >= 0) close(s_ctrlSock);
  if (s_timeSock >= 0) close(s_timeSock);
  s_audioSock = s_ctrlSock = s_timeSock = -1;
}

void endSession() {
  bool was = s_recording || s_udpActive;
  s_recording = false;
  closeUdp();
  {
    Lock l;
    resetRing();
    s_sender = s_title = s_artist = String();
  }
  if (was) {
    Serial.println("[AirPlay] Verbindung beendet");
    changed();
  }
}

// ---- mDNS ----
void refreshAnnounce() {
  bool want = s_enabled && s_keySign && net::connected() && wm::speakerAvailable();
  String name = g_settings.deviceName.length() ? g_settings.deviceName : String("Kumiki");
  if (s_announced && (!want || name != s_annName)) {
    mdns_service_remove("_raop", "_tcp");
    s_announced = false;
  }
  if (want && !s_announced) {
    char inst[96];
    snprintf(inst, sizeof(inst), "%02X%02X%02X%02X%02X%02X@%s", s_mac[0], s_mac[1], s_mac[2], s_mac[3], s_mac[4],
             s_mac[5], name.c_str());
    mdns_txt_item_t txt[] = {
        {"txtvers", "1"}, {"ch", "2"},      {"cn", "0,1"},   {"et", "0,1"},      {"sv", "false"},
        {"ek", "1"},      {"da", "true"},   {"sr", "44100"}, {"ss", "16"},       {"pw", "false"},
        {"vn", "65537"},  {"tp", "UDP"},    {"md", "0"},     {"vs", "130.14"},   {"sf", "0x4"},
        {"am", "KumiOS"},
    };
    if (mdns_service_add(inst, "_raop", "_tcp", RTSP_PORT, txt, sizeof(txt) / sizeof(txt[0])) == ESP_OK) {
      s_announced = true;
      s_annName = name;
      Serial.printf("[AirPlay] angemeldet als „%s“\n", name.c_str());
    }
  }
}

// ---- RTSP ----
void sendResp(int cs, const String& cseq, const String& extra, const String& body = String(),
              const char* status = "200 OK") {
  String r = "RTSP/1.0 ";
  r += status;
  r += "\r\nCSeq: " + cseq + "\r\nServer: AirTunes/130.14\r\nAudio-Jack-Status: connected; type=analog\r\n" + extra;
  if (body.length()) r += "Content-Length: " + String(body.length()) + "\r\n";
  r += "\r\n" + body;
  send(cs, r.c_str(), r.length(), 0);
}

String appleResponse(int cs, const String& challenge) {
  uint8_t ch[32];
  size_t n = b64decode(challenge, ch, sizeof(ch));
  if (n != 16) return String();
  uint8_t msg[48];
  size_t len = 0;
  memcpy(msg, ch, 16);
  len = 16;
  sockaddr_storage ss;
  socklen_t sl = sizeof(ss);
  getsockname(cs, (sockaddr*)&ss, &sl);
  if (ss.ss_family == AF_INET) {
    memcpy(msg + len, &((sockaddr_in*)&ss)->sin_addr, 4);
    len += 4;
  } else {
    memcpy(msg + len, &((sockaddr_in6*)&ss)->sin6_addr, 16);
    len += 16;
  }
  memcpy(msg + len, s_mac, 6);
  len += 6;
  while (len < 32) msg[len++] = 0;
  uint8_t sig[256];
  size_t siglen = 0;
  if (psa_sign_hash(s_keySign, PSA_ALG_RSA_PKCS1V15_SIGN_RAW, msg, len, sig, sizeof(sig), &siglen) != PSA_SUCCESS)
    return String();
  return b64encode(sig, siglen);
}

// DMAP-Metadaten (Titel, Interpret) aus SET_PARAMETER
void parseDmap(const uint8_t* p, size_t n, int depth = 0) {
  size_t i = 0;
  while (i + 8 <= n) {
    const uint8_t* tag = p + i;
    uint32_t len = (p[i + 4] << 24) | (p[i + 5] << 16) | (p[i + 6] << 8) | p[i + 7];
    if (i + 8 + len > n) break;
    const uint8_t* d = p + i + 8;
    if (!memcmp(tag, "mlit", 4) && depth < 3) parseDmap(d, len, depth + 1);
    else if (!memcmp(tag, "minm", 4)) s_title = String((const char*)d, len);
    else if (!memcmp(tag, "asar", 4)) s_artist = String((const char*)d, len);
    i += 8 + len;
  }
}

void handle(int cs, const char* head, size_t hlen, const char* body, size_t blen) {
  char method[24] = {0};
  sscanf(head, "%23s", method);
  String cseq = header(head, hlen, "CSeq");
  String m = method;

  if (m == "OPTIONS") {
    String extra = "Public: ANNOUNCE, SETUP, RECORD, PAUSE, FLUSH, TEARDOWN, OPTIONS, GET_PARAMETER, SET_PARAMETER\r\n";
    String ch = header(head, hlen, "Apple-Challenge");
    if (ch.length()) {
      String ar = appleResponse(cs, ch);
      if (ar.length()) extra += "Apple-Response: " + ar + "\r\n";
    }
    sendResp(cs, cseq, extra);
  } else if (m == "ANNOUNCE") {
    String sdp(body, blen);
    String key, iv, fmtp, rtpmap, name;
    int p = 0;
    while (p < (int)sdp.length()) {
      int e = sdp.indexOf('\n', p);
      if (e < 0) e = sdp.length();
      String line = sdp.substring(p, e);
      line.trim();
      if (line.startsWith("a=rsaaeskey:")) key = line.substring(12);
      else if (line.startsWith("a=aesiv:")) iv = line.substring(8);
      else if (line.startsWith("a=fmtp:")) fmtp = line.substring(7);
      else if (line.startsWith("a=rtpmap:")) rtpmap = line.substring(9);
      else if (line.startsWith("i=")) name = line.substring(2);
      p = e + 1;
    }
    bool ok = true;
    alac::Config cfg;
    bool l16 = rtpmap.indexOf("L16") >= 0;
    if (!l16) {
      uint32_t rate = 0;
      ok = rtpmap.indexOf("AppleLossless") >= 0 && alac::parseFmtp(fmtp.c_str(), cfg, &rate) && rate == 44100 &&
           cfg.frameLength <= FRAMES;
    }
    bool enc = false;
    uint8_t aesKey[256], aesIv[16];  // PSA verlangt Platz für den größtmöglichen Klartext
    if (ok && key.length()) {
      uint8_t ek[300];
      size_t ekl = b64decode(key, ek, sizeof(ek));
      size_t kl = 0;
      ok = ekl == 256 &&
           psa_asymmetric_decrypt(s_keyDecrypt, PSA_ALG_RSA_OAEP(PSA_ALG_SHA_1), ek, ekl, nullptr, 0, aesKey,
                                  sizeof(aesKey), &kl) == PSA_SUCCESS &&
           kl == 16 && b64decode(iv, aesIv, sizeof(aesIv)) == 16;
      enc = ok;
    }
    if (!ok) {
      Serial.printf("[AirPlay] ANNOUNCE nicht unterstützt: %s / %s\n", rtpmap.c_str(), fmtp.c_str());
      sendResp(cs, cseq, "", String(), "415 Unsupported Media Type");
      return;
    }
    String client = header(head, hlen, "X-Apple-Client-Name");
    if (!client.length()) client = name;
    {
      Lock l;
      s_pcmL16 = l16;
      s_cfg = cfg;
      s_dec.begin(cfg, s_decWork);
      s_encrypted = enc;
      if (enc) {
        memcpy(s_aesKey, aesKey, 16);
        memcpy(s_aesIv, aesIv, 16);
        esp_aes_setkey(&s_aes, s_aesKey, 128);
      }
      s_sender = client;
      s_title = s_artist = String();
    }
    changed();
    sendResp(cs, cseq, "");
  } else if (m == "SETUP") {
    String tr = header(head, hlen, "Transport");
    closeUdp();
    s_audioSock = udpSock(s_audioPort);
    s_ctrlSock = udpSock(s_ctrlPort);
    s_timeSock = udpSock(s_timePort);
    if (s_audioSock < 0 || s_ctrlSock < 0 || s_timeSock < 0) {
      closeUdp();
      sendResp(cs, cseq, "", String(), "500 Internal Server Error");
      return;
    }
    socklen_t pl = sizeof(s_peer);
    getpeername(cs, (sockaddr*)&s_peer, &pl);
    s_peerCtrl = param(tr, "control_port=");
    s_peerTime = param(tr, "timing_port=");
    s_udpActive = true;
    char t[200];
    snprintf(t, sizeof(t),
             "Transport: RTP/AVP/UDP;unicast;mode=record;server_port=%u;control_port=%u;timing_port=%u\r\n"
             "Session: 1\r\n",
             s_audioPort, s_ctrlPort, s_timePort);
    sendResp(cs, cseq, t);
  } else if (m == "RECORD") {
    {
      Lock l;
      resetRing();
      s_flushActive = false;
    }
    s_stPackets = s_stLost = s_stBad = s_stResent = 0;
    // Radio/Podcast anhalten – AirPlay hat jetzt den Lautsprecher (ein pausierter Podcast bleibt pausiert)
    stream::State st = stream::info().state;
    if (st == stream::Playing || st == stream::Buffering || st == stream::Connecting) stream::stop();
    s_recording = true;
    changed();
    String who = s_sender.length() ? s_sender : String("einem Gerät");
    {
      SysLock l;
      ui::toast("AirPlay von " + who);
    }
    Serial.printf("[AirPlay] Wiedergabe von %s%s\n", who.c_str(), s_encrypted ? " (verschlüsselt)" : "");
    sendResp(cs, cseq, "Audio-Latency: 11025\r\n");
  } else if (m == "FLUSH") {
    String ri = header(head, hlen, "RTP-Info");
    {
      Lock l;
      resetRing();
      int i = ri.indexOf("rtptime=");
      if (i >= 0) {
        s_flushRtp = strtoul(ri.c_str() + i + 8, nullptr, 10);
        s_flushActive = true;
      }
    }
    sendResp(cs, cseq, "");
  } else if (m == "SET_PARAMETER") {
    String ct = header(head, hlen, "Content-Type");
    if (ct.startsWith("text/parameters")) {
      String b(body, blen);
      int i = b.indexOf("volume:");
      if (i >= 0) {
        float v = b.substring(i + 7).toFloat();
        int32_t g = v <= -30.0f ? 0 : (int32_t)(powf(10.0f, v / 20.0f) * 32768.0f);
        s_gainQ15 = g > 32768 ? 32768 : g;
        s_volPct = v <= -30.0f ? 0 : (uint8_t)((v + 30.0f) / 30.0f * 100.0f + 0.5f);
        changed();
      }
    } else if (ct.startsWith("application/x-dmap-tagged")) {
      Lock l;
      parseDmap((const uint8_t*)body, blen);
      changed();
    }
    sendResp(cs, cseq, "");
  } else if (m == "GET_PARAMETER") {
    String b(body, blen);
    if (b.indexOf("volume") >= 0) {
      float db = s_volPct == 0 ? -144.0f : s_volPct * 0.3f - 30.0f;
      sendResp(cs, cseq, "Content-Type: text/parameters\r\n", "volume: " + String(db, 6) + "\r\n");
    } else {
      sendResp(cs, cseq, "");
    }
  } else if (m == "TEARDOWN") {
    sendResp(cs, cseq, "Connection: close\r\n");
    endSession();
  } else if (m == "GET") {
    sendResp(cs, cseq, "", String(), "404 Not Found");  // GET /info (AirPlay 2) gibt es hier nicht
  } else {
    sendResp(cs, cseq, "");  // z. B. POST /feedback
  }
}

const char* findHeaderEnd(const char* b, size_t n) {
  for (size_t i = 0; i + 3 < n; i++)
    if (b[i] == '\r' && b[i + 1] == '\n' && b[i + 2] == '\r' && b[i + 3] == '\n') return b + i;
  return nullptr;
}

void rtspTask(void*) {
  // erst loslegen, wenn das WLAN verbunden ist (vorher gibt es keinen Netzwerk-Stack für Sockets)
  while (!net::connected()) vTaskDelay(pdMS_TO_TICKS(500));
  char* buf = (char*)heap_caps_malloc(RTSP_BUF + 1, MALLOC_CAP_SPIRAM);
  int ls = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
  int one = 1;
  setsockopt(ls, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
  sockaddr_in a = {};
  a.sin_family = AF_INET;
  a.sin_addr.s_addr = htonl(INADDR_ANY);
  a.sin_port = htons(RTSP_PORT);
  if (!buf || ls < 0 || bind(ls, (sockaddr*)&a, sizeof(a)) != 0 || listen(ls, 2) != 0) {
    Serial.println("[AirPlay] Start fehlgeschlagen");
    vTaskDelete(nullptr);
    return;
  }
  int cs = -1;
  size_t have = 0, skip = 0;
  uint32_t lastAnn = 0;
  for (;;) {
    if (millis() - lastAnn > 2000) {
      lastAnn = millis();
      refreshAnnounce();
    }
    if ((s_kick || !s_enabled) && cs >= 0) {
      endSession();
      close(cs);
      cs = -1;
    }
    s_kick = false;
    fd_set rf;
    FD_ZERO(&rf);
    FD_SET(ls, &rf);
    int mx = ls;
    if (cs >= 0) {
      FD_SET(cs, &rf);
      if (cs > mx) mx = cs;
    }
    timeval tv = {0, 500000};
    if (select(mx + 1, &rf, nullptr, nullptr, &tv) <= 0) continue;
    if (FD_ISSET(ls, &rf)) {
      int n = accept(ls, nullptr, nullptr);
      if (n >= 0) {
        if (!s_enabled) {
          close(n);
        } else {
          if (cs >= 0) {  // neuer Sender übernimmt
            endSession();
            close(cs);
          }
          cs = n;
          have = skip = 0;
          setsockopt(cs, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));
          changed();
        }
      }
    }
    if (cs < 0 || !FD_ISSET(cs, &rf)) continue;
    int n = recv(cs, buf + have, RTSP_BUF - have, 0);
    if (n <= 0) {
      endSession();
      close(cs);
      cs = -1;
      changed();
      continue;
    }
    have += n;
    if (skip) {  // zu großer Inhalt (z. B. Cover): verwerfen
      size_t d = skip < have ? skip : have;
      memmove(buf, buf + d, have - d);
      have -= d;
      skip -= d;
    }
    for (;;) {
      const char* he = findHeaderEnd(buf, have);
      if (!he) {
        if (have >= RTSP_BUF) have = 0;  // kaputte Anfrage
        break;
      }
      size_t hlen = he + 4 - buf;
      size_t clen = header(buf, hlen, "Content-Length").toInt();
      if (hlen + clen > RTSP_BUF) {
        handle(cs, buf, hlen, "", 0);
        size_t inBuf = have - hlen;
        skip = clen > inBuf ? clen - inBuf : 0;
        have = 0;
        break;
      }
      if (have < hlen + clen) break;
      handle(cs, buf, hlen, buf + hlen, clen);
      if (cs < 0) break;
      memmove(buf, buf + hlen + clen, have - hlen - clen);
      have -= hlen + clen;
    }
  }
}

// ---- RTP (Audio, Steuerung, Zeit) ----
void requestResend(uint16_t first, uint16_t count) {
  if (s_ctrlSock < 0 || !s_peerCtrl) return;
  uint8_t r[8] = {0x80, 0xD5, (uint8_t)(s_resendSeq >> 8), (uint8_t)s_resendSeq, (uint8_t)(first >> 8),
                  (uint8_t)first, (uint8_t)(count >> 8), (uint8_t)count};
  s_resendSeq++;
  sockaddr_in to = s_peer;
  to.sin_port = htons(s_peerCtrl);
  sendto(s_ctrlSock, r, sizeof(r), 0, (sockaddr*)&to, sizeof(to));
}

void audioPacket(const uint8_t* p, size_t n, bool resent, uint8_t* tmp, int16_t* stereo, int16_t* mono) {
  if (n < 12 + 4) return;
  Lock l;  // Schlüssel und Decoder können sich mit einer neuen Sitzung ändern
  uint16_t seq = (p[2] << 8) | p[3];
  uint32_t ts = ((uint32_t)p[4] << 24) | (p[5] << 16) | (p[6] << 8) | p[7];
  const uint8_t* pay = p + 12;
  size_t plen = n - 12;
  if (plen > 2048) return;
  if (s_encrypted) {
    size_t n16 = plen & ~(size_t)15;
    uint8_t iv[16];
    memcpy(iv, s_aesIv, 16);
    if (n16) esp_aes_crypt_cbc(&s_aes, ESP_AES_DECRYPT, n16, iv, pay, tmp);
    memcpy(tmp + n16, pay + n16, plen - n16);
  } else {
    memcpy(tmp, pay, plen);
  }
  int frames;
  if (s_pcmL16) {
    frames = plen / 4;
    if (frames > FRAMES) frames = FRAMES;
    for (int i = 0; i < frames * 2; i++) stereo[i] = (int16_t)((tmp[2 * i] << 8) | tmp[2 * i + 1]);
  } else {
    frames = s_dec.decode(tmp, plen, stereo, FRAMES);
  }
  if (frames <= 0) {  // unlesbar: wie verloren behandeln
    s_stBad = s_stBad + 1;
    return;
  }
  if (resent) s_stResent = s_stResent + 1;
  else s_stPackets = s_stPackets + 1;
  for (int i = 0; i < frames; i++) mono[i] = (int16_t)(((int32_t)stereo[2 * i] + stereo[2 * i + 1]) / 2);

  if (s_flushActive && (int32_t)(ts - s_flushRtp) < 0) return;  // noch von vor dem Spulen
  s_flushActive = false;
  if (!s_haveSeq) {
    s_haveSeq = true;
    s_next = s_last = seq;
  }
  int16_t ahead = (int16_t)(seq - s_next);
  if (ahead < 0) return;  // zu spät
  if (ahead >= SLOTS) {   // Sprung: neu beginnen
    for (int i = 0; i < SLOTS; i++) s_ring[i].valid = false;
    s_next = s_last = seq;
    s_restart = true;
  }
  Slot& s = s_ring[seq % SLOTS];
  s.seq = seq;
  s.frames = frames;
  memcpy(s.pcm, mono, frames * 2);
  s.valid = true;
  int16_t newer = (int16_t)(seq - s_last);
  if (newer > 0) {
    if (!resent && newer > 1 && newer < 64) requestResend(s_last + 1, newer - 1);
    s_last = seq;
  }
}

void rtpTask(void*) {
  uint8_t* pkt = (uint8_t*)heap_caps_malloc(2048, MALLOC_CAP_SPIRAM);
  uint8_t* tmp = (uint8_t*)heap_caps_malloc(2048, MALLOC_CAP_SPIRAM);
  int16_t* stereo = (int16_t*)heap_caps_malloc(FRAMES * 4, MALLOC_CAP_SPIRAM);
  int16_t* mono = (int16_t*)heap_caps_malloc(FRAMES * 2, MALLOC_CAP_SPIRAM);
  uint32_t lastTiming = 0;
  for (;;) {
    if (!s_udpActive) {
      s_rtpIdle = true;
      vTaskDelay(pdMS_TO_TICKS(20));
      continue;
    }
    s_rtpIdle = false;
    int as = s_audioSock, ctl = s_ctrlSock, tm = s_timeSock;
    if (as < 0 || ctl < 0 || tm < 0) {
      vTaskDelay(pdMS_TO_TICKS(10));
      continue;
    }
    // Zeitabgleich anstoßen (manche Sender erwarten das)
    if (s_recording && s_peerTime && millis() - lastTiming > 3000) {
      lastTiming = millis();
      uint8_t q[32] = {0x80, 0xD2, 0x00, 0x07};
      ntpNow(q + 24);
      sockaddr_in to = s_peer;
      to.sin_port = htons(s_peerTime);
      sendto(tm, q, sizeof(q), 0, (sockaddr*)&to, sizeof(to));
    }
    fd_set rf;
    FD_ZERO(&rf);
    FD_SET(as, &rf);
    FD_SET(ctl, &rf);
    FD_SET(tm, &rf);
    int mx = as > ctl ? as : ctl;
    if (tm > mx) mx = tm;
    timeval tv = {0, 50000};
    if (select(mx + 1, &rf, nullptr, nullptr, &tv) <= 0) continue;
    if (FD_ISSET(as, &rf)) {
      int n = recv(as, pkt, 2048, 0);
      if (n > 0 && s_recording) audioPacket(pkt, n, false, tmp, stereo, mono);
    }
    if (FD_ISSET(ctl, &rf)) {
      int n = recv(ctl, pkt, 2048, 0);
      if (n > 4 && (pkt[1] & 0x7F) == 0x56 && s_recording) audioPacket(pkt + 4, n - 4, true, tmp, stereo, mono);
    }
    if (FD_ISSET(tm, &rf)) {
      sockaddr_in from;
      socklen_t fl = sizeof(from);
      int n = recvfrom(tm, pkt, 2048, 0, (sockaddr*)&from, &fl);
      if (n >= 32 && (pkt[1] & 0x7F) == 0x52) {  // Zeitanfrage beantworten
        uint8_t r[32] = {0x80, 0xD3, 0x00, 0x07};
        memcpy(r + 8, pkt + 24, 8);  // Ursprungszeit = Sendezeit der Anfrage
        ntpNow(r + 16);
        ntpNow(r + 24);
        sendto(tm, r, sizeof(r), 0, (sockaddr*)&from, fl);
      }
    }
  }
}

// ---- Wiedergabe ----
void playerTask(void*) {
  int16_t* out = (int16_t*)heap_caps_malloc((FRAMES + 2) * 2, MALLOC_CAP_SPIRAM);
  bool acquired = false, playing = false;
  uint32_t idleSince = 0, playSince = 0;
  int base = -1;  // Füllstand, um den der Takt nachgeführt wird (gemessen kurz nach dem Start)
  for (;;) {
    if (!s_recording) {
      if (acquired) {
        audio::streamRelease();
        acquired = false;
      }
      if (playing) {
        playing = false;
        s_playing = false;
        changed();
      }
      vTaskDelay(pdMS_TO_TICKS(30));
      continue;
    }
    int fill;
    {
      Lock l;
      if (s_restart) {
        s_restart = false;
        if (playing) {
          playing = false;
          s_playing = false;
          changed();
        }
      }
      fill = s_haveSeq ? (int16_t)(s_last - s_next) + 1 : 0;
    }
    if (!playing) {
      if (fill < START_FILL) {
        // pausiert bzw. am Puffern: Lautsprecher nach kurzer Zeit freigeben (Verstärker aus)
        if (!idleSince) idleSince = millis();
        if (acquired && millis() - idleSince > 1500) {
          audio::streamRelease();
          acquired = false;
        }
        vTaskDelay(pdMS_TO_TICKS(10));
        continue;
      }
      idleSince = 0;
      playSince = millis();
      base = -1;
      playing = true;
      s_playing = true;
      changed();
    }
    if (fill <= 0) {  // Puffer leer: neu puffern
      playing = false;
      s_playing = false;
      changed();
      continue;
    }
    if (!acquired) {
      if (!audio::streamAcquire(44100, 200)) {
        vTaskDelay(pdMS_TO_TICKS(50));
        continue;
      }
      acquired = true;
    }
    if (audio::streamPreempted()) {  // Wecker/Ton hat Vorrang
      audio::streamRelease();
      acquired = false;
      while (audio::streamPreempted() && s_recording) vTaskDelay(pdMS_TO_TICKS(20));
      Lock l;
      if (s_haveSeq) s_next = s_last + 1;  // Verpasstes überspringen
      for (int i = 0; i < SLOTS; i++) s_ring[i].valid = false;
      s_restart = true;
      continue;
    }
    int frames = FRAMES;
    {
      Lock l;
      Slot& s = s_ring[s_next % SLOTS];
      if (s.valid && s.seq == s_next) {
        frames = s.frames;
        memcpy(out, s.pcm, frames * 2);
        s.valid = false;
      } else {
        memset(out, 0, FRAMES * 2);  // verloren: Stille
        s_stLost = s_stLost + 1;
      }
      s_next++;
      // zu viel im Puffer (Sender schneller oder Burst): ganze Pakete überspringen
      while ((int16_t)(s_last - s_next) + 1 > START_FILL + 250) {
        s_ring[s_next % SLOTS].valid = false;
        s_next++;
      }
    }
    // Lautstärke des Senders
    int32_t g = s_gainQ15;
    if (g < 32768)
      for (int i = 0; i < frames; i++) out[i] = (int16_t)(((int32_t)out[i] * g) >> 15);
    // Takt nachführen: einen Abtastwert weglassen bzw. verdoppeln. Der Zielwert wird 3 s nach dem Start gemessen
    // (ein Teil des Vorpuffers wandert sofort in den Tonpuffer von audio::, das soll nicht als Abweichung zählen).
    if (base < 0 && millis() - playSince > 3000) base = fill;
    if (base < 0) {
    } else if (fill > base + DRIFT_BAND && frames > 1) frames--;
    else if (fill < base - DRIFT_BAND && frames > 0) {
      out[frames] = out[frames - 1];
      frames++;
    }
    audio::streamWrite(out, frames);
  }
}

bool initCrypto() {
  if (psa_crypto_init() != PSA_SUCCESS) return false;
  psa_key_attributes_t a = PSA_KEY_ATTRIBUTES_INIT;
  psa_set_key_type(&a, PSA_KEY_TYPE_RSA_KEY_PAIR);
  psa_set_key_usage_flags(&a, PSA_KEY_USAGE_SIGN_HASH);
  psa_set_key_algorithm(&a, PSA_ALG_RSA_PKCS1V15_SIGN_RAW);
  if (psa_import_key(&a, kAirportKey, sizeof(kAirportKey), &s_keySign) != PSA_SUCCESS) return false;
  psa_key_attributes_t b = PSA_KEY_ATTRIBUTES_INIT;
  psa_set_key_type(&b, PSA_KEY_TYPE_RSA_KEY_PAIR);
  psa_set_key_usage_flags(&b, PSA_KEY_USAGE_DECRYPT);
  psa_set_key_algorithm(&b, PSA_ALG_RSA_OAEP(PSA_ALG_SHA_1));
  return psa_import_key(&b, kAirportKey, sizeof(kAirportKey), &s_keyDecrypt) == PSA_SUCCESS;
}
}  // namespace

void begin() {
  s_enabled = g_settings.airplay;
  s_mx = xSemaphoreCreateMutex();
  s_ring = (Slot*)heap_caps_calloc(SLOTS, sizeof(Slot), MALLOC_CAP_SPIRAM);
  s_decWork = (int32_t*)heap_caps_malloc(4 * FRAMES * sizeof(int32_t), MALLOC_CAP_SPIRAM);
  esp_read_mac(s_mac, ESP_MAC_WIFI_STA);
  esp_aes_init(&s_aes);
  if (!s_mx || !s_ring || !s_decWork) {
    Serial.println("[AirPlay] kein Speicher");
    return;
  }
  if (!initCrypto()) {
    Serial.println("[AirPlay] Schlüssel konnte nicht geladen werden");
    s_keySign = 0;
    return;
  }
  s_dec.begin(s_cfg, s_decWork);
  xTaskCreatePinnedToCoreWithCaps(rtspTask, "airplay", 8192, nullptr, 2, nullptr, 0, MALLOC_CAP_SPIRAM);
  xTaskCreatePinnedToCoreWithCaps(rtpTask, "airplay-rtp", 6144, nullptr, 5, nullptr, 0, MALLOC_CAP_SPIRAM);
  xTaskCreatePinnedToCoreWithCaps(playerTask, "airplay-play", 4096, nullptr, 6, nullptr, 1, MALLOC_CAP_SPIRAM);
}

void stop() { s_kick = true; }

bool enabled() { return s_enabled; }

void setEnabled(bool on) {
  s_enabled = on;
  if (!on) s_kick = true;
}

Info info() {
  Info i;
  i.connected = s_recording;
  i.playing = s_playing;
  i.volume = s_volPct;
  i.packets = s_stPackets;
  i.lost = s_stLost;
  i.bad = s_stBad;
  i.resent = s_stResent;
  if (s_mx) {
    Lock l;
    i.sender = s_sender;
    i.title = s_title;
    i.artist = s_artist;
  }
  return i;
}

uint32_t changes() { return s_changes; }

}  // namespace airplay
