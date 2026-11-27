/*
  NEON BRICKS - brick breaker for a 1.8" ST7735 TFT (160x128) + ESP32 DevKit + 2x TTP223 touch.

  WIRING (same as the other ESP32 DevKit projects)
    TFT VCC->3V3  GND->GND  SCK->GPIO18  SDA->GPIO23  CS->GPIO5  A0->GPIO2  RESET->GPIO4  LED->3V3
    TOUCH1 SIG -> GPIO32 (paddle LEFT)     TOUCH2 SIG -> GPIO33 (paddle RIGHT)

  PLAY: tap BOTH sensors = launch the ball / fire lasers.
  Bricks: neon (1 hit), bright-rimmed (2 hits), metal (unbreakable), red-core explosive (chain reaction).
  Capsules: M multi-ball, W wide paddle, L lasers, S slow ball, F fireball, heart = extra life.
  New pattern every level, best score saved in flash.

  Libraries: Adafruit ST7735 and ST7789, Adafruit GFX.   Board: ESP32 Dev Module.
*/
#include <SPI.h>
#include <Adafruit_GFX.h>
#include <Adafruit_ST7735.h>
#include <Preferences.h>
#include <Fonts/FreeSansBold12pt7b.h>

#define TFT_CS    5
#define TFT_DC    2
#define TFT_RST   4
#define PIN_L     32
#define PIN_R     33
#define TOUCH_ON  HIGH
#define TFT_TAB   INITR_BLACKTAB

const int W = 160, H = 128;
const int COLS = 10, ROWS = 7, BW = 14, BH = 6, BX0 = 5, BY0 = 14;   // brick grid
const float PADDLE_Y = 118;

Adafruit_ST7735 tft(TFT_CS, TFT_DC, TFT_RST);
struct Canvas : GFXcanvas16 { Canvas() : GFXcanvas16(W, H, false) {} void attach(uint16_t* b) { buffer = b; } };
Canvas cv;
GFXcanvas1 big(320, 40);
Preferences prefs;

enum { B_NONE, B_NORMAL, B_STRONG, B_METAL, B_BOMB };
enum { U_MULTI, U_WIDE, U_LASER, U_SLOW, U_FIRE, U_LIFE };
enum State { TITLE, SERVE, PLAY, CLEAR, OVER };
struct Brick { uint8_t type, hp; uint8_t hue; float drop, flash; };
struct Ball  { float x, y, vx, vy; bool on; float tx[8], ty[8]; };
struct Part  { float x, y, vx, vy, life, max; uint16_t c; bool on; };
struct Cap   { uint8_t type; float x, y; bool on; };
struct Las   { float x, y; bool on; };
struct Ring  { float x, y, r, life; uint16_t c; bool on; };
struct Pop   { float x, y, life; int val; bool on; };

Brick grid[ROWS][COLS];
Ball balls[4]; Part parts[300]; Cap caps[4]; Las lasers[12]; Ring rings[8]; Pop pops[6];

