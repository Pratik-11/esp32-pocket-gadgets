/*
  TILT BALLS - a box of tiny glossy balls that roll around with the MPU6050.
  1.8" ST7735 TFT (portrait 128x160) + ESP32 DevKit + MPU6050.

  WIRING
    TFT      VCC->3V3  GND->GND  SCK->GPIO18  SDA->GPIO23  CS->GPIO5  A0->GPIO2  RESET->GPIO4  LED->3V3
    MPU6050  VCC->3V3  GND->GND  SCL->GPIO22  SDA->GPIO21   (AD0, INT, XDA, XCL: not connected)
    TOUCH1   SIG->GPIO32  : re-level (the current position becomes "flat")
    TOUCH2   SIG->GPIO33  : more balls / fewer balls (cycles 50 -> 90 -> 150)

  Even a tiny tilt rolls the balls (gravity follows the real tilt). Shake to scatter them.
  Keep it flat and still for 1 s at power-up.
  Libraries: Adafruit ST7735 and ST7789, Adafruit GFX.   Board: ESP32 Dev Module.
*/
#include <SPI.h>
#include <Wire.h>
#include <Adafruit_GFX.h>
#include <Adafruit_ST7735.h>

#define TFT_CS    5
#define TFT_DC    2
#define TFT_RST   4
#define MPU_SDA   21
#define MPU_SCL   22
#define MPU_ADDR  0x68
#define PIN_LEVEL 32
#define PIN_COUNT 33
#define TOUCH_ON  HIGH
#define TFT_TAB   INITR_BLACKTAB
// ---- tuning knobs ----
const float SENSITIVITY = 1400;  // px/s^2 per g of tilt (higher = more sensitive)
#define SIGN_X   1               // flip to 1 if balls roll the wrong way left/right
#define SIGN_Y  -1               // flip to -1 if balls roll the wrong way up/down
#define SWAP_XY  1               // set 1 if left/right tilt moves balls up/down

const int W = 128, H = 160,   // portrait
          MAXB = 150;
Adafruit_ST7735 tft(TFT_CS, TFT_DC, TFT_RST);
struct Canvas : GFXcanvas16 { Canvas() : GFXcanvas16(W, H, false) {} void attach(uint16_t* b) { buffer = b; } };
Canvas cv;
struct Ball { float x, y, vx, vy, r; uint16_t c, hi; };
Ball balls[MAXB];
int nBalls = 90;

// ---------- colour + AA helpers ----------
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
// ---------- MPU6050 (read directly over I2C) ----------
bool mpuOk = false;
float ax0 = 0, ay0 = 0, az0 = 1;            // resting reading (calibrated at boot)
float accX = 0, accY = 0, accZ = 1, gyroMag = 0;
bool mpuRead(float& ax, float& ay, float& az, float& gm) {
  Wire.beginTransmission(MPU_ADDR); Wire.write(0x3B);
  if (Wire.endTransmission(false) != 0) return false;
  if (Wire.requestFrom(MPU_ADDR, 14) != 14) return false;
  int16_t v[7];
  for (int i = 0; i < 7; i++) { v[i] = (Wire.read() << 8) | Wire.read(); }
  ax = v[0] / 16384.0f; ay = v[1] / 16384.0f; az = v[2] / 16384.0f;           // +-2 g range
  gm = sqrtf((float)v[4] * v[4] + (float)v[5] * v[5] + (float)v[6] * v[6]) / 131.0f;   // deg/s
  return true;
}
void mpuBegin() {
  Wire.begin(MPU_SDA, MPU_SCL);
  Wire.setClock(400000);
  Wire.beginTransmission(MPU_ADDR); Wire.write(0x6B); Wire.write(0x00);       // wake up
  mpuOk = Wire.endTransmission() == 0;
  if (!mpuOk) return;
  Wire.beginTransmission(MPU_ADDR); Wire.write(0x1A); Wire.write(0x03); Wire.endTransmission();   // ~44 Hz low-pass (snappy)
  delay(100);
  float sx = 0, sy = 0, sz = 0, g; int n = 0;
  for (int i = 0; i < 50; i++) { float a, b, c; if (mpuRead(a, b, c, g)) { sx += a; sy += b; sz += c; n++; } delay(20); }
  if (n) { ax0 = sx / n; ay0 = sy / n; az0 = sz / n; }
}


