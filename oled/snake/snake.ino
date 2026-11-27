/*
  SNAKE - smooth-motion snake for ESP32-C3 + 0.96" SSD1306 OLED + 2x TTP223 touch
  Wiring: OLED SDA -> GPIO8, SCL -> GPIO9   TOUCH1 (TURN LEFT) -> GPIO3   TOUCH2 (TURN RIGHT) -> GPIO4
  Turns are relative to where the snake is heading. Taps are buffered (two quick taps = U-turn).
  Title screen runs an AI demo. Best score saved in flash.
*/
#include <Wire.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>
#include <Preferences.h>

#define SDA_PIN   8
#define SCL_PIN   9
#define PIN_L     3
#define PIN_R     4
#define TOUCH_ON  HIGH
#define OLED_ADDR 0x3C
#define I2C_HZ    800000UL

#define WH SSD1306_WHITE
#define BK SSD1306_BLACK

// ---------- field ----------
const int W = 128, H = 64;
const int CELL = 4, COLS = 31, ROWS = 13, GX0 = 2, GY0 = 10;      // playfield inside the frame
const int MAXLEN = COLS * ROWS;
const float STEP_START = 0.16f, STEP_MIN = 0.075f;               // seconds per cell (lower = faster)

Adafruit_SSD1306 oled(W, H, &Wire, -1, I2C_HZ, I2C_HZ);
Preferences prefs;

struct Pt { int x, y; };
struct V { float x, y; };
struct Particle { float x, y, vx, vy, life; };
struct Popup { float x, y, life; char txt[4]; };
enum State { TITLE, PLAY, DYING, OVER };

const int8_t DX[4] = {1, 0, -1, 0}, DY[4] = {0, 1, 0, -1};   // right, down, left, up

int8_t bx[MAXLEN], by[MAXLEN];
int len, dir, pending, score, best;
int8_t turnQ[2]; int turnN;
Pt food, bonus; float foodAge, bonusT;  // bonusT > 0 while bonus is on the field
int applesEaten;
float stepAcc, stepDur;
float lumps[6]; int nLumps;
Particle parts[32];
Popup pops[3];
State state = TITLE;
float stateT, T, shakeT, flashT, dieT;
int dieIdx, ox, oy;
bool newBest, armed, prevL, prevR, demo;
uint32_t lastUs;

// ---------- helpers ----------
float sm(float k) { k = constrain(k, 0.0f, 1.0f); return k * k * (3 - 2 * k); }
V cellC(int c, int r) { return {GX0 + c * CELL + 1.5f, GY0 + r * CELL + 1.5f}; }
bool inBody(int c, int r, int upto) { for (int i = 0; i < upto; i++) if (bx[i] == c && by[i] == r) return true; return false; }
bool freeCell(int c, int r, bool tailMoves) {
  if (c < 0 || r < 0 || c >= COLS || r >= ROWS) return false;
  return !inBody(c, r, len - (tailMoves ? 1 : 0));
}

void textOutlined(const char* s, int x, int y, int size) {
  oled.setTextSize(size);
  oled.setTextColor(BK);
  for (int dx = -1; dx <= 1; dx++)
    for (int dy = -1; dy <= 1; dy++)
      if (dx || dy) { oled.setCursor(x + dx, y + dy); oled.print(s); }
  oled.setTextColor(WH);
  oled.setCursor(x, y); oled.print(s);
  oled.setTextSize(1);
}
void centerText(const char* s, int y, int size) { textOutlined(s, (W - (int)strlen(s) * 6 * size) / 2, y, size); }
void star4(int x, int y, int s) { oled.drawFastHLine(x - s, y, 2 * s + 1, WH); oled.drawFastVLine(x, y - s, 2 * s + 1, WH); }

