#include "alac.h"
#include <string.h>
#include <stdlib.h>

namespace alac {
namespace {

// Bitleser, höchstwertiges Bit zuerst; liest hinter dem Ende Nullen (wird über overrun() erkannt)
struct Bits {
  const uint8_t* p;
  size_t len;   // Bytes
  size_t pos;   // Bits
  bool overrun() const { return pos > len * 8; }
  uint32_t get(int n) {  // n <= 32
    uint32_t v = 0;
    for (int i = 0; i < n; i++) {
      size_t byte = pos >> 3;
      uint32_t bit = byte < len ? (p[byte] >> (7 - (pos & 7))) & 1 : 0;
      v = (v << 1) | bit;
      pos++;
    }
    return v;
  }
  uint32_t show(int n) {
    size_t save = pos;
    uint32_t v = get(n);
    pos = save;
    return v;
  }
  int32_t sget(int n) {
    uint32_t v = get(n);
    if (n < 32 && (v & (1u << (n - 1)))) v |= ~0u << n;
    return (int32_t)v;
  }
};

inline int log2i(uint32_t v) {
  int r = 0;
  while (v >>= 1) r++;
  return r;
}
inline int32_t signExtend(int32_t v, int bits) {
  int s = 32 - bits;
  return (int32_t)((uint32_t)v << s) >> s;
}
inline int signOnly(int v) { return v < 0 ? -1 : (v > 0 ? 1 : 0); }

uint32_t decodeScalar(Bits& b, int k, int bps) {
  uint32_t x = 0;
  while (x < 9 && b.get(1)) x++;  // unär, höchstens 9
  if (x > 8) return b.get(bps);   // Escape: Wert direkt
  if (k != 1) {
    uint32_t extra = b.show(k);
    x = (x << k) - x;
    if (extra > 1) {
      x += extra - 1;
      b.pos += k;
    } else {
      b.pos += k - 1;
    }
  }
  return x;
}

void riceDecompress(Bits& b, int32_t* out, int n, int bps, uint32_t mult, const Config& c) {
  uint32_t history = c.mb;
  int signMod = 0;
  for (int i = 0; i < n; i++) {
    int k = log2i((history >> 9) + 3);
    if (k > c.kb) k = c.kb;
    uint32_t x = decodeScalar(b, k, bps);
    x += signMod;
    signMod = 0;
    out[i] = (int32_t)((x >> 1) ^ (0u - (x & 1)));
    if (x > 0xffff) history = 0xffff;
    else history += x * mult - ((history * mult) >> 9);
    // Folgen von Nullen
    if (history < 128 && i + 1 < n) {
      k = 7 - log2i(history) + ((history + 16) >> 6);
      if (k > c.kb) k = c.kb;
      int block = (int)decodeScalar(b, k, 16);
      if (block > 0) {
        if (block >= n - i) block = n - i - 1;
        memset(&out[i + 1], 0, block * sizeof(int32_t));
        i += block;
      }
      if (block <= 0xffff) signMod = 1;
      history = 0;
    }
    if (b.overrun()) return;
  }
}

void lpcPredict(const int32_t* errBuf, int32_t* out, int n, int bps, int16_t* coefs, int order, int quant) {
  out[0] = errBuf[0];
  if (n <= 1) return;
  if (!order) {
    memmove(&out[1], &errBuf[1], (n - 1) * sizeof(int32_t));
    return;
  }
  if (order == 31) {
    for (int i = 1; i < n; i++) out[i] = signExtend(out[i - 1] + errBuf[i], bps);
    return;
  }
  int i;
  for (i = 1; i <= order && i < n; i++) out[i] = signExtend(out[i - 1] + errBuf[i], bps);
  for (; i < n; i++) {
    const int32_t* pred = &out[i - order - 1];
    int32_t d = pred[0];
    pred++;
    int64_t val = 0;
    for (int j = 0; j < order; j++) val += (int64_t)(pred[j] - d) * coefs[j];
    val = (val + (1LL << (quant - 1))) >> quant;
    int32_t errVal = errBuf[i];
    out[i] = signExtend((int32_t)(val + d + errVal), bps);
    // Koeffizienten anpassen
    int es = signOnly(errVal);
    if (es) {
      for (int j = 0; j < order && errVal * es > 0; j++) {
        int32_t v = d - pred[j];
        int s = signOnly(v) * es;
        coefs[j] -= s;
        v *= s;
        errVal -= (v >> quant) * (j + 1);
      }
    }
  }
}

}  // namespace

bool parseFmtp(const char* f, Config& c, uint32_t* sampleRate) {
  // „96 352 0 16 40 10 14 2 255 0 0 44100“ (die führende Nutzlast-Nummer ist optional)
  long v[12];
  int n = 0;
  const char* p = f;
  while (*p && n < 12) {
    while (*p == ' ' || *p == '\t') p++;
    if (!*p) break;
    char* e;
    v[n] = strtol(p, &e, 10);
    if (e == p) break;
    n++;
    p = e;
  }
  int o = n == 12 ? 1 : 0;
  if (n - o < 11) return false;
  c.frameLength = (uint32_t)v[o + 0];
  c.bitDepth = (uint8_t)v[o + 2];
  c.pb = (uint8_t)v[o + 3];
  c.mb = (uint8_t)v[o + 4];
  c.kb = (uint8_t)v[o + 5];
  c.channels = (uint8_t)v[o + 6];
  if (sampleRate) *sampleRate = (uint32_t)v[o + 10];
  return c.frameLength > 0 && c.frameLength <= 8192 && c.bitDepth == 16 && (c.channels == 1 || c.channels == 2);
}

void Decoder::begin(const Config& c, int32_t* work) {
  c_ = c;
  err_[0] = work;
  err_[1] = work + c.frameLength;
  out_[0] = work + 2 * c.frameLength;
  out_[1] = work + 3 * c.frameLength;
}

int Decoder::decode(const uint8_t* in, size_t len, int16_t* out, size_t outFrames) {
  Bits b = {in, len, 0};
  int channels = b.get(3) + 1;  // Elementtyp: 0 = ein Kanal (SCE), 1 = Kanalpaar (CPE)
  if (channels > 2 || channels > c_.channels) return -1;
  b.get(4);   // Element-Kennung
  b.get(12);  // unbenutzt
  bool hasSize = b.get(1);
  int extraBits = b.get(2) << 3;
  bool compressed = !b.get(1);
  uint32_t n = hasSize ? b.get(32) : c_.frameLength;
  if (n == 0 || n > c_.frameLength || n > outFrames) return -1;
  if (extraBits) return -1;  // nur 16 Bit
  int bps = c_.bitDepth - extraBits + channels - 1;
  int shift = 0, weight = 0;
  if (compressed) {
    shift = b.get(8);
    weight = b.get(8);
    int16_t coefs[2][32];
    int order[2], ptype[2], quant[2], mult[2];
    for (int ch = 0; ch < channels; ch++) {
      ptype[ch] = b.get(4);
      quant[ch] = b.get(4);
      mult[ch] = b.get(3);
      order[ch] = b.get(5);
      if (!quant[ch]) return -1;
      for (int i = order[ch] - 1; i >= 0; i--) coefs[ch][i] = (int16_t)b.sget(16);
    }
    for (int ch = 0; ch < channels; ch++) {
      riceDecompress(b, err_[ch], n, bps, (uint32_t)mult[ch] * c_.pb / 4, c_);
      if (b.overrun()) return -1;
      if (ptype[ch] == 15) lpcPredict(err_[ch], err_[ch], n, bps, coefs[ch], 31, 0);
      else if (ptype[ch] != 0) return -1;
      lpcPredict(err_[ch], out_[ch], n, bps, coefs[ch], order[ch], quant[ch]);
    }
  } else {
    for (uint32_t i = 0; i < n; i++)
      for (int ch = 0; ch < channels; ch++) out_[ch][i] = b.sget(c_.bitDepth);
    if (b.overrun()) return -1;
  }
  if (channels == 2 && weight) {
    for (uint32_t i = 0; i < n; i++) {
      int32_t a = out_[0][i], bb = out_[1][i];
      a -= (int32_t)(((int64_t)bb * weight) >> shift);
      bb += a;
      out_[0][i] = bb;
      out_[1][i] = a;
    }
  }
  for (uint32_t i = 0; i < n; i++) {
    for (int ch = 0; ch < c_.channels; ch++) {
      int32_t v = out_[ch < channels ? ch : 0][i];
      if (v > 32767) v = 32767;
      if (v < -32768) v = -32768;
      out[i * c_.channels + ch] = (int16_t)v;
    }
  }
  return (int)n;
}

}  // namespace alac
