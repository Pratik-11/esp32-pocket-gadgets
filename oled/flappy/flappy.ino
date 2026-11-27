/*
  SKY HOP - flappy-style game for ESP32-C3 + 0.96" SSD1306 OLED + 2x TTP223 touch
  Wiring: OLED SDA -> GPIO8, SCL -> GPIO9   TOUCH1 -> GPIO3   TOUCH2 -> GPIO4 (either one = flap)
  Best score is saved in flash.
*/
#include <Wire.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>
#include <Preferences.h>

#define SDA_PIN   8
#define SCL_PIN   9
#define PIN_A     3
#define PIN_B     4
#define TOUCH_ON  HIGH
#define OLED_ADDR 0x3C
#define I2C_HZ    800000UL

#define WH SSD1306_WHITE
#define BK SSD1306_BLACK

// ---------- tuning knobs ----------
const int   W = 128, H = 64, GROUND = 57, BIRD_X = 30;
const float GRAV = 330, FLAP_V = -88, MAX_FALL = 130;    // one flap = ~12px climb, floatier fall   // px/s
const float START_SPEED = 40, MAX_SPEED = 68;             // px/s
const int   PW = 12, CAPW = 16, CAPH = 5, SPACING = 54;   // pillar body, cap, distance between pillars
const int   GAP_START = 33, GAP_MIN = 27;              // opening between pillars (was 27 -> 21)

Adafruit_SSD1306 oled(W, H, &Wire, -1, I2C_HZ, I2C_HZ);
Preferences prefs;

struct Pt { int x, y; };
struct Pipe { float x, gy; bool scored; };
enum State { READY, PLAY, DYING, OVER };

const char* const CLOUD[] = { ".....####.....", "..###....##...", ".#.........##.", "#............#", "##############" };

Pipe pipes[3];
State state = READY;
float by, vy, ang, wingPh, flapT, speed, scroll, stateT, shakeT, flashT, popT, lastGy;
int score, best, ox, oy;   // ox/oy = screen-shake offset
bool newBest, prevIn, armed;
uint32_t lastUs;

// ---------- helpers ----------
float sm(float k) { k = constrain(k, 0.0f, 1.0f); return k * k * (3 - 2 * k); }
int gapH() { return max(GAP_MIN, GAP_START - score / 6); }
float nextGap(float prev) { return constrain(prev + random(-10, 11), 22.0f, 34.0f); }  // keeps both pillars visible
bool touched() { return digitalRead(PIN_A) == TOUCH_ON || digitalRead(PIN_B) == TOUCH_ON; }

bool hitRect(float cx, float cy, float r, float x, float y, float w, float h) {
  float nx = constrain(cx, x, x + w), ny = constrain(cy, y, y + h);
  return (cx - nx) * (cx - nx) + (cy - ny) * (cy - ny) < r * r;
}

void textOutlined(const char* s, int x, int y, int size) {   // white text with black rim
  oled.setTextSize(size);
  oled.setTextColor(BK);
  for (int dx = -1; dx <= 1; dx++)
    for (int dy = -1; dy <= 1; dy++)
      if (dx || dy) { oled.setCursor(x + dx, y + dy); oled.print(s); }
  oled.setTextColor(WH);
  oled.setCursor(x, y); oled.print(s);
  oled.setTextSize(1);
}
void centerText(const char* s, int y, int size, bool outline = true) {
  int x = (W - (int)strlen(s) * 6 * size) / 2;
  if (outline) textOutlined(s, x, y, size);
  else { oled.setTextSize(size); oled.setCursor(x, y); oled.print(s); oled.setTextSize(1); }
}

void resetGame() {
  by = 28; vy = 0; ang = 0; score = 0; newBest = false; speed = START_SPEED;
  lastGy = 28;
  for (int i = 0; i < 3; i++) { lastGy = nextGap(lastGy); pipes[i] = {W + 30.0f + i * SPACING, lastGy, false}; }
  state = READY; stateT = 0;
}

void flap() { vy = FLAP_V; flapT = 0.28f; }

// ---------- drawing ----------
void drawBackground() {
  // distant dotted hills (slow parallax)
  float hs = scroll * 0.25f;
  for (int x = 0; x < W; x += 2) {
    float u = x + hs;
    int y = 48 + (int)(3 * sinf(u * 0.07f) + 2 * sinf(u * 0.13f + 1));
    oled.drawPixel(x + ox, y + oy, WH);
  }
  // clouds (slower)
  for (int i = 0; i < 3; i++) {
    int span = W + 30;
    int x = (int)(i * 52 - scroll * 0.12f) % span;
    if (x < -16) x += span;
    const int ys[] = {6, 14, 9};
    for (int r = 0; r < 5; r++)
      for (int c = 0; CLOUD[r][c]; c++)
        if (CLOUD[r][c] == '#') oled.drawPixel(x + c + ox, ys[i] + r + oy, WH);
  }
}