uint16_t hsv(float h, float s, float v) {
  float c = v * s, x = c * (1 - fabsf(fmodf(h / 60, 2) - 1)), m = v - c, r, g, b;
  if (h < 60) { r = c; g = x; b = 0; } else if (h < 120) { r = x; g = c; b = 0; } else if (h < 180) { r = 0; g = c; b = x; }
  else if (h < 240) { r = 0; g = x; b = c; } else if (h < 300) { r = x; g = 0; b = c; } else { r = c; g = 0; b = x; }
  return rgb((r + m) * 255, (g + m) * 255, (b + m) * 255);
}
float rnd(float a, float b) { return a + (b - a) * (random(0, 10001) / 10000.0f); }

void spawnBalls(int n) {
  nBalls = n;
  for (int i = 0; i < n; i++) {
    float h = fmodf(i * 360.0f / n * 3, 360);
    balls[i] = Ball{rnd(10, W - 10), rnd(10, H - 10), rnd(-30, 30), rnd(-30, 30), n > 120 ? 2.0f : (n > 70 ? 2.4f : 3.0f), hsv(h, 0.85f, 1), hsv(h, 0.25f, 1)};
  }
}

// ---------- physics ----------
float gX = 0, gY = 0, shakeKick = 0;
void physics(float dt) {
  for (int i = 0; i < nBalls; i++) {
    Ball& b = balls[i];
    b.vx += gX * dt; b.vy += gY * dt;
    b.vx *= 1 - 0.6f * dt; b.vy *= 1 - 0.6f * dt;           // a little rolling friction
    b.x += b.vx * dt; b.y += b.vy * dt;
    const float e = 0.55f;                                     // wall bounce
    if (b.x < b.r) { b.x = b.r; b.vx = fabsf(b.vx) * e; }
    if (b.x > W - b.r) { b.x = W - b.r; b.vx = -fabsf(b.vx) * e; }
    if (b.y < b.r) { b.y = b.r; b.vy = fabsf(b.vy) * e; }
    if (b.y > H - b.r) { b.y = H - b.r; b.vy = -fabsf(b.vy) * e; }
  }
  for (int i = 0; i < nBalls; i++)                             // ball-ball collisions
    for (int j = i + 1; j < nBalls; j++) {                     // ponytail: O(n^2), fine up to ~150 balls; spatial grid if you want 500+
      Ball &a = balls[i], &b = balls[j];
      float dx = b.x - a.x, dy = b.y - a.y, rr = a.r + b.r, d2 = dx * dx + dy * dy;
      if (d2 >= rr * rr || d2 < 1e-4f) continue;
      float d = sqrtf(d2), nx = dx / d, ny = dy / d, over = (rr - d) * 0.5f;
      a.x -= nx * over; a.y -= ny * over; b.x += nx * over; b.y += ny * over;
      float rv = (b.vx - a.vx) * nx + (b.vy - a.vy) * ny;
      if (rv < 0) { float imp = -rv * 0.9f; a.vx -= nx * imp; a.vy -= ny * imp; b.vx += nx * imp; b.vy += ny * imp; }
    }
}

