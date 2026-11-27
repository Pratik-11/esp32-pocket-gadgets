/*
  SLEEPY TIMER - office power nap: a boy naps at his desk in the daytime, with a 10-minute countdown.
  1.8" ST7735 TFT (160x128) + ESP32 DevKit + 2x TTP223 touch.

  WIRING (same as the other ESP32 DevKit projects)
    TFT VCC->3V3  GND->GND  SCK->GPIO18  SDA->GPIO23  CS->GPIO5  A0->GPIO2  RESET->GPIO4  LED->3V3
    TOUCH1 SIG -> GPIO32 (pause / resume)     TOUCH2 SIG -> GPIO33 (reset to 10:00)

  The boy loops (~60 s): sleepy typing + nodding -> head down on his arms -> sleeping
  (breathing, Zzz, snot bubble, laptop fills with "zzzz") -> startled awake -> again.
  At 0:00 the alarmOn flashes and he jumps awake. Touch either sensor to start again.

  Libraries: Adafruit ST7735 and ST7789, Adafruit GFX.   Board: ESP32 Dev Module.
*/
#include <SPI.h>
#include <Adafruit_GFX.h>
#include <Adafruit_ST7735.h>
#include <Fonts/FreeSansBold12pt7b.h>

#define TFT_CS    5
#define TFT_DC    2
#define TFT_RST   4
#define PIN_PAUSE 32
#define PIN_RESET 33
#define TOUCH_ON  HIGH
#define TFT_TAB   INITR_BLACKTAB
const float TIMER_SEC = 10 * 60;           // 10 minutes

const int W = 160, H = 128, DESK_Y = 88;
Adafruit_ST7735 tft(TFT_CS, TFT_DC, TFT_RST);
struct Canvas : GFXcanvas16 { Canvas() : GFXcanvas16(W, H, false) {} void attach(uint16_t* b) { buffer = b; } };
Canvas cv;
GFXcanvas1 big(320, 40);
struct V2 { float x, y; };

