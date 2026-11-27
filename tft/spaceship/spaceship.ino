/*
  STARFALL - side-scrolling space shooter for a 1.8" ST7735 TFT (160x128) + ESP32 DevKit
  + 2x TTP223 touch sensors.

  WIRING (same as the weather station / Spotify player)
    TFT VCC->3V3  GND->GND  SCK->GPIO18  SDA->GPIO23  CS->GPIO5  A0->GPIO2  RESET->GPIO4  LED->3V3
    TOUCH1 SIG -> GPIO32 (move UP)     TOUCH2 SIG -> GPIO33 (move DOWN)

  PLAY: the ship fires by itself. Dodge, collect power-ups, survive the boss every ~60 s.
    tap BOTH sensors together = BOMB (clears the screen, hurts the boss)
  Power-ups: green P = weapon up, blue S = shield, yellow B = bomb, red heart = life.
  Best score is saved in flash.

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
#define PIN_UP    32
#define PIN_DOWN  33
#define TOUCH_ON  HIGH
#define TFT_TAB   INITR_BLACKTAB

const int W = 160, H = 128;
Adafruit_ST7735 tft(TFT_CS, TFT_DC, TFT_RST);
struct Canvas : GFXcanvas16 { Canvas() : GFXcanvas16(W, H, false) {} void attach(uint16_t* b) { buffer = b; } };
Canvas cv;
GFXcanvas1 big(320, 40);
Preferences prefs;

// ---------- game objects ----------
struct Shot  { float x, y, vx, vy; bool on, enemy; };
struct Enemy { uint8_t type; float x, y, vx, vy, t, r, ang; int hp, maxhp; float flash, cd; bool on; float y0; };
struct Part  { float x, y, vx, vy, life, max; uint16_t c; uint8_t size; bool on; };
struct Ring  { float x, y, r, life; uint16_t c; bool on; };
struct Pop   { float x, y, life; int val; bool on; };
struct Power { uint8_t type; float x, y, t; bool on; };
struct Star  { float x, y, z; };
enum { E_DRONE, E_DIVER, E_TURRET, E_ROCK, E_BOSS };
enum { P_WEAPON, P_SHIELD, P_BOMB, P_LIFE };
enum State { TITLE, PLAY, OVER };

const int NSHOT = 70, NENEMY = 24, NPART = 260, NRING = 10, NPOP = 8, NPOW = 4, NSTAR = 70;
Shot shots[NSHOT]; Enemy en[NENEMY]; Part parts[NPART]; Ring rings[NRING]; Pop pops[NPOP]; Power pows[NPOW]; Star stars[NSTAR];

// ---------- colour + drawing helpers ----------
uint16_t rgb(uint8_t r, uint8_t g, uint8_t b) { return ((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3); }
const uint8_t BAYER4[4][4] = {{0, 8, 2, 10}, {12, 4, 14, 6}, {3, 11, 1, 9}, {15, 7, 13, 5}};
inline uint16_t dith(int r, int g, int b, int x, int y) {
  int t = BAYER4[y & 3][x & 3];
  r = constrain(r + (t >> 1), 0, 255); g = constrain(g + (t >> 2), 0, 255); b = constrain(b + (t >> 1), 0, 255);
  return ((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3);
}
int SX = 0, SY = 0;                                   // screen-shake offset for world objects
inline void blendPx(int x, int y, uint16_t c, uint8_t a) {
  if ((unsigned)x >= (unsigned)W || (unsigned)y >= (unsigned)H || !a) return;
  uint16_t* p = cv.getBuffer() + y * W + x;
  if (a >= 250) { *p = c; return; }
  uint16_t o = *p;
  uint32_t r = ((c >> 11) * a + (o >> 11) * (255 - a)) >> 8, g = (((c >> 5) & 63) * a + ((o >> 5) & 63) * (255 - a)) >> 8, b = ((c & 31) * a + (o & 31) * (255 - a)) >> 8;
  *p = (r << 11) | (g << 5) | b;
}
inline void addPx(int x, int y, uint16_t c, uint8_t a = 255) {   // additive glow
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
void glow(float cx, float cy, float r, uint16_t c, uint8_t a) {     // soft radial glow (additive)
  for (int y = max(0, (int)(cy - r)); y <= min(H - 1, (int)(cy + r)); y++)
    for (int x = max(0, (int)(cx - r)); x <= min(W - 1, (int)(cx + r)); x++) {
      float d = hypotf(x - cx, y - cy) / r;
      if (d < 1) addPx(x, y, c, (uint8_t)(a * (1 - d) * (1 - d)));
    }
}
void triFill(float x0, float y0, float x1, float y1, float x2, float y2, uint16_t c) {
  cv.fillTriangle(lroundf(x0) , lroundf(y0), lroundf(x1), lroundf(y1), lroundf(x2), lroundf(y2), c);
  aaLine(x0, y0, x1, y1, 0.5f, c); aaLine(x1, y1, x2, y2, 0.5f, c); aaLine(x2, y2, x0, y0, 0.5f, c);
}
// smooth text: render 2x into a 1-bit canvas, average 2x2 blocks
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
void shadowText(const char* s, int x, int y, uint16_t c) {
  cv.setTextColor(0); cv.setCursor(x + 1, y + 1); cv.print(s);
  cv.setTextColor(c); cv.setCursor(x, y); cv.print(s);
}
float rnd(float a, float b) { return a + (b - a) * (random(0, 10001) / 10000.0f); }

// ---------- palette ----------
uint16_t C_WHITE, C_CYAN, C_MAG, C_ORANGE, C_YELLOW, C_RED, C_GREEN, C_BLUE, C_ROCK, C_BOSS, C_LASER, C_EBUL;

// ---------- state ----------
State state = TITLE;
float T = 0, stateT = 0, gameT = 0, spawnT = 0, nextBoss = 60, hitStop = 0, shake = 0, flash = 0;
float py = 64, pvy = 0, pinv = 0, fireT = 0, shieldT = 0, tilt = 0;
int lives = 3, bombs = 1, weapon = 1, score = 0, best = 0, combo = 0;
float comboT = 0, bossWarn = 0;
bool bossActive = false, newBest = false, armed = false;
Enemy* boss = nullptr;
float laserT = -1, laserY = 0;

// ---------- spawning helpers ----------
Enemy* newEnemy(uint8_t type, float x, float y) {
  for (auto& e : en) if (!e.on) {
    e = Enemy{type, x, y, 0, 0, 0, 5, rnd(0, 6.28f), 1, 1, 0, rnd(0.5f, 1.5f), true, y};
    return &e;
  }
  return nullptr;
}
void burst(float x, float y, int n, uint16_t c, float spd, float life, uint8_t size = 1) {
  for (int k = 0; k < n; k++) for (auto& p : parts) if (!p.on) {
    float a = rnd(0, 6.283f), v = spd * rnd(0.3f, 1.0f);
    p = Part{x, y, cosf(a) * v, sinf(a) * v, life * rnd(0.6f, 1.0f), life, c, size, true};
    break;
  }
}
void ring(float x, float y, uint16_t c) { for (auto& r : rings) if (!r.on) { r = Ring{x, y, 2, 1, c, true}; return; } }
void popup(float x, float y, int v) { for (auto& p : pops) if (!p.on) { p = Pop{x, y, 0.9f, v, true}; return; } }
void shoot(float x, float y, float vx, float vy, bool enemy) { for (auto& s : shots) if (!s.on) { s = Shot{x, y, vx, vy, true, enemy}; return; } }
void dropPower(float x, float y, bool force = false) {
  if (!force && random(100) > 13) return;
  int r = random(100);
  uint8_t t = r < 40 ? P_WEAPON : r < 65 ? P_SHIELD : r < 88 ? P_BOMB : P_LIFE;
  for (auto& p : pows) if (!p.on) { p = Power{t, x, y, 0, true}; return; }
}

void spawnWave() {
  float diff = fminf(1, gameT / 150);
  int kind = random(100);
  if (kind < 35) {                                            // sine line of drones
    float y = rnd(25, 103); int n = 4 + (int)(diff * 3);
    for (int i = 0; i < n; i++) { Enemy* e = newEnemy(E_DRONE, 170 + i * 16, y); if (e) { e->vx = -(38 + diff * 25); e->t = i * 0.5f; } }
  } else if (kind < 55) {                                     // divers
    int n = 2 + (int)(diff * 2);
    for (int i = 0; i < n; i++) { Enemy* e = newEnemy(E_DIVER, 170 + i * 22, rnd(20, 108)); if (e) { e->hp = e->maxhp = 2; e->vx = -(55 + diff * 25); } }
  } else if (kind < 72) {                                     // turret
    Enemy* e = newEnemy(E_TURRET, 172, rnd(25, 103));
    if (e) { e->hp = e->maxhp = 4 + (int)(diff * 3); e->vx = -40; e->r = 7; }
  } else {                                                    // asteroid field
    int n = 2 + (int)(diff * 2);
    for (int i = 0; i < n; i++) {
      Enemy* e = newEnemy(E_ROCK, 170 + i * 26, rnd(14, 114));
      if (e) { e->r = rnd(7, 10); e->hp = e->maxhp = 3; e->vx = -rnd(25, 45); e->vy = rnd(-10, 10); }
    }
  }
}
void spawnBoss() {
  boss = newEnemy(E_BOSS, 200, 64);
  if (!boss) return;
  boss->hp = boss->maxhp = 110 + (int)(gameT / 60) * 40;
  boss->r = 16; boss->vx = -30;
  bossActive = true;
}

void resetGame() {
  for (auto& s : shots) s.on = false; for (auto& e : en) e.on = false; for (auto& p : parts) p.on = false;
  for (auto& r : rings) r.on = false; for (auto& p : pops) p.on = false; for (auto& p : pows) p.on = false;
  py = 64; pvy = 0; pinv = 2; lives = 3; bombs = 1; weapon = 1; score = 0; combo = 0; comboT = 0;
  gameT = 0; spawnT = 1.5f; nextBoss = 60; bossActive = false; boss = nullptr; laserT = -1; shieldT = 0; newBest = false;
}

// ---------- damage / kills ----------
void killEnemy(Enemy& e) {
  e.on = false;
  combo++; comboT = 2.0f;
  int base = e.type == E_DRONE ? 100 : e.type == E_DIVER ? 150 : e.type == E_TURRET ? 250 : e.type == E_ROCK ? 60 : 5000;
  int mult = min(1 + combo / 5, 8);
  score += base * mult;
  popup(e.x, e.y - 6, base * mult);
  uint16_t c = e.type == E_DRONE ? C_CYAN : e.type == E_DIVER ? C_MAG : e.type == E_TURRET ? C_ORANGE : e.type == E_ROCK ? C_ROCK : C_BOSS;
  burst(e.x, e.y, e.type == E_BOSS ? 90 : 22, C_YELLOW, e.type == E_BOSS ? 90 : 55, 0.7f, 2);
  burst(e.x, e.y, 12, c, 40, 0.9f, 1);
  ring(e.x, e.y, c);
  shake = fmaxf(shake, e.type == E_BOSS ? 6 : 2);
  if (e.type == E_TURRET || e.type == E_DIVER) hitStop = 0.04f;
  if (e.type == E_ROCK && e.r > 6) {                          // big rocks split
    for (int k = 0; k < 2; k++) { Enemy* n = newEnemy(E_ROCK, e.x, e.y); if (n) { n->r = e.r * 0.6f; n->hp = n->maxhp = 1; n->vx = e.vx * 0.9f; n->vy = (k ? 1 : -1) * rnd(15, 30); } }
  }
  if (e.type == E_BOSS) {
    bossActive = false; boss = nullptr; hitStop = 0.25f; flash = 0.3f;
    for (int k = 0; k < 3; k++) dropPower(e.x - k * 8, e.y + (k - 1) * 14, true);
    nextBoss = gameT + 65;
  } else dropPower(e.x, e.y);
}
void hitEnemy(Enemy& e, int dmg) {
  e.hp -= dmg; e.flash = 0.08f;
  burst(e.x - e.r * 0.5f, e.y, 3, C_WHITE, 35, 0.25f);
  if (e.hp <= 0) killEnemy(e);
}
void hurtPlayer() {
  if (pinv > 0) return;
  if (shieldT > 0) { shieldT = 0; pinv = 1; ring(20, py, C_BLUE); burst(20, py, 20, C_BLUE, 50, 0.5f); return; }
  lives--; pinv = 2.2f; combo = 0; shake = 6; flash = 0.15f; hitStop = 0.12f;
  if (weapon > 1) weapon--;
  burst(20, py, 40, C_ORANGE, 70, 0.8f, 2); ring(20, py, C_RED);
  if (lives <= 0) {
    burst(20, py, 80, C_YELLOW, 90, 1.2f, 2); ring(20, py, C_WHITE);
    state = OVER; stateT = 0; armed = false;
    if (score > best) { best = score; newBest = true; prefs.putInt("best", best); }
  }
}
void bomb() {
  if (bombs <= 0) return;
  bombs--; flash = 0.35f; shake = 7; hitStop = 0.06f;
  ring(20, py, C_WHITE); ring(80, 64, C_YELLOW);
  for (auto& s : shots) if (s.enemy) s.on = false;
  for (auto& e : en) if (e.on) { if (e.type == E_BOSS) hitEnemy(e, 22); else killEnemy(e); }
}

// ---------- update ----------
void updatePlay(float dt, bool up, bool down) {
  gameT += dt;
  // ship: smooth acceleration with damping
  float acc = (down ? 520 : 0) - (up ? 520 : 0);
  pvy += acc * dt; pvy *= powf(0.0025f, dt); pvy = constrain(pvy, -110.0f, 110.0f);
  py += pvy * dt;
  if (py < 10) { py = 10; pvy = 0; } if (py > H - 10) { py = H - 10; pvy = 0; }
  tilt += (pvy / 110 - tilt) * fminf(1, dt * 10);
  if (pinv > 0) pinv -= dt;
  if (shieldT > 0) shieldT -= dt;
  if (comboT > 0) { comboT -= dt; if (comboT <= 0) combo = 0; }

  // auto fire
  fireT -= dt;
  if (fireT <= 0) {
    fireT = 0.16f;
    shoot(28, py, 240, 0, false);
    if (weapon >= 2) { shoot(26, py - 4, 240, -18, false); shoot(26, py + 4, 240, 18, false); }
    if (weapon >= 3) { shoot(24, py - 6, 230, -55, false); shoot(24, py + 6, 230, 55, false); }
  }
  // engine exhaust particles
  if (random(100) < 70) for (auto& p : parts) if (!p.on) { p = Part{9, py + rnd(-1.5f, 1.5f), -rnd(40, 80), rnd(-6, 6), 0.25f, 0.25f, C_ORANGE, 1, true}; break; }

  // spawns
  if (!bossActive) {
    spawnT -= dt;
    if (gameT > nextBoss - 2.5f && gameT < nextBoss) bossWarn = nextBoss - gameT;
    if (gameT >= nextBoss) { spawnBoss(); bossWarn = 0; }
    else if (spawnT <= 0 && gameT < nextBoss - 4) { spawnWave(); spawnT = fmaxf(1.6f, 3.4f - gameT / 70); }
  }

  // shots
  for (auto& s : shots) {
    if (!s.on) continue;
    s.x += s.vx * dt; s.y += s.vy * dt;
    if (s.x < -6 || s.x > W + 6 || s.y < -6 || s.y > H + 6) { s.on = false; continue; }
    if (s.enemy) {
      if (hypotf(s.x - 18, s.y - py) < (shieldT > 0 ? 9 : 4)) { s.on = false; hurtPlayer(); }
    } else for (auto& e : en) if (e.on && e.x < W + 4 && hypotf(s.x - e.x, s.y - e.y) < e.r + 2) { s.on = false; hitEnemy(e, 1); break; }
  }

  // enemies
  for (auto& e : en) {
    if (!e.on) continue;
    e.t += dt; if (e.flash > 0) e.flash -= dt;
    switch (e.type) {
      case E_DRONE: e.x += e.vx * dt; e.y = e.y0 + sinf(e.t * 3) * 14; break;
      case E_DIVER: {
        e.x += e.vx * dt;
        if (e.x < 120) e.vy += ((py - e.y) * 2.2f - e.vy) * dt * 2;
        e.y += e.vy * dt; e.ang = atan2f(e.vy, e.vx);
      } break;
      case E_TURRET:
        if (e.x > 128 && e.t < 6) e.x += e.vx * dt; else if (e.t > 6) e.x += 30 * dt * -1.5f;
        e.cd -= dt;
        if (e.cd <= 0 && e.x < W) { e.cd = 1.4f; float a = atan2f(py - e.y, 18 - e.x); for (int k = -1; k <= 1; k++) shoot(e.x - 6, e.y, cosf(a + k * 0.18f) * 70, sinf(a + k * 0.18f) * 70, true); }
        break;
      case E_ROCK: e.x += e.vx * dt; e.y += e.vy * dt; e.ang += dt * 1.5f; if (e.y < 6 || e.y > H - 6) e.vy = -e.vy; break;
      case E_BOSS: {
        if (e.x > 128) e.x += e.vx * dt;
        e.y = 64 + sinf(e.t * 0.7f) * 34;
        e.cd -= dt;
        int phase = ((int)(e.t / 6)) % 3;
        if (e.cd <= 0) {
          if (phase == 0) { e.cd = 1.1f; for (int k = 0; k < 14; k++) { float a = k * 6.283f / 14 + e.t; shoot(e.x, e.y, cosf(a) * 55, sinf(a) * 55, true); } }
          else if (phase == 1) { e.cd = 0.25f; float a = atan2f(py - e.y, 18 - e.x); shoot(e.x - 14, e.y, cosf(a) * 95, sinf(a) * 95, true); }
          else if (laserT < 0) { e.cd = 2.2f; laserT = 0; laserY = e.y; }
        }
      } break;
    }
    if (e.type != E_BOSS && (e.x < -20 || e.y < -30 || e.y > H + 30)) { e.on = false; if (e.type != E_ROCK) combo = 0; continue; }
    if (hypotf(e.x - 18, e.y - py) < e.r + 5) { hurtPlayer(); if (e.type != E_BOSS) killEnemy(e); }
  }
  // boss laser: 0.9 s warning, 0.6 s beam
  if (laserT >= 0) {
    laserT += dt;
    if (boss) laserY += (boss->y - laserY) * dt * 0.6f;
    if (laserT > 0.9f && laserT < 1.5f && fabsf(py - laserY) < 6) hurtPlayer();
    if (laserT > 1.5f || !boss) laserT = -1;
  }

  // power-ups float toward the left with a little bob
  for (auto& p : pows) {
    if (!p.on) continue;
    p.t += dt; p.x -= 22 * dt; p.y += sinf(p.t * 3) * 0.3f;
    if (p.x < -8) p.on = false;
    if (hypotf(p.x - 18, p.y - py) < 10) {
      p.on = false; ring(p.x, p.y, C_GREEN); burst(p.x, p.y, 14, C_GREEN, 40, 0.5f);
      if (p.type == P_WEAPON) weapon = min(3, weapon + 1);
      if (p.type == P_SHIELD) shieldT = 10;
      if (p.type == P_BOMB) bombs = min(3, bombs + 1);
      if (p.type == P_LIFE) lives = min(5, lives + 1);
      score += 200; popup(p.x, p.y - 6, 200);
    }
  }
}

void updateFx(float dt) {
  for (auto& p : parts) if (p.on) { p.x += p.vx * dt; p.y += p.vy * dt; p.vx *= powf(0.2f, dt); p.vy *= powf(0.2f, dt); p.life -= dt; if (p.life <= 0) p.on = false; }
  for (auto& r : rings) if (r.on) { r.r += 90 * dt; r.life -= dt * 2.2f; if (r.life <= 0) r.on = false; }
  for (auto& p : pops) if (p.on) { p.y -= 16 * dt; p.life -= dt; if (p.life <= 0) p.on = false; }
  float spd = state == PLAY ? 1 : 0.6f;
  for (auto& s : stars) { s.x -= (10 + s.z * 60) * dt * spd; if (s.x < 0) { s.x += W; s.y = rnd(0, H); } }
  if (shake > 0) { shake = fmaxf(0, shake - dt * 18); SX = random(-(int)shake, (int)shake + 1); SY = random(-(int)shake, (int)shake + 1); } else SX = SY = 0;
  if (flash > 0) flash -= dt;
}

// ---------- drawing ----------
void drawBackground() {
  uint16_t* p = cv.getBuffer();
  for (int y = 0; y < H; y++) {                               // deep space gradient
    float k = y / (float)H;
    int r = 10 + 14 * k, g = 6 + 6 * sinf(k * 3), b = 30 + 22 * (1 - k);
    for (int x = 0; x < W; x++) *p++ = dith(r, g, b, x, y);
  }
  float nx = fmodf(200 - T * 4, 320) - 80;                    // drifting nebula
  glow(nx, 40, 46, rgb(120, 30, 140), 70);
  glow(nx + 50, 80, 38, rgb(30, 60, 160), 60);
  float px = fmodf(260 - T * 2.5f, 360) - 100;                // ringed planet
  aaDisc(px, 96, 16, rgb(70, 50, 110));
  aaDisc(px - 4, 92, 11, rgb(100, 75, 150), 120);
  aaLine(px - 26, 102, px + 26, 90, 0.8f, rgb(200, 170, 230), 140);
  for (auto& s : stars) {
    uint8_t br = 70 + s.z * 185;
    uint16_t c = rgb(br, br, min(255, br + 30));
    if (s.z > 0.75f) aaLine(s.x, s.y, s.x + 3 * s.z, s.y, 0.5f, c, 230); else addPx(s.x, s.y, c, br);
  }
}

void drawShip(float x, float y, float tl, bool blink) {
  if (blink) return;
  float fl = 4 + rnd(0, 4);                                   // flickering engine flame
  glow(x - 8, y, 7, C_ORANGE, 160);
  aaLine(x - 7, y, x - 7 - fl, y, 1.6f, C_YELLOW, 255, true);
  aaLine(x - 7, y, x - 7 - fl * 0.6f, y, 0.8f, C_WHITE, 255, true);
  float w1 = 7 - tl * 2.5f, w2 = 7 + tl * 2.5f;               // wings tilt with vertical speed
  triFill(x - 6, y, x + 2, y - 1, x - 8, y - w1, rgb(90, 110, 170));
  triFill(x - 6, y, x + 2, y + 1, x - 8, y + w2, rgb(60, 80, 140));
  triFill(x - 7, y - 2.5f, x + 10, y, x - 7, y + 2.5f, rgb(220, 230, 245));
  aaDisc(x + 2, y - 0.5f, 1.6f, C_CYAN);
  addPx(x + 2, y - 1, C_WHITE);
}
void drawEnemy(const Enemy& e) {
  float x = e.x + SX, y = e.y + SY;
  bool fl = e.flash > 0;
  switch (e.type) {
    case E_DRONE:
      glow(x, y, 9, C_CYAN, 50);
      aaDisc(x, y, 5, fl ? C_WHITE : rgb(20, 120, 150));
      aaLine(x - 7, y + 1, x + 7, y + 1, 1.2f, fl ? C_WHITE : C_CYAN);
      aaDisc(x, y - 1, 2, C_WHITE, 200);
      break;
    case E_DIVER: {
      float c = cosf(e.ang), s = sinf(e.ang);
      auto P = [&](float a, float b) { return std::make_pair(x + a * c - b * s, y + a * s + b * c); };
      auto a = P(7, 0), b = P(-6, -5), d = P(-6, 5), m = P(-3, 0);
      uint16_t col = fl ? C_WHITE : C_MAG;
      triFill(a.first, a.second, b.first, b.second, m.first, m.second, col);
      triFill(a.first, a.second, d.first, d.second, m.first, m.second, col);
      glow(m.first, m.second, 5, C_MAG, 90);
    } break;
    case E_TURRET:
      for (int k = 0; k < 6; k++) { float a0 = k * 1.047f + e.t * 0.5f, a1 = a0 + 1.047f; triFill(x, y, x + cosf(a0) * 7, y + sinf(a0) * 7, x + cosf(a1) * 7, y + sinf(a1) * 7, fl ? C_WHITE : rgb(150, 70, 20)); }
      aaDisc(x, y, 3, C_ORANGE);
      { float a = atan2f(py - e.y, 18 - e.x); aaLine(x, y, x + cosf(a) * 9, y + sinf(a) * 9, 1.2f, C_YELLOW); }
      if (e.cd < 0.3f) glow(x, y, 10, C_ORANGE, 120);
      break;
    case E_ROCK: {
      float px0 = 0, py0 = 0, fx = 0, fy = 0;
      for (int k = 0; k <= 7; k++) {
        float a = e.ang + k * 0.785f, rr = e.r * (0.8f + 0.2f * sinf(k * 2.7f + e.r));
        float qx = x + cosf(a) * rr, qy = y + sinf(a) * rr;
        if (k) triFill(x, y, px0, py0, qx, qy, fl ? C_WHITE : C_ROCK); else { fx = qx; fy = qy; }
        px0 = qx; py0 = qy;
      }
      aaDisc(x - e.r * 0.25f, y - e.r * 0.25f, e.r * 0.3f, rgb(140, 120, 100), 120);
      (void)fx; (void)fy;
    } break;
    case E_BOSS: {
      glow(x, y, 26, C_BOSS, 70);
      triFill(x - 20, y, x + 12, y - 18, x + 12, y + 18, fl ? C_WHITE : rgb(90, 30, 110));
      triFill(x - 4, y - 12, x + 18, y - 22, x + 16, y - 6, rgb(140, 40, 90));
      triFill(x - 4, y + 12, x + 18, y + 22, x + 16, y + 6, rgb(140, 40, 90));
      float pulse = 0.5f + 0.5f * sinf(T * 8);
      aaDisc(x - 6, y, 5, rgb(255, 60 + 120 * pulse, 80));
      glow(x - 6, y, 9, C_RED, 120 + 100 * pulse);
      for (int k = -1; k <= 1; k += 2) aaDisc(x + 8, y + k * 14, 2.5f, C_YELLOW);
    } break;
  }
}
void drawPower(const Power& p) {
  float x = p.x + SX, y = p.y + SY;
  uint16_t c = p.type == P_WEAPON ? C_GREEN : p.type == P_SHIELD ? C_BLUE : p.type == P_BOMB ? C_YELLOW : C_RED;
  glow(x, y, 9, c, 110 + 60 * sinf(p.t * 6));
  aaDisc(x, y, 5, c);
  aaDisc(x, y, 3.6f, rgb(15, 15, 30));
  if (p.type == P_LIFE) { aaDisc(x - 1, y - 0.5f, 1.2f, c); aaDisc(x + 1, y - 0.5f, 1.2f, c); cv.fillTriangle(x - 2, y, x + 2, y, x, y + 2, c); }
  else { cv.setTextColor(c); cv.setCursor(x - 2, y - 3); cv.print(p.type == P_WEAPON ? "P" : p.type == P_SHIELD ? "S" : "B"); }
}
void drawFx() {
  for (auto& p : parts) if (p.on) {
    float k = p.life / p.max;
    uint16_t c = k > 0.6f ? p.c : (k > 0.3f ? rgb(255, 120, 40) : rgb(140, 40, 30));
    if (p.size > 1 && k > 0.4f) aaDisc(p.x + SX, p.y + SY, 1.1f, c, 255 * k, true);
    else addPx(p.x + SX, p.y + SY, c, 255 * fminf(1, k * 1.5f));
  }
  for (auto& r : rings) if (r.on) {
    int n = 8 + r.r * 1.5f;
    for (int i = 0; i < n; i++) { float a = i * 6.283f / n; addPx(r.x + cosf(a) * r.r + SX, r.y + sinf(a) * r.r + SY, r.c, 255 * r.life); }
  }
  for (auto& p : pops) if (p.on) { char b[12]; snprintf(b, sizeof b, "%d", p.val); cv.setTextColor(p.life > 0.3f ? C_YELLOW : rgb(140, 120, 40)); cv.setCursor(p.x - strlen(b) * 3, p.y); cv.print(b); }
}
void drawShots() {
  for (auto& s : shots) if (s.on) {
    float x = s.x + SX, y = s.y + SY;
    if (s.enemy) { glow(x, y, 4, C_EBUL, 140); aaDisc(x, y, 1.6f, C_EBUL); addPx(x, y, C_WHITE); }
    else { aaLine(x - 6, y, x, y, 1.2f, C_LASER, 200, true); aaLine(x - 4, y, x, y, 0.5f, C_WHITE, 255, true); }
  }
}
void drawHud() {
  for (int i = 0; i < lives; i++) { float x = 6 + i * 9, y = 6; aaDisc(x - 1.5f, y - 1, 2, C_RED); aaDisc(x + 1.5f, y - 1, 2, C_RED); cv.fillTriangle(x - 3.5f, y, x + 3.5f, y, x, y + 4, C_RED); }
  for (int i = 0; i < bombs; i++) { aaDisc(6 + i * 8, 16, 2.5f, C_YELLOW); aaLine(7 + i * 8, 13.5f, 9 + i * 8, 12, 0.5f, C_WHITE); }
  char b[16]; snprintf(b, sizeof b, "%07d", score);
  shadowText(b, W - 44, 2, C_WHITE);
  if (combo >= 5) { snprintf(b, sizeof b, "x%d", min(1 + combo / 5, 8)); shadowText(b, W - 16, 12, C_YELLOW); }
  if (bossActive && boss) {                                   // boss health bar
    float k = boss->hp / (float)boss->maxhp;
    cv.fillRoundRect(40, 2, 64, 5, 2, rgb(40, 20, 40));
    cv.fillRoundRect(40, 2, max(2, (int)(64 * k)), 5, 2, rgb(230, 50, 90));
  }
  if (bossWarn > 0 && fmodf(T, 0.4f) < 0.25f) { cv.fillRect(0, 56, W, 16, rgb(120, 0, 0)); aaText("WARNING", 0, 69, C_WHITE, true); }
}
void drawLaser() {
  if (laserT < 0 || !boss) return;
  float y = laserY + SY;
  if (laserT < 0.9f) { if (fmodf(laserT, 0.15f) < 0.08f) aaLine(0, y, boss->x - 18, y, 0.4f, C_RED, 200); }
  else { aaLine(0, y, boss->x - 18 + SX, y, 4, C_RED, 160, true); aaLine(0, y, boss->x - 18 + SX, y, 1.5f, C_WHITE, 255, true); }
}

void drawTitle() {
  drawBackground();
  drawShip(40 + sinf(T * 0.8f) * 10, 70 + sinf(T * 1.3f) * 14, cosf(T * 1.3f) * 0.6f, false);
  uint16_t tc = rgb(200 + 55 * sinf(T * 2), 220, 255);
  aaText("STARFALL", 0, 28, tc, true);
  for (int i = 0; i < 4; i++) { float q = fmodf(T * 0.7f + i * 0.25f, 1); addPx(20 + i * 36, 18 + q * 4, C_WHITE, 255 * (1 - q)); }
  if (fmodf(T, 1.0f) < 0.65f) { cv.setTextColor(C_WHITE); cv.setCursor(40, 100); cv.print("touch to start"); }
  if (best) { char b[20]; snprintf(b, sizeof b, "BEST %d", best); cv.setTextColor(C_YELLOW); cv.setCursor((W - strlen(b) * 6) / 2, 114); cv.print(b); }
}
void drawOver() {
  for (int i = 0; i < W * H; i++) { uint16_t c = cv.getBuffer()[i]; cv.getBuffer()[i] = ((c >> 1) & 0x7BEF); }   // dim the frozen game
  float k = fminf(1, stateT / 0.5f);
  int y = (int)(-40 + 74 * (1 - powf(1 - k, 3)));
  cv.fillRoundRect(24, y - 4, 112, 58, 8, rgb(20, 15, 40));
  cv.drawRoundRect(24, y - 4, 112, 58, 8, C_CYAN);
  aaText("GAME OVER", 0, y + 12, C_WHITE, true);
  char b[24]; snprintf(b, sizeof b, "SCORE %d", score); cv.setTextColor(C_WHITE); cv.setCursor((W - strlen(b) * 6) / 2, y + 22); cv.print(b);
  snprintf(b, sizeof b, "BEST  %d", best); cv.setTextColor(C_YELLOW); cv.setCursor((W - strlen(b) * 6) / 2, y + 33); cv.print(b);
  if (newBest && fmodf(T, 0.5f) < 0.3f) { cv.setTextColor(C_GREEN); cv.setCursor(64, y + 43); cv.print("NEW!"); }
  if (armed && fmodf(T, 1.0f) < 0.65f) { cv.setTextColor(C_WHITE); cv.setCursor(38, 116); cv.print("touch to retry"); }
}

// ---------- main ----------
bool prevU, prevD, prevBoth;
uint32_t lastUs;

void setup() {
  pinMode(PIN_UP, INPUT);
  pinMode(PIN_DOWN, INPUT);
  cv.attach((uint16_t*)malloc(W * H * 2));
  tft.initR(TFT_TAB);
  tft.setRotation(1);
  tft.setSPISpeed(27000000);
  cv.setTextWrap(false);
  C_WHITE = rgb(255, 255, 255); C_CYAN = rgb(60, 220, 255); C_MAG = rgb(255, 70, 200); C_ORANGE = rgb(255, 140, 40);
  C_YELLOW = rgb(255, 230, 80); C_RED = rgb(255, 60, 70); C_GREEN = rgb(70, 255, 120); C_BLUE = rgb(80, 150, 255);
  C_ROCK = rgb(110, 95, 80); C_BOSS = rgb(200, 60, 220); C_LASER = rgb(80, 255, 200); C_EBUL = rgb(255, 90, 160);
  for (auto& s : stars) s = Star{rnd(0, W), rnd(0, H), rnd(0, 1)};
  prefs.begin("starfall", false);
  best = prefs.getInt("best", 0);
  randomSeed(esp_random());
  lastUs = micros();
}

void loop() {
  uint32_t now = micros();
  float dt = fminf((now - lastUs) / 1e6f, 0.04f);
  lastUs = now;
  T += dt; stateT += dt;
  bool up = digitalRead(PIN_UP) == TOUCH_ON, down = digitalRead(PIN_DOWN) == TOUCH_ON;
  bool both = up && down, tapAny = (up && !prevU) || (down && !prevD);

  if (hitStop > 0) { hitStop -= dt; dt = 0; }                 // a tiny freeze on big hits = "punch"

  switch (state) {
    case TITLE: if (tapAny) { resetGame(); state = PLAY; stateT = 0; } break;
    case PLAY:
      if (both && !prevBoth) bomb();
      updatePlay(dt, up && !both, down && !both);
      break;
    case OVER:
      if (!armed && stateT > 1.0f && !up && !down) armed = true;
      if (armed && tapAny) { resetGame(); state = PLAY; stateT = 0; }
      break;
  }
  prevU = up; prevD = down; prevBoth = both;
  updateFx(dt);

  if (state == TITLE) drawTitle();
  else {
    drawBackground();
    for (auto& p : pows) if (p.on) drawPower(p);
    for (auto& e : en) if (e.on) drawEnemy(e);
    drawLaser();
    drawShots();
    if (state == PLAY) {
      drawShip(18 + SX, py + SY, tilt, pinv > 0 && fmodf(T, 0.16f) < 0.08f);
      if (shieldT > 0) { float a = shieldT < 2 && fmodf(T, 0.2f) < 0.1f ? 0 : 1; for (int i = 0; i < 28; i++) { float q = i * 6.283f / 28 + T * 2; addPx(18 + cosf(q) * 10 + SX, py + sinf(q) * 10 + SY, C_BLUE, 220 * a); } glow(18 + SX, py + SY, 12, C_BLUE, 40 * a); }
    }
    drawFx();
    drawHud();
    if (state == OVER) drawOver();
  }
  if (flash > 0) for (int i = 0; i < W * H; i++) { uint16_t c = cv.getBuffer()[i]; cv.getBuffer()[i] = c | rgb(120 * flash / 0.35f, 120 * flash / 0.35f, 120 * flash / 0.35f); }
  tft.drawRGBBitmap(0, 0, cv.getBuffer(), W, H);
}