void drawPipe(const Pipe& p) {
  int x = (int)p.x + ox, g = gapH();
  int top = (int)(p.gy - g / 2.0f) + oy, bot = (int)(p.gy + g / 2.0f) + oy;
  // upper pillar
  oled.fillRect(x, -4, PW, top - CAPH + 4, WH);
  oled.fillRect(x - 2, top - CAPH, CAPW, CAPH, WH);
  // lower pillar
  oled.fillRect(x, bot + CAPH, PW, GROUND - bot - CAPH + oy, WH);
  oled.fillRect(x - 2, bot, CAPW, CAPH, WH);
  // shading: light stripe + dotted shadow side + cap seams
  oled.drawFastVLine(x + 2, -4, top - CAPH + 3, BK);
  oled.drawFastVLine(x + 2, bot + CAPH + 1, GROUND - bot - CAPH + oy, BK);
  for (int y = -4; y < GROUND + oy; y += 2)
    if (y < top - CAPH || y > bot + CAPH) oled.drawPixel(x + PW - 3, y, BK);
  oled.drawFastHLine(x, top - CAPH, PW, BK);
  oled.drawFastHLine(x, bot + CAPH - 1, PW, BK);
  oled.drawFastVLine(x, top - CAPH + 1, CAPH - 2, BK);
  oled.drawFastVLine(x, bot + 1, CAPH - 2, BK);
}

void drawGround() {
  oled.drawFastHLine(0, GROUND + oy, W, WH);
  int s = (int)scroll;
  for (int y = GROUND + 2; y < H; y++)
    for (int x = 0; x < W; x++)
      if (((x + s + (y - GROUND)) % 6) == 0) oled.drawPixel(x + ox, y + oy, WH);
}

void drawBird(float x, float y, float a, float wp) {
  x += ox; y += oy;
  float c = cosf(a), s = sinf(a);
  auto R = [&](float lx, float ly) -> Pt { return {(int)lroundf(x + lx * c - ly * s), (int)lroundf(y + lx * s + ly * c)}; };
  int cx = lroundf(x), cy = lroundf(y);
  Pt t0 = R(-4, 0), t1 = R(-9, -3), t2 = R(-8, 2);                // tail feathers
  oled.fillTriangle(t0.x, t0.y, t1.x, t1.y, t2.x, t2.y, WH);
  Pt b0 = R(3, -2), b1 = R(9, 0), b2 = R(3, 2);                   // beak (behind body rim)
  oled.fillTriangle(b0.x, b0.y, b1.x, b1.y, b2.x, b2.y, WH);
  oled.fillCircle(cx, cy, 6, BK);                                  // round body with rim
  oled.fillCircle(cx, cy, 5, WH);
  Pt m0 = R(5, 1), m1 = R(8, 0);                                   // beak line
  oled.drawLine(m0.x, m0.y, m1.x, m1.y, BK);
  Pt e = R(2, -2);                                                 // big eye + shine
  oled.fillCircle(e.x, e.y, 2, BK);
  oled.drawPixel(e.x + 1, e.y - 1, WH);
  float wy = 4 * cosf(wp);                                         // wing beat
  Pt w0 = R(-2, 1), w1 = R(-6, 1 + wy);
  for (int pass = 0; pass < 2; pass++)
    for (int i = 0; i <= 4; i++)
      oled.fillCircle(w0.x + (w1.x - w0.x) * i / 4, w0.y + (w1.y - w0.y) * i / 4, pass ? 2 : 3, pass ? WH : BK);
}

void drawScore() {
  char buf[8];
  snprintf(buf, sizeof buf, "%d", score);
  int up = popT > 0 ? (int)(3 * sinf(popT / 0.18f * PI)) : 0;
  centerText(buf, 3 - up, 2);
}

void drawPanel() {
  float k = sm(stateT / 0.5f);
  int py = (int)(-44 + 50 * k);
  oled.fillRoundRect(22, py, 84, 42, 5, WH);
  oled.drawRoundRect(24, py + 2, 80, 38, 4, BK);
  oled.setTextColor(BK);
  centerText("GAME OVER", py + 5, 1, false);
  oled.drawFastHLine(34, py + 14, 60, BK);
  char buf[16];
  snprintf(buf, sizeof buf, "SCORE %3d", score);
  oled.setCursor(32, py + 18); oled.print(buf);
  snprintf(buf, sizeof buf, "BEST  %3d", best);
  oled.setCursor(32, py + 28); oled.print(buf);
  if (newBest && fmodf(stateT, 0.5f) < 0.3f) {                     // blinking NEW badge
    oled.fillRoundRect(84, py + 26, 18, 11, 2, BK);
    oled.setTextColor(WH); oled.setCursor(86, py + 28); oled.print("NEW");
  }
  oled.setTextColor(WH);
  if (armed && fmodf(stateT, 1.0f) < 0.65f) centerText("tap to retry", 52, 1);
}

