/*
 * TALKPUTER for M5Stack Cardputer ADV (also runs on the original Cardputer)
 * ----------------------------------------------------------------------
 * A pocket tape recorder with silly voice effects.
 * Hold to record your voice, then play it back through silly effects.
 *
 * CONTROLS
 *   Hold ENTER (or the G0 side button) ...... record (replaces last clip)
 *   SPACE ................................... play / stop
 *   1 2 3 4 5 6 7 8 9 0 ..................... pick an effect AND play it
 *   ,  /  (left / right arrows) ............. browse effects
 *   -  =  ................................... speed slider (Talkputer style!)
 *   ;  .  (up / down arrows) ................ volume
 *   L ....................................... loop on / off
 *   S ....................................... save the take to the SD card
 *   O ....................................... open a saved tape (.wav)
 *   E ....................................... Effect Maker: mix your own voice
 *
 * Libraries: M5Cardputer >= 1.1.0, M5Unified >= 0.2.8, M5GFX >= 0.2.10
 * Board (Arduino IDE): M5Stack > M5Cardputer
 */

#include <M5Cardputer.h>
#include <SPI.h>
#include <SD.h>
#include "talkputer_types.h"
#include <esp_attr.h>
#include <esp_system.h>

// ----------------------------------------------------------------------------
// Boot diagnostics: remember how far startup got, so if the Cardputer crashes
// and reboots, the next start can say where it stopped and skip that step.
// RTC_NOINIT memory survives a crash/reset (not a power-off).
// ----------------------------------------------------------------------------
enum BootStage : uint32_t { ST_NONE = 0, ST_BEGIN, ST_SD, ST_EFFECTS, ST_SPEAKER, ST_LED, ST_TAPE, ST_ANIM, ST_RUN };
static const char* STAGE_NAME[] = {"", "startup", "SD card", "loading effects", "speaker",
                                   "LED", "tape memory", "boot animation", "running"};
RTC_NOINIT_ATTR static uint32_t rtcMagic;
RTC_NOINIT_ATTR static uint32_t rtcStage;
static constexpr uint32_t RTC_MAGIC = 0x7A1C0DE5;
static uint32_t crashedAt = ST_NONE;     // stage the previous boot died in (0 = it didn't)
static void bootStage(uint32_t st) { rtcStage = st; rtcMagic = RTC_MAGIC; }
#include <math.h>
#include <algorithm>

// ----------------------------------------------------------------------------
// Audio settings
// ----------------------------------------------------------------------------
static constexpr uint32_t SR          = 16000;   // sample rate (Hz)
static constexpr size_t   REC_CHUNK   = 1024;    // samples per mic DMA chunk (64 ms)
static constexpr size_t   OUT_CHUNK   = 1024;    // samples per speaker chunk
static constexpr float    MAX_SECONDS = 30.0f;   // hard cap on clip length
static constexpr size_t   DL_LEN      = 4096;    // delay line (power of two, 256 ms)
static constexpr float    TWO_PI_F    = 6.2831853f;
static constexpr float    OUT_GAIN    = 3.5f;    // playback loudness boost (soft-limited, ~+7 dB on speech)
static constexpr uint8_t  BEEP_CH     = 7;       // UI beeps get their own, quieter channel
static constexpr uint8_t  BEEP_VOL    = 64;      // ~1/4 of full channel volume

// ----------------------------------------------------------------------------
// Effects
// ----------------------------------------------------------------------------
enum FxId { FX_NORMAL, FX_CHIPMUNK, FX_SLOWMO, FX_ROBOT, FX_ECHO, FX_REVERSE,
            FX_ALIEN, FX_WALKIE, FX_MONSTER, FX_STUTTER, FX_COUNT };

struct FxInfo {
  const char* name;
  const char* blurb;
  float rate;     // base playback rate
  float tailSec;  // how long the effect rings after the clip ends
};

static const FxInfo FX[FX_COUNT] = {
  {"NORMAL",   "just you, really",    1.00f, 0.00f},
  {"CHIPMUNK", "squeaky & speedy",    1.60f, 0.00f},
  {"SLOW-MO",  "slow and deep",       0.62f, 0.00f},
  {"ROBOT",    "beep boop human",     1.00f, 0.10f},
  {"ECHO",     "hello-ello-ello",     1.00f, 1.60f},
  {"REVERSE",  "sdrawkcab klat",      1.00f, 0.00f},
  {"ALIEN",    "wobbly warble",       1.00f, 0.00f},
  {"WALKIE",   "over and out. kssht", 1.00f, 0.22f},
  {"MONSTER",  "grrr, under the bed", 0.72f, 0.15f},
  {"STUTTER",  "D-d-d-dj scratch",    1.00f, 0.00f},
};

