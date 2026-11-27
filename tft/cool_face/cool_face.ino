/*
  COOL FACE - an animated cartoon boy face for the 1.8" ST7735 TFT (160x128) + ESP32 DevKit.
  Spiky quiff, expressive brows, eyes that look around and blink. Loop (~26 s):
  chill + glances -> one-brow-up smirk -> sunglasses drop ("deal with it") -> laughing ->
  headphones on, vibing to music -> surprised "oh!" -> wink.

  WIRING (same as the other DevKit projects)
    TFT VCC->3V3  GND->GND  SCK->GPIO18  SDA->GPIO23  CS->GPIO5  A0->GPIO2  RESET->GPIO4  LED->3V3
    TOUCH1 SIG->GPIO32 : skip to the next expression     TOUCH2 SIG->GPIO33 : sunglasses on / off

  Libraries: Adafruit ST7735 and ST7789, Adafruit GFX.   Board: ESP32 Dev Module.
*/
#include <SPI.h>
#include <Adafruit_GFX.h>
#include <Adafruit_ST7735.h>

#define TFT_CS    5
#define TFT_DC    2
#define TFT_RST   4
#define PIN_NEXT  32
#define PIN_SHADES 33
#define TOUCH_ON  HIGH
#define TFT_TAB   INITR_BLACKTAB

const int W = 160, H = 128;
Adafruit_ST7735 tft(TFT_CS, TFT_DC, TFT_RST);
struct Canvas : GFXcanvas16 { Canvas() : GFXcanvas16(W, H, false) {} void attach(uint16_t* b) { buffer = b; } };
Canvas cv;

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
void aaEllipse(float cx, float cy, float rx, float ry, uint16_t c, uint8_t a = 255) {
  for (int y = max(0, (int)(cy - ry - 1)); y <= min(H - 1, (int)(cy + ry + 1)); y++)
    for (int x = max(0, (int)(cx - rx - 1)); x <= min(W - 1, (int)(cx + rx + 1)); x++) {
      float dx = (x - cx) / rx, dy = (y - cy) / ry, d = sqrtf(dx * dx + dy * dy);
      float cov = (1 - d) * fminf(rx, ry) + 0.5f;                // ~pixels inside the edge
      if (cov > 0) blendPx(x, y, c, (uint8_t)(a * fminf(1, cov)));
    }
}
void triAA(float x0, float y0, float x1, float y1, float x2, float y2, uint16_t c) {
  cv.fillTriangle(lroundf(x0), lroundf(y0), lroundf(x1), lroundf(y1), lroundf(x2), lroundf(y2), c);
  aaLine(x0, y0, x1, y1, 0.5f, c); aaLine(x1, y1, x2, y2, 0.5f, c); aaLine(x2, y2, x0, y0, 0.5f, c);
}
float sm(float k) { k = constrain(k, 0.0f, 1.0f); return k * k * (3 - 2 * k); }
float mixf(float a, float b, float k) { return a + (b - a) * k; }
float rnd(float a, float b) { return a + (b - a) * (random(0, 10001) / 10000.0f); }

// ---------- palette ----------
uint16_t C_SKIN, C_SKIN_D, C_HAIR, C_HAIR_L, C_LINE, C_WHITE, C_IRIS, C_MOUTH, C_TEETH, C_TONGUE, C_SHADE, C_PHONE;

// ---------- expression state (everything eases towards targets) ----------
enum Mood { CHILL, SMIRK, SHADES, LAUGH, VIBE, SURPRISE, WINK, NMOODS };
const float MOOD_LEN[NMOODS] = {5, 3.5f, 4.5f, 3.5f, 5, 2.5f, 2};
int mood = CHILL; float moodT = 0, T = 0;
float lookX, lookY, tLookX, tLookY, nextLook;      // gaze
float blinkT = -1, nextBlink = 2;
float browL, browR, tBrowL, tBrowR;                // + = raised
float smile, tSmile, open_, tOpen, tilt, tTilt;    // mouth curve, mouth opening, smirk tilt
float shadesY = -60, phonesK, bob;                 // sunglasses height (0 = on), headphones 0..1
bool shadesManual = false;
struct Note { float x, y, life; bool on; } notes[6];