void burst(float x, float y, int n, float spd) {
  for (int k = 0; k < n; k++)
    for (auto& p : parts)
      if (p.life <= 0) {
        float a = random(0, 628) / 100.0f, v = spd * (0.5f + random(0, 50) / 100.0f);
        p = {x, y, cosf(a) * v, sinf(a) * v, 0.35f + random(0, 25) / 100.0f};
        break;
      }
}
void popup(float x, float y, const char* t) {
  for (auto& p : pops)
    if (p.life <= 0) { p.x = x; p.y = y; p.life = 0.7f; strncpy(p.txt, t, 3); p.txt[3] = 0; return; }
}

Pt randomFree() {
  for (int tries = 0; tries < 500; tries++) {
    Pt p = {(int)random(COLS), (int)random(ROWS)};
    if (!inBody(p.x, p.y, len) && !(p.x == food.x && p.y == food.y) && !(bonusT > 0 && p.x == bonus.x && p.y == bonus.y)) return p;
  }
  return {0, 0};
}

void newGame(bool isDemo) {
  demo = isDemo;
  len = 4; dir = 0; pending = 0; score = 0; turnN = 0; nLumps = 0; applesEaten = 0;
  for (int i = 0; i < len; i++) { bx[i] = 8 - i; by[i] = ROWS / 2; }
  bonusT = 0;
  food = randomFree(); foodAge = 0;
  stepAcc = 0; stepDur = STEP_START;
  newBest = false;
}

// ---------- AI for the title demo ----------
int freeAround(int c, int r) {
  int n = 0;
  for (int d = 0; d < 4; d++) if (freeCell(c + DX[d], r + DY[d], true)) n++;
  return n;
}
void aiTurn() {
  Pt goal = bonusT > 0 ? bonus : food;
  int bestD = dir; float bestS = 1e9;
  for (int t = -1; t <= 1; t++) {
    int d = (dir + t + 4) % 4, nx = bx[0] + DX[d], ny = by[0] + DY[d];
    if (!freeCell(nx, ny, pending == 0)) continue;
    float s = abs(goal.x - nx) + abs(goal.y - ny);
    int fa = freeAround(nx, ny);
    if (fa == 0) s += 1000; else if (fa == 1) s += 6;
    s += random(0, 10) / 20.0f;
    if (s < bestS) { bestS = s; bestD = d; }
  }
  dir = bestD;
}

// ---------- game step (one cell) ----------
void die() {
  state = DYING; stateT = 0; dieT = 0; dieIdx = 0;
  shakeT = 0.4f; flashT = 0.07f;
  if (!demo && score > best) { best = score; newBest = true; prefs.putInt("best", best); }
}

void step() {
  if (demo) aiTurn();
  else if (turnN > 0) { dir = (dir + turnQ[0] + 4) % 4; turnQ[0] = turnQ[1]; turnN--; }

  int nx = bx[0] + DX[dir], ny = by[0] + DY[dir];
  bool grow = pending > 0;
  if (!freeCell(nx, ny, !grow)) { die(); return; }

  int last = grow ? len : len - 1;
  for (int i = last; i > 0; i--) { bx[i] = bx[i - 1]; by[i] = by[i - 1]; }
  bx[0] = nx; by[0] = ny;
  if (grow) { len++; pending--; }

  V c = cellC(nx, ny);
  if (nx == food.x && ny == food.y) {
    score++; pending += 1; applesEaten++;
    burst(c.x, c.y, 8, 40);
    popup(c.x, c.y - 4, "+1");
    if (nLumps < 6) lumps[nLumps++] = 0;
    food = randomFree(); foodAge = 0;
    if (applesEaten % 5 == 0 && bonusT <= 0) { bonus = randomFree(); bonusT = 6; }
  } else if (bonusT > 0 && nx == bonus.x && ny == bonus.y) {
    score += 5; pending += 2; bonusT = 0;
    burst(c.x, c.y, 14, 55);
    popup(c.x, c.y - 4, "+5");
    if (nLumps < 6) lumps[nLumps++] = 0;
  }
  stepDur = fmaxf(STEP_MIN, STEP_START - len * 0.0018f);
}

