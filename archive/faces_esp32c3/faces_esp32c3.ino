/*
  10 Animated Faces - ESP32-C3 + 0.96" SSD1306 OLED + 2x TTP223 touch
  Wiring: OLED SDA -> GPIO8, SCL -> GPIO9   TOUCH1 (NEXT) -> GPIO3   TOUCH2 (PREV) -> GPIO4

  Each face plays a 30 s routine = 5 actions x 6 s (see SCRIPT below), then moves on.
  Every action eases in/out, so moves blend smoothly.
*/
#include <Wire.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>

#define SDA_PIN   8
#define SCL_PIN   9
#define PIN_NEXT  3
#define PIN_PREV  4
#define TOUCH_ON  HIGH
#define OLED_ADDR 0x3C
#define I2C_HZ    800000UL
const float SLOT_SEC = 6;               // 5 slots x 6 s = 30 s per face

const int W = 128, H = 64;
const int EYE_L = 36, EYE_R = 92, EY = 26;
const int EW = 30, EH = 30;
#define WH SSD1306_WHITE
#define BK SSD1306_BLACK

Adafruit_SSD1306 oled(W, H, &Wire, -1, I2C_HZ, I2C_HZ);

// body moves and overlay extras that each script slot combines
enum Move  { IDLE, LOOK_LR, LOOK_UP, DBL_BLINK, HOP, SQUISH, TILT, SHIVER, NOD, WOBBLE };
enum Extra { NONE, SPARKLE, BLUSH, HEARTS, TEARS, SWEAT, ZZZ, STARS, STEAM, NOTES, EXCLAIM, QUESTION };
struct Slot  { uint8_t move, extra; };
struct Pose  { float dx, dy, sx, sy, tl, tr, bl, br; };  // offset, scale, per-eye tilt, per-eye blink

const char* const NAMES[] = {"NEUTRAL", "HAPPY", "SAD", "ANGRY", "SURPRISED",
                             "SLEEPY", "LOVE", "WINK", "DIZZY", "LAUGHING"};
const int N_FACES = 10;

const Slot SCRIPT[N_FACES][5] = {
  /* NEUTRAL   */ {{LOOK_LR, NONE},   {DBL_BLINK, NONE}, {LOOK_UP, QUESTION}, {SQUISH, NONE},   {TILT, NONE}},
  /* HAPPY     */ {{HOP, NOTES},      {SQUISH, SPARKLE}, {TILT, BLUSH},       {LOOK_LR, NOTES}, {HOP, SPARKLE}},
  /* SAD       */ {{IDLE, NONE},      {LOOK_LR, NONE},   {SHIVER, TEARS},     {TILT, NONE},     {IDLE, TEARS}},
  /* ANGRY     */ {{SHIVER, STEAM},   {IDLE, NONE},      {HOP, STEAM},        {LOOK_LR, NONE},  {SHIVER, STEAM}},
  /* SURPRISED */ {{HOP, EXCLAIM},    {LOOK_LR, NONE},   {SQUISH, EXCLAIM},   {DBL_BLINK, QUESTION}, {HOP, SPARKLE}},
  /* SLEEPY    */ {{IDLE, ZZZ},       {NOD, NONE},       {TILT, ZZZ},         {NOD, ZZZ},       {SQUISH, ZZZ}},
  /* LOVE      */ {{IDLE, HEARTS},    {SQUISH, BLUSH},   {TILT, HEARTS},      {HOP, SPARKLE},   {LOOK_LR, HEARTS}},
  /* WINK      */ {{IDLE, SPARKLE},   {TILT, NONE},      {HOP, BLUSH},        {LOOK_LR, SPARKLE}, {SQUISH, NONE}},
  /* DIZZY     */ {{WOBBLE, STARS},   {IDLE, SWEAT},     {WOBBLE, NONE},      {TILT, STARS},    {SHIVER, SWEAT}},
  /* LAUGHING  */ {{HOP, NOTES},      {SHIVER, NONE},    {HOP, SPARKLE},      {SQUISH, BLUSH},  {HOP, TEARS}},
};