void setMood(int m) { mood = m % NMOODS; moodT = 0; }

// ---------- drawing ----------
void drawBackground() {
  uint16_t* p = cv.getBuffer();
  for (int y = 0; y < H; y++) {
    float k = y / (float)H;
    for (int x = 0; x < W; x++) {
      float d = hypotf(x - 80, y - 64) / 110;
      *p++ = dith(30 + 40 * k - 20 * d, 40 + 20 * k - 20 * d, 90 + 30 * (1 - k) - 30 * d, x, y);
    }
  }
  for (int i = 0; i < 4; i++) {                                  // soft floating rings
    float x = fmodf(20 + i * 45 + T * (4 + i), 200) - 20, y = 20 + (i * 37) % 90 + sinf(T + i) * 5;
    for (int a = 0; a < 24; a++) { float an = a * PI / 12; blendPx(x + cosf(an) * (6 + i * 2), y + sinf(an) * (6 + i * 2), C_WHITE, 40); }
  }
}

void drawFace() {
  float cx = 80, cy = 74 + bob;
  // neck + t-shirt
  aaEllipse(cx, 132, 46, 22, rgb(40, 140, 200));
  cv.fillRect(cx - 9, cy + 30, 18, 14, C_SKIN_D);
  aaEllipse(cx, 120, 12, 5, rgb(30, 110, 170));
  // headphones band (behind the hair)
  if (phonesK > 0.02f) {
    float lift = (1 - phonesK) * 40;
    for (int a = 0; a <= 24; a++) {
      float an = PI + a * PI / 24, an2 = PI + (a + 1) * PI / 24;
      aaLine(cx + cosf(an) * 40, cy - 6 - lift + sinf(an) * 46, cx + cosf(an2) * 40, cy - 6 - lift + sinf(an2) * 46, 2.5f, rgb(40, 40, 50));
    }
  }
  // ears
  for (int s = -1; s <= 1; s += 2) { aaEllipse(cx + s * 35, cy + 2, 7, 9, C_LINE); aaEllipse(cx + s * 35, cy + 2, 6, 8, C_SKIN); aaEllipse(cx + s * 35.5f, cy + 2, 2.5f, 4, C_SKIN_D); }
  // head
  aaEllipse(cx, cy, 35, 39, C_LINE);
  aaEllipse(cx, cy, 34, 38, C_SKIN);
  aaEllipse(cx + 12, cy + 18, 16, 12, C_SKIN_D, 50);            // soft shading on the jaw
  // hair: side fade + big swept quiff
  for (int s = -1; s <= 1; s += 2) aaEllipse(cx + s * 30, cy - 12, 6, 16, C_HAIR);
  aaEllipse(cx, cy - 26, 34, 18, C_HAIR);
  float sway = sinf(T * 1.6f) * 1.2f;
  const float spikes[][4] = {{-30, -22, -36, -44}, {-18, -34, -18, -60}, {-4, -38, 4, -64}, {10, -36, 22, -60}, {22, -30, 38, -46}, {30, -20, 40, -30}};
  for (auto& sp : spikes) {
    float bx = cx + sp[0], by = cy + sp[1], tx = cx + sp[2] + sway, ty = cy + sp[3] + 10;
    triAA(bx - 9, by + 6, bx + 9, by + 6, tx, ty, C_HAIR);
  }
  aaLine(cx - 6, cy - 40, cx + 12, cy - 44, 0.9f, C_HAIR_L, 70);    // subtle shine
  // fringe edge over the forehead
  for (int i = 0; i < 7; i++) { float x = cx - 27 + i * 9; triAA(x - 6, cy - 22, x + 6, cy - 22, x + 3, cy - 12 + (i % 2) * 3, C_HAIR); }

  // ---- eyes ----
  float ey = cy + 2;
  float blink = 0;
  if (blinkT >= 0) blink = blinkT < 0.07f ? blinkT / 0.07f : fmaxf(0, 1 - (blinkT - 0.07f) / 0.08f);
  bool happy = mood == LAUGH, vibe = mood == VIBE;
  for (int s = -1; s <= 1; s += 2) {
    float ex = cx + s * 14;
    bool winkEye = mood == WINK && s == 1 && moodT > 0.3f && moodT < 1.5f;
    float lid = fmaxf(blink, mood == SMIRK ? 0.25f : 0);
    if (happy || vibe || winkEye) {                              // closed: happy arcs
      for (int k = 0; k < 7; k++) { float a0 = PI + k * PI / 7, a1 = PI + (k + 1) * PI / 7;
        aaLine(ex + cosf(a0) * 7, ey + 2 + sinf(a0) * 5 * (happy ? 1 : 0.6f), ex + cosf(a1) * 7, ey + 2 + sinf(a1) * 5 * (happy ? 1 : 0.6f), 1.3f, C_LINE); }
      continue;
    }
    float big = mood == SURPRISE ? 1.25f : 1;
    aaEllipse(ex, ey, 7.5f * big, 8.5f * big, C_LINE);
    aaEllipse(ex, ey, 6.5f * big, 7.5f * big, C_WHITE);
    float ix = ex + lookX * 2.6f, iy = ey + lookY * 2.4f;
    aaDisc(ix, iy, 4.2f * (mood == SURPRISE ? 0.8f : 1), C_IRIS);
    aaDisc(ix, iy, 2.2f, C_LINE);
    aaDisc(ix + 1.5f, iy - 1.6f, 1.2f, C_WHITE);
    if (lid > 0.01f) {                                           // upper lid in skin colour
      int top = (int)(ey - 9 * big), bottom = (int)(ey - 9 * big + 18 * big * lid);
      for (int y = top; y <= bottom; y++) for (int x = (int)(ex - 8 * big); x <= (int)(ex + 8 * big); x++) {
        float dx = (x - ex) / (8 * big), dy = (y - ey) / (9 * big);
        if (dx * dx + dy * dy <= 1.05f) blendPx(x, y, C_SKIN, 255);
      }
      aaLine(ex - 7 * big, bottom, ex + 7 * big, bottom, 1, C_LINE);
    }
  }
  // brows
  for (int s = -1; s <= 1; s += 2) {
    float ex = cx + s * 14, b = s < 0 ? browL : browR;
    float inner = ey - 13 - b * 5, outer = ey - 14 - b * 4 + (mood == SURPRISE ? -3 : 0);
    aaLine(ex - s * 8 + 0, outer, ex + s * 0 - s * 1, inner, 2.0f, C_HAIR);
    aaLine(ex - s * 1, inner, ex + s * 6, inner + 1.5f, 2.0f, C_HAIR);
  }
  // nose + cheeks
  aaLine(cx + 1, ey + 8, cx + 3, ey + 13, 0.8f, C_SKIN_D);
  aaLine(cx + 3, ey + 13, cx - 1, ey + 14, 0.8f, C_SKIN_D);
  if (happy) for (int s = -1; s <= 1; s += 2) aaEllipse(cx + s * 22, ey + 12, 5, 3, rgb(255, 130, 120), 110);

  // ---- mouth ----
  float my = ey + 22, mw = 11 + smile * 2;
  if (open_ > 0.15f) {                                           // open mouth (laugh / surprise)
    float oh = open_ * 9;
    float w2 = mood == SURPRISE ? 5 : mw;
    aaEllipse(cx, my + oh * 0.4f, w2, oh, C_LINE);
    aaEllipse(cx, my + oh * 0.4f, w2 - 1, oh - 1, C_MOUTH);
    if (mood != SURPRISE) { cv.fillRect(cx - w2 + 3, my - oh * 0.5f + 1, (w2 - 3) * 2, 3, C_TEETH); aaEllipse(cx, my + oh * 0.9f, w2 * 0.5f, oh * 0.35f, C_TONGUE); }
  } else {                                                       // curve: smile / smirk
    float prevX = 0, prevY = 0;
    for (int k = 0; k <= 12; k++) {
      float u = k / 12.0f * 2 - 1, x = cx + u * mw;
      float y = my - smile * 4 * (1 - u * u) * -1 + tilt * u * 4 * (u > 0 ? 1 : 0.3f) * -1;
      if (k) aaLine(prevX, prevY, x, y, 1.1f, C_LINE);
      prevX = x; prevY = y;
    }
    if (tilt > 0.3f) aaLine(cx + mw, my - tilt * 4, cx + mw + 2, my - tilt * 4 - 2, 0.9f, C_LINE);   // dimple
  }

  // ---- sunglasses ("deal with it" drop) ----
  if (shadesY > -55) {
    float gy = ey + shadesY;
    for (int s = -1; s <= 1; s += 2) {
      float gx = cx + s * 14;
      cv.fillRoundRect(gx - 11, gy - 6, 22, 12, 4, C_SHADE);
      aaLine(gx - 9, gy - 4, gx - 4, gy - 4, 1, rgb(90, 100, 130), 160);
    }
    cv.fillRect(cx - 4, gy - 4, 8, 3, C_SHADE);
    aaLine(cx - 25, gy - 3, cx - 34, gy - 6, 1.2f, C_SHADE); aaLine(cx + 25, gy - 3, cx + 34, gy - 6, 1.2f, C_SHADE);
    if (shadesY > -2 && shadesY < 1) {                           // shine sweeps across the lenses
      float sx = cx - 26 + fmodf(T * 50, 80);
      for (int s = 0; s < 3; s++) aaLine(sx + s * 3, gy - 6, sx + s * 3 - 4, gy + 6, 0.6f, C_WHITE, 160);
    }
  }
  // ---- headphone cups ----
  if (phonesK > 0.02f) {
    float lift = (1 - phonesK) * 40;
    for (int s = -1; s <= 1; s += 2) {
      float hx = cx + s * 38, hy = cy - 2 - lift;
      cv.fillRoundRect(hx - 7, hy - 12, 14, 24, 6, rgb(40, 40, 50));
      cv.fillRoundRect(hx - 5, hy - 10, 10, 20, 5, C_PHONE);
      aaLine(hx - 2, hy - 6, hx - 2, hy + 6, 0.8f, rgb(255, 200, 200), 150);
    }
  }
}

