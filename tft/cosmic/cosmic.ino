/*
  COSMIC - full-colour animation for a 1.8" ST7735 SPI TFT (160x128) on an ESP32 DevKit
  + 2x TTP223 touch sensors.

  WIRING (see CONNECTIONS.md for the full table/diagram)
    TFT VCC  -> 3V3           TFT GND -> GND
    TFT SCK  -> GPIO18        TFT SDA (MOSI) -> GPIO23
    TFT CS   -> GPIO5         TFT A0 / DC    -> GPIO2
    TFT RESET-> GPIO4         TFT LED / BL   -> 3V3
    TOUCH1 SIG -> GPIO32 (next effect)     TOUCH2 SIG -> GPIO33 (turbo / new colours)
    Touch VCC -> 3V3, GND -> GND

  Effects (15 s each, auto-cycle): rainbow plasma, hyperspace warp, textured tunnel,
  fireworks with fading trails, 3D particle torus. Frames are drawn into an off-screen
  16-bit canvas and pushed in one go, so there is no flicker.

  Libraries: "Adafruit ST7735 and ST7789 Library", "Adafruit GFX Library"
  Board: "ESP32 Dev Module"
*/
#include <SPI.h>
#include <Adafruit_GFX.h>
#include <Adafruit_ST7735.h>

#define TFT_CS    5
#define TFT_DC    2
#define TFT_RST   4
#define PIN_NEXT  32
#define PIN_TURBO 33
#define TOUCH_ON  HIGH
#define TFT_TAB   INITR_BLACKTAB     // if colours/edges look wrong try INITR_GREENTAB or INITR_REDTAB
const float EFFECT_SEC = 15;

const int W = 160, H = 128;
Adafruit_ST7735 tft(TFT_CS, TFT_DC, TFT_RST);
GFXcanvas16 canvas(W, H);
uint16_t* buf;