// ---------- main ----------
void setup() {
  pinMode(PIN_A, INPUT);
  pinMode(PIN_B, INPUT);
  Wire.begin(SDA_PIN, SCL_PIN);
  if (!oled.begin(SSD1306_SWITCHCAPVCC, OLED_ADDR, true, false)) for (;;) delay(1000);
  prefs.begin("skyhop", false);
  best = prefs.getInt("best", 0);
  randomSeed(esp_random());
  resetGame();
  lastUs = micros();
}

void loop() {
  uint32_t now = micros();
  float dt = fminf((now - lastUs) / 1e6f, 0.04f);
  lastUs = now;
  stateT += dt;

  bool in = touched(), tap = in && !prevIn;
  prevIn = in;

  // world scrolls unless dead
  if (state == READY || state == PLAY) scroll += speed * dt;

  switch (state) {
    case READY:
      by = 28 + 3 * sinf(stateT * 4);
      ang = 0.15f * cosf(stateT * 4);
      if (tap) { state = PLAY; stateT = 0; flap(); }
      break;

    case PLAY: {
      vy = fminf(vy + GRAV * dt, MAX_FALL);
      by += vy * dt;
      if (tap) flap();
      if (by < -4) { by = -4; vy = 0; }
      float target = vy < 0 ? -0.45f : fminf(1.4f, vy * 0.011f);
      ang += (target - ang) * (1 - expf(-dt * 12));

      speed = fminf(MAX_SPEED, START_SPEED + score * 1.2f);
      bool dead = by + 5 >= GROUND;
      int g = gapH();
      for (auto& p : pipes) {
        p.x -= speed * dt;
        if (p.x < -CAPW) { p.x += 3 * SPACING; lastGy = nextGap(lastGy); p.gy = lastGy; p.scored = false; }
        if (!p.scored && p.x + PW / 2 < BIRD_X) { p.scored = true; score++; popT = 0.18f; }
        float top = p.gy - g / 2.0f, bot = p.gy + g / 2.0f;
        if (hitRect(BIRD_X, by, 4.5f, p.x, -50, PW, top + 50) ||
            hitRect(BIRD_X, by, 4.5f, p.x - 2, top - CAPH, CAPW, CAPH) ||
            hitRect(BIRD_X, by, 4.5f, p.x, bot, PW, GROUND - bot) ||
            hitRect(BIRD_X, by, 4.5f, p.x - 2, bot, CAPW, CAPH)) dead = true;
      }
      if (dead) {
        state = DYING; stateT = 0; shakeT = 0.35f; flashT = 0.07f;
        if (vy < 0) vy = 0;
        if (score > best) { best = score; newBest = true; prefs.putInt("best", best); }
      }
    } break;

    case DYING:                                       // tumble down to the ground
      vy = fminf(vy + GRAV * 1.2f * dt, MAX_FALL * 1.3f);
      by = fminf(by + vy * dt, GROUND - 5);
      ang += (1.57f - ang) * (1 - expf(-dt * 8));
      if (by >= GROUND - 5 && stateT > 0.3f) { state = OVER; stateT = 0; armed = false; }
      break;

    case OVER:
      if (!armed && stateT > 0.7f && !in) armed = true;   // release first: no accidental restart
      if (armed && tap) resetGame();
      break;
  }

  wingPh += dt * (flapT > 0 ? 34 : (state == DYING || state == OVER ? 0 : 11));
  if (flapT > 0) flapT -= dt;
  if (popT > 0) popT -= dt;

  // screen shake + hit flash
  if (shakeT > 0) {
    shakeT -= dt;
    int a = (int)(shakeT / 0.35f * 3 + 0.5f);
    ox = random(-a, a + 1); oy = random(-a, a + 1);
  } else ox = oy = 0;
  if (flashT > 0) { flashT -= dt; oled.invertDisplay(flashT > 0); }

  oled.clearDisplay();
  drawBackground();
  for (auto& p : pipes) drawPipe(p);
  drawGround();
  drawBird(BIRD_X, by, ang, wingPh);

  if (state == READY) {
    centerText("SKY HOP", 4, 2);
    if (fmodf(stateT, 1.0f) < 0.65f) centerText("tap to fly", 44, 1);
    if (best) {
      char buf[12];
      snprintf(buf, sizeof buf, "BEST %d", best);
      textOutlined(buf, W - (int)strlen(buf) * 6 - 2, 24, 1);
    }
  } else if (state == OVER) {
    drawPanel();
  } else {
    drawScore();
  }
  oled.display();
}