// ----------------------------------------------------------------------------
// Colors (RGB565)
// ----------------------------------------------------------------------------
static constexpr uint16_t rgb(uint8_t r, uint8_t g, uint8_t b) {
  return ((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3);
}
static constexpr uint16_t C_BODY    = rgb(178, 184, 192);  // brushed silver
static constexpr uint16_t C_BODY_HI = rgb(214, 218, 224);
static constexpr uint16_t C_BODY_LO = rgb(120, 126, 134);
static constexpr uint16_t C_BLACK   = rgb(18, 18, 22);
static constexpr uint16_t C_WINDOW  = rgb(40, 34, 30);     // smoky cassette window
static constexpr uint16_t C_TAPE    = rgb(92, 52, 28);     // brown tape
static constexpr uint16_t C_REEL    = rgb(236, 236, 228);
static constexpr uint16_t C_RED     = rgb(220, 30, 36);
static constexpr uint16_t C_GREEN   = rgb(60, 220, 90);
static constexpr uint16_t C_LCD_BG  = rgb(22, 34, 26);
static constexpr uint16_t C_LCD_FG  = rgb(150, 255, 120);
static constexpr uint16_t C_LCD_DIM = rgb(70, 130, 70);
static constexpr uint16_t C_AMBER   = rgb(255, 176, 40);

// ----------------------------------------------------------------------------
// State
// ----------------------------------------------------------------------------
enum Mode { MODE_IDLE, MODE_REC, MODE_PLAY };

static M5Canvas canvas(&M5Cardputer.Display);

static int16_t* recBuf = nullptr;
static size_t   recCap = 0;      // capacity in samples
static size_t   recLen = 0;      // samples recorded
static int16_t  outBuf[3][OUT_CHUNK];
static int      outIdx = 0;

static Mode  mode      = MODE_IDLE;
static bool  micOn     = false;
static int   curFx     = FX_NORMAL;
static float speedKnob = 1.0f;   // 0.5x .. 2.0x
static int   volume    = 200;    // 0..255
static bool  loopOn    = false;
static float recLevel  = 0.0f;

// ---- animation state ----
static float reelAngL = 0.0f, reelAngR = 0.0f;   // reel rotation (radians)
static float packL = 19.0f, packR = 9.0f;        // tape pack radius on each reel (px)
static float tapePhase = 0.0f;                   // moving tape stripes
static float playLevel = 0.0f;                   // output level (VU meter during playback)
static float vuShown   = 0.0f;
static uint32_t lastAnim = 0;
static int gOX = 0, gOY = 0;                     // whole-cassette offset (drop-in, monster shake)
// Speech bubble that explains what each button just did
static char     bubbleTitle[28] = "";
static char     bubbleSub[40]   = "";
static uint16_t bubbleColor     = 0;
static uint32_t bubbleShownAt   = 0;
static uint32_t bubbleUntil     = 0;   // 0xFFFFFFFF = stay up (while recording)

struct Player {
  bool     active;     // still generating samples
  bool     srcDone;    // clip exhausted, now in effect tail
  float    pos;        // read position in recBuf
  uint32_t t;          // output sample counter
  uint32_t pre;        // walkie squelch pre-roll samples
  uint32_t tail;       // tail samples remaining
  float    ph;         // LFO / ring-mod phase
  float    dl[DL_LEN]; // delay line
  uint32_t di;
  float    hpX, hpY, lp1, lp2;
  float    segStart, segPos;
  int      reps, repTarget;
  uint32_t rng;
  float    cb[256];    // custom robot comb
  uint32_t ci;
} P;

// ----------------------------------------------------------------------------
// Helpers
// ----------------------------------------------------------------------------
static inline float sampleAt(float p) {
  if (p < 0.0f) return 0.0f;
  size_t i = (size_t)p;
  if (i + 1 >= recLen) return 0.0f;
  float f = p - (float)i;
  return recBuf[i] + (recBuf[i + 1] - recBuf[i]) * f;
}

static inline float noise() {  // xorshift32 -> [-1, 1]
  P.rng ^= P.rng << 13; P.rng ^= P.rng >> 17; P.rng ^= P.rng << 5;
  return (int32_t)P.rng * (1.0f / 2147483648.0f);
}

static inline float dlRead(uint32_t d) { return P.dl[(P.di - d) & (DL_LEN - 1)]; }
static inline void  dlWrite(float v)  { P.dl[P.di & (DL_LEN - 1)] = v; P.di++; }


// ----------------------------------------------------------------------------
// Custom effects (made in the Effect Maker, saved on the SD card)
// ----------------------------------------------------------------------------
static constexpr int MAX_CUSTOM = 8;
static constexpr int FX_PREVIEW = 99;            // the Effect Maker's live preview
static CustomFx customs[MAX_CUSTOM];
static int      nCustom = 0;
static CustomFx editFx = {"", 1.0f, 0, 0, 0, 0, 0, false};
static CustomFx defaultFx() { CustomFx c = {"", 1.0f, 0, 0, 0, 0, 0, false}; return c; }

static const CustomFx* customOf(int fx) {
  if (fx == FX_PREVIEW) return &editFx;
  if (fx >= FX_COUNT && fx < FX_COUNT + nCustom) return &customs[fx - FX_COUNT];
  return nullptr;
}
static int fxTotal() { return FX_COUNT + nCustom; }
static const char* fxName(int fx) { const CustomFx* c = customOf(fx); return c ? c->name : FX[fx].name; }
static const char* fxBlurb(int fx) { return customOf(fx) ? "your own effect" : FX[fx].blurb; }
static float fxRate(int fx) { const CustomFx* c = customOf(fx); return c ? c->rate : FX[fx].rate; }
static bool  fxReverse(int fx) { const CustomFx* c = customOf(fx); return c ? c->reverse : fx == FX_REVERSE; }
static float fxTail(int fx) {
  const CustomFx* c = customOf(fx);
  if (!c) return FX[fx].tailSec;
  if (c->echo > 0.05f) return 1.6f;
  return (c->robot > 0.05f || c->radio > 0.05f) ? 0.15f : 0.0f;
}
static void fxLabel(int fx, char* out) {
  if (fx == FX_PREVIEW) strcpy(out, "*");
  else if (fx >= FX_COUNT) sprintf(out, "C%d", fx - FX_COUNT + 1);
  else sprintf(out, "%d", (fx + 1) % 10);
}

// Which tape animations an effect gets
static FxLook fxLook(int fx) {
  FxLook L = {};
  const CustomFx* c = customOf(fx);
  if (c) {
    L.gear = c->robot > 0.3f;  L.rings = c->echo > 0.3f;  L.wobble = c->wobble > 0.15f;
    L.fizz = c->radio > 0.35f; L.shake = c->grit > 0.6f;  L.zip = c->rate > 1.3f;
  } else {
    L.gear = fx == FX_ROBOT;   L.rings = fx == FX_ECHO;   L.wobble = fx == FX_ALIEN;
    L.fizz = fx == FX_WALKIE;  L.shake = fx == FX_MONSTER; L.zip = fx == FX_CHIPMUNK;
    L.stutter = fx == FX_STUTTER;
  }
  return L;
}

// The custom effect chain: robot -> radio -> grit -> echo, each mixed in by its amount
static float customChain(float x, const CustomFx& c) {
  float y = x;
  if (c.robot > 0.01f) {
    P.ph += 52.0f / SR; if (P.ph >= 1.0f) P.ph -= 1.0f;
    float ring = y * sinf(TWO_PI_F * P.ph) * 1.3f;
    y += (ring - y) * c.robot;
    float w = y + 0.6f * c.robot * P.cb[(P.ci - 97) & 255];   // metallic comb
    P.cb[P.ci & 255] = w; P.ci++;
    y = w * (1.0f - 0.25f * c.robot);
  }
  if (c.radio > 0.01f) {
    float hp = 0.83f * (P.hpY + y - P.hpX);
    P.hpX = y; P.hpY = hp;
    P.lp1 += 0.6f * (hp - P.lp1);
    P.lp2 += 0.6f * (P.lp1 - P.lp2);
    float r = tanhf(P.lp2 * (3.5f / 32768.0f)) * 20000.0f + noise() * 650.0f;
    y += (r - y) * c.radio;
  }
  if (c.grit > 0.01f) {
    float g = tanhf(y / 8000.0f) * 15000.0f;
    y += (g - y) * c.grit;
  }
  if (c.echo > 0.01f) {
    float w = y + 0.6f * c.echo * dlRead(3500);              // ~220 ms
    dlWrite(w);
    y = w * (1.0f - 0.22f * c.echo);
  }
  return y;
}

static void bubble(const char* title, const char* sub = "", uint16_t color = C_BLACK,
                   uint32_t ms = 1400) {
  strlcpy(bubbleTitle, title, sizeof(bubbleTitle));
  strlcpy(bubbleSub, sub, sizeof(bubbleSub));
  bubbleColor   = color;
  bubbleShownAt = millis();
  bubbleUntil   = (ms == 0xFFFFFFFF) ? ms : millis() + ms;
}


// Stamp-S3A RGB LED (WS2812 on G21). Its power comes from the display backlight
// line, which the screen dims by switching it on and off very fast. Each time the
// power drops the LED forgets its colour, so at normal brightness it only flashes.
// While recording: backlight at 100% (steady power) and red is re-sent regularly.
static constexpr int     LED_PIN = 21;
static constexpr uint8_t SCREEN_BRIGHTNESS = 110;   // normal screen brightness
static constexpr uint8_t REC_RED = 255;             // bright red while recording
static bool ledEnabled = true;
static bool ledOn = false;

static void ledWrite(uint8_t r) {
#if defined(ESP_ARDUINO_VERSION_MAJOR) && ESP_ARDUINO_VERSION_MAJOR >= 3
  rgbLedWrite(LED_PIN, r, 0, 0);
#else
  neopixelWrite(LED_PIN, r, 0, 0);
#endif
}

static void recLed(bool on) {
  if (!ledEnabled) return;
  ledOn = on;
  M5Cardputer.Display.setBrightness(on ? 255 : SCREEN_BRIGHTNESS);
  ledWrite(on ? REC_RED : 0);
}

// Re-send the colour so the LED stays lit even if its power blips
static void ledRefresh() {
  static uint32_t last = 0;
  if (!ledEnabled || !ledOn || millis() - last < 100) return;
  last = millis();
  ledWrite(REC_RED);
}

// UI beeps play on their own channel at a lower level than the voice
static void beep(float freq, uint32_t ms) {
  M5Cardputer.Speaker.setChannelVolume(BEEP_CH, BEEP_VOL);
  M5Cardputer.Speaker.tone(freq, ms, BEEP_CH, true);
}

static void audioToMic() {
  if (micOn) return;
  M5Cardputer.Speaker.stop();
  M5Cardputer.Speaker.end();
  M5Cardputer.Mic.begin();
  micOn = true;
}

static void audioToSpeaker() {
  if (!micOn) return;
  while (M5Cardputer.Mic.isRecording()) delay(1);
  M5Cardputer.Mic.end();
  M5Cardputer.Speaker.begin();
  M5Cardputer.Speaker.setVolume(volume);
  M5Cardputer.Speaker.setChannelVolume(0, 255);
  micOn = false;
}

// ----------------------------------------------------------------------------
// Playback engine (streams effect-processed audio in small chunks)
// ----------------------------------------------------------------------------
static uint32_t playbackSeed = 0;  // Shift+S reuses the last pass for stutter and hiss
static void resetPlayer(bool exporting) {
  memset(&P, 0, sizeof(P));
  P.active = true;
  if (!exporting || !playbackSeed) playbackSeed = esp_random() | 1;
  P.rng = playbackSeed;
  P.pos = fxReverse(curFx) ? (float)(recLen - 2) : 0.0f;
  P.pre = (curFx == FX_WALKIE) ? (uint32_t)(0.16f * SR) : 0;
  P.tail = (uint32_t)(fxTail(curFx) * SR);
  P.repTarget = 2;
}

static void startPlayback(int fx) {
  curFx = fx;
  if (recLen < SR / 10) { bubble("NO TAPE YET!", "hold ENTER to record", C_RED); return; }
  audioToSpeaker();
  M5Cardputer.Speaker.stop(0);
  resetPlayer(false);
  mode = MODE_PLAY;
}

static void stopPlayback() {
  P.active = false;
  M5Cardputer.Speaker.stop(0);
  if (mode == MODE_PLAY) mode = MODE_IDLE;
}

// Produces one output sample. Returns false when the sound is finished.
static bool genSample(float& out) {
  // Walkie-talkie: "kssht" squelch before the voice
  if (P.pre) {
    P.pre--;
    float env = (float)P.pre / (0.16f * SR);
    out = noise() * 9000.0f * (0.4f + 0.6f * env);
    P.t++;
    return true;
  }

  float x = 0.0f;
  if (!P.srcDone) {
    float r = fxRate(curFx) * speedKnob;
    const CustomFx* C = customOf(curFx);
    if (C) {
      if (C->wobble > 0.01f) r *= 1.0f + 0.35f * C->wobble * sinf(TWO_PI_F * 5.5f * (float)P.t / SR);
      x = sampleAt(P.pos);
      if (C->reverse) { P.pos -= r; if (P.pos <= 0.0f) P.srcDone = true; }
      else            { P.pos += r; if (P.pos >= recLen - 1) P.srcDone = true; }
    } else switch (curFx) {
      case FX_ALIEN:
        r *= 1.0f + 0.33f * sinf(TWO_PI_F * 5.5f * (float)P.t / SR);
        x = sampleAt(P.pos);
        P.pos += r;
        if (P.pos >= recLen - 1) P.srcDone = true;
        break;

      case FX_REVERSE:
        x = sampleAt(P.pos);
        P.pos -= r;
        if (P.pos <= 0.0f) P.srcDone = true;
        break;

      case FX_STUTTER: {
        const float SEG = 0.085f * SR;  // ~85 ms grains
        x = sampleAt(P.segStart + P.segPos);
        // tiny fade at grain edges to avoid clicks
        float edge = fminf(P.segPos, SEG - P.segPos) / 80.0f;
        if (edge < 1.0f) x *= fmaxf(edge, 0.0f);
        P.segPos += r;
        if (P.segPos >= SEG) {
          P.segPos = 0.0f;
          if (++P.reps >= P.repTarget) {
            P.reps = 0;
            P.segStart += SEG;
            uint32_t n = (P.rng >> 8) % 10;   // mostly 1 play, sometimes 3-4
            P.repTarget = (n < 5) ? 1 : (n < 8) ? 3 : 4;
            noise();
          }
        }
        if (P.segStart >= recLen) P.srcDone = true;
        break;
      }

      default:
        x = sampleAt(P.pos);
        P.pos += r;
        if (P.pos >= recLen - 1) P.srcDone = true;
        break;
    }
  } else {
    if (P.tail == 0) return false;
    P.tail--;
  }

  float y = x;
  if (const CustomFx* C = customOf(curFx)) y = customChain(x, *C);
  else switch (curFx) {
    case FX_ROBOT: {
      // Ring modulator (classic sci-fi robot) + short metallic comb filter
      P.ph += 52.0f / SR; if (P.ph >= 1.0f) P.ph -= 1.0f;
      float ring = x * sinf(TWO_PI_F * P.ph) * 0.9f;
      float w = ring + 0.62f * dlRead(97);   // ~6 ms
      dlWrite(w);
      y = w * 0.9f;
      break;
    }
    case FX_ECHO: {
      float d = dlRead(3500);                 // ~220 ms
      float w = x + 0.52f * d;
      dlWrite(w);
      y = w * 0.78f;
      break;
    }
    case FX_WALKIE: {
      // Band-limit to ~500..2400 Hz, overdrive, hiss, squelch at the end
      float hp = 0.83f * (P.hpY + x - P.hpX);
      P.hpX = x; P.hpY = hp;
      P.lp1 += 0.6f * (hp - P.lp1);
      P.lp2 += 0.6f * (P.lp1 - P.lp2);
      y = tanhf(P.lp2 * (3.5f / 32768.0f)) * 20000.0f + noise() * 650.0f;
      if (P.srcDone) y = noise() * 8000.0f;   // closing "kssht"
      break;
    }
    case FX_MONSTER: {
      float drive = tanhf(x / 8000.0f) * 15000.0f;
      float w = drive + 0.38f * dlRead(330);  // cavernous ~20 ms comb
      dlWrite(w);
      y = w;
      break;
    }
    default:
      break;
  }

  out = y;
  P.t++;
  return true;
}

// Keep the speaker queue fed. Called every loop iteration while playing.
static void pumpPlayback() {
  while (P.active && M5Cardputer.Speaker.isPlaying(0) < 2) {
    int16_t* buf = outBuf[outIdx];
    size_t n = 0;
    while (n < OUT_CHUNK) {
      float s;
      if (!genSample(s)) {
        if (loopOn) { resetPlayer(false); continue; }
        P.active = false;
        break;
      }
      // Loudness: boost the voice and round off the peaks smoothly (no harsh clipping).
      // Speech has a low average level compared with its peaks, so without this it
      // sounds far quieter than a beep at the same volume setting.
      s = 32000.0f * tanhf(s * (OUT_GAIN / 32767.0f));
      buf[n++] = (int16_t)s;
    }
    if (n) {
      int pk = 0;
      for (size_t i = 0; i < n; i += 8) { int a = abs(buf[i]); if (a > pk) pk = a; }
      playLevel = pk / 26000.0f;
      M5Cardputer.Speaker.playRaw(buf, n, SR, false, 1, 0, false);
      outIdx = (outIdx + 1) % 3;
    }
  }
  if (!P.active && !M5Cardputer.Speaker.isPlaying(0)) mode = MODE_IDLE;
}

static float playProgress() {
  if (recLen == 0) return 0.0f;
  float p;
  if (fxReverse(curFx))         p = 1.0f - P.pos / recLen;
  else if (curFx == FX_STUTTER) p = P.segStart / recLen;
  else                          p = P.pos / recLen;
  if (P.srcDone) p = 1.0f;
  return fminf(fmaxf(p, 0.0f), 1.0f);
}

// ----------------------------------------------------------------------------
// Clean up a fresh recording: remove DC/rumble, trim clicks, normalize
// ----------------------------------------------------------------------------
static void processRecording() {
  if (recLen < SR / 5) { recLen = 0; return; }

  // trim the button click at the start and end
  size_t trimHead = SR * 6 / 100;   // 60 ms
  size_t trimTail = SR * 4 / 100;   // 40 ms
  memmove(recBuf, recBuf + trimHead, (recLen - trimHead) * sizeof(int16_t));
  recLen -= trimHead + trimTail;

  // remove DC offset
  int64_t sum = 0;
  for (size_t i = 0; i < recLen; i++) sum += recBuf[i];
  float mean = (float)sum / recLen;

  // gentle 80 Hz high-pass + find peak
  float a = 0.969f, px = 0.0f, py = 0.0f, peak = 1.0f;
  for (size_t i = 0; i < recLen; i++) {
    float x = recBuf[i] - mean;
    float y = a * (py + x - px);
    px = x; py = y;
    recBuf[i] = (int16_t)fminf(fmaxf(y, -32768.0f), 32767.0f);
    if (fabsf(y) > peak) peak = fabsf(y);
  }

  // normalize (cap the gain so silence doesn't turn into roaring hiss)
  float gain = fminf(26000.0f / peak, 12.0f);
  for (size_t i = 0; i < recLen; i++) {
    float v = recBuf[i] * gain;
    recBuf[i] = (int16_t)fminf(fmaxf(v, -32768.0f), 32767.0f);
  }

  // 10 ms fade in/out
  size_t f = SR / 100;
  for (size_t i = 0; i < f && i < recLen; i++) {
    recBuf[i] = recBuf[i] * (int32_t)i / (int32_t)f;
    recBuf[recLen - 1 - i] = recBuf[recLen - 1 - i] * (int32_t)i / (int32_t)f;
  }
}

// ----------------------------------------------------------------------------
// Drawing
// ----------------------------------------------------------------------------
static bool booting = false;

// ---- cassette look ----
static constexpr uint16_t C_SHELL    = rgb(46, 48, 56);     // cassette shell
static constexpr uint16_t C_SHELL_HI = rgb(78, 82, 94);
static constexpr uint16_t C_SHELL_LO = rgb(28, 29, 34);
static constexpr uint16_t C_LABEL    = rgb(244, 236, 214);  // cream label
static constexpr uint16_t C_INK      = rgb(30, 30, 36);
static constexpr uint16_t C_TAPE_HI  = rgb(140, 86, 50);
static constexpr uint16_t C_SEG_OFF  = rgb(200, 192, 172);

// label stripe colour for each effect
static const uint16_t FX_COL[FX_COUNT] = {
  rgb(240, 140, 40),   // NORMAL   orange
  rgb(246, 204, 40),   // CHIPMUNK yellow
  rgb(60, 120, 220),   // SLOW-MO  blue
  rgb(40, 170, 170),   // ROBOT    teal
  rgb(150, 80, 200),   // ECHO     purple
  rgb(230, 80, 150),   // REVERSE  pink
  rgb(80, 200, 80),    // ALIEN    green
  rgb(160, 150, 60),   // WALKIE   olive
  rgb(150, 30, 40),    // MONSTER  dark red
  rgb(40, 180, 230),   // STUTTER  cyan
};
static const uint16_t CUSTOM_COL[8] = {
  rgb(255, 110, 90), rgb(120, 200, 255), rgb(200, 120, 255), rgb(255, 200, 90),
  rgb(90, 220, 170), rgb(255, 140, 200), rgb(170, 210, 80), rgb(150, 160, 255),
};
static uint16_t fxColor(int fx) {
  if (fx == FX_PREVIEW) return CUSTOM_COL[0];
  return fx >= FX_COUNT ? CUSTOM_COL[(fx - FX_COUNT) % 8] : FX_COL[fx];
}

static void fmtTime(char* out, float sec) {
  int ds = (int)(sec * 10.0f + 0.5f);
  sprintf(out, "%d:%02d.%d", ds / 600, (ds / 10) % 60, ds % 10);
}

// How much tape is on the right-hand reel (0 = all on the left)
static float tapeFraction() {
  if (mode == MODE_REC) return recCap ? (float)recLen / recCap : 0.0f;
  if (mode == MODE_PLAY) {
    float p = playProgress();
    return fxReverse(curFx) ? 1.0f - p : p;
  }
  return 0.0f;
}

// Advance reels, tape and meters. Reels turn faster when their pack is small,
// just like a real cassette.
static void animate() {
  uint32_t now = millis();
  float dt = lastAnim ? (now - lastAnim) / 1000.0f : 0.0f;
  if (dt > 0.2f) dt = 0.2f;
  lastAnim = now;

  const float RMIN = 9.0f, RMAX = 19.5f;
  float p = tapeFraction();
  float tL = sqrtf(RMIN * RMIN + (1.0f - p) * (RMAX * RMAX - RMIN * RMIN));
  float tR = sqrtf(RMIN * RMIN + p * (RMAX * RMAX - RMIN * RMIN));
  packL += (tL - packL) * fminf(1.0f, dt * 6.0f);   // ease (looks nice when it rewinds)
  packR += (tR - packR) * fminf(1.0f, dt * 6.0f);

  float v = 0.0f;                                    // tape speed, px per second
  if (mode == MODE_REC) v = 48.0f;
  else if (mode == MODE_PLAY) {
    FxLook L = fxLook(curFx);
    v = 48.0f * fxRate(curFx) * speedKnob;
    if (fxReverse(curFx)) v = -v;
    if (L.wobble)  v *= 1.0f + 0.5f * sinf(now * 0.0345f);
    if (L.stutter) v = ((now / 80) % 3 == 0) ? -v * 0.8f : v * 1.3f;
  } else if (fabsf(packL - tL) > 0.3f) {
    v = -220.0f;                                     // quick rewind after a take
  }
  tapePhase += v * dt;
  reelAngL  += v * dt / packL;
  reelAngR  += v * dt / packR;

  float lvl = (mode == MODE_REC) ? recLevel : (mode == MODE_PLAY) ? playLevel : 0.0f;
  vuShown = fmaxf(fminf(lvl, 1.0f), vuShown - dt * 1.8f);
  if (vuShown < 0) vuShown = 0;

  // monster shakes the whole cassette
  if (mode == MODE_PLAY && fxLook(curFx).shake && playLevel > 0.15f) {
    gOX = (int)(noise() * 2.5f);
    gOY = (int)(noise() * 2.0f);
  } else if (!booting) {
    gOX = 0; gOY = 0;
  }
}

// One reel hub: white ring with teeth that turn
static void drawHub(int cx, int cy, float ang, bool gear) {
  if (gear) {  // robot: a chunky square gear
    for (int k = 0; k < 2; k++) {
      float a = ang + k * 0.785f;
      int x[4], y[4];
      for (int i = 0; i < 4; i++) {
        x[i] = cx + cosf(a + i * 1.5708f) * 8.5f;
        y[i] = cy + sinf(a + i * 1.5708f) * 8.5f;
      }
      canvas.fillTriangle(x[0], y[0], x[1], y[1], x[2], y[2], C_REEL);
      canvas.fillTriangle(x[0], y[0], x[2], y[2], x[3], y[3], C_REEL);
    }
    canvas.fillCircle(cx, cy, 4, C_SHELL);
    return;
  }
  canvas.fillCircle(cx, cy, 8, C_REEL);
  canvas.fillCircle(cx, cy, 5, C_SHELL);
  for (int k = 0; k < 6; k++) {                     // teeth
    float a = ang + k * (TWO_PI_F / 6.0f);
    int x1 = cx + cosf(a) * 2.5f, y1 = cy + sinf(a) * 2.5f;
    int x2 = cx + cosf(a) * 5.5f, y2 = cy + sinf(a) * 5.5f;
    canvas.drawLine(x1, y1, x2, y2, C_REEL);
  }
}

// Speech bubble, only for the messages that matter (saves, loads, errors). Drawn on top of every screen.
static void drawBubble(uint32_t now) {
  if (bubbleUntil && (bubbleUntil == 0xFFFFFFFF || now < bubbleUntil)) {
    const bool hasSub = bubbleSub[0] != 0;
    const int bw = 184, bh = hasSub ? 46 : 32;
    const int bx = (240 - bw) / 2;
    int by = 26 + ((now - bubbleShownAt < 90) ? 4 : 0);
    canvas.fillRoundRect(bx + 3, by + 3, bw, bh, 12, C_SHELL_LO);
    canvas.fillTriangle(bx + 34, by + bh - 2, bx + 54, by + bh - 2, bx + 24, by + bh + 13, C_BLACK);
    canvas.fillRoundRect(bx, by, bw, bh, 12, C_BLACK);
    canvas.fillRoundRect(bx + 2, by + 2, bw - 4, bh - 4, 10, TFT_WHITE);
    canvas.fillTriangle(bx + 37, by + bh - 3, bx + 51, by + bh - 3, bx + 28, by + bh + 8, TFT_WHITE);
    canvas.setTextDatum(middle_center);
    canvas.setFont(&fonts::FreeSansBold9pt7b);
    canvas.setTextColor(bubbleColor);
    int ty = by + (hasSub ? 16 : bh / 2);
    if (mode == MODE_REC) {
      int w = canvas.textWidth(bubbleTitle);
      if ((now / 300) % 2) canvas.fillCircle(120 - w / 2 - 10, ty, 4, C_RED);
    }
    canvas.drawString(bubbleTitle, 120, ty);
    if (hasSub) {
      canvas.setFont(&fonts::Font0);
      canvas.setTextColor(rgb(80, 84, 92));
      canvas.drawString(bubbleSub, 120, by + 34);
    }
    canvas.setFont(&fonts::Font0);
  }

}

static void drawUI() {
  animate();
  const uint32_t now = millis();
  const int ox = gOX, oy = gOY;
  const bool playing = (mode == MODE_PLAY);
  const int fx = curFx;
  const FxLook L = fxLook(fx);
  char line[40];

  // ---- deck background ----
  canvas.fillScreen(C_BODY);
  for (int y = 0; y < 135; y += 4) canvas.drawFastHLine(0, y, 240, C_BODY_HI);

  // ---- cassette shell ----
  canvas.fillRoundRect(ox + 7, oy + 5, 228, 112, 9, C_SHELL_LO);          // shadow
  canvas.fillRoundRect(ox + 5, oy + 3, 228, 112, 9, C_SHELL);
  canvas.drawFastHLine(ox + 14, oy + 4, 210, C_SHELL_HI);
  for (int i = 0; i < 4; i++) {                                             // screws
    int sx = ox + ((i & 1) ? 224 : 14), sy = oy + ((i & 2) ? 106 : 11);
    canvas.fillCircle(sx, sy, 3, C_SHELL_HI);
    canvas.drawLine(sx - 2, sy, sx + 2, sy, C_SHELL_LO);
  }

  // ---- label ----
  canvas.fillRoundRect(ox + 20, oy + 8, 198, 71, 5, C_LABEL);
  canvas.setTextDatum(top_left);
  canvas.setFont(&fonts::FreeSansBoldOblique9pt7b);
  canvas.setTextColor(C_INK);
  canvas.drawString("TALKPUTER", ox + 26, oy + 10);

  // tape counter + status LED
  canvas.fillRoundRect(ox + 166, oy + 11, 47, 14, 3, C_INK);
  float t = (mode == MODE_REC) ? (float)recLen / SR
          : playing ? playProgress() * recLen / SR
          : (float)recLen / SR;
  if (recLen == 0 && mode != MODE_REC) strcpy(line, "-:--.-"); else fmtTime(line, t);
  canvas.setFont(&fonts::Font0);
  canvas.setTextColor(C_AMBER);
  canvas.setTextDatum(middle_center);
  canvas.drawString(line, ox + 190, oy + 18);
  uint16_t led = C_SEG_OFF;
  if (mode == MODE_REC) led = ((now / 250) % 2) ? C_RED : rgb(110, 30, 30);
  else if (playing)     led = C_GREEN;
  canvas.fillCircle(ox + 158, oy + 18, 4, led);
  canvas.drawCircle(ox + 158, oy + 18, 4, C_INK);

  // effect stripe with the effect's name in a little pill
  canvas.fillRect(ox + 20, oy + 29, 198, 8, fxColor(fx));
  canvas.drawFastHLine(ox + 20, oy + 38, 198, fxColor(fx));
  { char lab[12]; fxLabel(fx, lab); snprintf(line, sizeof(line), "%s %s", lab, fxName(fx)); }
  if (mode == MODE_REC) strcpy(line, "REC");
  int tw = canvas.textWidth(line);
  canvas.fillRoundRect(ox + 119 - tw / 2 - 5, oy + 28, tw + 10, 10, 4, C_LABEL);
  canvas.setTextColor(mode == MODE_REC ? C_RED : C_INK);
  canvas.drawString(line, ox + 119, oy + 33);
  if (playing && fxReverse(fx)) {                                        // << arrows
    for (int k = 0; k < 2; k++) {
      int ax = ox + 28 + k * 7 - (int)((now / 60) % 7);
      canvas.fillTriangle(ax, oy + 33, ax + 6, oy + 29, ax + 6, oy + 36, C_LABEL);
    }
  }

  // ---- tape window ----
  const int wx = ox + 56, wy = oy + 41, ww = 126, wh = 34;
  const int cyL = oy + 58, cxL = ox + 87, cxR = ox + 151;
  int dyL = 0, dyR = 0;
  if (playing && L.wobble) {                                          // wobbly reels
    dyL = (int)(2.5f * sinf(now * 0.012f));
    dyR = (int)(2.5f * sinf(now * 0.012f + 1.6f));
  }
  canvas.fillRoundRect(wx - 2, wy - 2, ww + 4, wh + 4, 5, C_INK);
  canvas.setClipRect(wx, wy, ww, wh);
  canvas.fillRect(wx, wy, ww, wh, C_WINDOW);
  // echo: rings ripple out of the reels
  if (playing && L.rings) {
    for (int k = 0; k < 2; k++) {
      int r = (int)packL + 3 + (int)((now / 40 + k * 9) % 18);
      canvas.drawCircle(cxL, cyL + dyL, r, C_TAPE_HI);
      r = (int)packR + 3 + (int)((now / 40 + k * 9) % 18);
      canvas.drawCircle(cxR, cyL + dyR, r, C_TAPE_HI);
    }
  }
  // tape packs
  canvas.fillCircle(cxL, cyL + dyL, (int)packL, C_TAPE);
  canvas.fillCircle(cxR, cyL + dyR, (int)packR, C_TAPE);
  canvas.drawCircle(cxL, cyL + dyL, (int)packL - 3, C_TAPE_HI);
  canvas.drawCircle(cxR, cyL + dyR, (int)packR - 3, C_TAPE_HI);
  // hubs
  bool gear = playing && L.gear;
  drawHub(cxL, cyL + dyL, reelAngL, gear);
  drawHub(cxR, cyL + dyR, reelAngR, gear);
  // walkie-talkie static
  if (playing && L.fizz) {
    for (int i = 0; i < 70; i++) {
      int px = wx + (int)((noise() * 0.5f + 0.5f) * ww);
      int py = wy + (int)((noise() * 0.5f + 0.5f) * wh);
      canvas.drawPixel(px, py, C_REEL);
    }
  }
  // chipmunk: speed lines zipping across the window
  if (playing && L.zip) {
    for (int k = 0; k < 4; k++) {
      int lx = wx + ww - (int)((now / 3 + k * 37) % (ww + 30));
      canvas.drawFastHLine(lx, wy + 6 + k * 7, 14, C_REEL);
    }
  }
  canvas.clearClipRect();
  // window glass shine
  canvas.drawLine(wx + 8, wy + wh - 2, wx + 22, wy + 2, rgb(90, 84, 80));
  canvas.drawLine(wx + 13, wy + wh - 2, wx + 27, wy + 2, rgb(70, 64, 60));

  // ---- VU meter (left of the window) ----
  int segs = (int)(vuShown * 8.0f + 0.5f);
  for (int i = 0; i < 8; i++) {
    uint16_t on = (i < 5) ? rgb(40, 170, 60) : (i < 7) ? C_AMBER : C_RED;
    canvas.fillRect(ox + 28, oy + 71 - i * 4, 18, 3, i < segs ? on : C_SEG_OFF);
  }

  // ---- speed dial (right of the window) ----
  const int dx = ox + 200, dy = oy + 54;
  canvas.fillCircle(dx, dy, 11, C_INK);
  canvas.fillCircle(dx, dy, 9, C_LABEL);
  float sp = (log2f(speedKnob) + 1.0f) / 2.0f;                             // 0..1
  float na = (-210.0f + sp * 240.0f) * 0.0174533f;
  canvas.drawLine(dx, dy, dx + cosf(na) * 8, dy + sinf(na) * 8, C_RED);
  canvas.fillCircle(dx, dy, 2, C_INK);
  snprintf(line, sizeof(line), "%.1fx", speedKnob);
  canvas.setTextColor(C_INK);
  canvas.drawString(line, dx, oy + 72);

  // ---- bottom of the cassette: tape path, capstan holes ----
  canvas.fillTriangle(ox + 48, oy + 85, ox + 190, oy + 85, ox + 202, oy + 114, C_SHELL_HI);
  canvas.fillTriangle(ox + 48, oy + 85, ox + 202, oy + 114, ox + 36, oy + 114, C_SHELL_HI);
  canvas.fillCircle(ox + 82, oy + 99, 5, C_SHELL_LO);
  canvas.fillCircle(ox + 156, oy + 99, 5, C_SHELL_LO);
  canvas.fillRect(ox + 110, oy + 93, 18, 10, C_SHELL_LO);
  canvas.fillRect(ox + 40, oy + 110, 158, 3, C_TAPE);
  int ph = ((int)tapePhase % 10 + 10) % 10;
  for (int x = ox + 40 - ph; x < ox + 198; x += 10) {
    int x0 = max(x, ox + 40), x1 = min(x + 4, ox + 198);
    if (x1 > x0) canvas.drawFastHLine(x0, oy + 111, x1 - x0, C_TAPE_HI);
  }

  // ---- footer: scrolling help + volume ----
  canvas.fillRect(0, 119, 240, 16, C_BLACK);
  static const char* HELP =
    "HOLD ENTER OR G0 TO RECORD  *  SPACE PLAYS  *  1-0 PICK A VOICE  *  , / BROWSE  *  S SAVE  *  SHIFT+S SAVE WITH EFFECT  *  O OPEN  *  E EFFECT MAKER  *  - = SPEED  *  ; . VOLUME  *  L LOOP  *  ";
  canvas.setTextDatum(middle_left);
  canvas.setTextColor(C_BODY_HI);
  int hw = canvas.textWidth(HELP);
  int hx = 4 - (int)((now / 28) % hw);
  canvas.setClipRect(0, 119, 186, 16);
  canvas.drawString(HELP, hx, 127);
  canvas.drawString(HELP, hx + hw, 127);
  canvas.clearClipRect();
  if (loopOn) {
    canvas.fillRoundRect(188, 121, 15, 11, 3, C_AMBER);
    canvas.setTextColor(C_BLACK);
    canvas.setTextDatum(middle_center);
    canvas.drawString("LP", 196, 127);
  }
  canvas.fillTriangle(206, 127, 210, 123, 210, 131, C_BODY_HI);             // speaker icon
  canvas.fillRect(204, 125, 3, 4, C_BODY_HI);
  for (int i = 0; i < 5; i++) {
    int h = 2 + i * 2;
    canvas.fillRect(214 + i * 5, 131 - h, 3, h, ((volume + 50) / 51 > i) ? C_BODY_HI : C_BODY_LO);
  }

  drawBubble(now);

  canvas.pushSprite(0, 0);
}

// Cassette drops into the deck at power-on
static void bootAnimation() {
  booting = true;
  for (int f = 0; f <= 14; f++) {
    float e = 1.0f - (1.0f - f / 14.0f) * (1.0f - f / 14.0f);   // ease-out
    gOY = (int)(-130 + 130 * e);
    drawUI();
    delay(18);
  }
  gOY = 4; drawUI(); delay(40);       // little bounce
  gOY = 0; booting = false; drawUI();
}


// ----------------------------------------------------------------------------
// Keyboard: edge-triggered key presses shared by every screen
// ----------------------------------------------------------------------------
static Keys pollKeys() {
  static std::vector<char> prev;
  static bool pe = false, pd = false, ps = false;
  auto& ks = M5Cardputer.Keyboard.keysState();
  Keys k = {};
  for (char c : ks.word) {
    if (std::find(prev.begin(), prev.end(), c) != prev.end()) continue;
    if (c == '`' || c == '~') k.esc = true;          // the esc key
    else if (c != ' ' && k.n < 8) k.ch[k.n++] = c;
  }
  // The del key reports "backspace" on its own and "del" with fn: accept both.
  bool delNow = ks.del || ks.backspace;
  if (ks.esc) k.esc = true;                          // fn + esc key
  k.enter = ks.enter && !pe;
  k.del   = delNow && !pd;
  k.space = ks.space && !ps;
  prev = ks.word; pe = ks.enter; pd = delNow; ps = ks.space;
  return k;
}

// ----------------------------------------------------------------------------
// SD card: tapes (.wav) and custom effects (.fx)
// ----------------------------------------------------------------------------
enum Screen { SCR_MAIN, SCR_FILES, SCR_EDIT, SCR_NAME };
static Screen screen = SCR_MAIN;
static bool   sdOK = false;
static bool   enterLock = false;                    // ignore a held Enter after leaving a screen
static const char* TAPE_DIR = "/Talkputer";
static const char* FX_DIR   = "/Talkputer/effects";

static void put16(uint8_t* p, uint16_t v) { p[0] = v; p[1] = v >> 8; }
static void put32(uint8_t* p, uint32_t v) { p[0] = v; p[1] = v >> 8; p[2] = v >> 16; p[3] = v >> 24; }
static uint32_t get32(const uint8_t* p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }
static uint16_t get16(const uint8_t* p) { return p[0] | p[1] << 8; }

static bool endsWithI(const char* s, const char* ext) {
  size_t a = strlen(s), b = strlen(ext);
  return a >= b && strcasecmp(s + a - b, ext) == 0;
}
static const char* baseName(const char* p) { const char* s = strrchr(p, '/'); return s ? s + 1 : p; }

static void sdInit() {
  SPI.begin(40, 39, 14, 12);                        // Cardputer microSD: SCK, MISO, MOSI, CS
  sdOK = SD.begin(12, SPI, 25000000);
  if (!sdOK) return;
  if (!SD.exists(TAPE_DIR)) SD.mkdir(TAPE_DIR);
  if (!SD.exists(FX_DIR))   SD.mkdir(FX_DIR);
}

// ---- save the current take as /Talkputer/TAKE_001.wav, TAKE_002.wav, ... ----
static void wavHeader(uint8_t* h, uint32_t bytes) {
  memcpy(h, "RIFF", 4); put32(h + 4, 36 + bytes); memcpy(h + 8, "WAVEfmt ", 8);
  put32(h + 16, 16); put16(h + 20, 1); put16(h + 22, 1); put32(h + 24, SR);
  put32(h + 28, SR * 2); put16(h + 32, 2); put16(h + 34, 16);
  memcpy(h + 36, "data", 4); put32(h + 40, bytes);
}

// Check the final length after closing (buffered writes can fail on flush).
static bool storedBytes(const char* path, size_t bytes) {
  File check = SD.open(path, FILE_READ);
  bool ok = check && check.size() == bytes;
  if (check) check.close();
  return ok;
}

// S saves the clean take (so any effect can be used on it later).
// Shift+S saves it with the current effect and speed baked in, exactly as it plays.
static void saveTake(bool withFx) {
  if (!sdOK)       { bubble("NO SD CARD", "insert one and restart", C_RED); return; }
  if (recLen == 0) { bubble("NOTHING TO SAVE", "record something first", C_RED); return; }
  stopPlayback();
  char tag[16] = "";
  if (withFx) {                                  // effect name, safe for a filename
    const char* nm = fxName(curFx);
    size_t j = 0;
    tag[j++] = '_';
    for (size_t i = 0; nm[i] && j < sizeof(tag) - 1; i++) {
      char c = nm[i];
      if (c >= 'a' && c <= 'z') c -= 32;
      tag[j++] = ((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9')) ? c : '-';
    }
    tag[j] = 0;
  }
  char path[48];
  int n = 1;
  for (; n < 1000; n++) {
    snprintf(path, sizeof(path), "%s/TAKE_%03d%s.wav", TAPE_DIR, n, tag);
    if (!SD.exists(path)) break;
  }
  if (n == 1000) { bubble("NO FREE NUMBER", "move some takes off SD", C_RED); return; }
  char tmp[56];
  snprintf(tmp, sizeof(tmp), "%s.part", path);
  if (SD.exists(tmp)) { bubble("SAVE FAILED", "check .part file on SD", C_RED); return; }
  File f = SD.open(tmp, FILE_WRITE);
  bool ok = (bool)f;
  size_t expected = 44 + recLen * 2;
  if (ok && !withFx) {
    uint8_t h[44];
    uint32_t bytes = recLen * 2;
    wavHeader(h, bytes);
    ok = f.write(h, 44) == 44;
    const uint8_t* p = (const uint8_t*)recBuf;
    for (uint32_t left = bytes; ok && left; ) {
      size_t chunk = left > 4096 ? 4096 : left;
      ok = f.write(p, chunk) == chunk;
      p += chunk; left -= chunk;
    }
  } else if (ok) {
    // Render through the same engine and limiter as playback, then fix up the sizes.
    uint8_t h[44];
    wavHeader(h, 0);
    ok = f.write(h, 44) == 44;
    static int16_t chunk[1024];
    uint32_t total = 0;
    const uint32_t maxSamples = SR * 60;         // safety cap: 1 minute
    resetPlayer(true);
    bool more = true;
    while (ok && more) {
      size_t m = 0;
      while (m < 1024) {
        float s;
        if (total + m >= maxSamples || !genSample(s)) { more = false; break; }
        chunk[m++] = (int16_t)(32000.0f * tanhf(s * (OUT_GAIN / 32767.0f)));
      }
      if (m) ok = f.write((const uint8_t*)chunk, m * 2) == m * 2;
      total += m;
    }
    P.active = false;
    if (ok) {
      expected = 44 + total * 2;
      wavHeader(h, total * 2);
      ok = f.seek(0) && f.write(h, 44) == 44;
    }
  }
  if (f) f.close();
  ok = ok && storedBytes(tmp, expected) && !SD.exists(path) && SD.rename(tmp, path);
  if (!ok) SD.remove(tmp);
  if (ok) bubble("SAVED!", baseName(path), rgb(20, 130, 50), 2000);
  else    bubble("SAVE FAILED", "is the card full?", C_RED);
}

// ---- load any 8/16-bit PCM .wav (mono or stereo, 4-48 kHz) onto the tape ----
static bool loadWav(const char* path, char* msg, size_t msgLen) {
  File f = SD.open(path, FILE_READ);
  if (!f) { snprintf(msg, msgLen, "can't open the file"); return false; }
  uint8_t h[16];
  if (f.read(h, 12) != 12 || memcmp(h, "RIFF", 4) || memcmp(h + 8, "WAVE", 4)) {
    f.close(); snprintf(msg, msgLen, "not a .wav file"); return false;
  }
  uint16_t fmt = 0, ch = 0, bits = 0; uint32_t rate = 0, dataLen = 0; bool haveData = false;
  while (f.available() >= 8) {
    uint8_t c[8];
    if (f.read(c, 8) != 8) break;
    uint32_t len = get32(c + 4);
    if (f.position() > f.size() || len > f.size() - f.position()) break;
    if (!memcmp(c, "fmt ", 4) && len >= 16) {
      if (f.read(h, 16) != 16) break;
      fmt = get16(h); ch = get16(h + 2); rate = get32(h + 4); bits = get16(h + 14);
      len -= 16;
    } else if (!memcmp(c, "data", 4)) {
      dataLen = len; haveData = true; break;
    }
    if (len && (len + (uint64_t)(len & 1) > f.size() - f.position() ||
                !f.seek(f.position() + len + (len & 1)))) break;
  }
  if (!haveData || fmt != 1 || (bits != 8 && bits != 16) || ch < 1 || ch > 2 || rate < 4000 || rate > 48000) {
    f.close(); snprintf(msg, msgLen, "needs 8/16-bit PCM wav"); return false;
  }
  const int frameBytes = ch * bits / 8;
  const uint64_t frames = dataLen / frameBytes;
  const uint64_t samples = (frames * SR + rate - 1) / rate;
  if (dataLen % frameBytes || samples <= SR / 10 || recCap <= SR / 10) {
    f.close(); snprintf(msg, msgLen, "short or incomplete tape"); return false;
  }
  stopPlayback();

  // stream frames from the file, mixing to mono
  static uint8_t ibuf[1024];
  size_t ilen = 0, ipos = 0;
  uint32_t left = dataLen;
  auto nextFrame = [&](float& v) -> bool {
    if (left < (uint32_t)frameBytes) return false;
    if (ipos + frameBytes > ilen) {
      size_t keep = ilen - ipos;
      memmove(ibuf, ibuf + ipos, keep);
      size_t want = sizeof(ibuf) - keep;
      if (want > left - keep) want = left - keep;
      size_t got = f.read(ibuf + keep, want);
      if (got != want) return false;
      ilen = keep + got;
      ipos = 0;
      if (ilen < (size_t)frameBytes) return false;
    }
    float s = 0;
    for (int k = 0; k < ch; k++) {
      if (bits == 16) s += (int16_t)get16(ibuf + ipos + k * 2);
      else            s += ((int)ibuf[ipos + k] - 128) * 256;
    }
    v = s / ch;
    ipos += frameBytes; left -= frameBytes;
    return true;
  };

  // resample to SR with linear interpolation
  // Exact integer phase avoids accumulating drift on 44.1 kHz input.
  const size_t count = samples > recCap ? recCap : (size_t)samples;
  uint32_t phase = 0, index = 0, loaded = 0;
  float s0 = 0, s1 = 0;
  size_t o = 0;
  while (o < count) {
    while (loaded < index + 2 && loaded < frames) {
      s0 = s1;
      if (!nextFrame(s1)) {
        f.close();
        if (o) recLen = 0; // never play a mix of new and old samples
        snprintf(msg, msgLen, "SD read failed"); return false;
      }
      loaded++;
    }
    if (index + 1 >= frames) s0 = s1;
    float v = s0 + (s1 - s0) * ((float)phase / SR);
    recBuf[o++] = (int16_t)fminf(fmaxf(v, -32768.0f), 32767.0f);
    phase += rate;
    index += phase / SR;
    phase %= SR;
  }
  bool cut = samples > recCap;
  f.close();
  recLen = o;
  snprintf(msg, msgLen, cut ? "first %.1f sec (tape full)" : "%.1f sec - SPACE to play", (float)recLen / SR);
  return recLen > SR / 10;
}

// ---- tape browser ----
static constexpr int MAX_TAPES = 40;
static char     tapeNames[MAX_TAPES][32];
static float    tapeSecs[MAX_TAPES];
static int      nTapes = 0, tapeSel = 0;
static uint32_t delArmedAt = 0;

static void scanTapes() {
  nTapes = 0;
  if (!sdOK) return;
  File dir = SD.open(TAPE_DIR);
  if (!dir) return;
  for (File f = dir.openNextFile(); f && nTapes < MAX_TAPES; f = dir.openNextFile()) {
    const char* nm = baseName(f.name());
    if (!f.isDirectory() && endsWithI(nm, ".wav") && nm[0] != '.' && strlen(nm) < 32) {
      strcpy(tapeNames[nTapes], nm);
      // duration from a standard 44-byte header (good enough for a label)
      uint8_t h[44]; float secs = 0;
      if (f.read(h, 44) == 44 && !memcmp(h + 12, "fmt ", 4)) {
        uint32_t bps = get32(h + 28);
        if (bps) secs = (float)(f.size() - 44) / bps;
      }
      tapeSecs[nTapes++] = secs;
    }
    f.close();
  }
  dir.close();
  // names and seconds sort together: sort an index, then reorder
  int idx[MAX_TAPES];
  for (int i = 0; i < nTapes; i++) idx[i] = i;
  std::sort(idx, idx + nTapes, [](int a, int b) { return strcasecmp(tapeNames[a], tapeNames[b]) < 0; });
  char tn[MAX_TAPES][32]; float ts[MAX_TAPES];
  for (int i = 0; i < nTapes; i++) { strcpy(tn[i], tapeNames[idx[i]]); ts[i] = tapeSecs[idx[i]]; }
  for (int i = 0; i < nTapes; i++) { strcpy(tapeNames[i], tn[i]); tapeSecs[i] = ts[i]; }
  if (tapeSel >= nTapes) tapeSel = nTapes ? nTapes - 1 : 0;
}

// ---- custom effect files ----
static float clampf(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }

static void loadCustomEffects() {
  nCustom = 0;
  if (!sdOK) return;
  File dir = SD.open(FX_DIR);
  if (!dir) return;
  for (File f = dir.openNextFile(); f && nCustom < MAX_CUSTOM; f = dir.openNextFile()) {
    const char* nm = baseName(f.name());
    if (!f.isDirectory() && endsWithI(nm, ".fx") && nm[0] != '.') {
      CustomFx c = {"", 1.0f, 0, 0, 0, 0, 0, false};
      size_t nl = strlen(nm) - 3;
      if (nl > sizeof(c.name) - 1) nl = sizeof(c.name) - 1;
      memcpy(c.name, nm, nl); c.name[nl] = 0;
      char buf[256];
      int len = f.read((uint8_t*)buf, sizeof(buf) - 1);
      buf[len > 0 ? len : 0] = 0;
      char* save = nullptr;
      for (char* line = strtok_r(buf, "\r\n", &save); line; line = strtok_r(nullptr, "\r\n", &save)) {
        char* eq = strchr(line, '=');
        if (!eq) continue;
        *eq = 0; float v = strtof(eq + 1, nullptr);
        if (!isfinite(v)) continue;
        if      (!strcmp(line, "rate"))    c.rate = clampf(v, 0.4f, 2.0f);
        else if (!strcmp(line, "echo"))    c.echo = clampf(v, 0, 1);
        else if (!strcmp(line, "robot"))   c.robot = clampf(v, 0, 1);
        else if (!strcmp(line, "wobble"))  c.wobble = clampf(v, 0, 1);
        else if (!strcmp(line, "radio"))   c.radio = clampf(v, 0, 1);
        else if (!strcmp(line, "grit"))    c.grit = clampf(v, 0, 1);
        else if (!strcmp(line, "reverse")) c.reverse = v > 0.5f;
      }
      customs[nCustom++] = c;
    }
    f.close();
  }
  dir.close();
}

static bool writeCustomEffect(const CustomFx& c) {
  if (!sdOK) return false;
  char path[48];
  snprintf(path, sizeof(path), "%s/%s.fx", FX_DIR, c.name);
  char tmp[56], backup[56];
  snprintf(tmp, sizeof(tmp), "%s.part", path);
  snprintf(backup, sizeof(backup), "%s.bak", path);
  if (SD.exists(tmp) || SD.exists(backup)) return false;
  char buf[200];
  int n = snprintf(buf, sizeof(buf),
                   "rate=%.2f\necho=%.2f\nrobot=%.2f\nwobble=%.2f\nradio=%.2f\ngrit=%.2f\nreverse=%d\n",
                   c.rate, c.echo, c.robot, c.wobble, c.radio, c.grit, c.reverse ? 1 : 0);
  if (n <= 0 || (size_t)n >= sizeof(buf)) return false;
  File f = SD.open(tmp, FILE_WRITE);
  if (!f) return false;
  bool ok = f.write((const uint8_t*)buf, n) == (size_t)n;
  f.close();
  bool old = SD.exists(path);
  if (!ok || !storedBytes(tmp, n) || (old && !SD.rename(path, backup))) {
    SD.remove(tmp); return false;
  }
  if (!SD.rename(tmp, path)) {
    if (old) SD.rename(backup, path);
    SD.remove(tmp); return false;
  }
  if (old) SD.remove(backup);
  return true;
}

// ----------------------------------------------------------------------------
// Tape browser screen
// ----------------------------------------------------------------------------
static void drawFooter(const char* text) {
  canvas.fillRect(0, 119, 240, 16, C_BLACK);
  canvas.setFont(&fonts::Font0);
  canvas.setTextDatum(middle_left);
  canvas.setTextColor(C_BODY_HI);
  canvas.drawString(text, 4, 127);
}

static void drawHeader(const char* title, uint16_t col, const char* right) {
  canvas.fillRect(0, 0, 240, 20, col);
  canvas.setTextDatum(top_left);
  canvas.setFont(&fonts::FreeSansBoldOblique9pt7b);
  canvas.setTextColor(C_INK);
  canvas.drawString(title, 6, 1);
  canvas.setFont(&fonts::Font0);
  canvas.setTextDatum(middle_right);
  canvas.drawString(right, 234, 10);
}

static void drawFiles() {
  const uint32_t now = millis();
  canvas.fillScreen(rgb(28, 30, 38));
  char right[20];
  snprintf(right, sizeof(right), sdOK ? "%d tape%s" : "", nTapes, nTapes == 1 ? "" : "s");
  drawHeader("OPEN A TAPE", rgb(240, 140, 40), right);

  canvas.setTextDatum(middle_center);
  if (!sdOK || nTapes == 0) {
    canvas.setFont(&fonts::FreeSansBold9pt7b);
    canvas.setTextColor(C_LABEL);
    canvas.drawString(sdOK ? "NO TAPES YET" : "NO SD CARD", 120, 58);
    canvas.setFont(&fonts::Font0);
    canvas.setTextColor(C_BODY_LO);
    canvas.drawString(sdOK ? "press S on the main screen to save one" : "insert a FAT32 card and restart", 120, 80);
  } else {
    const int ROWS = 7, RH = 13, Y0 = 24;
    int top = tapeSel - 3;
    if (top > nTapes - ROWS) top = nTapes - ROWS;
    if (top < 0) top = 0;
    for (int r = 0; r < ROWS && top + r < nTapes; r++) {
      int i = top + r, y = Y0 + r * RH;
      bool sel = (i == tapeSel);
      if (sel) canvas.fillRoundRect(3, y, 234, RH - 1, 3, rgb(240, 140, 40));
      // tiny cassette icon
      uint16_t ic = sel ? C_INK : C_BODY_LO;
      canvas.drawRoundRect(8, y + 2, 13, 8, 2, ic);
      canvas.fillCircle(12, y + 6, 1, ic);
      canvas.fillCircle(17, y + 6, 1, ic);
      canvas.setFont(&fonts::Font0);
      canvas.setTextColor(sel ? C_INK : C_LABEL);
      canvas.setTextDatum(middle_left);
      canvas.drawString(tapeNames[i], 26, y + 6);
      char d[12];
      if (tapeSecs[i] > 0) snprintf(d, sizeof(d), "%.1fs", tapeSecs[i]); else strcpy(d, "?");
      canvas.setTextDatum(middle_right);
      canvas.drawString(d, 232, y + 6);
    }
    if (nTapes > ROWS) {                              // scroll bar
      int h = 91 * ROWS / nTapes, y = 24 + (91 - h) * top / (nTapes - ROWS);
      canvas.fillRect(238, y, 2, h, C_BODY_LO);
    }
  }
  drawFooter(";. pick  ENTER load  DEL delete  `back");
  drawBubble(now);
  canvas.pushSprite(0, 0);
}

static void filesInput(const Keys& k) {
  if (k.n || k.enter || k.esc) delArmedAt = 0;
  for (int i = 0; i < k.n; i++) {
    char c = k.ch[i];
    if ((c == ';' || c == ':') && tapeSel > 0) tapeSel--;
    if ((c == '.' || c == '>') && tapeSel < nTapes - 1) tapeSel++;
  }
  if (k.esc) { screen = SCR_MAIN; return; }
  if (!sdOK || nTapes == 0) { if (k.enter) { screen = SCR_MAIN; enterLock = true; } return; }
  char path[64];
  snprintf(path, sizeof(path), "%s/%s", TAPE_DIR, tapeNames[tapeSel]);
  if (k.enter) {
    char msg[40];
    if (loadWav(path, msg, sizeof(msg))) {
      screen = SCR_MAIN; enterLock = true;
      bubble("LOADED!", msg, rgb(20, 130, 50), 2200);
    } else {
      bubble("CAN'T LOAD", msg, C_RED, 2000);
    }
  }
  if (k.del && !k.enter) {
    if (delArmedAt && millis() - delArmedAt < 2500) {
      delArmedAt = 0;
      if (!SD.remove(path)) { bubble("DELETE FAILED", "check SD card", C_RED); return; }
      scanTapes();
      bubble("DELETED", "", C_RED, 1000);
    } else {
      delArmedAt = millis();
      bubble("DELETE IT?", "press DEL again", C_RED, 2500);
    }
  }
}

// ----------------------------------------------------------------------------
// Effect Maker screen
// ----------------------------------------------------------------------------
struct EdRow { const char* label; float lo, hi, step; };
static const EdRow ED_ROWS[] = {
  {"PITCH", 0.40f, 2.00f, 0.05f},
  {"ECHO",  0, 1, 0.1f},
  {"ROBOT", 0, 1, 0.1f},
  {"WOBBLE",0, 1, 0.1f},
  {"RADIO", 0, 1, 0.1f},
  {"GRIT",  0, 1, 0.1f},
  {"REVERSE", 0, 1, 1},
};
static constexpr int ED_N = sizeof(ED_ROWS) / sizeof(ED_ROWS[0]);
static int  edRow = 0, edSlot = -1, savedFx = FX_NORMAL;
static char edName[11] = "";
static const uint16_t C_CORAL = rgb(255, 110, 90);

static float* edValue(int r) {
  switch (r) {
    case 0: return &editFx.rate;   case 1: return &editFx.echo;   case 2: return &editFx.robot;
    case 3: return &editFx.wobble; case 4: return &editFx.radio;  case 5: return &editFx.grit;
  }
  return nullptr;
}

static void openEditor() {
  stopPlayback();
  savedFx = curFx;
  if (curFx >= FX_COUNT && curFx < fxTotal()) {
    edSlot = curFx - FX_COUNT;
    editFx = customs[edSlot];
    strlcpy(edName, editFx.name, sizeof(edName));
  } else {
    edSlot = -1;
    editFx = defaultFx();
    edName[0] = 0;
  }
  edRow = 0;
  delArmedAt = 0;
  screen = SCR_EDIT;
}

static void closeEditor(int newFx) {
  stopPlayback();
  curFx = (newFx < fxTotal()) ? newFx : FX_NORMAL;
  screen = SCR_MAIN;
  enterLock = true;
}

static void drawEditor() {
  const uint32_t now = millis();
  canvas.fillScreen(rgb(28, 30, 38));
  drawHeader("EFFECT MAKER", C_CORAL, edName[0] ? edName : (edSlot < 0 ? "NEW" : ""));
  if (mode == MODE_PLAY && (now / 300) % 2) canvas.fillTriangle(152, 5, 152, 15, 160, 10, C_INK);

  for (int r = 0; r < ED_N; r++) {
    int y = 23 + r * 13;
    bool sel = (r == edRow);
    if (sel) canvas.fillRoundRect(2, y - 1, 236, 13, 3, rgb(60, 64, 80));
    canvas.setFont(&fonts::Font0);
    canvas.setTextDatum(middle_left);
    canvas.setTextColor(sel ? TFT_WHITE : C_LABEL);
    canvas.drawString(ED_ROWS[r].label, 8, y + 5);
    char val[12];
    if (r == 6) {
      bool on = editFx.reverse;
      canvas.fillRoundRect(70, y + 1, 26, 9, 4, on ? C_CORAL : rgb(70, 74, 90));
      canvas.fillCircle(on ? 91 : 75, y + 5, 3, TFT_WHITE);
      strcpy(val, on ? "ON" : "OFF");
    } else {
      float v = *edValue(r);
      float t = (v - ED_ROWS[r].lo) / (ED_ROWS[r].hi - ED_ROWS[r].lo);
      canvas.fillRoundRect(70, y + 3, 130, 5, 2, rgb(70, 74, 90));
      canvas.fillRoundRect(70, y + 3, (int)(130 * t + 0.5f), 5, 2, C_CORAL);
      if (r == 0) canvas.drawFastVLine(70 + (int)(130 * (1.0f - 0.4f) / 1.6f), y + 1, 9, C_LABEL);   // 1.0x mark
      canvas.fillRoundRect(70 + (int)(126 * t), y + 1, 5, 9, 1, sel ? TFT_WHITE : C_LABEL);
      if (r == 0) snprintf(val, sizeof(val), "%.2fx", v);
      else        snprintf(val, sizeof(val), "%d%%", (int)(v * 100 + 0.5f));
    }
    canvas.setTextDatum(middle_right);
    canvas.drawString(val, 234, y + 5);
  }

  if (screen == SCR_NAME) {                           // name entry card
    canvas.fillRoundRect(18, 30, 204, 70, 8, C_BLACK);
    canvas.fillRoundRect(20, 32, 200, 66, 7, C_LABEL);
    canvas.setFont(&fonts::Font0);
    canvas.setTextColor(C_INK);
    canvas.setTextDatum(top_center);
    canvas.drawString("NAME YOUR EFFECT", 120, 38);
    canvas.fillRoundRect(34, 50, 172, 22, 4, TFT_WHITE);
    canvas.drawRoundRect(34, 50, 172, 22, 4, C_INK);
    canvas.setFont(&fonts::FreeSansBold9pt7b);
    canvas.setTextDatum(middle_left);
    canvas.drawString(edName, 40, 61);
    if ((now / 400) % 2) canvas.fillRect(41 + canvas.textWidth(edName), 54, 2, 14, C_CORAL);
    canvas.setFont(&fonts::Font0);
    canvas.setTextDatum(top_center);
    canvas.setTextColor(rgb(90, 90, 96));
    canvas.drawString("ENTER save   DEL erase   ` back", 120, 80);
    drawFooter("letters and numbers, up to 10");
  } else {
    drawFooter(edSlot >= 0 ? ";. row ,/ set SPC try ENT save DEL" : ";. row  ,/ set  SPC try  ENT save");
  }
  drawBubble(now);
  canvas.pushSprite(0, 0);
}

static void saveEditorEffect() {
  CustomFx c = editFx;
  strlcpy(c.name, edName, sizeof(c.name));
  int slot = -1;
  for (int i = 0; i < nCustom; i++) if (!strcasecmp(customs[i].name, c.name)) slot = i;
  if (slot < 0) {
    if (nCustom >= MAX_CUSTOM) { bubble("NO ROOM", "8 effects max - delete one", C_RED, 2200); screen = SCR_EDIT; return; }
    slot = nCustom++;
  }
  customs[slot] = c;
  bool onCard = writeCustomEffect(c);
  closeEditor(FX_COUNT + slot);
  if (sdOK && !onCard) { bubble("RAM ONLY", "SD save failed", C_RED, 2400); return; }
  char sub[40];
  snprintf(sub, sizeof(sub), onCard ? "C%d - press / to find it" : "kept until power off (no SD)", slot + 1);
  bubble(c.name, sub, rgb(20, 130, 50), 2400);
}

static void deleteEditorEffect() {
  if (edSlot < 0) return;
  char path[48];
  snprintf(path, sizeof(path), "%s/%s.fx", FX_DIR, customs[edSlot].name);
  delArmedAt = 0;
  if (sdOK && SD.exists(path) && !SD.remove(path)) {
    bubble("DELETE FAILED", "check SD card", C_RED); return;
  }
  for (int i = edSlot; i < nCustom - 1; i++) customs[i] = customs[i + 1];
  nCustom--;
  closeEditor(FX_NORMAL);
  bubble("EFFECT DELETED", "", C_RED, 1400);
}

static void editorInput(const Keys& k) {
  if (k.n || k.enter || k.esc || k.space) delArmedAt = 0;
  if (screen == SCR_NAME) {
    for (int i = 0; i < k.n; i++) {
      char c = k.ch[i];
      size_t len = strlen(edName);
      if (len >= 10) break;
      if (isalnum((unsigned char)c) || c == '-' || c == '_') { edName[len] = toupper((unsigned char)c); edName[len + 1] = 0; }
    }
    if (k.space) { size_t len = strlen(edName); if (len && len < 10) { edName[len] = '-'; edName[len + 1] = 0; } }
    if (k.del && edName[0]) edName[strlen(edName) - 1] = 0;
    if (k.esc) screen = SCR_EDIT;
    if (k.enter) {
      if (!edName[0]) bubble("TYPE A NAME", "", C_RED, 1200);
      else saveEditorEffect();
    }
    return;
  }
  for (int i = 0; i < k.n; i++) {
    char c = k.ch[i];
    if (c == ';' || c == ':') edRow = (edRow + ED_N - 1) % ED_N;
    else if (c == '.' || c == '>') edRow = (edRow + 1) % ED_N;
    else if (c == ',' || c == '<' || c == '/' || c == '?') {
      int dir = (c == '/' || c == '?') ? 1 : -1;
      if (edRow == 6) editFx.reverse = dir > 0;
      else {
        float* v = edValue(edRow);
        const EdRow& R = ED_ROWS[edRow];
        *v = clampf(roundf((*v + dir * R.step) / R.step) * R.step, R.lo, R.hi);
      }
    }
  }
  if (k.space) {
    if (mode == MODE_PLAY) stopPlayback();
    else if (recLen < SR / 10) bubble("NO TAPE YET!", "record first, then try it", C_RED);
    else startPlayback(FX_PREVIEW);                   // plays with the live settings
  }
  if (k.enter) {
    if (!edName[0]) snprintf(edName, sizeof(edName), "VOICE%u", (unsigned)(nCustom + 1) % 100u);
    screen = SCR_NAME;
  }
  if (k.del && edSlot >= 0) {
    if (delArmedAt && millis() - delArmedAt < 2500) deleteEditorEffect();
    else { delArmedAt = millis(); bubble("DELETE EFFECT?", "press DEL again", C_RED, 2500); }
  }
  if (k.esc) {
    int back = savedFx;
    closeEditor(back);
  }
}

// ----------------------------------------------------------------------------
// Recording (runs while the button is held)
// ----------------------------------------------------------------------------
static bool recordHeld() {
  bool held = M5Cardputer.Keyboard.keysState().enter || M5Cardputer.BtnA.isPressed();
  if (!held) enterLock = false;
  return held && !enterLock && screen == SCR_MAIN;
}

static void doRecord() {
  stopPlayback();
  audioToMic();
  mode = MODE_REC;
  recLed(true);
  recLen = 0;
  recLevel = 0.0f;
  uint32_t lastDraw = 0;

  while (true) {
    M5Cardputer.update();
    if (!recordHeld()) break;
    if (recLen + REC_CHUNK > recCap) break;

    M5Cardputer.Mic.record(&recBuf[recLen], REC_CHUNK, SR);  // queues a DMA chunk
    ledRefresh();
    recLen += REC_CHUNK;

    // level meter from a chunk that has definitely finished
    if (recLen >= 3 * REC_CHUNK) {
      int16_t* c = &recBuf[recLen - 3 * REC_CHUNK];
      int32_t mn = 32767, mx = -32768;
      for (size_t i = 0; i < REC_CHUNK; i += 4) { mn = min<int32_t>(mn, c[i]); mx = max<int32_t>(mx, c[i]); }
      float lvl = (mx - mn) / 12000.0f;
      recLevel = fmaxf(lvl, recLevel * 0.8f);
    }

    if (millis() - lastDraw > 80) { lastDraw = millis(); drawUI(); }
  }

  while (M5Cardputer.Mic.isRecording()) delay(1);
  recLed(false);
  audioToSpeaker();
  processRecording();
  mode = MODE_IDLE;
  if (recLen) {
    char sub[40];
    snprintf(sub, sizeof(sub), "%.1f sec - SPACE to hear it", (float)recLen / SR);
    bool full = recLen + REC_CHUNK * 2 >= recCap;
    if (full) bubble("TAPE FULL!", sub, C_RED, 2200);
    beep(1760, 40);
  } else {
    bubble("TOO SHORT!", "hold ENTER while you talk", C_RED);
  }
}

// ----------------------------------------------------------------------------
// Setup / loop
// ----------------------------------------------------------------------------
void setup() {
  // Did the last start crash part-way? (RTC memory is garbage after a power-off,
  // so only trust it when the magic number matches and the reset wasn't power-on.)
  esp_reset_reason_t why = esp_reset_reason();
  if (rtcMagic == RTC_MAGIC && rtcStage != ST_NONE && why != ESP_RST_POWERON &&
      (rtcStage < ST_RUN || why == ESP_RST_PANIC || why == ESP_RST_INT_WDT ||
       why == ESP_RST_TASK_WDT || why == ESP_RST_WDT || why == ESP_RST_BROWNOUT))
    crashedAt = rtcStage;
  bootStage(ST_BEGIN);

  auto cfg = M5.config();
  M5Cardputer.begin(cfg, true);
  // Newer M5GFX already sets the Cardputer screen up as a 240x135 landscape panel;
  // older versions start in portrait. Only rotate if we're actually in portrait.
  if (M5Cardputer.Display.width() < M5Cardputer.Display.height())
    M5Cardputer.Display.setRotation(1);
  M5Cardputer.Display.setBrightness(SCREEN_BRIGHTNESS);

  // 8-bit canvas keeps more RAM free for audio
  canvas.setColorDepth(8);
  canvas.createSprite(240, 135);

  // If the last start crashed at a step, skip that step this time
  bool skipSD  = (crashedAt == ST_SD || crashedAt == ST_EFFECTS);
  bool skipLED = (crashedAt == ST_LED);
  bool smallTape = (crashedAt == ST_TAPE || crashedAt == ST_ANIM || crashedAt == ST_SPEAKER);

  bootStage(ST_SD);
  if (!skipSD) sdInit();
  bootStage(ST_EFFECTS);
  if (!skipSD) loadCustomEffects();

  // Audio and LED drivers allocate their DMA buffers now, BEFORE the tape takes RAM
  bootStage(ST_SPEAKER);
  M5Cardputer.Speaker.begin();
  M5Cardputer.Speaker.setVolume(volume);
  M5Cardputer.Speaker.setChannelVolume(0, 255);
  micOn = false;
  bootStage(ST_LED);
  ledEnabled = !skipLED;
  recLed(false);                    // make sure the LED starts off

  // Grab a big RAM block for the tape, leaving headroom for the mic, SD and screen
  bootStage(ST_TAPE);
  size_t headroom = (smallTape ? 120 : 72) * 1024;
  size_t largest = heap_caps_get_largest_free_block(MALLOC_CAP_8BIT);
  size_t want = largest > headroom ? largest - headroom : largest / 3;
  if (smallTape) want /= 2;
  size_t maxBytes = (size_t)(MAX_SECONDS * SR) * sizeof(int16_t);
  if (want > maxBytes) want = maxBytes;
  recCap = (want / sizeof(int16_t)) / REC_CHUNK * REC_CHUNK;
  recBuf = recCap ? (int16_t*)heap_caps_malloc(recCap * sizeof(int16_t), MALLOC_CAP_8BIT) : nullptr;
  if (!recBuf) { recCap = 0; }

  char msg[40];
  snprintf(msg, sizeof(msg), "%.1f sec tape - hold ENTER", (float)recCap / SR);
  if (!sdOK) strlcat(msg, " (no SD)", sizeof(msg));
  if (crashedAt != ST_NONE) {
    char sub[40];
    snprintf(sub, sizeof(sub), "last start stopped at: %s", STAGE_NAME[crashedAt < 9 ? crashedAt : 0]);
    bubble("RECOVERED", sub, C_RED, 6000);
  } else if (!recCap) bubble("NO MEMORY :(", "can't make a tape", C_RED, 5000);

  // cassette drops into the deck, then a "clunk" and a chirp
  bootStage(ST_ANIM);
  bootAnimation();
  beep(180, 40);
  delay(60);
  beep(1320, 60);
}

void loop() {
  M5Cardputer.update();
  static bool runMarked = false;
  if (!runMarked && millis() > 4000) { bootStage(ST_RUN); runMarked = true; }

  // Record while held (main screen only)
  if (recordHeld() && recBuf) {
    doRecord();
    pollKeys();                     // swallow keys pressed while recording
    return;
  }

  Keys k = pollKeys();

  if (screen == SCR_FILES)      filesInput(k);
  else if (screen != SCR_MAIN)  editorInput(k);
  else {
    // Space: play / stop
    if (k.space) {
      if (mode == MODE_PLAY) {
        stopPlayback();
      } else {
        startPlayback(curFx);
      }
    }
    for (int i = 0; i < k.n; i++) {
      char c = k.ch[i];
      if (c >= '0' && c <= '9') {
        int fx = (c == '0') ? 9 : c - '1';
        startPlayback(fx);
      }
      else if (c == ',' || c == '/') {
        int n = fxTotal();
        curFx = (c == ',') ? (curFx + n - 1) % n : (curFx + 1) % n;
        if (mode == MODE_PLAY) startPlayback(curFx);
      }
      else if (c == '-' || c == '_' || c == '=' || c == '+') {
        bool up = (c == '=' || c == '+');
        speedKnob = up ? fminf(2.0f, roundf((speedKnob + 0.1f) * 10) / 10)
                       : fmaxf(0.5f, roundf((speedKnob - 0.1f) * 10) / 10);
      }
      else if (c == ';' || c == ':' || c == '.' || c == '>') {
        bool up = (c == ';' || c == ':');
        volume = up ? min(255, volume + 25) : max(0, volume - 25);
        M5Cardputer.Speaker.setVolume(volume);
        beep(1200, 25);   // sample beep at the new volume
      }
      else if (c == 'l' || c == 'L') {
        loopOn = !loopOn;
      }
      else if (c == 's') saveTake(false);
      else if (c == 'S') saveTake(true);       // Shift+S: save with the effect
      else if (c == 'o' || c == 'O') {
        stopPlayback();
        scanTapes();
        delArmedAt = 0;
        screen = SCR_FILES;
      }
      else if (c == 'e' || c == 'E') openEditor();
    }
  }

  // Keep audio flowing
  if (mode == MODE_PLAY) pumpPlayback();

  // ~20 fps UI
  static uint32_t lastDraw = 0;
  if (millis() - lastDraw > 50) {
    lastDraw = millis();
    if (screen == SCR_FILES)     drawFiles();
    else if (screen != SCR_MAIN) drawEditor();
    else                         drawUI();
  }
  if (mode == MODE_PLAY) pumpPlayback();
  delay(1);
}