// ---------- helpers ----------
float blink(float t, float period = 3.2f) {             // 0 open .. 1 shut
  float p = fmodf(t, period);
  return p < 0.16f ? sinf(p / 0.16f * PI) : 0;
}
float bump(float u, float at) {                          // quick 0..1..0 pulse around `at`
  float d = (u - at) / 0.09f;
  return fabsf(d) < 1 ? 0.5f + 0.5f * cosf(d * PI) : 0;
}
void blob(int cx, int cy, int w, int h, int r = 8) {
  if (h < 2) h = 2;
  if (w < 2) w = 2;
  oled.fillRoundRect(cx - w / 2, cy - h / 2, w, h, min(r, min(w, h) / 2), WH);
}
void thick(int x0, int y0, int x1, int y1) {
  for (int d = -1; d <= 1; d++) { oled.drawLine(x0 + d, y0, x1 + d, y1, WH); oled.drawLine(x0, y0 + d, x1, y1 + d, WH); }
}
void smile(int cx, int cy, int r) { oled.fillCircle(cx, cy, r, WH); oled.fillCircle(cx, cy - 4, r, BK); }
void heart(int cx, int cy, float r) {
  int ri = max(1, (int)r);
  oled.fillCircle(cx - ri, cy, ri, WH);
  oled.fillCircle(cx + ri, cy, ri, WH);
  oled.fillTriangle(cx - 2 * ri, cy + 1, cx + 2 * ri, cy + 1, cx, cy + (int)(2.3f * r), WH);
}
void star4(int x, int y, int s) {
  oled.drawFastHLine(x - s, y, 2 * s + 1, WH);
  oled.drawFastVLine(x, y - s, 2 * s + 1, WH);
  if (s > 2) oled.drawRect(x - 1, y - 1, 3, 3, WH);
}
void spiral(int cx, int cy, float rot, float sc) {
  float px = cx, py = cy;
  for (float a = 0.3f; a < 4 * PI; a += 0.3f) {
    float r = a * 1.1f * sc, x = cx + cosf(a + rot) * r, y = cy + sinf(a + rot) * r;
    oled.drawLine(px, py, x, y, WH);
    oled.drawLine(px + 1, py, x + 1, y, WH);
    px = x; py = y;
  }
}

// eye centre / size after the pose is applied
int ex(const Pose& p, int s) { return (s ? EYE_R : EYE_L) + (int)p.dx; }
int ey(const Pose& p, int s, int yoff = 0) { return EY + yoff + (int)(p.dy + (s ? p.tr : p.tl)); }
int ew(const Pose& p, int w = EW) { return (int)(w * p.sx); }
int eh(const Pose& p, int s, int h = EH) { return (int)(h * p.sy * (1 - (s ? p.br : p.bl))); }
int mx(const Pose& p) { return 64 + (int)p.dx; }
int my(const Pose& p, int y) { return y + (int)p.dy; }

// ---------- body moves (u = 0..SLOT_SEC within slot) ----------
Pose pose(uint8_t m, float u) {
  Pose p{0, 0, 1, 1, 0, 0, 0, 0};
  float e = constrain(min(u, SLOT_SEC - u) / 0.6f, 0.0f, 1.0f);
  e = e * e * (3 - 2 * e);                               // smooth ease in/out
  switch (m) {
    case LOOK_LR: p.dx = 12 * sinf(u * 2.1f) * e; p.dy = 2 * sinf(u * 1.3f) * e; break;
    case LOOK_UP: p.dy = -6 * e; p.dx = 7 * sinf(u * 1.5f) * e; break;
    case DBL_BLINK: p.bl = p.br = bump(u, 1.0f) + bump(u, 1.35f) + bump(u, 3.8f); break;
    case HOP: {
      float ph = fmodf(u, 0.75f) / 0.75f;
      p.dy = -7 * sinf(ph * PI) * e;
      float land = ph < 0.15f ? 1 - ph / 0.15f : 0;      // squash on landing
      p.sy = 1 - 0.25f * land * e; p.sx = 1 + 0.15f * land * e;
    } break;
    case SQUISH: { float s = sinf(u * 4); p.sx = 1 + 0.15f * s * e; p.sy = 1 - 0.15f * s * e; } break;
    case TILT:   p.tl = -5 * e; p.tr = 5 * e; p.dx = -4 * e; break;
    case SHIVER: p.dx = random(-1, 2) * e; p.dy = random(-1, 2) * e; break;
    case NOD: {
      float ph = fmodf(u, 2.0f), d = ph < 1.6f ? ph / 1.6f : (2 - ph) / 0.4f;  // droop... jerk awake
      p.dy = 6 * d * e; p.sy = 1 - 0.4f * d * e;
    } break;
    case WOBBLE: p.dx = 6 * sinf(u * 3) * e; p.tl = 3 * sinf(u * 3) * e; p.tr = -p.tl; break;
  }
  return p;
}