void drawNotes(float dt) {
  static float spawn = 0;
  if (mood == VIBE && phonesK > 0.8f) {
    spawn -= dt;
    if (spawn <= 0) { for (auto& n : notes) if (!n.on) { n = Note{rnd(0, 1) < 0.5f ? 30.0f : 130.0f, 70, 2.2f, true}; break; } spawn = 0.5f; }
  }
  for (auto& n : notes) if (n.on) {
    n.life -= dt; n.y -= 18 * dt; n.x += sinf(n.life * 4) * 0.6f;
    if (n.life <= 0) { n.on = false; continue; }
    uint8_t a = (uint8_t)(255 * fminf(1, n.life));
    uint16_t c = rgb(255, 220, 90);
    aaEllipse(n.x, n.y, 2.8f, 2.2f, c, a); aaLine(n.x + 2.4f, n.y, n.x + 2.4f, n.y - 9, 0.7f, c, a); aaLine(n.x + 2.4f, n.y - 9, n.x + 6, n.y - 6, 0.7f, c, a);
  }
}

void drawCaption() {
  const char* t = nullptr;
  if (mood == SHADES && shadesY > -1 && moodT > 1.6f) t = "COOL.";
  if (mood == LAUGH) t = "HAHA!";
  if (mood == SURPRISE) t = "OH!";
  if (!t) return;
  int w = strlen(t) * 12;
  cv.setTextSize(2);
  cv.setTextColor(rgb(20, 20, 30)); cv.setCursor(W - w - 5, 7); cv.print(t);
  cv.setTextColor(rgb(255, 230, 90)); cv.setCursor(W - w - 6, 6); cv.print(t);
  cv.setTextSize(1);
}

