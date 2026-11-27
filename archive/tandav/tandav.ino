/*
  SHIV TANDAV - devotional Nataraja animation (5 min loop)
  ESP32-C3 + 0.96" SSD1306 OLED + 2x TTP223 touch
  Wiring: OLED SDA -> GPIO8, SCL -> GPIO9   TOUCH1 (NEXT) -> GPIO3   TOUCH2 (PREV) -> GPIO4

   0:00 Om - Om Namah Shivaya            0:20 Meditation on Kailash
   0:50 Awakening, damru begins          1:05 Lasya - graceful dance, ring of fire rises
   2:00 Tandav - fierce stomps, shockwaves, lightning
   3:00 Third eye opens                  3:20 Cosmic dance among the planets
   4:20 The dance calms                  4:45 Return to meditation, Om
  Four arms (damru, agni, abhaya, gaja-hasta), flying jata, crescent moon, Ganga,
  serpent, third eye, prabha mandala of fire. Touch skips chapters.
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
const int W = 128, H = 64, CX = 64, GY = 59;
Adafruit_SSD1306 oled(W, H, &Wire, -1, I2C_HZ, I2C_HZ);

struct V { float x, y; };
// a pose: body points + hand/foot targets, x relative to centre
struct Pose { V hip, chest, head, hRU, hLU, hRL, hLL, fR, fL; float sit; };
const int N_PV = sizeof(Pose) / sizeof(float);
enum { EY_CLOSED, EY_OPEN, EY_FIERCE };
struct Look { uint8_t eyes; float third, locks, damruShake, glow; bool trishulHeld; };

// "R"/"L" here = viewer's left / right side of the screen
const Pose P_MEDITATE = {{0, 47}, {0, 33}, {0, 23}, {-13, 47}, {13, 47}, {-13, 47}, {13, 47}, {4, 54}, {-4, 54}, 1};
const Pose P_STAND    = {{0, 39}, {0, 25}, {0, 15}, {-15, 12}, {15, 12}, {-14, 35}, {14, 35}, {-6, 59}, {6, 59}, 0};
const Pose P_NATARAJ  = {{1, 39}, {0, 25}, {-1, 15}, {-17, 11}, {17, 11}, {-15, 23}, {-8, 36}, {-4, 59}, {-19, 46}, 0};
const Pose P_NATARAJ2 = {{-1, 39}, {0, 25}, {1, 15}, {-17, 11}, {17, 11}, {8, 36}, {15, 23}, {19, 46}, {4, 59}, 0};
const Pose P_STOMP_L  = {{-1, 38}, {-1, 24}, {-1, 14}, {-21, 9}, {20, 9}, {-18, 30}, {17, 30}, {-9, 45}, {5, 59}, 0};
const Pose P_STOMP_R  = {{1, 38}, {1, 24}, {1, 14}, {-20, 9}, {21, 9}, {-17, 30}, {18, 30}, {-5, 59}, {9, 45}, 0};
const Pose P_ARMSUP   = {{0, 40}, {0, 26}, {0, 16}, {-9, 4}, {9, 4}, {-19, 16}, {19, 16}, {-8, 59}, {8, 59}, 0};

// ---------- helpers ----------
float T = 0;
float sm(float k) { k = constrain(k, 0.0f, 1.0f); return k * k * (3 - 2 * k); }
float mixf(float a, float b, float k) { return a + (b - a) * k; }
float rnd(float a, float b) { return a + (b - a) * (random(0, 10001) / 10000.0f); }
void star4(int x, int y, int s) { oled.drawFastHLine(x - s, y, 2 * s + 1, WH); oled.drawFastVLine(x, y - s, 2 * s + 1, WH); }
void cap(V a, V b, float r, uint16_t c) {
  int n = max(1, (int)hypotf(b.x - a.x, b.y - a.y));
  for (int i = 0; i <= n; i++) oled.fillCircle(lroundf(mixf(a.x, b.x, (float)i / n)), lroundf(mixf(a.y, b.y, (float)i / n)), (int)lroundf(r), c);
}
template <class F> void outlined(F f) { f(1.0f, BK); f(0.0f, WH); }
template <class F> void outlined2(F f) { f(2.0f, BK); f(0.0f, WH); }   // thick gap for limbs
template <class F> void inverted(F f) { f(1.0f, WH); f(0.0f, BK); }
void arc(float cx, float cy, float r, float a0, float a1, float th) {
  int n = max(4, (int)(fabsf(a1 - a0) * r));
  for (int i = 0; i <= n; i++) { float a = mixf(a0, a1, (float)i / n); oled.fillCircle(lroundf(cx + cosf(a) * r), lroundf(cy + sinf(a) * r), (int)th, WH); }
}
void centerText(const char* s, int y) { oled.setCursor((W - (int)strlen(s) * 6) / 2, y); oled.print(s); }
V joint(V a, V b, float L1, float L2, V bendHint) {      // 2-bone IK, bends toward bendHint side
  float dx = b.x - a.x, dy = b.y - a.y, d0 = fmaxf(0.01f, hypotf(dx, dy)), d = constrain(d0, 0.5f, L1 + L2 - 0.01f);
  float k = (L1 * L1 - L2 * L2 + d * d) / (2 * d), h = sqrtf(fmaxf(0, L1 * L1 - k * k));
  float ux = dx / d0, uy = dy / d0;
  V p = {a.x + ux * k, a.y + uy * k};
  V j1 = {p.x - uy * h, p.y + ux * h}, j2 = {p.x + uy * h, p.y - ux * h};
  float s1 = (j1.x - p.x) * bendHint.x + (j1.y - p.y) * bendHint.y;
  return s1 > 0 ? j1 : j2;
}
V clampReach(V s, V h, float L) { float d = hypotf(h.x - s.x, h.y - s.y); return d > L ? V{s.x + (h.x - s.x) * L / d, s.y + (h.y - s.y) * L / d} : h; }

// ---------- Om symbol (drawn with arcs) ----------
void drawOm(float cx, float cy, float s, float glow) {
  float th = s > 1.2f ? 1 : 0;
  arc(cx - 4 * s, cy - 5 * s, 4.5f * s, PI * 0.9f, PI * 2.45f, th);          // upper bowl
  arc(cx - 3 * s, cy + 4.5f * s, 6.5f * s, -PI * 0.5f, PI * 0.95f, th);      // lower bowl
  arc(cx + 8 * s, cy + 2 * s, 5.5f * s, PI * 1.05f, PI * 2.35f, th);         // right tail
  arc(cx + 6 * s, cy - 11 * s, 4 * s, PI * 0.1f, PI * 0.9f, th);             // crescent
  oled.fillCircle(lroundf(cx + 6 * s), lroundf(cy - 15.5f * s), lroundf(1.3f * s), WH);   // bindu
  for (int i = 0; i < 3; i++) {                                              // glow rings
    float q = fmodf(glow + i / 3.0f, 1);
    if (glow > 0) oled.drawCircle(lroundf(cx + 1 * s), lroundf(cy - 1 * s), lroundf(14 * s + q * 22), WH);
  }
}

// ---------- props ----------
void damru(V h, float shake) {
  int x = lroundf(h.x), y = lroundf(h.y) - 1;
  float a = 0.4f * sinf(shake);
  int dx = lroundf(sinf(a) * 4), dy = lroundf(cosf(a) * 4);
  oled.fillTriangle(x, y, x - dy / 2 - dx, y - dy + dx / 2, x + dy / 2 - dx, y - dy - dx / 2, WH);   // upper drum
  oled.fillTriangle(x, y, x - dy / 2 + dx, y + dy + dx / 2, x + dy / 2 + dx, y + dy - dx / 2, WH);   // lower drum
  int bx = x + lroundf(5 * cosf(shake * 2)), by = y + lroundf(2 * sinf(shake * 2));                 // swinging bead
  oled.drawLine(x, y, bx, by, WH); oled.fillCircle(bx, by, 1, WH);
}
void agni(V h, float t) {
  int x = lroundf(h.x), y = lroundf(h.y) - 2;
  for (int i = -1; i <= 1; i++) {
    int hgt = 5 + lroundf(2.5f * sinf(t * 13 + i * 2)) - abs(i) * 2;
    oled.fillTriangle(x + i * 2 - 2, y, x + i * 2 + 2, y, x + i * 2 + lroundf(sinf(t * 9 + i)), y - hgt, WH);
  }
  oled.drawPixel(x, y - 2, BK);
}
void trishul(int x, int top, int bottom, float t) {
  oled.drawFastVLine(x, top, bottom - top, WH); oled.drawFastVLine(x + 1, top + 4, bottom - top - 4, WH);
  oled.drawLine(x - 4, top + 6, x - 4, top + 1, WH); oled.drawLine(x - 4, top + 6, x + 5, top + 6, WH);
  oled.drawLine(x + 5, top + 6, x + 5, top + 1, WH);
  oled.fillTriangle(x - 5, top + 2, x - 3, top + 2, x - 4, top - 1, WH);
  oled.fillTriangle(x + 4, top + 2, x + 6, top + 2, x + 5, top - 1, WH);
  oled.fillTriangle(x - 1, top - 1, x + 2, top - 1, x, top - 5, WH);
  // small damru tied below the prongs with a fluttering ribbon
  oled.fillTriangle(x + 2, top + 10, x + 6, top + 8, x + 6, top + 12, WH);
  oled.fillTriangle(x + 10, top + 10, x + 6, top + 8, x + 6, top + 12, WH);
  oled.drawLine(x + 1, top + 8, x - 4 + lroundf(2 * sinf(t * 3)), top + 14, WH);
}

// ring of fire (prabha mandala): arch with flickering flames
void prabha(float scale, float intensity) {
  if (scale < 0.05f) return;
  float rx = 44 * scale, ry = 34 * scale, cy = 38;
  int px = 0, py = 0;
  for (int i = 0; i <= 40; i++) {
    float a = PI + i * PI / 40;                                // upper half arch
    int x = lroundf(CX + cosf(a) * rx), y = lroundf(cy + sinf(a) * ry);
    if (i) { oled.drawLine(px, py, x, y, WH); oled.drawLine(px, py + 1, x, y + 1, WH); }
    px = x; py = y;
  }
  oled.drawFastVLine(lroundf(CX - rx), lroundf(cy), GY - lroundf(cy), WH);
  oled.drawFastVLine(lroundf(CX + rx), lroundf(cy), GY - lroundf(cy), WH);
  for (int i = 0; i < 17; i++) {                               // flame tongues around the ring
    float a = PI + (i + 0.5f) * PI / 17;
    float hgt = (3 + 2.5f * sinf(T * (6 + 6 * intensity) + i * 1.9f)) * (0.6f + 0.6f * intensity) * scale;
    float bx = CX + cosf(a) * rx, by = cy + sinf(a) * ry;
    float nx = cosf(a) / rx, ny = sinf(a) / ry, nl = hypotf(nx, ny); nx /= nl; ny /= nl;
    float tx = -ny, ty = nx;
    oled.fillTriangle(lroundf(bx - tx * 2), lroundf(by - ty * 2), lroundf(bx + tx * 2), lroundf(by + ty * 2),
                      lroundf(bx + nx * hgt + tx * sinf(T * 7 + i)), lroundf(by + ny * hgt + ty * sinf(T * 7 + i)), WH);
  }
  for (int s = -1; s <= 1; s += 2)                             // side flames
    for (int k = 0; k < 3; k++) {
      float hgt = (3 + 2 * sinf(T * 8 + k * 2 + s)) * scale;
      int x = lroundf(CX + s * rx), y = lroundf(cy + 6 + k * 6);
      oled.fillTriangle(x, y - 2, x, y + 2, x + s * lroundf(hgt + 1), y, WH);
    }
}

void lotusBase() {
  oled.drawFastHLine(30, GY + 1, 68, WH);
  for (int i = 0; i < 7; i++) {
    int x = 34 + i * 10;
    oled.drawCircle(x, GY + 4, 4, WH);
  }
  oled.fillRect(28, GY + 5, 72, 4, BK);
  oled.drawFastHLine(30, GY + 4, 68, WH);
}

// ---------- the figure ----------
V headPos;

void drawShiva(const Pose& p, const Look& lk, float ox, float oy) {
  auto A = [&](V v) -> V { return {CX + v.x + ox, v.y + oy}; };
  V hip = A(p.hip), ch = A(p.chest), hd = A(p.head);
  headPos = hd;
  float sit = p.sit;

  // flying jata (behind everything): locks splay out with the dance
  float L = lk.locks;
  // hair locks: thin wavy strands (so they never read as extra arms)
  for (int sd = -1; sd <= 1; sd += 2)
    for (int k = 0; k < 4; k++) {
      float len = mixf(7 + k, 15 + k * 2.5f, L);
      V a = {hd.x + sd * 3, hd.y - 3 + k * 1.5f};
      int px = lroundf(a.x), py = lroundf(a.y);
      for (int i = 1; i <= 8; i++) {
        float q = i / 8.0f;
        float ang = mixf(PI / 2 - sd * 0.25f, -sd * 0.15f + (k - 1.5f) * 0.12f, L);  // hanging -> flying out
        float wav = sinf(T * 6 + k * 1.3f + q * 4) * (0.6f + 2.2f * L) * q;
        float x = a.x + sd * fabsf(cosf(ang)) * len * q;
        float y = a.y + sinf(ang) * len * q + wav;
        int ix = lroundf(x), iy = lroundf(y);
        oled.drawLine(px, py, ix, iy, WH);
        px = ix; py = iy;
      }
    }
  inverted([&](float g, uint16_t c) {
    cap({hd.x, hd.y - 6}, {hd.x, hd.y - 11}, 3 + g, c);                                    // tall jata bun
    oled.fillCircle(lroundf(hd.x), lroundf(hd.y - 2), lroundf(5.5f + g), c);               // hair framing the face
  });
  // Ganga flowing from the jata
  for (int i = 0; i < 5; i++) oled.drawPixel(lroundf(hd.x - 3 - i), lroundf(hd.y - 13 + i * 0.5f + 0.6f * sinf(T * 5 + i)), WH);   // Ganga

  V shR = {ch.x - 7, ch.y + 1}, shL = {ch.x + 7, ch.y + 1};
  V hipR = {hip.x - 4, hip.y}, hipL = {hip.x + 4, hip.y};

  // legs
  auto leg = [&](V h, V f, float side) {
    f = clampReach(h, f, 19.5f);
    V k = sit > 0.5f ? V{h.x + side * 9, h.y + 7} : joint(h, f, 10, 10, {side, 0.2f});
    if (sit > 0.5f) f = {h.x - side * 6, h.y + (side < 0 ? 5 : 9)};          // shins cross at two heights
    outlined2([&](float g, uint16_t c) { cap(h, k, 2.0f + g, c); cap(k, f, 1.2f + g, c); cap(f, {f.x + side * 2, f.y}, 1.0f + g, c); });
    oled.drawPixel(lroundf(f.x), lroundf(f.y - 2), BK);                                    // anklet
  };
  leg(hipR, A(p.fR), -1);
  leg(hipL, A(p.fL), 1);

  // torso + broad shoulders
  outlined([&](float g, uint16_t c) {
    cap(ch, {hip.x, hip.y - 2}, 5.0f + g, c);
    cap({ch.x - 6, ch.y + 1}, {ch.x + 6, ch.y + 1}, 2.5f + g, c);
    cap({ch.x, ch.y + 5}, {hip.x, hip.y - 4}, 4.0f + g, c);
    oled.fillRect(lroundf(hd.x - 1.5f - g), lroundf(hd.y + 4), lroundf(3 + 2 * g), lroundf(ch.y - hd.y - 3), c);
  });
  // tiger-skin dhoti
  outlined([&](float g, uint16_t c) {
    oled.fillTriangle(lroundf(hip.x - 6 - g), lroundf(hip.y - 3), lroundf(hip.x + 6 + g), lroundf(hip.y - 3), lroundf(hip.x), lroundf(hip.y + 8 + g), c);
    oled.fillRect(lroundf(hip.x - 6 - g), lroundf(hip.y - 4 - g), lroundf(12 + 2 * g), lroundf(4 + g), c);
  });
  for (int i = -1; i <= 1; i++) oled.drawLine(lroundf(hip.x + i * 4 - 1), lroundf(hip.y - 2), lroundf(hip.x + i * 4 + 1), lroundf(hip.y + 1), BK);
  oled.drawFastHLine(lroundf(hip.x - 6), lroundf(hip.y - 4), 13, BK);                       // waist band

  // serpent around the neck, hood raised on the right shoulder
  for (int i = -4; i <= 4; i++) oled.drawPixel(lroundf(ch.x + i), lroundf(ch.y - 1 + (i * i) / 6.0f), BK);
  { int sx = lroundf(ch.x + 6), sy = lroundf(ch.y - 3 + sinf(T * 2));
    oled.fillCircle(sx, sy, 2, BK); oled.fillCircle(sx, sy, 1, WH); oled.drawPixel(sx, sy, BK);
    oled.drawLine(sx - 1, sy + 2, lroundf(ch.x + 4), lroundf(ch.y), BK); }
  oled.drawPixel(lroundf(ch.x - 2), lroundf(ch.y + 3), BK); oled.drawPixel(lroundf(ch.x + 2), lroundf(ch.y + 3), BK);   // rudraksha

  // head
  outlined([&](float g, uint16_t c) { oled.fillCircle(lroundf(hd.x), lroundf(hd.y), lroundf(4.5f + g), c); });
  for (int y = -4; y <= -3; y++) for (int x = -4; x <= 4; x++) if (x * x + y * y <= 20) oled.drawPixel(lroundf(hd.x) + x, lroundf(hd.y) + y, BK);   // hairline
  oled.drawFastHLine(lroundf(hd.x - 2), lroundf(hd.y - 8), 5, WH); oled.drawFastHLine(lroundf(hd.x - 2), lroundf(hd.y - 11), 5, WH);   // bun bands
  { int mx = lroundf(hd.x + 4), my = lroundf(hd.y - 10);                                         // crescent moon on the jata
    oled.fillCircle(mx, my, 2, WH); oled.fillCircle(mx + 1, my - 1, 2, BK); }
  int ex = lroundf(hd.x), ey = lroundf(hd.y);
  switch (lk.eyes) {
    case EY_CLOSED: oled.drawFastHLine(ex - 3, ey + 1, 2, BK); oled.drawFastHLine(ex + 2, ey + 1, 2, BK); break;
    case EY_OPEN:   oled.drawPixel(ex - 2, ey, BK); oled.drawPixel(ex + 2, ey, BK); oled.drawPixel(ex - 2, ey + 1, BK); oled.drawPixel(ex + 2, ey + 1, BK); break;
    case EY_FIERCE: oled.drawLine(ex - 3, ey - 1, ex - 1, ey, BK); oled.drawLine(ex + 1, ey, ex + 3, ey - 1, BK); oled.drawPixel(ex - 2, ey + 1, BK); oled.drawPixel(ex + 2, ey + 1, BK); break;
  }
  oled.drawFastHLine(ex - 1, ey + 3, 3, BK);                                                    // calm mouth
  // third eye
  if (lk.third < 0.3f) oled.drawFastVLine(ex, ey - 3, 2, BK);
  else {
    oled.fillRect(ex - 1, ey - 4, 3, 3, BK); oled.drawPixel(ex, ey - 3, WH);
    if (lk.third > 0.7f) for (int i = 0; i < 6; i++) { float a = -PI / 2 + (i - 2.5f) * 0.35f; oled.drawLine(ex + lroundf(cosf(a) * 5), ey - 3 + lroundf(sinf(a) * 5), ex + lroundf(cosf(a) * (8 + 4 * lk.glow)), ey - 3 + lroundf(sinf(a) * (8 + 4 * lk.glow)), WH); }
  }

  // four arms: upper pair holds damru & agni, lower pair abhaya & gaja-hasta
  auto arm = [&](V s, V h, float side, bool bangle) {
    h = clampReach(s, h, 13.5f);
    V e = joint(s, h, 7, 7, {side, 0.3f});
    outlined2([&](float g, uint16_t c) { cap(s, e, 1.2f + g, c); cap(e, h, 1.0f + g, c); oled.fillCircle(lroundf(h.x), lroundf(h.y), lroundf(1.6f + g), c); });
    if (bangle) { V m = {mixf(e.x, h.x, 0.7f), mixf(e.y, h.y, 0.7f)}; oled.drawPixel(lroundf(m.x), lroundf(m.y), BK); }
    return h;
  };
  // draw order: arms crossing the chest last so they sit clearly in front
  bool fourArms = sit < 0.5f;
  V hRU = {0, 0}, hLU = {0, 0};
  if (fourArms) { hRU = arm(shR, A(p.hRU), -1, true); hLU = arm(shL, A(p.hLU), 1, true); }
  arm({shR.x + 1, shR.y + 3}, A(p.hRL), -1, !fourArms);
  arm({shL.x - 1, shL.y + 3}, A(p.hLL), 1, !fourArms);
  if (fourArms) { damru(hRU, lk.damruShake); agni(hLU, T); }
}

// ---------- backgrounds ----------
void starsBg(float tw, int n) {
  for (int i = 0; i < n; i++) {
    int x = (i * 53 + 17) % W, y = (i * 29 + 5) % 40;
    int s = (int)(1.5f * fmaxf(0, sinf(T * 1.5f + i * 2.3f)));
    if (s && tw > 0) star4(x, y, s); else oled.drawPixel(x, y, WH);
  }
}
void kailash(float shake) {
  int o = lroundf(shake);
  // side hills
  oled.drawLine(0 + o, 50, 14 + o, 38, WH); oled.drawLine(14 + o, 38, 30 + o, 50, WH);
  oled.drawLine(98 + o, 50, 114 + o, 36, WH); oled.drawLine(114 + o, 36, 128 + o, 48, WH);
  // Mount Kailash rising behind him: dark pyramid, snow cap and ridges
  oled.fillTriangle(30 + o, 54, 64 + o, 12, 98 + o, 54, BK);
  oled.drawLine(30 + o, 54, 64 + o, 12, WH); oled.drawLine(64 + o, 12, 98 + o, 54, WH);
  oled.drawLine(56 + o, 22, 60 + o, 20, WH); oled.drawLine(60 + o, 20, 64 + o, 23, WH);
  oled.drawLine(64 + o, 23, 68 + o, 20, WH); oled.drawLine(68 + o, 20, 72 + o, 22, WH);   // snow line
  for (int i = 0; i < 4; i++) oled.drawPixel(50 + i * 9 + o, 34 + (i & 1) * 4, WH);     // snow patches
  oled.fillCircle(110, 9, 4, WH); oled.fillCircle(112, 7, 4, BK);                        // moon
}
void snow(float t) {
  for (int i = 0; i < 14; i++) {
    float y = fmodf(t * (6 + i % 4) + i * 13, 64), x = fmodf(i * 37 + 4 * sinf(t + i), 128);
    oled.drawPixel(lroundf(x), lroundf(y), WH);
  }
}
void cosmos(float t) {
  for (int i = 0; i < 40; i++) {                                // slowly rotating star field
    float a = i * 2.39996f + t * 0.05f, r = 6 + (i * 37 % 70);
    int x = CX + lroundf(cosf(a) * r * 1.4f), y = 34 + lroundf(sinf(a) * r * 0.7f);
    if (x >= 0 && x < W && y >= 0 && y < H) oled.drawPixel(x, y, WH);
  }
  for (int p = 0; p < 3; p++) {                                 // orbiting planets
    float rx = 50 + p * 6, ry = 14 + p * 6, a = t * (0.9f - p * 0.25f) + p * 2;
    for (int k = 0; k < 40; k += 2) oled.drawPixel(CX + lroundf(cosf(k * PI / 20) * rx), 34 + lroundf(sinf(k * PI / 20) * ry), WH);
    int x = CX + lroundf(cosf(a) * rx), y = 34 + lroundf(sinf(a) * ry);
    oled.fillCircle(x, y, 2 + p % 2, BK); oled.drawCircle(x, y, 2 + p % 2, WH);
    if (p == 1) oled.drawFastHLine(x - 5, y, 11, WH);           // ringed planet
  }
}
void lightning(int x0) {
  int x = x0, y = 0;
  while (y < 40) { int nx = x + random(-5, 6), ny = y + random(4, 9); oled.drawLine(x, y, nx, ny, WH); x = nx; y = ny; }
}

// ---------- chapters ----------
struct Chap { float dur; };
const float DUR[] = {20, 30, 15, 55, 60, 20, 60, 25, 15};      // = 300 s
const int N_CH = sizeof(DUR) / sizeof(*DUR);
int ch = 0;
float chT = 0;
float curP[N_PV];
float shockR[4]; int nShock = 0;
float lastStompPh = 0;

void blendInto(const Pose& tgt, float k) {
  const float* t = (const float*)&tgt;
  for (int i = 0; i < N_PV; i++) curP[i] += (t[i] - curP[i]) * k;
}
Pose mixPose(const Pose& a, const Pose& b, float k) {
  Pose o; const float* pa = (const float*)&a; const float* pb = (const float*)&b; float* po = (float*)&o;
  for (int i = 0; i < N_PV; i++) po[i] = mixf(pa[i], pb[i], k);
  return o;
}

bool prevN, prevP;
uint32_t lastUs;

void setup() {
  pinMode(PIN_NEXT, INPUT);
  pinMode(PIN_PREV, INPUT);
  Wire.begin(SDA_PIN, SCL_PIN);
  if (!oled.begin(SSD1306_SWITCHCAPVCC, OLED_ADDR, true, false)) for (;;) delay(1000);
  oled.setTextColor(WH);
  randomSeed(esp_random());
  memcpy(curP, &P_MEDITATE, sizeof(curP));
  lastUs = micros();
}

void loop() {
  uint32_t now = micros();
  float dt = fminf((now - lastUs) / 1e6f, 0.05f);
  lastUs = now;
  T += dt; chT += dt;
  if (chT >= DUR[ch]) { chT -= DUR[ch]; ch = (ch + 1) % N_CH; }
  bool n = digitalRead(PIN_NEXT) == TOUCH_ON, pv = digitalRead(PIN_PREV) == TOUCH_ON;
  if (n && !prevN)  { ch = (ch + 1) % N_CH; chT = 0; }
  if (pv && !prevP) { ch = (ch + N_CH - 1) % N_CH; chT = 0; }
  prevN = n; prevP = pv;

  float u = chT;
  Pose tgt = P_MEDITATE;
  Look lk = {EY_CLOSED, 0, 0, 0, 0, false};
  float ring = 0, inten = 0, shake = 0, ease = 6;
  bool showShiva = true, showOm = false, flash = false;
  int bg = 0;      // 0 kailash, 1 cosmos, 2 dark
  const char* caption = nullptr;

  switch (ch) {
    case 0:  // Om
      showShiva = false; showOm = true; bg = 2;
      if (u > 6) caption = "OM NAMAH SHIVAYA";
      break;
    case 1:  // meditation on Kailash
      tgt = P_MEDITATE; lk.eyes = EY_CLOSED; bg = 0;
      tgt.chest.y += 0.5f * sinf(T * 1.2f);                     // slow breath
      tgt.head.y += 0.5f * sinf(T * 1.2f);
      if (u < 6) caption = "KAILASH";
      break;
    case 2:  // awakening
      bg = 0;
      lk.eyes = u > 3 ? EY_OPEN : EY_CLOSED;
      lk.third = u > 2 && u < 4 ? 0.5f : 0;
      tgt = u < 6 ? P_MEDITATE : P_STAND;
      lk.damruShake = u > 6 ? T * 14 : 0;
      lk.locks = sm((u - 8) / 6) * 0.4f;
      ring = sm((u - 10) / 5) * 0.6f;
      if (u > 8 && fmodf(T, 0.5f) < 0.25f) caption = "DUM  DUM";
      break;
    case 3: {  // Lasya - graceful, alternating Nataraja
      bg = 0; lk.eyes = EY_OPEN; ring = 0.6f + 0.4f * sm(u / 6); inten = 0.4f;
      float ph = fmodf(u, 6) / 6;
      float k = sm(sm(fminf(1, ph * 2.5f))) ;
      bool mirror = ((int)(u / 6)) & 1;
      tgt = mirror ? P_NATARAJ2 : P_NATARAJ;
      if (ph > 0.8f) tgt = mixPose(tgt, P_STAND, sm((ph - 0.8f) / 0.2f) * 0.5f);
      tgt.hip.x += 2 * sinf(u * 1.05f); tgt.chest.x += 3 * sinf(u * 1.05f); tgt.head.x += 3.5f * sinf(u * 1.05f);
      lk.locks = 0.6f + 0.2f * sinf(u); lk.damruShake = T * 16;
      ease = 3.5f; (void)k;
    } break;
    case 4: {  // fierce Tandav
      bg = 0; lk.eyes = EY_FIERCE; ring = 1; inten = 1; ease = 14;
      float period = u < 20 ? 0.9f : 0.6f;
      float ph = fmodf(u, period * 2) / (period * 2);
      int step = (int)(u / period);
      tgt = (step & 1) ? P_STOMP_R : P_STOMP_L;
      if (u > 40 && u < 52) tgt = (step & 1) ? P_NATARAJ2 : P_NATARAJ;      // whirling
      float lph = fmodf(u, period) / period;
      if (lph < lastStompPh && nShock < 4) shockR[nShock++] = 0;             // foot lands: shockwave
      lastStompPh = lph;
      shake = lph < 0.12f ? 2 * (1 - lph / 0.12f) : 0;
      lk.locks = 1; lk.damruShake = T * 30;
      if (random(0, 100) < 2) flash = true;
      (void)ph;
    } break;
    case 5:  // third eye
      bg = 2; lk.eyes = EY_FIERCE; ring = 1; inten = 1.4f; ease = 8;
      tgt = P_ARMSUP; lk.locks = 1; lk.damruShake = T * 30;
      lk.third = sm((u - 2) / 2); lk.glow = sinf(T * 12) * 0.5f + 0.5f;
      if (u > 4 && u < 4.15f) flash = true;
      shake = u > 4 && u < 7 ? 1.5f : 0;
      break;
    case 6: {  // cosmic dance
      bg = 1; lk.eyes = EY_OPEN; ring = 0.85f; inten = 0.7f; ease = 4;
      int k = ((int)(u / 4)) % 4;
      const Pose* seq[4] = {&P_NATARAJ, &P_ARMSUP, &P_NATARAJ2, &P_STAND};
      tgt = *seq[k];
      lk.locks = 0.8f; lk.damruShake = T * 18; lk.third = 0.5f;
      if (u > 25 && u < 32) caption = "NATARAJA";
    } break;
    case 7: {  // calming
      bg = 0; lk.eyes = EY_OPEN; ring = 1 - sm((u - 15) / 10) * 0.6f; inten = 0.3f; ease = 2.5f;
      tgt = ((int)(u / 8)) & 1 ? P_NATARAJ2 : P_NATARAJ;
      if (u > 18) tgt = P_STAND;
      lk.locks = 0.6f * (1 - sm((u - 15) / 8)); lk.damruShake = T * mixf(16, 4, u / 25);
    } break;
    case 8:  // return to meditation, Om
      bg = 0; tgt = P_MEDITATE; ease = 2; ring = 0.4f * (1 - sm(u / 4));
      lk.eyes = u > 2 ? EY_CLOSED : EY_OPEN;
      showOm = u > 7;
      if (u > 9) caption = "OM NAMAH SHIVAYA";
      break;
  }

  blendInto(tgt, 1 - expf(-dt * ease));
  Pose cur; memcpy(&cur, curP, sizeof(cur));
  for (int i = 0; i < nShock; i++) shockR[i] += dt * 70;
  int j = 0; for (int i = 0; i < nShock; i++) if (shockR[i] < 90) shockR[j++] = shockR[i]; nShock = j;

  float ox = shake > 0 ? rnd(-shake, shake) : 0, oy = shake > 0 ? rnd(-shake, shake) * 0.5f : 0;

  oled.clearDisplay();
  if (bg == 0) { starsBg(1, 12); kailash(ox); if (ch == 1 || ch == 8) snow(T); }
  else if (bg == 1) cosmos(T);
  else starsBg(1, 20);
  if (ch == 4 && random(0, 100) < 3) lightning(random(10, 118));
  for (int i = 0; i < nShock; i++) { oled.drawCircle(CX, GY + 2, lroundf(shockR[i]), WH); }
  if (showShiva) {
    prabha(ring, inten);
    if (ch == 1 || (ch == 2 && chT < 6) || ch == 8) trishul(100, 22, GY + 1, T);
    // clear the figure's surroundings a little so it reads over the background
    drawShiva(cur, lk, ox, oy);
    lotusBase();
    if (ch == 5 && lk.third > 0.8f)                            // beam from the third eye
      for (int i = 0; i < 3; i++) oled.drawLine(lroundf(headPos.x), lroundf(headPos.y - 3), lroundf(headPos.x + (i - 1) * 30), 0, WH);
  }
  if (showOm) {
    float s = ch == 0 ? mixf(0.4f, 1.6f, sm(u / 4)) : 1.0f;
    float oyy = ch == 0 ? 28 : 14;
    if (ch != 0) oled.fillCircle(CX - 44, 16, 15, BK);
    drawOm(ch == 0 ? CX : CX - 44, ch == 0 ? oyy : 18, ch == 0 ? s : 0.9f, ch == 0 ? fmodf(T * 0.4f, 1) : 0);
  }
  if (caption) {
    int w = strlen(caption) * 6 + 4;
    oled.fillRect((W - w) / 2, 54, w, 10, BK);
    centerText(caption, 55);
  }
  oled.invertDisplay(flash);
  oled.display();
}
