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
 *
 * Libraries: M5Cardputer >= 1.1.0, M5Unified >= 0.2.8, M5GFX >= 0.2.10
 * Board (Arduino IDE): M5Stack > M5Cardputer
 */

#include <M5Cardputer.h>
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

static void bubble(const char* title, const char* sub = "", uint16_t color = C_BLACK,
                   uint32_t ms = 1400) {
  strlcpy(bubbleTitle, title, sizeof(bubbleTitle));
  strlcpy(bubbleSub, sub, sizeof(bubbleSub));
  bubbleColor   = color;
  bubbleShownAt = millis();
  bubbleUntil   = (ms == 0xFFFFFFFF) ? ms : millis() + ms;
}

static void hideBubble() { bubbleUntil = 0; }

// "3 - SLOW-MO" style title for an effect
static void fxBubble(int fx, const char* sub) {
  char t[28];
  snprintf(t, sizeof(t), "%d - %s", (fx + 1) % 10, FX[fx].name);
  bubble(t, sub);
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
  micOn = false;
}

// ----------------------------------------------------------------------------
// Playback engine (streams effect-processed audio in small chunks)
// ----------------------------------------------------------------------------
static void resetPlayer() {
  memset(&P, 0, sizeof(P));
  P.active = true;
  P.rng = esp_random() | 1;
  P.pos = (curFx == FX_REVERSE) ? (float)(recLen - 2) : 0.0f;
  P.pre = (curFx == FX_WALKIE) ? (uint32_t)(0.16f * SR) : 0;
  P.tail = (uint32_t)(FX[curFx].tailSec * SR);
  P.repTarget = 2;
}

