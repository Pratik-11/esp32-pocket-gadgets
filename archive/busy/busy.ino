/*
  BUSY - a frustrated coder girl at her laptop. ESP32-C3 + 0.96" SSD1306 OLED + 2x TTP223 touch
  Wiring: OLED SDA -> GPIO8, SCL -> GPIO9   TOUCH1 (NEXT) -> GPIO3   TOUCH2 (PREV) -> GPIO4

  2-minute story on loop (12 scenes x 10 s):
   0:00 Typing busily, mails piling up    0:10 Loading... stuck at 99%, drums fingers
   0:20 ERROR! flinch, sweat              0:30 Facepalm, sigh
   0:40 Rage typing "ARGH!"               0:50 Coffee break... cup is empty
   1:00 Head in hands "UGH" scribbles     1:10 URGENT / MEETING popups, panic
   1:20 Face down on the keyboard         1:30 Slaps cheeks, determined, types fast
   1:40 BUILD OK! arms up, confetti       1:50 ...new ERROR. Eye twitch. Back to typing.
  Arms use 2-bone IK, so every gesture moves smoothly. Touch skips scenes.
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
const int W = 128, H = 64, DESK_Y = 52;
const float SCENE_SEC = 10;
Adafruit_SSD1306 oled(W, H, &Wire, -1, I2C_HZ, I2C_HZ);

struct V { float x, y; };
struct Pt { int x, y; };
enum Eyes  { E_OPEN, E_WIDE, E_HALF, E_CLOSED, E_HAPPY, E_SQUINT, E_DEAD };
enum Mouth { M_SMILE, M_FLAT, M_FROWN, M_SHOUT, M_SIP, M_WAVY, M_GRIT, M_GRIN };
struct Eased { float hx, hy, tilt, lookX, lookY, brow, lhx, lhy, rhx, rhy, lhr, rhr; };   // smoothly follow targets
const int N_EASED = sizeof(Eased) / sizeof(float);
struct Pose {
  Eased e;
  float typing, jitter, steam, twitch;  // instant
  uint8_t eyes, mouth;
  bool blush, sweat, vein, scribble, mugInHand, messy;
};
struct Popup { const char* title; const char* txt; int x, y, w; float t0; bool shake; };
struct Fx { const char* say; int sayX, sayY; bool sparks, confetti, sigh, dots, puffs, fire, zzz; int mails; float clockSpd; };

// ---------- helpers ----------
float sm(float k) { k = constrain(k, 0.0f, 1.0f); return k * k * (3 - 2 * k); }
float win(float u, float a, float b, float r = 0.3f) { return sm(fminf((u - a) / r, (b - u) / r)); }
float mixf(float a, float b, float k) { return a + (b - a) * k; }
void star4(int x, int y, int s) { oled.drawFastHLine(x - s, y, 2 * s + 1, WH); oled.drawFastVLine(x, y - s, 2 * s + 1, WH); }
void cap(V a, V b, float r, uint16_t c) {
  int n = max(1, (int)hypotf(b.x - a.x, b.y - a.y));
  for (int i = 0; i <= n; i++) oled.fillCircle(lroundf(mixf(a.x, b.x, (float)i / n)), lroundf(mixf(a.y, b.y, (float)i / n)), (int)lroundf(r), c);
}
template <class F> void outlined(F f) { f(1.0f, BK); f(0.0f, WH); }
template <class F> void inverted(F f) { f(1.0f, WH); f(0.0f, BK); }

void bubble(int x, int y, const char* s, int tailX) {
  int w = strlen(s) * 6 + 5;
  x = constrain(x, 0, W - w); y = max(0, y);
  oled.fillRoundRect(x, y, w, 11, 3, WH);
  tailX = constrain(tailX, x + 3, x + w - 3);
  oled.fillTriangle(tailX - 2, y + 10, tailX + 2, y + 10, tailX, y + 13, WH);
  oled.setTextColor(BK); oled.setCursor(x + 3, y + 2); oled.print(s); oled.setTextColor(WH);
}

// ---------- head frame ----------
float HX, HY, HC = 1, HS = 0;
V Hd(float x, float y) { return {HX + x * HC - y * HS, HY + x * HS + y * HC}; }
Pt P(V v) { return {(int)lroundf(v.x), (int)lroundf(v.y)}; }
Pt PH(float x, float y) { return P(Hd(x, y)); }

float T = 0, sceneT = 0;
int sceneI = 0;

// 2-bone IK, elbow bends outward (side -1 = left arm)
V elbowFor(V s, V h, float L1, float L2, int side) {
  float dx = h.x - s.x, dy = h.y - s.y, d = hypotf(dx, dy);
  d = constrain(d, 1.0f, L1 + L2 - 0.01f);
  float a = (L1 * L1 - L2 * L2 + d * d) / (2 * d), hh = sqrtf(fmaxf(0, L1 * L1 - a * a));
  float ux = dx / hypotf(dx, dy), uy = dy / hypotf(dx, dy);
  V p = {s.x + ux * a, s.y + uy * a};
  V e1 = {p.x - uy * hh, p.y + ux * hh}, e2 = {p.x + uy * hh, p.y - ux * hh};
  return (side < 0) == (e1.x < e2.x) ? e1 : e2;
}
void drawArm(V s, V h, float hr, int side) {
  const float L1 = 13, L2 = 13;
  float d = hypotf(h.x - s.x, h.y - s.y);
  if (d > L1 + L2) { h = {s.x + (h.x - s.x) * (L1 + L2) / d, s.y + (h.y - s.y) * (L1 + L2) / d}; }
  V e = elbowFor(s, h, L1, L2, side);
  outlined([&](float g, uint16_t c) { cap(s, e, 2 + g, c); cap(e, h, 1 + g, c); oled.fillCircle(lroundf(h.x), lroundf(h.y), lroundf(hr + g), c); });
}

// ---------- the girl ----------
void drawGirl(const Pose& p) {
  const Eased& e = p.e;
  HX = 64 + e.hx; HY = 17 + e.hy;
  float tl = e.tilt + (p.twitch > 0 ? 0.05f * sinf(T * 60) : 0);
  HC = cosf(tl); HS = sinf(tl);

  // long hair behind (dark, white rim)
  inverted([&](float g, uint16_t c) {
    oled.fillCircle(lroundf(HX), lroundf(HY - 1), lroundf(14 + g), c);
    cap(Hd(-11, 0), Hd(-13, 17), 5 + g, c);
    cap(Hd(11, 0), Hd(13, 17), 5 + g, c);
  });
  // torso + shoulders (sweater)
  outlined([&](float g, uint16_t c) {
    oled.fillRoundRect(lroundf(43 - g), lroundf(31 - g), lroundf(42 + 2 * g), lroundf(26 + 2 * g), 8, c);
  });
  oled.drawLine(60, 31, 64, 36, BK); oled.drawLine(64, 36, 68, 31, BK);   // collar V
  // neck
  outlined([&](float g, uint16_t c) { oled.fillRect(lroundf(61 - g), lroundf(HY + 9 - g), lroundf(6 + 2 * g), lroundf(23 - HY - 9 + 9), c); });
  // face
  outlined([&](float g, uint16_t c) { oled.fillCircle(lroundf(HX), lroundf(HY), lroundf(11 + g), c); });

  // bangs (black over the forehead) + side part
  for (int y = -11; y <= -4; y++)
    for (int x = -11; x <= 11; x++)
      if (x * x + y * y <= 110) { Pt q = PH(x, y); oled.drawPixel(q.x, q.y, BK); }
  for (int i = -1; i <= 1; i++) {
    Pt a = PH(i * 6 - 3, -4), b = PH(i * 6 + 3, -4), c2 = PH(i * 6 + (i == 0 ? 1 : 0), 0);
    oled.fillTriangle(a.x, a.y, b.x, b.y, c2.x, c2.y, BK);
  }
  if (p.messy)                                           // frazzled hair strands
    for (int i = 0; i < 5; i++) {
      Pt a = PH(-10 + i * 5, -12), b = PH(-12 + i * 6 + 3 * sinf(T * 9 + i), -18 - 2 * (i & 1));
      oled.drawLine(a.x, a.y, b.x, b.y, WH);
    }
  // messy bun with a pencil
  { V bc = Hd(3, -15);
    inverted([&](float g, uint16_t c) { oled.fillCircle(lroundf(bc.x), lroundf(bc.y), lroundf(5 + g), c); });
    Pt a = PH(-3, -21), b = PH(9, -12);
    oled.drawLine(a.x, a.y, b.x, b.y, WH); oled.drawLine(a.x + 1, a.y, b.x + 1, b.y, WH);
    oled.drawPixel(a.x, a.y - 1, WH); }

  // glasses
  Pt gl = PH(-5, 1), gr = PH(5, 1);
  oled.drawCircle(gl.x, gl.y, 4, BK); oled.drawCircle(gr.x, gr.y, 4, BK);
  { Pt a = PH(-1, 0), b = PH(1, 0); oled.drawLine(a.x, a.y, b.x, b.y, BK); }

  // eyes
  uint8_t eyes = p.eyes;
  if ((eyes == E_OPEN || eyes == E_WIDE) && fmodf(T, 3.6f) < 0.12f) eyes = E_CLOSED;   // blink
  int lx = lroundf(e.lookX * 1.5f), ly = lroundf(e.lookY * 1.5f);
  for (int s = 0; s < 2; s++) {
    Pt c = s ? gr : gl;
    int o = s ? -1 : 1;
    switch (eyes) {
      case E_OPEN:   oled.fillCircle(c.x + lx, c.y + ly, 1, BK); break;
      case E_WIDE:   oled.fillCircle(c.x + lx, c.y + ly, 2, BK); oled.drawPixel(c.x + lx + 1, c.y + ly - 1, WH); break;
      case E_HALF:   oled.drawFastHLine(c.x - 2, c.y, 5, BK); oled.fillRect(c.x - 1 + lx, c.y + 1, 3, 1, BK); break;
      case E_CLOSED: oled.drawLine(c.x - 2, c.y, c.x - 1, c.y + 1, BK); oled.drawLine(c.x - 1, c.y + 1, c.x + 1, c.y + 1, BK); oled.drawLine(c.x + 1, c.y + 1, c.x + 2, c.y, BK); break;
      case E_HAPPY:  oled.drawLine(c.x - 2, c.y + 1, c.x, c.y - 1, BK); oled.drawLine(c.x, c.y - 1, c.x + 2, c.y + 1, BK); break;
      case E_SQUINT: oled.drawLine(c.x - 2 * o, c.y - 2, c.x + 2 * o, c.y, BK); oled.drawLine(c.x + 2 * o, c.y, c.x - 2 * o, c.y + 2, BK); break;
      case E_DEAD:   oled.drawFastHLine(c.x - 2, c.y, 5, BK); oled.drawPixel(c.x + lx, c.y + 1, BK); break;
    }
  }
  // brows: + = angry (inner down), - = worried (inner up)
  for (int s = 0; s < 2; s++) {
    float o = s ? 1 : -1;
    Pt a = PH(o * 8, -5 - e.brow * 0.5f), b = PH(o * 2, -5 + e.brow * 1.5f);
    oled.drawLine(a.x, a.y, b.x, b.y, BK);
  }
  // mouth
  Pt m = PH(0, 7);
  switch (p.mouth) {
    case M_SMILE: oled.drawLine(m.x - 3, m.y - 1, m.x - 1, m.y, BK); oled.drawLine(m.x - 1, m.y, m.x + 1, m.y, BK); oled.drawLine(m.x + 1, m.y, m.x + 3, m.y - 1, BK); break;
    case M_FLAT:  oled.drawFastHLine(m.x - 2, m.y, 5, BK); break;
    case M_FROWN: oled.drawLine(m.x - 3, m.y + 1, m.x - 1, m.y, BK); oled.drawLine(m.x - 1, m.y, m.x + 1, m.y, BK); oled.drawLine(m.x + 1, m.y, m.x + 3, m.y + 1, BK); break;
    case M_SHOUT: oled.fillRoundRect(m.x - 3, m.y - 2, 7, 5, 2, BK); break;
    case M_SIP:   oled.drawCircle(m.x, m.y, 1, BK); break;
    case M_WAVY:  for (int x = -3; x <= 3; x++) oled.drawPixel(m.x + x, m.y + ((x + (int)(T * 8)) & 1), BK); break;
    case M_GRIT:  oled.drawRect(m.x - 3, m.y - 1, 7, 3, BK); oled.drawFastVLine(m.x - 1, m.y - 1, 3, BK); oled.drawFastVLine(m.x + 1, m.y - 1, 3, BK); break;
    case M_GRIN:  oled.fillRoundRect(m.x - 3, m.y - 1, 7, 4, 2, BK); oled.drawFastHLine(m.x - 2, m.y - 1, 5, WH); break;
  }
  if (p.blush) for (int s = -1; s <= 1; s += 2) { Pt c = PH(s * 8, 5); oled.drawPixel(c.x - 1, c.y, BK); oled.drawPixel(c.x + 1, c.y, BK); }
  if (p.sweat) {
    Pt c = PH(12, -6 + fmodf(T * 6, 6));
    oled.fillCircle(c.x, c.y, 2, BK); oled.fillCircle(c.x, c.y, 1, WH);
    oled.drawPixel(c.x, c.y - 2, WH); oled.drawPixel(c.x, c.y - 3, WH);
  }
  if (p.vein) {                                           // anger mark
    Pt c = PH(13, -13);
    int s = 2 + (fmodf(T, 0.4f) < 0.2f);
    for (int k = 0; k < 4; k++) {
      int dx = (k & 1 ? 1 : -1), dy = (k & 2 ? 1 : -1);
      oled.drawLine(c.x + dx, c.y + dy * s, c.x + dx * s, c.y + dy, WH);
    }
  }
  if (p.scribble)                                         // dark scribble cloud
    for (int i = 0; i < 26; i++) {
      float a = i * 0.9f + T * 7, r = 5 + 2 * sinf(i * 1.7f);
      float a2 = a + 0.9f, r2 = 5 + 2 * sinf((i + 1) * 1.7f);
      oled.drawLine(HX + 18 + cosf(a) * r * 1.4f, HY - 18 + sinf(a) * r * 0.7f, HX + 18 + cosf(a2) * r2 * 1.4f, HY - 18 + sinf(a2) * r2 * 0.7f, WH);
    }
  if (p.steam > 0)                                        // steam from the head
    for (int s = -1; s <= 1; s += 2)
      for (int i = 0; i < 2; i++) {
        float q = fmodf(T * 1.2f + i * 0.5f, 1);
        oled.drawCircle(lroundf(HX + s * (14 + q * 6)), lroundf(HY - 14 - q * 10), 1 + (int)(q * 3), WH);
      }

  // arms (hands hide behind the laptop when typing)
  float jit = p.typing > 0 ? p.typing : 0;
  V lh = {e.lhx, e.lhy + (jit > 0 && fmodf(T * 14, 2) < 1 ? -jit : 0)};
  V rh = {e.rhx, e.rhy + (jit > 0 && fmodf(T * 14 + 1, 2) < 1 ? -jit : 0)};
  drawArm({47, 35}, lh, e.lhr, -1);
  drawArm({81, 35}, rh, e.rhr, 1);
}

// ---------- props ----------
void drawLaptop(float shake) {
  int sx = shake > 0 ? random(-1, 2) : 0;
  int x0 = 47 + sx, x1 = 81 + sx, y0 = 33, xb0 = 44 + sx, xb1 = 84 + sx;
  oled.fillTriangle(x0, y0, x1, y0, xb0, DESK_Y, WH);
  oled.fillTriangle(x1, y0, xb1, DESK_Y, xb0, DESK_Y, WH);
  oled.fillTriangle(x0 + 1, y0 + 1, x1 - 1, y0 + 1, xb0 + 2, DESK_Y - 1, BK);
  oled.fillTriangle(x1 - 1, y0 + 1, xb1 - 2, DESK_Y - 1, xb0 + 2, DESK_Y - 1, BK);
  oled.drawCircle(64 + sx, 42, 3, WH);                    // lid logo (generic)
  oled.drawPixel(64 + sx, 38, WH);
}
void drawMug(int x, int y, bool steaming, bool empty) {   // (x,y) = bottom-left
  oled.fillRect(x - 1, y - 9, 9, 10, BK);
  oled.drawRect(x, y - 8, 7, 9, WH);
  oled.drawCircle(x + 8, y - 4, 2, WH);
  oled.fillRect(x + 7, y - 6, 1, 5, BK); oled.drawFastVLine(x + 6, y - 7, 7, WH);
  if (!empty) oled.fillRect(x + 1, y - 6, 5, 6, WH);
  if (steaming)
    for (int i = 0; i < 2; i++)
      for (int k = 0; k < 6; k++)
        oled.drawPixel(x + 2 + i * 3 + (int)(1.2f * sinf(k * 0.9f + T * 6 + i)), y - 11 - k, WH);
}
void drawClock(int cx, int cy, float a) {
  oled.drawCircle(cx, cy, 7, WH);
  oled.drawLine(cx, cy, cx + lroundf(5 * sinf(a)), cy - lroundf(5 * cosf(a)), WH);
  oled.drawLine(cx, cy, cx + lroundf(3 * sinf(a / 12)), cy - lroundf(3 * cosf(a / 12)), WH);
}
void drawMail(int n) {
  if (n <= 0) return;
  oled.drawRect(2, 2, 11, 8, WH);
  oled.drawLine(2, 2, 7, 6, WH); oled.drawLine(12, 2, 7, 6, WH);
  char b[4]; snprintf(b, sizeof b, "%d", min(n, 99));
  oled.setCursor(15, 2); oled.print(b);
}
void drawPopup(const Popup& pp, float u) {
  float a = u - pp.t0;
  if (a < 0) return;
  float k = a < 0.18f ? a / 0.18f * 1.15f : (a < 0.3f ? 1.15f - (a - 0.18f) / 0.12f * 0.15f : 1);   // pop
  int w = lroundf(pp.w * k), h = lroundf(19 * k);
  if (w < 4 || h < 4) return;
  int sx = (pp.shake && a < 0.6f) ? random(-2, 3) : 0;
  int x = pp.x + (pp.w - w) / 2 + sx, y = pp.y + (19 - h) / 2;
  oled.fillRect(x - 1, y - 1, w + 2, h + 2, BK);
  oled.drawRect(x, y, w, h, WH);
  oled.fillRect(x, y, w, 6, WH);
  if (k > 0.95f) {
    oled.drawLine(x + w - 5, y + 1, x + w - 2, y + 4, BK); oled.drawLine(x + w - 2, y + 1, x + w - 5, y + 4, BK);
    for (int i = 0; i < 3; i++) oled.drawPixel(x + 3 + i * 3, y + 2, BK);
    oled.setCursor(x + 3, y + 9); oled.print(pp.txt);
  }
}
void drawLoading(int x, int y, float pct, float u) {
  oled.fillRect(x - 1, y - 1, 42, 21, BK);
  oled.drawRect(x, y, 40, 19, WH);
  oled.fillRect(x, y, 40, 6, WH);
  oled.drawRect(x + 3, y + 9, 34, 6, WH);
  oled.fillRect(x + 5, y + 11, lroundf(30 * pct), 2, WH);
  // spinner
  for (int i = 0; i < 3; i++) {
    float a = u * 8 + i * 0.6f;
    oled.drawPixel(x + 34 + lroundf(2 * cosf(a)), y + 2 + lroundf(2 * sinf(a)), BK);
  }
}

// ---------- confetti ----------
struct Bit { float x, y, vx, vy; };
Bit bits[24];
void spawnConfetti() { for (auto& b : bits) b = {64.0f + random(-20, 21), 30.0f, (float)random(-60, 61), (float)random(-90, -30)}; }

// ---------- the story ----------
Pose base() {
  Pose p;
  p.e = Eased{0, 0, 0, 0, 0.8f, 0, 56, 50, 72, 50, 2, 2};
  p.typing = 0; p.jitter = 0; p.steam = 0; p.twitch = 0;
  p.eyes = E_OPEN; p.mouth = M_FLAT;
  p.blush = p.sweat = p.vein = p.scribble = p.mugInHand = p.messy = false;
  return p;
}

Popup pops[3]; int nPops;
float loadPct; bool showLoad;
bool mugEmpty, mugSteam;
float laptopShake;

void scene(int s, float u, Pose& p, Fx& f) {
  p = base();
  Eased& e = p.e;
  f = Fx{nullptr, 0, 0, false, false, false, false, false, false, false, 0, 1};
  nPops = 0; showLoad = false; mugEmpty = false; mugSteam = true; laptopShake = 0;

  switch (s) {
    case 0:  // typing busily, mails piling up
      p.typing = 1; f.sparks = true; f.mails = 3 + (int)(u * 0.8f); f.clockSpd = 4;
      e.lookX = 0.4f * sinf(u * 0.7f);
      if (fmodf(u, 3) < 0.4f) { e.lookY = -0.2f; e.lookX = -1; }        // glance at mail
      p.mouth = u > 5 ? M_FLAT : M_SMILE;
      e.brow = u > 6 ? 0.3f : 0;
      break;

    case 1:  // loading stuck at 99%, finger drumming, chin on hand
      f.mails = 11; showLoad = true; f.clockSpd = 6;
      loadPct = fminf(0.99f, u / 4.5f);
      e.rhx = 70; e.rhy = 30; e.rhr = 2;                              // chin rest
      e.lhx = 38 + (fmodf(u * 8, 2) < 1 ? 0 : 0); e.lhy = 50 - (fmodf(u * 8, 1) < 0.5f ? 2 : 0);   // drumming on desk
      e.tilt = 0.12f; e.hx = 1;
      p.eyes = u > 4.5f ? E_HALF : E_OPEN; p.mouth = M_FLAT;
      e.brow = u > 6 ? 0.4f : 0;
      if (u > 5.5f) f.dots = true;
      break;

    case 2:  // ERROR!
      f.mails = 12; f.clockSpd = 3;
      pops[nPops++] = {"ERR", "ERROR!", 86, 22, 38, 0.6f, true};
      if (u < 0.6f) { p.typing = 1; }
      else if (u < 2.5f) { p.eyes = E_WIDE; p.mouth = M_SHOUT; e.hy = -2; e.lhx = 50; e.lhy = 30; e.rhx = 78; e.rhy = 30; f.say = "WHAT?!"; f.sayX = 4; f.sayY = 2; }
      else { p.eyes = E_OPEN; p.mouth = M_FROWN; e.brow = 0.8f; p.sweat = true; e.lookX = 1; e.lookY = 0.3f; }
      break;

    case 3:  // facepalm + sigh
      f.mails = 13; f.clockSpd = 2;
      pops[nPops++] = {"ERR", "ERROR!", 86, 22, 38, -1, false};
      if (u > 0.5f && u < 7.5f) {
        e.lhx = 62; e.lhy = 13; e.lhr = 4;                              // palm over eyes
        e.tilt = 0.12f * sinf(u * 5) * win(u, 1.5f, 6.5f); e.hy = 2;
        p.mouth = M_FROWN; p.eyes = E_CLOSED;
        if (u > 5.5f) f.sigh = true;
      } else { p.eyes = E_HALF; p.mouth = M_FLAT; e.brow = -0.5f; }
      break;

    case 4:  // rage typing
      p.typing = 2.5f; laptopShake = 1; f.sparks = true; f.clockSpd = 5; f.mails = 14 + (int)u;
      p.eyes = E_OPEN; p.mouth = M_GRIT; e.brow = 1.3f; p.vein = true; p.steam = 1;
      e.hy = 1 + (fmodf(u * 10, 2) < 1 ? 1 : 0);
      if (u > 3 && u < 6.5f) { f.say = "ARGH!!"; f.sayX = 2; f.sayY = 2; p.mouth = M_SHOUT; }
      break;

    case 5:  // coffee break... empty
      f.mails = 24; f.clockSpd = 2;
      if (u > 0.8f && u < 7.5f) {
        p.mugInHand = true;
        float up = win(u, 1.6f, 6.8f, 0.6f);
        e.rhx = mixf(100, 72, up); e.rhy = mixf(48, 25, up);
        if (u > 2.4f && u < 4.5f) { p.mouth = M_SIP; p.eyes = E_CLOSED; p.blush = true; e.tilt = -0.1f; }
        else if (u >= 4.5f) { p.eyes = E_OPEN; p.mouth = M_FROWN; e.lookX = 1; e.lookY = 0.6f; mugEmpty = true; mugSteam = false; e.brow = -0.6f; }
        else { p.eyes = E_OPEN; p.mouth = M_SMILE; e.lookX = 1; }
        if (u > 4.8f && u < 7) { f.say = "empty..."; f.sayX = 2; f.sayY = 2; }
      } else { mugEmpty = u > 7.5f; mugSteam = !mugEmpty; p.mouth = mugEmpty ? M_FROWN : M_SMILE; e.lookX = 0.8f; }
      break;

    case 6:  // head in hands, scribbles
      f.mails = 25; f.clockSpd = 6; mugEmpty = true; mugSteam = false;
      e.lhx = 52; e.lhy = 7; e.rhx = 76; e.rhy = 7;
      e.tilt = 0.08f * sinf(u * 6); e.hy = 2;
      p.eyes = E_SQUINT; p.mouth = M_WAVY; p.scribble = true; p.messy = true;
      if (u > 2 && u < 5) { f.say = "UGH"; f.sayX = 4; f.sayY = 2; }
      break;

    case 7: {  // URGENT / MEETING flood
      f.clockSpd = 9; mugEmpty = true; mugSteam = false;
      f.mails = 25 + (int)(u * 4);
      pops[nPops++] = {"MSG", "URGENT", 86, 2, 38, 0.5f, true};
      pops[nPops++] = {"CAL", "MEETING", 2, 14, 48, 2.0f, true};
      pops[nPops++] = {"BOSS", "ASAP!!", 84, 28, 40, 3.6f, true};
      e.lookX = sinf(u * 4) > 0 ? 1 : -1; e.lookY = -0.4f;
      e.hx = 2 * sinf(u * 4);
      p.eyes = E_WIDE; p.mouth = M_WAVY; p.sweat = true; e.brow = -0.8f;
      e.lhx = 50; e.lhy = 34; e.rhx = 78; e.rhy = 34;
    } break;

    case 8:  // face down on the keyboard
      f.mails = 41; f.clockSpd = 1; mugEmpty = true; mugSteam = false;
      if (u > 0.6f && u < 8.5f) {
        e.hy = 15; e.lhx = 36; e.lhy = 51; e.rhx = 92; e.rhy = 51;
        p.eyes = E_DEAD; p.mouth = M_FLAT;
        if (u > 2) f.zzz = true;
        if (u > 5 && u < 7.5f) { f.say = "...why"; f.sayX = 88; f.sayY = 12; }
      } else { p.eyes = E_HALF; e.brow = -0.4f; }
      break;

    case 9:  // slap cheeks, determined, type fast
      f.mails = 41; f.clockSpd = 4; mugEmpty = true; mugSteam = false;
      if (u < 2.2f) {
        bool slap = fmodf(u, 0.7f) < 0.15f;
        e.lhx = slap ? 54 : 46; e.lhy = 21; e.rhx = slap ? 74 : 82; e.rhy = 21;
        p.eyes = slap ? E_SQUINT : E_OPEN; p.mouth = M_FLAT;
      } else {
        p.typing = 2; f.sparks = true; f.fire = true;
        p.eyes = E_WIDE; p.mouth = M_GRIT; e.brow = 1.0f;
        if (u < 4) { f.say = "OK. FOCUS."; f.sayX = 2; f.sayY = 2; }
      }
      break;

    case 10:  // BUILD OK - celebrate
      f.mails = 41; f.clockSpd = 2; mugEmpty = true; mugSteam = false;
      pops[nPops++] = {"CI", "BUILD OK", 74, 24, 54, 0.4f, false};
      if (u > 1.2f) {
        e.lhx = 40; e.lhy = 2 + 3 * sinf(u * 10); e.rhx = 88; e.rhy = 2 + 3 * sinf(u * 10 + 1);
        e.hy = -2 + 2 * sinf(u * 10);
        p.eyes = E_HAPPY; p.mouth = M_GRIN; p.blush = true; f.confetti = true;
        if (u < 5) { f.say = "YES!!!"; f.sayX = 2; f.sayY = 2; }
      } else { p.eyes = E_WIDE; p.mouth = M_SMILE; }
      break;

    case 11:  // new error... twitch... back to typing
      f.mails = 42; f.clockSpd = 3; mugEmpty = true; mugSteam = false;
      if (u < 1.5f) { p.eyes = E_HAPPY; p.mouth = M_GRIN; }
      else if (u < 6) {
        pops[nPops++] = {"ERR", "ERROR!", 86, 22, 38, 1.5f, true};
        p.eyes = E_DEAD; p.mouth = M_FLAT; p.twitch = 1; e.lookX = 1;
        if (u > 3) { f.say = "..."; f.sayX = 4; f.sayY = 2; }
      } else { p.typing = 1; f.sparks = true; p.eyes = E_HALF; p.mouth = M_FLAT; e.brow = 0.2f; f.sigh = u < 7.2f; }
      break;
  }
}

// ---------- main ----------
Eased cur;
bool prevN, prevP, confettiOn;
uint32_t lastUs;
float clockA = 0;

void setup() {
  pinMode(PIN_NEXT, INPUT);
  pinMode(PIN_PREV, INPUT);
  Wire.begin(SDA_PIN, SCL_PIN);
  if (!oled.begin(SSD1306_SWITCHCAPVCC, OLED_ADDR, true, false)) for (;;) delay(1000);
  oled.setTextColor(WH);
  randomSeed(esp_random());
  cur = base().e;
  lastUs = micros();
}

void loop() {
  uint32_t now = micros();
  float dt = fminf((now - lastUs) / 1e6f, 0.05f);
  lastUs = now;
  T += dt; sceneT += dt;
  const int N = 12;
  if (sceneT >= SCENE_SEC) { sceneT -= SCENE_SEC; sceneI = (sceneI + 1) % N; }
  bool n = digitalRead(PIN_NEXT) == TOUCH_ON, pv = digitalRead(PIN_PREV) == TOUCH_ON;
  if (n && !prevN)  { sceneI = (sceneI + 1) % N; sceneT = 0; }
  if (pv && !prevP) { sceneI = (sceneI + N - 1) % N; sceneT = 0; }
  prevN = n; prevP = pv;

  Pose p; Fx f;
  scene(sceneI, sceneT, p, f);
  float k = 1 - expf(-dt * 10);
  float* c = (float*)&cur;
  const float* g = (const float*)&p.e;
  for (int i = 0; i < N_EASED; i++) c[i] += (g[i] - c[i]) * k;
  p.e = cur;
  clockA += dt * f.clockSpd;

  if (f.confetti && !confettiOn) spawnConfetti();
  confettiOn = f.confetti;
  for (auto& b : bits) { b.vy += 120 * dt; b.x += b.vx * dt; b.y += b.vy * dt; if (confettiOn && b.y > 64) b = {64.0f + random(-20, 21), 30.0f, (float)random(-60, 61), (float)random(-90, -30)}; }

  oled.clearDisplay();
  // room: wall clock, mail, desk
  drawClock(116, 10, clockA);
  drawMail(f.mails);
  oled.drawFastHLine(0, DESK_Y, W, WH);
  for (int x = 6; x < W; x += 24) oled.drawFastHLine(x, DESK_Y + 5, 10, WH);    // desk grain
  // plant on the left
  oled.drawRect(14, DESK_Y - 7, 8, 7, WH);
  for (int i = 0; i < 3; i++) {
    float sway = 1.2f * sinf(T * 1.5f + i);
    oled.drawLine(18, DESK_Y - 7, 13 + i * 5 + lroundf(sway), DESK_Y - 15 - (i == 1) * 3, WH);
  }

  drawGirl(p);
  oled.fillRect(0, DESK_Y + 1, W, H - DESK_Y - 1, BK);      // desk front hides her lap
  oled.drawFastHLine(0, DESK_Y, W, WH);
  for (int x = 6; x < W; x += 24) oled.drawFastHLine(x, DESK_Y + 5, 10, WH);
  drawLaptop(laptopShake);
  if (p.mugInHand) drawMug(lroundf(p.e.rhx) - 2, lroundf(p.e.rhy) + 5, mugSteam, mugEmpty);
  else drawMug(98, DESK_Y, mugSteam, mugEmpty);
  // re-draw the right hand over the mug when holding it
  if (p.mugInHand) outlined([&](float g, uint16_t cc) { oled.fillCircle(lroundf(p.e.rhx), lroundf(p.e.rhy), lroundf(2 + g), cc); });

  if (f.sparks)                                             // key clicks
    for (int i = 0; i < 2; i++) {
      int s = (int)(2.5f * fmaxf(0, sinf(T * (p.typing > 1.5f ? 22 : 13) + i * 2.1f)));
      if (s) star4(i ? 88 : 40, 34 + i * 3, s);
    }
  if (f.fire)                                               // determination flames
    for (int s = -1; s <= 1; s += 2)
      for (int i = 0; i < 3; i++) {
        int x = 64 + s * (24 + i * 4), h = 4 + (int)(3 * fabsf(sinf(T * 9 + i + s)));
        oled.drawLine(x, 30, x - s, 30 - h, WH);
      }
  if (f.dots) for (int i = 0; i < 3; i++) if (fmodf(T * 2, 3) >= i) oled.fillCircle(84 + i * 5, 6, 1, WH);
  if (f.sigh) { float q = fmodf(T * 0.8f, 1); oled.drawCircle(lroundf(HX - 8 - q * 10), lroundf(HY + 9 - q * 4), 2 + (int)(q * 3), WH); }
  if (f.zzz) for (int i = 0; i < 3; i++) { float q = fmodf(T * 0.4f + i / 3.0f, 1); oled.setCursor(76 + q * 10, 30 - q * 22); oled.print('z'); }
  if (showLoad) drawLoading(84, 20, loadPct, sceneT);
  for (int i = 0; i < nPops; i++) drawPopup(pops[i], pops[i].t0 < 0 ? 99 : sceneT);
  if (confettiOn) for (auto& b : bits) oled.fillRect(lroundf(b.x), lroundf(b.y), 2, 1 + ((int)(b.x) & 1), WH);
  if (f.say) bubble(f.sayX, f.sayY, f.say, lroundf(HX));
  oled.display();
}
