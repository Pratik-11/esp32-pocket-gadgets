/*
  DASHBOARD - splash "moni" + main menu that launches every game and animation.
  ESP32-C3 + 0.96" SSD1306 OLED + 2x TTP223 touch

  Wiring: OLED SDA -> GPIO8, SCL -> GPIO9   BUTTON1 -> GPIO3   BUTTON2 -> GPIO4 (other leg of each button -> GND)
  Battery %: battery+ -> 100k -> GPIO0 -> 100k -> GND  (no divider = shows "USB")

  Menu:   TOUCH1 = next item   TOUCH2 = open
  In any app: HOLD BOTH sensors 1.5 s = back to the menu

  The apps are the original sketches, wrapped by build_apps.py into app_*.cpp.
  After editing an original sketch, run:  python3 build_apps.py
*/
#include <Wire.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>
#include "shared.h"

#define SDA_PIN   8
#define SCL_PIN   9
#define PIN_A     3
#define PIN_B     4
#define BAT_PIN   0
#define TOUCH_ON  LOW       // tactile buttons to GND (internal pull-up)
#define OLED_ADDR 0x3C
#define I2C_HZ    800000UL
#define WH SSD1306_WHITE
#define BK SSD1306_BLACK
const float BAT_EMPTY_MV = 3300, BAT_FULL_MV = 4200;

Adafruit_SSD1306 gDisplay(128, 64, &Wire, -1, I2C_HZ, I2C_HZ);
Adafruit_SSD1306& oled = gDisplay;

#define APP(ns) namespace ns { void setup(); void loop(); }
APP(app_flappy) APP(app_dino) APP(app_snake) APP(app_puppy) APP(app_studying)
APP(app_frustration) APP(app_travel) APP(app_animation) APP(app_shiva) APP(app_ramayan) APP(app_eyes)

enum Icon { IC_BIRD, IC_DINO, IC_SNAKE, IC_PAW, IC_LAPTOP, IC_ANGRY, IC_TRAIN, IC_STAR, IC_TRIDENT, IC_BOW, IC_EYES };
struct Item { const char* name; uint8_t icon; void (*setup)(); void (*loop)(); };
const Item GAMES[] = {
  {"Flappy", IC_BIRD,  app_flappy::setup, app_flappy::loop},
  {"Dino",   IC_DINO,  app_dino::setup,   app_dino::loop},
  {"Snake",  IC_SNAKE, app_snake::setup,  app_snake::loop},
};
const Item ANIMS[] = {
  {"Eye Roll",    IC_EYES,    app_eyes::setup,        app_eyes::loop},
  {"Puppy",       IC_PAW,     app_puppy::setup,       app_puppy::loop},
  {"Studying",    IC_LAPTOP,  app_studying::setup,    app_studying::loop},
  {"Frustration", IC_ANGRY,   app_frustration::setup, app_frustration::loop},
  {"Travel 2",    IC_TRAIN,   app_travel::setup,      app_travel::loop},
  {"Animation",   IC_STAR,    app_animation::setup,   app_animation::loop},
  {"Shiva",       IC_TRIDENT, app_shiva::setup,       app_shiva::loop},
  {"Ramayan",     IC_BOW,     app_ramayan::setup,     app_ramayan::loop},
};
const int NG = sizeof(GAMES) / sizeof(*GAMES), NA = sizeof(ANIMS) / sizeof(*ANIMS);
// menu rows: section headers + items
struct Row { bool header; const char* label; const Item* item; };
Row rows[2 + NG + NA];
int nRows = 0;

// ---------- helpers ----------
float T = 0;
float sm(float k) { k = constrain(k, 0.0f, 1.0f); return k * k * (3 - 2 * k); }
float mixf(float a, float b, float k) { return a + (b - a) * k; }
float rnd(float a, float b) { return a + (b - a) * (random(0, 10001) / 10000.0f); }
void star4(int x, int y, int s, uint16_t c = WH) { oled.drawFastHLine(x - s, y, 2 * s + 1, c); oled.drawFastVLine(x, y - s, 2 * s + 1, c); }
bool pinA() { return digitalRead(PIN_A) == TOUCH_ON; }
bool pinB() { return digitalRead(PIN_B) == TOUCH_ON; }