// ---------- colour + anti-aliased helpers ----------
uint16_t rgb(uint8_t r, uint8_t g, uint8_t b) { return ((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3); }
const uint8_t BAYER4[4][4] = {{0, 8, 2, 10}, {12, 4, 14, 6}, {3, 11, 1, 9}, {15, 7, 13, 5}};
inline uint16_t dith(int r, int g, int b, int x, int y) {
  int t = BAYER4[y & 3][x & 3];
  r = constrain(r + (t >> 1), 0, 255); g = constrain(g + (t >> 2), 0, 255); b = constrain(b + (t >> 1), 0, 255);
  return ((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3);
}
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
void aaLine(float x0, float y0, float x1, float y1, float r, uint16_t c, uint8_t alpha = 255) {
  int minx = floorf(fminf(x0, x1) - r - 1), maxx = ceilf(fmaxf(x0, x1) + r + 1), miny = floorf(fminf(y0, y1) - r - 1), maxy = ceilf(fmaxf(y0, y1) + r + 1);
  float dx = x1 - x0, dy = y1 - y0, L2 = dx * dx + dy * dy;
  for (int y = max(0, miny); y <= min(H - 1, maxy); y++)
    for (int x = max(0, minx); x <= min(W - 1, maxx); x++) {
      float t = L2 > 0 ? constrain(((x - x0) * dx + (y - y0) * dy) / L2, 0.0f, 1.0f) : 0;
      float ex = x - (x0 + t * dx), ey = y - (y0 + t * dy), cov = r + 0.5f - sqrtf(ex * ex + ey * ey);
      if (cov > 0) blendPx(x, y, c, (uint8_t)(alpha * fminf(1, cov)));
    }
}
void aaDisc(float cx, float cy, float r, uint16_t c, uint8_t a = 255) { aaLine(cx, cy, cx, cy, r, c, a); }
void glow(float cx, float cy, float rx, float ry, uint16_t c, uint8_t a) {
  for (int y = max(0, (int)(cy - ry)); y <= min(H - 1, (int)(cy + ry)); y++)
    for (int x = max(0, (int)(cx - rx)); x <= min(W - 1, (int)(cx + rx)); x++) {
      float dx = (x - cx) / rx, dy = (y - cy) / ry, d = dx * dx + dy * dy;
      if (d < 1) addPx(x, y, c, (uint8_t)(a * (1 - d) * (1 - d)));
    }
}
// outlined capsule (dark rim then fill) = clean cartoon look
void part(V2 a, V2 b, float r, uint16_t fill, uint16_t rim) { aaLine(a.x, a.y, b.x, b.y, r + 1, rim); aaLine(a.x, a.y, b.x, b.y, r, fill); }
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
// smooth slanted segment digits for the timer
const uint8_t SEG[10] = {0x3F, 0x06, 0x5B, 0x4F, 0x66, 0x6D, 0x7D, 0x07, 0x7F, 0x6F};
float drawNum(const char* s, float x, float y, float h, uint16_t c) {
  float w = h * 0.5f, t = h * 0.08f, g = t * 1.2f, sl = 0.12f, x0 = x;
  for (int pass = 0; pass < 2; pass++) {
    uint16_t col = pass ? c : rgb(0, 0, 0); uint8_t al = pass ? 255 : 120; float o = pass ? 0 : 1.2f;
    x = x0;
    for (const char* p = s; *p; p++) {
      auto P = [&](float px, float py) -> V2 { return {x + px + (h - py) * sl + o, y + py + o}; };
      if (*p == ':') { V2 a = P(t, h * 0.3f), b = P(t, h * 0.72f); aaDisc(a.x, a.y, t * 1.1f, col, al); aaDisc(b.x, b.y, t * 1.1f, col, al); x += t * 4; continue; }
      uint8_t m = (*p >= '0' && *p <= '9') ? SEG[*p - '0'] : 0;
      V2 sg[7][2] = {{P(g, 0), P(w - g, 0)}, {P(w, g), P(w, h / 2 - g)}, {P(w, h / 2 + g), P(w, h - g)},
                     {P(g, h), P(w - g, h)}, {P(0, h / 2 + g), P(0, h - g)}, {P(0, g), P(0, h / 2 - g)}, {P(g, h / 2), P(w - g, h / 2)}};
      for (int i = 0; i < 7; i++) if (m & (1 << i)) aaLine(sg[i][0].x, sg[i][0].y, sg[i][1].x, sg[i][1].y, t, col, al);
      x += w + t * 3.5f;
    }
  }
  return x - x0;
}

// ---------- palette ----------
uint16_t C_SKIN, C_SKIN_D, C_HAIR, C_HOOD, C_HOOD_D, C_DESK, C_DESK_D, C_RIM, C_WHITE, C_SCREEN, C_CODE1, C_CODE2, C_WARM, C_RED;

// ---------- state ----------
float T = 0, loopT = 0;
float remaining = TIMER_SEC;
bool paused = false, alarmOn = false;
float alarmT = 0;

// eased pose values
float down = 0, nod = 0, tiltS = 0, jolt = 0;
uint8_t eyes = 0;    // 0 open, 1 droopy, 2 closed, 3 wide
uint8_t mouth = 0;   // 0 smile-line, 1 open snore, 2 shout
float typing = 0, zzz = 0, bubble = 0, stretch = 0;
bool mumble = false;
int zTyped = 0;

float sm(float k) { k = constrain(k, 0.0f, 1.0f); return k * k * (3 - 2 * k); }
float mixf(float a, float b, float k) { return a + (b - a) * k; }

// ---------- scene ----------
void drawRoom() {
  uint16_t* p = cv.getBuffer();
  for (int y = 0; y < H; y++) {                               // bright office wall
    float k = y / (float)H;
    int r = 232 - 22 * k, g = 226 - 22 * k, b = 212 - 18 * k;
    for (int x = 0; x < W; x++) *p++ = dith(r, g, b, x, y);
  }
  // big window: daylight sky, sun, drifting clouds, half-open blinds
  for (int y = 7; y < 47; y++) for (int x = 7; x < 57; x++) { float k = (y - 7) / 40.0f; cv.getBuffer()[y * W + x] = dith(110 + 70 * k, 175 + 45 * k, 245, x, y); }
  aaDisc(46, 17, 5, rgb(255, 235, 120));
  for (int i = 0; i < 8; i++) { float a = i * PI / 4 + T * 0.3f; aaLine(46 + cosf(a) * 7, 17 + sinf(a) * 7, 46 + cosf(a) * 9.5f, 17 + sinf(a) * 9.5f, 0.6f, rgb(255, 230, 120), 200); }
  for (int c = 0; c < 2; c++) {
    float cx = fmodf(10 + c * 40 + T * (3 + c * 2), 70) + 2, cy = 30 + c * 8;
    aaDisc(cx, cy, 4, C_WHITE, 230); aaDisc(cx + 5, cy - 2, 5, C_WHITE, 230); aaDisc(cx + 10, cy, 4, C_WHITE, 230);
  }
  cv.fillRect(0, 0, 7, H, rgb(215, 208, 195)); cv.fillRect(57, 0, 6, 50, rgb(215, 208, 195));   // tidy the cloud edges
  for (int y = 8; y < 22; y += 3) cv.drawFastHLine(7, y, 50, rgb(235, 235, 240));               // blinds
  cv.drawRect(6, 6, 52, 42, rgb(245, 245, 248)); cv.drawRect(5, 5, 54, 44, rgb(170, 165, 160));
  cv.drawFastVLine(32, 6, 42, rgb(245, 245, 248));
  glow(32, 60, 40, 26, rgb(255, 250, 220), 40);               // sunlight on the wall
  // office plant on the right
  cv.fillRoundRect(142, DESK_Y - 12, 12, 12, 2, rgb(200, 110, 70)); cv.drawFastHLine(142, DESK_Y - 12, 12, rgb(230, 140, 95));
  for (int i = 0; i < 5; i++) { float a = -PI / 2 + (i - 2) * 0.45f + 0.06f * sinf(T * 1.2f + i); aaLine(148, DESK_Y - 12, 148 + cosf(a) * 14, DESK_Y - 12 + sinf(a) * 14, 1.6f, rgb(70, 160, 80)); }
  // desk
  cv.fillRect(0, DESK_Y, W, H - DESK_Y, C_DESK);
  cv.drawFastHLine(0, DESK_Y, W, rgb(210, 175, 130));
  for (int x = 6; x < W; x += 28) cv.drawFastHLine(x, DESK_Y + 9, 14, C_DESK_D);
  // coffee mug with steam
  cv.fillRoundRect(10, DESK_Y - 11, 9, 11, 2, rgb(70, 120, 200)); aaLine(19, DESK_Y - 8, 21, DESK_Y - 5, 1, rgb(70, 120, 200));
  cv.drawFastHLine(11, DESK_Y - 9, 7, rgb(150, 190, 240));
  for (int s = 0; s < 2; s++) for (int k = 0; k < 7; k++) blendPx(13 + s * 3 + lroundf(1.3f * sinf(k * 0.8f + T * 3 + s)), DESK_Y - 13 - k * 1.5f, C_WHITE, 160 - k * 20);
}

void drawLaptop(bool awake) {
  // base (3/4 view)
  cv.fillTriangle(88, DESK_Y, 144, DESK_Y, 140, DESK_Y - 5, rgb(150, 155, 170));
  cv.fillTriangle(88, DESK_Y, 140, DESK_Y - 5, 96, DESK_Y - 5, rgb(150, 155, 170));
  cv.drawFastHLine(96, DESK_Y - 5, 44, rgb(200, 205, 220));
  // screen: lid + glowing panel
  cv.fillTriangle(98, DESK_Y - 5, 140, DESK_Y - 5, 136, 50, rgb(70, 75, 90));
  cv.fillTriangle(98, DESK_Y - 5, 136, 50, 102, 50, rgb(70, 75, 90));
  cv.fillTriangle(101, DESK_Y - 7, 137, DESK_Y - 7, 134, 53, C_SCREEN);
  cv.fillTriangle(101, DESK_Y - 7, 134, 53, 104, 53, C_SCREEN);
  if (awake) {                                                // code scrolling while he types
    int off = (int)(T * 6 * typing);
    for (int i = 0; i < 7; i++) {
      int y = 56 + i * 4, len = 6 + ((i + off) * 7) % 20, x = 105 + ((i + off) % 3) * 3;
      uint16_t c = ((i + off) % 3 == 0) ? C_CODE1 : C_CODE2;
      cv.drawFastHLine(x, y, min(len, 132 - x), c);
    }
    if (fmodf(T, 1) < 0.5f) cv.fillRect(105, 56 + 6 * 4 + 2, 3, 2, C_WHITE);   // cursor
  } else {                                                    // his face is on the keys: zzzzzz
    cv.setTextColor(rgb(150, 230, 255));
    int n = zTyped, perLine = 5;
    for (int i = 0; i < n && i < 30; i++) { cv.setCursor(105 + (i % perLine) * 5, 55 + (i / perLine) * 5); cv.setTextSize(1); cv.print('z'); }
  }
  cv.fillRect(131, 60, 7, 7, rgb(255, 230, 90)); cv.drawFastHLine(132, 62, 5, rgb(200, 160, 60)); cv.drawFastHLine(132, 64, 4, rgb(200, 160, 60));   // sticky note
}

// ---------- the boy ----------
void drawBoy(float dt) {
  float br = sinf(T * 1.4f) * (down > 0.5f ? 1.2f : 0.5f);   // breathing
  // body / hoodie
  V2 shL = {mixf(32, 30, down), mixf(66, 76, down) + br * 0.5f}, shR = {mixf(64, 68, down), mixf(66, 76, down) + br * 0.5f};
  cv.fillRoundRect(lroundf(shL.x - 4), lroundf(shL.y - 4), lroundf(shR.x - shL.x + 8), DESK_Y - lroundf(shL.y) + 8, 8, C_RIM);
  cv.fillRoundRect(lroundf(shL.x - 3), lroundf(shL.y - 3), lroundf(shR.x - shL.x + 6), DESK_Y - lroundf(shL.y) + 8, 7, C_HOOD);
  cv.fillTriangle(44, lroundf(shL.y - 3), 52, lroundf(shL.y - 3), 48, lroundf(shL.y + 3), C_WHITE);   // collar
  cv.fillTriangle(46.5f, shL.y + 1, 49.5f, shL.y + 1, 48, shL.y + 16, rgb(200, 50, 60));                // tie
  aaDisc(48, shL.y + 1.5f, 1.6f, rgb(170, 40, 50));
  // head pose
  float hx = mixf(48, 50, down) + jolt * 0, hy = mixf(48 + nod * 5, 70, down) + br - jolt * 3;
  float tilt = mixf(nod * 0.15f + tiltS, 0.55f, down);
  float c = cosf(tilt), s = sinf(tilt);
  auto Hd = [&](float x, float y) -> V2 { return {hx + x * c - y * s, hy + x * s + y * c}; };
  // arms: on the keyboard when awake, crossed under the head when asleep
  V2 handL = {mixf(mixf(40 + sinf(T * 9 * typing) * typing, 34, down), 26, stretch), mixf(mixf(DESK_Y - 2, 82, down), 24 + 3 * sinf(T * 3), stretch)};
  V2 handR = {mixf(mixf(62 + sinf(T * 9 * typing + 1.5f) * typing, 66, down), 70, stretch), mixf(mixf(DESK_Y - 2, 84, down), 24 + 3 * sinf(T * 3 + 1), stretch)};
  part({shL.x, shL.y + 2}, handL, 4, C_HOOD, C_RIM);
  part({shR.x, shR.y + 2}, handR, 4, C_HOOD, C_RIM);
  aaDisc(handL.x, handL.y, 3, C_SKIN); aaDisc(handR.x, handR.y, 3, C_SKIN);
  if (down > 0.6f) part({26, 84}, {72, 86}, 5, C_HOOD, C_RIM);   // crossed forearms pillow
  // ears, face, hair
  for (int sd = -1; sd <= 1; sd += 2) { V2 e = Hd(sd * 12, 1); aaDisc(e.x, e.y, 3.5f, C_RIM); aaDisc(e.x, e.y, 2.6f, C_SKIN); }
  { V2 f = Hd(0, 0); aaDisc(f.x, f.y, 13, C_RIM); aaDisc(f.x, f.y, 12, C_SKIN); }
  for (int i = 0; i < 9; i++) {                               // messy hair cap + spikes
    float a = PI + i * PI / 8;
    V2 base = Hd(cosf(a) * 11, sinf(a) * 11 - 1), tip = Hd(cosf(a) * 15, sinf(a) * 15 - 3 + (i & 1) * 2);
    aaLine(base.x, base.y, tip.x, tip.y, 2.4f, C_HAIR);
  }
  for (int y = -12; y <= -4; y++) for (int x = -12; x <= 12; x++) if (x * x + y * y <= 140 && y < -6 + (abs(x) % 5 == 0 ? 3 : 0)) { V2 q = Hd(x, y); blendPx(lroundf(q.x), lroundf(q.y), C_HAIR, 255); }
  // eyes
  for (int sd = -1; sd <= 1; sd += 2) {
    V2 e = Hd(sd * 5, 1);
    switch (eyes) {
      case 0: aaDisc(e.x, e.y, 1.6f, rgb(30, 25, 30)); addPx(e.x + 0.6f, e.y - 0.7f, C_WHITE); break;
      case 1: { V2 a = Hd(sd * 5 - 2.5f, 1), b = Hd(sd * 5 + 2.5f, 1); aaLine(a.x, a.y, b.x, b.y, 0.6f, rgb(30, 25, 30)); V2 m = Hd(sd * 5, 2); aaDisc(m.x, m.y, 1, rgb(30, 25, 30)); } break;
      case 2: { V2 a = Hd(sd * 5 - 2.5f, 1), m = Hd(sd * 5, 2.4f), b = Hd(sd * 5 + 2.5f, 1); aaLine(a.x, a.y, m.x, m.y, 0.6f, rgb(30, 25, 30)); aaLine(m.x, m.y, b.x, b.y, 0.6f, rgb(30, 25, 30)); } break;
      case 3: aaDisc(e.x, e.y, 2.6f, C_WHITE); aaDisc(e.x, e.y, 1.3f, rgb(30, 25, 30)); break;
      case 4: { V2 a = Hd(sd * 5 - 2.5f, 2), m = Hd(sd * 5, -0.5f), b = Hd(sd * 5 + 2.5f, 2); aaLine(a.x, a.y, m.x, m.y, 0.6f, rgb(30, 25, 30)); aaLine(m.x, m.y, b.x, b.y, 0.6f, rgb(30, 25, 30)); } break;
    }
  }
  // cheeks + mouth
  for (int sd = -1; sd <= 1; sd += 2) { V2 ch = Hd(sd * 8, 5); aaDisc(ch.x, ch.y, 2, rgb(255, 140, 140), 110); }
  V2 m = Hd(0, 7);
  if (mouth == 1) { aaDisc(m.x, m.y, 1.8f + 0.5f * sinf(T * 1.4f), rgb(120, 50, 60)); }
  else if (mouth == 2) { aaDisc(m.x, m.y + 0.5f, 2.6f, rgb(120, 50, 60)); }
  else { V2 a = Hd(-2, 7), b = Hd(2, 7); aaLine(a.x, a.y, b.x, b.y, 0.5f, rgb(120, 60, 60)); }
  // deep sleep extras: snot bubble + drool
  if (bubble > 0.05f) {
    V2 n = Hd(4, 5.5f);
    float r = bubble * (2 + 2.5f * (0.5f + 0.5f * sinf(T * 1.4f)));
    aaDisc(n.x + r * 0.7f, n.y, r, rgb(170, 220, 255), 120);
    addPx(n.x + r * 0.4f, n.y - r * 0.5f, C_WHITE);
  }
  if (down > 0.9f && eyes == 2) { V2 d = Hd(-1, 9); float q = fmodf(T * 0.3f, 1); aaLine(d.x, d.y, d.x - 0.5f, d.y + 2 + q * 3, 0.8f, rgb(160, 210, 255), 170); }
}

void drawZzz() {
  if (zzz < 0.05f) return;
  float hx = mixf(48, 50, down), hy = mixf(48, 70, down);
  for (int i = 0; i < 3; i++) {
    float q = fmodf(T * 0.35f + i / 3.0f, 1);
    cv.setTextSize(q > 0.55f ? 2 : 1);
    uint16_t col = rgb(60, 90, 170);
    cv.setTextColor(col);
    cv.setCursor(lroundf(hx + 14 + q * 16 + sinf(T * 2 + i) * 2), lroundf(hy - 14 - q * 26));
    if (q < 0.92f) cv.print('Z');
  }
  cv.setTextSize(1);
}

// ---------- timer panel ----------
void drawTimer() {
  int left = (int)ceilf(remaining);
  char b[8]; snprintf(b, sizeof b, "%02d:%02d", left / 60, left % 60);
  bool blink = paused && fmodf(T, 1) < 0.4f;
  cv.fillRoundRect(96, 3, 61, 26, 6, rgb(10, 12, 30));
  cv.drawRoundRect(96, 3, 61, 26, 6, alarmOn ? C_RED : rgb(90, 110, 170));
  if (!blink) drawNum(b, 101, 7, 13, alarmOn ? C_RED : rgb(240, 245, 255));
  float k = remaining / TIMER_SEC;                            // progress bar
  aaLine(101, 24, 152, 24, 1, rgb(50, 60, 90));
  aaLine(101, 24, 101 + 51 * k, 24, 1, k < 0.15f ? C_RED : rgb(110, 220, 255));
  if (paused) { cv.fillRect(88, 8, 2, 7, C_WHITE); cv.fillRect(92, 8, 2, 7, C_WHITE); }
}

// ---------- the sleep loop (choreography, 60 s) ----------
void choreograph(float dt) {
  float u = TIMER_SEC - remaining;                            // seconds into the nap
  float tDown = 0, tTilt = 0, tStr = 0; uint8_t e = 1, mo = 0; float ty = 0, z = 0, bub = 0;
  mumble = false;
  if (u < 4) { ty = 0.7f; e = u > 1.5f && u < 3.5f ? 2 : 1; mo = (u > 1.5f && u < 3.5f) ? 2 : 0; }   // yawn
  else if (u < 7.5f) { tStr = 1; e = 2; mo = 2; tTilt = -0.15f; }                                  // big stretch
  else if (u < 10.5f) { tDown = sm((u - 7.5f) / 3); e = 2; }                                       // head down
  else {                                                                                           // nap
    tDown = 1; e = 2; mo = 1; z = 1; bub = u > 18 ? 1 : 0;
    zTyped = min(30, (int)((u - 10.5f) * 0.8f));
    float w = fmodf(u - 10.5f, 37);                          // every ~37 s: twitch + mumble
    if (w > 30 && w < 32) { tTilt = 0.18f * sinf(w * 14); bub = 0; mumble = true; e = (w > 30.6f && w < 31.2f) ? 1 : 2; }
  }
  if (u < 10.5f) zTyped = 0;
  float k = 1 - expf(-dt * 6);
  down += (tDown - down) * k; nod += (0 - nod) * k; stretch += (tStr - stretch) * (1 - expf(-dt * 4));
  tiltS += (tTilt - tiltS) * k; typing += (ty - typing) * k; zzz += (z - zzz) * k; bubble += (bub - bubble) * (1 - expf(-dt * 1.5f));
  jolt = fmaxf(0, jolt - dt * 4);
  eyes = e; mouth = mo;
}

// ---------- main ----------
bool prevP, prevR;
uint32_t lastUs;

void setup() {
  pinMode(PIN_PAUSE, INPUT);
  pinMode(PIN_RESET, INPUT);
  cv.attach((uint16_t*)malloc(W * H * 2));
  tft.initR(TFT_TAB);
  tft.setRotation(1);
  tft.setSPISpeed(27000000);
  cv.setTextWrap(false);
  C_SKIN = rgb(255, 210, 170); C_SKIN_D = rgb(220, 160, 120); C_HAIR = rgb(60, 40, 35); C_HOOD = rgb(150, 195, 240); C_HOOD_D = rgb(100, 145, 200);
  C_DESK = rgb(180, 140, 100); C_DESK_D = rgb(150, 112, 78); C_RIM = rgb(30, 25, 35); C_WHITE = rgb(255, 255, 255);
  C_SCREEN = rgb(35, 60, 95); C_CODE1 = rgb(120, 230, 160); C_CODE2 = rgb(150, 190, 255); C_WARM = rgb(255, 180, 90); C_RED = rgb(255, 70, 70);
  lastUs = micros();
}

void loop() {
  uint32_t now = micros();
  float dt = fminf((now - lastUs) / 1e6f, 0.05f);
  lastUs = now;
  T += dt;

  bool p = digitalRead(PIN_PAUSE) == TOUCH_ON, r = digitalRead(PIN_RESET) == TOUCH_ON;
  bool tapP = p && !prevP, tapR = r && !prevR;
  prevP = p; prevR = r;
  if (alarmOn) {
    alarmT += dt;
    if ((tapP || tapR) && alarmT > 1) { alarmOn = false; remaining = TIMER_SEC; paused = false; loopT = 0; }
  } else {
    if (tapP) paused = !paused;
    if (tapR) { remaining = TIMER_SEC; paused = false; loopT = 0; }
    if (!paused) {
      remaining -= dt;
      loopT += dt;
      if (remaining <= 0) { remaining = 0; alarmOn = true; alarmT = 0; }
    }
  }

  if (alarmOn) {                                                // jump awake, eyes wide, shouting
    down += (0 - down) * fminf(1, dt * 10); nod = 0; typing = 0; zzz = 0; bubble = 0;
    bool refreshed = alarmT > 1.4f;
    eyes = refreshed ? 4 : 3; mouth = refreshed ? 0 : 2;
    tiltS = refreshed ? 0 : 0.15f * sinf(alarmT * 20) * expf(-alarmT);
    jolt = refreshed ? 0 : fabsf(sinf(alarmT * 12)) * 0.6f;
    stretch += ((refreshed ? 1.0f : 0.0f) - stretch) * fminf(1, dt * 4);
  } else choreograph(paused ? 0 : dt);

  drawRoom();
  drawLaptop(down < 0.5f);
  drawBoy(dt);
  drawZzz();
  if (jolt > 0.5f && !alarmOn) { cv.setTextColor(rgb(255, 230, 80)); cv.setTextSize(2); cv.setCursor(68, 22); cv.print('!'); cv.setTextSize(1); }
  if (mumble) { cv.setTextColor(rgb(90, 90, 110)); cv.setCursor(66, 54); cv.print("mm..."); }
  drawTimer();
  if (alarmOn) {
    bool on = fmodf(alarmT, 0.5f) < 0.25f;
    if (on) for (int i = 0; i < W * H; i++) cv.getBuffer()[i] |= rgb(60, 0, 0);
    cv.fillRoundRect(14, 92, 132, 24, 8, rgb(20, 10, 20));
    cv.drawRoundRect(14, 92, 132, 24, 8, C_RED);
    aaText("TIME'S UP!", 0, 109, on ? C_WHITE : rgb(255, 200, 80), true);
    for (int i = 0; i < 3; i++) { float rr = 6 + i * 6 + fmodf(alarmT * 30, 6); for (int a = -40; a <= 40; a += 8) { float ra = a * PI / 180; addPx(126 + cosf(ra) * rr, 16 + sinf(ra) * rr, C_RED); addPx(126 - cosf(ra) * rr - 60, 16 + sinf(ra) * rr, C_RED); } }
    if (alarmT > 1 && fmodf(T, 1) < 0.65f) { cv.setTextColor(rgb(60, 40, 40)); cv.setCursor(26, 119); cv.print("touch to start again"); }
  }
  tft.drawRGBBitmap(0, 0, cv.getBuffer(), W, H);
}
