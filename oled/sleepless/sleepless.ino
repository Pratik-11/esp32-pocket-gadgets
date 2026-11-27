/*
  SLEEPLESS - a sleepy girl who just can't fall asleep. ESP32-C3 + 0.96" SSD1306 OLED + 2x TTP223
  Wiring: OLED SDA -> GPIO8, SCL -> GPIO9   TOUCH1 (NEXT) -> GPIO3   TOUCH2 (PREV) -> GPIO4

  2-minute night on loop (12 scenes x 10 s), the bedside clock runs from 23:58 to 7:00:
   0:00 Yawning, eyes drooping          0:10 Lies down... eyes snap open
   0:20 Stares at the ceiling, tick tock 0:30 Tossing and turning
   0:40 Counting sheep (bubble)          0:50 Scrolls her phone, glow on face
   1:00 Blanket over head, peeks out     1:10 Too hot! kicks blanket, then shivers
   1:20 Sits up, fluffs the pillow       1:30 4:44 "WHY?!" messy hair
   1:40 Finally drifts off... dawn       1:50 7:00 ALARM! "NOOO"
  Touch skips scenes.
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
const int W = 128, H = 64, MATTRESS_Y = 46;
const float SCENE_SEC = 10;
Adafruit_SSD1306 oled(W, H, &Wire, -1, I2C_HZ, I2C_HZ);

struct V { float x, y; };
struct Pt { int x, y; };
enum Eyes  { E_OPEN, E_WIDE, E_HALF, E_CLOSED, E_SQUINT, E_HAPPYSHUT };
enum Mouth { M_FLAT, M_FROWN, M_YAWN, M_SMILE, M_WAVY, M_SHOUT, M_SMALLO };
struct Eased { float dhx, dhy, tilt, lookX, lookY, brow, sit, ahx, ahy, arm, up, legs, wig; };
const int N_EASED = sizeof(Eased) / sizeof(float);
struct Pose {
  Eased e;
  float mouthAmt;
  uint8_t eyes, mouth;
  bool bags, sweat, shiver, messy, phone, fan;
};
struct Fx {
  const char* say; bool sayRight;
  bool tick, toss, sheep, zzz, ring, dots, angry, hearts;
  float dawn, pillowPunch;
};

// ---------- helpers ----------
float sm(float k) { k = constrain(k, 0.0f, 1.0f); return k * k * (3 - 2 * k); }
float win(float u, float a, float b, float r = 0.4f) { return sm(fminf((u - a) / r, (b - u) / r)); }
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

float T = 0, sceneT = 0;
int sceneI = 0;
float HX, HY, HC = 1, HS = 0;
V Hd(float x, float y) { return {HX + x * HC - y * HS, HY + x * HS + y * HC}; }
Pt PH(float x, float y) { V v = Hd(x, y); return {(int)lroundf(v.x), (int)lroundf(v.y)}; }

V elbowFor(V s, V h, float L1, float L2, int side) {
  float dx = h.x - s.x, dy = h.y - s.y, d0 = hypotf(dx, dy), d = constrain(d0, 1.0f, L1 + L2 - 0.01f);
  float a = (L1 * L1 - L2 * L2 + d * d) / (2 * d), hh = sqrtf(fmaxf(0, L1 * L1 - a * a));
  float ux = dx / d0, uy = dy / d0;
  V p = {s.x + ux * a, s.y + uy * a};
  V e1 = {p.x - uy * hh, p.y + ux * hh}, e2 = {p.x + uy * hh, p.y - ux * hh};
  return (side < 0) == (e1.y > e2.y) ? e1 : e2;             // elbow hangs down
}

// ---------- room ----------
void drawRoom(float dawn, bool ring) {
  // window with moon & stars (dawn brightens it)
  oled.drawRect(3, 3, 30, 22, WH);
  oled.drawFastVLine(18, 3, 22, WH); oled.drawFastHLine(3, 14, 30, WH);
  if (dawn < 0.6f) {
    oled.fillCircle(11, 9, 4, WH); oled.fillCircle(13, 8, 4, BK);   // crescent moon
    static const int8_t st[][2] = {{25, 7}, {29, 11}, {22, 19}, {8, 20}, {28, 20}};
    for (int i = 0; i < 5; i++) {
      int s = (int)(1.6f * fmaxf(0, sinf(T * 2 + i * 1.9f)));
      if (s) star4(st[i][0], st[i][1], s); else oled.drawPixel(st[i][0], st[i][1], WH);
    }
  }
  for (int i = 0; i < (int)(dawn * 9); i++)                      // dawn light, bottom up
    for (int x = 4 + (i & 1); x < 33; x += 2) if (x != 18) oled.drawPixel(x, 23 - i * 2, WH);
  // curtains
  for (int y = 1; y < 27; y += 2) { oled.drawPixel(1, y, WH); oled.drawPixel(34, y + 1, WH); }

  // nightstand + digital clock
  int sh = ring ? random(-1, 2) : 0;
  oled.drawRect(103, 45, 22, 19, WH);
  oled.drawFastHLine(103, 53, 22, WH);
  oled.fillRect(112, 49, 4, 2, WH);
  oled.fillRoundRect(97 + sh, 34, 31, 11, 2, WH);
}
void drawClockTime(int mins, bool ring) {
  int sh = ring ? random(-1, 2) : 0;
  char b[6]; snprintf(b, sizeof b, "%d:%02d", (mins / 60) % 24, mins % 60);
  oled.setTextColor(BK);
  oled.setCursor(98 + sh + (5 - (int)strlen(b)) * 3, 36);
  if (!(ring && fmodf(T, 0.3f) < 0.12f)) oled.print(b);
  oled.setTextColor(WH);
}

void drawBed() {
  oled.drawRect(4, 22, 6, 42, WH);                               // headboard post
  oled.drawRoundRect(2, 20, 10, 4, 1, WH);
  oled.drawFastHLine(8, MATTRESS_Y, 86, WH);                     // mattress
  oled.drawFastHLine(8, 55, 86, WH);                             // bed frame
  oled.drawFastVLine(92, 38, 26, WH);                            // footboard
  oled.drawFastVLine(94, 38, 26, WH);
  oled.drawFastHLine(92, 38, 3, WH);
}

void drawPillow(float squash, float lift) {
  int h = lroundf(12 - 3 * squash), y = lroundf(MATTRESS_Y - h - lift);
  outlined([&](float g, uint16_t c) { oled.fillRoundRect(lroundf(12 - g), lroundf(y - g), lroundf(25 + 2 * g + 4 * squash), lroundf(h + 2 * g), 5, c); });
  oled.drawLine(15, y + 2, 19, y + 4, BK);                       // pillow crease
}

// ---------- the girl ----------
void drawHead(const Pose& p) {
  const Eased& e = p.e;
  float lie = 1 - e.sit;
  // dark hair: spread on the pillow when lying, hanging when sitting
  inverted([&](float g, uint16_t c) {
    oled.fillCircle(lroundf(HX - 1), lroundf(HY - 1), lroundf(11 + g), c);
    if (lie > 0.5f) { cap(Hd(-8, -6), Hd(-13, 4), 4 + g, c); cap(Hd(8, -6), Hd(13, 2), 4 + g, c); }
    else { cap(Hd(-9, 0), Hd(-10, 13), 4 + g, c); cap(Hd(9, 0), Hd(10, 13), 4 + g, c); }
  });
  outlined([&](float g, uint16_t c) { oled.fillCircle(lroundf(HX), lroundf(HY), lroundf(9 + g), c); });
  for (int y = -9; y <= -4; y++)                                 // bangs
    for (int x = -9; x <= 9; x++)
      if (x * x + y * y <= 75) { Pt q = PH(x, y); oled.drawPixel(q.x, q.y, BK); }
  for (int i = -1; i <= 1; i++) {
    Pt a = PH(i * 5 - 3, -4), b = PH(i * 5 + 3, -4), c2 = PH(i * 5, -1);
    oled.fillTriangle(a.x, a.y, b.x, b.y, c2.x, c2.y, BK);
  }
  if (p.messy)
    for (int i = 0; i < 5; i++) {
      Pt a = PH(-8 + i * 4, -9), b = PH(-10 + i * 5 + 2 * sinf(T * 7 + i), -15 - 2 * (i & 1));
      oled.drawLine(a.x, a.y, b.x, b.y, WH);
    }

  uint8_t eyes = p.eyes;
  if ((eyes == E_OPEN || eyes == E_WIDE) && fmodf(T, 3.3f) < 0.12f) eyes = E_CLOSED;
  int lx = lroundf(e.lookX * 1.4f), ly = lroundf(e.lookY * 1.4f);
  for (int s = 0; s < 2; s++) {
    Pt c = PH(s ? 4 : -4, 1);
    int o = s ? -1 : 1;
    switch (eyes) {
      case E_OPEN:   oled.fillCircle(c.x + lx, c.y + ly, 1, BK); break;
      case E_WIDE:   oled.fillCircle(c.x + lx, c.y + ly, 2, BK); oled.drawPixel(c.x + lx + 1, c.y + ly - 1, WH); break;
      case E_HALF:   oled.drawFastHLine(c.x - 2, c.y, 5, BK); oled.fillRect(c.x - 1 + lx, c.y + 1, 3, 1, BK); break;
      case E_CLOSED: oled.drawLine(c.x - 2, c.y, c.x - 1, c.y + 1, BK); oled.drawLine(c.x - 1, c.y + 1, c.x + 1, c.y + 1, BK); oled.drawLine(c.x + 1, c.y + 1, c.x + 2, c.y, BK); break;
      case E_SQUINT: oled.drawLine(c.x - 2 * o, c.y - 2, c.x + 2 * o, c.y, BK); oled.drawLine(c.x + 2 * o, c.y, c.x - 2 * o, c.y + 2, BK); break;
      case E_HAPPYSHUT: oled.drawLine(c.x - 2, c.y + 1, c.x, c.y - 1, BK); oled.drawLine(c.x, c.y - 1, c.x + 2, c.y + 1, BK); break;
    }
    if (p.bags) { oled.drawPixel(c.x - 1, c.y + 3, BK); oled.drawPixel(c.x, c.y + 3, BK); oled.drawPixel(c.x + 1, c.y + 3, BK); }
    Pt a = PH(o * -6, -3 - e.brow * 0.4f), b = PH(o * -1, -3 + e.brow * 1.2f);   // brows
    oled.drawLine(a.x, a.y, b.x, b.y, BK);
  }
  Pt m = PH(0, 5);
  switch (p.mouth) {
    case M_FLAT:   oled.drawFastHLine(m.x - 1, m.y, 3, BK); break;
    case M_FROWN:  oled.drawLine(m.x - 2, m.y + 1, m.x, m.y, BK); oled.drawLine(m.x, m.y, m.x + 2, m.y + 1, BK); break;
    case M_SMILE:  oled.drawLine(m.x - 2, m.y - 1, m.x, m.y, BK); oled.drawLine(m.x, m.y, m.x + 2, m.y - 1, BK); break;
    case M_YAWN:   { int r = 1 + lroundf(2 * p.mouthAmt); oled.fillRoundRect(m.x - 2, m.y - 1, 5, 2 + 2 * r, 2, BK); } break;
    case M_WAVY:   for (int x = -2; x <= 2; x++) oled.drawPixel(m.x + x, m.y + ((x + (int)(T * 8)) & 1), BK); break;
    case M_SHOUT:  oled.fillRoundRect(m.x - 2, m.y - 1, 5, 4, 1, BK); break;
    case M_SMALLO: oled.drawCircle(m.x, m.y, 1, BK); break;
  }
  if (p.sweat) { Pt c = PH(10, -5 + fmodf(T * 6, 6)); oled.fillCircle(c.x, c.y, 2, BK); oled.fillCircle(c.x, c.y, 1, WH); oled.drawPixel(c.x, c.y - 2, WH); }
}

void drawTorso(const Pose& p) {                                  // pajama top when sitting up
  float s = p.e.sit;
  if (s < 0.05f) return;
  int top = lroundf(HY + 7), x = lroundf(HX - 8);
  outlined([&](float g, uint16_t c) { oled.fillRoundRect(lroundf(x - g), lroundf(top - g), lroundf(17 + 2 * g), lroundf(MATTRESS_Y - top + 2 + 2 * g), 5, c); });
  for (int y = top + 4; y < MATTRESS_Y - 2; y += 4) oled.drawPixel(x + 8, y, BK);   // buttons
  oled.drawLine(x + 5, top, x + 8, top + 3, BK); oled.drawLine(x + 8, top + 3, x + 11, top, BK);
}

void drawBlanket(const Pose& p) {
  const Eased& e = p.e;
  float x0 = mixf(33, 36, e.sit), x1 = mixf(91, 74, e.legs);
  float hump = 4 * (1 - e.sit), wig = e.wig;
  int bottom = 53;
  for (int x = (int)x0; x <= (int)x1; x++) {
    float body = hump * expf(-powf((x - 50 - wig * 4) / 11.0f, 2));
    float knees = 3 * expf(-powf((x - 80 + wig * 2) / 7.0f, 2)) * (1 - e.legs);
    float t = 41 - body - knees + (x < x0 + 3 ? (x0 + 3 - x) * 0.5f : 0);
    if (e.up > 0.01f && x < 44) t = mixf(t, 22 + 0.03f * (x - 26) * (x - 26), e.up);   // over the head
    int ti = lroundf(t);
    oled.drawFastVLine(x, ti - 1, 1, BK);
    oled.drawFastVLine(x, ti, bottom - ti, WH);
    oled.drawPixel(x, ti + 3, BK);                               // folded cuff line
    for (int y = ti + 7; y < bottom - 1; y += 5) if (((x + y) % 8) == 0) oled.drawPixel(x, y, BK);   // quilt dots
  }
  oled.drawFastVLine(lroundf(x0) - 1, 20, 34, BK);               // crisp left edge
  oled.drawFastVLine(lroundf(x0) - 1, 40, 14, BK);
}

void drawLegs(const Pose& p) {                                   // kicked out of the blanket
  float k = p.e.legs;
  if (k < 0.05f) return;
  float kick = 4 * sinf(T * 9);
  outlined([&](float g, uint16_t c) {
    cap({72, 46}, {72 + 22 * k, 42 + kick}, 2 + g, c);
    cap({72, 49}, {72 + 21 * k, 48 - kick}, 2 + g, c);
  });
}

void drawArm(const Pose& p) {
  const Eased& e = p.e;
  if (e.arm < 0.5f) return;
  V s = e.sit > 0.5f ? V{HX + 6, HY + 11} : V{36, 43};
  V h = {e.ahx, e.ahy};
  V el = elbowFor(s, h, 10, 10, 1);
  float d = hypotf(h.x - s.x, h.y - s.y);
  if (d > 20) { h = {s.x + (h.x - s.x) * 20 / d, s.y + (h.y - s.y) * 20 / d}; el = {(s.x + h.x) / 2, (s.y + h.y) / 2}; }
  outlined([&](float g, uint16_t c) { cap(s, el, 2 + g, c); cap(el, h, 1 + g, c); oled.fillCircle(lroundf(h.x), lroundf(h.y), lroundf(2 + g), c); });
  if (p.phone) {
    int px = lroundf(h.x) - 3, py = lroundf(h.y) - 9;
    oled.fillRoundRect(px - 1, py - 1, 9, 12, 2, BK);
    oled.drawRoundRect(px, py, 7, 10, 2, WH);
    for (int i = 0; i < 3; i++) oled.drawFastHLine(px + 2, py + 2 + ((i * 3 + (int)(T * 6)) % 7), 3, WH);   // scrolling feed
    for (int i = 0; i < 3; i++) {                                // glow toward her face
      float a = 2.3f + i * 0.35f;
      for (int r = 6; r < 12; r += 2) oled.drawPixel(px + 3 + lroundf(cosf(a) * r), py + 9 + lroundf(sinf(a) * r * 0.6f), WH);
    }
  }
  if (p.fan) { for (int i = 0; i < 2; i++) oled.drawLine(lroundf(h.x) + 4 + i * 3, lroundf(h.y) - 3, lroundf(h.x) + 5 + i * 3, lroundf(h.y) + 3, WH); }
}

// ---------- thought bubble with sheep ----------
void drawSheepBubble(float u) {
  oled.fillRoundRect(40, 1, 58, 26, 9, BK);
  oled.drawRoundRect(40, 1, 58, 26, 9, WH);
  oled.drawCircle(37, 28, 2, WH); oled.drawCircle(33, 31, 1, WH);
  oled.drawFastVLine(70, 15, 9, WH); oled.drawFastVLine(76, 15, 9, WH);   // fence
  oled.drawFastHLine(68, 17, 11, WH); oled.drawFastHLine(68, 21, 11, WH);
  oled.drawFastHLine(43, 24, 52, WH);
  float cyc = 1.3f, k = fmodf(u, cyc) / cyc;
  int count = 1 + (int)(u / cyc) + (int)(sceneT > 0 ? 0 : 0);
  float sx = 48 + k * 40, sy = 20 - 9 * sinf(constrain((k - 0.3f) / 0.45f, 0.0f, 1.0f) * PI);
  int x = lroundf(sx), y = lroundf(sy);
  oled.fillCircle(x - 3, y, 3, WH); oled.fillCircle(x, y - 1, 3, WH); oled.fillCircle(x + 3, y, 3, WH);   // fluffy body
  oled.fillCircle(x + 6, y - 2, 2, WH); oled.drawPixel(x + 7, y - 3, BK);                                 // head + eye
  bool step = fmodf(u * 8, 2) < 1;
  oled.drawFastVLine(x - 3, y + 3, 2 + step, WH); oled.drawFastVLine(x + 3, y + 3, 3 - step, WH);
  char b[6]; snprintf(b, sizeof b, "%d", count);
  oled.setCursor(46, 4); oled.print(b);
}

// ---------- the night ----------
const int CLOCK[] = {1438, 1460, 1485, 1510, 1540, 1575, 1610, 1640, 1670, 1724, 1830, 1860, 1860};   // minutes (24h + after midnight)
Pose base() {
  Pose p;
  p.e = Eased{0, 0, 0, 0, -0.6f, 0, 0, 40, 30, 0, 0, 0, 0};
  p.mouthAmt = 0; p.eyes = E_OPEN; p.mouth = M_FLAT;
  p.bags = p.sweat = p.shiver = p.messy = p.phone = p.fan = false;
  return p;
}

void scene(int s, float u, Pose& p, Fx& f) {
  p = base();
  Eased& e = p.e;
  f = Fx{nullptr, false, false, false, false, false, false, false, false, false, 0, 0};
  switch (s) {
    case 0:  // yawning, drowsy
      e.sit = u < 7 ? 1 : 0;
      p.eyes = E_HALF; e.brow = -0.3f;
      if (u > 1 && u < 3.5f) { p.mouth = M_YAWN; p.mouthAmt = win(u, 1, 3.5f, 0.6f); p.eyes = E_SQUINT; e.tilt = -0.15f;
        e.arm = 1; e.ahx = HX + 3; e.ahy = HY + 6; }
      if (u > 1.5f && u < 3.5f) f.say = "yawn~";
      if (u > 4.5f && u < 6.5f) { f.zzz = true; e.tilt = 0.15f * sinf(u * 2); }
      break;

    case 1:  // lies down, closes eyes... snaps open
      p.eyes = u < 4.5f ? E_CLOSED : E_WIDE; p.mouth = u < 4.5f ? M_SMILE : M_FLAT;
      if (u > 4.5f) { e.lookY = -1; f.dots = u > 6; }
      break;

    case 2:  // staring at the ceiling, tick tock
      p.eyes = E_WIDE; e.lookY = -1; e.lookX = 0.8f * sinf(u * 1.1f);
      f.tick = true; e.brow = -0.3f;
      if (u > 5) { e.lookX = 1; e.lookY = 0; e.tilt = 0.25f; p.mouth = M_FROWN; }   // glares at the clock
      break;

    case 3:  // tossing and turning
      e.tilt = 0.45f * sinf(u * 2.4f); e.wig = sinf(u * 2.4f); e.dhx = 2 * sinf(u * 2.4f);
      p.eyes = E_SQUINT; p.mouth = M_WAVY; f.toss = true;
      if (u > 6 && u < 8.5f) f.say = "hmph!";
      break;

    case 4:  // counting sheep
      p.eyes = u < 7 ? E_HALF : E_WIDE; e.lookY = -1; e.lookX = 0.6f; f.sheep = true;
      p.mouth = u < 7 ? M_SMALLO : M_FROWN;
      break;

    case 5:  // phone
      e.arm = 1; e.ahx = 44; e.ahy = 22; p.phone = true;
      p.eyes = E_WIDE; e.lookX = 0.8f; e.lookY = -0.8f; p.bags = true;
      p.mouth = (fmodf(u, 3) < 1.5f) ? M_SMALLO : M_SMILE;
      break;

    case 6:  // blanket over head, peeks out
      e.up = (u > 0.8f && u < 6.5f) ? 1 : (u >= 6.5f && u < 9 ? 0.45f : 0);
      e.wig = u < 6.5f ? 0.6f * sinf(u * 5) : 0;
      p.eyes = E_WIDE; e.lookX = sinf(u * 3) > 0 ? 1 : -1; p.bags = true;
      break;

    case 7:  // too hot -> kicks blanket -> too cold
      if (u < 4.5f) { e.legs = sm((u - 0.5f) / 0.5f); p.sweat = true; p.mouth = M_WAVY; p.eyes = E_SQUINT;
        e.arm = 1; e.ahx = 38 + 3 * sinf(u * 18); e.ahy = 30; p.fan = true; }
      else { e.legs = 1 - sm((u - 6) / 0.8f); p.shiver = true; p.eyes = E_WIDE; p.mouth = M_WAVY; e.dhx = (fmodf(u * 20, 2) < 1) ? 1 : -1; }
      p.bags = true;
      break;

    case 8:  // sits up, punches & flips the pillow
      e.sit = (u > 0.5f && u < 7.5f) ? 1 : 0;
      p.eyes = E_SQUINT; p.mouth = M_FROWN; e.brow = 0.8f; p.bags = true;
      if (u > 1.5f && u < 6) {
        e.arm = 1;
        bool punch = fmodf(u, 0.8f) < 0.3f;
        e.ahx = punch ? 22 : 34; e.ahy = punch ? 38 : 30;
        f.pillowPunch = punch ? 1 : 0;
      }
      break;

    case 9:  // 4:44 WHY?!
      e.sit = 1; p.messy = true; p.bags = true;
      p.eyes = E_WIDE; e.brow = 1.2f; f.angry = true;
      e.lookX = 1;
      if (u > 2 && u < 6) { f.say = "WHY?!"; p.mouth = M_SHOUT; e.arm = 1; e.ahx = HX + 9; e.ahy = HY - 8; }
      else p.mouth = M_FROWN;
      if (u > 7) { e.sit = 0; p.eyes = E_HALF; e.brow = -0.4f; }
      break;

    case 10:  // finally asleep, dawn creeps in
      f.dawn = sm(u / 10) * 0.7f;
      p.eyes = u < 3 ? E_HALF : E_HAPPYSHUT; p.mouth = u < 3 ? M_FLAT : M_SMILE;
      f.zzz = u > 3; f.hearts = u > 5;
      e.tilt = 0.12f; e.dhy = 0.6f * sinf(u * 1.6f);
      break;

    case 11:  // 7:00 ALARM
      f.dawn = 1;
      if (u < 0.8f) { p.eyes = E_HAPPYSHUT; p.mouth = M_SMILE; }
      else {
        f.ring = true;
        e.sit = 1; p.messy = true; p.bags = true; p.eyes = E_WIDE; e.lookX = 1;
        p.mouth = M_SHOUT; e.dhy = (fmodf(u * 16, 2) < 1) ? -1 : 0;
        if (u > 1.5f && u < 6) { f.say = "NOOO!!"; }
        if (u > 6) { p.mouth = M_FROWN; p.eyes = E_HALF; f.sayRight = true; }
      }
      break;
  }
}

// ---------- main ----------
Eased cur;
bool prevN, prevP;
uint32_t lastUs;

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
  float k = 1 - expf(-dt * 8);
  float* c = (float*)&cur;
  const float* g = (const float*)&p.e;
  for (int i = 0; i < N_EASED; i++) c[i] += (g[i] - c[i]) * k;
  p.e = cur;
  const Eased& e = p.e;

  HX = mixf(24, 30, e.sit) + e.dhx + (p.shiver ? ((int)(T * 30) & 1) : 0);
  HY = mixf(37, 17, e.sit) + e.dhy;
  float tl = e.tilt - 1.5708f * (1 - e.sit);
  HC = cosf(tl); HS = sinf(tl);

  int mins = CLOCK[sceneI] + (int)((CLOCK[sceneI + 1] - CLOCK[sceneI]) * sceneT / SCENE_SEC);
  if (sceneI == 11) mins = 1860;

  oled.clearDisplay();
  drawRoom(f.dawn, f.ring);
  drawClockTime(mins, f.ring);
  drawBed();
  drawPillow(f.pillowPunch, 0);
  drawTorso(p);
  drawHead(p);
  drawBlanket(p);
  drawLegs(p);
  drawArm(p);

  // ---- effects ----
  if (f.tick) { oled.setCursor(fmodf(T, 1) < 0.5f ? 98 : 108, 24); oled.print(fmodf(T, 1) < 0.5f ? "tick" : "tock"); }
  if (f.toss) for (int s = -1; s <= 1; s += 2) for (int i = 0; i < 2; i++) oled.drawFastVLine(lroundf(HX + s * (14 + i * 3)), lroundf(HY - 4 + i), 6, WH);
  if (f.sheep) drawSheepBubble(sceneT);
  if (f.zzz) for (int i = 0; i < 3; i++) {
    float q = fmodf(T * 0.4f + i / 3.0f, 1);
    oled.setTextSize(q > 0.55f ? 2 : 1);
    oled.setCursor(lroundf(HX + 8 + q * 16), lroundf(HY - 10 - q * 18));
    oled.print('z'); oled.setTextSize(1);
  }
  if (f.hearts) for (int i = 0; i < 2; i++) {
    float q = fmodf(T * 0.3f + i * 0.5f, 1);
    int x = 60 + i * 18, y = lroundf(30 - q * 26);
    oled.fillCircle(x - 1, y, 1, WH); oled.fillCircle(x + 1, y, 1, WH); oled.fillTriangle(x - 2, y + 1, x + 2, y + 1, x, y + 3, WH);
  }
  if (f.dots) for (int i = 0; i < 3; i++) if (fmodf(T * 2, 3) >= i) oled.fillCircle(42 + i * 5, 22, 1, WH);
  if (f.angry) {
    Pt c = PH(11, -12);
    int s = 2 + (fmodf(T, 0.4f) < 0.2f);
    for (int k2 = 0; k2 < 4; k2++) { int dx = (k2 & 1 ? 1 : -1), dy = (k2 & 2 ? 1 : -1); oled.drawLine(c.x + dx, c.y + dy * s, c.x + dx * s, c.y + dy, WH); }
  }
  if (p.shiver) for (int s = -1; s <= 1; s += 2) for (int i = 0; i < 3; i++) oled.drawPixel(lroundf(HX + s * (13 + i * 2)), lroundf(HY + 2 * sinf(T * 30 + i)), WH);
  if (f.ring) for (int i = 0; i < 2; i++) {                      // alarm sound waves
    int r = 3 + i * 4 + (int)(fmodf(T * 10, 3));
    oled.drawCircle(112, 39, r + 15, WH);
  }
  if (f.say) bubble(f.sayRight ? 70 : lroundf(HX) - 10, lroundf(HY) - 24, f.say, lroundf(HX));
  oled.display();
}