void drawIcon(uint8_t id, int x, int y, uint16_t c) {        // 10x10 icons, (x,y) = top-left
  uint16_t b = c == WH ? BK : WH;
  switch (id) {
    case IC_BIRD:    oled.fillCircle(x + 4, y + 5, 4, c); oled.fillTriangle(x + 8, y + 4, x + 10, y + 5, x + 8, y + 6, c); oled.drawPixel(x + 5, y + 3, b); oled.drawLine(x + 1, y + 5, x + 4, y + 7, b); break;
    case IC_DINO:    oled.fillRect(x + 5, y, 5, 4, c); oled.fillRect(x + 2, y + 3, 5, 5, c); oled.drawPixel(x + 7, y + 1, b); oled.drawFastVLine(x + 3, y + 8, 2, c); oled.drawFastVLine(x + 6, y + 8, 2, c); oled.drawLine(x, y + 4, x + 2, y + 6, c); break;
    case IC_SNAKE:   for (int i = 0; i < 9; i++) oled.fillRect(x + i, y + 4 + lroundf(2.5f * sinf(i * 0.9f + T * 4)), 2, 2, c); oled.fillCircle(x + 9, y + 4 + lroundf(2.5f * sinf(8 * 0.9f + T * 4)), 1, c); break;
    case IC_PAW:     oled.fillCircle(x + 5, y + 7, 3, c); oled.fillCircle(x + 1, y + 3, 1, c); oled.fillCircle(x + 4, y + 1, 1, c); oled.fillCircle(x + 7, y + 1, 1, c); oled.fillCircle(x + 9, y + 3, 1, c); break;
    case IC_LAPTOP:  oled.drawRect(x + 1, y + 1, 8, 6, c); oled.fillRect(x, y + 7, 10, 2, c); oled.drawFastHLine(x + 3, y + 3, 4, c); break;
    case IC_ANGRY:   oled.drawCircle(x + 5, y + 5, 4, c); oled.drawLine(x + 2, y + 3, x + 4, y + 4, c); oled.drawLine(x + 6, y + 4, x + 8, y + 3, c); oled.drawFastHLine(x + 3, y + 7, 4, c); break;
    case IC_TRAIN:   oled.drawRoundRect(x, y + 1, 10, 7, 2, c); oled.fillRect(x + 2, y + 3, 2, 2, c); oled.fillRect(x + 6, y + 3, 2, 2, c); oled.drawPixel(x + 2, y + 9, c); oled.drawPixel(x + 7, y + 9, c); break;
    case IC_STAR:    for (int i = 0; i < 5; i++) { float a = -PI / 2 + i * 2 * PI / 5 + T; oled.drawLine(x + 5, y + 5, x + 5 + lroundf(cosf(a) * 5), y + 5 + lroundf(sinf(a) * 5), c); } break;
    case IC_TRIDENT: oled.drawFastVLine(x + 5, y + 1, 9, c); oled.drawFastHLine(x + 2, y + 4, 7, c); oled.drawFastVLine(x + 2, y + 1, 3, c); oled.drawFastVLine(x + 8, y + 1, 3, c); oled.drawPixel(x + 5, y, c); break;
    case IC_EYES:    for (int e = 0; e < 2; e++) { int cx = x + 2 + e * 6; oled.fillCircle(cx, y + 5, 3, c); oled.fillCircle(cx + lroundf(cosf(T * 3) * 1.4f), y + 5 + lroundf(sinf(T * 3) * 1.4f), 1, b); } break;
    case IC_BOW:     for (int i = 0; i <= 8; i++) { float a = -PI / 2 + i * PI / 8; oled.drawPixel(x + 2 + lroundf(cosf(a) * 3), y + 5 + lroundf(sinf(a) * 5), c); } oled.drawFastVLine(x + 2, y, 10, c); oled.drawFastHLine(x + 2, y + 5, 8, c); oled.drawPixel(x + 9, y + 4, c); oled.drawPixel(x + 9, y + 6, c); break;
  }
}