// ---------- overlays ----------
void extra(uint8_t x, float u, const Pose& p) {
  switch (x) {
    case SPARKLE: {
      static const int8_t pt[][2] = {{8, 8}, {120, 10}, {6, 52}, {121, 50}, {64, 4}};
      for (int i = 0; i < 5; i++) {
        int s = (int)(3.5f * fmaxf(0, sinf(u * 3 + i * 1.7f)));
        if (s) star4(pt[i][0], pt[i][1], s);
      }
    } break;
    case BLUSH:
      for (int s = 0; s < 2; s++) {
        int bx = ex(p, s) - 6, by = EY + 19 + (int)p.dy;
        for (int k = 0; k < 3; k++) oled.drawLine(bx + k * 4, by + 2, bx + k * 4 + 2, by, WH);
      }
      break;
    case HEARTS:
      for (int i = 0; i < 4; i++) {
        float q = fmodf(u * 0.35f + i / 4.0f, 1);
        int x = (i & 1 ? 118 : 9) + (int)(3 * sinf(u * 3 + i));
        heart(x, 66 - (int)(q * 72), 2);
      }
      break;
    case TEARS:
      for (int s = 0; s < 2; s++)
        for (int k = 0; k < 4; k++) {
          float q = fmodf(u * 1.5f + k * 0.25f, 1);
          int x = ex(p, s) + (s ? 10 : -10) + (int)((s ? 6 : -6) * q);
          oled.fillCircle(x, EY + 14 + (int)(q * 40), 1, WH);
        }
      break;
    case SWEAT: {
      int x = 114, y = 6 + (int)(fmodf(u * 0.5f, 1) * 12);
      oled.fillCircle(x, y, 3, WH);
      oled.fillTriangle(x - 3, y - 1, x + 3, y - 1, x, y - 7, WH);
      oled.drawPixel(x - 1, y - 1, BK);
    } break;
    case ZZZ:
      for (int i = 0; i < 3; i++) {
        float q = fmodf(u * 0.4f + i / 3.0f, 1);
        oled.setTextSize(q > 0.5f ? 2 : 1);
        oled.setCursor(104 + q * 12, 16 - q * 16);
        oled.print('Z');
      }
      oled.setTextSize(1);
      break;
    case STARS:
      for (int i = 0; i < 3; i++) {
        float a = u * 3 + i * 2.09f;
        star4(64 + (int)p.dx + (int)(cosf(a) * 42), 5 + (int)(sinf(a) * 3), 2);
      }
      break;
    case STEAM:
      for (int s = 0; s < 2; s++)
        for (int i = 0; i < 2; i++) {
          float q = fmodf(u * 0.8f + i * 0.5f, 1);
          int x = s ? 116 + (int)(q * 6) : 12 - (int)(q * 6);
          oled.drawCircle(x, 14 - (int)(q * 14), 1 + (int)(q * 4), WH);
        }
      break;
    case NOTES:
      for (int i = 0; i < 2; i++) {
        float q = fmodf(u * 0.4f + i * 0.5f, 1);
        int x = (i ? 112 : 8) + (int)(3 * sinf(u * 4 + i)), y = 58 - (int)(q * 52);
        oled.fillCircle(x, y, 2, WH);
        oled.drawFastVLine(x + 2, y - 7, 7, WH);
        oled.drawLine(x + 2, y - 7, x + 5, y - 4, WH);
      }
      break;
    case EXCLAIM:
    case QUESTION:
      if (u > 0.4f && u < SLOT_SEC - 0.6f) {
        oled.setTextSize(2);
        oled.setCursor(114, 1 + (int)(2 * fabsf(sinf(u * 5))));
        oled.print(x == EXCLAIM ? '!' : '?');
        oled.setTextSize(1);
      }
      break;
  }
}