// ---------- drawing ----------
// Build the smooth body polyline: interpolated head -> cell centres -> interpolated tail
int buildChain(V* P, float t) {
  int m = 0;
  V h = cellC(bx[0], by[0]);
  P[m++] = {h.x + DX[dir] * CELL * t, h.y + DY[dir] * CELL * t};
  for (int i = 0; i < len - 1; i++) P[m++] = cellC(bx[i], by[i]);
  V tl = cellC(bx[len - 1], by[len - 1]);
  if (pending == 0 && len > 1) {
    V pr = cellC(bx[len - 2], by[len - 2]);
    tl = {tl.x + (pr.x - tl.x) * t, tl.y + (pr.y - tl.y) * t};
  }
  P[m++] = tl;
  return m;
}

V chainAt(V* P, int m, float d) {         // point at arc length d from the head
  for (int i = 0; i < m - 1; i++) {
    float sl = hypotf(P[i + 1].x - P[i].x, P[i + 1].y - P[i].y);
    if (d <= sl && sl > 0) return {P[i].x + (P[i + 1].x - P[i].x) * d / sl, P[i].y + (P[i + 1].y - P[i].y) * d / sl};
    d -= sl;
  }
  return P[m - 1];
}

void drawSnake(float t) {
  static V P[MAXLEN + 2];
  int m = buildChain(P, t);
  float total = 0;
  for (int i = 0; i < m - 1; i++) total += hypotf(P[i + 1].x - P[i].x, P[i + 1].y - P[i].y);

  int skip = state == DYING ? dieIdx * CELL : 0;    // dying: body pops from the head backwards
  // body: 3px wide, pointy last few pixels
  for (float d = skip; d <= total; d += 0.7f) {
    V p = chainAt(P, m, d);
    int r = total - d < 3 ? 0 : 1;
    oled.fillCircle(lroundf(p.x) + ox, lroundf(p.y) + oy, r, WH);
  }
  // sliding scale dots
  float sOff = fmodf(t * CELL, 6.0f);
  for (float d = 6 + skip - sOff + 6; d < total - 3; d += 6) {
    V p = chainAt(P, m, d);
    oled.drawPixel(lroundf(p.x) + ox, lroundf(p.y) + oy, BK);
  }
  // food lumps travelling down the body
  for (int i = 0; i < nLumps; i++) {
    if (lumps[i] < skip) continue;
    V p = chainAt(P, m, lumps[i]);
    oled.fillCircle(lroundf(p.x) + ox, lroundf(p.y) + oy, 2, WH);
    oled.drawPixel(lroundf(p.x) + ox, lroundf(p.y) + oy, BK);
  }
  if (state == DYING && dieIdx > 0) return;

  // head
  V hd = P[0];
  float dxh = DX[dir], dyh = DY[dir];
  int hx = lroundf(hd.x + dxh * 0.5f) + ox, hy = lroundf(hd.y + dyh * 0.5f) + oy;
  oled.fillCircle(hx, hy, 2, WH);
  // tongue flick
  if (state != DYING && fmodf(T, 1.6f) < 0.2f) {
    int tx = hx + DX[dir] * 3, ty = hy + DY[dir] * 3;
    oled.drawLine(tx, ty, tx + DX[dir] * 2, ty + DY[dir] * 2, WH);
    int fx = tx + DX[dir] * 3, fy = ty + DY[dir] * 3;
    oled.drawPixel(fx + DY[dir], fy + DX[dir], WH);
    oled.drawPixel(fx - DY[dir], fy - DX[dir], WH);
  }
  // eyes (blink now and then, X when dead)
  bool blink = fmodf(T, 3.1f) < 0.1f;
  if (!blink || state == DYING) {
    int ex = hx + DX[dir], ey = hy + DY[dir];
    oled.drawPixel(ex + DY[dir], ey + DX[dir], BK);
    oled.drawPixel(ex - DY[dir], ey - DX[dir], BK);
  }
}