// ---------- battery ----------
float batMv = 0;
void updateBattery() {
  float mv = analogReadMilliVolts(BAT_PIN) * 2.0f;              // 1:2 divider
  batMv = batMv == 0 ? mv : batMv + (mv - batMv) * 0.05f;
}
void drawBattery(int x, int y) {                              // (x,y) = top-left of a 30x8 area
  if (batMv < 2500) {                                         // no divider / USB only
    oled.setCursor(x + 6, y); oled.print("USB");
    return;
  }
  int pct = constrain((int)((batMv - BAT_EMPTY_MV) * 100 / (BAT_FULL_MV - BAT_EMPTY_MV)), 0, 100);
  char b[5]; snprintf(b, sizeof b, "%d%%", pct);
  int bx = x + 18;
  oled.drawRect(bx, y, 11, 7, WH); oled.fillRect(bx + 11, y + 2, 1, 3, WH);
  bool blink = pct < 15 && fmodf(T, 1) < 0.5f;
  if (!blink) oled.fillRect(bx + 2, y + 2, max(1, 7 * pct / 100), 3, WH);
  oled.setCursor(bx - (int)strlen(b) * 6 - 1, y); oled.print(b);
}

// ---------- splash: particles assemble a crisp hand-drawn "moni" logo ----------
// The letters are built from rounded rectangles (clean, even 5 px strokes) instead of the blocky 5x7 font
// scaled x4. After the particles land, the "o" turns into an eye that looks around and the i-dot bounces.
const int LX = 18, LT = 18, LH = 24, ST = 5;          // logo left, letter top, x-height, stroke
const int OX = LX + 29 + 4, NX = OX + 24 + 4, IX = NX + 22 + 4;
void drawLogo(float dotLift = 0, float pupX = 0, float pupY = 0, float blink = 0, bool eye = false) {
  // m
  oled.fillRoundRect(LX, LT, 29, LH, 9, WH);
  oled.fillRoundRect(LX + ST, LT + ST, 7, LH + 8, 3, BK);
  oled.fillRoundRect(LX + ST + 7 + ST, LT + ST, 7, LH + 8, 3, BK);
  // o
  oled.fillRoundRect(OX, LT, 24, LH, 12, WH);
  oled.fillRoundRect(OX + ST, LT + ST, 24 - 2 * ST, LH - 2 * ST, 7, BK);
  if (eye) {
    int cx = OX + 12 + lroundf(pupX), cy = LT + 12 + lroundf(pupY);
    oled.fillCircle(cx, cy, 3, WH);
    oled.drawPixel(cx + 1, cy - 1, BK);
    int lid = lroundf(blink * (LH - 2 * ST) / 2.0f);          // eyelids close from top and bottom
    if (lid > 0) { oled.fillRect(OX + ST, LT + ST, 24 - 2 * ST, lid, WH); oled.fillRect(OX + ST, LT + LH - ST - lid, 24 - 2 * ST, lid, WH); }
  }
  // n
  oled.fillRoundRect(NX, LT, 22, LH, 9, WH);
  oled.fillRoundRect(NX + ST, LT + ST, 22 - 2 * ST, LH + 8, 4, BK);
  // i
  oled.fillRoundRect(IX, LT, ST, LH, 2, WH);
  oled.fillCircle(IX + 2, LT - 7 - lroundf(dotLift), 3, WH);
  oled.fillRect(0, LT + LH, 128, 8, BK);                     // trim the cut-out tails below the baseline
}