// ---------- the 10 faces ----------
void faceNeutral(float t, const Pose& p) {
  for (int s = 0; s < 2; s++) blob(ex(p, s), ey(p, s), ew(p), eh(p, s));
}

void faceHappy(float t, const Pose& p) {
  for (int s = 0; s < 2; s++) {                           // ^ ^ eyes
    int cx = ex(p, s), cy = ey(p, s), w = ew(p), h = (int)(EH * p.sy);
    blob(cx, cy, w, h);
    oled.fillRoundRect(cx - w / 2 - 1, cy - h / 2 + h * 2 / 5, w + 2, h, 8, BK);
  }
  smile(mx(p), my(p, 48), 10);
}

void faceSad(float t, const Pose& p) {
  for (int s = 0; s < 2; s++) {
    int cx = ex(p, s), cy = ey(p, s, 4), w = ew(p), h = eh(p, s, EH - 4);
    blob(cx, cy, w, h);
    int top = cy - h / 2 - 1, o = s ? 1 : -1;            // droopy outer lid
    oled.fillTriangle(cx + o * (w / 2 + 1), top, cx - o * (w / 2 + 1), top, cx + o * (w / 2 + 1), top + 14, BK);
  }
  float q = fmodf(t * 0.8f, 1);                           // single tear
  int tx = ex(p, 0) - 8, ty = EY + 16 + (int)(q * 22);
  oled.fillCircle(tx, ty, 2, WH);
  oled.fillTriangle(tx - 2, ty - 1, tx + 2, ty - 1, tx, ty - 5, WH);
  int m = mx(p), y = my(p, 56);
  oled.drawLine(m - 8, y, m + 8, y, WH);
  oled.drawPixel(m - 9, y + 1, WH); oled.drawPixel(m + 9, y + 1, WH);
}

void faceAngry(float t, const Pose& p) {
  for (int s = 0; s < 2; s++) {
    int cx = ex(p, s), cy = ey(p, s, 2), w = ew(p), h = eh(p, s, EH - 6);
    blob(cx, cy, w, h);
    int top = cy - h / 2 - 1, o = s ? -1 : 1;            // inner lid slants down
    oled.fillTriangle(cx - o * (w / 2 + 1), top, cx + o * (w / 2 + 1), top, cx + o * (w / 2 + 1), top + 15, BK);
  }
  int m = mx(p) - 12, y = my(p, 54);
  for (int i = 0; i < 4; i++) oled.drawLine(m + i * 6, y + (i & 1) * 3, m + i * 6 + 6, y + !(i & 1) * 3, WH);
}

void faceSurprised(float t, const Pose& p) {
  float s = sinf(t * 8);
  int d = 26 + (int)(3 * s);
  for (int k = 0; k < 2; k++) {
    int cx = ex(p, k), cy = ey(p, k), w = d * p.sx, h = eh(p, k, d);
    blob(cx, cy, w, h, 20);
    if (h > 10) oled.fillCircle(cx + 4, cy - h / 4, 3, BK);  // shine
  }
  int m = 5 + (int)(1.5f * s);
  oled.fillCircle(mx(p), my(p, 54), m, WH);
  oled.fillCircle(mx(p), my(p, 54), m - 2, BK);
}

void faceSleepy(float t, const Pose& p) {
  int h = (int)((4 + 3 * (0.5f + 0.5f * sinf(t * 1.5f))) * p.sy);
  for (int s = 0; s < 2; s++) blob(ex(p, s), ey(p, s, 8), ew(p), h);
}

void faceLove(float t, const Pose& p) {
  float r = (6.5f + 2 * powf(fmaxf(0, sinf(t * 6)), 4)) * p.sx;  // heartbeat
  for (int s = 0; s < 2; s++) heart(ex(p, s), ey(p, s, -6), r);
  smile(mx(p), my(p, 50), 8);
}

