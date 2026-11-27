/*
  RAMAYAN - the epic in 5 minutes. ESP32-C3 + 0.96" SSD1306 OLED + 2x TTP223 touch
  Wiring: OLED SDA -> GPIO8, SCL -> GPIO9   TOUCH1 (NEXT) -> GPIO3   TOUCH2 (PREV) -> GPIO4

  20 episodes with captions, iris transitions between them:
   Title, Ayodhya, Sita Swayamvar (Shiva's bow breaks), 14 years exile, Panchavati,
   golden deer, Lakshman Rekha, Ravana takes Sita, Jatayu, Hanuman meets Rama,
   Hanuman's leap, Ashok Vatika, Lanka burns, Ram Setu, the war, Sanjeevani,
   Rama vs Ravana, Pushpaka flies home, Diwali in Ayodhya + coronation, Jai Shri Ram.
  Touch skips episodes.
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
const int W = 128, H = 64, GY = 58;
Adafruit_SSD1306 oled(W, H, &Wire, -1, I2C_HZ, I2C_HZ);

struct V { float x, y; };
enum Who  { RAMA, LAKSH, SITA, HANU, RAVAN, KING, SAGE, DEMON, VANAR };
enum ArmP { AR_DOWN, AR_DRAW, AR_UP, AR_POINT, AR_BLESS, AR_HOLD, AR_GARLAND, AR_CARRY, AR_WAVE, AR_MACE, AR_FOLD };
struct Ch { float x, gy; int f; uint8_t who; float ph, amt; uint8_t arm; float s; bool happy; };

// ---------- helpers ----------
float T = 0;
float sm(float k) { k = constrain(k, 0.0f, 1.0f); return k * k * (3 - 2 * k); }
float mixf(float a, float b, float k) { return a + (b - a) * k; }
float pmod(float a, float m) { float r = fmodf(a, m); return r < 0 ? r + m : r; }
float rnd(float a, float b) { return a + (b - a) * (random(0, 10001) / 10000.0f); }
void star4(int x, int y, int s) { oled.drawFastHLine(x - s, y, 2 * s + 1, WH); oled.drawFastVLine(x, y - s, 2 * s + 1, WH); }
void cap(V a, V b, float r, uint16_t c) {
  int n = max(1, (int)hypotf(b.x - a.x, b.y - a.y));
  for (int i = 0; i <= n; i++) oled.fillCircle(lroundf(mixf(a.x, b.x, (float)i / n)), lroundf(mixf(a.y, b.y, (float)i / n)), (int)lroundf(r), c);
}
template <class F> void outlined(F f) { f(1.0f, BK); f(0.0f, WH); }
template <class F> void inverted(F f) { f(1.0f, WH); f(0.0f, BK); }
const char* capText = nullptr;
void caption(const char* s) { capText = s; }      // drawn last so characters never cover it
void drawCaption(const char* s) {
  int w = strlen(s) * 6 + 4;
  oled.fillRect((W - w) / 2, 0, w, 9, BK);
  oled.setCursor((W - w) / 2 + 2, 1); oled.print(s);
}
void bigText(const char* s, int y, int size) {
  oled.setTextSize(size); oled.setCursor((W - (int)strlen(s) * 6 * size) / 2, y); oled.print(s); oled.setTextSize(1);
}
V joint(V a, V b, float L1, float L2, bool fwd, int f) {          // 2-bone IK, bend forward/back relative to facing
  float dx = b.x - a.x, dy = b.y - a.y, d0 = fmaxf(0.01f, hypotf(dx, dy)), d = constrain(d0, 0.5f, L1 + L2 - 0.01f);
  float k = (L1 * L1 - L2 * L2 + d * d) / (2 * d), h = sqrtf(fmaxf(0, L1 * L1 - k * k));
  float ux = dx / d0, uy = dy / d0;
  V p = {a.x + ux * k, a.y + uy * k};
  V j1 = {p.x - uy * h, p.y + ux * h}, j2 = {p.x + uy * h, p.y - ux * h};
  return ((j1.x - j2.x) * f > 0) == fwd ? j1 : j2;
}
V clampR(V s, V h, float L) { float d = hypotf(h.x - s.x, h.y - s.y); return d > L ? V{s.x + (h.x - s.x) * L / d, s.y + (h.y - s.y) * L / d} : h; }

// ---------- one rig for every character (side view) ----------
V lastHand, lastHead;
void drawCh(const Ch& c) {
  float s = c.s, f = c.f;
  auto P = [&](float lx, float ly) -> V { return {c.x + f * lx * s, c.gy + ly * s}; };
  float run = fminf(c.amt, 1.6f), bob = -fabsf(sinf(c.ph)) * run * s;
  V hip = P(0, -10), sh = P(0.5f, -18), hd = P(1, -23);
  hip.y += bob; sh.y += bob; hd.y += bob;
  lastHead = hd;
  bool skirt = c.who == SITA || c.who == KING || c.who == SAGE;
  bool monkey = c.who == HANU || c.who == VANAR;

  // Ravana's extra heads (behind)
  if (c.who == RAVAN)
    for (int k = 4; k >= 1; k--)
      for (int sd = -1; sd <= 1; sd += 2) {
        V h = {hd.x + sd * k * 5.2f * s, hd.y + 1 + k * 0.3f};
        outlined([&](float g, uint16_t cc) { oled.fillCircle(lroundf(h.x), lroundf(h.y), lroundf(3 * s + g), cc); });
        oled.fillTriangle(lroundf(h.x - 2), lroundf(h.y - 3 * s), lroundf(h.x + 2), lroundf(h.y - 3 * s), lroundf(h.x), lroundf(h.y - 3 * s - 3), WH);
        oled.drawPixel(lroundf(h.x + f), lroundf(h.y), BK);
      }
  // monkey tail
  if (monkey) {
    float w = sinf(T * 3 + c.x) * 1.5f;
    V t0 = P(-2, -9), t1 = P(-7, -11), t2 = P(-10, -16 + w), t3 = P(-8, -21 + w), t4 = P(-5, -20 + w);
    outlined([&](float g, uint16_t cc) { cap(t0, t1, 1 + g, cc); cap(t1, t2, 1 + g, cc); cap(t2, t3, 1 + g, cc); cap(t3, t4, 1 + g, cc); });
  }
  // long hair behind (Rama, Lakshman, Sita)
  if (c.who == RAMA || c.who == LAKSH) inverted([&](float g, uint16_t cc) { cap(P(-1.5f, -24), P(-2.5f, -18), 1.8f * s + g, cc); });
  if (c.who == SITA) inverted([&](float g, uint16_t cc) { cap(P(-1.5f, -24), P(-3, -11), 2.2f * s + g, cc); });
  // bow slung on the back
  bool hasBow = c.who == RAMA || c.who == LAKSH;
  if (hasBow && c.arm != AR_DRAW) {
    for (int i = 0; i <= 10; i++) { float a = -PI / 2 + i * PI / 10; V p = P(-3 - 3 * cosf(a), -17 + 8 * sinf(a)); oled.drawPixel(lroundf(p.x), lroundf(p.y), WH); }
    V a = P(-3, -25), b = P(-3, -9); oled.drawLine(lroundf(a.x), lroundf(a.y), lroundf(b.x), lroundf(b.y), WH);
  }

  // hand targets (local, relative to shoulder)
  V hn, hf;   // near / far
  switch (c.arm) {
    case AR_DRAW:    hn = {8, -1}; hf = {1, -1}; break;
    case AR_UP:      hn = {2, -9}; hf = {0, -9}; break;
    case AR_POINT:   hn = {9, -3}; hf = {-2, 8}; break;
    case AR_BLESS:   hn = {6, -4}; hf = {-1, 8}; break;
    case AR_HOLD:    hn = {6, 3}; hf = {5, 4}; break;
    case AR_GARLAND: hn = {7, -4}; hf = {6, -4}; break;
    case AR_CARRY:   hn = {1, -10}; hf = {-1, -10}; break;
    case AR_WAVE:    hn = {5, -9 + 1.5f * sinf(T * 9)}; hf = {-1, 8}; break;
    case AR_MACE:    hn = {4, 1}; hf = {-2, 8}; break;
    case AR_FOLD:    hn = {5, 1}; hf = {5, 1}; break;
    default: { float p = c.ph; hn = {-3.5f * sinf(p) * run, 8.5f}; hf = {3.5f * sinf(p) * run, 8.5f}; }
  }
  auto armDraw = [&](V hloc, float back) {
    V s0 = {sh.x - f * back * s, sh.y};
    V h = {sh.x + f * hloc.x * s, sh.y + hloc.y * s};
    h = clampR(s0, h, 9.5f * s);
    V e = joint(s0, h, 4.8f * s, 4.8f * s, false, c.f);
    outlined([&](float g, uint16_t cc) { cap(s0, e, 1.2f * s + g, cc); cap(e, h, 1.0f * s + g, cc); oled.fillCircle(lroundf(h.x), lroundf(h.y), lroundf(1.3f * s + g), cc); });
    return h;
  };
  auto legDraw = [&](int i) {
    if (skirt) return;
    float p = c.ph + i * PI;
    V h = {hip.x - f * i * 1.2f * s, hip.y + 1};
    V ft = {hip.x + f * 4.5f * sinf(p) * run * s, c.gy - 2.6f * fmaxf(0, cosf(p)) * run * s};
    V k = joint(h, ft, 5.3f * s, 5.3f * s, true, c.f);
    outlined([&](float g, uint16_t cc) { cap(h, k, 1.5f * s + g, cc); cap(k, ft, 1.1f * s + g, cc); cap(ft, {ft.x + f * 2 * s, ft.y}, 1 * s + g, cc); });
  };

  armDraw(hf, 1);
  legDraw(1);
  // torso + garment
  outlined([&](float g, uint16_t cc) {
    cap(sh, {hip.x, hip.y - 2}, 3 * s + g, cc);
    if (skirt) oled.fillTriangle(lroundf(hip.x), lroundf(hip.y - 5 * s - g), lroundf(hip.x - 6 * s - g), lroundf(c.gy + g), lroundf(hip.x + 6 * s + g), lroundf(c.gy + g), cc);
    else oled.fillTriangle(lroundf(hip.x), lroundf(hip.y - 4 * s - g), lroundf(hip.x - 5 * s - g), lroundf(hip.y + 4 * s + g), lroundf(hip.x + 5 * s + g), lroundf(hip.y + 4 * s + g), cc);
  });
  if (skirt) for (int i = 1; i < 3; i++) oled.drawLine(lroundf(hip.x), lroundf(hip.y - 3), lroundf(hip.x + f * (i * 2 - 3) * s), lroundf(c.gy - 1), BK);   // saree pleats
  oled.drawFastHLine(lroundf(hip.x - 3 * s), lroundf(hip.y - 3 * s), lroundf(6 * s) + 1, BK);   // waist sash
  legDraw(0);

  // head
  outlined([&](float g, uint16_t cc) { oled.fillCircle(lroundf(hd.x), lroundf(hd.y), lroundf(4 * s + g), cc); });
  if (monkey) outlined([&](float g, uint16_t cc) { oled.fillCircle(lroundf(hd.x + f * 3 * s), lroundf(hd.y + 1.5f * s), lroundf(2.2f * s + g), cc); });   // muzzle
  // crown / hair top
  int hx = lroundf(hd.x), hy = lroundf(hd.y - 4 * s);
  switch (c.who) {
    case RAMA: case KING:
      oled.fillTriangle(hx - 3, hy + 1, hx + 3, hy + 1, hx, hy - 6, WH); oled.drawFastHLine(hx - 3, hy, 7, BK); oled.drawPixel(hx, hy - 3, BK); break;
    case LAKSH: case HANU:
      oled.fillTriangle(hx - 3, hy + 1, hx + 3, hy + 1, hx, hy - 4, WH); oled.drawFastHLine(hx - 3, hy, 7, BK); break;
    case RAVAN:
      for (int k = -1; k <= 1; k++) oled.fillTriangle(hx + k * 3 - 2, hy + 1, hx + k * 3 + 2, hy + 1, hx + k * 3, hy - 5 + abs(k), WH);
      oled.drawFastHLine(hx - 4, hy, 9, BK); break;
    case SITA:
      inverted([&](float g, uint16_t cc) { oled.fillCircle(lroundf(hd.x - f * 1.5f), lroundf(hd.y - 2.5f * s), lroundf(3 * s + g), cc); }); break;
    case SAGE:
      inverted([&](float g, uint16_t cc) { oled.fillCircle(hx, hy - 1, lroundf(2 + g), cc); }); break;
    case DEMON:
      oled.drawLine(hx - 2, hy + 1, hx - 4, hy - 4, WH); oled.drawLine(hx + 2, hy + 1, hx + 4, hy - 4, WH); break;
  }
  // face
  int ex = lroundf(hd.x + f * 2 * s), ey = lroundf(hd.y - 1);
  oled.drawPixel(ex, ey, BK);
  if (c.who == RAVAN) { oled.drawLine(ex - 2, ey - 2, ex + 1, ey - 1, BK); oled.drawFastHLine(lroundf(hd.x + f * s) - 1, lroundf(hd.y + 2 * s), 4, BK); }   // brow + moustache
  else if (c.happy) { oled.drawPixel(lroundf(hd.x + f * 3 * s), lroundf(hd.y + 2 * s), BK); oled.drawPixel(lroundf(hd.x + f * 2 * s), lroundf(hd.y + 2.5f * s), BK); }
  else oled.drawPixel(lroundf(hd.x + f * 3 * s), lroundf(hd.y + 2 * s), BK);
  if (c.who == KING || c.who == SAGE) outlined([&](float g, uint16_t cc) { oled.fillTriangle(lroundf(hd.x), lroundf(hd.y + 2), lroundf(hd.x + f * 4), lroundf(hd.y + 2), lroundf(hd.x + f * 1), lroundf(hd.y + 8 + g), cc); });   // beard
  if (c.who == SITA) oled.drawPixel(lroundf(hd.x + f * 2), lroundf(hd.y - 3), BK);   // bindi

  V h = armDraw(hn, -0.5f);
  lastHand = h;
  // held items
  if (c.arm == AR_DRAW && hasBow) {
    V top = {h.x + f * 2 * s, h.y - 9 * s}, bot = {h.x + f * 2 * s, h.y + 9 * s};
    for (int i = 0; i <= 12; i++) { float a = -PI / 2 + i * PI / 12; oled.drawPixel(lroundf(h.x + f * 3 * s * cosf(a)), lroundf(h.y + 9 * s * sinf(a)), WH); }
    V back = {sh.x + f * 1 * s, sh.y - 1 * s};
    oled.drawLine(lroundf(top.x - f * 2 * s), lroundf(top.y), lroundf(back.x), lroundf(back.y), WH);
    oled.drawLine(lroundf(back.x), lroundf(back.y), lroundf(bot.x - f * 2 * s), lroundf(bot.y), WH);
    oled.drawLine(lroundf(back.x), lroundf(back.y), lroundf(h.x + f * 6 * s), lroundf(h.y), WH);                   // arrow
  }
  if (c.arm == AR_MACE || (c.who == HANU && c.arm == AR_DOWN)) {
    V top = {sh.x - f * 3 * s, sh.y - 6 * s};
    oled.drawLine(lroundf(h.x), lroundf(h.y), lroundf(top.x), lroundf(top.y), WH);
    outlined([&](float g, uint16_t cc) { oled.fillCircle(lroundf(top.x), lroundf(top.y), lroundf(3 * s + g), cc); });
    oled.drawFastHLine(lroundf(top.x - 2 * s), lroundf(top.y), lroundf(4 * s) + 1, BK);
  }
  if (c.who == SAGE) oled.drawLine(lroundf(h.x), lroundf(h.y - 12), lroundf(h.x), lroundf(c.gy), WH);
  if (c.who == RAVAN && c.arm != AR_UP) { oled.drawLine(lroundf(h.x), lroundf(h.y), lroundf(h.x + f * 10), lroundf(h.y - 7), WH); oled.drawLine(lroundf(h.x + f * 1), lroundf(h.y + 1), lroundf(h.x - f * 1), lroundf(h.y - 1), WH); }
}
Ch mk(float x, int f, uint8_t who, float s = 1) { Ch c = {x, (float)GY, f, who, 0, 0, AR_DOWN, s, false}; return c; }
void walk(Ch& c, float x, float k = 0.42f) { c.x = x; c.amt = 1; c.ph = x * k; }

// ---------- scenery ----------
void ground() { oled.drawFastHLine(0, GY + 1, W, WH); for (int x = 3; x < W; x += 11) oled.drawPixel(x, GY + 3, WH); }
void sunRays(int x, int y, int r) {
  oled.drawCircle(x, y, r, WH);
  for (int i = 0; i < 10; i++) { float a = i * PI / 5 + T * 0.4f; oled.drawLine(x + lroundf(cosf(a) * (r + 2)), y + lroundf(sinf(a) * (r + 2)), x + lroundf(cosf(a) * (r + 5)), y + lroundf(sinf(a) * (r + 5)), WH); }
}
void stars(int n) { for (int i = 0; i < n; i++) { int x = (i * 53 + 11) % W, y = 10 + (i * 29) % 34; if (fmodf(T + i * 0.7f, 3) < 2.6f) oled.drawPixel(x, y, WH); } }
void moon(int x, int y) { oled.fillCircle(x, y, 4, WH); oled.fillCircle(x + 2, y - 1, 4, BK); }
void tree(int x, int s) {
  oled.drawFastVLine(x, GY - 9, 10, WH); oled.drawFastVLine(x + 1, GY - 9, 10, WH);
  oled.fillCircle(x, GY - 14 - s, 6 + s, BK); oled.drawCircle(x, GY - 14 - s, 6 + s, WH);
  oled.drawCircle(x - 4, GY - 11 - s, 3, WH); oled.drawCircle(x + 5, GY - 12 - s, 3, WH);
  oled.fillCircle(x, GY - 13 - s, 5 + s, BK);
  for (int i = 0; i < 3; i++) oled.drawPixel(x - 2 + i * 2, GY - 15 - s + (i & 1) * 3, WH);
}
void palace(int x0, int w) {
  oled.fillRect(x0, GY - 22, w, 23, BK); oled.drawRect(x0, GY - 22, w, 23, WH);
  for (int x = x0 + 4; x < x0 + w - 2; x += 7) oled.drawFastVLine(x, GY - 20, 20, WH);   // pillars
  for (int i = 0; i < 3; i++) {                                                          // domes
    int cx = x0 + w * (i + 1) / 4, r = i == 1 ? 8 : 5;
    oled.fillCircle(cx, GY - 22, r, BK); oled.drawCircle(cx, GY - 22, r, WH); oled.fillRect(cx - r, GY - 21, 2 * r + 1, r, BK);
    oled.drawFastHLine(cx - r, GY - 22, 2 * r + 1, WH);
    oled.drawFastVLine(cx, GY - 22 - r - 6, 6, WH);
    oled.fillTriangle(cx, GY - 22 - r - 6, cx + 4 + lroundf(sinf(T * 4 + i)), GY - 22 - r - 5, cx, GY - 22 - r - 3, WH);   // flag
  }
  oled.drawFastHLine(x0, GY - 22, w, WH);
}
void hut(int x) {
  oled.fillTriangle(x - 2, GY - 12, x + 22, GY - 12, x + 10, GY - 24, BK);
  oled.drawLine(x - 2, GY - 12, x + 10, GY - 24, WH); oled.drawLine(x + 10, GY - 24, x + 22, GY - 12, WH);
  for (int i = 0; i < 4; i++) oled.drawLine(x + 2 + i * 4, GY - 13, x + 8 + i * 1, GY - 21, WH);
  oled.drawRect(x, GY - 12, 21, 13, WH); oled.drawRect(x + 8, GY - 8, 6, 9, WH);
}
void waves(float sc, int y) {
  for (int r = 0; r < 3; r++)
    for (int x = 0; x < W; x++) {
      int yy = y + r * 5 + lroundf(1.5f * sinf((x + sc * (1 + r * 0.3f)) * 0.2f + r));
      if ((x + r * 3) % 2 == 0) oled.drawPixel(x, yy, WH);
    }
}
void lankaCity(int x0, bool fire) {
  static const int8_t hs[] = {22, 30, 18, 34, 24, 28};
  for (int i = 0; i < 6; i++) {
    int x = x0 + i * 14, h = hs[i];
    oled.fillRect(x, GY - h, 12, h + 1, BK); oled.drawRect(x, GY - h, 12, h + 1, WH);
    oled.fillTriangle(x, GY - h, x + 12, GY - h, x + 6, GY - h - 7, WH);
    for (int y = GY - h + 4; y < GY - 3; y += 6) oled.drawRect(x + 4, y, 3, 3, WH);
    if (fire) for (int k = 0; k < 3; k++) {
      int fh = 4 + lroundf(3 * sinf(T * 12 + i * 2 + k));
      oled.fillTriangle(x + k * 4, GY - h - 6, x + k * 4 + 4, GY - h - 6, x + k * 4 + 2 + lroundf(sinf(T * 9 + k)), GY - h - 6 - fh, WH);
    }
  }
}
void flame(int x, int y, int h) {
  int hh = h + lroundf(2 * sinf(T * 13 + x));
  oled.fillTriangle(x - 2, y, x + 2, y, x + lroundf(sinf(T * 9 + x)), y - hh, WH);
}
void diya(int x, int y, bool lit) {
  oled.fillRoundRect(x - 3, y - 2, 7, 3, 1, WH);
  if (lit) { flame(x, y - 3, 3); }
}
void pushpaka(float x, float y, float sc) {
  int X = lroundf(x), Y = lroundf(y);
  outlined([&](float g, uint16_t c) {
    oled.fillRoundRect(lroundf(X - 16 - g), lroundf(Y - g), lroundf(32 + 2 * g), lroundf(6 + 2 * g), 3, c);
    oled.fillTriangle(lroundf(X - 8), lroundf(Y - g), lroundf(X + 8), lroundf(Y - g), X, lroundf(Y - 10 - g), c);
  });
  oled.drawFastHLine(X - 14, Y + 2, 28, BK);
  float fl = sinf(T * 10) * 3;
  oled.drawLine(X - 16, Y + 1, X - 26, Y - 4 + lroundf(fl), WH); oled.drawLine(X + 16, Y + 1, X + 26, Y - 4 + lroundf(fl), WH);   // wings
  for (int i = 0; i < 3; i++) oled.drawPixel(X - 20 - i * 5, Y + 4 + (i & 1), WH);   // trail
  (void)sc;
}
void arrowFly(float x0, float y0, float x1, float y1, float k) {
  float x = mixf(x0, x1, k), y = mixf(y0, y1, k), dx = (x1 - x0), dy = (y1 - y0), l = hypotf(dx, dy);
  dx /= l; dy /= l;
  oled.drawLine(lroundf(x - dx * 8), lroundf(y - dy * 8), lroundf(x), lroundf(y), WH);
  oled.drawLine(lroundf(x), lroundf(y), lroundf(x - dx * 3 - dy * 2), lroundf(y - dy * 3 + dx * 2), WH);
  oled.drawLine(lroundf(x), lroundf(y), lroundf(x - dx * 3 + dy * 2), lroundf(y - dy * 3 - dx * 2), WH);
  if (fmodf(T, 0.1f) < 0.05f) star4(lroundf(x), lroundf(y), 1);
}
void bubble(int x, int y, const char* s) {
  int w = strlen(s) * 6 + 5;
  x = constrain(x, 0, W - w);
  oled.fillRoundRect(x, y, w, 11, 3, WH);
  oled.setTextColor(BK); oled.setCursor(x + 3, y + 2); oled.print(s); oled.setTextColor(WH);
}
void sparkles(int cx, int cy, int r) {
  for (int i = 0; i < 4; i++) { int s = (int)(2.5f * fmaxf(0, sinf(T * 6 + i * 1.7f))); if (s) star4(cx + lroundf(cosf(i * 1.6f + T) * r), cy + lroundf(sinf(i * 1.6f + T) * r * 0.6f), s); }
}

// ---------- episodes ----------
void epTitle(float u) {
  sunRays(64, 40, 10);
  // bow and arrow emblem
  for (int i = 0; i <= 24; i++) { float a = -PI / 2 + i * PI / 24; oled.drawPixel(64 + lroundf(-20 * cosf(a) * 0.4f) - 14, 40 + lroundf(18 * sinf(a)), WH); }
  oled.drawLine(50, 22, 50, 58, WH);
  float pull = sm((u - 2) / 2);
  oled.drawLine(50, 22, lroundf(50 - 6 * pull), 40, WH); oled.drawLine(lroundf(50 - 6 * pull), 40, 50, 58, WH);
  if (u < 7) oled.drawLine(lroundf(50 - 6 * pull), 40, lroundf(84 - 6 * pull), 40, WH);
  else arrowFly(78, 40, 200, 40, sm((u - 7) / 1.5f));
  bigText("RAMAYAN", 4, 2);
}
void epAyodhya(float u) {
  sunRays(110, 12, 5);
  palace(8, 70);
  ground();
  caption("AYODHYA");
  Ch k = mk(30, 1, KING); k.arm = AR_BLESS; k.happy = true; drawCh(k);
  Ch r = mk(92, -1, RAMA); r.happy = true;
  if (u < 6) walk(r, mixf(130, 96, sm(u / 5)));
  else r.arm = u > 8 ? AR_DRAW : AR_FOLD;
  drawCh(r);
  if (u > 10) arrowFly(80, 41, -20, 20, sm((u - 10) / 2));
  if (u > 2 && u < 6) bubble(2, 12, "my son!");
}
void epSwayamvar(float u) {
  caption("SITA SWAYAMVAR");
  ground();
  // Shiva's great bow on its stand
  float lift = sm((u - 3) / 2.5f), snap = u > 7.5f ? 1 : 0;
  int bx = 64, by = lroundf(mixf(48, 30, lift));
  if (!snap) {
    for (int i = 0; i <= 30; i++) { float a = PI + i * PI / 30; oled.drawPixel(bx + lroundf(cosf(a) * 26), by + lroundf(sinf(a) * 8), WH); oled.drawPixel(bx + lroundf(cosf(a) * 26), by + 1 + lroundf(sinf(a) * 8), WH); }
    oled.drawFastHLine(bx - 26, by, 52, WH);
  } else {
    float fly = (u - 7.5f) * 20;
    for (int s = -1; s <= 1; s += 2) {
      int ox = lroundf(s * fly), oy = lroundf(fly * 0.6f);
      for (int i = 0; i <= 14; i++) { float a = PI + (s < 0 ? i : 15 + i) * PI / 30; oled.drawPixel(bx + ox + lroundf(cosf(a) * 26), by + oy + lroundf(sinf(a) * 8), WH); }
    }
    if (u < 7.8f) oled.fillRect(0, 0, W, H, WH);
    if (u < 9) bubble(48, 12, "CRACK!");
  }
  oled.drawRect(54, 48, 20, 11, WH);
  Ch r = mk(64, 1, RAMA); r.arm = (u > 2.5f && u < 7.5f) ? AR_UP : AR_FOLD; r.gy = u > 2.5f && u < 7.5f ? GY : GY; r.x = 64; r.happy = u > 8;
  if (u > 2.5f && u < 7.5f) drawCh(r);
  else { r.x = 44; drawCh(r); }
  Ch s = mk(100, -1, SITA); s.happy = true;
  if (u > 10) { walk(s, mixf(100, 54, sm((u - 10) / 3))); if (u > 13) { s.amt = 0; s.arm = AR_GARLAND; } }
  drawCh(s);
  if (u > 13) for (int i = 0; i < 10; i++) { float a = i * PI / 5; oled.fillCircle(lroundf(44 + 2 + cosf(a) * 4), lroundf(GY - 19 + sinf(a) * 3), 1, WH); }   // garland
  Ch sg = mk(14, 1, SAGE); sg.arm = AR_BLESS; drawCh(sg);
}
void epExile(float u) {
  caption("14 YEARS EXILE");
  palace(-10, 50);
  ground();
  float x = mixf(40, 160, sm(u / 13));
  Ch r = mk(0, 1, RAMA), s = mk(0, 1, SITA), l = mk(0, 1, LAKSH);
  walk(r, x + 24); walk(s, x + 10); walk(l, x - 4);
  drawCh(l); drawCh(s); drawCh(r);
  Ch k = mk(24, 1, KING); k.arm = AR_WAVE; drawCh(k);
  if (u > 1 && u < 5) bubble(2, 12, "come back soon...");
  for (int i = 0; i < 2; i++) oled.drawPixel(28 + i, lroundf(GY - 22 + fmodf(T * 8, 6)), WH);   // tear
}
void epForest(float u) {
  caption("PANCHAVATI FOREST");
  tree(10, 2); tree(118, 1); tree(98, 0);
  hut(40);
  ground();
  // a deer grazing, birds
  for (int i = 0; i < 2; i++) { int x = lroundf(pmod(T * 14 + i * 60, 160)) - 16, y = 14 + i * 6; int f = fmodf(T * 6 + i, 2) < 1 ? -2 : 1; oled.drawLine(x - 3, y + f, x, y, WH); oled.drawLine(x, y, x + 3, y + f, WH); }
  Ch r = mk(76, -1, RAMA); r.happy = true; drawCh(r);
  Ch s = mk(30, 1, SITA); s.happy = true; s.arm = AR_HOLD; drawCh(s);
  Ch l = mk(104, -1, LAKSH); l.arm = AR_DRAW; drawCh(l);
  for (int i = 0; i < 3; i++) { int x = 26 + i * 3; oled.drawPixel(lroundf(lastHand.x), lroundf(lastHand.y), WH); (void)x; }
}
void deer(float x, float y, bool golden, bool turn) {
  int X = lroundf(x), Y = lroundf(y);
  outlined([&](float g, uint16_t c) {
    oled.fillRoundRect(lroundf(X - 7 - g), lroundf(Y - 9 - g), lroundf(14 + 2 * g), lroundf(6 + 2 * g), 3, c);
    cap({x + 5, y - 8}, {x + 8, y - 14}, 1.5f + g, c);
    oled.fillCircle(lroundf(x + 9), lroundf(y - 15), lroundf(2 + g), c);
  });
  bool st = fmodf(T * 8, 2) < 1;
  oled.drawLine(X - 5, Y - 4, X - 6 + (st ? 2 : 0), Y, WH); oled.drawLine(X + 5, Y - 4, X + 6 - (st ? 2 : 0), Y, WH);
  oled.drawLine(X + 9, Y - 17, X + 8, Y - 21, WH); oled.drawLine(X + 8, Y - 19, X + 6, Y - 21, WH);   // antlers
  if (golden) { for (int i = -4; i <= 4; i += 4) oled.drawPixel(X + i, Y - 7, BK); sparkles(X, Y - 10, 12); }
  (void)turn;
}
void epDeer(float u) {
  caption("THE GOLDEN DEER");
  tree(110, 1); hut(4); ground();
  float dx = u < 6 ? 80 + 4 * sinf(u * 2) : mixf(80, 150, sm((u - 6) / 3));
  if (u < 11) deer(dx, GY, true, false);
  Ch s = mk(34, 1, SITA); s.arm = u > 1 && u < 6 ? AR_POINT : AR_DOWN; s.happy = true; drawCh(s);
  Ch r = mk(52, 1, RAMA);
  if (u > 6) { walk(r, mixf(52, 150, sm((u - 6) / 3.5f)), 0.35f); r.amt = 1.6f; }
  if (u < 10) drawCh(r);
  if (u > 1.5f && u < 5) bubble(4, 12, "so pretty!");
  if (u > 11) {                                                    // the deer was the demon Maricha
    Ch d = mk(100, -1, DEMON); drawCh(d);
    arrowFly(-10, 36, 100, 36, sm((u - 11) / 0.8f));
    if (u > 12) bubble(56, 12, "MARICHA!");
  }
}
void epRekha(float u) {
  caption("LAKSHMAN REKHA");
  tree(116, 1); hut(46); ground();
  float k = sm((u - 2) / 5);
  // glowing line drawn around the hut
  for (int i = 0; i < (int)(80 * k); i++) {
    float a = PI + i * PI / 80;
    int x = 56 + lroundf(cosf(a) * 30), y = GY + 1 + lroundf(sinf(a) * -2);
    if ((i + (int)(T * 20)) % 3) oled.drawPixel(x, y, WH);
  }
  oled.drawFastHLine(26, GY + 2, lroundf(60 * k), WH);
  Ch s = mk(56, 1, SITA); drawCh(s);
  Ch l = mk(mixf(22, 90, k), 1, LAKSH); l.amt = u > 2 && u < 7 ? 1 : 0; l.ph = l.x * 0.42f; l.arm = AR_POINT;
  if (u > 8) { walk(l, mixf(90, 150, sm((u - 8) / 3))); l.arm = AR_DOWN; }
  drawCh(l);
  if (u > 7 && u < 9.5f) bubble(60, 12, "don't cross!");
}
void epRavana(float u) {
  caption("RAVANA TAKES SITA");
  tree(116, 1); hut(46); ground();
  Ch rv = mk(90, -1, u < 5 ? SAGE : RAVAN, u < 5 ? 1 : 1.15f);
  if (u > 4.6f && u < 5.2f) oled.fillRect(0, 0, W, H, WH);                       // reveal flash
  Ch s = mk(56, 1, SITA); s.arm = u > 5 ? AR_WAVE : AR_DOWN;
  if (u < 9) {
    if (u < 5) { rv.arm = AR_BLESS; if (u > 1 && u < 4) bubble(64, 12, "alms please..."); }
    else { rv.arm = AR_POINT; if (u < 8) bubble(2, 12, "HA HA HA!"); }
    drawCh(s); drawCh(rv);
  } else {                                                                     // flies away in the Pushpaka
    float k = sm((u - 9) / 6);
    float px = mixf(70, 170, k), py = mixf(44, 10, k);
    pushpaka(px, py, 1);
    Ch s2 = mk(px - 4, -1, SITA, 0.7f); s2.gy = py; s2.arm = AR_WAVE; drawCh(s2);
    Ch r2 = mk(px + 8, -1, RAVAN, 0.7f); r2.gy = py; drawCh(r2);
    if (u < 13) bubble(2, 12, "RAMA! HELP!");
  }
}
void epJatayu(float u) {
  caption("BRAVE JATAYU");
  stars(10);
  float px = 40 + 8 * sinf(u), py = 40;
  pushpaka(px, py, 1);
  Ch r2 = mk(px + 6, -1, RAVAN, 0.7f); r2.gy = py; r2.arm = u > 6 ? AR_POINT : AR_DOWN; drawCh(r2);
  // the great eagle
  float jx = mixf(140, 80, sm(u / 3)), jy = 22 + 4 * sinf(u * 3);
  if (u > 8) { jx = 80 + (u - 8) * 6; jy = 22 + (u - 8) * (u - 8) * 8; }
  float fl = u > 8 ? 0.2f : sinf(T * 9);
  int X = lroundf(jx), Y = lroundf(jy);
  outlined([&](float g, uint16_t c) {
    oled.fillRoundRect(lroundf(X - 6 - g), lroundf(Y - 3 - g), lroundf(12 + 2 * g), lroundf(6 + 2 * g), 3, c);
    oled.fillCircle(lroundf(X - 7), lroundf(Y - 3), lroundf(2.5f + g), c);
    cap({jx, jy - 2}, {jx + 4, jy - 2 - 12 * fl}, 1.5f + g, c);
    if (u < 8) cap({jx - 2, jy - 2}, {jx + 10, jy - 4 - 8 * fl}, 1.5f + g, c);
  });
  oled.fillTriangle(X - 10, Y - 3, X - 13, Y - 2, X - 10, Y - 1, WH);
  oled.drawPixel(X - 8, Y - 4, BK);
  if (u > 7.5f && u < 8.5f) oled.fillRect(0, 0, W, H, WH);
  if (u > 4 && u < 7.5f) bubble(70, 50, "let her go!");
}
void epHanuman(float u) {
  caption("HANUMAN MEETS RAMA");
  tree(8, 2); tree(118, 1); ground();
  Ch r = mk(40, 1, RAMA), l = mk(26, 1, LAKSH);
  if (u < 4) { walk(r, mixf(-10, 40, sm(u / 4))); walk(l, r.x - 14); }
  Ch h = mk(84, -1, HANU);
  if (u > 4 && u < 8) h.arm = AR_FOLD;
  if (u > 8) { h.arm = AR_FOLD; h.happy = true; r.happy = true; r.arm = AR_BLESS; }
  drawCh(l); drawCh(r); drawCh(h);
  if (u > 5 && u < 8.5f) bubble(54, 12, "JAI SHRI RAM");
  if (u > 9) { for (int i = 0; i < 2; i++) { float q = pmod(T * 0.6f + i * 0.5f, 1); int x = 62 + i * 8, y = lroundf(36 - q * 20); oled.fillCircle(x - 1, y, 1, WH); oled.fillCircle(x + 1, y, 1, WH); oled.fillTriangle(x - 2, y + 1, x + 2, y + 1, x, y + 3, WH); } }
}
void epLeap(float u) {
  caption("HANUMAN'S LEAP");
  waves(T * 20, 48);
  oled.drawLine(0, GY - 14, 14, GY - 30, WH); oled.drawLine(14, GY - 30, 24, GY - 14, WH);   // mountain at shore
  lankaCity(100, false);
  float k = sm((u - 2) / 8);
  float x = mixf(14, 106, k), y = mixf(26, 30, k) - sinf(k * PI) * 26;
  float s = 1 + 0.4f * sinf(k * PI);
  Ch h = mk(x, 1, HANU, s); h.gy = y + 23 * s; h.arm = u > 2 ? AR_UP : AR_DOWN;
  drawCh(h);
  if (u > 2 && u < 10) for (int i = 0; i < 3; i++) oled.drawFastHLine(lroundf(x - 14 - i * 6), lroundf(y + i * 3), 6, WH);
  if (u < 2) bubble(30, 12, "JAI SHRI RAM!");
}
void epVatika(float u) {
  caption("ASHOK VATIKA");
  tree(36, 3); tree(14, 1);
  ground();
  Ch s = mk(40, 1, SITA); s.happy = u > 6; drawCh(s);
  Ch h = mk(mixf(140, 76, sm(u / 4)), -1, HANU); h.amt = u < 4 ? 1 : 0; h.ph = h.x * 0.4f;
  if (u > 4) { h.arm = AR_HOLD; }
  drawCh(h);
  if (u > 4.5f) { oled.drawCircle(lroundf(lastHand.x - 2), lroundf(lastHand.y - 2), 2, WH); sparkles(lroundf(lastHand.x - 2), lroundf(lastHand.y - 2), 6); }   // Rama's ring
  if (u > 5 && u < 9) bubble(30, 12, "Rama's ring!");
}
void epLankaFire(float u) {
  caption("LANKA BURNS");
  lankaCity(14, true);
  ground();
  float x = pmod(u * 22, 150) - 10;
  float y = 20 - fabsf(sinf(u * 2.6f)) * 10;
  Ch h = mk(x, 1, HANU); h.gy = y + 23; h.arm = AR_UP; h.happy = true; drawCh(h);
  // burning tail tip
  for (int i = 0; i < 3; i++) flame(lroundf(x - 8 + i * 2), lroundf(y + 4), 4);
  for (int i = 0; i < 6; i++) { float q = pmod(T * 0.8f + i / 6.0f, 1); oled.drawCircle(14 + i * 16, lroundf(24 - q * 22), 1 + lroundf(q * 3), WH); }   // smoke
}
void epSetu(float u) {
  caption("RAM SETU");
  waves(T * 10, 46);
  float k = sm(u / 14);
  int stones = (int)(k * 16);
  for (int i = 0; i < stones; i++) {
    int x = 4 + i * 8, y = 44 + lroundf(sinf(T * 2 + i) * 0.7f);
    oled.fillRoundRect(x, y, 8, 5, 2, WH); oled.drawFastVLine(x + 3, y + 1, 3, BK); oled.drawPixel(x + 5, y + 2, BK);   // "Ram" mark
  }
  // monkeys carrying stones along the bridge
  for (int i = 0; i < 3; i++) {
    float x = pmod(u * 18 + i * 30, stones * 8 + 10) - 6;
    Ch v = mk(x, 1, VANAR, 0.75f); v.gy = 44; v.arm = AR_CARRY; v.amt = 1; v.ph = x * 0.5f; drawCh(v);
    oled.fillRoundRect(lroundf(lastHand.x - 3), lroundf(lastHand.y - 4), 7, 4, 1, WH);
  }
  if (u > 10) { Ch r = mk(14, 1, RAMA, 0.8f); r.gy = 44; r.arm = AR_BLESS; drawCh(r); }
  if (u < 4) bubble(30, 14, "stones that float!");
}
void epWar(float u) {
  caption("THE GREAT WAR");
  ground();
  for (int i = 0; i < 3; i++) { Ch v = mk(8 + i * 10, 1, VANAR, 0.8f); v.arm = AR_UP; v.ph = T * 6 + i; v.amt = 0.5f; drawCh(v); }
  for (int i = 0; i < 3; i++) { Ch d = mk(96 + i * 11, -1, DEMON, 0.85f); d.arm = AR_POINT; drawCh(d); }
  Ch r = mk(42, 1, RAMA); r.arm = AR_DRAW; drawCh(r);
  Ch h = mk(62, 1, HANU); h.arm = AR_MACE; h.gy = GY - fabsf(sinf(u * 4)) * 6; drawCh(h);
  for (int i = 0; i < 3; i++) arrowFly(50, 36 + i * 3, 128, 30 + i * 6, pmod(u * 1.2f + i * 0.33f, 1));
  for (int i = 0; i < 2; i++) { float q = pmod(u * 0.7f + i * 0.5f, 1); if (q < 0.3f) { int x = 100 + i * 12, y = 30 + i * 8; oled.drawCircle(x, y, lroundf(q * 30), WH); } }   // explosions
}
void epSanjeevani(float u) {
  caption("SANJEEVANI");
  stars(14); moon(110, 14);
  ground();
  Ch l = mk(30, 1, LAKSH); l.gy = GY;
  // Lakshman lying unconscious (drawn as a lying figure)
  outlined([&](float g, uint16_t c) { cap({14, GY - 3}, {34, GY - 3}, 2.5f + g, c); oled.fillCircle(36, GY - 4, lroundf(3.5f + g), c); });
  if (u > 12) { oled.drawPixel(37, GY - 5, BK); bubble(10, 12, "he wakes!"); }
  Ch r = mk(48, -1, RAMA); r.arm = AR_FOLD; drawCh(r);
  // Hanuman flies in carrying the mountain
  float k = sm(u / 9);
  float x = mixf(150, 76, k), y = mixf(10, 36, k);
  if (u < 12) {
    Ch h = mk(x, -1, HANU, 1); h.gy = y + 23; h.arm = AR_CARRY; drawCh(h);
    int mx = lroundf(lastHand.x), my = lroundf(lastHand.y);
    oled.fillTriangle(mx - 12, my, mx + 12, my, mx, my - 16, BK);
    oled.drawLine(mx - 12, my, mx, my - 16, WH); oled.drawLine(mx, my - 16, mx + 12, my, WH); oled.drawFastHLine(mx - 12, my, 25, WH);
    for (int i = 0; i < 3; i++) star4(mx - 6 + i * 6, my - 4 - (i & 1) * 4, (int)(1 + fmaxf(0, sinf(T * 7 + i))));   // glowing herbs
  }
}
void epFinalBattle(float u) {
  caption("RAMA vs RAVANA");
  ground();
  Ch rv = mk(96, -1, RAVAN, 1.15f);
  Ch r = mk(30, 1, RAMA); r.arm = AR_DRAW;
  bool fall = u > 15;
  if (!fall) {
    drawCh(rv);
    // heads cut and regrow
    if (u > 3 && u < 13) {
      float q = pmod(u, 2.5f) / 2.5f;
      arrowFly(42, 34, 96, 26, sm(q / 0.4f));
      if (q > 0.4f && q < 0.6f) { oled.fillCircle(96, 26, 5, BK); star4(96, 26, 4); }
      if (q > 0.6f && q < 0.8f) bubble(56, 12, "they grow back!");
    }
    if (u > 13) { arrowFly(42, 40, 96, 44, sm((u - 13) / 1.5f)); bubble(2, 12, "the final arrow"); }
  } else {
    float k = sm((u - 15) / 2);
    outlined([&](float g, uint16_t c) { cap({mixf(96, 84, k), mixf(GY - 20, GY - 4, k)}, {mixf(96, 108, k), GY - 2}, 3 + g, c); });   // Ravana falls
    if (u < 15.3f) oled.fillRect(0, 0, W, H, WH);
    r.happy = true;
    if (u > 17) { bigText("VICTORY", 20, 2); sparkles(64, 28, 30); }
  }
  drawCh(r);
}
void epReturn(float u) {
  caption("RETURN TO AYODHYA");
  for (int i = 0; i < 3; i++) { int x = lroundf(pmod(i * 50 - T * 30, 170)) - 20, y = 40 + i * 6; oled.drawCircle(x, y, 4, WH); oled.drawCircle(x + 6, y - 1, 5, WH); oled.drawCircle(x + 12, y, 4, WH); oled.fillRect(x - 4, y, 22, 5, BK); }
  float px = 64 + 6 * sinf(u), py = 30 + 3 * sinf(u * 2);
  pushpaka(px, py, 1);
  Ch r = mk(px - 6, 1, RAMA, 0.7f); r.gy = py; r.happy = true; drawCh(r);
  Ch s = mk(px + 4, 1, SITA, 0.7f); s.gy = py; s.happy = true; drawCh(s);
  stars(8);
}
void epDiwali(float u) {
  caption("DIWALI IN AYODHYA");
  stars(10); moon(112, 12);
  palace(24, 80);
  ground();
  // diyas light up one by one along the ground
  int lit = (int)(u * 2.2f);
  for (int i = 0; i < 16; i++) diya(4 + i * 8, GY, i < lit);
  for (int i = 0; i < 6; i++) diya(30 + i * 13, GY - 23, i + 16 < lit + 10);
  if (u > 9) {                                                        // crowned on the throne
    oled.fillRoundRect(48, 36, 32, 22, 3, BK); oled.drawRoundRect(48, 36, 32, 22, 3, WH);
    Ch r = mk(58, 1, RAMA, 0.9f); r.happy = true; r.arm = AR_BLESS; r.gy = GY - 1; drawCh(r);
    Ch s = mk(70, -1, SITA, 0.85f); s.happy = true; s.gy = GY - 1; drawCh(s);
    Ch h = mk(92, -1, HANU, 0.8f); h.arm = AR_FOLD; drawCh(h);
  }
  if (u > 14) for (int i = 0; i < 3; i++) { float q = pmod(T * 0.7f + i * 0.33f, 1); int x = 20 + i * 44, y = lroundf(30 - q * 20); for (int k = 0; k < 8; k++) { float a = k * PI / 4; oled.drawPixel(x + lroundf(cosf(a) * q * 10), y + lroundf(sinf(a) * q * 10), WH); } }
}
void epEnd(float u) {
  for (int i = 0; i < 8; i++) diya(8 + i * 16, GY, true);
  bigText("JAI SHRI", 6, 2);
  bigText("RAM", 26, 3);
  sparkles(64, 26, 46);
}

// ---------- iris ----------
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

typedef void (*Ep)(float);
const Ep EPS[] = {epTitle, epAyodhya, epSwayamvar, epExile, epForest, epDeer, epRekha, epRavana, epJatayu, epHanuman,
                  epLeap, epVatika, epLankaFire, epSetu, epWar, epSanjeevani, epFinalBattle, epReturn, epDiwali, epEnd};
const float DUR[] = {12, 15, 16, 15, 12, 16, 12, 16, 14, 15, 14, 13, 15, 16, 18, 15, 20, 12, 28, 6};   // = 300 s
const int N_EP = sizeof(DUR) / sizeof(*DUR);

int ep = 0;
float epT = 0;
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
  T += dt; epT += dt;
  if (epT >= DUR[ep]) { epT -= DUR[ep]; ep = (ep + 1) % N_EP; }
  bool n = digitalRead(PIN_NEXT) == TOUCH_ON, pv = digitalRead(PIN_PREV) == TOUCH_ON;
  if (n && !prevN)  { ep = (ep + 1) % N_EP; epT = 0; }
  if (pv && !prevP) { ep = (ep + N_EP - 1) % N_EP; epT = 0; }
  prevN = n; prevP = pv;

  oled.clearDisplay();
  oled.setTextColor(WH);
  capText = nullptr;
  EPS[ep](epT);
  if (capText) drawCaption(capText);
  iris(epT, DUR[ep]);
  oled.display();
}