struct Dot { float sx, sy, tx, ty, delay; };
Dot dots[1500];
int nDots = 0;
void buildSplash() {
  oled.clearDisplay();
  drawLogo();
  nDots = 0;
  for (int y = 0; y < 50 && nDots < 1500; y++)
    for (int x = 0; x < 128 && nDots < 1500; x++)
      if (oled.getPixel(x, y)) {
        float a = rnd(0, 2 * PI), r = rnd(70, 110);
        dots[nDots++] = {64 + cosf(a) * r, 32 + sinf(a) * r, (float)x, (float)y, (x / 128.0f) * 0.6f + rnd(0, 0.25f)};
      }
  oled.clearDisplay();
}
bool drawSplash(float u) {                                    // returns true when finished
  // 0-2.1s particles fly in; then the crisp logo; shine sweep; the o-eye looks around; i-dot bounces; 5.4s done
  if (u < 2.1f) {
    for (int i = 0; i < nDots; i++) {
      Dot& d = dots[i];
      float k = sm((u - d.delay) / 1.2f);
      float wob = (1 - k) * 4 * sinf(T * 8 + i);
      oled.drawPixel(lroundf(mixf(d.sx, d.tx, k) + wob), lroundf(mixf(d.sy, d.ty, k)), WH);
    }
  } else {
    float e = u - 2.1f;
    float lift = (e > 0.5f && e < 1.1f) ? sinf((e - 0.5f) / 0.6f * PI) * 6 : 0;          // i-dot hop
    float px = 0, py = 0;
    if (e > 1.2f) { float g = e - 1.2f; px = g < 0.5f ? -4 : g < 1.0f ? 4 : g < 1.4f ? 0 : 0; py = g < 1.0f ? -1 : 2; }   // glance left, right, down
    float blink = (e > 2.6f && e < 2.8f) ? sinf((e - 2.6f) / 0.2f * PI) : 0;
    drawLogo(lift, px, py, blink, e > 0.9f);
    if (u > 2.2f && u < 3.2f) {                              // diagonal light sweep
      int sx = lroundf(mixf(-20, 150, (u - 2.2f) / 1.0f));
      for (int y = LT - 12; y < LT + LH; y++)
        for (int dx = 0; dx < 5; dx++) {
          int x = sx + dx - (y - LT) / 2;
          if (x >= 0 && x < 128) oled.drawPixel(x, y, oled.getPixel(x, y) ? BK : WH);
        }
    }
  }
  if (u > 2.4f)
    for (int i = 0; i < 6; i++) {
      int s = (int)(3 * fmaxf(0, sinf(T * 5 + i * 1.3f)));
      static const int8_t p[][2] = {{8, 10}, {120, 12}, {6, 46}, {122, 44}, {100, 4}, {30, 56}};
      if (s) star4(p[i][0], p[i][1], s);
    }
  if (u > 3.2f) {                                             // underline grows + heart
    int w = lroundf(sm((u - 3.2f) / 0.6f) * 92);
    oled.drawFastHLine(64 - w / 2, 48, w, WH);
    if (u > 3.8f) { int hx = 64, hy = 56; float b = 1 + 0.3f * fabsf(sinf(T * 6)); int r = lroundf(1.5f * b);
      oled.fillCircle(hx - r, hy, r, WH); oled.fillCircle(hx + r, hy, r, WH); oled.fillTriangle(hx - 2 * r, hy + 1, hx + 2 * r, hy + 1, hx, hy + 3 * r, WH); }
  }
  return u > 5.4f;
}

// ---------- iris (for transitions) ----------
void iris(float r) {
  if (r >= 74) return;
  for (int y = 0; y < 64; y++) {
    float dy = y - 32;
    if (fabsf(dy) >= r) { oled.drawFastHLine(0, y, 128, BK); continue; }
    int dx = lroundf(sqrtf(r * r - dy * dy));
    oled.drawFastHLine(0, y, max(0, 64 - dx), BK);
    oled.drawFastHLine(64 + dx, y, 128, BK);
  }
}

// ---------- menu ----------
int sel = 1;                // row index (skips headers)
float barY = 0, scrollY = 0;
const int ROW_H = 13, LIST_Y = 12;

void nextSel() { do sel = (sel + 1) % nRows; while (rows[sel].header); }

void drawMenu() {
  // header
  oled.fillRect(0, 0, 128, 10, BK);
  oled.setCursor(0, 1); oled.print("MAIN MENU");
  drawBattery(96, 1);
  oled.drawFastHLine(0, 10, 128, WH);

  float targetBar = sel * ROW_H;
  barY += (targetBar - barY) * 0.25f;
  float view = 52 - ROW_H;
  float targetScroll = constrain(targetBar - view / 2, 0.0f, (float)(nRows * ROW_H - 52));
  scrollY += (targetScroll - scrollY) * 0.2f;

  for (int i = 0; i < nRows; i++) {
    int y = LIST_Y + lroundf(i * ROW_H - scrollY);
    if (y < LIST_Y - ROW_H || y > 64) continue;
    if (rows[i].header) {
      oled.setCursor(2, y + 3); oled.print(rows[i].label);
      int w = strlen(rows[i].label) * 6 + 5;
      for (int x = w; x < 124; x += 2) oled.drawPixel(x, y + 6, WH);
    }
  }
  // sliding selection bar
  int by = LIST_Y + lroundf(barY - scrollY);
  oled.fillRoundRect(2, by, 120, ROW_H - 1, 3, WH);
  for (int i = 0; i < nRows; i++) {
    if (rows[i].header) continue;
    int y = LIST_Y + lroundf(i * ROW_H - scrollY);
    if (y < LIST_Y - ROW_H || y > 64) continue;
    bool on = i == sel && fabsf(barY - targetBar) < 3;
    uint16_t c = (y >= by - 2 && y <= by + 2) ? BK : WH;
    int bounce = on ? lroundf(fabsf(sinf(T * 5)) * -1.5f) : 0;
    drawIcon(rows[i].item->icon, 8, y + 1 + bounce, c);
    oled.setTextColor(c); oled.setCursor(24, y + 3); oled.print(rows[i].item->name);
    if (on) { oled.setCursor(110 + lroundf(sinf(T * 6)), y + 3); oled.print(">"); }
    oled.setTextColor(WH);
  }
  // header bar sits on top of scrolled rows
  oled.fillRect(0, 0, 128, LIST_Y - 1, BK);
  oled.setCursor(0, 1); oled.print("MAIN MENU");
  drawBattery(96, 1);
  oled.drawFastHLine(0, 10, 128, WH);
  // scrollbar
  int sh = max(6, 52 * 52 / (nRows * ROW_H)), sy = LIST_Y + lroundf(scrollY * (52 - sh) / fmaxf(1, nRows * ROW_H - 52));
  oled.drawFastVLine(126, sy, sh, WH); oled.drawFastVLine(127, sy, sh, WH);
}