void faceWink(float t, const Pose& p) {
  blob(ex(p, 0), ey(p, 0), ew(p), eh(p, 0));
  int cx = ex(p, 1), cy = ey(p, 1);
  if (fmodf(t, 2.5f) < 0.5f) { thick(cx - 14, cy + 4, cx, cy - 3); thick(cx, cy - 3, cx + 14, cy + 4); }
  else blob(cx, cy, ew(p), (int)(EH * p.sy));
  smile(mx(p) + 6, my(p, 48), 9);
}

void faceDizzy(float t, const Pose& p) {
  spiral(ex(p, 0), ey(p, 0), t * 6, p.sx);
  spiral(ex(p, 1), ey(p, 1), -t * 6, p.sx);
  for (int x = 46; x < 82; x++)
    oled.drawPixel(x + (int)p.dx, my(p, 54) + (int)(2.5f * sinf(x * 0.5f + t * 8)), WH);
}

void faceLaughing(float t, const Pose& p) {
  int b = (int)(2 * fabsf(sinf(t * 10)));
  float sx = p.sx, sy = p.sy;
  for (int s = 0; s < 2; s++) {                           // > <
    int cx = ex(p, s), cy = ey(p, s) - b, o = s ? -1 : 1;
    thick(cx - o * 10 * sx, cy - 9 * sy, cx + o * 8 * sx, cy);
    thick(cx + o * 8 * sx, cy, cx - o * 10 * sx, cy + 9 * sy);
  }
  int r = 11 + (int)(2 * sinf(t * 20)), m = mx(p), y = my(p, 42) - b;
  oled.fillCircle(m, y, r, WH);
  oled.fillRect(m - r - 1, y - r - 1, 2 * r + 3, r + 1, BK);
  oled.fillCircle(m, y + r - 3, 4, BK);
}

void (*const FACES[])(float, const Pose&) = {faceNeutral, faceHappy, faceSad, faceAngry, faceSurprised,
                                             faceSleepy, faceLove, faceWink, faceDizzy, faceLaughing};

// ---------- main ----------
int face = 0;
float faceT = 0, wipeT = 1;
bool prevN, prevP;
uint32_t lastUs;

void go(int f) { face = (f + N_FACES) % N_FACES; faceT = 0; wipeT = 0; }

void setup() {
  pinMode(PIN_NEXT, INPUT);
  pinMode(PIN_PREV, INPUT);
  Wire.begin(SDA_PIN, SCL_PIN);
  if (!oled.begin(SSD1306_SWITCHCAPVCC, OLED_ADDR, true, false)) for (;;) delay(1000);
  oled.setTextColor(WH);
  randomSeed(esp_random());
  lastUs = micros();
  go(0);
}

void loop() {
  uint32_t now = micros();
  float dt = min((now - lastUs) / 1e6f, 0.05f);
  lastUs = now;
  faceT += dt; wipeT += dt;

  bool n = digitalRead(PIN_NEXT) == TOUCH_ON, pv = digitalRead(PIN_PREV) == TOUCH_ON;
  if (n && !prevN) go(face + 1);
  if (pv && !prevP) go(face - 1);
  prevN = n; prevP = pv;
  if (faceT >= SLOT_SEC * 5) go(face + 1);

  int slot = min(4, (int)(faceT / SLOT_SEC));
  float u = faceT - slot * SLOT_SEC;
  const Slot& sl = SCRIPT[face][slot];
  Pose p = pose(sl.move, u);
  float ab = blink(faceT);                                // natural blink on top of any move
  p.bl = fminf(1, fmaxf(p.bl, ab));
  p.br = fminf(1, fmaxf(p.br, ab));

  oled.clearDisplay();
  FACES[face](faceT, p);
  extra(sl.extra, u, p);

  if (wipeT < 0.3f) {                                     // eyelids open on face change
    int lid = (H / 2) * (1 - wipeT / 0.3f);
    oled.fillRect(0, 0, W, lid, BK);
    oled.fillRect(0, H - lid, W, lid, BK);
  }
  if (faceT < 1.2f) {
    oled.fillRect(0, 0, strlen(NAMES[face]) * 6 + 4, 9, BK);
    oled.setCursor(1, 1);
    oled.print(NAMES[face]);
  }
  oled.display();
}