static void startPlayback(int fx) {
  curFx = fx;
  if (recLen < SR / 10) { bubble("NO TAPE YET!", "hold ENTER to record", C_RED); return; }
  audioToSpeaker();
  M5Cardputer.Speaker.stop(0);
  resetPlayer();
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
    float r = FX[curFx].rate * speedKnob;
    switch (curFx) {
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
  switch (curFx) {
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
        if (loopOn) { resetPlayer(); continue; }
        P.active = false;
        break;
      }
      if (s > 32767.0f) s = 32767.0f;
      if (s < -32768.0f) s = -32768.0f;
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
  if (curFx == FX_REVERSE)      p = 1.0f - P.pos / recLen;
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

static void fmtTime(char* out, float sec) {
  int ds = (int)(sec * 10.0f + 0.5f);
  sprintf(out, "%d:%02d.%d", ds / 600, (ds / 10) % 60, ds % 10);
}

// How much tape is on the right-hand reel (0 = all on the left)
static float tapeFraction() {
  if (mode == MODE_REC) return recCap ? (float)recLen / recCap : 0.0f;
  if (mode == MODE_PLAY) {
    float p = playProgress();
    return (curFx == FX_REVERSE) ? 1.0f - p : p;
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
    v = 48.0f * FX[curFx].rate * speedKnob;
    if (curFx == FX_REVERSE) v = -v;
    if (curFx == FX_ALIEN)   v *= 1.0f + 0.5f * sinf(now * 0.0345f);
    if (curFx == FX_STUTTER) v = ((now / 80) % 3 == 0) ? -v * 0.8f : v * 1.3f;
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
  if (mode == MODE_PLAY && curFx == FX_MONSTER && playLevel > 0.15f) {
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

static void drawUI() {
  animate();
  const uint32_t now = millis();
  const int ox = gOX, oy = gOY;
  const bool playing = (mode == MODE_PLAY);
  const int fx = curFx;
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
  canvas.fillRect(ox + 20, oy + 29, 198, 8, FX_COL[fx]);
  canvas.drawFastHLine(ox + 20, oy + 38, 198, FX_COL[fx]);
  snprintf(line, sizeof(line), "%d %s", (fx + 1) % 10, FX[fx].name);
  if (mode == MODE_REC) strcpy(line, "REC");
  int tw = canvas.textWidth(line);
  canvas.fillRoundRect(ox + 119 - tw / 2 - 5, oy + 28, tw + 10, 10, 4, C_LABEL);
  canvas.setTextColor(mode == MODE_REC ? C_RED : C_INK);
  canvas.drawString(line, ox + 119, oy + 33);
  if (playing && fx == FX_REVERSE) {                                        // << arrows
    for (int k = 0; k < 2; k++) {
      int ax = ox + 28 + k * 7 - (int)((now / 60) % 7);
      canvas.fillTriangle(ax, oy + 33, ax + 6, oy + 29, ax + 6, oy + 36, C_LABEL);
    }
  }

  // ---- tape window ----
  const int wx = ox + 56, wy = oy + 41, ww = 126, wh = 34;
  const int cyL = oy + 58, cxL = ox + 87, cxR = ox + 151;
  int dyL = 0, dyR = 0;
  if (playing && fx == FX_ALIEN) {                                          // wobbly reels
    dyL = (int)(2.5f * sinf(now * 0.012f));
    dyR = (int)(2.5f * sinf(now * 0.012f + 1.6f));
  }
  canvas.fillRoundRect(wx - 2, wy - 2, ww + 4, wh + 4, 5, C_INK);
  canvas.setClipRect(wx, wy, ww, wh);
  canvas.fillRect(wx, wy, ww, wh, C_WINDOW);
  // echo: rings ripple out of the reels
  if (playing && fx == FX_ECHO) {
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
  bool gear = playing && fx == FX_ROBOT;
  drawHub(cxL, cyL + dyL, reelAngL, gear);
  drawHub(cxR, cyL + dyR, reelAngR, gear);
  // walkie-talkie static
  if (playing && fx == FX_WALKIE) {
    for (int i = 0; i < 70; i++) {
      int px = wx + (int)((noise() * 0.5f + 0.5f) * ww);
      int py = wy + (int)((noise() * 0.5f + 0.5f) * wh);
      canvas.drawPixel(px, py, C_REEL);
    }
  }
  // chipmunk: speed lines zipping across the window
  if (playing && fx == FX_CHIPMUNK) {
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
    "HOLD ENTER OR G0 TO RECORD  *  SPACE PLAYS  *  1-0 PICK A VOICE  *  , / BROWSE  *  - = SPEED  *  ; . VOLUME  *  L LOOP  *  ";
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
    canvas.fillRect(214 + i * 5, 131 - h, 3, h, (volume * 5 / 256 > i) ? C_BODY_HI : C_BODY_LO);
  }

  // ---- speech bubble ----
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
// Recording (runs while the button is held)
// ----------------------------------------------------------------------------
static bool recordHeld() {
  return M5Cardputer.Keyboard.keysState().enter || M5Cardputer.BtnA.isPressed();
}

static void doRecord() {
  stopPlayback();
  audioToMic();
  mode = MODE_REC;
  recLen = 0;
  bubble("RECORDING", M5Cardputer.BtnA.isPressed() ? "let go of the button to stop"
                                                    : "let go of ENTER to stop",
         C_RED, 0xFFFFFFFF);
  recLevel = 0.0f;
  uint32_t lastDraw = 0;

  while (true) {
    M5Cardputer.update();
    if (!recordHeld()) break;
    if (recLen + REC_CHUNK > recCap) break;

    M5Cardputer.Mic.record(&recBuf[recLen], REC_CHUNK, SR);  // queues a DMA chunk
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
  audioToSpeaker();
  processRecording();
  mode = MODE_IDLE;
  if (recLen) {
    char sub[40];
    snprintf(sub, sizeof(sub), "%.1f sec - SPACE to hear it", (float)recLen / SR);
    bool full = recLen + REC_CHUNK * 2 >= recCap;
    bubble(full ? "TAPE FULL!" : "GOT IT!", sub, full ? C_RED : rgb(20, 130, 50), 2200);
    M5Cardputer.Speaker.tone(1760, 40);
  } else {
    bubble("TOO SHORT!", "hold ENTER while you talk", C_RED);
  }
}

// ----------------------------------------------------------------------------
// Setup / loop
// ----------------------------------------------------------------------------
void setup() {
  auto cfg = M5.config();
  M5Cardputer.begin(cfg, true);
  M5Cardputer.Display.setRotation(1);
  M5Cardputer.Display.setBrightness(110);

  // 8-bit canvas keeps more RAM free for audio
  canvas.setColorDepth(8);
  canvas.createSprite(240, 135);

  // Grab the biggest RAM block we can for the tape (leave headroom)
  size_t largest = heap_caps_get_largest_free_block(MALLOC_CAP_8BIT);
  size_t want = largest > 48 * 1024 ? largest - 48 * 1024 : largest / 2;
  size_t maxBytes = (size_t)(MAX_SECONDS * SR) * sizeof(int16_t);
  if (want > maxBytes) want = maxBytes;
  recCap = (want / sizeof(int16_t)) / REC_CHUNK * REC_CHUNK;
  recBuf = (int16_t*)heap_caps_malloc(recCap * sizeof(int16_t), MALLOC_CAP_8BIT);
  if (!recBuf) { recCap = 0; }

  M5Cardputer.Speaker.begin();
  M5Cardputer.Speaker.setVolume(volume);
  micOn = false;

  char msg[40];
  snprintf(msg, sizeof(msg), "%.1f sec tape - hold ENTER", (float)recCap / SR);
  if (recCap) bubble("READY!", msg, C_BLACK, 2500);
  else        bubble("NO MEMORY :(", "can't make a tape", C_RED, 5000);

  // cassette drops into the deck, then a "clunk" and a chirp
  bootAnimation();
  M5Cardputer.Speaker.tone(180, 40);
  delay(60);
  M5Cardputer.Speaker.tone(1320, 60);
}

void loop() {
  M5Cardputer.update();
  static bool prevSpace = false;
  static std::vector<char> prevWord;

  auto& ks = M5Cardputer.Keyboard.keysState();

  // Record while held
  if (recordHeld() && recBuf) {
    doRecord();
    prevWord.clear();
    return;
  }

  // Space: play / stop
  if (ks.space && !prevSpace) {
    if (mode == MODE_PLAY) {
      stopPlayback();
      bubble("STOPPED", "SPACE to play again");
    } else {
      startPlayback(curFx);
      if (mode == MODE_PLAY) fxBubble(curFx, "playing... SPACE to stop");
    }
  }
  prevSpace = ks.space;

  // Character keys (edge-triggered)
  for (char c : ks.word) {
    if (std::find(prevWord.begin(), prevWord.end(), c) != prevWord.end()) continue;
    if (c >= '0' && c <= '9') {
      int fx = (c == '0') ? 9 : c - '1';
      startPlayback(fx);
      if (mode == MODE_PLAY) fxBubble(fx, FX[fx].blurb);
    }
    else if (c == ' ')        { /* handled above */ }
    else if (c == ',' || c == '/') {
      curFx = (c == ',') ? (curFx + FX_COUNT - 1) % FX_COUNT : (curFx + 1) % FX_COUNT;
      if (mode == MODE_PLAY) { startPlayback(curFx); fxBubble(curFx, FX[curFx].blurb); }
      else fxBubble(curFx, "press SPACE to play");
    }
    else if (c == '-' || c == '_' || c == '=' || c == '+') {
      bool up = (c == '=' || c == '+');
      speedKnob = up ? fminf(2.0f, roundf((speedKnob + 0.1f) * 10) / 10)
                     : fmaxf(0.5f, roundf((speedKnob - 0.1f) * 10) / 10);
      char t[28];
      snprintf(t, sizeof(t), "SPEED %.1fx", speedKnob);
      const char* sub = (speedKnob < 0.95f) ? "slower & deeper"
                      : (speedKnob > 1.05f) ? "faster & squeakier" : "normal speed";
      if ((up && speedKnob >= 2.0f) || (!up && speedKnob <= 0.5f)) sub = "that's the limit!";
      bubble(t, sub);
    }
    else if (c == ';' || c == ':' || c == '.' || c == '>') {
      bool up = (c == ';' || c == ':');
      volume = up ? min(255, volume + 25) : max(0, volume - 25);
      M5Cardputer.Speaker.setVolume(volume);
      char t[28];
      snprintf(t, sizeof(t), "VOLUME %d%%", (volume * 100 + 127) / 255);
      bubble(t, volume == 0 ? "muted" : up ? "louder" : "quieter");
      M5Cardputer.Speaker.tone(1200, 25);   // sample beep at the new volume
    }
    else if (c == 'l' || c == 'L') {
      loopOn = !loopOn;
      bubble(loopOn ? "LOOP ON" : "LOOP OFF", loopOn ? "plays over and over" : "plays once");
    }
  }
  prevWord = ks.word;

  // Keep audio flowing
  if (mode == MODE_PLAY) {
    pumpPlayback();
  }

  // ~20 fps UI
  static uint32_t lastDraw = 0;
  if (millis() - lastDraw > 50) {
    lastDraw = millis();
    drawUI();
  }
  if (mode == MODE_PLAY) pumpPlayback();
  delay(1);
}