// ---------- behaviour ----------
void update(float dt) {
  moodT += dt; T += dt;
  if (moodT > MOOD_LEN[mood]) setMood(mood + 1);
  // defaults, then each mood overrides
  tBrowL = tBrowR = 0; tSmile = 0.6f; tOpen = 0; tTilt = 0; bob = 0;
  float tShades = shadesManual ? 0 : -60, tPhones = 0;
  switch (mood) {
    case CHILL: break;
    case SMIRK: tBrowR = 1.2f; tBrowL = -0.3f; tSmile = 0.1f; tTilt = 1; tLookX = 0.8f; tLookY = 0; break;
    case SHADES: tShades = 0; tSmile = moodT > 1.5f ? 0.2f : 0.6f; tTilt = moodT > 1.5f ? 1 : 0; break;
    case LAUGH: tSmile = 1; tOpen = 0.8f + 0.2f * sinf(moodT * 18); bob = fabsf(sinf(moodT * 9)) * -3; tBrowL = tBrowR = 0.6f; break;
    case VIBE: tPhones = 1; tSmile = 0.9f; bob = sinf(moodT * 2 * PI * 1.8f) * 3; tBrowL = tBrowR = 0.3f; break;
    case SURPRISE: tOpen = 0.7f; tSmile = 0; tBrowL = tBrowR = 1.6f; tLookX = 0; tLookY = -0.2f; break;
    case WINK: tSmile = 0.9f; tTilt = 0.6f; tBrowL = 0.4f; break;
  }
  if (mood == CHILL || mood == SHADES || mood == WINK) {         // quick glances around
    nextLook -= dt;
    if (nextLook <= 0) { tLookX = rnd(-1, 1); tLookY = rnd(-0.6f, 0.8f); if (random(3) == 0) tLookX = tLookY = 0; nextLook = rnd(0.7f, 2.2f); }
  }
  float k = fminf(1, dt * 10), kf = fminf(1, dt * 18);
  lookX += (tLookX - lookX) * kf; lookY += (tLookY - lookY) * kf;
  browL += (tBrowL - browL) * k; browR += (tBrowR - browR) * k;
  smile += (tSmile - smile) * k; open_ += (tOpen - open_) * fminf(1, dt * 14); tilt += (tTilt - tilt) * k;
  if (tShades > shadesY) shadesY = fminf(tShades, shadesY + dt * 70);   // glasses drop down slowly...
  else shadesY += (tShades - shadesY) * fminf(1, dt * 8);              // ...and whip back up
  phonesK += (tPhones - phonesK) * fminf(1, dt * 4);
  nextBlink -= dt;
  if (nextBlink <= 0 && blinkT < 0) { blinkT = 0; nextBlink = rnd(2, 4.5f); }
  if (blinkT >= 0 && (blinkT += dt) > 0.15f) blinkT = -1;
}

