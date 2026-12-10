// Audio: ES8311-Codec (I2C 0x18) + I2S (16 kHz, mono, 16 Bit) + Verstärker (aktiv LOW)
#include "audio.h"
#include <Arduino.h>
#include <Wire.h>
#include <ESP_I2S.h>
#include <math.h>
#include "esp_heap_caps.h"
#include "freertos/stream_buffer.h"
#include "../config.h"

namespace audio {
namespace {
I2SClass s_i2s;
bool s_ok = false;
uint8_t s_vol = 70;
QueueHandle_t s_jobs = nullptr;
QueueHandle_t s_results = nullptr;
SemaphoreHandle_t s_dev = nullptr;     // I2S-Zugriff: Aufträge und Stream wechseln sich ab
volatile bool s_preempt = false;       // ein Auftrag wartet -> Stream gibt das Gerät frei
volatile bool s_streaming = false;
TaskHandle_t s_streamOwner = nullptr;  // Task, dem die Stream-Wiedergabe gerade gehört (Radio oder AirPlay)
bool ownsStream() { return s_streaming && s_streamOwner == xTaskGetCurrentTaskHandle(); }
uint32_t s_rate = AUDIO_RATE;
volatile uint32_t s_ovf = 0;           // I2S-Puffer leergelaufen (Aussetzer)
i2s_chan_handle_t s_hooked = nullptr;
SemaphoreHandle_t s_io = nullptr;      // I2S-Schreiben und Umkonfigurieren nie gleichzeitig (Ausgabe-Task!)
struct Io {
  Io() { if (s_io) xSemaphoreTake(s_io, portMAX_DELAY); }
  ~Io() { if (s_io) xSemaphoreGive(s_io); }
};

// Stream-Puffer: Radio/AirPlay schreiben hinein, der Task „audio-out“ (hohe Priorität) leert ihn in die I2S-DMA.
// Die DMA selbst fasst nur ~30 ms; der Puffer überbrückt Verzögerungen des Decoders (WLAN, Display, PSRAM).
constexpr size_t PCM_FIFO = 32768;     // ≈ 340 ms bei 48 kHz mono 16 Bit
StreamBufferHandle_t s_fifo = nullptr;
StaticStreamBuffer_t s_fifoCtl;
volatile bool s_outBusy = false;
volatile uint32_t s_minFill = PCM_FIFO;  // kleinster Füllstand seit der letzten Messung (Bytes)
volatile bool s_fifoPrimed = false;      // Puffer war schon einmal gefüllt (Anlauf zählt nicht)

bool IRAM_ATTR onOvf(i2s_chan_handle_t, i2s_event_data_t*, void*) {
  s_ovf = s_ovf + 1;
  return false;
}
void hookOvf() {
  i2s_chan_handle_t tx = s_i2s.txChan();
  if (!tx) return;
  i2s_channel_disable(tx);
  i2s_event_callbacks_t cb = {};
  cb.on_send_q_ovf = onOvf;
  i2s_channel_register_event_callback(tx, &cb, nullptr);
  i2s_channel_enable(tx);
}

struct Job {
  enum Kind : uint8_t { Tone, Play, Record, Detect } kind;
  uint32_t owner;
  float hz;
  uint32_t ms;
  int16_t* pcm;
  size_t samples;
};

bool wr(uint8_t reg, uint8_t val) {
  Wire.beginTransmission(ES8311_ADDR);
  Wire.write(reg);
  Wire.write(val);
  return Wire.endTransmission() == 0;
}
int rd(uint8_t reg) {
  Wire.beginTransmission(ES8311_ADDR);
  Wire.write(reg);
  if (Wire.endTransmission(false) != 0) return -1;
  if (Wire.requestFrom((uint16_t)ES8311_ADDR, (size_t)1, true) != 1) return -1;
  return Wire.read();
}

void amp(bool on) { digitalWrite(PIN_AMP_EN, on ? LOW : HIGH); }

void applyVolume() {
  // 0..100 -> DAC-Register 0x32 (0xBF = 0 dB, 0.5 dB/Schritt)
  uint8_t reg = s_vol == 0 ? 0 : (uint8_t)(0x60 + (uint32_t)s_vol * (0xBF - 0x60) / 100);
  wr(0x32, reg);
  wr(0x31, s_vol == 0 ? 0x60 : 0x00);  // Mute-Bits
}

bool codecInit() {
  if (rd(0xFD) < 0) return false;  // Chip-ID-Register; Codec antwortet nicht
  wr(0x00, 0x1F);
  delay(20);
  wr(0x00, 0x00);
  wr(0x45, 0x00);
  wr(0x01, 0x3F);  // Takte an, MCLK vom Pin
  wr(0x02, 0x00);  // Vorteiler 1, MCLK = 256·fs
  wr(0x03, 0x10);  // ADC-Oversampling
  wr(0x04, 0x10);  // DAC-Oversampling
  wr(0x05, 0x00);
  wr(0x06, 0x03);
  wr(0x07, 0x00);
  wr(0x08, 0xFF);
  wr(0x09, 0x0C);  // Serieller Eingang: I2S, 16 Bit
  wr(0x0A, 0x0C);  // Serieller Ausgang: I2S, 16 Bit
  wr(0x0B, 0x00);
  wr(0x0C, 0x00);
  wr(0x10, 0x1F);
  wr(0x11, 0x7F);
  wr(0x00, 0x80);  // Slave-Modus, eingeschaltet
  wr(0x0D, 0x01);  // Analogteil an
  wr(0x0E, 0x02);  // PGA + ADC-Modulator an
  wr(0x12, 0x00);  // DAC an
  wr(0x13, 0x10);  // Ausgangstreiber an
  wr(0x14, 0x1A);  // Analoges Mikrofon (MIC1), PGA +30 dB
  wr(0x15, 0x40);  // ADC-Rampe (wie Espressif-Referenztreiber)
  wr(0x16, 0x26);  // zusätzliche Mikrofon-Verstärkung (+36 dB) – auf dem Board live eingemessen
  wr(0x17, 0xEF);  // ADC-Lautstärke (+24 dB digital)
  wr(0x1B, 0x0A);
  wr(0x1C, 0x6A);
  wr(0x37, 0x08);  // DAC-Equalizer umgehen
  applyVolume();
  return true;
}

void pushResult(const Result& r) {
  if (!s_results) return;
  if (xQueueSend(s_results, &r, 0) != pdTRUE && r.pcm) heap_caps_free(r.pcm);
}

void writeAll(const int16_t* data, size_t samples) {
  Io io;
  const uint8_t* p = (const uint8_t*)data;
  size_t left = samples * 2;
  while (left) {
    size_t n = s_i2s.write(p, left > 1024 ? 1024 : left);
    if (n == 0) break;
    p += n;
    left -= n;
  }
}

void silence(uint32_t ms) {
  static int16_t z[256] = {0};
  size_t total = AUDIO_RATE * ms / 1000;
  while (total) {
    size_t n = total > 256 ? 256 : total;
    writeAll(z, n);
    total -= n;
  }
}

volatile uint8_t s_speaker = 0;
volatile float s_ratio = 0, s_quiet = 0, s_loud = 0;
volatile bool s_detectNoAmp = false;  // Entwicklung: Erkennung mit ausgeschaltetem Verstärker (Gegenprobe)

// Leistung bei einer Frequenz (Goertzel-Algorithmus)
float goertzel(const int16_t* x, size_t n, float hz) {
  float k = 2.0f * cosf(2.0f * (float)M_PI * hz / AUDIO_RATE), s1 = 0, s2 = 0;
  for (size_t i = 0; i < n; i++) {
    float s0 = x[i] + k * s1 - s2;
    s2 = s1;
    s1 = s0;
  }
  return (s1 * s1 + s2 * s2 - k * s1 * s2) / (float)(n * n);
}

void readSamples(int16_t* dst, size_t n) {
  size_t got = 0;
  uint32_t t0 = millis();
  while (got < n * 2 && millis() - t0 < 1000) got += s_i2s.readBytes((char*)dst + got, n * 2 - got);
}

// Muster-Test: Pause–Ton–Pause–Ton (je 300 ms). Der Ton muss in BEIDEN Ton-Fenstern deutlich
// über BEIDEN Pausen-Fenstern liegen – zufällige Raumgeräusche folgen diesem Muster praktisch nie.
void runDetect() {
  const float hz = 1000;
  const size_t seg = AUDIO_RATE * 300 / 1000;   // Samples pro Abschnitt
  const int segs = 4;                            // aus, an, aus, an
  const size_t total = seg * segs;
  int16_t* rec = (int16_t*)heap_caps_malloc(total * 2, MALLOC_CAP_SPIRAM);
  if (!rec) return;
  uint8_t keepVol = s_vol;
  s_vol = 50;
  applyVolume();
  amp(!s_detectNoAmp);
  silence(40);
  {
    int16_t dump[256];
    readSamples(dump, 256);  // Empfangspuffer leeren
  }
  int16_t buf[256];
  float phase = 0, inc = 2.0f * (float)M_PI * hz / AUDIO_RATE;
  size_t pos = 0, got = 0;
  while (pos < total) {
    size_t n = 0;
    for (; n < 256 && pos < total; n++, pos++) {
      size_t inSeg = pos % seg;
      bool on = (pos / seg) % 2 == 1;
      float env = 0;
      if (on) env = inSeg < 160 ? inSeg / 160.0f : (seg - inSeg < 160 ? (seg - inSeg) / 160.0f : 1.0f);
      buf[n] = (int16_t)(sinf(phase) * 9000.0f * env);
      phase += inc;
      if (phase > 2 * (float)M_PI) phase -= 2 * (float)M_PI;
    }
    writeAll(buf, n);
    if (got < total) got += s_i2s.readBytes((char*)(rec + got), min(n, total - got) * 2) / 2;
  }
  silence(30);
  amp(false);
  s_vol = keepVol;
  applyVolume();
  // jeweils die zweite Hälfte jedes Abschnitts auswerten (Puffer-Latenz überspringen)
  float onMin = 1e30f, offMax = 0;
  for (int k = 0; k < segs; k++) {
    size_t from = k * seg + seg / 2, to = (k + 1) * seg;
    if (to > got) break;
    float pw = goertzel(rec + from, to - from, hz);
    if (k % 2) onMin = fminf(onMin, pw);
    else offMax = fmaxf(offMax, pw);
  }
  heap_caps_free(rec);
  if (onMin > 1e29f) onMin = 0;
  s_quiet = offMax;
  s_loud = onMin;
  s_ratio = onMin / (offMax + 1e-3f);
  // Eingemessen auf dem Board: mit Lautsprecher ~2,5e8, Verstärker aus (nur Übersprechen) ~50
  s_speaker = (onMin > 100000.0f && s_ratio > 100.0f) ? 1 : 2;
}

void runJob(Job& j);

void task(void*) {
  Job j;
  for (;;) {
    if (xQueueReceive(s_jobs, &j, portMAX_DELAY) != pdTRUE) continue;
    if (j.kind == Job::Detect && j.ms) vTaskDelay(pdMS_TO_TICKS(j.ms));  // beim Start: Codec erst einschwingen lassen
    // Töne, Aufnahmen und Erkennung haben Vorrang vor dem Stream (z. B. Wecker)
    s_preempt = true;
    xSemaphoreTake(s_dev, portMAX_DELAY);
    s_preempt = false;
    runJob(j);
    xSemaphoreGive(s_dev);
  }
}

void runJob(Job& j) {
  {
    if (j.kind == Job::Detect) {
      runDetect();
      return;
    }
    if (j.kind == Job::Tone || j.kind == Job::Play) {
      amp(true);
      silence(15);
      if (j.kind == Job::Tone) {
        const size_t total = (size_t)AUDIO_RATE * j.ms / 1000;
        const size_t fade = AUDIO_RATE / 200;  // 5 ms
        int16_t buf[256];
        float phase = 0, inc = 2.0f * (float)M_PI * j.hz / AUDIO_RATE;
        size_t i = 0;
        while (i < total) {
          size_t n = 0;
          for (; n < 256 && i < total; n++, i++) {
            float env = 1.0f;
            if (i < fade) env = (float)i / fade;
            else if (total - i < fade) env = (float)(total - i) / fade;
            buf[n] = (int16_t)(sinf(phase) * 12000.0f * env);
            phase += inc;
            if (phase > 2 * (float)M_PI) phase -= 2 * (float)M_PI;
          }
          writeAll(buf, n);
        }
      } else {
        writeAll(j.pcm, j.samples);
        heap_caps_free(j.pcm);
      }
      silence(40);
      amp(false);
      Result r = {Result::Played, j.owner, nullptr, 0, 0, nullptr};
      pushResult(r);
    } else {  // Record
      size_t samples = (size_t)AUDIO_RATE * j.ms / 1000;
      int16_t* pcm = (int16_t*)heap_caps_malloc(samples * 2, MALLOC_CAP_SPIRAM);
      Result r = {Result::Recorded, j.owner, nullptr, 0, 0, nullptr};
      if (!pcm) {
        r.err = "kein Speicher";
        pushResult(r);
        return;
      }
      // Puffer leeren, dann aufnehmen
      {
        uint8_t dump[512];
        s_i2s.readBytes((char*)dump, sizeof(dump));
      }
      size_t got = 0;
      uint32_t t0 = millis();
      while (got < samples * 2 && millis() - t0 < j.ms + 500) {
        size_t n = s_i2s.readBytes((char*)pcm + got, samples * 2 - got);
        got += n;
      }
      double acc = 0;
      size_t ns = got / 2;
      for (size_t i = 0; i < ns; i++) acc += (double)pcm[i] * pcm[i];
      r.pcm = pcm;
      r.samples = ns;
      r.level = ns ? (float)fmin(1.0, sqrt(acc / ns) / 8000.0) : 0;
      pushResult(r);
    }
  }
}
void outTask(void*) {
  static int16_t buf[512];
  for (;;) {
    size_t n = xStreamBufferReceive(s_fifo, buf, sizeof(buf), pdMS_TO_TICKS(50));
    if (!n) continue;
    s_outBusy = true;
    writeAll(buf, n / 2);
    s_outBusy = false;
    size_t fill = xStreamBufferBytesAvailable(s_fifo);
    if (fill >= PCM_FIFO / 2) s_fifoPrimed = true;
    if (s_fifoPrimed && fill < s_minFill) s_minFill = fill;
  }
}

// warten, bis alles Gepufferte gespielt ist
void drain(uint32_t maxMs) {
  uint32_t t0 = millis();
  while ((xStreamBufferBytesAvailable(s_fifo) || s_outBusy) && millis() - t0 < maxMs) vTaskDelay(pdMS_TO_TICKS(5));
}
}  // namespace

bool begin() {
  pinMode(PIN_AMP_EN, OUTPUT);
  amp(false);
  s_i2s.setPins(PIN_I2S_BCLK, PIN_I2S_WS, PIN_I2S_DOUT, PIN_I2S_DIN, PIN_I2S_MCLK);
  if (!s_i2s.begin(I2S_MODE_STD, AUDIO_RATE, I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_MONO)) return false;
  if (!codecInit()) return false;
  s_jobs = xQueueCreate(6, sizeof(Job));
  s_results = xQueueCreate(6, sizeof(Result));
  s_dev = xSemaphoreCreateMutex();
  s_io = xSemaphoreCreateMutex();
  xTaskCreatePinnedToCore(task, "audio", 4096, nullptr, 5, nullptr, 0);
  uint8_t* mem = (uint8_t*)heap_caps_malloc(PCM_FIFO + 1, MALLOC_CAP_SPIRAM);
  if (mem) s_fifo = xStreamBufferCreateStatic(PCM_FIFO, 512, mem, &s_fifoCtl);
  if (s_fifo) xTaskCreatePinnedToCore(outTask, "audio-out", 3072, nullptr, 12, nullptr, 1);
  s_ok = true;
  return true;
}

bool ok() { return s_ok; }

void setVolume(uint8_t v) {
  s_vol = v > 100 ? 100 : v;
  if (s_ok) applyVolume();
}
uint8_t volume() { return s_vol; }

bool tone(uint32_t owner, float hz, uint32_t ms) {
  if (!s_ok || hz < 20 || hz > 12000) return false;
  if (ms > 5000) ms = 5000;
  Job j = {Job::Tone, owner, hz, ms, nullptr, 0};
  return xQueueSend(s_jobs, &j, 0) == pdTRUE;
}

bool play(uint32_t owner, const int16_t* pcm, size_t samples) {
  if (!s_ok || !samples) return false;
  int16_t* copy = (int16_t*)heap_caps_malloc(samples * 2, MALLOC_CAP_SPIRAM);
  if (!copy) return false;
  memcpy(copy, pcm, samples * 2);
  Job j = {Job::Play, owner, 0, 0, copy, samples};
  if (xQueueSend(s_jobs, &j, 0) != pdTRUE) {
    heap_caps_free(copy);
    return false;
  }
  return true;
}

bool record(uint32_t owner, uint32_t ms) {
  if (!s_ok) return false;
  if (ms < 50) ms = 50;
  if (ms > 5000) ms = 5000;
  Job j = {Job::Record, owner, 0, ms, nullptr, 0};
  return xQueueSend(s_jobs, &j, 0) == pdTRUE;
}

// ---- Stream-Wiedergabe (Radio/Podcast) ----
bool streamAcquire(uint32_t rate, uint32_t waitMs) {
  if (!s_ok || s_preempt) return false;
  if (!ownsStream()) {  // gehört (noch) jemand anderem: warten, bis er freigibt
    if (xSemaphoreTake(s_dev, pdMS_TO_TICKS(waitMs)) != pdTRUE) return false;
    s_streamOwner = xTaskGetCurrentTaskHandle();
    s_streaming = true;
  }
  if (rate != s_rate) {
    if (s_fifo) drain(1000);  // erst ausspielen, dann umschalten
    Io io;
    if (s_fifo) xStreamBufferReset(s_fifo);  // Reste (falls das Ausspielen zu lange dauerte) verwerfen
    s_i2s.end();
    s_hooked = nullptr;
    if (!s_i2s.begin(I2S_MODE_STD, rate, I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_MONO)) {
      s_i2s.begin(I2S_MODE_STD, AUDIO_RATE, I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_MONO);
      s_rate = AUDIO_RATE;
      s_streaming = false;
      s_streamOwner = nullptr;
      xSemaphoreGive(s_dev);
      return false;
    }
    s_rate = rate;
  }
  if (!s_hooked) {  // Messung der Aussetzer (Kanal ist nach jedem begin() neu)
    if (s_fifo) drain(1000);
    Io io;
    hookOvf();
    s_hooked = s_i2s.txChan();
    s_ovf = 0;
  }
  amp(true);
  return true;
}

void streamWrite(const int16_t* pcm, size_t samples) {
  if (!ownsStream()) return;
  if (!s_fifo) {
    writeAll(pcm, samples);
    return;
  }
  // blockiert, solange der Puffer voll ist – so bestimmt die Wiedergabe das Tempo
  const uint8_t* p = (const uint8_t*)pcm;
  size_t left = samples * 2;
  while (left) {
    size_t n = xStreamBufferSend(s_fifo, p, left > 4096 ? 4096 : left, pdMS_TO_TICKS(1000));
    if (!n) break;
    p += n;
    left -= n;
  }
}

void streamStats(uint32_t& ovf, uint32_t& minFillMs, bool reset) {
  ovf = s_ovf;
  uint32_t mf = s_minFill;
  minFillMs = mf >= PCM_FIFO ? 0 : (uint32_t)((uint64_t)mf * 500 / s_rate);  // Bytes -> ms (2 Byte/Abtastwert)
  if (reset) {
    s_ovf = 0;
    s_minFill = PCM_FIFO;
  }
}

void streamRelease() {
  if (!ownsStream()) return;
  if (s_fifo) drain(1500);
  s_fifoPrimed = false;
  {
    static int16_t z[256] = {0};
    for (int i = 0; i < 8; i++) writeAll(z, 256);  // sanft ausklingen, kein Knacken
  }
  amp(false);
  {
    Io io;
    if (s_fifo) xStreamBufferReset(s_fifo);
    if (s_rate != AUDIO_RATE) {
      s_i2s.end();
      s_hooked = nullptr;
      s_i2s.begin(I2S_MODE_STD, AUDIO_RATE, I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_MONO);
      s_rate = AUDIO_RATE;
    }
  }
  s_streaming = false;
  s_streamOwner = nullptr;
  xSemaphoreGive(s_dev);
}

bool streamPreempted() { return s_preempt; }

void codecWrite(uint8_t reg, uint8_t val) { wr(reg, val); }
int codecRead(uint8_t reg) { return rd(reg); }

bool pollResult(Result& r) { return s_results && xQueueReceive(s_results, &r, 0) == pdTRUE; }

void setDetectNoAmp(bool v) { s_detectNoAmp = v; }

void detectSpeaker(uint32_t delayMs) {
  if (!s_ok) {
    s_speaker = 2;
    return;
  }
  s_speaker = 0;
  Job j = {Job::Detect, 0, 0, delayMs, nullptr, 0};
  xQueueSend(s_jobs, &j, 0);
}
uint8_t speakerState() { return s_speaker; }
float detectRatio() { return s_ratio; }
float detectLoud() { return s_loud; }
float detectQuiet() { return s_quiet; }

}  // namespace audio
