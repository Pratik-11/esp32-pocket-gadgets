/*
  FACES v2 - expressive robot eyes for ESP32-C3 + 0.96" SSD1306 OLED + 2x TTP223 touch
  Wiring: OLED SDA -> GPIO8, SCL -> GPIO9   TOUCH1 (NEXT) -> GPIO3   TOUCH2 (PREV) -> GPIO4

  Every feature (eye size, lids, lid slant, cheeks, mouth curve/open, gaze) is a spring-driven
  parameter, so expressions MORPH into each other with a little overshoot. On top of that the
  face is always alive: random glances, random (double) blinks, breathing, depth when looking aside.
  12 expressions x 30 s routine (5 actions x 6 s), then the next one.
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

#define WH SSD1306_WHITE
#define BK SSD1306_BLACK
const int W = 128, H = 64;
const float EYE_LX = 38, EYE_RX = 90, EYE_Y = 25, MOUTH_Y = 52;
const float SLOT_SEC = 6;                 // 5 actions x 6 s = 30 s per face

Adafruit_SSD1306 oled(W, H, &Wire, -1, I2C_HZ, I2C_HZ);

enum Mode  { M_NORMAL, M_HEART, M_SPIRAL };
enum Move  { IDLE, LOOK_LR, LOOK_UP, LOOK_SLOW, DBL_BLINK, HOP, SQUISH, TILT, SHIVER, NOD, WOBBLE,
             WINK, YAWN, GASP, GLARE, SIGH, GIGGLE };
enum Extra { NONE, SPARKLE, BLUSH, HEARTS, TEARS, SWEAT, ZZZ, STARS, STEAM, NOTES, EXCLAIM, QUESTION };
struct Slot { uint8_t move, extra; };
struct Expr {
  const char* name;
  float w, h, lt0, lt1, slant, lb0, lb1, mc, mo, mw, lookY;
  uint8_t mode; bool wavy;
};
// spring parameters
enum { P_LX, P_LY, P_MC, P_MO, P_MW, P_W, P_H, P_LT0, P_LT1, P_SL, P_LB0, P_LB1, P_DY0, P_DY1, NP };

//                 name          w   h   lidT0 lidT1 slant  lidB0 lidB1 mouthC open  width lookY  mode      wavy
const Expr EXPR[] = {
  {"NEUTRAL",    30, 32,  0,    0,    0,     0,    0,    .3f,   0,    .45f,  0,   M_NORMAL, false},
  {"HAPPY",      32, 30,  0,    0,    0,    .5f,  .5f,   1,    .3f,   .75f,  0,   M_NORMAL, false},
  {"SAD",        30, 28, .2f,  .2f, -.6f,    0,    0,   -.8f,   0,    .45f, .3f,  M_NORMAL, false},
  {"ANGRY",      32, 28, .15f, .15f, .6f,    0,    0,   -.6f, .15f,   .5f,   0,   M_NORMAL, false},
  {"SURPRISED",  26, 38,  0,    0,    0,     0,    0,     0,    1,    .3f,   0,   M_NORMAL, false},
  {"SLEEPY",     32, 30, .62f, .62f, -.15f,  0,    0,    .1f,   0,    .3f,  .4f,  M_NORMAL, false},
  {"LOVE",       30, 32,  0,    0,    0,     0,    0,    .9f,  .1f,   .6f,   0,   M_HEART,  false},
  {"WINK",       30, 32,  0,    0,    0,     0,    0,     .8f,   0,    .6f,   0,   M_NORMAL, false},
  {"DIZZY",      30, 32,  0,    0,    0,     0,    0,     0,   .1f,   .55f,  0,   M_SPIRAL, true},
  {"LAUGHING",   32, 30,  0,    0,    0,    .75f, .75f,  1,    .9f,   .8f,   0,   M_NORMAL, false},
  {"SUSPICIOUS", 32, 30, .5f,  .25f, .25f,   0,    0,   -.3f,   0,    .3f,   0,   M_NORMAL, false},
  {"SCARED",     22, 30,  0,    0,   -.3f,   0,    0,   -.3f, .35f,   .4f,   0,   M_NORMAL, true},
};
const int N_FACES = sizeof(EXPR) / sizeof(*EXPR);

const Slot SCRIPT[N_FACES][5] = {
  {{LOOK_LR, NONE},   {DBL_BLINK, NONE}, {LOOK_UP, QUESTION}, {SQUISH, NONE},      {TILT, NONE}},
  {{HOP, NOTES},      {SQUISH, SPARKLE}, {TILT, BLUSH},       {LOOK_LR, NOTES},    {GIGGLE, SPARKLE}},
  {{SIGH, NONE},      {LOOK_LR, NONE},   {SHIVER, TEARS},     {TILT, NONE},        {SIGH, TEARS}},
  {{SHIVER, STEAM},   {GLARE, NONE},     {HOP, STEAM},        {LOOK_LR, NONE},     {GLARE, STEAM}},
  {{GASP, EXCLAIM},   {LOOK_LR, NONE},   {SQUISH, EXCLAIM},   {DBL_BLINK, QUESTION}, {GASP, SPARKLE}},
  {{IDLE, ZZZ},       {NOD, NONE},       {YAWN, NONE},        {NOD, ZZZ},          {TILT, ZZZ}},
  {{IDLE, HEARTS},    {SQUISH, BLUSH},   {TILT, HEARTS},      {HOP, SPARKLE},      {LOOK_LR, HEARTS}},
  {{WINK, SPARKLE},   {TILT, NONE},      {WINK, BLUSH},       {LOOK_LR, SPARKLE},  {WINK, NONE}},
  {{WOBBLE, STARS},   {IDLE, SWEAT},     {WOBBLE, NONE},      {TILT, STARS},       {SHIVER, SWEAT}},
  {{GIGGLE, NOTES},   {SHIVER, NONE},    {GIGGLE, SPARKLE},   {SQUISH, BLUSH},     {GIGGLE, TEARS}},
  {{LOOK_SLOW, NONE}, {GLARE, QUESTION}, {LOOK_SLOW, NONE},   {TILT, NONE},        {DBL_BLINK, NONE}},
  {{SHIVER, SWEAT},   {LOOK_LR, NONE},   {SHIVER, EXCLAIM},   {GASP, SWEAT},       {SHIVER, NONE}},
};

// ---------- state ----------
float cur[NP], vel[NP], tgt[NP];
float T = 0, faceT = 0, nameT = 0;
int face = 0;
uint8_t eyeMode = M_NORMAL, wantMode = M_NORMAL;
float pop = 1, popV = 0;
float sacX = 0, sacY = 0, nextSac = 1;           // idle glances
float blinkT = -1, nextBlink = 2; bool dblBlink;  // idle blinks
bool prevN, prevP;
uint32_t lastUs;

// ---------- helpers ----------
float sm(float k) { k = constrain(k, 0.0f, 1.0f); return k * k * (3 - 2 * k); }
float win(float u, float a, float b, float r = 0.5f) { return sm(fminf((u - a) / r, (b - u) / r)); }
float pulse(float u, float at, float w) { float d = (u - at) / w; return fabsf(d) < 1 ? 0.5f + 0.5f * cosf(d * PI) : 0; }
float mixf(float a, float b, float k) { return a + (b - a) * k; }
float rnd(float a, float b) { return a + (b - a) * random(0, 1001) / 1000.0f; }
void star4(int x, int y, int s) { oled.drawFastHLine(x - s, y, 2 * s + 1, WH); oled.drawFastVLine(x, y - s, 2 * s + 1, WH); }
void heart(float cx, float cy, float r, uint16_t c) {
  int ri = max(1, (int)lroundf(r));
  oled.fillCircle(lroundf(cx - ri), lroundf(cy), ri, c);
  oled.fillCircle(lroundf(cx + ri), lroundf(cy), ri, c);
  oled.fillTriangle(lroundf(cx - 2 * ri), lroundf(cy + 1), lroundf(cx + 2 * ri), lroundf(cy + 1), lroundf(cx), lroundf(cy + 2.4f * r), c);
}
void thick(int x0, int y0, int x1, int y1) {
  for (int d = -1; d <= 1; d++) { oled.drawLine(x0 + d, y0, x1 + d, y1, WH); oled.drawLine(x0, y0 + d, x1, y1 + d, WH); }
}

void goFace(int f) {
  face = (f + N_FACES) % N_FACES; faceT = 0; nameT = 1.2f;
  wantMode = EXPR[face].mode;
}

// ---------- drawing ----------
void drawEye(float cx, float cy, float w, float h, float lt, float slant, float lb, int side, float t) {
  w *= pop; h *= pop;
  if (pop < 0.06f) return;
  if (eyeMode == M_HEART) {
    float beat = powf(fmaxf(0, sinf(t * 6)), 4);
    heart(cx, cy - 6 * pop, (7 + 1.8f * beat) * pop * (h / 32), WH);
    return;
  }
  if (eyeMode == M_SPIRAL) {
    float rot = (side ? -1 : 1) * t * 6, px = cx, py = cy;
    for (float a = 0.3f; a < 4.2f * PI; a += 0.25f) {
      float r = a * 1.05f * pop, x = cx + cosf(a + rot) * r, y = cy + sinf(a + rot) * r;
      oled.drawLine(px, py, x, y, WH); oled.drawLine(px + 1, py, x + 1, y, WH);
      px = x; py = y;
    }
    return;
  }
  if (h < 3) {                                          // fully shut: a soft line
    oled.fillRoundRect(lroundf(cx - w / 2), lroundf(cy - 1), lroundf(w), 3, 1, WH);
    return;
  }
  int x0 = lroundf(cx - w / 2), y0 = lroundf(cy - h / 2), iw = lroundf(w), ih = lroundf(h);
  oled.fillRoundRect(x0, y0, iw, ih, min(10, min(iw, ih) / 2), WH);

  // top lid with slant (+ = inner corner lower = angry, - = outer lower = sad)
  float inner = side == 0 ? 1 : -1;
  float base = y0 - 1 + lt * h;
  float yA = base - slant * 0.5f * h * inner, yB = base + slant * 0.5f * h * inner;   // at x0 / x0+iw
  if (fmaxf(yA, yB) > y0) {
    int top = y0 - 2;
    oled.fillTriangle(x0 - 1, top, x0 + iw + 1, top, x0 - 1, lroundf(yA), BK);
    oled.fillTriangle(x0 + iw + 1, top, x0 + iw + 1, lroundf(yB), x0 - 1, lroundf(yA), BK);
  }
  // bottom lid = cheek pushing up in a curve (happy ^ shape)
  if (lb > 0.02f) {
    float R = w * 0.8f;
    oled.fillCircle(lroundf(cx), lroundf(y0 + h + R - lb * h * 1.1f), lroundf(R), BK);
  }
}

void drawMouth(float mx, float my, float c, float o, float ws, bool wavy, float t) {
  float Wm = 26 * ws;
  if (Wm < 3) return;
  if (ws < 0.42f && o > 0.5f) {                         // small round "O" mouth
    int w = lroundf(Wm), h = lroundf(5 + 8 * o), x = lroundf(mx - Wm / 2), y = lroundf(my - h / 2.0f + 2);
    oled.fillRoundRect(x, y, w, h, min(w, h) / 2, WH);
    oled.fillRoundRect(x + 2, y + 2, w - 4, h - 4, max(1, min(w, h) / 2 - 2), BK);
    return;
  }
  int half = (int)(Wm / 2);
  for (int x = -half; x <= half; x++) {
    float u = 2.0f * x / Wm, k = fmaxf(0, 1 - u * u);
    float up = my + c * 4 * k + (wavy ? 1.3f * sinf(x * 0.7f + t * 9) : 0);
    float lo = up + o * 9 * sqrtf(k);
    int ya = lroundf(up), yb = lroundf(lo), X = lroundf(mx) + x;
    oled.drawFastVLine(X, ya, max(2, yb - ya + 2), WH);
    if (yb - ya > 4 && fabsf(u) < 0.85f) {              // open mouth: hollow with a tongue
      oled.drawFastVLine(X, ya + 2, yb - ya - 2, BK);
      if (fabsf(u) < 0.45f && yb - ya > 6) oled.drawFastVLine(X, yb - 2, 2, WH);
    }
  }
}

void extra(uint8_t x, float u) {
  float lx = EYE_LX + cur[P_LX] * 9, rx = EYE_RX + cur[P_LX] * 9;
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
        int bx = lroundf((s ? rx : lx)) - 7, by = 46;
        for (int k = 0; k < 3; k++) oled.drawLine(bx + k * 5, by + 2, bx + k * 5 + 2, by, WH);
      }
      break;
    case HEARTS:
      for (int i = 0; i < 4; i++) {
        float q = fmodf(u * 0.35f + i / 4.0f, 1);
        heart((i & 1 ? 119 : 9) + 3 * sinf(u * 3 + i), 66 - q * 72, 2, WH);
      }
      break;
    case TEARS:
      for (int s = 0; s < 2; s++)
        for (int k = 0; k < 4; k++) {
          float q = fmodf(u * 1.4f + k * 0.25f, 1);
          float x0 = (s ? rx + 12 : lx - 12) + (s ? 5 : -5) * q;
          oled.fillCircle(lroundf(x0), lroundf(EYE_Y + 14 + q * 40), 1, WH);
        }
      break;
    case SWEAT: {
      int x0 = 116, y0 = 6 + (int)(fmodf(u * 0.5f, 1) * 12);
      oled.fillCircle(x0, y0, 3, WH);
      oled.fillTriangle(x0 - 3, y0 - 1, x0 + 3, y0 - 1, x0, y0 - 7, WH);
      oled.drawPixel(x0 - 1, y0 - 1, BK);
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
        star4(64 + (int)(cosf(a) * 44), 4 + (int)(sinf(a) * 3), 2);
      }
      break;
    case STEAM:
      for (int s = 0; s < 2; s++)
        for (int i = 0; i < 2; i++) {
          float q = fmodf(u * 0.8f + i * 0.5f, 1);
          int x0 = s ? 117 + (int)(q * 6) : 11 - (int)(q * 6);
          oled.drawCircle(x0, 14 - (int)(q * 14), 1 + (int)(q * 4), WH);
        }
      break;
    case NOTES:
      for (int i = 0; i < 2; i++) {
        float q = fmodf(u * 0.4f + i * 0.5f, 1);
        int x0 = (i ? 114 : 8) + (int)(3 * sinf(u * 4 + i)), y0 = 58 - (int)(q * 52);
        oled.fillCircle(x0, y0, 2, WH);
        oled.drawFastVLine(x0 + 2, y0 - 7, 7, WH);
        oled.drawLine(x0 + 2, y0 - 7, x0 + 5, y0 - 4, WH);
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

// ---------- main ----------
void setup() {
  pinMode(PIN_NEXT, INPUT);
  pinMode(PIN_PREV, INPUT);
  Wire.begin(SDA_PIN, SCL_PIN);
  if (!oled.begin(SSD1306_SWITCHCAPVCC, OLED_ADDR, true, false)) for (;;) delay(1000);
  oled.setTextColor(WH);
  randomSeed(esp_random());
  goFace(0);
  const Expr& e = EXPR[0];
  float init[NP] = {0, 0, e.mc, e.mo, e.mw, e.w, e.h, e.lt0, e.lt1, e.slant, e.lb0, e.lb1, 0, 0};
  for (int i = 0; i < NP; i++) cur[i] = init[i];
  lastUs = micros();
}

void loop() {
  uint32_t now = micros();
  float dt = fminf((now - lastUs) / 1e6f, 0.05f);
  lastUs = now;
  T += dt; faceT += dt;
  if (nameT > 0) nameT -= dt;

  bool n = digitalRead(PIN_NEXT) == TOUCH_ON, pv = digitalRead(PIN_PREV) == TOUCH_ON;
  if (n && !prevN) goFace(face + 1);
  if (pv && !prevP) goFace(face - 1);
  prevN = n; prevP = pv;
  if (faceT >= SLOT_SEC * 5) goFace(face + 1);

  const Expr& e = EXPR[face];
  int slot = min(4, (int)(faceT / SLOT_SEC));
  float u = faceT - slot * SLOT_SEC;
  const Slot& sl = SCRIPT[face][slot];
  float env = win(u, 0, SLOT_SEC);

  // ---- idle life: glances ----
  if ((nextSac -= dt) <= 0) {
    sacX = rnd(-0.45f, 0.45f); sacY = rnd(-0.3f, 0.3f);
    if (random(4) == 0) { sacX = 0; sacY = 0; }
    nextSac = rnd(1.2f, 3.5f);
  }

  // ---- targets from expression ----
  float base[NP] = {sacX, e.lookY + sacY, e.mc, e.mo, e.mw, e.w, e.h, e.lt0, e.lt1, e.slant, e.lb0, e.lb1, 0, 0};
  for (int i = 0; i < NP; i++) tgt[i] = base[i];

  // ---- action on top ----
  float bounce = 0, sqx = 1, sqy = 1, shx = 0, shy = 0, forceBlink = 0, winkR = 0;
  switch (sl.move) {
    case LOOK_LR:   tgt[P_LX] = 0.9f * sinf(u * 2.1f) * env; break;
    case LOOK_UP:   tgt[P_LY] = -0.9f * env; tgt[P_LX] = 0.5f * sinf(u * 1.5f) * env; break;
    case LOOK_SLOW: tgt[P_LX] = 0.95f * sinf(u * 0.9f) * env; break;
    case DBL_BLINK: forceBlink = pulse(u, 1.0f, 0.09f) + pulse(u, 1.3f, 0.09f) + pulse(u, 3.8f, 0.09f); break;
    case HOP: {
      float ph = fmodf(u, 0.75f) / 0.75f;
      bounce = -7 * sinf(ph * PI) * env;
      float land = ph < 0.15f ? 1 - ph / 0.15f : 0;
      sqy = 1 - 0.22f * land * env; sqx = 1 + 0.12f * land * env;
    } break;
    case SQUISH: { float s = sinf(u * 4); sqx = 1 + 0.14f * s * env; sqy = 1 - 0.14f * s * env; } break;
    case TILT:   tgt[P_DY0] = -5 * env; tgt[P_DY1] = 5 * env; tgt[P_LX] = -0.3f * env; break;
    case SHIVER: shx = random(-1, 2) * env; shy = random(-1, 2) * env; break;
    case NOD:    { float ph = fmodf(u, 2.0f); tgt[P_LY] = (ph < 1.5f ? 0.8f : -0.2f) * env; tgt[P_LT0] += 0.2f * env; tgt[P_LT1] += 0.2f * env; } break;
    case WOBBLE: tgt[P_LX] = 0.6f * sinf(u * 3) * env; tgt[P_DY0] = 3 * sinf(u * 3) * env; tgt[P_DY1] = -tgt[P_DY0]; break;
    case WINK:   winkR = sm(1 - fabsf(fmodf(u, 2.5f) - 0.5f) / 0.35f); tgt[P_MC] = 1; tgt[P_LX] = 0.15f * env; break;
    case YAWN: {
      float y = win(u, 0.8f, 4.0f, 0.8f);
      tgt[P_MO] = mixf(e.mo, 1.0f, y); tgt[P_MW] = mixf(e.mw, 0.45f, y); tgt[P_MC] = mixf(e.mc, 0, y);
      tgt[P_LT0] = tgt[P_LT1] = mixf(e.lt0, 0.9f, y); tgt[P_LY] = -0.4f * y;
    } break;
    case GASP:   { float g = pulse(u, 0.6f, 0.6f); sqx = 1 + 0.15f * g; sqy = 1 + 0.25f * g; } break;
    case GLARE:  tgt[P_LT0] += 0.15f * env; tgt[P_LT1] += 0.15f * env; tgt[P_SL] += 0.2f * env; tgt[P_LX] = 0.5f * env; break;
    case SIGH:   { float s = win(u, 1, 4.5f, 0.8f); tgt[P_LY] = 0.9f * s; tgt[P_LT0] += 0.2f * s; tgt[P_LT1] += 0.2f * s; } break;
    case GIGGLE: bounce = -3 * fabsf(sinf(u * 12)) * env; tgt[P_LB0] = tgt[P_LB1] = 0.8f; tgt[P_MO] = 0.6f + 0.3f * fabsf(sinf(u * 12)); break;
  }

  // ---- springs (gaze is snappier, features a bit bouncy) ----
  for (int sub = 0; sub < 2; sub++) {
    float h = dt / 2;
    for (int i = 0; i < NP; i++) {
      float k = (i <= P_LY) ? 420 : 170, c = (i <= P_LY) ? 34 : 20;
      vel[i] += (k * (tgt[i] - cur[i]) - c * vel[i]) * h;
      cur[i] += vel[i] * h;
    }
  }
  // special eye shapes pop out, swap, pop back in
  float popT = (wantMode != eyeMode) ? 0 : 1;
  popV += (260 * (popT - pop) - 22 * popV) * dt;
  pop = constrain(pop + popV * dt, 0.0f, 1.3f);
  if (wantMode != eyeMode && pop < 0.08f) eyeMode = wantMode;

  // ---- blinking (random, sometimes double) ----
  if (blinkT < 0 && (nextBlink -= dt) <= 0) { blinkT = 0; dblBlink = random(5) == 0; nextBlink = rnd(2.0f, 5.0f); }
  float bl = 0;
  if (blinkT >= 0) {
    blinkT += dt;
    float d = dblBlink ? 0.42f : 0.2f;
    float q = fmodf(blinkT, 0.21f);
    bl = q < 0.06f ? q / 0.06f : (q < 0.08f ? 1 : fmaxf(0, 1 - (q - 0.08f) / 0.12f));
    if (blinkT > d) blinkT = -1;
  }
  bl = fminf(1, fmaxf(bl, forceBlink));
  if (sl.move == YAWN || e.mode != M_NORMAL) bl = 0;

  float breath = 1 + 0.025f * sinf(T * 1.8f);

  // ---- render ----
  oled.clearDisplay();
  float lx = cur[P_LX], ly = cur[P_LY];
  for (int s = 0; s < 2; s++) {
    float cx = (s ? EYE_RX : EYE_LX) + lx * 9 + shx;
    float cy = EYE_Y + ly * 5 + bounce + shy + cur[s ? P_DY1 : P_DY0];
    float depth = 1 - 0.09f * lx * (s ? -1 : 1);           // eye nearer the gaze side looks bigger
    float w = cur[P_W] * sqx * depth;
    float h = cur[P_H] * sqy * depth * breath * (1 - bl);
    float lt = cur[s ? P_LT1 : P_LT0], lb = cur[s ? P_LB1 : P_LB0];
    if (s == 1 && winkR > 0) { lb = mixf(lb, 0.95f, winkR); lt = mixf(lt, 0.35f, winkR); }
    drawEye(cx, cy, w, h, constrain(lt, 0.0f, 1.0f), cur[P_SL], constrain(lb, 0.0f, 1.0f), s, T);
  }
  drawMouth(64 + lx * 4 + shx, MOUTH_Y + ly * 2 + bounce * 0.6f + shy,
            cur[P_MC], constrain(cur[P_MO], 0.0f, 1.0f), fmaxf(0, cur[P_MW]), e.wavy, T);
  extra(sl.extra, u);

  if (nameT > 0) {
    int w = strlen(e.name) * 6 + 4;
    oled.fillRect(0, 0, w, 9, BK);
    oled.setCursor(1, 1); oled.print(e.name);
  }
  oled.display();
}