// ---------- colour + AA helpers ----------
uint16_t rgb(uint8_t r, uint8_t g, uint8_t b) { return ((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3); }
uint16_t hsv(uint8_t h, uint8_t s, uint8_t v) {
  uint8_t reg = h / 43, rem = (h - reg * 43) * 6;
  uint8_t p = (v * (255 - s)) >> 8, q = (v * (255 - ((s * rem) >> 8))) >> 8, t = (v * (255 - ((s * (255 - rem)) >> 8))) >> 8;
  switch (reg) { case 0: return rgb(v, t, p); case 1: return rgb(q, v, p); case 2: return rgb(p, v, t); case 3: return rgb(p, q, v); case 4: return rgb(t, p, v); default: return rgb(v, p, q); }
}
const uint8_t BAYER4[4][4] = {{0, 8, 2, 10}, {12, 4, 14, 6}, {3, 11, 1, 9}, {15, 7, 13, 5}};
inline uint16_t dith(int r, int g, int b, int x, int y) {
  int t = BAYER4[y & 3][x & 3];
  r = constrain(r + (t >> 1), 0, 255); g = constrain(g + (t >> 2), 0, 255); b = constrain(b + (t >> 1), 0, 255);
  return ((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3);
}
int SX = 0, SY = 0;
inline void blendPx(int x, int y, uint16_t c, uint8_t a) {
  if ((unsigned)x >= (unsigned)W || (unsigned)y >= (unsigned)H || !a) return;
  uint16_t* p = cv.getBuffer() + y * W + x;
  if (a >= 250) { *p = c; return; }
  uint16_t o = *p;
  uint32_t r = ((c >> 11) * a + (o >> 11) * (255 - a)) >> 8, g = (((c >> 5) & 63) * a + ((o >> 5) & 63) * (255 - a)) >> 8, b = ((c & 31) * a + (o & 31) * (255 - a)) >> 8;
  *p = (r << 11) | (g << 5) | b;
}
inline void addPx(int x, int y, uint16_t c, uint8_t a = 255) {
  if ((unsigned)x >= (unsigned)W || (unsigned)y >= (unsigned)H) return;
  uint16_t* p = cv.getBuffer() + y * W + x;
  uint16_t o = *p;
  int r = (o >> 11) + (((c >> 11) * a) >> 8), g = ((o >> 5) & 63) + ((((c >> 5) & 63) * a) >> 8), b = (o & 31) + (((c & 31) * a) >> 8);
  *p = (min(r, 31) << 11) | (min(g, 63) << 5) | min(b, 31);
}
void aaLine(float x0, float y0, float x1, float y1, float r, uint16_t c, uint8_t alpha = 255, bool add = false) {
  int minx = floorf(fminf(x0, x1) - r - 1), maxx = ceilf(fmaxf(x0, x1) + r + 1), miny = floorf(fminf(y0, y1) - r - 1), maxy = ceilf(fmaxf(y0, y1) + r + 1);
  float dx = x1 - x0, dy = y1 - y0, L2 = dx * dx + dy * dy;
  for (int y = max(0, miny); y <= min(H - 1, maxy); y++)
    for (int x = max(0, minx); x <= min(W - 1, maxx); x++) {
      float t = L2 > 0 ? constrain(((x - x0) * dx + (y - y0) * dy) / L2, 0.0f, 1.0f) : 0;
      float ex = x - (x0 + t * dx), ey = y - (y0 + t * dy), cov = r + 0.5f - sqrtf(ex * ex + ey * ey);
      if (cov > 0) { uint8_t a = (uint8_t)(alpha * fminf(1, cov)); if (add) addPx(x, y, c, a); else blendPx(x, y, c, a); }
    }
}
void aaDisc(float cx, float cy, float r, uint16_t c, uint8_t a = 255, bool add = false) { aaLine(cx, cy, cx, cy, r, c, a, add); }
void glow(float cx, float cy, float r, uint16_t c, uint8_t a) {
  for (int y = max(0, (int)(cy - r)); y <= min(H - 1, (int)(cy + r)); y++)
    for (int x = max(0, (int)(cx - r)); x <= min(W - 1, (int)(cx + r)); x++) {
      float d = hypotf(x - cx, y - cy) / r;
      if (d < 1) addPx(x, y, c, (uint8_t)(a * (1 - d) * (1 - d)));
    }
}
void aaText(const char* s, int x, int y, uint16_t c, bool center = false) {
  big.setFont(&FreeSansBold12pt7b); big.setTextWrap(false); big.setTextColor(1);
  int16_t bx, by; uint16_t tw, th; big.getTextBounds(s, 0, 30, &bx, &by, &tw, &th);
  if (center) x = (W - tw / 2) / 2;
  big.fillScreen(0); big.setCursor(-bx, 30); big.print(s);
  for (int j = 0; j < 20; j++)
    for (int i = 0; i < min(160, (int)tw / 2 + 2); i++) {
      int n = big.getPixel(2 * i, 2 * j) + big.getPixel(2 * i + 1, 2 * j) + big.getPixel(2 * i, 2 * j + 1) + big.getPixel(2 * i + 1, 2 * j + 1);
      if (n) blendPx(x + i, y + j - 8, c, min(255, n * 64));
    }
}
float rnd(float a, float b) { return a + (b - a) * (random(0, 10001) / 10000.0f); }

// ---------- game state ----------
State state = TITLE;
float T = 0, stateT = 0, shake = 0, flash = 0;
float px = 80, pvx = 0, pw = 26, pwTarget = 26, squash = 0;
float wideT = 0, laserT = 0, slowT = 0, fireT = 0, laserCd = 0;
int lives = 3, level = 1, score = 0, best = 0, combo = 0;
bool newBest = false, armed = false;
uint16_t C_WHITE, C_CYAN, C_PINK, C_YELLOW, C_RED, C_GREEN, C_ORANGE;

float ballSpeed() { return (88 + level * 6) * (slowT > 0 ? 0.65f : 1.0f); }

// ---------- levels ----------
void buildLevel(int lv) {
  int pat = (lv - 1) % 6;
  for (int r = 0; r < ROWS; r++)
    for (int c = 0; c < COLS; c++) {
      bool on = false;
      switch (pat) {
        case 0: on = r < 5; break;                                            // full block
        case 1: on = c >= r && c < COLS - r; break;                           // pyramid
        case 2: on = abs(c - 4.5f) + abs(r - 3) * 1.4f < 5.2f; break;         // diamond
        case 3: on = (r + c) % 2 == 0; break;                                 // checker
        case 4: on = r == 1 + (int)(1.5f + 1.5f * sinf(c * 0.9f)) || r == 3 + (int)(1.5f + 1.5f * sinf(c * 0.9f)); break;   // waves
        case 5: { float x = (c - 4.5f) / 4.5f, y = (r - 3) / -3.5f; float q = x * x + y * y - 0.5f; on = q * q * q - x * x * y * y * y < 0.02f; } break;   // heart
      }
      Brick& b = grid[r][c];
      b = Brick{B_NONE, 0, 0, 0, 0};
      if (!on) continue;
      b.type = B_NORMAL; b.hp = 1; b.hue = (uint8_t)(r * 30 + lv * 40);
      int roll = random(100);
      if (lv >= 2 && roll < 12 + lv * 2) { b.type = B_STRONG; b.hp = 2; }
      else if (lv >= 3 && roll > 95 - lv) { b.type = B_METAL; b.hp = 255; }
      else if (roll > 88) b.type = B_BOMB;
      b.drop = -(r * 8 + c * 2 + 40);                                         // falls into place
    }
}
bool levelDone() {
  for (int r = 0; r < ROWS; r++) for (int c = 0; c < COLS; c++) { uint8_t t = grid[r][c].type; if (t == B_NORMAL || t == B_STRONG || t == B_BOMB) return false; }
  return true;
}

// ---------- effects ----------
void burst(float x, float y, int n, uint16_t c, float spd, float life) {
  for (int k = 0; k < n; k++) for (auto& p : parts) if (!p.on) {
    float a = rnd(0, 6.283f), v = spd * rnd(0.3f, 1.0f);
    p = Part{x, y, cosf(a) * v, sinf(a) * v - 20, life * rnd(0.6f, 1.0f), life, c, true};
    break;
  }
}
void ring(float x, float y, uint16_t c) { for (auto& r : rings) if (!r.on) { r = Ring{x, y, 2, 1, c, true}; return; } }
void popup(float x, float y, int v) { for (auto& p : pops) if (!p.on) { p = Pop{x, y, 0.8f, v, true}; return; } }
uint16_t brickColor(const Brick& b) { return b.type == B_METAL ? rgb(150, 160, 175) : b.type == B_BOMB ? C_RED : hsv(b.hue, 220, b.type == B_STRONG ? 255 : 230); }

void resetBall(Ball& b) { for (int i = 0; i < 8; i++) { b.tx[i] = b.x; b.ty[i] = b.y; } }
void serve() {
  for (auto& b : balls) b.on = false;
  balls[0] = Ball{px, PADDLE_Y - 4, 0, 0, true};
  resetBall(balls[0]);
  state = SERVE; stateT = 0; combo = 0;
}
void newGame() {
  lives = 3; level = 1; score = 0; newBest = false;
  wideT = laserT = slowT = fireT = 0; pwTarget = 26;
  for (auto& p : parts) p.on = false; for (auto& c : caps) c.on = false;
  buildLevel(level); px = 80; serve();
}

void breakBrick(int r, int c, bool chain);
void hitBrick(int r, int c, bool fire) {
  Brick& b = grid[r][c];
  if (b.type == B_NONE) return;
  float bx = BX0 + c * (BW + 1) + BW / 2.0f, by = BY0 + r * (BH + 1) + BH / 2.0f;
  if (b.type == B_METAL && !fire) { b.flash = 0.12f; burst(bx, by, 3, C_WHITE, 30, 0.2f); return; }
  if (b.type == B_STRONG && b.hp > 1 && !fire) { b.hp--; b.flash = 0.12f; burst(bx, by, 5, brickColor(b), 35, 0.4f); score += 20; return; }
  breakBrick(r, c, false);
}
void breakBrick(int r, int c, bool chain) {
  Brick& b = grid[r][c];
  if (b.type == B_NONE) return;
  float bx = BX0 + c * (BW + 1) + BW / 2.0f, by = BY0 + r * (BH + 1) + BH / 2.0f;
  uint16_t col = brickColor(b);
  uint8_t type = b.type;
  b.type = B_NONE;
  combo++;
  int pts = (type == B_STRONG ? 60 : type == B_METAL ? 100 : 30) * min(1 + combo / 4, 6);
  score += pts; popup(bx, by - 4, pts);
  burst(bx, by, 10, col, 50, 0.7f);
  if (random(100) < 11) for (auto& cp : caps) if (!cp.on) { cp = Cap{(uint8_t)random(6), bx, by, true}; break; }
  if (type == B_BOMB) {                                        // explosive chain reaction
    shake = fmaxf(shake, 4); ring(bx, by, C_ORANGE); burst(bx, by, 24, C_YELLOW, 70, 0.6f);
    for (int dr = -1; dr <= 1; dr++) for (int dc = -1; dc <= 1; dc++) {
      int rr = r + dr, cc = c + dc;
      if (rr >= 0 && rr < ROWS && cc >= 0 && cc < COLS && grid[rr][cc].type != B_NONE) breakBrick(rr, cc, true);
    }
  } else if (!chain) shake = fmaxf(shake, 1.2f);
}

// ---------- physics ----------
void stepBall(Ball& b, float dt) {
  int steps = 4;
  for (int s = 0; s < steps; s++) {
    float h = dt / steps;
    b.x += b.vx * h; b.y += b.vy * h;
    if (b.x < 3) { b.x = 3; b.vx = fabsf(b.vx); }
    if (b.x > W - 3) { b.x = W - 3; b.vx = -fabsf(b.vx); }
    if (b.y < 11) { b.y = 11; b.vy = fabsf(b.vy); }
    // paddle: angle depends on where it hits
    if (b.vy > 0 && b.y > PADDLE_Y - 4 && b.y < PADDLE_Y + 2 && fabsf(b.x - px) < pw / 2 + 2) {
      float k = constrain((b.x - px) / (pw / 2), -1.0f, 1.0f);
      float a = -PI / 2 + k * 1.05f;
      float sp = ballSpeed();
      b.vx = cosf(a) * sp + pvx * 0.15f; b.vy = sinf(a) * sp;
      b.y = PADDLE_Y - 4; squash = 1; combo = 0;
      burst(b.x, PADDLE_Y - 2, 6, C_CYAN, 35, 0.3f);
    }
    // bricks
    int c = (int)((b.x - BX0) / (BW + 1)), r = (int)((b.y - BY0) / (BH + 1));
    if (r >= 0 && r < ROWS && c >= 0 && c < COLS && grid[r][c].type != B_NONE && grid[r][c].drop >= 0) {
      float cx = BX0 + c * (BW + 1) + BW / 2.0f, cy = BY0 + r * (BH + 1) + BH / 2.0f;
      bool fire = fireT > 0;
      hitBrick(r, c, fire);
      if (!fire || grid[r][c].type == B_METAL) {
        float ox = (b.x - cx) / (BW / 2.0f), oy = (b.y - cy) / (BH / 2.0f);
        if (fabsf(ox) > fabsf(oy)) { b.vx = ox > 0 ? fabsf(b.vx) : -fabsf(b.vx); b.x += b.vx * h * 2; }
        else { b.vy = oy > 0 ? fabsf(b.vy) : -fabsf(b.vy); b.y += b.vy * h * 2; }
      }
    }
  }
  if (fabsf(b.vy) < 25 && b.vy != 0) b.vy = b.vy < 0 ? -25 : 25;   // never get stuck flat
  for (int i = 7; i > 0; i--) { b.tx[i] = b.tx[i - 1]; b.ty[i] = b.ty[i - 1]; }
  b.tx[0] = b.x; b.ty[0] = b.y;
  if (b.y > H + 6) b.on = false;
}

void update(float dt, bool L, bool R, bool both) {
  // paddle
  float acc = (R ? 700 : 0) - (L ? 700 : 0);
  pvx += acc * dt; pvx *= powf(0.002f, dt); pvx = constrain(pvx, -170.0f, 170.0f);
  px += pvx * dt;
  pwTarget = wideT > 0 ? 40 : 26; pw += (pwTarget - pw) * fminf(1, dt * 8);
  px = constrain(px, pw / 2 + 2, W - pw / 2 - 2);
  squash = fmaxf(0, squash - dt * 6);
  if (wideT > 0) wideT -= dt; if (laserT > 0) laserT -= dt; if (slowT > 0) slowT -= dt; if (fireT > 0) fireT -= dt;

  // bricks drop into place at level start
  for (int r = 0; r < ROWS; r++) for (int c = 0; c < COLS; c++) { Brick& b = grid[r][c]; if (b.drop < 0) b.drop = fminf(0, b.drop + dt * 160); if (b.flash > 0) b.flash -= dt; }

  if (state == SERVE) {
    balls[0].x = px; balls[0].y = PADDLE_Y - 4; resetBall(balls[0]);
    if (both || stateT > 3) { float a = -PI / 2 + rnd(-0.4f, 0.4f); balls[0].vx = cosf(a) * ballSpeed(); balls[0].vy = sinf(a) * ballSpeed(); state = PLAY; stateT = 0; }
    return;
  }
  if (state != PLAY) return;

  // lasers
  if (laserT > 0 && both && laserCd <= 0) {
    laserCd = 0.25f;
    for (int s = -1; s <= 1; s += 2) for (auto& l : lasers) if (!l.on) { l = Las{px + s * (pw / 2 - 2), PADDLE_Y - 3, true}; break; }
  }
  if (laserCd > 0) laserCd -= dt;
  for (auto& l : lasers) {
    if (!l.on) continue;
    l.y -= 180 * dt;
    int c = (int)((l.x - BX0) / (BW + 1)), r = (int)((l.y - BY0) / (BH + 1));
    if (l.y < 10) l.on = false;
    else if (r >= 0 && r < ROWS && c >= 0 && c < COLS && grid[r][c].type != B_NONE) { hitBrick(r, c, false); l.on = false; }
  }

  // balls
  int alive = 0;
  for (auto& b : balls) if (b.on) { stepBall(b, dt); if (b.on) alive++; }
  if (!alive) {                                                // lost the ball
    lives--; flash = 0.2f; shake = 4;
    burst(px, PADDLE_Y, 30, C_RED, 60, 0.7f);
    wideT = laserT = slowT = fireT = 0;
    if (lives <= 0) { state = OVER; stateT = 0; armed = false; if (score > best) { best = score; newBest = true; prefs.putInt("best", best); } }
    else serve();
    return;
  }

  // capsules
  for (auto& cp : caps) {
    if (!cp.on) continue;
    cp.y += 32 * dt;
    if (cp.y > H + 6) cp.on = false;
    if (cp.y > PADDLE_Y - 5 && cp.y < PADDLE_Y + 4 && fabsf(cp.x - px) < pw / 2 + 4) {
      cp.on = false; ring(cp.x, PADDLE_Y, C_GREEN); burst(cp.x, PADDLE_Y, 12, C_GREEN, 40, 0.5f); score += 100; popup(cp.x, PADDLE_Y - 10, 100);
      switch (cp.type) {
        case U_MULTI: for (auto& src : balls) if (src.on) { for (int k = 0; k < 2; k++) for (auto& nb : balls) if (!nb.on) { float a = atan2f(src.vy, src.vx) + (k ? 0.5f : -0.5f); nb = Ball{src.x, src.y, cosf(a) * ballSpeed(), sinf(a) * ballSpeed(), true}; resetBall(nb); break; } break; } break;
        case U_WIDE: wideT = 14; break;
        case U_LASER: laserT = 10; break;
        case U_SLOW: slowT = 10; for (auto& b : balls) if (b.on) { b.vx *= 0.65f; b.vy *= 0.65f; } break;
        case U_FIRE: fireT = 7; break;
        case U_LIFE: lives = min(5, lives + 1); break;
      }
    }
  }
  if (levelDone()) { state = CLEAR; stateT = 0; for (auto& b : balls) b.on = false; score += 1000 * level; }
}

void updateFx(float dt) {
  for (auto& p : parts) if (p.on) { p.vy += 120 * dt; p.x += p.vx * dt; p.y += p.vy * dt; p.vx *= powf(0.5f, dt); p.life -= dt; if (p.life <= 0 || p.y > H + 4) p.on = false; }
  for (auto& r : rings) if (r.on) { r.r += 80 * dt; r.life -= dt * 2.5f; if (r.life <= 0) r.on = false; }
  for (auto& p : pops) if (p.on) { p.y -= 18 * dt; p.life -= dt; if (p.life <= 0) p.on = false; }
  if (shake > 0) { shake = fmaxf(0, shake - dt * 16); SX = random(-(int)shake, (int)shake + 1); SY = random(-(int)shake, (int)shake + 1); } else SX = SY = 0;
  if (flash > 0) flash -= dt;
}

// ---------- drawing ----------
void drawBackground() {
  uint16_t* p = cv.getBuffer();
  for (int y = 0; y < H; y++) {
    float k = y / (float)H;
    int r = 14 + 26 * k, g = 6 + 4 * k, b = 34 + 10 * (1 - k);
    for (int x = 0; x < W; x++) *p++ = dith(r, g, b, x, y);
  }
  // perspective neon grid sliding toward the player
  float off = fmodf(T * 10, 12);
  for (int i = 0; i < 6; i++) {
    float z = (i * 12 + off) / 72.0f, y = 66 + z * z * 62;
    aaLine(0, y, W, y, 0.4f, rgb(140, 40, 160), 40 + 70 * z);
  }
  for (int i = -6; i <= 6; i++) aaLine(80 + i * 8, 66, 80 + i * 30, H, 0.4f, rgb(140, 40, 160), 45);
}
void drawBrick(int r, int c) {
  Brick& b = grid[r][c];
  if (b.type == B_NONE) return;
  int x = BX0 + c * (BW + 1) + SX, y = (int)(BY0 + r * (BH + 1) + b.drop) + SY;
  if (y < -BH) return;
  uint16_t col = b.flash > 0 ? C_WHITE : brickColor(b);
  uint16_t dark = (col >> 1) & 0x7BEF;
  cv.fillRoundRect(x, y, BW, BH, 2, dark);
  cv.fillRoundRect(x + 1, y + 1, BW - 2, BH - 3, 1, col);
  cv.drawFastHLine(x + 2, y + 1, BW - 6, C_WHITE);              // shine
  if (b.type == B_STRONG && b.hp > 1) cv.drawRoundRect(x, y, BW, BH, 2, C_WHITE);
  if (b.type == B_METAL) { cv.drawPixel(x + 2, y + 3, rgb(70, 75, 90)); cv.drawPixel(x + BW - 3, y + 3, rgb(70, 75, 90)); }
  if (b.type == B_BOMB) { float pu = 0.5f + 0.5f * sinf(T * 6 + c); aaDisc(x + BW / 2.0f, y + BH / 2.0f, 1.6f, rgb(255, 220 * pu, 60)); }
}
void drawPaddle() {
  float w = pw * (1 + squash * 0.15f), h = 4 * (1 - squash * 0.3f);
  float x = px + SX, y = PADDLE_Y + SY;
  uint16_t col = fireT > 0 ? C_ORANGE : laserT > 0 ? C_PINK : C_CYAN;
  glow(x, y, w / 2 + 6, col, 70);
  aaLine(x - w / 2 + 2, y, x + w / 2 - 2, y, h / 2 + 0.5f, col);
  aaLine(x - w / 2 + 3, y - 0.8f, x + w / 2 - 3, y - 0.8f, 0.5f, C_WHITE, 200);
  if (laserT > 0) for (int s = -1; s <= 1; s += 2) aaLine(x + s * (w / 2 - 2), y - 2, x + s * (w / 2 - 2), y - 5, 0.8f, C_PINK);
}
void drawBall(const Ball& b) {
  uint16_t col = fireT > 0 ? C_ORANGE : C_WHITE;
  for (int i = 7; i >= 1; i--) aaDisc(b.tx[i] + SX, b.ty[i] + SY, 2.2f * (1 - i / 9.0f), fireT > 0 ? C_ORANGE : C_CYAN, 140 * (1 - i / 8.0f), true);
  glow(b.x + SX, b.y + SY, fireT > 0 ? 9 : 6, fireT > 0 ? C_RED : C_CYAN, 140);
  aaDisc(b.x + SX, b.y + SY, 2.4f, col);
}
void drawCap(const Cap& c) {
  static const char L[] = {'M', 'W', 'L', 'S', 'F', 'H'};
  uint16_t col = c.type == U_LIFE ? C_RED : hsv(c.type * 40, 200, 255);
  float x = c.x + SX, y = c.y + SY;
  glow(x, y, 8, col, 90);
  aaLine(x - 5, y, x + 5, y, 3, col);
  aaLine(x - 4, y - 1, x + 4, y - 1, 0.6f, C_WHITE, 160);
  cv.setTextColor(rgb(20, 10, 30)); cv.setCursor(x - 2, y - 3);
  if (c.type == U_LIFE) { aaDisc(x - 1, y - 0.6f, 1.1f, C_WHITE); aaDisc(x + 1, y - 0.6f, 1.1f, C_WHITE); cv.fillTriangle(x - 2, y, x + 2, y, x, y + 2, C_WHITE); }
  else cv.print(L[c.type]);
}
void drawFx() {
  for (auto& p : parts) if (p.on) { float k = p.life / p.max; addPx(p.x + SX, p.y + SY, p.c, 255 * fminf(1, k * 1.6f)); if (k > 0.5f) addPx(p.x + 1 + SX, p.y + SY, p.c, 160 * k); }
  for (auto& r : rings) if (r.on) { int n = 10 + r.r * 1.4f; for (int i = 0; i < n; i++) { float a = i * 6.283f / n; addPx(r.x + cosf(a) * r.r + SX, r.y + sinf(a) * r.r + SY, r.c, 255 * r.life); } }
  for (auto& p : pops) if (p.on) { char b[10]; snprintf(b, sizeof b, "%d", p.val); cv.setTextColor(C_YELLOW); cv.setCursor(p.x - strlen(b) * 3, p.y); cv.print(b); }
  for (auto& l : lasers) if (l.on) { aaLine(l.x, l.y, l.x, l.y + 5, 0.8f, C_PINK, 255, true); addPx(l.x, l.y, C_WHITE); }
}
void drawHud() {
  cv.fillRect(0, 0, W, 10, rgb(10, 5, 20));
  cv.drawFastHLine(0, 10, W, rgb(120, 40, 150));
  for (int i = 0; i < lives; i++) { float x = 5 + i * 8, y = 4; aaDisc(x - 1.4f, y - 0.6f, 1.8f, C_RED); aaDisc(x + 1.4f, y - 0.6f, 1.8f, C_RED); cv.fillTriangle(x - 3, y, x + 3, y, x, y + 4, C_RED); }
  char b[20];
  snprintf(b, sizeof b, "LV%d", level); cv.setTextColor(C_CYAN); cv.setCursor(66, 1); cv.print(b);
  snprintf(b, sizeof b, "%06d", score); cv.setTextColor(C_WHITE); cv.setCursor(W - 37, 1); cv.print(b);
  int k = 0;                                                    // active power-up timers
  auto pip = [&](float t, uint16_t c) { if (t > 0 && !(t < 2 && fmodf(T, 0.3f) < 0.15f)) cv.fillRoundRect(40 + k * 6, 3, 4, 4, 1, c); k++; };
  pip(wideT, hsv(40, 200, 255)); pip(laserT, C_PINK); pip(slowT, hsv(120, 200, 255)); pip(fireT, C_ORANGE);
}

void drawTitle() {
  drawBackground();
  for (int r = 0; r < 3; r++) for (int c = 0; c < COLS; c++) {
    float wave = sinf(T * 2 + c * 0.6f + r) * 2;
    int x = BX0 + c * (BW + 1), y = 50 + r * 8 + wave;
    uint16_t col = hsv(r * 40 + c * 12 + T * 30, 220, 240);
    cv.fillRoundRect(x, y, BW, BH, 2, (col >> 1) & 0x7BEF); cv.fillRoundRect(x + 1, y + 1, BW - 2, BH - 3, 1, col);
  }
  float bx = 80 + sinf(T * 1.7f) * 60, by = 98 - fabsf(sinf(T * 3.4f)) * 18;
  glow(bx, by, 7, C_CYAN, 140); aaDisc(bx, by, 2.4f, C_WHITE);
  aaText("NEON BRICKS", 0, 30, hsv(T * 40, 120, 255), true);
  if (fmodf(T, 1.0f) < 0.65f) { cv.setTextColor(C_WHITE); cv.setCursor(38, 108); cv.print("touch to start"); }
  if (best) { char b[20]; snprintf(b, sizeof b, "BEST %d", best); cv.setTextColor(C_YELLOW); cv.setCursor((W - strlen(b) * 6) / 2, 118); cv.print(b); }
}
void drawOverlay(const char* l1, const char* l2, float k) {
  int y = (int)(-40 + 80 * (1 - powf(1 - fminf(1, k), 3)));
  cv.fillRoundRect(20, y - 16, 120, 42, 8, rgb(20, 10, 40));
  cv.drawRoundRect(20, y - 16, 120, 42, 8, C_PINK);
  aaText(l1, 0, y, C_WHITE, true);
  cv.setTextColor(C_YELLOW); cv.setCursor((W - strlen(l2) * 6) / 2, y + 12); cv.print(l2);
}

// ---------- main ----------
bool prevL, prevR, prevBoth;
uint32_t lastUs;

void setup() {
  pinMode(PIN_L, INPUT);
  pinMode(PIN_R, INPUT);
  cv.attach((uint16_t*)malloc(W * H * 2));
  tft.initR(TFT_TAB);
  tft.setRotation(1);
  tft.setSPISpeed(27000000);
  cv.setTextWrap(false);
  C_WHITE = rgb(255, 255, 255); C_CYAN = rgb(60, 230, 255); C_PINK = rgb(255, 70, 200); C_YELLOW = rgb(255, 230, 80);
  C_RED = rgb(255, 60, 70); C_GREEN = rgb(70, 255, 120); C_ORANGE = rgb(255, 140, 40);
  prefs.begin("bricks", false);
  best = prefs.getInt("best", 0);
  randomSeed(esp_random());
  lastUs = micros();
}

void loop() {
  uint32_t now = micros();
  float dt = fminf((now - lastUs) / 1e6f, 0.04f);
  lastUs = now;
  T += dt; stateT += dt;
  bool L = digitalRead(PIN_L) == TOUCH_ON, R = digitalRead(PIN_R) == TOUCH_ON;
  bool both = L && R, tapAny = (L && !prevL) || (R && !prevR), bothTap = both && !prevBoth;

  switch (state) {
    case TITLE: if (tapAny) newGame(); break;
    case SERVE: case PLAY: update(dt, L && !both, R && !both, state == SERVE ? bothTap : both); break;
    case CLEAR:
      if (fmodf(stateT, 0.35f) < dt) { float x = rnd(20, 140), y = rnd(20, 70); burst(x, y, 30, hsv(random(256), 200, 255), 70, 0.9f); ring(x, y, hsv(random(256), 200, 255)); }
      if (stateT > 2.6f) { level++; buildLevel(level); serve(); }
      break;
    case OVER:
      if (!armed && stateT > 1 && !L && !R) armed = true;
      if (armed && tapAny) newGame();
      break;
  }
  prevL = L; prevR = R; prevBoth = both;
  updateFx(dt);

  if (state == TITLE) drawTitle();
  else {
    drawBackground();
    for (int r = 0; r < ROWS; r++) for (int c = 0; c < COLS; c++) drawBrick(r, c);
    for (auto& cp : caps) if (cp.on) drawCap(cp);
    drawPaddle();
    for (auto& b : balls) if (b.on) drawBall(b);
    drawFx();
    drawHud();
    if (state == SERVE && fmodf(T, 1.0f) < 0.65f) { cv.setTextColor(C_WHITE); cv.setCursor(34, 92); cv.print("tap both: launch"); }
    if (state == CLEAR) drawOverlay("LEVEL CLEAR", "", stateT * 2);
    if (state == OVER) {
      for (int i = 0; i < W * H; i++) { uint16_t c = cv.getBuffer()[i]; cv.getBuffer()[i] = (c >> 1) & 0x7BEF; }
      char b[24]; snprintf(b, sizeof b, newBest ? "NEW BEST %d" : "SCORE %d", score);
      drawOverlay("GAME OVER", b, stateT * 2);
      if (armed && fmodf(T, 1.0f) < 0.65f) { cv.setTextColor(C_WHITE); cv.setCursor(38, 112); cv.print("touch to retry"); }
    }
  }
  if (flash > 0) for (int i = 0; i < W * H; i++) cv.getBuffer()[i] |= rgb(150 * flash / 0.2f, 20, 20);
  tft.drawRGBBitmap(0, 0, cv.getBuffer(), W, H);
}