// ---------- drawing ----------
void drawBg() {
  uint16_t* p = cv.getBuffer();
  for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) {
    float dx = (x - W / 2) / 90.0f, dy = (y - H / 2) / 100.0f, v = 1 - (dx * dx + dy * dy);
    *p++ = dith(8 + 14 * v, 10 + 16 * v, 22 + 26 * v, x, y);
  }
  // tilt indicator: a little level bubble in the corner
  float bx = W - 12 - constrain(gX / SENSITIVITY, -1.0f, 1.0f) * 7, by = 12 - constrain(gY / SENSITIVITY, -1.0f, 1.0f) * 7;
  aaLine(W - 12, 12, W - 12, 12, 9, rgb(40, 50, 70), 160); aaLine(W - 12, 12, W - 12, 12, 8, rgb(14, 18, 30));
  aaDisc(bx, by, 2.2f, rgb(120, 255, 160));
}
void drawBall(const Ball& b) {
  float sp = hypotf(b.vx, b.vy);
  if (sp > 60) {                                               // motion streak when fast
    float k = fminf(1, (sp - 60) / 200), tx = b.x - b.vx * 0.03f, ty = b.y - b.vy * 0.03f;
    aaLine(b.x, b.y, tx, ty, b.r * 0.7f, b.c, 70 * k);
  }
  aaDisc(b.x + 0.8f, b.y + 1.2f, b.r, rgb(0, 0, 0), 90);       // soft shadow
  aaDisc(b.x, b.y, b.r, b.c);
  aaDisc(b.x - b.r * 0.3f, b.y - b.r * 0.35f, b.r * 0.45f, b.hi, 200);   // gloss
  addPx(lroundf(b.x - b.r * 0.4f), lroundf(b.y - b.r * 0.45f), rgb(255, 255, 255), 255);
}

// ---------- main ----------
bool prevL, prevC;
uint32_t lastUs;
float levelMsg = 0;

void setup() {
  pinMode(PIN_LEVEL, INPUT); pinMode(PIN_COUNT, INPUT);
  cv.attach((uint16_t*)malloc(W * H * 2));
  tft.initR(TFT_TAB);
  tft.setRotation(0);   // portrait 128x160
  tft.setSPISpeed(27000000);
  cv.fillScreen(rgb(10, 12, 25)); cv.setTextColor(rgb(255, 255, 255)); cv.setCursor(25, 76); cv.print("hold still...");
  tft.drawRGBBitmap(0, 0, cv.getBuffer(), W, H);
  mpuBegin();
  randomSeed(esp_random());
  spawnBalls(nBalls);
  lastUs = micros();
}

void loop() {
  uint32_t now = micros();
  float dt = fminf((now - lastUs) / 1e6f, 0.04f);
  lastUs = now;

  bool l = digitalRead(PIN_LEVEL) == TOUCH_ON, c = digitalRead(PIN_COUNT) == TOUCH_ON;
  if (l && !prevL) { ax0 = accX; ay0 = accY; az0 = accZ; levelMsg = 1.2f; }
  if (c && !prevC) spawnBalls(nBalls == 50 ? 90 : nBalls == 90 ? 150 : 50);
  prevL = l; prevC = c;

  if (mpuOk) {
    float ax, ay, az, gm;
    if (mpuRead(ax, ay, az, gm)) {
      float k = fminf(1, dt * 25);                             // light smoothing only = very responsive
      accX += (ax - accX) * k; accY += (ay - accY) * k; accZ += (az - accZ) * k;
      float tx = accX - ax0, ty = accY - ay0;
      if (SWAP_XY) { float t = tx; tx = ty; ty = t; }
      gX = SIGN_X * tx * SENSITIVITY; gY = SIGN_Y * ty * SENSITIVITY;
      float jerk = fabsf(sqrtf(ax * ax + ay * ay + az * az) - 1);
      if (jerk > 0.5f || gm > 200) for (int i = 0; i < nBalls; i++) { balls[i].vx += rnd(-1, 1) * 120 * jerk; balls[i].vy += rnd(-1, 1) * 120 * jerk; }
    }
  } else { float t = micros() / 1e6f; gX = sinf(t * 0.7f) * 300; gY = cosf(t * 0.5f) * 300; }

  for (int s = 0; s < 3; s++) physics(dt / 3);                 // 3 substeps = stable stacking

  drawBg();
  for (int i = 0; i < nBalls; i++) drawBall(balls[i]);
  if (!mpuOk) { cv.setTextColor(rgb(255, 160, 160)); cv.setCursor(2, 2); cv.print("no sensor"); }
  if (levelMsg > 0) { levelMsg -= dt; cv.setTextColor(rgb(120, 255, 160)); cv.setCursor(43, 76); cv.print("LEVELED"); }
  tft.drawRGBBitmap(0, 0, cv.getBuffer(), W, H);
}