void drawApple(Pt c, float age) {
  V p = cellC(c.x, c.y);
  float r = age < 0.15f ? 3 * age / 0.15f : (age < 0.3f ? 3 - (age - 0.15f) / 0.15f : 2);   // pop in
  int x = lroundf(p.x) + ox, y = lroundf(p.y + 0.6f * sinf(T * 4)) + oy;
  oled.fillCircle(x, y, (int)lroundf(r), WH);
  if (age > 0.3f) {
    oled.drawPixel(x, y - 3, WH);                         // stem
    oled.drawPixel(x + 1, y - 4, WH);                     // leaf
    oled.drawPixel(x + 2, y - 4, WH);
    oled.drawPixel(x - 1, y - 1, BK);                     // shine
    if (fmodf(T, 2.2f) < 0.25f) star4(x + 4, y - 4, 1);   // twinkle
  }
}

void drawBonus() {
  if (bonusT <= 0) return;
  if (bonusT < 2 && fmodf(bonusT, 0.25f) < 0.12f) return;   // blink before it vanishes
  V p = cellC(bonus.x, bonus.y);
  int x = lroundf(p.x) + ox, y = lroundf(p.y) + oy, s = 3 + (fmodf(T, 0.5f) < 0.25f);
  oled.fillTriangle(x - s, y, x, y - s, x + s, y, WH);
  oled.fillTriangle(x - s, y, x, y + s, x + s, y, WH);
  oled.drawPixel(x, y, BK);
}

void drawHud() {
  char buf[12];
  oled.fillCircle(3, 3, 2, WH); oled.drawPixel(4, 0, WH);    // apple icon
  snprintf(buf, sizeof buf, "%d", score);
  oled.setTextSize(1); oled.setTextColor(WH);
  oled.setCursor(8, 0); oled.print(buf);
  snprintf(buf, sizeof buf, "HI %d", best);
  oled.setCursor(W - strlen(buf) * 6, 0); oled.print(buf);
  if (bonusT > 0) {                                          // bonus countdown bar
    int w = (int)(40 * bonusT / 6);
    oled.drawRect(43, 1, 42, 5, WH);
    oled.fillRect(44, 2, w, 3, WH);
  }
}

void drawPanel() {
  float k = sm(stateT / 0.5f);
  int py = (int)(-44 + 52 * k);
  oled.fillRoundRect(22, py, 84, 42, 5, WH);
  oled.drawRoundRect(24, py + 2, 80, 38, 4, BK);
  oled.setTextColor(BK);
  oled.setCursor(37, py + 5); oled.print("GAME OVER");
  oled.drawFastHLine(34, py + 14, 60, BK);
  char buf[16];
  snprintf(buf, sizeof buf, "SCORE %3d", score); oled.setCursor(32, py + 18); oled.print(buf);
  snprintf(buf, sizeof buf, "BEST  %3d", best);  oled.setCursor(32, py + 28); oled.print(buf);
  if (newBest && fmodf(stateT, 0.5f) < 0.3f) {
    oled.fillRoundRect(84, py + 26, 18, 11, 2, BK);
    oled.setTextColor(WH); oled.setCursor(86, py + 28); oled.print("NEW");
  }
  oled.setTextColor(WH);
  if (armed && fmodf(stateT, 1.0f) < 0.65f) centerText("tap to retry", 54, 1);
}

// ---------- main ----------
void setup() {
  pinMode(PIN_L, INPUT);
  pinMode(PIN_R, INPUT);
  Wire.begin(SDA_PIN, SCL_PIN);
  if (!oled.begin(SSD1306_SWITCHCAPVCC, OLED_ADDR, true, false)) for (;;) delay(1000);
  prefs.begin("snake", false);
  best = prefs.getInt("best", 0);
  randomSeed(esp_random());
  newGame(true);
  lastUs = micros();
}

