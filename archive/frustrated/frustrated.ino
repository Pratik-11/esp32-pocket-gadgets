/*
  FRUSTRATED - close-up of the girl losing her patience. ESP32-C3 + 0.96" SSD1306 OLED + 2x TTP223
  Wiring: OLED SDA -> GPIO8, SCL -> GPIO9   TOUCH1 (NEXT) -> GPIO3   TOUCH2 (PREV) -> GPIO4

  2-minute loop (12 gestures x 10 s):
   0:00 Arms crossed, pouting, foot tapping   0:10 Big eye-roll + heavy sigh
   0:20 Double facepalm, drags hands down      0:30 Pulls her hair, scribble cloud
   0:40 Throws hands up "UGH!"                 0:50 Clenched fists shaking "GRRR"
   1:00 Cheeks puff up... "pfff"               1:10 Stomping tantrum
   1:20 SCREAM, hands on cheeks                1:30 Counts to ten, breathing... calm
   1:40 *ping* - eye twitch, vein pops         1:50 Grumbles "#@!%" and sulks
  Touch skips gestures.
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
const float SCENE_SEC = 10;
Adafruit_SSD1306 oled(W, H, &Wire, -1, I2C_HZ, I2C_HZ);

struct V { float x, y; };
struct Pt { int x, y; };
enum Eyes  { E_OPEN, E_WIDE, E_HALF, E_CLOSED, E_SQUINT, E_ANGRY, E_TWITCH };
enum Mouth { M_POUT, M_FROWN, M_GRIT, M_SHOUT, M_SCREAM, M_WAVY, M_FLAT, M_O, M_SMILE };
struct Eased { float hx, hy, tilt, lookX, lookY, brow, puff, shoulder, lhx, lhy, rhx, rhy, lhr, rhr; };
const int N_EASED = sizeof(Eased) / sizeof(float);
struct Pose {
  Eased e;
  float bob, shake;                       // instant body motion
  uint8_t eyes, mouth;
  bool blush, angryCheeks, sweat, vein, messy, steam, scribble, crossed;
};
struct Fx { const char* say; bool sigh, pfff, marks, waves, ping, mumble, count; int countN; };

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
void bubble(int x, int y, const char* s, int tailX, bool tailDown = true) {
  int w = strlen(s) * 6 + 5;
  x = constrain(x, 0, W - w); y = constrain(y, 0, H - 11);
  oled.fillRoundRect(x, y, w, 11, 3, WH);
  tailX = constrain(tailX, x + 3, x + w - 3);
  if (tailDown) oled.fillTriangle(tailX - 2, y + 10, tailX + 2, y + 10, tailX, y + 13, WH);
  oled.setTextColor(BK); oled.setCursor(x + 3, y + 2); oled.print(s); oled.setTextColor(WH);
}

float T = 0, sceneT = 0;
int sceneI = 0;
float HX, HY, HC = 1, HS = 0;
V Hd(float x, float y) { return {HX + x * HC - y * HS, HY + x * HS + y * HC}; }
Pt PH(float x, float y) { V v = Hd(x, y); return {(int)lroundf(v.x), (int)lroundf(v.y)}; }

V elbowFor(V s, V h, float L1, float L2, int side) {
  float dx = h.x - s.x, dy = h.y - s.y, d0 = fmaxf(0.01f, hypotf(dx, dy)), d = constrain(d0, 1.0f, L1 + L2 - 0.01f);
  float a = (L1 * L1 - L2 * L2 + d * d) / (2 * d), hh = sqrtf(fmaxf(0, L1 * L1 - a * a));
  float ux = dx / d0, uy = dy / d0;
  V p = {s.x + ux * a, s.y + uy * a};
  V e1 = {p.x - uy * hh, p.y + ux * hh}, e2 = {p.x + uy * hh, p.y - ux * hh};
  return (side < 0) == (e1.x < e2.x) ? e1 : e2;          // elbows point outward
}
void drawArm(V s, V h, float hr, int side, bool fist) {
  const float L1 = 15, L2 = 15;
  float d = hypotf(h.x - s.x, h.y - s.y);
  if (d > L1 + L2) h = {s.x + (h.x - s.x) * (L1 + L2) / d, s.y + (h.y - s.y) * (L1 + L2) / d};
  V e = elbowFor(s, h, L1, L2, side);
  outlined([&](float g, uint16_t c) { cap(s, e, 3 + g, c); cap(e, h, 2 + g, c); oled.fillCircle(lroundf(h.x), lroundf(h.y), lroundf(hr + g), c); });
  if (fist) { oled.drawFastHLine(lroundf(h.x) - 1, lroundf(h.y), 3, BK); oled.drawPixel(lroundf(h.x), lroundf(h.y) - 1, BK); }
  else      { for (int i = -1; i <= 1; i++) oled.drawPixel(lroundf(h.x) + i * 2, lroundf(h.y - hr + 1), BK); }   // finger gaps
}

// ---------- the girl ----------
void drawGirl(const Pose& p) {
  const Eased& e = p.e;
  float sx = p.shake > 0 ? random(-1, 2) * p.shake : 0;
  float bob = p.bob;
  HX = 64 + e.hx + sx; HY = 21 + e.hy + bob - e.shoulder * 0.5f;
  HC = cosf(e.tilt); HS = sinf(e.tilt);
  V shL = {46 + sx, 41 + bob - e.shoulder}, shR = {82 + sx, 41 + bob - e.shoulder};

  // hair behind
  inverted([&](float g, uint16_t c) {
    oled.fillCircle(lroundf(HX), lroundf(HY - 1), lroundf(17 + g), c);
    cap(Hd(-14, 0), Hd(-16, 22), 5 + g, c);
    cap(Hd(14, 0), Hd(16, 22), 5 + g, c);
  });
  // torso (t-shirt)
  outlined([&](float g, uint16_t c) {
    oled.fillRoundRect(lroundf(40 + sx - g), lroundf(38 + bob - e.shoulder - g), lroundf(48 + 2 * g), lroundf(40 + 2 * g), 10, c);
  });
  { int nx = lroundf(64 + sx), ny = lroundf(38 + bob - e.shoulder);
    oled.drawLine(nx - 5, ny, nx, ny + 5, BK); oled.drawLine(nx, ny + 5, nx + 5, ny, BK);
    oled.drawFastVLine(nx - 12, ny + 12, 14, BK); oled.drawFastVLine(nx + 12, ny + 12, 14, BK); }   // shirt folds
  // neck
  outlined([&](float g, uint16_t c) { oled.fillRect(lroundf(HX - 4 - g), lroundf(HY + 11), lroundf(8 + 2 * g), lroundf(38 + bob - e.shoulder - HY - 9), c); });
  // puffed cheeks bulge out
  if (e.puff > 0.05f)
    outlined([&](float g, uint16_t c) { for (int s = -1; s <= 1; s += 2) { Pt q = PH(s * 10, 5); oled.fillCircle(q.x, q.y, lroundf(4 + 3 * e.puff + g), c); } });
  // face
  outlined([&](float g, uint16_t c) { oled.fillCircle(lroundf(HX), lroundf(HY), lroundf(14 + g), c); });
  if (e.puff > 0.05f) for (int s = -1; s <= 1; s += 2) { Pt q = PH(s * 10, 5); oled.fillCircle(q.x, q.y, lroundf(4 + 3 * e.puff), WH); }

  // bangs
  for (int y = -14; y <= -6; y++)
    for (int x = -14; x <= 14; x++)
      if (x * x + y * y <= 190) { Pt q = PH(x, y); oled.drawPixel(q.x, q.y, BK); }
  for (int i = -1; i <= 1; i++) {
    Pt a = PH(i * 8 - 4, -6), b = PH(i * 8 + 4, -6), c2 = PH(i * 8 + (i == 0 ? 1 : 0), -1);
    oled.fillTriangle(a.x, a.y, b.x, b.y, c2.x, c2.y, BK);
  }
  if (p.messy)
    for (int i = 0; i < 7; i++) {
      Pt a = PH(-12 + i * 4, -14), b = PH(-15 + i * 5 + 3 * sinf(T * 9 + i), -22 - 3 * (i & 1));
      oled.drawLine(a.x, a.y, b.x, b.y, WH);
    }
  // bun + pencil
  { V bc = Hd(5, -19);
    inverted([&](float g, uint16_t c) { oled.fillCircle(lroundf(bc.x), lroundf(bc.y), lroundf(6 + g), c); });
    Pt a = PH(-2, -26), b = PH(12, -15);
    oled.drawLine(a.x, a.y, b.x, b.y, WH); oled.drawLine(a.x + 1, a.y, b.x + 1, b.y, WH); }

  // eyes
  uint8_t eyes = p.eyes;
  if ((eyes == E_OPEN || eyes == E_WIDE) && fmodf(T, 3.4f) < 0.12f) eyes = E_CLOSED;
  int lx = lroundf(e.lookX * 2), ly = lroundf(e.lookY * 2);
  for (int s = 0; s < 2; s++) {
    Pt c = PH(s ? 6 : -6, 1);
    int o = s ? -1 : 1;
    uint8_t m = eyes;
    if (m == E_TWITCH) m = (s == 1 && fmodf(T * 12, 2) < 1) ? E_SQUINT : E_OPEN;
    switch (m) {
      case E_OPEN:   oled.fillRoundRect(c.x - 1 + lx, c.y - 2 + ly, 3, 4, 1, BK); oled.drawPixel(c.x + lx, c.y - 1 + ly, WH); break;
      case E_WIDE:   oled.drawCircle(c.x, c.y, 3, BK); oled.fillCircle(c.x + lx / 2, c.y + ly / 2, 1, BK); break;
      case E_HALF:   oled.drawFastHLine(c.x - 3, c.y - 1, 7, BK); oled.fillRect(c.x - 1 + lx, c.y, 3, 2, BK); break;
      case E_CLOSED: oled.drawLine(c.x - 3, c.y, c.x - 1, c.y + 1, BK); oled.drawLine(c.x - 1, c.y + 1, c.x + 1, c.y + 1, BK); oled.drawLine(c.x + 1, c.y + 1, c.x + 3, c.y, BK); break;
      case E_SQUINT: oled.drawLine(c.x - 3 * o, c.y - 2, c.x + 2 * o, c.y, BK); oled.drawLine(c.x + 2 * o, c.y, c.x - 3 * o, c.y + 2, BK); break;
      case E_ANGRY:  oled.fillRect(c.x - 2 + lx, c.y - 1 + ly, 4, 2, BK); oled.drawFastHLine(c.x - 3, c.y - 2, 7, BK); break;
    }
  }
  // brows (+ angry, - worried)
  for (int s = 0; s < 2; s++) {
    float o = s ? 1 : -1;
    Pt a = PH(o * 10, -6 - e.brow * 0.6f), b = PH(o * 3, -6 + e.brow * 2);
    oled.drawLine(a.x, a.y, b.x, b.y, BK);
    oled.drawLine(a.x, a.y + 1, b.x, b.y + 1, BK);
  }
  // mouth
  Pt m = PH(0, 8);
  switch (p.mouth) {
    case M_POUT:   oled.drawLine(m.x - 2, m.y, m.x + 2, m.y - 1, BK); oled.drawPixel(m.x + 2, m.y, BK); break;
    case M_FROWN:  oled.drawLine(m.x - 4, m.y + 2, m.x - 1, m.y, BK); oled.drawLine(m.x - 1, m.y, m.x + 1, m.y, BK); oled.drawLine(m.x + 1, m.y, m.x + 4, m.y + 2, BK); break;
    case M_GRIT:   oled.drawRect(m.x - 4, m.y - 1, 9, 4, BK); for (int i = -2; i <= 2; i += 2) oled.drawFastVLine(m.x + i, m.y - 1, 4, BK); break;
    case M_SHOUT:  oled.fillRoundRect(m.x - 4, m.y - 2, 9, 6, 2, BK); oled.fillRect(m.x - 2, m.y + 2, 5, 1, WH); break;
    case M_SCREAM: oled.fillRoundRect(m.x - 4, m.y - 3, 9, 10, 4, BK); oled.fillRect(m.x - 2, m.y + 4, 5, 2, WH); break;
    case M_WAVY:   for (int x = -4; x <= 4; x++) oled.drawPixel(m.x + x, m.y + ((x + (int)(T * 8)) & 1), BK); break;
    case M_FLAT:   oled.drawFastHLine(m.x - 3, m.y, 7, BK); break;
    case M_O:      oled.drawCircle(m.x, m.y, 2, BK); break;
    case M_SMILE:  oled.drawLine(m.x - 3, m.y - 1, m.x, m.y + 1, BK); oled.drawLine(m.x, m.y + 1, m.x + 3, m.y - 1, BK); break;
  }
  if (p.blush || p.angryCheeks)
    for (int s = -1; s <= 1; s += 2) {
      Pt c = PH(s * 9, 5);
      int n = p.angryCheeks ? 3 : 2;
      for (int i = 0; i < n; i++) oled.drawLine(c.x - 2 + i * 2, c.y + 1, c.x - 1 + i * 2, c.y - 1, BK);
    }
  if (p.sweat) { Pt c = PH(15, -8 + fmodf(T * 6, 8)); oled.fillCircle(c.x, c.y, 2, BK); oled.fillCircle(c.x, c.y, 1, WH); oled.drawPixel(c.x, c.y - 2, WH); oled.drawPixel(c.x, c.y - 3, WH); }
  if (p.vein) {
    Pt c = PH(16, -16);
    int s = 2 + (fmodf(T, 0.35f) < 0.17f);
    for (int k = 0; k < 4; k++) { int dx = (k & 1 ? 1 : -1), dy = (k & 2 ? 1 : -1); oled.drawLine(c.x + dx, c.y + dy * s, c.x + dx * s, c.y + dy, WH); }
  }
  if (p.steam)
    for (int s = -1; s <= 1; s += 2)
      for (int i = 0; i < 2; i++) {
        float q = fmodf(T * 1.2f + i * 0.5f, 1);
        oled.drawCircle(lroundf(HX + s * (20 + q * 6)), lroundf(HY - 16 - q * 8), 1 + (int)(q * 3), WH);
      }
  if (p.scribble)
    for (int i = 0; i < 28; i++) {
      float a = i * 0.9f + T * 7, r = 5 + 2 * sinf(i * 1.7f), a2 = a + 0.9f, r2 = 5 + 2 * sinf((i + 1) * 1.7f);
      oled.drawLine(HX + 28 + cosf(a) * r * 1.5f, HY - 14 + sinf(a) * r * 0.7f, HX + 28 + cosf(a2) * r2 * 1.5f, HY - 14 + sinf(a2) * r2 * 0.7f, WH);
    }

  // arms
  bool fistL = p.crossed || p.angryCheeks, fistR = fistL;
  if (p.crossed) {                                  // arms crossed: right arm under, left on top
    drawArm(shR, {e.rhx, e.rhy}, e.rhr, 1, true);
    drawArm(shL, {e.lhx, e.lhy}, e.lhr, -1, true);
  } else {
    drawArm(shL, {e.lhx + sx, e.lhy + bob}, e.lhr, -1, fistL);
    drawArm(shR, {e.rhx + sx, e.rhy + bob}, e.rhr, 1, fistR);
  }
}

// ---------- gestures ----------
Pose base() {
  Pose p;
  p.e = Eased{0, 0, 0, 0, 0, 0.6f, 0, 0, 40, 60, 88, 60, 3, 3};
  p.bob = 0; p.shake = 0;
  p.eyes = E_OPEN; p.mouth = M_FROWN;
  p.blush = p.angryCheeks = p.sweat = p.vein = p.messy = p.steam = p.scribble = p.crossed = false;
  return p;
}

void scene(int s, float u, Pose& p, Fx& f) {
  p = base();
  Eased& e = p.e;
  f = Fx{nullptr, false, false, false, false, false, false, false, 0};
  switch (s) {
    case 0:  // arms crossed, pout, foot tap, look away
      p.crossed = true; e.lhx = 74; e.lhy = 50; e.rhx = 55; e.rhy = 49;
      p.mouth = M_POUT; e.brow = 0.8f; p.eyes = E_HALF;
      e.lookX = 1; e.tilt = 0.15f; e.hx = 2;
      p.bob = (fmodf(u * 3, 1) < 0.5f) ? 1 : 0;     // foot tapping
      if (u > 3 && u < 5.5f) f.say = "hmph!";
      if (u > 6) { e.lookX = -1; e.tilt = -0.15f; e.hx = -2; }
      break;

    case 1: {  // eye roll + heavy sigh
      p.eyes = E_OPEN; p.mouth = M_FLAT; e.brow = 0.3f;
      if (u > 0.6f && u < 3.2f) { float a = (u - 0.6f) / 2.6f * PI * 1.5f + PI; e.lookX = cosf(a); e.lookY = sinf(a) - 0.2f; e.tilt = -0.1f; }
      if (u > 3.2f && u < 4.2f) { e.lookY = -1; p.eyes = E_HALF; }
      if (u > 4.2f && u < 7.5f) { float b = win(u, 4.2f, 7.5f, 0.8f); e.shoulder = 4 * b; p.eyes = E_CLOSED; p.mouth = M_O; f.sigh = u > 5.5f; e.hy = 2 * b; }
      break;
    }

    case 2:  // double facepalm, drag hands down
      if (u > 0.6f && u < 8) {
        float drag = sm((u - 5) / 2.5f);
        e.lhx = 56; e.lhy = 18 + 14 * drag; e.rhx = 72; e.rhy = 18 + 14 * drag; e.lhr = e.rhr = 5;
        p.eyes = drag > 0.4f ? E_HALF : E_CLOSED; p.mouth = M_FROWN; e.tilt = 0.1f * sinf(u * 4) * win(u, 1.5f, 4.5f); e.hy = 2;
        if (u > 2 && u < 4.5f) f.say = "seriously...";
      } else { p.eyes = E_HALF; e.brow = -0.3f; }
      break;

    case 3:  // pulling hair
      e.lhx = 48; e.lhy = 9; e.rhx = 80; e.rhy = 9; e.lhr = e.rhr = 4;
      p.messy = true; p.scribble = true; p.eyes = E_SQUINT; p.mouth = M_GRIT; e.brow = 1;
      e.tilt = 0.15f * sinf(u * 7); p.shake = 0.6f;
      break;

    case 4:  // hands up UGH
      if (u > 0.8f && u < 6.5f) {
        e.lhx = 24; e.lhy = 10 + 3 * sinf(u * 3); e.rhx = 104; e.rhy = 10 + 3 * sinf(u * 3 + 1);
        e.lhr = e.rhr = 4; p.eyes = E_SQUINT; p.mouth = M_SHOUT; e.tilt = -0.2f; e.hy = -2; e.shoulder = 3;
        if (u > 1.2f && u < 5) f.say = "UGH!!";
      } else { p.eyes = E_HALF; p.mouth = M_FROWN; e.shoulder = 0; }
      break;

    case 5:  // clenched fists shaking GRRR
      e.lhx = 42; e.lhy = 48; e.rhx = 86; e.rhy = 48;
      p.angryCheeks = true; p.vein = true; p.steam = true; p.shake = 1;
      p.eyes = E_ANGRY; p.mouth = M_GRIT; e.brow = 1.4f;
      if (u > 2 && u < 7) f.say = "GRRRR";
      break;

    case 6:  // puffed cheeks -> pfff
      p.crossed = u < 6; e.lhx = 74; e.lhy = 50; e.rhx = 55; e.rhy = 49;
      if (u < 5.5f) { e.puff = sm((u - 0.5f) / 1.2f); p.mouth = M_POUT; p.eyes = E_HALF; e.brow = 0.9f; p.blush = true; }
      else { e.puff = 0; p.mouth = M_O; p.eyes = E_CLOSED; f.pfff = u < 7.5f; }
      break;

    case 7:  // stomping tantrum
      p.bob = -4 * fabsf(sinf(u * 6));
      e.lhx = 44; e.lhy = (sinf(u * 12) > 0) ? 40 : 52; e.rhx = 84; e.rhy = (sinf(u * 12) > 0) ? 52 : 40;
      p.eyes = E_SQUINT; p.mouth = M_SHOUT; e.brow = 1.2f; p.messy = true; f.marks = true;
      e.tilt = 0.12f * sinf(u * 6);
      break;

    case 8:  // scream
      e.lhx = 50; e.lhy = 27; e.rhx = 78; e.rhy = 27; e.lhr = e.rhr = 4;
      if (u > 1 && u < 7) { p.mouth = M_SCREAM; p.eyes = E_SQUINT; f.waves = true; p.messy = true; e.hy = -1; p.shake = 0.5f; f.say = "AAAAAA!!"; }
      else { p.mouth = M_O; p.eyes = E_WIDE; }
      break;

    case 9: {  // counting to ten, calming down
      int n = constrain((int)(u / 0.85f) + 1, 1, 10);
      f.count = true; f.countN = n;
      p.eyes = E_CLOSED; p.mouth = M_FLAT; e.brow = mixf(1.0f, -0.2f, u / 10);
      e.shoulder = 2 + 2 * sinf(u * 2.2f);              // deep breaths
      e.rhx = 88; e.rhy = 30 + ((int)(u / 0.85f) & 1); e.rhr = 3;
      if (u > 8.6f) { p.mouth = M_SMILE; p.eyes = E_HALF; }
      break;
    }

    case 10:  // ping! -> twitch -> vein
      f.ping = u > 0.8f && u < 4;
      if (u < 0.8f) { p.mouth = M_SMILE; p.eyes = E_HALF; }
      else if (u < 5) { p.eyes = E_TWITCH; p.mouth = M_FLAT; e.lookX = 1; e.lookY = -0.5f; e.tilt = 0.08f; }
      else { p.eyes = E_ANGRY; p.vein = true; p.mouth = M_GRIT; e.brow = 1.3f; p.shake = 0.6f; p.angryCheeks = true; }
      break;

    case 11:  // grumbling, sulking
      p.crossed = true; e.lhx = 74; e.lhy = 50; e.rhx = 55; e.rhy = 49;
      p.eyes = E_HALF; p.mouth = M_WAVY; e.brow = 0.9f; e.hy = 3; e.tilt = -0.12f; e.lookX = -0.8f; e.lookY = 0.5f;
      f.mumble = true;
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
  float k = 1 - expf(-dt * 10);
  float* c = (float*)&cur;
  const float* g = (const float*)&p.e;
  for (int i = 0; i < N_EASED; i++) c[i] += (g[i] - c[i]) * k;
  p.e = cur;

  oled.clearDisplay();
  drawGirl(p);

  // ---- effects ----
  if (f.sigh) { float q = fmodf(T * 0.7f, 1); oled.drawCircle(lroundf(HX - 12 - q * 14), lroundf(HY + 12 - q * 6), 2 + (int)(q * 4), WH); }
  if (f.pfff) for (int i = 0; i < 3; i++) { float q = fmodf(T * 1.5f + i * 0.33f, 1); oled.drawCircle(lroundf(HX + 10 + q * 20), lroundf(HY + 9 - q * 4), 1 + (int)(q * 3), WH); }
  if (f.marks) for (int s = -1; s <= 1; s += 2) for (int i = 0; i < 3; i++) {   // !!! tantrum marks
    int x = lroundf(HX + s * (26 + i * 5)), y = 8 + i * 3 + (int)(2 * sinf(T * 10 + i));
    oled.drawFastVLine(x, y, 4, WH); oled.drawPixel(x, y + 6, WH);
  }
  if (f.waves) for (int s = -1; s <= 1; s += 2) for (int i = 0; i < 3; i++) {   // scream sound waves
    int r = 8 + i * 6 + (int)(fmodf(T * 20, 6));
    for (int a = -30; a <= 30; a += 6) {
      float rad = a * PI / 180;
      oled.drawPixel(lroundf(HX + s * (12 + r * cosf(rad))), lroundf(HY + 8 + r * sinf(rad)), WH);
    }
  }
  if (f.ping) {                                             // phone notification
    int x = 104, y = 34 + (fmodf(T * 8, 2) < 1 ? -1 : 1);
    oled.fillRoundRect(x, y, 12, 18, 2, WH); oled.fillRect(x + 2, y + 3, 8, 11, BK);
    oled.fillCircle(x + 11, y, 4, WH); oled.setTextColor(BK); oled.setCursor(x + 9, y - 3); oled.print("!"); oled.setTextColor(WH);
    if (fmodf(T, 0.5f) < 0.3f) { oled.setCursor(98, 22); oled.print("ping"); }
  }
  if (f.count) { char b[8]; snprintf(b, sizeof b, "%d...", f.countN); bubble(92, 4, b, 96); }
  if (f.mumble) {
    static const char* const curses[] = {"#@!%", "grr..", "%&#!", "ugh.."};
    bubble(4, 4, curses[((int)(T / 1.2f)) % 4], 30);
  }
  if (f.say) bubble(lroundf(HX) + (f.say[0] == 's' ? -60 : 18), 2, f.say, lroundf(HX) + 8);
  oled.display();
}
