/*
  COMMUTE - a 3-minute trip to the office: walk, auto-rickshaw, metro, walk.
  ESP32-C3 + 0.96" SSD1306 OLED + 2x TTP223 touch
  Wiring: OLED SDA -> GPIO8, SCL -> GPIO9   TOUCH1 (NEXT) -> GPIO3   TOUCH2 (PREV) -> GPIO4

   0:00 Leaves home, waves to her cat     0:12 Walks down the street with music
   0:28 Hails an auto                     0:40 Auto ride: bumps, honks, red light
   1:02 Pays the driver at the metro      1:14 Ticket gate + escalator
   1:28 Platform, train arrives           1:42 Inside the metro, crowd at a stop
   2:06 Gets off, train leaves            2:18 Late! Runs through downtown
   2:36 Office doors - just in time       2:48 At her desk 9:00 "phew"
  Circle-iris transitions, commute clock 8:30 -> 9:00. Touch skips scenes.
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
Adafruit_SSD1306 oled(W, H, &Wire, -1, I2C_HZ, I2C_HZ);

struct V { float x, y; };
enum Arm  { A_SWING, A_WAVE, A_PHONE, A_STRAP, A_WATCH, A_FORWARD, A_RAIL, A_WIPE, A_TYPE };
enum Eye  { E_OPEN, E_HAPPY, E_WIDE, E_HALF };
enum Mth  { M_SMILE, M_FLAT, M_O, M_OPEN };
struct Girl {
  float x, gy, ph, amt;      // feet position, walk phase, walk amount (0 stand .. 1 walk .. 1.6 run)
  uint8_t arm; bool sit; float seatY, lean, blow;
  uint8_t eye, mouth; bool sweat, music, legsHidden;
  V strap;
};

// ---------- helpers ----------
float T = 0;
float sm(float k) { k = constrain(k, 0.0f, 1.0f); return k * k * (3 - 2 * k); }
float mixf(float a, float b, float k) { return a + (b - a) * k; }
float pmod(float a, float m) { float r = fmodf(a, m); return r < 0 ? r + m : r; }
int hsh(int i) { i = (i << 13) ^ i; return (i * (i * i * 15731 + 789221) + 1376312589) & 0x7fffffff; }
void star4(int x, int y, int s) { oled.drawFastHLine(x - s, y, 2 * s + 1, WH); oled.drawFastVLine(x, y - s, 2 * s + 1, WH); }
void cap(V a, V b, float r, uint16_t c) {
  int n = max(1, (int)hypotf(b.x - a.x, b.y - a.y));
  for (int i = 0; i <= n; i++) oled.fillCircle(lroundf(mixf(a.x, b.x, (float)i / n)), lroundf(mixf(a.y, b.y, (float)i / n)), (int)lroundf(r), c);
}
template <class F> void outlined(F f) { f(1.0f, BK); f(0.0f, WH); }
template <class F> void inverted(F f) { f(1.0f, WH); f(0.0f, BK); }
void bubble(int x, int y, const char* s, int tailX) {
  int w = strlen(s) * 6 + 5;
  x = constrain(x, 0, W - w); y = constrain(y, 0, H - 14);
  oled.fillRoundRect(x, y, w, 11, 3, WH);
  tailX = constrain(tailX, x + 3, x + w - 3);
  oled.fillTriangle(tailX - 2, y + 10, tailX + 2, y + 10, tailX, y + 13, WH);
  oled.setTextColor(BK); oled.setCursor(x + 3, y + 2); oled.print(s); oled.setTextColor(WH);
}
void textAt(int x, int y, const char* s, bool inv = false) {
  if (inv) { oled.fillRect(x - 1, y - 1, strlen(s) * 6 + 1, 9, WH); oled.setTextColor(BK); }
  oled.setCursor(x, y); oled.print(s); oled.setTextColor(WH);
}

// 2-bone IK. forward=true bends the joint toward +x (knees), false toward -x (elbows)
V joint(V a, V b, float L1, float L2, bool forward) {
  float dx = b.x - a.x, dy = b.y - a.y, d0 = fmaxf(0.01f, hypotf(dx, dy)), d = constrain(d0, 0.5f, L1 + L2 - 0.01f);
  float k = (L1 * L1 - L2 * L2 + d * d) / (2 * d), h = sqrtf(fmaxf(0, L1 * L1 - k * k));
  float ux = dx / d0, uy = dy / d0;
  V p = {a.x + ux * k, a.y + uy * k};
  V j1 = {p.x - uy * h, p.y + ux * h}, j2 = {p.x + uy * h, p.y - ux * h};
  return (j1.x > j2.x) == forward ? j1 : j2;
}

// ---------- the girl (side view, facing right) ----------
// 3/4 head: '#' skin / white rim, 'o' hair + eyes, '.' clear. Eyes/mouth are re-drawn per expression.
const char* const HEAD[15] = {
  "....#######....",
  "..##ooooooo##..",
  ".#ooooooooooo#.",
  "#ooooooooooooo#",
  "#oooooooooooooo",
  "#oooooooo#oo###",
  "#ooooooo#######",
  "#ooooo##oo##oo#",
  "#ooooo##oo##oo#",
  "#oooo##########",
  "#oooo##########",
  ".#ooo#########.",
  ".#oooo#######..",
  "..#oooo####....",
  "...####........",
};
V girlHead, girlHand;
void drawGirl(const Girl& g) {
  float run = fminf(g.amt, 1.6f);
  float bob = g.sit ? 0 : -fabsf(sinf(g.ph)) * 1.2f * run;
  V hip = g.sit ? V{g.x, g.seatY} : V{g.x - 1, g.gy - 10 + bob};
  V sh = {hip.x + 1 + g.lean * 0.5f, hip.y - 9};
  V hd = {sh.x + 1 + g.lean * 0.5f, sh.y - 6.5f};
  girlHead = hd;

  auto foot = [&](int i) -> V {
    if (g.sit) return {g.x + 7 - i * 2, g.gy};
    float p = g.ph + i * PI;
    return {hip.x + 4.5f * sinf(p) * run, g.gy - 2.6f * fmaxf(0, cosf(p)) * run};
  };
  auto drawLeg = [&](int i) {
    if (g.legsHidden) return;
    V h = {hip.x - i * 1.5f, hip.y + 1}, f = foot(i);
    V k = g.sit ? V{f.x, hip.y} : joint(h, f, 5.3f, 5.3f, true);
    outlined([&](float gg, uint16_t c) { cap(h, k, 1.5f + gg, c); cap(k, f, 1 + gg, c); cap(f, {f.x + 2, f.y}, 1 + gg, c); });
  };
  auto swingHand = [&](int i) -> V {
    if (g.sit) return {sh.x + 5, sh.y + 7};
    float p = g.ph + i * PI;
    return {sh.x - 3.5f * sinf(p) * run, sh.y + 8.5f - fabsf(sinf(p)) * run};
  };
  auto drawArm = [&](V s, V hnd, bool elbowFwd = false) {
    V e = joint(s, hnd, 5, 5, elbowFwd);
    outlined([&](float gg, uint16_t c) { cap(s, e, 1.5f + gg, c); cap(e, hnd, 1 + gg, c); oled.fillCircle(lroundf(hnd.x), lroundf(hnd.y), lroundf(1.5f + gg), c); });
  };

  // far arm + far leg
  drawArm({sh.x - 1, sh.y}, swingHand(1));
  drawLeg(1);
  // shoulder bag
  outlined([&](float gg, uint16_t c) { oled.fillRect(lroundf(hip.x - 8 - gg), lroundf(hip.y - 7 - gg), lroundf(5 + 2 * gg), lroundf(6 + 2 * gg), c); });
  // torso + skirt
  outlined([&](float gg, uint16_t c) {
    cap(sh, {hip.x, hip.y - 2}, 3 + gg, c);
    if (g.sit) cap({hip.x, hip.y}, {hip.x + 6, hip.y}, 3 + gg, c);
    else if (!g.legsHidden) oled.fillTriangle(lroundf(hip.x), lroundf(hip.y - 5 - gg), lroundf(hip.x - 5 - gg), lroundf(hip.y + 3 + gg), lroundf(hip.x + 5 + gg), lroundf(hip.y + 3 + gg), c);
  });
  oled.drawLine(lroundf(sh.x + 1), lroundf(sh.y - 1), lroundf(hip.x - 4), lroundf(hip.y - 5), BK);   // bag strap
  drawLeg(0);

  // near arm
  V s0 = {sh.x + 1, sh.y}, hand;
  switch (g.arm) {
    case A_WAVE:    hand = {sh.x + 9 + 1.5f * sinf(T * 10), sh.y - 6}; break;   // in front of the face, not across it
    case A_PHONE:   hand = {hd.x + 6, hd.y + 4}; break;
    case A_STRAP:   hand = g.strap; break;
    case A_WATCH:   hand = {sh.x + 7, sh.y + 1}; break;
    case A_FORWARD: hand = {sh.x + 9, sh.y + 2}; break;
    case A_RAIL:    hand = {sh.x + 7, sh.y + 6}; break;
    case A_WIPE:    hand = {hd.x + 1 + 2 * sinf(T * 8), hd.y - 5}; break;
    case A_TYPE:    hand = {sh.x + 9, sh.y + 5 - ((int)(T * 12) & 1)}; break;
    default:        hand = swingHand(0);
  }
  float d = hypotf(hand.x - s0.x, hand.y - s0.y);
  if (d > 10) hand = {s0.x + (hand.x - s0.x) * 10 / d, s0.y + (hand.y - s0.y) * 10 / d};
  girlHand = hand;
  if (g.arm == A_WAVE) drawArm(s0, hand, true);                     // waving arm sits behind the head

  // ponytail (behind the head), then the pixel-art head
  float sw = sinf(g.ph * 2) * 1.5f * run;
  inverted([&](float gg, uint16_t c) { cap({hd.x - 6, hd.y - 3}, {hd.x - 10 - g.blow * 3, hd.y + 2 - g.blow * 3 + sw}, 1.5f + gg, c); });
  int hx = lroundf(hd.x) - 7, hy = lroundf(hd.y) - 7;
  for (int r = 0; r < 15; r++)
    for (int c = 0; c < 15; c++) {
      char ch = HEAD[r][c];
      if (ch != '.') oled.drawPixel(hx + c, hy + r, ch == '#' ? WH : BK);
    }
  oled.drawPixel(hx + 1, hy + 4, WH);                                 // hair tie
  if (g.music) { oled.drawPixel(hx + 5, hy + 8, WH); oled.drawLine(hx + 5, hy + 9, lroundf(sh.x + 2), lroundf(sh.y + 5), WH); }

  // eyes: near eye at (8,7), far eye at (12,7), each 2x2 in the sprite
  uint8_t eye = g.eye;
  if (eye == E_OPEN && fmodf(T, 3.3f) < 0.12f) eye = E_HALF;
  for (int k = 0; k < 2; k++) {
    int ex = hx + (k ? 12 : 8), ey = hy + 7;
    switch (eye) {
      case E_HALF:  oled.fillRect(ex, ey, 2, 2, WH); oled.drawFastHLine(ex, ey + 1, 2, BK); break;     // closed line
      case E_HAPPY: oled.fillRect(ex, ey, 2, 2, WH); oled.drawFastHLine(ex, ey, 2, BK); oled.drawPixel(ex - (k ? 0 : 0), ey + 1, BK); oled.drawPixel(ex + 1, ey + 1, WH); break;
      case E_WIDE:  oled.fillRect(ex, ey - 1, 2, 3, BK); oled.drawPixel(ex, ey - 1, WH); break;          // big + shine
      default: break;                                                                                      // open: as drawn
    }
  }
  // mouth
  switch (g.mouth) {
    case M_SMILE: oled.drawPixel(hx + 10, hy + 10, BK); oled.drawPixel(hx + 11, hy + 10, BK); oled.drawPixel(hx + 12, hy + 9, BK); break;
    case M_FLAT:  oled.drawFastHLine(hx + 10, hy + 10, 2, BK); break;
    case M_O:     oled.drawPixel(hx + 11, hy + 10, BK); break;
    case M_OPEN:  oled.fillRect(hx + 10, hy + 10, 2, 2, BK); break;
  }
  if (g.sweat) { int sx = lroundf(hd.x + 1), sy = lroundf(hd.y - 9 + fmodf(T * 6, 4)); oled.fillCircle(sx, sy, 1, WH); oled.drawPixel(sx, sy - 2, WH); }

  if (g.arm != A_WAVE) drawArm(s0, hand);
  if (g.arm == A_PHONE) { oled.fillRect(lroundf(hand.x) - 1, lroundf(hand.y) - 5, 4, 7, BK); oled.drawRect(lroundf(hand.x), lroundf(hand.y) - 4, 3, 5, WH); }
  if (g.arm == A_WATCH) oled.drawPixel(lroundf(hand.x), lroundf(hand.y - 1), BK);
}

// ---------- scenery ----------
void sun(int x, int y) {
  oled.drawCircle(x, y, 5, WH);
  for (int i = 0; i < 8; i++) { float a = i * PI / 4 + T * 0.5f; oled.drawLine(x + lroundf(cosf(a) * 7), y + lroundf(sinf(a) * 7), x + lroundf(cosf(a) * 9), y + lroundf(sinf(a) * 9), WH); }
}
void clouds(float scroll, int y0) {
  for (int i = 0; i < 3; i++) {
    int x = lroundf(pmod(i * 50 - scroll * 0.1f, 160)) - 16, y = y0 + (i & 1) * 5;
    oled.drawCircle(x + 4, y + 3, 3, WH); oled.drawCircle(x + 9, y + 2, 4, WH); oled.drawCircle(x + 14, y + 3, 3, WH);
    oled.fillRect(x + 2, y + 2, 14, 4, BK); oled.drawFastHLine(x + 1, y + 6, 17, WH);
  }
}
void birds(float t, int y0) {
  for (int i = 0; i < 2; i++) {
    int x = lroundf(pmod(t * 12 + i * 70, 170)) - 20, y = y0 + i * 5 + lroundf(2 * sinf(t + i));
    int f = (fmodf(t * 6 + i, 2) < 1) ? -2 : 1;
    oled.drawLine(x - 3, y + f, x, y, WH); oled.drawLine(x, y, x + 3, y + f, WH);
  }
}
void sidewalk(float scroll, int gy) {
  oled.drawFastHLine(0, gy + 1, W, WH);
  for (int i = 0; i < 11; i++) { int x = lroundf(pmod(i * 14 - scroll, 154)) - 14; oled.drawFastVLine(x, gy + 2, 3, WH); }
  oled.drawFastHLine(0, gy + 5, W, WH);
}
void road(float scroll, int y) {
  oled.drawFastHLine(0, y, W, WH);
  for (int i = 0; i < 9; i++) { int x = lroundf(pmod(i * 18 - scroll, 162)) - 18; oled.drawFastHLine(x, y + 2 + (H - y) / 2, 9, WH); }
}
void lamp(int x, int gy) {
  oled.drawFastVLine(x, gy - 30, 30, WH);
  oled.drawLine(x, gy - 30, x + 5, gy - 32, WH);
  oled.fillRoundRect(x + 4, gy - 32, 5, 3, 1, WH);
}
void tree(int x, int gy, int s) {
  oled.drawFastVLine(x, gy - 10, 10, WH); oled.drawFastVLine(x + 1, gy - 10, 10, WH);
  oled.fillCircle(x, gy - 14 - s, 6 + s, BK);
  oled.drawCircle(x, gy - 14 - s, 6 + s, WH); oled.drawCircle(x - 4, gy - 11 - s, 4, WH); oled.drawCircle(x + 5, gy - 12 - s, 4, WH);
  oled.fillCircle(x, gy - 13 - s, 5 + s, BK);
  for (int i = 0; i < 4; i++) oled.drawPixel(x - 3 + i * 2, gy - 15 - s + (i & 1) * 3, WH);
}
void house(int x, int gy, int h, int seed) {
  oled.fillRect(x, gy - h, 30, h, BK);
  oled.drawRect(x, gy - h, 30, h + 1, WH);
  oled.fillTriangle(x - 3, gy - h, x + 33, gy - h, x + 15, gy - h - 10, BK);
  oled.drawLine(x - 3, gy - h, x + 15, gy - h - 10, WH); oled.drawLine(x + 15, gy - h - 10, x + 33, gy - h, WH);
  oled.drawRect(x + 4, gy - h + 4, 8, 7, WH); oled.drawFastVLine(x + 8, gy - h + 4, 7, WH);
  oled.drawRect(x + 18, gy - 10, 7, 11, WH);
  if (seed & 1) oled.fillRect(x + 5, gy - h + 5, 3, 2, WH);   // lit window
}
void skyline(float scroll, int base) {      // far buildings with dotted windows
  for (int i = -1; i < 9; i++) {
    int idx = (int)floorf(scroll * 0.25f / 18) + i;
    int x = lroundf(idx * 18 - scroll * 0.25f), h = 14 + hsh(idx) % 18, w = 14;
    oled.drawRect(x, base - h, w, h + 1, WH);
    for (int y = base - h + 3; y < base - 2; y += 4) for (int xx = x + 3; xx < x + w - 2; xx += 4) oled.drawPixel(xx, y, WH);
  }
}
void shops(float scroll, int gy) {         // street-level shops with awnings
  static const char* const names[] = {"TEA", "CAFE", "BANK", "SHOP", "FOOD"};
  for (int i = -1; i < 4; i++) {
    int idx = (int)floorf(scroll * 0.7f / 44) + i;
    int x = lroundf(idx * 44 - scroll * 0.7f), h = 22 + hsh(idx) % 6;
    oled.fillRect(x, gy - h, 40, h, BK);
    oled.drawRect(x, gy - h, 40, h + 1, WH);
    for (int k = 0; k < 8; k++) oled.drawLine(x + k * 5, gy - h + 8, x + k * 5 + 2, gy - h + 11, WH);   // awning zigzag
    oled.drawFastHLine(x, gy - h + 8, 40, WH);
    textAt(x + 4, gy - h + 1, names[hsh(idx + 7) % 5]);
    oled.drawRect(x + 6, gy - 9, 10, 10, WH); oled.drawRect(x + 22, gy - 11, 13, 7, WH);
  }
}
void offices(float scroll, int gy) {       // tall office towers
  for (int i = -1; i < 4; i++) {
    int idx = (int)floorf(scroll * 0.6f / 40) + i;
    int x = lroundf(idx * 40 - scroll * 0.6f), h = 40 + hsh(idx) % 14;
    oled.fillRect(x, gy - h, 34, h, BK);
    oled.drawRect(x, gy - h, 34, h + 1, WH);
    for (int y = gy - h + 4; y < gy - 6; y += 6) for (int xx = x + 3; xx < x + 31; xx += 6) oled.drawRect(xx, y, 3, 3, WH);
  }
}
void wheel(int x, int y, int r, float a) {
  oled.fillCircle(x, y, r + 1, BK); oled.drawCircle(x, y, r, WH);
  for (int i = 0; i < 2; i++) { float b = a + i * PI / 2; oled.drawLine(x - lroundf(cosf(b) * (r - 1)), y - lroundf(sinf(b) * (r - 1)), x + lroundf(cosf(b) * (r - 1)), y + lroundf(sinf(b) * (r - 1)), WH); }
}
void car(int x, int gy, float wa) {
  outlined([&](float g, uint16_t c) {
    oled.fillRoundRect(lroundf(x - g), lroundf(gy - 11 - g), lroundf(30 + 2 * g), lroundf(8 + 2 * g), 3, c);
    oled.fillRoundRect(lroundf(x + 6 - g), lroundf(gy - 17 - g), lroundf(16 + 2 * g), lroundf(8 + 2 * g), 3, c);
  });
  oled.fillRect(x + 8, gy - 15, 5, 4, BK); oled.fillRect(x + 15, gy - 15, 5, 4, BK);
  wheel(x + 6, gy - 3, 3, wa); wheel(x + 24, gy - 3, 3, wa);
}
void bus(int x, int gy, float wa) {
  oled.fillRoundRect(x - 1, gy - 27, 72, 25, 4, BK);
  oled.drawRoundRect(x, gy - 26, 70, 23, 4, WH);
  for (int i = 0; i < 7; i++) oled.drawRect(x + 4 + i * 9, gy - 22, 7, 7, WH);
  oled.drawFastHLine(x, gy - 12, 70, WH);
  wheel(x + 12, gy - 3, 4, wa); wheel(x + 56, gy - 3, 4, wa);
}
// auto-rickshaw, (ax, gy) = centre / road line
void drawAuto(float ax, float gy, float wa, float bounce, const Girl* rider, bool driver = true) {
  float y = gy - bounce;
  wheel(lroundf(ax - 13), lroundf(gy - 4), 4, wa);
  oled.fillRect(lroundf(ax - 20), lroundf(y - 33), 32, 18, BK);                  // cabin interior
  if (rider) drawGirl(*rider);
  if (driver) {
    outlined([&](float g, uint16_t c) { oled.fillCircle(lroundf(ax + 7), lroundf(y - 25), lroundf(3 + g), c); });
    oled.fillRect(lroundf(ax + 4), lroundf(y - 29), 7, 2, BK); oled.drawPixel(lroundf(ax + 9), lroundf(y - 25), BK);
  }
  outlined([&](float g, uint16_t c) {
    oled.fillRoundRect(lroundf(ax - 22 - g), lroundf(y - 16 - g), lroundf(36 + 2 * g), lroundf(10 + 2 * g), 3, c);   // body
    oled.fillRoundRect(lroundf(ax + 10 - g), lroundf(y - 22 - g), lroundf(12 + 2 * g), lroundf(16 + 2 * g), 4, c);   // nose
  });
  oled.drawFastHLine(lroundf(ax - 20), lroundf(y - 12), 30, BK);
  oled.fillCircle(lroundf(ax + 19), lroundf(y - 17), 1, BK);                    // headlight
  inverted([&](float g, uint16_t c) {
    oled.fillRoundRect(lroundf(ax - 24 - g), lroundf(y - 38 - g), lroundf(40 + 2 * g), lroundf(6 + 2 * g), 3, c);   // canopy
    oled.fillRoundRect(lroundf(ax - 24 - g), lroundf(y - 36 - g), lroundf(5 + 2 * g), lroundf(22 + 2 * g), 2, c);   // back
  });
  outlined([&](float g, uint16_t c) { cap({ax + 12, y - 33}, {ax + 17, y - 21}, 1 + g, c); });
  wheel(lroundf(ax + 15), lroundf(gy - 4), 4, wa);
}
void signal(int x, int gy, bool red) {
  oled.drawFastVLine(x, gy - 34, 34, WH);
  oled.fillRoundRect(x - 4, gy - 46, 9, 18, 2, BK);
  oled.drawRoundRect(x - 4, gy - 46, 9, 18, 2, WH);
  oled.drawCircle(x, gy - 42, 2, WH); oled.drawCircle(x, gy - 32, 2, WH);
  if (red) oled.fillCircle(x, gy - 42, 2, WH); else oled.fillCircle(x, gy - 32, 2, WH);
}
// metro train side view; x0 = left end of the front car, front faces left
void train(float x0, int top, int cars, float doorOpen) {
  for (int c = 0; c < cars; c++) {
    int x = lroundf(x0 + c * 72);
    if (x > W + 4 || x + 70 < -4) continue;
    int r = c == 0 ? 8 : 2;
    oled.fillRoundRect(x, top, 70, 26, r, BK);
    oled.drawRoundRect(x, top, 70, 26, r, WH);
    oled.drawFastHLine(x + 1, top + 18, 68, WH);                            // stripe
    if (c == 0) { oled.drawRoundRect(x + 3, top + 4, 9, 10, 3, WH); oled.drawLine(x + 5, top + 11, x + 9, top + 6, WH); }
    for (int k = 0; k < 2; k++) {                                           // windows
      int wx = x + 16 + k * 36;
      if (wx + 12 > x + 69) continue;
      oled.drawRoundRect(wx, top + 5, 12, 8, 2, WH);
      oled.drawPixel(wx + 3, top + 7, WH);
    }
    int dx = x + 44, o = lroundf(doorOpen * 5);                             // double door
    oled.fillRect(dx - 6 - o, top + 2, 12 + 2 * o, 23, BK);
    oled.drawRect(dx - 5 - o, top + 3, 5, 22, WH); oled.drawRect(dx + o, top + 3, 5, 22, WH);
    oled.drawRect(dx - 4 - o, top + 5, 3, 6, WH); oled.drawRect(dx + 1 + o, top + 5, 3, 6, WH);
    oled.drawCircle(x + 12, top + 27, 2, WH); oled.drawCircle(x + 20, top + 27, 2, WH);   // bogies
    oled.drawCircle(x + 52, top + 27, 2, WH); oled.drawCircle(x + 60, top + 27, 2, WH);
    if (c > 0) oled.drawFastHLine(x - 2, top + 20, 2, WH);                  // coupler
  }
}
void person(int x, int gy, int h, bool armUp, int facing) {   // outline-style passenger
  oled.drawCircle(x, gy - h + 4, 4, WH);
  oled.drawRoundRect(x - 4, gy - h + 9, 9, h - 9, 3, WH);
  if (armUp) oled.drawLine(x + 2 * facing, gy - h + 10, x + 3 * facing, gy - h - 2, WH);
}

// ---------- iris transition ----------
void iris(float u, float dur) {
  float r = 999;
  if (u < 0.45f) r = sm(u / 0.45f) * 75;
  else if (dur - u < 0.45f) r = sm((dur - u) / 0.45f) * 75;
  if (r >= 74) return;
  for (int y = 0; y < H; y++) {
    float dy = y - 32;
    if (fabsf(dy) >= r) { oled.drawFastHLine(0, y, W, BK); continue; }
    int dx = lroundf(sqrtf(r * r - dy * dy));
    oled.drawFastHLine(0, y, max(0, 64 - dx), BK);
    oled.drawFastHLine(64 + dx, y, W, BK);
  }
}

void hudClock(int mins) {
  char b[6]; snprintf(b, sizeof b, "%d:%02d", 8 + mins / 60, mins % 60);
  oled.fillRect(W - 37, 0, 37, 10, BK);
  oled.drawCircle(W - 33, 4, 3, WH); oled.drawLine(W - 33, 4, W - 33, 2, WH); oled.drawLine(W - 33, 4, W - 32, 4, WH);
  oled.setCursor(W - 28, 1); oled.print(b);
}

// ---------- scenes ----------
const float DUR[] = {12, 16, 12, 22, 12, 14, 14, 24, 12, 18, 12, 12};   // = 180 s
const int N_SCENES = sizeof(DUR) / sizeof(*DUR);
int sceneI = 0;
float sceneT = 0, totalT = 0;

Girl girlBase(float x, float gy) {
  Girl g;
  g.x = x; g.gy = gy; g.ph = 0; g.amt = 0; g.arm = A_SWING; g.sit = false; g.seatY = 0; g.lean = 0; g.blow = 0;
  g.eye = E_OPEN; g.mouth = M_SMILE; g.sweat = false; g.music = false; g.legsHidden = false; g.strap = {0, 0};
  return g;
}
const float WALK_PH = 0.42f;   // walk phase per pixel travelled (keeps feet from sliding)

void scHome(float u) {
  const int GY = 56;
  sun(112, 12); clouds(T * 20, 6); birds(T, 14);
  // house + cat in the window + chimney smoke
  house(4, GY, 26, 0);
  oled.fillRect(48, GY - 34, 30, 0, BK);
  int door = 22;
  bool open = u > 0.4f && u < 2.2f;
  if (open) oled.fillRect(door, GY - 10, 7, 11, BK), oled.drawFastVLine(door, GY - 10, 11, WH);
  // cat
  int cx = 12, cy = GY - 20;
  oled.fillCircle(cx, cy, 2, WH); oled.fillTriangle(cx - 2, cy - 1, cx - 1, cy - 4, cx, cy - 1, WH); oled.fillTriangle(cx, cy - 1, cx + 1, cy - 4, cx + 2, cy - 1, WH);
  oled.drawPixel(cx - 1, cy, BK); oled.drawPixel(cx + 1, cy, BK);
  if (u > 2 && u < 4.5f) oled.drawLine(cx + 2, cy + 1, cx + 3 + lroundf(sinf(T * 10)), cy - 2, WH);   // cat waves back
  for (int i = 0; i < 3; i++) { float q = pmod(T * 0.5f + i / 3.0f, 1); oled.drawCircle(lroundf(28 + q * 6), lroundf(GY - 40 - q * 12), 1 + lroundf(q * 2), WH); }
  oled.drawRect(26, GY - 40, 4, 6, WH);
  tree(92, GY, 2);
  sidewalk(0, GY);

  Girl g = girlBase(26, GY);
  if (u < 2.2f) { g.x = 26 + sm((u - 0.6f) / 1.4f) * 10; g.amt = u > 0.6f ? 1 : 0; g.ph = g.x * WALK_PH; }
  else if (u < 4.5f) { g.x = 36; g.arm = A_WAVE; g.eye = E_HAPPY; }
  else if (u < 6.8f) { g.x = 36; g.arm = A_WATCH; g.eye = E_WIDE; g.mouth = M_O; }
  else { g.x = 36 + (u - 6.8f) * 22; g.amt = 1; g.ph = g.x * WALK_PH; }
  if (u >= 2.2f || u < 0.6f) g.ph = g.x * WALK_PH;
  drawGirl(g);
  if (u > 2.4f && u < 4.4f) bubble(lroundf(g.x) - 6, 6, "bye!", lroundf(g.x) + 2);
  if (u > 4.8f && u < 6.8f) bubble(lroundf(g.x) - 6, 6, "late!", lroundf(g.x) + 2);
}

void scWalk(float u) {
  const int GY = 56;
  float scroll = u * 22;
  sun(112, 12); clouds(scroll, 4); birds(T, 12);
  for (int i = -1; i < 5; i++) {                                 // houses + trees, mid layer
    int idx = (int)floorf(scroll * 0.6f / 52) + i;
    int x = lroundf(idx * 52 - scroll * 0.6f);
    house(x, GY - 2, 20 + hsh(idx) % 8, hsh(idx + 3));
    tree(x + 44, GY - 2, hsh(idx) % 3);
  }
  for (int i = 0; i < 3; i++) lamp(lroundf(pmod(i * 64 - scroll, 192)) - 32, GY);
  sidewalk(scroll, GY);
  // a little dog trots by the other way
  if (u > 6 && u < 13) {
    float dx = 140 - (u - 6) * 30;
    int x = lroundf(dx), y = GY;
    outlined([&](float g, uint16_t c) { oled.fillRoundRect(lroundf(x - g), lroundf(y - 7 - g), lroundf(9 + 2 * g), lroundf(4 + 2 * g), 2, c); oled.fillCircle(x, lroundf(y - 8), lroundf(2 + g), c); });
    bool st = fmodf(u * 8, 2) < 1;
    oled.drawFastVLine(x + 1, y - 3, 3, WH); oled.drawFastVLine(x + 7, y - 3, 3, WH);
    oled.drawPixel(x + (st ? 2 : 0), y, WH); oled.drawPixel(x + (st ? 6 : 8), y, WH);
    oled.drawLine(x + 9, y - 6, x + 11, y - 9 + (st ? 1 : 0), WH);   // wagging tail
    oled.drawPixel(x - 1, y - 9, BK);
  }
  Girl g = girlBase(50, GY);
  g.amt = 1; g.ph = scroll * WALK_PH; g.music = true;
  g.eye = (u > 8 && u < 11) ? E_HAPPY : E_OPEN;
  drawGirl(g);
  for (int i = 0; i < 2; i++) {                                  // music notes
    float q = pmod(T * 0.6f + i * 0.5f, 1);
    int x = lroundf(girlHead.x - 8 - q * 10 + 2 * sinf(T * 4 + i)), y = lroundf(girlHead.y - 6 - q * 16);
    oled.fillCircle(x, y, 1, WH); oled.drawFastVLine(x + 1, y - 5, 5, WH); oled.drawLine(x + 1, y - 5, x + 3, y - 3, WH);
  }
}

void scHail(float u) {
  const int GY = 44, RY = 60;
  skyline(u * 4, GY - 10); clouds(u * 4, 2);
  sidewalk(0, GY);
  road(0, GY + 6);
  lamp(110, GY);
  // traffic: a car passes, then the auto pulls up
  if (u < 5) car(lroundf(-34 + u * 50), RY, u * 12);
  float ax;
  if (u < 7) ax = mixf(-30, 62, sm((u - 3) / 4));
  else if (u < 9.5f) ax = 62;
  else ax = 62 + (u - 9.5f) * (u - 9.5f) * 14;
  float wa = ax * 0.25f;
  Girl rider = girlBase(ax - 8, RY);
  rider.sit = true; rider.legsHidden = true; rider.seatY = RY - 10; rider.blow = u > 9.5f ? 0.6f : 0;
  bool inAuto = u > 8.7f;
  Girl g = girlBase(42, GY);
  if (u < 7) { g.arm = (u > 1 && u < 6) ? A_WAVE : A_SWING; g.eye = u > 6 ? E_HAPPY : E_OPEN; g.mouth = u > 1 && u < 4 ? M_OPEN : M_SMILE; }
  else if (u < 8.7f) { g.x = 42 + (u - 7) * 6; g.amt = 1; g.ph = g.x * WALK_PH; }
  if (u > 3) drawAuto(ax, RY, wa, (u > 9.5f) ? fabsf(sinf(u * 9)) : 0, inAuto ? &rider : nullptr);
  if (!inAuto) drawGirl(g);
  if (u > 1.2f && u < 3.5f) bubble(20, 8, "AUTO!", 46);
}

float autoScroll = 0;
void scAuto(float u, float dt) {
  const int RY = 60;
  // speed profile: go, slow for red light, go
  float spd = 60;
  if (u > 9 && u < 10.5f) spd = mixf(60, 0, (u - 9) / 1.5f);
  else if (u >= 10.5f && u < 13.5f) spd = 0;
  else if (u >= 13.5f && u < 15.5f) spd = mixf(0, 60, (u - 13.5f) / 2);
  if (u < 0.05f) autoScroll = 0;
  autoScroll += spd * dt;
  float s = autoScroll;
  clouds(s, 2); skyline(s, 46);
  for (int i = 0; i < 3; i++) tree(lroundf(pmod(i * 60 + 30 - s * 0.8f, 180)) - 30, 46, i & 1);
  road(s, 46);
  for (int i = 0; i < 2; i++) lamp(lroundf(pmod(i * 90 - s * 1.2f, 180)) - 30, 46);
  // red light pole drives in and stops beside the auto
  if (u > 7 && u < 17) {
        float px = mixf(150, 96, sm((u - 7) / 3.5f));
    if (u > 13.5f) px = 96 - (u - 13.5f) * (u - 13.5f) * 18;
    signal(lroundf(px), 46, u < 13);
  }
  if (u > 15 && u < 21) bus(lroundf(-80 + (u - 15) * 34), 52, u * 10);   // bus overtakes in the far lane
  bool bump = spd > 30 && (fmodf(u, 3.1f) < 0.25f);
  float bounce = spd > 1 ? (bump ? 2.5f * sinf(fmodf(u, 3.1f) / 0.25f * PI) : 0.6f * fabsf(sinf(u * 14))) : 0;
  Girl rider = girlBase(50, RY);
  rider.sit = true; rider.legsHidden = true; rider.seatY = RY - 10 - bounce; rider.blow = spd / 60;
  rider.arm = (u > 10.5f && u < 13.5f) ? A_PHONE : A_SWING;
  rider.eye = bump ? E_WIDE : (u > 18 ? E_HAPPY : E_OPEN);
  rider.mouth = bump ? M_O : M_SMILE;
  drawAuto(58, RY, s * 0.25f, bounce, &rider);
  if ((u > 4 && u < 5.6f) || (u > 16 && u < 17.4f)) bubble(64, 13, "beep beep", 78);
  if (spd > 30) for (int i = 0; i < 3; i++) oled.drawFastHLine(lroundf(18 - pmod(T * 60 + i * 9, 16)), 30 + i * 6, 6, WH);   // speed lines
}

void scPay(float u) {
  const int RY = 60, GY = 46;
  float s = 600 + sm(u / 3) * 60;
  clouds(s, 2); skyline(s, 30);
  // metro station front
  int sx = lroundf(150 - sm(u / 3) * 90);
  oled.fillRect(sx, 8, 70, 38, BK); oled.drawRect(sx, 8, 70, 39, WH);
  oled.fillRect(sx + 4, 11, 46, 10, WH);
  oled.setTextColor(BK); oled.setCursor(sx + 8, 12); oled.print("METRO"); oled.setTextColor(WH);
  oled.drawCircle(sx + 60, 16, 5, WH); textAt(sx + 58, 13, "M");
  oled.drawRect(sx + 20, 28, 16, 19, WH); oled.drawFastVLine(sx + 28, 28, 19, WH);
  road(s, GY);
  float ax = u < 6 ? 58 : 58 + (u - 6) * (u - 6) * 16;
  Girl rider = girlBase(ax - 8, RY);
  rider.sit = true; rider.legsHidden = true; rider.seatY = RY - 10;
  bool out = u > 3.2f;
  drawAuto(ax, RY, ax * 0.25f, 0, out ? nullptr : &rider);
  if (out) {
    Girl g = girlBase(26, GY);
    if (u < 6) { g.arm = A_FORWARD; g.mouth = M_OPEN; }
    else if (u > 8) { g.x = 26 + (u - 8) * 20; g.amt = 1; g.ph = g.x * WALK_PH; }
    drawGirl(g);
    if (u > 3.6f && u < 5.8f) {
      int cx = lroundf(girlHand.x + 4 + (u - 3.6f) * 4), cy = lroundf(girlHand.y);
      oled.fillCircle(cx, cy, 2, WH); oled.drawPixel(cx, cy, BK);
      if (fmodf(T, 0.4f) < 0.2f) star4(cx + 4, cy - 4, 1);
      bubble(2, 14, "thanks!", 30);
    }
  }
}

void scGate(float u) {
  if (u < 5.5f) {
    const int GY = 58;
    oled.drawFastHLine(0, GY + 1, W, WH);
    for (int i = 0; i < 8; i++) oled.drawFastVLine(i * 18 + 4, GY + 2, 4, WH);   // floor tiles
    oled.drawFastHLine(0, 8, W, WH);
    for (int i = 0; i < 6; i++) { oled.drawFastVLine(i * 24 + 10, 0, 8, WH); oled.fillRect(i * 24 + 6, 8, 9, 2, WH); }   // ceiling lights
    textAt(4, 14, "GATES");
    for (int i = 0; i < 3; i++) {                               // gate cabinets
      int x = 46 + i * 24;
      oled.fillRoundRect(x, GY - 14, 8, 15, 2, BK); oled.drawRoundRect(x, GY - 14, 8, 15, 2, WH);
      oled.drawRect(x + 2, GY - 12, 4, 3, WH);
    }
    bool beep = u > 2.2f && u < 3.2f;
    float flap = sm((u - 2.4f) / 0.4f);
    for (int s = 0; s < 2; s++) {                               // flaps between gate 2 and 3
      int x0 = s ? 94 : 78, len = lroundf(7 * (1 - flap));
      if (s) oled.fillRect(x0 - len, GY - 9, len, 3, WH); else oled.fillRect(x0, GY - 9, len, 3, WH);
    }
    if (beep) { oled.fillRect(72, GY - 12, 4, 3, BK); textAt(84, 24, "beep"); }
    Girl g = girlBase(30, GY);
    if (u < 2.2f) { g.x = mixf(20, 64, u / 2.2f); g.amt = 1; }
    else if (u < 3.2f) { g.x = 64; g.arm = A_FORWARD; }
    else { g.x = 64 + (u - 3.2f) * 26; g.amt = 1; }
    g.ph = g.x * WALK_PH;
    drawGirl(g);
  } else {                                                      // escalator up
    float k = sm((u - 5.5f) / 8.5f);
    float x = mixf(18, 96, k), y = mixf(62, 24, k);
    // belt + rail
    oled.drawLine(0, 70, 128, 10, WH);
    oled.drawLine(0, 56, 128, -4, WH);
    for (int i = 0; i < 14; i++) {                              // moving steps
      float q = pmod(i * 10 + (u - 5.5f) * 10, 140) - 4;
      int sxp = lroundf(q), syp = lroundf(70 - q * 60 / 128.0f);
      oled.drawFastHLine(sxp, syp - 1, 5, WH); oled.drawFastVLine(sxp + 4, syp - 4, 3, WH);
    }
    for (int i = 0; i < 4; i++) oled.drawCircle(20 + i * 30, 6, 2, WH);   // lights
    Girl g = girlBase(x, y - 2);
    g.arm = A_RAIL; g.eye = u > 9 ? E_HALF : E_OPEN; g.mouth = M_FLAT;
    if (u > 10) g.arm = A_PHONE;
    drawGirl(g);
  }
}

float trainX(float u) {       // arriving train, front car's left end
  if (u < 6) return 200;
  if (u < 10) { float k = (u - 6) / 4; return 200 - (200 - 4) * (1 - (1 - k) * (1 - k)); }
  return 4;
}
void platform(int GY) {
  oled.fillRect(0, GY + 1, W, H - GY - 1, BK);
  oled.drawFastHLine(0, GY + 1, W, WH);
  for (int x = 0; x < W; x += 3) oled.drawPixel(x, GY + 3, WH);   // tactile strip
  for (int i = 0; i < 6; i++) oled.drawFastVLine(i * 24 + 8, GY + 5, 3, WH);
}
void scPlatform(float u) {
  const int GY = 56;
  // pillars + display board
  for (int i = 0; i < 3; i++) { int x = 20 + i * 48; oled.drawFastVLine(x, 0, GY, WH); oled.drawFastVLine(x + 5, 0, GY, WH); }
  float tx = trainX(u);
  float door = u > 10.3f ? sm((u - 10.3f) / 0.6f) : 0;
  train(tx, 22, 3, door);
  if (u < 9) {
    oled.fillRect(48, 2, 40, 11, BK); oled.drawRect(48, 2, 40, 11, WH);
    textAt(51, 4, u < 3 ? "2 MIN" : (u < 6 ? "1 MIN" : "NOW"));
  }
  platform(GY);
  Girl g = girlBase(40, GY);
  g.blow = (u > 6 && u < 10) ? 1 : 0;
  if (u < 6) { g.arm = A_PHONE; g.eye = E_HALF; g.mouth = M_FLAT; }
  else if (u < 10.5f) { g.eye = E_WIDE; g.mouth = M_O; }
  else { g.x = mixf(40, 46, sm((u - 11) / 1.5f)); g.amt = u > 11 && u < 12.5f ? 1 : 0; g.ph = g.x * WALK_PH; g.eye = E_HAPPY; }
  drawGirl(g);
  if (u > 6 && u < 10) for (int i = 0; i < 3; i++) oled.drawFastHLine(lroundf(pmod(-T * 120 + i * 40, 140)), 30 + i * 7, 12, BK);   // whoosh
}

void scInside(float u) {
  // motion profile
  float spd, accel;
  if (u < 3) { spd = u / 3; accel = 1; }
  else if (u < 9) { spd = 1; accel = 0.15f * sinf(u * 1.3f); }
  else if (u < 12) { spd = 1 - (u - 9) / 3; accel = -1; }
  else if (u < 15) { spd = 0; accel = 0; }
  else if (u < 18) { spd = (u - 15) / 3; accel = 1; }
  else { spd = 1; accel = 0.15f * sinf(u * 1.3f); }
  static float tun = 0; static float lastU = 0;
  if (u < lastU) tun = 0;
  tun += spd * 140 * fmaxf(0, u - lastU); lastU = u;
  float lean = -accel * 2.5f;
  float sway = (spd > 0.5f) ? sinf(T * 3) * 0.6f : 0;
  bool stopped = u >= 12 && u < 15;

  // ceiling, rail, straps
  oled.drawFastHLine(0, 4, W, WH);
  oled.drawFastHLine(0, 7, W, WH);
  for (int i = 0; i < 9; i++) {
    int x = 8 + i * 15; float a = lean + sway;
    int ex = lroundf(x + a * 2), ey = 14;
    oled.drawLine(x, 7, ex, ey - 2, WH); oled.drawCircle(ex, ey, 2, WH);
  }
  // windows with the world rushing by
  for (int k = 0; k < 4; k++) {
    int wx = 4 + k * 32;
    oled.drawRoundRect(wx, 18, 24, 16, 3, WH);
    if (stopped) {                                             // station outside
      oled.drawFastVLine(wx + 12, 19, 14, WH);
      if (k == 1) { oled.fillRect(wx + 2, 21, 20, 8, WH); oled.setTextColor(BK); oled.setCursor(wx + 3, 21); oled.print("STN"); oled.setTextColor(WH); }
    } else {
      for (int j = 0; j < 3; j++) {                            // tunnel light streaks
        int lx = lroundf(pmod(j * 37 - tun + k * 13, 60)) - 18;
        int len = 2 + lroundf(spd * 10);
        int x0 = max(wx + 2, wx + lx), x1 = min(wx + 22, wx + lx + len);
        if (x1 > x0) oled.drawFastHLine(x0, 22 + j * 4, x1 - x0, WH);
      }
    }
  }
  // seats + seated passengers
  oled.drawFastHLine(0, 48, W, WH); oled.drawFastHLine(0, 50, W, WH);
  for (int i = 0; i < 4; i++) person(12 + i * 34, 48, 14, false, 1);
  oled.drawFastHLine(0, 59, W, WH);
  // crowd boards at the stop
  float crowd = sm((u - 13) / 1.5f);
  if (u > 13) { person(lroundf(mixf(140, 86, crowd)), 59, 30, true, -1); person(lroundf(mixf(-20, 36, crowd)), 59, 28, true, 1); }

  Girl g = girlBase(62, 59);
  g.lean = lean * 1.5f + sway; g.arm = A_STRAP; g.strap = {69 + (lean + sway) * 2, 15};
  g.music = true;
  g.eye = (u > 19 && u < 21) ? E_HALF : E_OPEN;
  g.mouth = (u > 19 && u < 21) ? M_OPEN : M_SMILE;
  if (u > 13 && u < 18) { g.sweat = true; g.mouth = M_FLAT; g.eye = E_WIDE; }
  drawGirl(g);
  if (u > 13.5f && u < 16.5f) bubble(2, 2, "so crowded!", 50);
  if (u > 20.5f && u < 23.5f) bubble(2, 2, "Next: CENTRAL", 60);
  if (u > 19 && u < 20.5f) bubble(70, 2, "yawn~", 70);
}

void scExit(float u) {
  const int GY = 56;
  for (int i = 0; i < 3; i++) { int x = 20 + i * 48; oled.drawFastVLine(x, 0, GY, WH); oled.drawFastVLine(x + 5, 0, GY, WH); }
  float tx = u < 3 ? 4 : 4 - (u - 3) * (u - 3) * 22;
  float door = u < 2 ? 1 : 1 - sm((u - 2) / 0.6f);
  train(tx, 22, 3, door);
  platform(GY);
  oled.fillRect(48, 2, 36, 11, BK); oled.drawRect(48, 2, 36, 11, WH); textAt(51, 4, "EXIT>");
  Girl g = girlBase(46, GY);
  g.blow = (u > 3.5f && u < 7) ? -0.5f : 0;
  if (u < 1.5f) { g.x = mixf(46, 52, u / 1.5f); g.amt = 1; }
  else if (u < 6) { g.x = 52; g.eye = E_OPEN; g.arm = A_WATCH; }
  else { g.x = 52 + (u - 6) * 18; g.amt = 1; }
  g.ph = g.x * WALK_PH;
  drawGirl(g);
  if (u > 3 && u < 6) for (int i = 0; i < 3; i++) oled.drawFastHLine(lroundf(pmod(T * 120 + i * 40, 140)) - 10, 30 + i * 7, 12, BK);
  if (u > 2.5f && u < 5.5f) bubble(lroundf(g.x) - 10, 6, "8:55!", lroundf(g.x));
}

void scDowntown(float u) {
  const int GY = 56;
  float sp = u < 7 ? 22 : 40;
  float scroll = u < 7 ? u * 22 : 7 * 22 + (u - 7) * 40;
  clouds(scroll, 2); skyline(scroll * 0.6f, 30); offices(scroll, GY);
  for (int i = 0; i < 3; i++) lamp(lroundf(pmod(i * 64 - scroll, 192)) - 32, GY);
  sidewalk(scroll, GY);
  Girl g = girlBase(50, GY);
  g.amt = u < 7 ? 1 : 1.6f; g.ph = scroll * (u < 7 ? WALK_PH : WALK_PH * 0.8f);
  if (u > 4.5f && u < 7) { g.arm = A_WATCH; g.eye = E_WIDE; g.mouth = M_O; }
  if (u >= 7) { g.sweat = true; g.mouth = M_OPEN; g.lean = 2; g.blow = 0.8f; }
  drawGirl(g);
  if (u > 5 && u < 7) bubble(lroundf(g.x) - 12, 4, "8:58!!", lroundf(g.x));
  if (u >= 7) for (int i = 0; i < 2; i++) { float q = pmod(T * 3 + i * 0.5f, 1); oled.drawCircle(lroundf(g.x - 8 - q * 10), GY - 1, 1 + lroundf(q * 2), WH); }   // dust
  (void)sp;
}

void scOffice(float u) {
  const int GY = 56;
  // glass tower facade
  oled.fillRect(56, 0, 72, GY + 1, BK); oled.drawRect(56, -1, 72, GY + 2, WH);
  for (int y = 14; y < 38; y += 8) oled.drawFastHLine(56, y, 72, WH);
  for (int x = 66; x < 128; x += 12) oled.drawFastVLine(x, 14, 24, WH);
  oled.fillRect(66, 2, 40, 10, WH); oled.setTextColor(BK); oled.setCursor(68, 3); oled.print("OFFICE"); oled.setTextColor(WH);
  // clock above the door
  int mins = u < 7.5f ? 59 : 0;
  char b[6]; snprintf(b, sizeof b, "%d:%02d", u < 7.5f ? 8 : 9, mins);
  textAt(78, 41 - 1, b, true);
  // sliding doors
  float open = (u > 3.2f && u < 6.2f) ? sm((u - 3.2f) / 0.5f) : (u >= 6.2f ? 1 - sm((u - 6.2f) / 0.5f) : 0);
  int dw = 10, dx = 82, o = lroundf(open * 9);
  oled.fillRect(dx - 1, 48, 2 * dw + 2, 9, BK);
  oled.drawRect(dx - o, 48, dw, 9, WH); oled.drawRect(dx + dw + o, 48, dw, 9, WH);
  oled.drawLine(dx + 2 - o, 50, dx + 4 - o, 52, WH);
  sidewalk(0, GY);
  tree(30, GY, 1);
  Girl g = girlBase(10, GY);
  if (u < 4.2f) { g.x = mixf(-6, 90, u / 4.2f); g.amt = 1.6f; g.sweat = true; g.mouth = M_OPEN; g.lean = 2; }
  else if (u < 6) { g.x = 92; g.eye = E_HAPPY; }
  g.ph = g.x * WALK_PH * 0.8f;
  if (u < 6) drawGirl(g);
  if (u > 8 && u < 11) bubble(60, 20, "made it!", 92);
}

void scDesk(float u) {
  const int GY = 58;
  oled.drawFastHLine(0, GY + 1, W, WH);
  oled.drawRect(6, 6, 30, 22, WH);                                // window with a city view
  for (int i = 0; i < 4; i++) { int h = 6 + (hsh(i) % 9); oled.drawRect(8 + i * 7, 27 - h, 6, h, WH); }
  oled.drawFastVLine(21, 6, 22, WH);
  oled.drawCircle(100, 10, 6, WH); oled.drawLine(100, 10, 100, 5, WH); oled.drawLine(100, 10, 103, 10, WH);   // 9:00 wall clock
  textAt(108, 7, "9AM");
  // desk + laptop + mug
  oled.drawFastHLine(66, 40, 52, WH); oled.drawFastHLine(66, 41, 52, WH);
  oled.drawFastVLine(70, 41, 18, WH); oled.drawFastVLine(114, 41, 18, WH);
  float lid = sm((u - 5) / 1);
  oled.drawFastHLine(78, 39, 16, WH);
  oled.drawLine(94, 39, lroundf(94 - 2 * lid + 12 * (1 - lid)), lroundf(39 - 13 * lid), WH);
  oled.drawRect(104, 32, 6, 8, WH); oled.drawCircle(111, 35, 2, WH);
  for (int k = 0; k < 4; k++) oled.drawPixel(106 + lroundf(sinf(k + T * 5)), 30 - k, WH);
  // chair
  oled.drawFastHLine(48, 46, 14, WH); oled.drawFastVLine(48, 30, 16, WH); oled.drawFastVLine(55, 46, 12, WH); oled.drawFastHLine(50, GY, 10, WH);
  // plant
  oled.drawRect(20, GY - 7, 8, 8, WH); for (int i = 0; i < 3; i++) oled.drawLine(24, GY - 7, 19 + i * 5, GY - 15, WH);
  Girl g = girlBase(10, GY);
  if (u < 3) { g.x = mixf(-8, 52, u / 3); g.amt = 1; g.ph = g.x * WALK_PH; }
  else {
    g.x = 54; g.sit = true; g.seatY = 45; g.gy = GY;
    if (u < 5.5f) { g.arm = A_WIPE; g.eye = E_HAPPY; g.mouth = M_O; }
    else { g.arm = A_TYPE; g.eye = E_OPEN; g.mouth = M_SMILE; }
  }
  drawGirl(g);
  if (u > 3.5f && u < 5.5f) {
    bubble(10, 2, "phew!", 50);
    float q = pmod(T, 1); oled.drawCircle(lroundf(girlHead.x + 9 + q * 8), lroundf(girlHead.y + 2 - q * 3), 1 + lroundf(q * 2), WH);
  }
  if (u > 6.5f) { int s = (int)(2 * fmaxf(0, sinf(T * 14))); if (s) star4(88, 36, s); }
}

// ---------- main ----------
bool prevN, prevP;
uint32_t lastUs;

void setup() {
  pinMode(PIN_NEXT, INPUT);
  pinMode(PIN_PREV, INPUT);
  Wire.begin(SDA_PIN, SCL_PIN);
  if (!oled.begin(SSD1306_SWITCHCAPVCC, OLED_ADDR, true, false)) for (;;) delay(1000);
  oled.setTextColor(WH);
  randomSeed(esp_random());
  lastUs = micros();
}

void loop() {
  uint32_t now = micros();
  float dt = fminf((now - lastUs) / 1e6f, 0.05f);
  lastUs = now;
  T += dt; sceneT += dt;
  if (sceneT >= DUR[sceneI]) { sceneT -= DUR[sceneI]; sceneI = (sceneI + 1) % N_SCENES; }
  bool n = digitalRead(PIN_NEXT) == TOUCH_ON, pv = digitalRead(PIN_PREV) == TOUCH_ON;
  if (n && !prevN)  { sceneI = (sceneI + 1) % N_SCENES; sceneT = 0; }
  if (pv && !prevP) { sceneI = (sceneI + N_SCENES - 1) % N_SCENES; sceneT = 0; }
  prevN = n; prevP = pv;

  float before = 0;
  for (int i = 0; i < sceneI; i++) before += DUR[i];
  int mins = constrain((int)((before + sceneT) / 6) + 30, 30, 60);

  oled.clearDisplay();
  float u = sceneT;
  switch (sceneI) {
    case 0: scHome(u); break;
    case 1: scWalk(u); break;
    case 2: scHail(u); break;
    case 3: scAuto(u, dt); break;
    case 4: scPay(u); break;
    case 5: scGate(u); break;
    case 6: scPlatform(u); break;
    case 7: scInside(u); break;
    case 8: scExit(u); break;
    case 9: scDowntown(u); break;
    case 10: scOffice(u); break;
    case 11: scDesk(u); break;
  }
  if (sceneI < 10) hudClock(mins);           // office scenes show their own clock
  iris(u, DUR[sceneI]);
  oled.display();
}