// ---------- colour helpers ----------
uint16_t rgb(uint8_t r, uint8_t g, uint8_t b) { return ((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3); }
uint16_t hsv(uint8_t h, uint8_t s, uint8_t v) {       // h 0..255
  uint8_t reg = h / 43, rem = (h - reg * 43) * 6;
  uint8_t p = (v * (255 - s)) >> 8, q = (v * (255 - ((s * rem) >> 8))) >> 8, t = (v * (255 - ((s * (255 - rem)) >> 8))) >> 8;
  switch (reg) {
    case 0: return rgb(v, t, p); case 1: return rgb(q, v, p); case 2: return rgb(p, v, t);
    case 3: return rgb(p, q, v); case 4: return rgb(t, p, v); default: return rgb(v, p, q);
  }
}
uint16_t scale565(uint16_t c, uint8_t k) {             // brightness 0..255
  uint16_t r = (c >> 11) & 31, g = (c >> 5) & 63, b = c & 31;
  return ((r * k >> 8) << 11) | ((g * k >> 8) << 5) | (b * k >> 8);
}
void fadeAll(uint8_t k) { for (int i = 0; i < W * H; i++) buf[i] = scale565(buf[i], k); }
inline void px(int x, int y, uint16_t c) { if ((unsigned)x < W && (unsigned)y < H) buf[y * W + x] = c; }
void addPx(int x, int y, uint16_t c) {                 // additive blend (glow)
  if ((unsigned)x >= W || (unsigned)y >= H) return;
  uint16_t o = buf[y * W + x];
  uint16_t r = min(31, ((o >> 11) & 31) + ((c >> 11) & 31)), g = min(63, ((o >> 5) & 63) + ((c >> 5) & 63)), b = min(31, (o & 31) + (c & 31));
  buf[y * W + x] = (r << 11) | (g << 5) | b;
}
float rnd(float a, float b) { return a + (b - a) * (random(0, 10001) / 10000.0f); }

int8_t SIN[256];
uint16_t PAL[256];
uint8_t ANG[H][W], DST[H][W], RAD[H][W];               // tunnel + plasma lookup tables
uint8_t palShift = 0;
void buildPalette(uint8_t base) {
  for (int i = 0; i < 256; i++) {
    uint8_t v = 128 + SIN[(i * 2) & 255] / 2 + 64;
    PAL[i] = hsv(base + i, 230, min(255, (int)v));
  }
}
void initTables() {
  for (int i = 0; i < 256; i++) SIN[i] = (int8_t)lroundf(127 * sinf(i * 2 * PI / 256));
  for (int y = 0; y < H; y++)
    for (int x = 0; x < W; x++) {
      float dx = x - W / 2, dy = y - H / 2, d = sqrtf(dx * dx + dy * dy) + 0.5f;
      ANG[y][x] = (uint8_t)((atan2f(dy, dx) / (2 * PI) + 0.5f) * 256);
      DST[y][x] = (uint8_t)((int)(3000 / d) & 255);
      RAD[y][x] = (uint8_t)((int)(d * 3) & 255);
    }
  buildPalette(0);
}

float T = 0, effT = 0;
int eff = 0;
bool turbo = false;

// ---------- 1. rainbow plasma ----------
void fxPlasma() {
  int t = (int)(T * (turbo ? 120 : 60)), t2 = (int)(T * 37);
  for (int y = 0; y < H; y++) {
    int sy = SIN[(y * 3 + t) & 255];
    uint16_t* row = buf + y * W;
    for (int x = 0; x < W; x++) {
      int v = SIN[(x * 2 + t2) & 255] + sy + SIN[((x + y) + t / 2) & 255] + SIN[(RAD[y][x] + t) & 255];
      row[x] = PAL[((v >> 2) + t / 2) & 255];
    }
  }
}

// ---------- 2. hyperspace warp ----------
struct Star { float x, y, z; uint8_t hue; };
Star stars[220];
void fxWarp(float dt) {
  static bool init = false;
  if (!init || effT < 0.05f) { for (auto& s : stars) s = {rnd(-80, 80), rnd(-64, 64), rnd(1, 80), (uint8_t)random(256)}; init = true; }
  fadeAll(turbo ? 150 : 110);
  // nebula glow in the centre
  for (int i = 0; i < 60; i++) { float a = rnd(0, 2 * PI), r = rnd(0, 18); addPx(W / 2 + cosf(a) * r * 1.4f, H / 2 + sinf(a) * r, hsv((uint8_t)(T * 20 + r * 4), 255, 40)); }
  float spd = (turbo ? 160 : 70) + 40 * sinf(T * 0.5f);
  for (auto& s : stars) {
    float z0 = s.z;
    s.z -= spd * dt;
    if (s.z < 1) { s = {rnd(-80, 80), rnd(-64, 64), 80, (uint8_t)random(256)}; continue; }
    int x0 = W / 2 + s.x / z0 * 40, y0 = H / 2 + s.y / z0 * 40, x1 = W / 2 + s.x / s.z * 40, y1 = H / 2 + s.y / s.z * 40;
    uint8_t br = (uint8_t)constrain(255 - s.z * 3, 40, 255);
    uint16_t c = hsv(s.hue + palShift, 120, br);
    canvas.drawLine(x0, y0, x1, y1, c);
    if (s.z < 20) px(x1 + 1, y1, rgb(255, 255, 255));
  }
}

// ---------- 3. textured tunnel ----------
void fxTunnel() {
  int tz = (int)(T * (turbo ? 160 : 70)), ta = (int)(T * 24);
  int ox = lroundf(18 * sinf(T * 0.7f)), oy = lroundf(12 * cosf(T * 0.9f));
  for (int y = 0; y < H; y++) {
    uint16_t* row = buf + y * W;
    int sy = constrain(y + oy, 0, H - 1);
    for (int x = 0; x < W; x++) {
      int sx = constrain(x + ox, 0, W - 1);
      uint8_t a = ANG[sy][sx] + ta, d = DST[sy][sx] + tz;
      uint8_t check = ((a >> 4) ^ (d >> 4)) & 1;
      uint8_t depth = DST[sy][sx];
      uint8_t br = depth > 200 ? 255 : depth + 55;
      row[x] = hsv(d + palShift, 220, check ? br : br / 3);
    }
  }
}

// ---------- 4. fireworks ----------
struct Spark { float x, y, vx, vy, life; uint16_t c; };
Spark sparks[500]; int nSparks = 0;
struct Rocket { float x, y, vy; uint8_t hue; bool live; };
Rocket rockets[6];
void fxFireworks(float dt) {
  static float nextLaunch = 0;
  if (effT < 0.05f) { nSparks = 0; nextLaunch = 0; for (auto& r : rockets) r.live = false; fadeAll(0); }
  fadeAll(200);
  if (effT > nextLaunch) {
    for (auto& r : rockets) if (!r.live) { r = {rnd(20, 140), (float)H, rnd(-115, -90), (uint8_t)random(256), true}; break; }
    nextLaunch = effT + rnd(0.25f, turbo ? 0.35f : 0.8f);
  }
  for (auto& r : rockets) {
    if (!r.live) continue;
    r.y += r.vy * dt; r.vy += 60 * dt;
    addPx(r.x, r.y, rgb(255, 220, 160)); addPx(r.x, r.y + 1, rgb(120, 80, 40));
    if (r.vy > -15) {
      r.live = false;
      int n = 60; bool ring = random(2);
      for (int i = 0; i < n && nSparks < 500; i++) {
        float a = i * 2 * PI / n + rnd(0, 0.1f), sp = ring ? 55 : rnd(15, 65);
        sparks[nSparks++] = {r.x, r.y, cosf(a) * sp, sinf(a) * sp, rnd(1.0f, 1.8f), hsv(r.hue + random(30), 200, 255)};
      }
    }
  }
  int j = 0;
  for (int i = 0; i < nSparks; i++) {
    Spark& s = sparks[i];
    s.vy += 40 * dt; s.vx *= 0.98f; s.vy *= 0.98f; s.x += s.vx * dt; s.y += s.vy * dt; s.life -= dt;
    if (s.life <= 0) continue;
    uint16_t c = s.life < 0.5f ? scale565(s.c, (uint8_t)(s.life * 510)) : s.c;
    addPx(s.x, s.y, c);
    sparks[j++] = s;
  }
  nSparks = j;
}

// ---------- 5. 3D particle torus ----------
void fxTorus() {
  fadeAll(90);
  float a = T * 0.9f, b = T * 0.6f, ca = cosf(a), sa = sinf(a), cb = cosf(b), sb = sinf(b);
  for (int i = 0; i < 48; i++) {
    float th = i * 2 * PI / 48, ct = cosf(th), st = sinf(th);
    for (int k = 0; k < 16; k++) {
      float ph = k * 2 * PI / 16 + T, cp = cosf(ph), sp = sinf(ph);
      float x = (2.2f + cp) * ct, y = (2.2f + cp) * st, z = sp;
      float y1 = y * ca - z * sa, z1 = y * sa + z * ca;
      float x2 = x * cb - z1 * sb, z2 = x * sb + z1 * cb;
      float s = 70 / (z2 + 6);
      int sx = W / 2 + x2 * s * 1.1f, sy = H / 2 + y1 * s;
      uint8_t br = (uint8_t)constrain(200 - z2 * 50, 50, 255);
      uint16_t c = hsv((uint8_t)(i * 5 + T * 40) + palShift, 220, br);
      px(sx, sy, c);
      if (z2 < 0) { px(sx + 1, sy, c); px(sx, sy + 1, c); px(sx + 1, sy + 1, c); }
    }
  }
}

// ---------- title + transitions ----------
void titleOverlay(float u) {
  if (u > 3) return;
  const char* t = "COSMIC";
  canvas.setTextSize(3);
  int x = (W - 6 * 18) / 2, y = 50;
  for (int i = 0; t[i]; i++) {
    float bounce = fmaxf(0, 1 - u * 1.5f + i * 0.08f) * 30;
    canvas.setTextColor(rgb(0, 0, 0)); canvas.setCursor(x + i * 18 + 2, y + 2 - bounce); canvas.print(t[i]);
    canvas.setTextColor(hsv(i * 40 + T * 80, 200, 255)); canvas.setCursor(x + i * 18, y - bounce); canvas.print(t[i]);
  }
  canvas.setTextSize(1);
}
const char* NAMES[] = {"PLASMA", "WARP", "TUNNEL", "FIREWORKS", "TORUS"};
void nameTag(float u) {
  if (u > 1.5f) return;
  canvas.fillRoundRect(4, H - 16, strlen(NAMES[eff]) * 6 + 8, 12, 3, rgb(0, 0, 0));
  canvas.setTextColor(hsv(T * 60, 160, 255)); canvas.setCursor(8, H - 14); canvas.print(NAMES[eff]);
}

// ---------- main ----------
bool prevN, prevT;
uint32_t lastUs;

void setup() {
  pinMode(PIN_NEXT, INPUT);
  pinMode(PIN_TURBO, INPUT);
  tft.initR(TFT_TAB);
  tft.setRotation(1);                  // landscape 160x128
  tft.setSPISpeed(40000000);
  tft.fillScreen(ST77XX_BLACK);
  buf = canvas.getBuffer();
  randomSeed(esp_random());
  initTables();
  lastUs = micros();
}

void loop() {
  uint32_t now = micros();
  float dt = fminf((now - lastUs) / 1e6f, 0.05f);
  lastUs = now;
  T += dt; effT += dt;
  bool n = digitalRead(PIN_NEXT) == TOUCH_ON, tb = digitalRead(PIN_TURBO) == TOUCH_ON;
  if (n && !prevN) { eff = (eff + 1) % 5; effT = 0; }
  if (tb && !prevT) { turbo = !turbo; palShift += 64; buildPalette(palShift); }
  prevN = n; prevT = tb;
  if (effT >= EFFECT_SEC) { eff = (eff + 1) % 5; effT = 0; }

  switch (eff) {
    case 0: fxPlasma(); break;
    case 1: fxWarp(dt); break;
    case 2: fxTunnel(); break;
    case 3: fxFireworks(dt); break;
    case 4: fxTorus(); break;
  }
  if (effT > EFFECT_SEC - 0.4f) fadeAll((uint8_t)((EFFECT_SEC - effT) / 0.4f * 255));   // fade out
  if (effT < 0.3f && eff != 3) fadeAll((uint8_t)(effT / 0.3f * 255));                     // fade in
  if (T < 4) titleOverlay(T);
  else nameTag(effT);
  tft.drawRGBBitmap(0, 0, buf, W, H);
}