void drawLaunch(const Item* it, float u) {                    // app title card before it starts
  int r = lroundf(sm(u / 0.4f) * 22);
  oled.fillCircle(64, 22, r, WH);
  if (u > 0.3f) {
    drawIcon(it->icon, 59, 17, BK);
  }
  oled.setTextSize(1);
  int w = strlen(it->name) * 6;
  oled.setCursor((128 - w) / 2, 46); oled.print(it->name);
  oled.setCursor(10, 56); oled.print("hold both = menu");
}

// ---------- main state machine ----------
enum Mode { SPLASH, MENU, LAUNCH, APP_RUN };
Mode mode = SPLASH;
float modeT = 0;
const Item* running = nullptr;
bool prevA, prevB;
float bothHeld = 0;
uint32_t lastUs;

void setup() {
  pinMode(PIN_A, INPUT_PULLUP);
  pinMode(PIN_B, INPUT_PULLUP);
  Wire.begin(SDA_PIN, SCL_PIN);
  if (!oled.begin(SSD1306_SWITCHCAPVCC, OLED_ADDR, true, false)) for (;;) delay(1000);
  oled.setTextColor(WH);
  randomSeed(esp_random());
  analogReadResolution(12);
  rows[nRows++] = {true, "GAMES", nullptr};
  for (int i = 0; i < NG; i++) rows[nRows++] = {false, nullptr, &GAMES[i]};
  rows[nRows++] = {true, "ANIMATIONS", nullptr};
  for (int i = 0; i < NA; i++) rows[nRows++] = {false, nullptr, &ANIMS[i]};
  buildSplash();
  barY = sel * ROW_H;
  lastUs = micros();
}

void loop() {
  uint32_t now = micros();
  float dt = fminf((now - lastUs) / 1e6f, 0.05f);
  lastUs = now;
  T += dt; modeT += dt;
  bool a = pinA(), b = pinB();
  bool tapA = a && !prevA, tapB = b && !prevB;
  prevA = a; prevB = b;

  if (mode == APP_RUN) {
    bothHeld = (a && b) ? bothHeld + dt : 0;
    if (bothHeld > 1.5f) {                                    // back to the menu
      bothHeld = 0; mode = MENU; modeT = 0;
      oled.invertDisplay(false); oled.setTextSize(1); oled.setTextColor(WH);
      prevA = prevB = true;                                   // ignore the held touch
      return;
    }
    running->loop();
    return;
  }

  updateBattery();
  oled.clearDisplay();
  oled.setTextSize(1); oled.setTextColor(WH);
  switch (mode) {
    case SPLASH:
      if (drawSplash(modeT) || tapA || tapB) { mode = MENU; modeT = 0; }
      break;
    case MENU:
      if (tapA) nextSel();
      if (tapB) { running = rows[sel].item; mode = LAUNCH; modeT = 0; }
      drawMenu();
      if (modeT < 0.4f) iris(sm(modeT / 0.4f) * 75);
      break;
    case LAUNCH:
      drawLaunch(running, modeT);
      if (modeT > 1.6f) {
        oled.clearDisplay(); oled.display();
        running->setup();
        mode = APP_RUN; modeT = 0; bothHeld = 0;
        return;
      }
      break;
    default: break;
  }
  oled.display();
}
