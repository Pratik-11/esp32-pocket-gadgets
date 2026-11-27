/*
  Cute Sitting Puppy - ESP32-C3 + 0.96" SSD1306 OLED + 2x TTP223 touch
  Wiring: OLED SDA -> GPIO8, SCL -> GPIO9   TOUCH1 (NEXT) -> GPIO3   TOUCH2 (PREV) -> GPIO4

  2-minute routine on loop: 12 actions x 10 s
   1 Idle & look around   2 Head tilt "?"      3 Happy panting      4 Give paw + wave "Hi!"
   5 Bark "WOOF!"         6 Sniff... ACHOO!    7 Watch bouncing ball 8 Butterfly lands on nose
   9 Ear-flapping shake   10 Treat! "YUM!"     11 In love (hearts)  12 Yawn & nap (Zzz)
  Touch skips to next / previous action.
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
const float ACT_SEC = 10;              // 12 actions x 10 s = 2 min

#define WH SSD1306_WHITE
#define BK SSD1306_BLACK
Adafruit_SSD1306 oled(128, 64, &Wire, -1, I2C_HZ, I2C_HZ);

enum Eyes  { E_OPEN, E_SPARKLE, E_CLOSED, E_HAPPY, E_HEART, E_CROSS, E_SQUEEZE };
enum Mouth { M_SMILE, M_TONGUE, M_BARK, M_YAWN, M_LICK };
enum Act   { A_IDLE, A_TILT, A_PANT, A_PAW, A_BARK, A_SNIFF, A_BALL, A_BUTTERFLY,
             A_SHAKE, A_TREAT, A_LOVE, A_SLEEP, N_ACTS };

struct Smooth { float tilt, hdx, hdy, earL, earR, paw, lookX, lookY, tailSpd, tailAmp; };  // eased
const int N_SMOOTH = sizeof(Smooth) / sizeof(float);
struct Pup {
  Smooth s;
  float hop, bob, tiltFast, earJit, wave, mouthAmt;   // instant
  uint8_t eyes, mouth;
  bool blush, noBlink, sniff;
};
struct Pt { int x, y; };

// ---------- drawing helpers (everything is white with a black outline = cartoon look) ----------
float mix(float a, float b, float k) { return a + (b - a) * k; }
float win(float u, float a, float b, float r = 0.4f) {   // smooth 0..1..0 window
  float e = constrain(fminf((u - a) / r, (b - u) / r), 0.0f, 1.0f);
  return e * e * (3 - 2 * e);
}
float pulse(float u, float at, float w) {
  float d = (u - at) / w;
  return fabsf(d) < 1 ? 0.5f + 0.5f * cosf(d * PI) : 0;
}
void ocircle(int x, int y, int r) { oled.fillCircle(x, y, r + 1, BK); oled.fillCircle(x, y, r, WH); }
void capsule(float x0, float y0, float x1, float y1, int r) {
  int n = max(1, (int)(hypotf(x1 - x0, y1 - y0) / 2));
  for (int pass = 0; pass < 2; pass++)
    for (int i = 0; i <= n; i++)
      oled.fillCircle(mix(x0, x1, (float)i / n), mix(y0, y1, (float)i / n), pass ? r : r + 1, pass ? WH : BK);
}
void heart(int cx, int cy, float r, uint16_t c) {
  int ri = max(1, (int)r);
  oled.fillCircle(cx - ri, cy, ri, c);
  oled.fillCircle(cx + ri, cy, ri, c);
  oled.fillTriangle(cx - 2 * ri, cy + 1, cx + 2 * ri, cy + 1, cx, cy + (int)(2.3f * r), c);
}
void star4(int x, int y, int s) {
  oled.drawFastHLine(x - s, y, 2 * s + 1, WH);
  oled.drawFastVLine(x, y - s, 2 * s + 1, WH);
}
void bubble(int x, int y, const char* s) {
  oled.fillRoundRect(x, y, strlen(s) * 6 + 5, 11, 3, WH);
  oled.setTextColor(BK); oled.setCursor(x + 3, y + 2); oled.print(s); oled.setTextColor(WH);
}

// head frame: centre + rotation, so the whole face tilts together
float hx = 64, hy = 24, ca = 1, sa = 0;
int noseX, noseY;
Pt P(float lx, float ly) { return {(int)lroundf(hx + lx * ca - ly * sa), (int)lroundf(hy + lx * sa + ly * ca)}; }

void pawDraw(int x, int y, bool pads) {
  ocircle(x, y, 4);
  if (pads) {                                            // toe beans!
    oled.fillCircle(x, y + 1, 1, BK);
    oled.drawPixel(x - 2, y - 2, BK); oled.drawPixel(x, y - 3, BK); oled.drawPixel(x + 2, y - 2, BK);
  } else {
    oled.drawFastVLine(x - 1, y + 1, 3, BK); oled.drawFastVLine(x + 1, y + 1, 3, BK);
  }
}

void drawEye(uint8_t m, int x, int y, int side, float t) {
  switch (m) {
    case E_OPEN:    oled.fillCircle(x, y, 3, BK); oled.drawPixel(x + 1, y - 1, WH); break;
    case E_SPARKLE: oled.fillCircle(x, y, 4, BK); oled.fillCircle(x + 1, y - 2, 1, WH); oled.drawPixel(x - 2, y + 1, WH); break;
    case E_CROSS: {                                     // looking at own nose
      int cx = x + (side ? -2 : 2);
      oled.fillCircle(cx, y + 1, 3, BK); oled.drawPixel(cx + 1, y, WH);
    } break;
    case E_CLOSED:
      oled.drawLine(x - 3, y - 1, x - 1, y + 1, BK); oled.drawLine(x - 1, y + 1, x + 1, y + 1, BK);
      oled.drawLine(x + 1, y + 1, x + 3, y - 1, BK);
      break;
    case E_HAPPY:
      for (int d = 0; d < 2; d++) { oled.drawLine(x - 3, y + 1 + d, x, y - 2 + d, BK); oled.drawLine(x, y - 2 + d, x + 3, y + 1 + d, BK); }
      break;
    case E_HEART: heart(x, y - 1, 1.8f + 0.8f * powf(fmaxf(0, sinf(t * 6)), 4), BK); break;
    case E_SQUEEZE: {
      int o = side ? -1 : 1;
      oled.drawLine(x - 3 * o, y - 2, x + 2 * o, y, BK); oled.drawLine(x + 2 * o, y, x - 3 * o, y + 2, BK);
    } break;
  }
}

float tailPh = 0;

void drawPup(const Pup& p, float t, float u) {
  const Smooth& s = p.s;
  float by = p.hop;

  // tail (two segments, tip lags behind = floppy wag)
  float a = -1.0f + s.tailAmp * sinf(tailPh);
  float x0 = 80, y0 = 56 + by, x1 = x0 + 6 * cosf(a), y1 = y0 + 6 * sinf(a);
  float a2 = a - 0.3f + 0.6f * sinf(tailPh - 1.2f);
  capsule(x0, y0, x1, y1, 2);
  capsule(x1, y1, x1 + 6 * cosf(a2), y1 + 6 * sinf(a2), 2);

  // body
  ocircle(52, 55 + by, 8);
  ocircle(76, 55 + by, 8);
  capsule(64, 41 + by, 64, 52 + by, 11);
  oled.drawLine(61, 41 + by, 63, 43 + by, BK);           // chest fluff
  oled.drawLine(63, 43 + by, 65, 41 + by, BK);
  oled.drawLine(65, 41 + by, 67, 43 + by, BK);

  // legs
  capsule(70, 46 + by, 70, 57 + by, 3); pawDraw(70, 60 + by, false);
  if (s.paw < 0.05f) { capsule(58, 46 + by, 58, 57 + by, 3); pawDraw(58, 60 + by, false); }
  else {                                                  // raised paw, waving from shoulder
    float vx = mix(1, -13, s.paw), vy = mix(15, -9, s.paw);
    float c = cosf(p.wave), sn = sinf(p.wave), rx = vx * c - vy * sn, ry = vx * sn + vy * c;
    float sx = 57, sy = 43 + by;
    capsule(sx, sy, sx + rx, sy + ry, 3);
    pawDraw(sx + rx, sy + ry, s.paw > 0.6f);
  }

  // head frame
  hx = 64 + s.hdx; hy = 24 + s.hdy + p.bob + by;
  float tl = s.tilt + p.tiltFast;
  ca = cosf(tl); sa = sinf(tl);

  // floppy ears (0 = flopped, 1 = perked)
  for (int side = 0; side < 2; side++) {
    float e = constrain((side ? s.earR - p.earJit : s.earL + p.earJit), -0.4f, 1.2f), sx = side ? 1 : -1;
    Pt b = P(sx * 10, -10), tip = P(sx * mix(17, 14, e), mix(7, -21, e));
    capsule(b.x, b.y, tip.x, tip.y, 4);
    ocircle(tip.x, tip.y, 5);
  }
  ocircle(hx, hy, 15);
  Pt mz = P(0, 7);
  ocircle(mz.x, mz.y, 6);                                 // muzzle

  // eyes (+ natural blink, + blink at every action start to hide the switch)
  uint8_t eyes = p.eyes;
  if (!p.noBlink && (eyes == E_OPEN || eyes == E_SPARKLE || eyes == E_HEART || eyes == E_CROSS)) {
    float ph = fmodf(t, 3.7f);
    if (ph < 0.14f || u < 0.16f) eyes = E_CLOSED;
  }
  for (int side = 0; side < 2; side++) {
    Pt e = P(side ? 8 : -8, -2);
    drawEye(eyes, e.x + (int)lroundf(s.lookX), e.y + (int)lroundf(s.lookY), side, t);
  }

  // nose
  Pt n = P(0, 4);
  if (p.sniff && sinf(t * 25) > 0) n.y -= 1;
  oled.fillRoundRect(n.x - 3, n.y - 1, 7, 4, 2, BK);
  oled.drawPixel(n.x - 1, n.y, WH);
  noseX = n.x; noseY = n.y;

  // mouth
  Pt m = P(0, 8);
  float k = p.mouthAmt;
  auto wMouth = [&]() {
    oled.drawLine(n.x, n.y + 2, m.x, m.y, BK);
    oled.drawLine(m.x, m.y, m.x - 2, m.y + 1, BK); oled.drawLine(m.x - 2, m.y + 1, m.x - 4, m.y, BK);
    oled.drawLine(m.x, m.y, m.x + 2, m.y + 1, BK); oled.drawLine(m.x + 2, m.y + 1, m.x + 4, m.y, BK);
  };
  switch (p.mouth) {
    case M_SMILE: wMouth(); break;
    case M_TONGUE: {
      wMouth();
      int L = 4 + (int)(3 * k);
      oled.fillRoundRect(m.x - 3, m.y + 1, 7, L + 1, 3, BK);
      oled.fillRoundRect(m.x - 2, m.y + 1, 5, L, 2, WH);
      oled.drawFastVLine(m.x, m.y + 2, L - 3, BK);
    } break;
    case M_BARK: {
      int h = 3 + (int)(5 * k);
      oled.fillRoundRect(m.x - 4, m.y, 9, h, 3, BK);
      if (k > 0.4f) oled.fillRect(m.x - 2, m.y + h - 2, 5, 1, WH);
    } break;
    case M_YAWN: {
      int r = 1 + (int)(4 * k);
      oled.fillCircle(m.x, m.y + 2, r, BK);
      if (r > 3) oled.fillRect(m.x - 2, m.y + 1 + r, 5, 1, WH);
    } break;
    case M_LICK: {
      wMouth();
      int tx = m.x + (int)(3 * sinf(t * 5));
      oled.fillRoundRect(tx - 2, m.y + 1, 5, 5, 2, BK);
      oled.fillRoundRect(tx - 1, m.y + 1, 3, 4, 1, WH);
    } break;
  }

  if (p.blush)
    for (int side = 0; side < 2; side++) {
      Pt c = P(side ? 11 : -11, 4);
      for (int j = 0; j < 3; j++) oled.drawLine(c.x - 3 + j * 2, c.y + 1, c.x - 2 + j * 2, c.y - 1, BK);
    }
}

// ---------- props ----------
void ballPos(float u, float& x, float& y) {
  float q = fmodf(u, 5) / 5;
  x = u < 5 ? -8 + q * 144 : 136 - q * 144;
  y = 56 - fabsf(sinf(q * PI * 3)) * 32;
}
void bflyPos(float u, float& x, float& y) {
  float fx = 64 + 44 * sinf(u * 0.9f), fy = 16 + 10 * sinf(u * 1.7f), lx = hx, ly = hy + 1;
  if (u < 5.5f)      { x = fx; y = fy; }
  else if (u < 6.5f) { float k = win(u, 5.5f, 99, 1); x = mix(fx, lx, k); y = mix(fy, ly, k); }
  else if (u < 8.5f) { x = lx; y = ly; }
  else               { float k = (u - 8.5f) / 1.5f; x = lx + k * 70; y = ly - k * 40; }
}
void drawBfly(int x, int y, float flap) {
  int ru = 1 + (int)(2.5f * flap), rl = 1 + (int)(1.5f * flap);
  ocircle(x - ru - 1, y - 2, ru); ocircle(x + ru + 1, y - 2, ru);
  ocircle(x - rl - 1, y + 2, rl); ocircle(x + rl + 1, y + 2, rl);
  oled.fillRect(x - 1, y - 4, 3, 9, BK);
  oled.drawFastVLine(x, y - 3, 7, WH);
  oled.drawPixel(x - 2, y - 5, WH); oled.drawPixel(x + 2, y - 5, WH);
}
void drawBone(int x, int y) {
  ocircle(x - 8, y - 2, 2); ocircle(x - 8, y + 2, 2);
  ocircle(x + 8, y - 2, 2); ocircle(x + 8, y + 2, 2);
  capsule(x - 7, y, x + 7, y, 1);
}
Pt bonePos(float u, bool& show) {
  show = u < 7.5f;
  if (u < 7) return {64 + (int)(6 * sinf(u * 2)), 5 + (int)(sinf(u * 3))};
  float k = (u - 7) / 0.5f;
  return {(int)mix(64, hx, k), (int)mix(5, hy + 9, k)};
}

// ---------- the 12 actions: set the puppy's target pose ----------
const float BARKS[] = {1.5f, 2.2f, 4.5f, 6.5f, 6.9f, 7.3f};

void act(int a, float u, float t, Pup& p) {
  p = Pup{{0, 0, 0, .3f, .3f, 0, 0, 0, 8, .5f}, 0, 0, 0, 0, 0, 0, E_OPEN, M_SMILE, false, false, false};
  Smooth& s = p.s;
  switch (a) {
    case A_IDLE:
      s.lookX = u < 1 ? 0 : (fmodf(u, 4) < 2 ? -2 : 2);
      s.earL = .3f + .15f * sinf(u * 3); s.earR = .3f + .15f * sinf(u * 3 + 1);
      p.bob = .6f * sinf(u * 2);
      break;

    case A_TILT: {
      float d = (u < 0.8f || u > 9.2f) ? 0 : (u < 5 ? 1 : -1);
      s.tilt = .32f * d; s.earL = d > 0 ? .9f : .3f; s.earR = d < 0 ? .9f : .3f;
      p.eyes = E_SPARKLE; s.tailSpd = 5; s.tailAmp = .35f;
    } break;

    case A_PANT:
      p.mouth = M_TONGUE; p.mouthAmt = .5f + .5f * sinf(u * 14); p.bob = .8f * sinf(u * 14);
      p.eyes = E_HAPPY; s.tailSpd = 18; s.tailAmp = .7f; s.earL = s.earR = .15f;
      break;

    case A_PAW:
      s.paw = (u > 1 && u < 9) ? 1 : 0;
      p.wave = .45f * sinf(u * 7) * win(u, 3.5f, 7.5f);
      s.tilt = .12f * s.paw; s.lookX = -1; p.blush = u > 1.5f && u < 9;
      s.tailSpd = 12; s.tailAmp = .6f;
      if (u > 3.5f && u < 7.5f) p.eyes = E_HAPPY;
      break;

    case A_BARK: {
      float b = 0;
      for (float bt : BARKS) b = fmaxf(b, pulse(u, bt, 0.18f));
      p.mouth = M_BARK; p.mouthAmt = b; p.hop = -3 * b; p.earJit = .6f * b;
      p.eyes = b > .2f ? E_HAPPY : E_OPEN; s.tailSpd = 16; s.tailAmp = .7f;
    } break;

    case A_SNIFF:
      if (u < 7) { s.hdx = 4 * sinf(u * 1.1f); s.lookX = 2 * sinf(u * 1.1f); s.earL = s.earR = .6f; p.sniff = true; }
      else if (u < 7.7f) { p.eyes = E_SQUEEZE; s.hdy = -2; }                 // ah... ah...
      else {                                                                 // CHOO!
        s.hdy = 3; p.tiltFast = .15f * sinf(u * 40) * win(u, 7.7f, 8.6f, .1f);
        p.eyes = u < 8.6f ? E_SQUEEZE : E_HAPPY;
      }
      break;

    case A_BALL: {
      float bx, by; ballPos(u, bx, by);
      s.lookX = constrain((bx - 64) / 16, -2.0f, 2.0f); s.lookY = constrain((by - 26) / 10, -2.0f, 2.0f);
      s.hdx = constrain((bx - 64) / 14, -4.0f, 4.0f); s.tilt = constrain((bx - 64) / 250, -.2f, .2f);
      p.eyes = E_SPARKLE; s.tailSpd = 16; s.tailAmp = .7f; s.earL = s.earR = .6f;
    } break;

    case A_BUTTERFLY: {
      float bx, by; bflyPos(u, bx, by);
      s.lookX = constrain((bx - hx) / 12, -2.0f, 2.0f); s.lookY = constrain((by - hy) / 8, -2.0f, 2.0f);
      s.earL = s.earR = .6f; s.tailSpd = 10;
      if (u > 6.3f && u < 8.5f) { p.eyes = E_CROSS; s.lookX = s.lookY = 0; s.tailSpd = 3; }
      else if (u >= 8.5f) { p.eyes = E_SPARKLE; s.tailSpd = 18; s.tailAmp = .7f; }
    } break;

    case A_SHAKE: {
      float k = win(u, 1, 4.5f, .2f);
      p.tiltFast = .35f * sinf(u * 28) * k; p.earJit = .7f * sinf(u * 28 + 1) * k;
      p.eyes = k > .1f ? E_SQUEEZE : (u > 4.5f ? E_HAPPY : E_OPEN);
      if (u > 4.5f) { p.mouth = M_TONGUE; p.mouthAmt = .5f + .5f * sinf(u * 12); s.tailSpd = 16; s.tailAmp = .7f; }
    } break;

    case A_TREAT:
      if (u < 7) {
        s.lookY = -2; s.hdy = -1; p.eyes = E_SPARKLE; p.mouth = M_LICK;
        s.tailSpd = 20; s.tailAmp = .8f; s.earL = s.earR = .7f;
        p.hop = -2 * fabsf(sinf(u * 8)) * win(u, 5, 7);
      } else if (u < 7.6f) { p.eyes = E_HAPPY; p.mouth = M_BARK; p.mouthAmt = 1; }
      else { p.eyes = E_HAPPY; p.blush = true; p.bob = .8f * sinf(u * 16) * win(u, 7.6f, 9.5f); s.tailSpd = 14; }
      break;

    case A_LOVE:
      p.eyes = E_HEART; p.blush = true; s.tilt = .2f * sinf(u * 1.5f) * win(u, .5f, 9.5f);
      s.tailSpd = 14; s.tailAmp = .6f; s.earL = s.earR = .4f;
      break;

    case A_SLEEP:
      if (u < 3) {
        float y = sinf(u / 3 * PI);
        p.mouth = M_YAWN; p.mouthAmt = y; p.eyes = E_SQUEEZE; s.hdy = -1.5f * y; s.earL = s.earR = .1f;
      } else {
        p.eyes = E_CLOSED; p.noBlink = true; s.hdy = 3; s.tilt = .15f; s.earL = s.earR = -.3f;
        s.tailSpd = 2; s.tailAmp = .15f; p.bob = .6f * sinf(u * 1.5f);
      }
      break;
  }
}

// ---------- overlays drawn on top ----------
void overlay(int a, float u, float t) {
  switch (a) {
    case A_TILT:
      if (u > 1.2f && u < 9) { oled.setTextSize(2); oled.setCursor(u < 5 ? 14 : 104, 4); oled.print('?'); oled.setTextSize(1); }
      break;
    case A_PAW:
      if (u > 3.5f && u < 7.5f) bubble(4, 4, "Hi!");
      break;
    case A_BARK:
      for (float bt : BARKS) if (u > bt - 0.1f && u < bt + 0.7f) { bubble(88, 2, "WOOF!"); break; }
      break;
    case A_SNIFF:
      if (u < 7) {
        int side = ((int)(u * 3)) & 1, x = (int)hx + (side ? 21 : -21);
        for (int j = 0; j < 2; j++) oled.drawLine(x - 2, (int)hy + 3 + j * 3, x + 2, (int)hy + 2 + j * 3, WH);
      } else if (u > 7.7f && u < 9.3f) bubble(84, 2, "ACHOO!");
      break;
    case A_BALL: {
      float bx, by; ballPos(u, bx, by);
      ocircle(bx, by, 4);
      oled.drawLine(bx - 3, by - 1, bx + 3, by + 1, BK);
    } break;
    case A_BUTTERFLY: {
      float bx, by; bflyPos(u, bx, by);
      bool rest = u > 6.5f && u < 8.5f;
      drawBfly(bx, by, fabsf(sinf(t * (rest ? 4 : 18))));
    } break;
    case A_SHAKE:
      if (win(u, 1, 4.5f, .2f) > .1f)
        for (int side = -1; side <= 1; side += 2)
          for (int j = 0; j < 3; j++) oled.drawFastVLine((int)hx + side * (21 + j * 3), (int)hy - 4 + j, 8 - 2 * j, WH);
      else if (u > 4.5f && u < 8) {
        static const int8_t pt[][2] = {{12, 10}, {116, 12}, {20, 40}, {108, 42}};
        for (int i = 0; i < 4; i++) { int s = (int)(3 * fmaxf(0, sinf(u * 4 + i * 1.6f))); if (s) star4(pt[i][0], pt[i][1], s); }
      }
      break;
    case A_TREAT: {
      bool show; Pt b = bonePos(u, show);
      if (show) drawBone(b.x, b.y);
      if (u > 7.8f && u < 9.6f) bubble(92, 4, "YUM!");
    } break;
    case A_LOVE:
      for (int i = 0; i < 4; i++) {
        float q = fmodf(u * 0.35f + i / 4.0f, 1);
        heart((i & 1 ? 116 : 10) + (int)(3 * sinf(u * 3 + i)), 66 - (int)(q * 72), 2, WH);
      }
      break;
    case A_SLEEP:
      if (u > 3.5f) {
        for (int i = 0; i < 3; i++) {
          float q = fmodf(u * 0.4f + i / 3.0f, 1);
          oled.setTextSize(q > 0.5f ? 2 : 1);
          oled.setCursor(98 + q * 14, 18 - q * 18);
          oled.print('Z');
        }
        oled.setTextSize(1);
        int r = 1 + (int)(3 * (0.5f + 0.5f * sinf(t * 1.5f)));   // sleepy nose bubble
        oled.fillCircle(noseX + 5, noseY + 3, r + 1, BK);
        oled.fillCircle(noseX + 5, noseY + 3, r, WH);
        oled.drawPixel(noseX + 5 - r / 2, noseY + 3 - r / 2, BK);
      }
      break;
  }
}

// ---------- main ----------
Pup cur;
int actI = 0;
float T = 0, actT = 0;
bool prevN, prevP;
uint32_t lastUs;

void setup() {
  pinMode(PIN_NEXT, INPUT);
  pinMode(PIN_PREV, INPUT);
  Wire.begin(SDA_PIN, SCL_PIN);
  if (!oled.begin(SSD1306_SWITCHCAPVCC, OLED_ADDR, true, false)) for (;;) delay(1000);
  oled.setTextColor(WH);
  act(A_IDLE, 0, 0, cur);
  lastUs = micros();
}

void loop() {
  uint32_t now = micros();
  float dt = fminf((now - lastUs) / 1e6f, 0.05f);
  lastUs = now;
  T += dt; actT += dt;
  if (actT >= ACT_SEC) { actT -= ACT_SEC; actI = (actI + 1) % N_ACTS; }

  bool n = digitalRead(PIN_NEXT) == TOUCH_ON, pv = digitalRead(PIN_PREV) == TOUCH_ON;
  if (n && !prevN)  { actI = (actI + 1) % N_ACTS; actT = 0; }
  if (pv && !prevP) { actI = (actI + N_ACTS - 1) % N_ACTS; actT = 0; }
  prevN = n; prevP = pv;

  Pup tgt;
  act(actI, actT, T, tgt);
  float k = 1 - expf(-dt * 9);                    // ease head/ears/paw/eyes toward target
  float* c = (float*)&cur.s;
  const float* g = (const float*)&tgt.s;
  for (int i = 0; i < N_SMOOTH; i++) c[i] += (g[i] - c[i]) * k;
  Smooth eased = cur.s;
  cur = tgt;
  cur.s = eased;
  tailPh += dt * cur.s.tailSpd;

  oled.clearDisplay();
  drawPup(cur, T, actT);
  overlay(actI, actT, T);
  oled.display();
}