// ---------- main ----------
bool prevN, prevS;
uint32_t lastUs;

void setup() {
  pinMode(PIN_NEXT, INPUT); pinMode(PIN_SHADES, INPUT);
  cv.attach((uint16_t*)malloc(W * H * 2));
  tft.initR(TFT_TAB);
  tft.setRotation(1);
  tft.setSPISpeed(27000000);
  cv.setTextWrap(false);
  C_SKIN = rgb(244, 196, 150); C_SKIN_D = rgb(214, 156, 112); C_HAIR = rgb(45, 32, 28); C_HAIR_L = rgb(120, 95, 80);
  C_LINE = rgb(40, 25, 25); C_WHITE = rgb(255, 255, 255); C_IRIS = rgb(110, 70, 40); C_MOUTH = rgb(120, 30, 40);
  C_TEETH = rgb(250, 250, 250); C_TONGUE = rgb(230, 100, 110); C_SHADE = rgb(15, 15, 22); C_PHONE = rgb(230, 50, 60);
  randomSeed(esp_random());
  prevN = prevS = true;
  lastUs = micros();
}

void loop() {
  uint32_t now = micros();
  float dt = fminf((now - lastUs) / 1e6f, 0.05f);
  lastUs = now;
  bool n = digitalRead(PIN_NEXT) == TOUCH_ON, s = digitalRead(PIN_SHADES) == TOUCH_ON;
  if (n && !prevN) setMood(mood + 1);
  if (s && !prevS) shadesManual = !shadesManual;
  prevN = n; prevS = s;
  update(dt);
  drawBackground();
  drawFace();
  drawNotes(dt);
  drawCaption();
  tft.drawRGBBitmap(0, 0, cv.getBuffer(), W, H);
}
