/*
  Pixel Puppy & Bone (v2, smooth rig) - ESP32-C3 + 0.96" SSD1306 OLED + 2x TTP223 touch
  Wiring: OLED SDA -> GPIO8, SCL -> GPIO9   TOUCH1 (NEXT) -> GPIO3   TOUCH2 (PREV) -> GPIO4

  The puppy is a little skeleton rig drawn at full 1x resolution from outlined shapes:
  poses (stand / sit / lie / bow / leap) blend smoothly, legs step in sync with the ground,
  the ear swings on a spring, the tail curls while wagging, turning around is animated.

  2-minute story on loop (16 scenes):
   0:00 Runs in & sits          0:06 Waves "HELLO!"           0:14 Curious "?" looks around
   0:20 Bone drops - "!" hops   0:28 Fetches the bone         0:36 Tosses bone & catches it mid-air
   0:46 Lies down chewing       0:54 Play bow "WOOF!"         1:00 Zoomies!
   1:10 Chases tail -> dizzy    1:16 Rolls over, belly up     1:23 Hops after a butterfly
   1:31 "I LOVE U" hearts       1:37 Happy dance              1:44 Yawns & naps on the bone
   1:54 Wakes, stretches, "BYE!" and runs off with the bone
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
const int GY = 61;                      // ground row (paws touch this)
Adafruit_SSD1306 oled(128, 64, &Wire, -1, I2C_HZ, I2C_HZ);

struct V { float x, y; };
struct Pt { int x, y; };
struct Joints { V hip, sh, head; float haunch; V pBN, pBF, pFN, pFF; float root; };   // paws: Back/Front, Near/Far
enum { EYE_OPEN, EYE_CLOSED, EYE_HAPPY, EYE_X };
struct Eased {               // smoothly follow their targets
  float sit, lie, bow, leap, belly, tilt, hdx, hdy, ear, paw, beg, tailAmp, tailUp, face;
};
const int N_EASED = sizeof(Eased) / sizeof(float);
struct Pose {
  Eased e;
  float x, lift, walk, run, wave, mouth, tongue, squash;
  uint8_t eye; bool blush;
};
enum { B_HIDE, B_WORLD, B_MOUTH };
struct Bone { uint8_t mode; float x, y; bool vert, front; };
struct Fx {
  const char* say; char mark; bool zzz, hearts, notes, stars, sparkle, speed, crumbs, nom;
  float dust; int dustX; bool bfly; float bx, by;
};

// ---------- pose library (local coords: origin on ground under body, facing right, y up = negative) ----------
const Joints J_STAND = {{-9, -14}, {8, -14}, {13, -25}, 4, {-8, 0}, {-11, 0}, {9, 0}, {6, 0}, 3};
const Joints J_SIT   = {{-6, -8},  {3, -14}, {6, -27},  7, {3, -1}, {1, -1}, {5, 0}, {2, 0}, 3};
const Joints J_LIE   = {{-10, -6}, {6, -6},  {13, -12}, 5, {-1, -1}, {-3, -2}, {19, -1}, {17, -2}, 3};
const Joints J_BOW   = {{-9, -17}, {5, -8},  {12, -12}, 4, {-8, 0}, {-11, 0}, {18, -1}, {16, -2}, 3};
const Joints J_LEAP  = {{-9, -14}, {8, -15}, {14, -26}, 4, {-17, -6}, {-15, -8}, {17, -9}, {15, -7}, 3};
const Joints J_BELLY = {{-9, -6},  {7, -6},  {15, -9}, 4, {-9, -22}, {-12, -20}, {7, -23}, {4, -21}, -2};

// ---------- small sprites for props ('#' white, 'o' black, '.' clear) ----------
const char* const BONE[]  = { ".##.......##.", "####.....####", ".###########.", "####.....####", ".##.......##." };
const char* const HEART[] = { ".##.##.", "#######", "#######", ".#####.", "..###..", "...#..." };
const char* const NOTE[]  = { "...####", "...#..#", "...#..#", "...#...", ".###...", "####...", ".##...." };
const char* const BFLY1[] = { "##...##", "###.###", "#######", ".##.##.", "##.#.##" };
const char* const BFLY2[] = { "...#...", "..###..", "..###..", "..###..", "...#..." };
const char* const CLOUD[] = { ".....####.....", "..###....##...", ".#.........##.", "#............#", "##############" };
#define SP(a) a, (int)(sizeof(a) / sizeof(*a))

void spr(const char* const* s, int n, int x, int y, bool rot = false) {
  int w = strlen(s[0]);
  for (int r = 0; r < n; r++)
    for (int c = 0; c < w; c++) {
      char ch = s[r][c];
      if (ch == '.') continue;
      oled.drawPixel(rot ? x + r : x + c, rot ? y + c : y + r, ch == '#' ? WH : BK);
    }
}

// ---------- rig state ----------

// transform state for this frame
float OX, OY, SX = 1, SY = 1, ROT = 0;
V ROTC = {0, -6};
V HEADC; float HT = 0;

float mixf(float a, float b, float k) { return a + (b - a) * k; }
V mixv(V a, V b, float k) { return {mixf(a.x, b.x, k), mixf(a.y, b.y, k)}; }
V add(V a, V b) { return {a.x + b.x, a.y + b.y}; }
float sm(float k) { k = constrain(k, 0.0f, 1.0f); return k * k * (3 - 2 * k); }
float win(float u, float a, float b, float r = 0.3f) { return sm(fminf((u - a) / r, (b - u) / r)); }

V T(V p) {                                   // rig-local -> screen
  if (ROT != 0) {
    float c = cosf(ROT), s = sinf(ROT), dx = p.x - ROTC.x, dy = p.y - ROTC.y;
    p = {ROTC.x + dx * c - dy * s, ROTC.y + dx * s + dy * c};
  }
  return {OX + p.x * SX, OY + p.y * SY};
}
V Hd(float x, float y) {                     // head-local -> rig-local
  float c = cosf(HT), s = sinf(HT);
  return {HEADC.x + x * c - y * s, HEADC.y + x * s + y * c};
}
Pt S(V p) { V s = T(p); return {(int)lroundf(s.x), (int)lroundf(s.y)}; }
Pt SH(float x, float y) { return S(Hd(x, y)); }

void dot(V p, float r, uint16_t c) { Pt s = S(p); oled.fillCircle(s.x, s.y, (int)lroundf(r), c); }
void cap(V a, V b, float r, uint16_t c) {
  V A = T(a), B = T(b);
  int n = max(1, (int)hypotf(B.x - A.x, B.y - A.y));
  for (int i = 0; i <= n; i++)
    oled.fillCircle(lroundf(mixf(A.x, B.x, (float)i / n)), lroundf(mixf(A.y, B.y, (float)i / n)), (int)lroundf(r), c);
}
// draw a group twice: grown black halo, then white body => clean 1px outline
template <class F> void outlined(F f) { f(1.0f, BK); f(0.0f, WH); }
template <class F> void inverted(F f) { f(1.0f, WH); f(0.0f, BK); }

float T_now = 0, tailPh = 0, walkPh = 0;
float earAng = 0.4f, earVel = 0, prevHeadY = 0, headVel = 0;

Joints blendJoints(const Eased& e) {
  float ws = fmaxf(0, 1 - e.sit - e.lie - e.bow - e.leap - e.belly);
  float w[6] = {ws, e.sit, e.lie, e.bow, e.leap, e.belly}, tot = 0;
  for (float x : w) tot += x;
  const Joints* J[6] = {&J_STAND, &J_SIT, &J_LIE, &J_BOW, &J_LEAP, &J_BELLY};
  Joints o = {{0, 0}, {0, 0}, {0, 0}, 0, {0, 0}, {0, 0}, {0, 0}, {0, 0}, 0};
  for (int i = 0; i < 6; i++) {
    float k = w[i] / tot;
    const Joints& j = *J[i];
    o.hip = add(o.hip, {j.hip.x * k, j.hip.y * k});
    o.sh = add(o.sh, {j.sh.x * k, j.sh.y * k});
    o.head = add(o.head, {j.head.x * k, j.head.y * k});
    o.haunch += j.haunch * k;
    o.root += j.root * k;
    o.pBN = add(o.pBN, {j.pBN.x * k, j.pBN.y * k});
    o.pBF = add(o.pBF, {j.pBF.x * k, j.pBF.y * k});
    o.pFN = add(o.pFN, {j.pFN.x * k, j.pFN.y * k});
    o.pFF = add(o.pFF, {j.pFF.x * k, j.pFF.y * k});
  }
  return o;
}

V mouthLocal() { return Hd(10, 7); }

void drawPup(const Pose& p, float dt) {
  const Eased& e = p.e;
  Joints j = blendJoints(e);
  float standW = fmaxf(0, 1 - e.sit - e.lie - e.bow - e.leap - e.belly);

  // ---- gait: legs swing with walk phase (trot) or gallop when running ----
  float amp = (p.walk * 4 + p.run * 3) * fmaxf(standW, e.belly);
  float lift = p.walk * 3 + p.run * 2;
  float off[4] = {0, PI, PI, 0};                       // BN, BF, FN, FF
  if (p.run > 0.5f) { off[1] = 0.5f; off[2] = PI; off[3] = PI + 0.5f; }
  V* paws[4] = {&j.pBN, &j.pBF, &j.pFN, &j.pFF};
  for (int i = 0; i < 4; i++) {
    float a = walkPh + off[i];
    paws[i]->x += amp * sinf(a);
    paws[i]->y -= lift * fmaxf(0, cosf(a)) * (amp > 0.1f) * (1 - e.belly);
  }
  float bob = -(p.walk * 0.8f + p.run * 2) * fabsf(sinf(walkPh)) * standW;
  j.hip.y += bob; j.sh.y += bob * 1.2f; j.head.y += bob * 1.3f;

  // ---- front-leg gestures (sitting) ----
  V rootF = add(j.sh, {0, j.root}), rootB = add(j.hip, {0, j.root});
  if (e.paw > 0.01f) {                                   // give paw / wave
    float a = -0.3f + p.wave;
    V up = add(rootF, {10 * cosf(a), 10 * sinf(a)});
    j.pFN = mixv(j.pFN, up, e.paw);
  }
  if (e.beg > 0.01f) {
    j.pFN = mixv(j.pFN, add(rootF, {6, -4}), e.beg);
    j.pFF = mixv(j.pFF, add(rootF, {5, -2}), e.beg);
  }

  // ---- transform ----
  OX = p.x; OY = GY - p.lift;
  SX = (e.face < 0 ? -1 : 1) * fmaxf(fabsf(e.face), 0.45f) * (2 - p.squash); SY = p.squash;
  ROT = 0;
  HT = e.tilt;
  HEADC = add(j.head, {e.hdx, e.hdy});

  // ---- ear spring (reacts to head bouncing) ----
  if (dt > 0) {                                          // dt == 0: layout-only call, keep spring state
    float hy = T(HEADC).y;
    float v = (hy - prevHeadY) / dt;
    float acc = constrain((v - headVel) / dt, -4000.0f, 4000.0f);
    prevHeadY = hy; headVel = v;
    float target = mixf(0.35f, 2.5f, e.ear);
    earVel += (-60 * (earAng - target) - 7 * earVel - acc * 0.004f) * dt;
    earAng = constrain(earAng + earVel * dt, -0.6f, 3.0f);
  }

  // ---- tail (3 curling segments, behind body) ----
  V spine = {j.sh.x - j.hip.x, j.sh.y - j.hip.y};
  float sl = hypotf(spine.x, spine.y); spine = {spine.x / sl, spine.y / sl};
  V upv = {spine.y, -spine.x};
  V tb = {j.hip.x - spine.x * 5 + upv.x * 3, j.hip.y - spine.y * 5 + upv.y * 3};
  float a0 = atan2f(-spine.y, -spine.x) + 0.9f + e.tailUp * 0.4f;
  V tp[4] = {tb};
  for (int i = 0; i < 3; i++) {
    float a = a0 + 0.35f * i + e.tailAmp * 0.6f * sinf(tailPh - i * 0.8f);
    tp[i + 1] = {tp[i].x + 4 * cosf(a), tp[i].y + 4 * sinf(a)};
  }
  outlined([&](float g, uint16_t c) {
    cap(tp[0], tp[1], 2 + g, c); cap(tp[1], tp[2], 2 + g, c); cap(tp[2], tp[3], 1 + g, c);
  });

  // ---- far legs ----
  outlined([&](float g, uint16_t c) {
    cap(add(rootB, {-2, 0}), j.pBF, 2 + g, c); dot(j.pBF, 2 + g, c);
    cap(add(rootF, {-2, 0}), j.pFF, 2 + g, c); dot(j.pFF, 2 + g, c);
  });
  // ---- body ----
  outlined([&](float g, uint16_t c) {
    cap(j.hip, j.sh, 6 + g, c);
    dot(j.hip, j.haunch + g, c);
    cap(j.sh, HEADC, 4 + g, c);
  });
  // ---- near hind leg (with thigh so the sitting haunch reads) ----
  outlined([&](float g, uint16_t c) {
    if (j.haunch > 4.5f) dot(add(j.hip, {1, 1}), j.haunch - 2 + g, c);
    cap(rootB, j.pBN, 2 + g, c); dot(add(j.pBN, {1, 0}), 2 + g, c);
  });
  // ---- near front leg ----
  outlined([&](float g, uint16_t c) { cap(rootF, j.pFN, 2 + g, c); dot(add(j.pFN, {1, 0}), 2 + g, c); });

  // ---- collar + tag ----
  { V a = Hd(-6, 7), b = Hd(1, 10); cap(a, b, 1, BK); outlined([&](float g, uint16_t c) { dot(Hd(-1, 12), 1 + g, c); }); }

  // ---- head: skull + muzzle ----
  outlined([&](float g, uint16_t c) {
    dot(Hd(0, 0), 10 + g, c);
    cap(Hd(5, 3), Hd(12, 3), 4 + g, c);
    if (p.mouth > 0.05f) cap(Hd(5, 6), Hd(11, 6 + 5 * p.mouth), 2 + g, c);   // lower jaw drops
  });

  // ---- face ----
  if (p.mouth > 0.05f) {                                      // open mouth
    Pt a = SH(6, 5), b = SH(14, 5), cc = SH(12, 6 + 5 * p.mouth);
    oled.fillTriangle(a.x, a.y, b.x, b.y, cc.x, cc.y, BK);
  } else {
    Pt a = SH(7, 6), b = SH(14, 5);
    oled.drawLine(a.x, a.y, b.x, b.y, BK);                    // closed smile
    Pt cc = SH(6, 5); oled.drawPixel(cc.x, cc.y, BK);
  }
  if (p.tongue > 0.05f) {
    float L = 2 + 4 * p.tongue;
    outlined([&](float g, uint16_t c) { cap(Hd(9, 6 + 4 * p.mouth), Hd(9, 6 + 4 * p.mouth + L), 1.5f + g, c); });
  }
  { Pt n = SH(15, 1); oled.fillRoundRect(n.x - 2, n.y - 2, 4, 3, 1, BK); oled.drawPixel(n.x - 1, n.y - 2, WH); }  // nose

  uint8_t eye = p.eye;
  float bl = fmodf(T_now, 3.4f);
  if (eye == EYE_OPEN && bl < 0.16f) eye = (bl < 0.04f || bl > 0.12f) ? 99 : EYE_CLOSED;  // 99 = half-lid
  Pt ec = SH(4, -2);
  switch (eye) {
    case EYE_OPEN:   oled.fillCircle(ec.x, ec.y, 2, BK); oled.drawPixel(ec.x + (SX > 0 ? 1 : -1), ec.y - 1, WH); break;
    case 99:         oled.fillCircle(ec.x, ec.y, 2, BK); oled.drawFastHLine(ec.x - 2, ec.y - 2, 5, WH); oled.drawFastHLine(ec.x - 2, ec.y - 1, 5, WH); break;
    case EYE_CLOSED: { Pt a = SH(2, -1), b = SH(6, -1); oled.drawLine(a.x, a.y, b.x, b.y, BK); } break;
    case EYE_HAPPY:  { Pt a = SH(1, -1), m = SH(4, -4), b = SH(7, -1); oled.drawLine(a.x, a.y, m.x, m.y, BK); oled.drawLine(m.x, m.y, b.x, b.y, BK); } break;
    case EYE_X:      oled.drawLine(ec.x - 2, ec.y - 2, ec.x + 2, ec.y + 2, BK); oled.drawLine(ec.x + 2, ec.y - 2, ec.x - 2, ec.y + 2, BK); break;
  }
  if (p.blush) { Pt b = SH(5, 5); oled.drawLine(b.x - 2, b.y + 1, b.x - 1, b.y - 1, BK); oled.drawLine(b.x, b.y + 1, b.x + 1, b.y - 1, BK); }

  // ---- floppy ear: black with white rim, swings on its spring ----
  V er = Hd(-4, -7);
  V et = {er.x - 9 * sinf(earAng), er.y + 9 * cosf(earAng)};
  inverted([&](float g, uint16_t c) { cap(er, et, 3 + g, c); dot(et, 4 + g, c); });
}

// ---------- props & effects ----------

void drawBone(float cx, float cy, bool vert) {
  int x = lroundf(cx) - (vert ? 2 : 6), y = lroundf(cy) - (vert ? 6 : 2), w = strlen(BONE[0]);
  for (int r = 0; r < 5; r++)                      // black halo so it reads on the white puppy
    for (int c = 0; c < w; c++)
      if (BONE[r][c] == '#') oled.fillRect((vert ? x + r : x + c) - 1, (vert ? y + c : y + r) - 1, 3, 3, BK);
  spr(SP(BONE), x, y, vert);
}
void star4(int x, int y, int s) { oled.drawFastHLine(x - s, y, 2 * s + 1, WH); oled.drawFastVLine(x, y - s, 2 * s + 1, WH); }

Pt headTop() { Pt c = S(Hd(0, 0)); return {c.x, c.y - 11}; }

void bubble(Pt h, const char* s) {
  int w = strlen(s) * 6 + 5;
  int x = constrain(h.x - w / 2, 0, 128 - w), y = max(0, h.y - 16);
  oled.fillRoundRect(x, y, w, 11, 3, WH);
  int tx = constrain(h.x, x + 4, x + w - 4);
  oled.fillTriangle(tx - 2, y + 10, tx + 2, y + 10, tx, y + 13, WH);
  oled.setTextColor(BK); oled.setCursor(x + 3, y + 2); oled.print(s); oled.setTextColor(WH);
}

void drawFx(const Fx& f, const Pose& p) {
  Pt h = headTop();
  Pt m = S(mouthLocal());
  if (f.dust >= 0) {
    int r = 1 + (int)(f.dust * 7);
    oled.drawCircle(f.dustX - r - 2, GY - r, r, WH);
    oled.drawCircle(f.dustX + r + 2, GY - r + 1, max(1, r - 1), WH);
  }
  if (f.speed) {
    int bx = (int)p.x - (p.e.face > 0 ? 24 : -24);
    for (int i = 0; i < 3; i++) oled.drawFastHLine(bx - 4 + (i & 1) * 3, GY - 16 + i * 5, 7, WH);
  }
  if (f.mark) { oled.setTextSize(2); oled.setCursor(h.x - 5, max(0, h.y - 16)); oled.print(f.mark); oled.setTextSize(1); }
  if (f.zzz)
    for (int i = 0; i < 3; i++) {
      float q = fmodf(T_now * 0.45f + i / 3.0f, 1);
      oled.setTextSize(q > 0.55f ? 2 : 1);
      oled.setCursor(h.x + 8 + q * 14, h.y + 2 - q * 22);
      oled.print('Z');
      oled.setTextSize(1);
    }
  if (f.hearts)
    for (int i = 0; i < 3; i++) {
      float q = fmodf(T_now * 0.5f + i / 3.0f, 1);
      spr(SP(HEART), h.x - 22 + i * 16 + (int)(3 * sinf(T_now * 4 + i)), h.y + 4 - (int)(q * 30));
    }
  if (f.notes)
    for (int i = 0; i < 2; i++) {
      float q = fmodf(T_now * 0.5f + i * 0.5f, 1);
      spr(SP(NOTE), (i ? 104 : 16) + (int)(4 * sinf(T_now * 3 + i)), 46 - (int)(q * 40));
    }
  if (f.stars)
    for (int i = 0; i < 3; i++) {
      float a = T_now * 5 + i * 2.09f;
      star4(h.x + (int)(cosf(a) * 13), h.y - 2 + (int)(sinf(a) * 3), 1);
    }
  if (f.sparkle) {
    static const int8_t pt[][2] = {{-28, -10}, {26, -18}, {-22, 12}, {30, 6}};
    for (int i = 0; i < 4; i++) {
      int s = (int)(3 * fmaxf(0, sinf(T_now * 4 + i * 1.7f)));
      if (s) star4((int)p.x + pt[i][0], 34 + pt[i][1], s);
    }
  }
  if (f.crumbs)
    for (int i = 0; i < 3; i++) oled.drawPixel(m.x + random(-7, 8), m.y + random(-4, 4), WH);
  if (f.nom && fmodf(T_now, 1.0f) < 0.6f) {
    bool alt = ((int)T_now) & 1;
    oled.setCursor(alt ? 98 : 104, alt ? 22 : 30);
    oled.print("nom");
  }
  if (f.bfly) spr(((int)(T_now * 10)) & 1 ? BFLY1 : BFLY2, 5, (int)f.bx - 3, (int)f.by - 2);
  if (f.say) bubble(h, f.say);
}

// ---------- the story ----------
bool near(float u, const float* ts, int n, float before, float after) {
  for (int i = 0; i < n; i++) if (u > ts[i] - before && u < ts[i] + after) return true;
  return false;
}
// hop helper: lift + leap weight + landing squash
void hop(Pose& p, float u, float start, float dur, float h) {
  float k = (u - start) / dur;
  if (k > 0 && k < 1) { p.lift = h * sinf(k * PI); p.e.leap = sm(sinf(k * PI) * 2); p.e.sit = 0; }
  if (k >= 1 && k < 1.25f) p.squash = 1 - 0.18f * sinf((k - 1) / 0.25f * PI);
  if (k > -0.2f && k <= 0) p.squash = 1 - 0.12f * sinf((k + 0.2f) / 0.2f * PI);     // crouch before
}

const float DUR[] = {6, 8, 6, 8, 8, 10, 8, 6, 10, 6, 7, 8, 6, 7, 10, 6};   // = 120 s
const int N_SCENES = sizeof(DUR) / sizeof(*DUR);
const float BONE_X = 84, BONE_Y = 58;

Pose base() {
  Pose p;
  p.e = Eased{1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0.6f, 0, 1};
  p.x = 64; p.lift = 0; p.walk = 0; p.run = 0; p.wave = 0; p.mouth = 0; p.tongue = 0; p.squash = 1;
  p.eye = EYE_OPEN; p.blush = false;
  return p;
}
Pt mouthFor(Pose q) {        // where the mouth would be for pose q (uses the target pose, good enough for props)
  drawPup(q, 0);             // sets transform; drawing is cleared afterwards
  return S(mouthLocal());
}

void scene(int s, float u, Pose& p, Bone& b, Fx& f) {
  p = base();
  Eased& e = p.e;
  b = Bone{B_WORLD, BONE_X, BONE_Y, false, false};
  f = Fx{nullptr, 0, false, false, false, false, false, false, false, false, -1, 0, false, 0, 0};

  switch (s) {
    case 0:  // run in, skid, sit
      b.mode = B_HIDE; e.tailAmp = 0.8f;
      if (u < 3.2f) {
        float k = u / 3.2f;
        p.x = -24 + 88 * (1 - (1 - k) * (1 - k));
        e.sit = 0; p.run = 1 - k; p.walk = k; p.tongue = 1 - k; e.ear = 0.2f;
      } else if (u < 3.9f) { e.sit = 0; f.dust = u - 3.2f; f.dustX = 52; }
      break;

    case 1: {  // HELLO!
      b.mode = B_HIDE; e.tailAmp = 0.9f;
      bool waving = u > 1 && u < 7;
      if (waving) { e.paw = 1; p.wave = 0.5f * sinf(u * 9) * win(u, 1.4f, 6.6f); p.eye = EYE_HAPPY; p.blush = true; e.tilt = -0.1f; }
      if ((u > 1.3f && u < 1.6f) || (u > 1.8f && u < 2.1f)) p.mouth = 0.8f;
      else if (waving) { p.mouth = 0.3f; p.tongue = 0.6f; }
      if (u > 1.3f && u < 6.6f) f.say = "HELLO!";
    } break;

    case 2:  // curious
      b.mode = B_HIDE; e.tailAmp = 0.3f;
      if (u > 0.5f && u < 3.2f) { f.mark = '?'; e.tilt = u < 1.8f ? 0.35f : -0.3f; e.ear = 0.6f; }
      if (u > 3.6f && u < 4.8f) e.face = -1;
      break;

    case 3:  // bone falls from the sky
      b.x = 100;
      if (u < 1.0f)      b.y = -6 + (BONE_Y + 6) * u * u;
      else if (u < 1.5f) b.y = BONE_Y - 8 * sinf(PI * (u - 1) / 0.5f);
      else               b.y = BONE_Y;
      b.vert = u < 1.5f && (((int)(u * 12)) & 1);
      e.tilt = u < 1.3f ? -0.25f * sm(u) : 0.1f;
      if (u > 1.2f && u < 2.4f) { f.mark = '!'; e.ear = 1; }
      if (u >= 2.2f) { e.sit = 0; e.tailAmp = 1; }
      if (u >= 2.4f && u < 6) {
        float c = fmodf(u - 2.4f, 0.9f);
        hop(p, c, 0.15f, 0.6f, 10);
        p.eye = EYE_HAPPY; p.tongue = 0.8f; p.mouth = 0.3f;
      }
      break;

    case 4:  // fetch
      b.x = 100; e.sit = 0; e.tailAmp = 0.8f;
      if (u < 1.3f) { p.x = 64 + 14 * sm(u / 1.3f); p.walk = 1; }
      else if (u < 2.3f) {
        p.x = 78;
        float d = u < 1.9f ? sm((u - 1.3f) / 0.4f) : 1 - sm((u - 1.9f) / 0.4f);
        e.tilt = 0.5f * d; e.hdy = 5 * d; e.hdx = 2 * d;
        if (u > 1.6f) {
          Pose q = p; q.e.tilt = 0.5f; q.e.hdy = 5; q.e.hdx = 2;
          Pt m = mouthFor(q);
          float k = sm((u - 1.6f) / 0.3f);
          b.x = mixf(100, m.x, k); b.y = mixf(BONE_Y, m.y, k);
          if (u > 1.9f) b.mode = B_MOUTH;
        }
      } else {
        b.mode = B_MOUTH;
        if (u < 2.8f)      { p.x = 78; p.eye = EYE_HAPPY; e.tailAmp = 1; }
        else if (u < 4.1f) { e.face = -1; p.x = 78 - 22 * sm((u - 2.8f) / 1.3f); p.walk = 1; }
        else if (u < 4.4f) { p.x = 56; }
        else if (u < 5.2f) { p.x = 56 + 8 * sm((u - 4.4f) / 0.8f); p.walk = 1; }
        else               { e.sit = 1; p.eye = EYE_HAPPY; e.tailAmp = 1; f.sparkle = u < 7; e.tilt = -0.1f; }
      }
      break;

    case 5: {  // toss & catch x2
      float c = fmodf(u, 5);
      b.mode = B_MOUTH; e.tailAmp = 0.7f;
      if (c < 0.6f)      e.tilt = -0.5f * sm(c / 0.5f);
      else if (c < 1.5f) e.tilt = -0.45f;
      else if (c < 2.9f) { e.tilt = -0.2f; hop(p, c, 1.6f, 1.0f, 20); e.ear = 0.5f; }
      else               { p.eye = EYE_HAPPY; e.tailAmp = 1; f.sparkle = c < 4.2f; }
      if (c > 2.6f && c < 2.9f) { f.dust = c - 2.6f; f.dustX = 64; }
      if (c >= 0.6f && c < 2.1f) {                         // bone flies up, spinning
        Pose st = base(); st.e.tilt = -0.5f;
        Pt a = mouthFor(st), z = mouthFor(p);
        float k = (c - 0.6f) / 1.5f;
        b.mode = B_WORLD; b.front = true;
        b.x = mixf(a.x, z.x, k); b.y = mixf(a.y, z.y, k) - 110 * k * (1 - k);
        b.vert = ((int)(c * 10)) & 1;
      }
    } break;

    case 6:  // lie down & chew
      e.tailAmp = 0.3f;
      if (u < 0.6f) { b.mode = B_MOUTH; break; }
      e.sit = 0; e.lie = 1; b.front = true;
      b.x = 64 + 19; b.y = GY - 4;
      {
        float ch = sinf(u * 9);
        e.tilt = 0.25f + 0.08f * ch; e.hdy = 1 + ch;
        p.mouth = ch > 0 ? 0 : 0.5f;
      }
      p.eye = EYE_HAPPY; f.crumbs = true; f.nom = true;
      break;

    case 7: {  // play bow + WOOF
      static const float barks[] = {1.5f, 2.1f, 3.6f, 4.2f};
      e.sit = 0; e.bow = u < 0.4f ? 0 : 1; e.tailAmp = 1.2f; e.tailUp = 1;
      if (near(u, barks, 4, 0.15f, 0.15f)) { p.mouth = 1; p.lift = 2; e.ear = 0.7f; }
      if (near(u, barks, 4, 0.1f, 0.5f)) f.say = "WOOF!";
    } break;

    case 8: {  // zoomies
      float a = u * 2 * PI * 0.3f, v = cosf(a);
      p.x = 64 + 40 * sinf(a); e.face = v < 0 ? -1 : 1; e.sit = 0;
      p.run = fminf(1, fabsf(v) * 1.5f); p.walk = 1 - p.run;
      p.tongue = 1; p.mouth = 0.3f; p.eye = EYE_HAPPY; e.tailAmp = 1;
      if (fabsf(v) < 0.2f) { f.dust = 0.3f; f.dustX = (int)p.x; }
      f.speed = fabsf(v) > 0.7f;
    } break;

    case 9:  // chase tail -> dizzy
      if (u < 4) {
        e.sit = 0; e.face = (((int)(u / 0.35f)) & 1) ? -1 : 1; p.walk = 1;
        p.eye = EYE_HAPPY; e.tailAmp = 1.3f; e.tilt = 0.2f;
      } else { p.eye = EYE_X; f.stars = true; e.tailAmp = 0; e.tilt = 0.2f * sinf(u * 5); }
      break;

    case 10:  // roll over, belly up
      e.sit = 0; e.lie = 1; e.tailAmp = 0.8f;
      if (u > 0.8f && u < 6.0f) {
        e.lie = 0; e.belly = 1; e.tilt = -1.0f;
        p.walk = u > 1.3f && u < 5.5f ? 1 : 0;
        p.eye = EYE_HAPPY; p.tongue = 0.8f; p.mouth = 0.4f; f.sparkle = u > 1.3f && u < 5.5f;
      }
      if (u >= 6.2f) { e.lie = 0; }
      break;

    case 11: {  // butterfly
      static const float hops[] = {2, 4, 5.5f};
      f.bfly = true;
      f.bx = 64 + 36 * sinf(u * 1.1f); f.by = 16 + 9 * sinf(u * 2.3f);
      if (u > 7) { f.bx += (u - 7) * 60; f.by -= (u - 7) * 30; }
      e.sit = 0; e.face = cosf(u * 1.1f) < 0 ? -1 : 1; e.tailAmp = 0.8f;
      e.tilt = -0.35f; e.ear = 0.4f;
      for (float h : hops) {
        hop(p, u, h, 0.6f, 14);
        if (u > h + 0.15f && u < h + 0.45f) p.mouth = 0.9f;
      }
    } break;

    case 12:  // love
      p.eye = EYE_HAPPY; p.blush = true; e.tailAmp = 1; f.hearts = true;
      e.tilt = 0.2f * sinf(u * 2);
      if (u > 1 && u < 4.5f) f.say = "I LOVE U";
      break;

    case 13:  // dance
      e.beg = ((int)(u * 2)) & 1 ? 1 : 0.6f;
      p.lift = 3 * fabsf(sinf(u * 2 * PI));
      e.face = (((int)(u / 1.4f)) & 1) ? -1 : 1;
      e.tilt = 0.15f * sinf(u * 2 * PI);
      p.eye = EYE_HAPPY; p.tongue = 0.7f; p.mouth = 0.3f; e.tailAmp = 1.1f; f.notes = true;
      break;

    case 14:  // yawn & nap on the bone
      e.tailAmp = 0; p.eye = EYE_CLOSED;
      if (u < 1.6f) {
        float y = win(u, 0.2f, 1.4f, 0.4f);
        p.mouth = y; p.tongue = 0.3f * y; e.tilt = -0.35f * y;
      } else {
        e.sit = 0; e.lie = 1;
        if (u > 2) { e.tilt = 0.3f; e.hdy = 2 + 0.7f * sinf(u * 1.6f); f.zzz = true; }
      }
      break;

    case 15:  // wake up, stretch, BYE!, run off with bone
      if (u < 0.6f)      { e.sit = 0; e.lie = 1; p.eye = EYE_CLOSED; e.tailAmp = 0; e.tilt = 0.3f; e.hdy = 2; }
      else if (u < 1.3f) { e.sit = 0; e.lie = 1; e.ear = 1; f.mark = '!'; }
      else if (u < 2.1f) { e.sit = 0; e.bow = 1; p.eye = EYE_CLOSED; p.mouth = 0.6f; }
      else if (u < 3.0f) {
        e.sit = 0;
        if (u > 2.3f) {
          float d = u < 2.65f ? sm((u - 2.3f) / 0.3f) : 1 - sm((u - 2.65f) / 0.3f);
          e.tilt = 0.5f * d; e.hdy = 5 * d; e.hdx = 2 * d;
          Pose q = p; q.e.tilt = 0.5f; q.e.hdy = 5; q.e.hdx = 2;
          Pt m = mouthFor(q);
          float k = sm((u - 2.3f) / 0.3f);
          b.x = mixf(BONE_X, m.x, k); b.y = mixf(BONE_Y, m.y, k);
          if (u > 2.6f) b.mode = B_MOUTH;
        }
      } else if (u < 4.6f) { b.mode = B_MOUTH; e.paw = 1; p.wave = 0.5f * sinf(u * 9); p.eye = EYE_HAPPY; e.tailAmp = 1; f.say = "BYE!"; }
      else { b.mode = B_MOUTH; e.sit = 0; p.x = 64 + 96 * sm((u - 4.6f) / 1.4f); p.run = 1; e.tailAmp = 1; }
      break;
  }
}

// ---------- main ----------
int sceneI = 0;
float sceneT = 0;
bool prevN, prevP;
uint32_t lastUs;
float cloudX[2] = {20, 90};
Eased cur;
float prevX = 64;

void setup() {
  pinMode(PIN_NEXT, INPUT);
  pinMode(PIN_PREV, INPUT);
  Wire.begin(SDA_PIN, SCL_PIN);
  if (!oled.begin(SSD1306_SWITCHCAPVCC, OLED_ADDR, true, false)) for (;;) delay(1000);
  oled.setTextColor(WH);
  cur = base().e;
  lastUs = micros();
}

void loop() {
  uint32_t now = micros();
  float dt = fminf((now - lastUs) / 1e6f, 0.05f);
  lastUs = now;
  T_now += dt; sceneT += dt;
  if (sceneT >= DUR[sceneI]) { sceneT -= DUR[sceneI]; sceneI = (sceneI + 1) % N_SCENES; }

  bool n = digitalRead(PIN_NEXT) == TOUCH_ON, pv = digitalRead(PIN_PREV) == TOUCH_ON;
  if (n && !prevN)  { sceneI = (sceneI + 1) % N_SCENES; sceneT = 0; }
  if (pv && !prevP) { sceneI = (sceneI + N_SCENES - 1) % N_SCENES; sceneT = 0; }
  prevN = n; prevP = pv;

  Pose p; Bone b; Fx f;
  scene(sceneI, sceneT, p, b, f);

  // ease pose weights / head / ears / facing toward targets
  float k = 1 - expf(-dt * 9), kf = 1 - expf(-dt * 14);
  float* c = (float*)&cur;
  const float* g = (const float*)&p.e;
  for (int i = 0; i < N_EASED; i++) c[i] += (g[i] - c[i]) * (i == N_EASED - 1 ? kf : k);
  p.e = cur;

  // legs advance with distance travelled (no foot sliding); idle wiggle when rolled over
  float dx = fminf(fabsf(p.x - prevX), 6);
  prevX = p.x;
  walkPh += dx * 0.45f + (p.e.belly > 0.5f ? dt * 14 : 0) + (dx < 0.01f && (p.walk > 0 || p.run > 0) ? dt * 9 : 0);
  tailPh += dt * (6 + 14 * p.e.tailAmp);

  oled.clearDisplay();
  for (int i = 0; i < 2; i++) {
    cloudX[i] -= dt * 3;
    if (cloudX[i] < -16) cloudX[i] = 130;
    spr(SP(CLOUD), (int)cloudX[i], 2 + i * 5);
  }
  oled.drawFastHLine(0, GY + 1, 128, WH);
  static const uint8_t tufts[] = {8, 29, 46, 101, 120};
  for (uint8_t x : tufts) { oled.drawPixel(x, GY, WH); oled.drawPixel(x + 1, GY - 1, WH); oled.drawPixel(x + 2, GY, WH); }

  if (b.mode == B_WORLD && !b.front) drawBone(b.x, b.y, b.vert);
  drawPup(p, dt);
  if (b.mode == B_WORLD && b.front) drawBone(b.x, b.y, b.vert);
  if (b.mode == B_MOUTH) { Pt m = S(mouthLocal()); drawBone(m.x, m.y, false); }
  drawFx(f, p);
  oled.display();
}