void loop() {
  uint32_t now = micros();
  float dt = fminf((now - lastUs) / 1e6f, 0.04f);
  lastUs = now;
  T += dt; stateT += dt;

  bool l = digitalRead(PIN_L) == TOUCH_ON, r = digitalRead(PIN_R) == TOUCH_ON;
  bool tapL = l && !prevL, tapR = r && !prevR;
  prevL = l; prevR = r;

  switch (state) {
    case TITLE:
    case PLAY:
      if (state == TITLE && (tapL || tapR)) { newGame(false); state = PLAY; stateT = 0; break; }
      if (state == PLAY) {
        if (tapL && turnN < 2) turnQ[turnN++] = -1;
        if (tapR && turnN < 2) turnQ[turnN++] = 1;
      }
      stepAcc += dt;
      while (stepAcc >= stepDur && (state == PLAY || state == TITLE)) { stepAcc -= stepDur; step(); }
      for (int i = 0; i < nLumps; i++) lumps[i] += CELL / stepDur * dt;
      while (nLumps > 0 && lumps[0] > len * CELL) { for (int i = 1; i < nLumps; i++) lumps[i - 1] = lumps[i]; nLumps--; }
      if (bonusT > 0) bonusT -= dt;
      foodAge += dt;
      break;

    case DYING:
      dieT += dt;
      if (stateT > 0.35f && dieT > 0.035f && dieIdx < len) {          // pop segments one by one
        dieT = 0;
        V c = cellC(bx[dieIdx], by[dieIdx]);
        burst(c.x, c.y, 2, 30);
        dieIdx++;
      }
      if (dieIdx >= len && stateT > 0.6f) {
        if (demo) { newGame(true); state = TITLE; }
        else { state = OVER; armed = false; }
        stateT = 0;
      }
      break;

    case OVER:
      if (!armed && stateT > 0.7f && !l && !r) armed = true;
      if (armed && (tapL || tapR)) { newGame(false); state = PLAY; stateT = 0; }
      break;
  }

  // particles + popups
  for (auto& p : parts) if (p.life > 0) { p.x += p.vx * dt; p.y += p.vy * dt; p.vx *= 0.92f; p.vy *= 0.92f; p.life -= dt; }
  for (auto& p : pops) if (p.life > 0) { p.y -= 14 * dt; p.life -= dt; }

  if (shakeT > 0) { shakeT -= dt; int a = (int)(shakeT / 0.4f * 3 + 0.5f); ox = random(-a, a + 1); oy = random(-a, a + 1); }
  else ox = oy = 0;
  if (flashT > 0) { flashT -= dt; oled.invertDisplay(flashT > 0); }

  // ---- render ----
  oled.clearDisplay();
  oled.drawRoundRect(0 + ox, 8 + oy, W, H - 8, 3, WH);
  drawApple(food, foodAge);
  drawBonus();
  float t = (state == PLAY || state == TITLE) ? stepAcc / stepDur : 0;
  if (state != OVER) drawSnake(t);
  for (auto& p : parts) if (p.life > 0) oled.drawPixel(lroundf(p.x) + ox, lroundf(p.y) + oy, WH);
  for (auto& p : pops) if (p.life > 0) textOutlined(p.txt, constrain((int)lroundf(p.x) - 6, 1, W - 14), max(9, (int)lroundf(p.y) - 4), 1);

  if (state == TITLE) {
    centerText("SNAKE", 18, 2);
    if (fmodf(stateT, 1.0f) < 0.65f) centerText("tap to start", 40, 1);
    char buf[12]; snprintf(buf, sizeof buf, "HI %d", best);
    oled.setCursor(W - strlen(buf) * 6, 0); oled.print(buf);
  } else {
    drawHud();
    if (state == OVER) drawPanel();
  }
  oled.display();
}
