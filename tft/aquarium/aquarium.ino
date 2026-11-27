/*
  AQUARIUM - living fish tank on a 1.8" ST7735 TFT (portrait 128x160) + ESP32 DevKit,
  with water flow driven by an MPU6050 motion sensor.

  WIRING
    TFT    VCC->3V3  GND->GND  SCK->GPIO18  SDA->GPIO23  CS->GPIO5  A0->GPIO2  RESET->GPIO4  LED->3V3
    MPU6050  VCC->3V3  GND->GND  SCL->GPIO22  SDA->GPIO21   (AD0, INT, XDA, XCL: not connected)
    (touch sensors on GPIO32/33 are not used here)

  TILT  the board -> the current flows that way: plants bend, bubbles + plankton drift,
                     fish get pushed, the water surface tilts + sloshes and the boat rocks with it.
  SHAKE the board -> fish dart away, sand clouds up, a burst of bubbles.
  Lay it still for 1 s at power-up so it can learn its resting position.
  Works without the sensor too (gentle idle current, small "no sensor" mark).

  Libraries: Adafruit ST7735 and ST7789, Adafruit GFX (MPU6050 is read directly, no library).
  Board: ESP32 Dev Module.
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
#define TFT_TAB   INITR_BLACKTAB
#define FLOW_AXIS 1        // which sensor axis is screen left/right in portrait: 0 = X, 1 = Y
#define FLOW_SIGN -1       // flip to 1 if the water/boat tilts the wrong way
const float FLOW_GAIN = 70;       // how strongly tilt turns into current (px/s per g)

const int W = 128, H = 160, SAND_Y = 138, WATER_Y = 40;   // portrait   // WATER_Y = calm water level
Adafruit_ST7735 tft(TFT_CS, TFT_DC, TFT_RST);
struct Canvas : GFXcanvas16 { Canvas() : GFXcanvas16(W, H, false) {} void attach(uint16_t* b) { buffer = b; } };
Canvas cv;

enum Species { CLOWN, BLUETANG, YELLOWTANG, TETRA };
struct Fish { Species sp; float x, y, vx, vy, len, hgt, dir, face, wag, wagSpd, tx, ty, retarget, scare; };
struct Bubble { float x, y, r, ph; bool on; };
struct Speck { float x, y, z; };
struct Grain { float x, y, vx, vy, life; bool on; };

Fish fish[10]; int nFish = 0;
Bubble bubbles[40]; Speck specks[40]; Grain grains[60];
struct Turtle { float x, y, dir, face, ph, vx, vy; } turtle;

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
void triAA(float x0, float y0, float x1, float y1, float x2, float y2, uint16_t c, uint8_t a = 255) {
  if (a >= 250) cv.fillTriangle(lroundf(x0), lroundf(y0), lroundf(x1), lroundf(y1), lroundf(x2), lroundf(y2), c);
  aaLine(x0, y0, x1, y1, 0.5f, c, a); aaLine(x1, y1, x2, y2, 0.5f, c, a); aaLine(x2, y2, x0, y0, 0.5f, c, a);
}
float rnd(float a, float b) { return a + (b - a) * (random(0, 10001) / 10000.0f); }
float sm(float k) { k = constrain(k, 0.0f, 1.0f); return k * k * (3 - 2 * k); }
uint16_t mixc(uint16_t a, uint16_t b, float k) {
  int r1 = a >> 11, g1 = (a >> 5) & 63, b1 = a & 31, r2 = b >> 11, g2 = (b >> 5) & 63, b2 = b & 31;
  return ((int)(r1 + (r2 - r1) * k) << 11) | ((int)(g1 + (g2 - g1) * k) << 5) | (int)(b1 + (b2 - b1) * k);
}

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
  Wire.beginTransmission(MPU_ADDR); Wire.write(0x1A); Wire.write(0x04); Wire.endTransmission();   // ~20 Hz low-pass
  delay(100);
  float sx = 0, sy = 0, sz = 0, g; int n = 0;
  for (int i = 0; i < 50; i++) { float a, b, c; if (mpuRead(a, b, c, g)) { sx += a; sy += b; sz += c; n++; } delay(20); }
  if (n) { ax0 = sx / n; ay0 = sy / n; az0 = sz / n; }
}

// ---------- world state ----------
float T = 0;
float flowX = 0, flowY = 0;                 // current (px/s)
float slosh = 0, sloshV = 0;               // surface tilt angle in radians (spring)
float tiltAng = 0;                         // real board tilt from the sensor
struct Boat { float x, vx; } boat = {64, 0};
float shakeT = 0;

// ---------- palette ----------
uint16_t C_WHITE, C_BLACK;

// ---------- setup of the tank ----------
void addFish(Species sp, float x, float y) {
  Fish& f = fish[nFish++];
  f.sp = sp; f.x = x; f.y = y; f.vx = rnd(-10, 10); f.vy = 0; f.dir = 1; f.face = 1; f.wag = rnd(0, 6); f.scare = 0;
  switch (sp) {
    case CLOWN:      f.len = 15; f.hgt = 8;  f.wagSpd = 9;  break;
    case BLUETANG:   f.len = 18; f.hgt = 10; f.wagSpd = 7;  break;
    case YELLOWTANG: f.len = 15; f.hgt = 11; f.wagSpd = 7;  break;
    case TETRA:      f.len = 8;  f.hgt = 3.4f; f.wagSpd = 14; break;
  }
  f.tx = rnd(12, 116); f.ty = rnd(WATER_Y + 14, SAND_Y - 10); f.retarget = rnd(2, 6);
}
void initTank() {
  addFish(CLOWN, 36, 70); addFish(CLOWN, 48, 76); addFish(BLUETANG, 90, 60); addFish(YELLOWTANG, 70, 100);
  for (int i = 0; i < 5; i++) addFish(TETRA, 84 + i * 5, 116 + (i % 2) * 4);
  turtle = Turtle{-30, 46, 1, 1, 0, 9, 0};
  for (auto& s : specks) s = Speck{rnd(0, W), rnd(WATER_Y + 4, SAND_Y), rnd(0.2f, 1)};
}

// ---------- background: water, light rays, sand with caustics ----------
float surfaceY(float x) { return WATER_Y - tanf(constrain(slosh, -0.28f, 0.28f)) * (x - W / 2) + sinf(x * 0.12f + T * 2.2f) * 1.0f + sinf(x * 0.05f - T * 1.3f) * 0.8f; }
void glowSun() { for (int y = 0; y < 22; y++) for (int x = 88; x < 120; x++) { float d = hypotf(x - 104, y - 12) / 16; if (d < 1) addPx(x, y, rgb(255, 230, 150), 70 * (1 - d) * (1 - d)); } }

// ---------- boat: floats on the surface, so it rolls exactly with the board tilt ----------
void updateBoat(float dt) {
  float slope = (surfaceY(boat.x + 6) - surfaceY(boat.x - 6)) / 12;
  boat.vx += (flowX * 0.6f + slope * 60 - boat.vx) * dt * 1.2f;   // pushed by the current + slides downhill
  boat.x += boat.vx * dt;
  if (boat.x < 16) { boat.x = 16; boat.vx = fabsf(boat.vx) * 0.4f; }
  if (boat.x > W - 16) { boat.x = W - 16; boat.vx = -fabsf(boat.vx) * 0.4f; }
}
void drawBoat() {
  float x = boat.x, y = surfaceY(x) + 1;
  float ang = atanf((surfaceY(x + 7) - surfaceY(x - 7)) / 14);    // sits on the water line
  float c = cosf(ang), sn = sinf(ang);
  auto P = [&](float lx, float ly) { return std::make_pair(x + lx * c - ly * sn, y + lx * sn + ly * c); };
  auto tri = [&](float a, float b, float cc, float d, float e, float f, uint16_t col) { auto p = P(a, b), q = P(cc, d), r = P(e, f); triAA(p.first, p.second, q.first, q.second, r.first, r.second, col); };
  // mast + sail + flag (flag flutters with the current)
  auto m0 = P(0, -3), m1 = P(0, -21);
  aaLine(m0.first, m0.second, m1.first, m1.second, 0.7f, rgb(90, 60, 40));
  tri(1, -20, 1, -5, 10, -5, rgb(250, 250, 245));
  tri(-1, -18, -1, -5, -8, -5, rgb(235, 235, 230));
  float fl = sinf(T * 8) * 1.2f, fd = boat.vx >= 0 ? -1 : 1;
  tri(0, -21, 0, -18, fd * 6, -19.5f + fl, rgb(230, 60, 60));
  // hull
  tri(-13, -4, 13, -4, 9, 3, rgb(180, 50, 45)); tri(-13, -4, 9, 3, -9, 3, rgb(180, 50, 45));
  auto h0 = P(-13, -4), h1 = P(13, -4); aaLine(h0.first, h0.second, h1.first, h1.second, 0.8f, rgb(250, 230, 200));
  auto s0 = P(-10, -1), s1 = P(10, -1); aaLine(s0.first, s0.second, s1.first, s1.second, 0.5f, rgb(240, 240, 240));
  // the part under water looks tinted
  for (int px = (int)x - 16; px <= (int)x + 16; px++) {
    if (px < 0 || px >= W) continue;
    int sy = (int)surfaceY(px) + 1;
    for (int py = sy + 1; py < sy + 7 && py < H; py++) blendPx(px, py, rgb(20, 120, 160), 110);
  }
  // wake splashes when it moves fast
  if (fabsf(boat.vx) > 6) for (int i = 0; i < 4; i++) { float q = fmodf(T * 3 + i * 0.25f, 1); addPx(x - (boat.vx > 0 ? 1 : -1) * (12 + q * 10), surfaceY(x) - 1 - sinf(q * PI) * 3, C_WHITE, 200 * (1 - q)); }
}

void drawWater() {
  uint16_t* p = cv.getBuffer();
  for (int y = 0; y < H; y++)
    for (int x = 0; x < W; x++) {
      float k = constrain((y - WATER_Y + 10) / (float)(SAND_Y - WATER_Y + 10), 0.0f, 1.0f);
      *p++ = dith(10 + 30 * (1 - k), 90 + 70 * (1 - k) - 40 * k, 120 + 60 * (1 - k), x, y);
    }
  // god rays slanting down from the surface, slowly swaying
  for (int r = 0; r < 4; r++) {
    float bx = 20 + r * 38 + sinf(T * 0.25f + r * 1.7f) * 10 + slosh * 6, w = 7 + r % 2 * 4, sl = 0.35f + slosh * 0.15f;
    float a0 = 46 + 16 * sinf(T * 0.6f + r);
    for (int y = (int)surfaceY(bx) + 1; y < SAND_Y; y++) {
      float cx = bx + (y - WATER_Y) * sl, fade = 1 - (y - WATER_Y) / (float)(SAND_Y - WATER_Y);
      for (int x = (int)(cx - w); x <= (int)(cx + w); x++) {
        float q = 1 - fabsf(x - cx) / w;
        if (q > 0) blendPx(x, y, rgb(190, 245, 255), (uint8_t)(a0 * fade * q * q));   // soft beam
      }
    }
  }
  // above-water band + rippling surface line
  for (int x = 0; x < W; x++) {
    int sy = (int)surfaceY(x);
    for (int y = 0; y < sy && y < H; y++) { float k = fminf(1, y / (float)WATER_Y); cv.getBuffer()[y * W + x] = dith(120 + 90 * k, 180 + 50 * k, 250 - 10 * k, x, y); }
  }
  aaDisc(104, 12, 6, rgb(255, 240, 150)); glowSun();
  for (int c = 0; c < 3; c++) {                               // drifting clouds
    float cx = fmodf(c * 55 + T * (2 + c), 170) - 20, cy = 8 + c * 7;
    aaDisc(cx, cy, 3.5f, C_WHITE, 220); aaDisc(cx + 5, cy - 2, 4.5f, C_WHITE, 220); aaDisc(cx + 10, cy, 3.5f, C_WHITE, 220);
  }
  for (int x = 0; x < W; x++) { int sy = (int)surfaceY(x); blendPx(x, sy, C_WHITE, 210); blendPx(x, sy + 1, rgb(200, 245, 255), 120); }
}
void drawSand() {
  for (int y = SAND_Y - 4; y < H; y++)
    for (int x = 0; x < W; x++) {
      float top = SAND_Y + 2 * sinf(x * 0.07f) + 1.5f * sinf(x * 0.19f + 1);
      if (y < top) continue;
      float k = (y - top) / (H - top + 1);
      uint16_t c = dith(200 - 50 * k, 175 - 50 * k, 120 - 40 * k, x, y);
      cv.getBuffer()[y * W + x] = c;
      float ca = sinf(x * 0.31f + T * 1.1f) + sinf(y * 0.55f - T * 1.4f) + sinf((x + y) * 0.21f + T * 0.8f);   // caustics
      if (ca > 1.6f) addPx(x, y, rgb(255, 255, 220), (uint8_t)((ca - 1.6f) * 110));
      if (((x * 7 + y * 13) % 23) == 0) blendPx(x, y, rgb(120, 100, 70), 160);   // pebbles
    }
  // rocks
  struct R { float x, y, r; } rocks[] = {{16, 140, 9}, {28, 144, 6}, {102, 141, 10}, {116, 145, 7}};
  for (auto& r : rocks) { aaDisc(r.x, r.y, r.r, rgb(85, 80, 90)); aaDisc(r.x - r.r * 0.3f, r.y - r.r * 0.35f, r.r * 0.55f, rgb(115, 110, 120), 170); }
  // air stone
  cv.fillRoundRect(54, SAND_Y - 2, 10, 4, 2, rgb(60, 60, 70));
}

// ---------- plants ----------
void drawKelp(float bx, float h, int segs, uint16_t c, float seed) {
  float x = bx, y = SAND_Y + 2, ang = -PI / 2;
  for (int i = 0; i < segs; i++) {
    float sway = sinf(T * 1.2f + seed + i * 0.5f) * 0.12f + flowX * 0.004f * (1 + i * 0.25f);
    ang = -PI / 2 + sway * (i + 1) * 0.6f;
    float nx = x + cosf(ang) * h / segs, ny = y + sinf(ang) * h / segs;
    float w = 2.2f * (1 - i / (float)segs) + 0.7f;
    aaLine(x, y, nx, ny, w, c);
    if (i % 2 == 1) { float la = ang + (i % 4 == 1 ? 1 : -1) * 0.9f; aaLine(nx, ny, nx + cosf(la) * 5, ny + sinf(la) * 5, 1.2f, mixc(c, C_WHITE, 0.15f)); }
    x = nx; y = ny;
  }
}
void drawPlants() {
  drawKelp(8, 80, 11, rgb(40, 140, 70), 0);
  drawKelp(22, 56, 8, rgb(60, 170, 80), 1.3f);
  drawKelp(108, 88, 12, rgb(35, 125, 65), 2.2f);
  drawKelp(121, 58, 8, rgb(70, 165, 75), 3.1f);
  for (int i = 0; i < 20; i++) {                              // seagrass blades along the bottom
    float x = 32 + i * 3.6f, base = SAND_Y + 2 + sinf(x * 0.07f) * 2, h = 6 + (i * 7) % 6;
    float bend = sinf(T * 1.6f + i) * 1.5f + flowX * 0.04f;
    aaLine(x, base, x + bend, base - h, 0.6f, rgb(80, 170 + (i % 3) * 20, 90));
  }
}

// ---------- fish ----------
void fishColor(Species sp, float u, float v, float L, float Hh, uint16_t& c) {   // u: -1 tail .. +1 nose, v: -1 top .. +1 belly
  switch (sp) {
    case CLOWN: {
      c = rgb(255, 120, 30);
      float b1 = fabsf(u - 0.45f), b2 = fabsf(u + 0.1f);
      if (b1 < 0.1f || b2 < 0.09f) c = C_WHITE;
      if ((b1 >= 0.1f && b1 < 0.15f) || (b2 >= 0.09f && b2 < 0.14f)) c = rgb(20, 20, 20);
    } break;
    case BLUETANG:
      c = rgb(30, 90, 230);
      if (v < -0.1f && v > -0.6f && u < 0.4f && u > -0.7f && fabsf(v + 0.35f) < 0.12f + 0.2f * (u + 0.7f) / 1.1f) c = rgb(15, 20, 40);
      if (u < -0.75f) c = rgb(255, 220, 40);
      break;
    case YELLOWTANG: c = rgb(255, 225, 40); break;
    case TETRA:
      c = rgb(200, 210, 220);
      if (fabsf(v + 0.05f) < 0.22f && u > -0.6f) c = rgb(40, 200, 255);
      if (v > 0.2f && u < 0.2f) c = rgb(240, 40, 50);
      break;
  }
  if (v < -0.5f) c = mixc(c, C_WHITE, 0.25f);                 // light from above
  if (v > 0.6f) c = mixc(c, rgb(0, 30, 60), 0.3f);
}
void drawFish(const Fish& f) {
  float L = f.len, Hh = f.hgt;
  float face = f.face;                                        // -1..1, passes through 0 when turning
  float sx = face >= 0 ? fmaxf(0.25f, face) : fminf(-0.25f, face);
  float pitch = constrain(f.vy * 0.02f, -0.4f, 0.4f) * (sx > 0 ? 1 : -1);
  float cp = cosf(pitch), sp = sinf(pitch);
  float wag = sinf(f.wag) * (0.35f + 0.25f * fminf(1, f.scare));
  auto Wd = [&](float lx, float ly) { float x = lx * sx; return std::make_pair(f.x + x * cp - ly * sp, f.y + x * sp + ly * cp); };
  uint16_t fin;
  switch (f.sp) { case CLOWN: fin = rgb(255, 140, 50); break; case BLUETANG: fin = rgb(255, 220, 40); break; case YELLOWTANG: fin = rgb(255, 235, 90); break; default: fin = rgb(190, 200, 210); }
  // tail fin (wags)
  auto t0 = Wd(-L * 0.42f, 0), t1 = Wd(-L * 0.78f, -Hh * 0.55f + wag * Hh), t2 = Wd(-L * 0.78f, Hh * 0.55f + wag * Hh);
  triAA(t0.first, t0.second, t1.first, t1.second, t2.first, t2.second, fin);
  // dorsal + belly fins
  auto d0 = Wd(-L * 0.15f, -Hh * 0.42f), d1 = Wd(L * 0.15f, -Hh * 0.45f), d2 = Wd(-L * 0.05f, -Hh * (0.85f + (f.sp == YELLOWTANG ? 0.3f : 0)));
  triAA(d0.first, d0.second, d1.first, d1.second, d2.first, d2.second, mixc(fin, C_BLACK, 0.15f));
  // body: tapered ellipse, coloured per pixel by species pattern
  float r = fmaxf(L, Hh) * 0.6f;
  for (int y = (int)(f.y - r); y <= (int)(f.y + r); y++)
    for (int x = (int)(f.x - r); x <= (int)(f.x + r); x++) {
      float dx = x - f.x, dy = y - f.y;
      float lx = (dx * cp + dy * sp) / sx, ly = -dx * sp + dy * cp;
      float u = lx / (L * 0.5f);
      if (u < -1 || u > 1) continue;
      float hw = Hh * 0.5f * (1 - 0.45f * fmaxf(0, -u)) * sqrtf(fmaxf(0, 1 - u * u * (u > 0 ? 1 : 0.6f)));
      float cov = hw + 0.5f - fabsf(ly);
      if (cov <= 0) continue;
      uint16_t c; fishColor(f.sp, u, ly / fmaxf(0.5f, hw), L, Hh, c);
      blendPx(x, y, c, (uint8_t)(255 * fminf(1, cov)));
    }
  // eye
  auto e = Wd(L * 0.3f, -Hh * 0.08f);
  aaDisc(e.first, e.second, fmaxf(0.9f, Hh * 0.13f), C_WHITE);
  aaDisc(e.first + 0.2f * sx, e.second, fmaxf(0.6f, Hh * 0.08f), C_BLACK);
}

void updateFish(float dt) {
  Fish* leader = nullptr;
  for (int i = 0; i < nFish; i++) {
    Fish& f = fish[i];
    float maxSp = f.sp == TETRA ? 26 : 18;
    if (f.sp == TETRA) {                                      // tetras school behind the first tetra
      if (!leader) leader = &f;
      else { f.tx = leader->x - leader->dir * (6 + (i % 3) * 5); f.ty = leader->y + ((i % 2) ? 4 : -4); }
    }
    f.retarget -= dt;
    if (f.retarget <= 0 && (f.sp != TETRA || &f == leader)) { f.tx = rnd(12, 116); f.ty = rnd(WATER_Y + 14, SAND_Y - 10); f.retarget = rnd(3, 7); }
    float dx = f.tx - f.x, dy = f.ty - f.y, d = hypotf(dx, dy) + 0.01f;
    float want = (d > 4 ? maxSp : 0) * (1 + f.scare * 1.8f);
    f.vx += (dx / d * want - f.vx) * dt * 1.6f;
    f.vy += (dy / d * want * 0.6f - f.vy) * dt * 1.6f;
    // the current pushes them (bigger fish resist a bit more)
    float push = f.sp == TETRA ? 0.8f : 0.55f;
    f.x += (f.vx + flowX * push) * dt; f.y += (f.vy + flowY * push) * dt;
    if (f.x < 6) { f.x = 6; f.vx = fabsf(f.vx); f.tx = rnd(40, 140); }
    if (f.x > W - 6) { f.x = W - 6; f.vx = -fabsf(f.vx); f.tx = rnd(20, 120); }
    f.y = constrain(f.y, surfaceY(f.x) + 8, (float)SAND_Y - 8);
    if (fabsf(f.vx) > 2) f.dir = f.vx > 0 ? 1 : -1;
    f.face += (f.dir - f.face) * fminf(1, dt * 5);           // smooth turn-around
    float effort = 1 + fabsf(flowX) * 0.03f + f.scare * 2;   // swimming against the flow = faster tail
    f.wag += dt * f.wagSpd * effort * (0.5f + 0.5f * fminf(1, hypotf(f.vx, f.vy) / 15));
    f.scare = fmaxf(0, f.scare - dt * 0.7f);
  }
}

// ---------- turtle ----------
void drawTurtle() {
  Turtle& t = turtle;
  float sx = t.face >= 0 ? fmaxf(0.3f, t.face) : fminf(-0.3f, t.face);
  auto Wd = [&](float lx, float ly) { return std::make_pair(t.x + lx * sx, t.y + ly); };
  uint16_t skin = rgb(120, 160, 90), skinD = rgb(80, 115, 60);
  float fl = sinf(t.ph);
  // flippers (back pair behind the shell)
  auto bf0 = Wd(-7, 3), bf1 = Wd(-13, 6 + fl * 2);
  aaLine(bf0.first, bf0.second, bf1.first, bf1.second, 2, skinD);
  auto ff0 = Wd(5, 2), ff1 = Wd(9 + fl * 3, 10 - fl * 4);
  aaLine(ff0.first, ff0.second, ff1.first, ff1.second, 2.4f, skinD);
  // head
  auto hd = Wd(14, -1 + sinf(t.ph * 0.5f) * 0.6f);
  aaDisc(hd.first, hd.second, 3.4f, skin);
  aaDisc(hd.first + 1.2f * sx, hd.second - 0.8f, 0.9f, C_BLACK);
  // shell: dome with a hexagon pattern
  for (int y = (int)t.y - 8; y <= (int)t.y + 5; y++)
    for (int x = (int)(t.x - 13); x <= (int)(t.x + 13); x++) {
      float lx = (x - t.x) / sx, ly = y - t.y;
      float e = (lx / 11) * (lx / 11) + ((ly + 1) / 7) * ((ly + 1) / 7);
      if (e > 1.05f || ly > 4) continue;
      float k = sqrtf(e);
      uint16_t c = mixc(rgb(150, 110, 50), rgb(90, 65, 30), k);
      float hx = fmodf(fabsf(lx + 20) , 6), hy = fmodf(ly + 20, 5);
      if (hx < 0.7f || hy < 0.6f) c = mixc(c, rgb(60, 40, 20), 0.6f);
      if (ly < -4 && fabsf(lx) < 6) c = mixc(c, C_WHITE, 0.15f);
      blendPx(x, y, c, (uint8_t)(255 * fminf(1, (1.05f - e) * 8)));
    }
  aaLine(t.x - 11 * fabsf(sx), t.y + 4, t.x + 11 * fabsf(sx), t.y + 4, 1, rgb(220, 200, 140));   // belly rim
  // front flipper over the shell
  auto f0 = Wd(3, 3), f1 = Wd(-2 + fl * 4, 11 + fl * 2);
  aaLine(f0.first, f0.second, f1.first, f1.second, 2.2f, skin);
}
void updateTurtle(float dt) {
  Turtle& t = turtle;
  t.ph += dt * (2.2f + fabsf(flowX) * 0.03f);
  t.x += (t.vx * t.dir + flowX * 0.4f) * dt;
  t.y = 92 + sinf(T * 0.3f) * 18 + flowY * 0.2f;
  if (t.x > W + 30) { t.dir = -1; } if (t.x < -30) { t.dir = 1; }
  t.face += (t.dir - t.face) * fminf(1, dt * 2);
}

// ---------- bubbles, plankton, sand ----------
void spawnBubble(float x, float y, float r) { for (auto& b : bubbles) if (!b.on) { b = Bubble{x, y, r, rnd(0, 6), true}; return; } }
void updateParticles(float dt) {
  static float emit = 0;
  emit -= dt;
  if (emit <= 0) { spawnBubble(59 + rnd(-1, 1), SAND_Y - 3, rnd(0.8f, 2.2f)); emit = rnd(0.12f, 0.35f); }
  for (auto& b : bubbles) {
    if (!b.on) continue;
    b.y -= (16 + b.r * 8) * dt;
    b.x += (sinf(T * 4 + b.ph) * 4 + flowX * 0.9f) * dt;
    b.r += dt * 0.15f;
    if (b.y < surfaceY(b.x) + 1) { b.on = false; for (int k = 0; k < 2; k++) for (auto& g : grains) if (!g.on) { g = Grain{b.x, b.y, rnd(-8, 8), rnd(-6, -2), 0.25f, true}; break; } }
  }
  for (auto& s : specks) {
    s.x += (flowX * s.z + sinf(T * 0.5f + s.y) * 1.5f) * dt;
    s.y += (flowY * s.z * 0.5f + sinf(T * 0.7f + s.x * 0.1f) * 1.2f) * dt;
    if (s.x < 0) s.x += W; if (s.x > W) s.x -= W;
    if (s.y < WATER_Y + 4) s.y = SAND_Y - 2; if (s.y > SAND_Y) s.y = WATER_Y + 6;
  }
  for (auto& g : grains) if (g.on) { g.vy += 25 * dt; g.x += (g.vx + flowX * 0.6f) * dt; g.y += g.vy * dt; g.life -= dt; if (g.life <= 0 || g.y > H) g.on = false; }
}
void drawParticles() {
  for (auto& s : specks) addPx(s.x, s.y, rgb(200, 240, 255), 60 + 80 * s.z);
  for (auto& b : bubbles) if (b.on) {
    aaDisc(b.x, b.y, b.r, rgb(150, 220, 245), 70);                       // soft body
    for (int i = 0; i < 24; i++) { float a = i * PI / 12; blendPx(lroundf(b.x + cosf(a) * b.r), lroundf(b.y + sinf(a) * b.r), rgb(225, 250, 255), 150); }
    aaDisc(b.x - b.r * 0.35f, b.y - b.r * 0.4f, fmaxf(0.4f, b.r * 0.25f), C_WHITE, 230);   // shine
  }
  for (auto& g : grains) if (g.on) blendPx(g.x, g.y, g.y > SAND_Y - 6 ? rgb(210, 180, 130) : rgb(230, 250, 255), (uint8_t)(255 * fminf(1, g.life * 2)));
}

// ---------- flow from the motion sensor ----------
float tiltG() { return FLOW_AXIS ? accY - ay0 : accX - ax0; }   // sideways tilt in g
void updateFlow(float dt) {
  float tx = 0, ty = 0, shake = 0;
  if (mpuOk) {
    float ax, ay, az, gm;
    if (mpuRead(ax, ay, az, gm)) {
      accX += (ax - accX) * fminf(1, dt * 8); accY += (ay - accY) * fminf(1, dt * 8); accZ += (az - accZ) * fminf(1, dt * 8);
      tx = FLOW_SIGN * tiltG() * FLOW_GAIN;                   // tilt sideways -> horizontal current
      ty = (FLOW_AXIS ? accX - ax0 : accY - ay0) * FLOW_GAIN * 0.5f;                   // tilt forward/back -> up/down drift
      float jerk = fabsf(sqrtf(ax * ax + ay * ay + az * az) - 1.0f);
      shake = fmaxf(jerk * 2.5f, gm / 250.0f);
    }
  } else { tx = 6 * sinf(T * 0.15f); ty = 2 * sinf(T * 0.11f); }   // gentle idle current
  flowX += (tx - flowX) * fminf(1, dt * 2.5f);
  flowY += (ty - flowY) * fminf(1, dt * 2.5f);
  // the surface sloshes like a spring towards the tilt
  float tAng = mpuOk ? asinf(constrain(FLOW_SIGN * tiltG(), -1.0f, 1.0f)) : flowX / 70;
  tiltAng += (tAng - tiltAng) * fminf(1, dt * 10);
  float target = tiltAng;
  sloshV += ((target - slosh) * 18 - sloshV * 2.2f) * dt;
  slosh += sloshV * dt;
  if (shake > 0.6f && shakeT <= 0) {                          // shake: fish scatter, sand + bubbles burst
    shakeT = 1.2f;
    for (int i = 0; i < nFish; i++) { Fish& f = fish[i]; f.scare = 1; float a = atan2f(f.y - 90, f.x - 64); f.tx = constrain(f.x + cosf(a) * 50, 10.0f, 118.0f); f.ty = constrain(f.y + sinf(a) * 50, WATER_Y + 14.0f, SAND_Y - 10.0f); f.vx += cosf(a) * 40; f.vy += sinf(a) * 30; }
    for (int k = 0; k < 40; k++) for (auto& g : grains) if (!g.on) { g = Grain{rnd(10, 118), SAND_Y + rnd(0, 6), rnd(-20, 20), rnd(-30, -10), rnd(0.8f, 1.6f), true}; break; }
    for (int k = 0; k < 12; k++) spawnBubble(rnd(16, 112), rnd(70, SAND_Y - 4), rnd(1, 2.5f));
    sloshV += rnd(-1.5f, 1.5f); boat.vx += rnd(-25, 25);
  }
  if (shakeT > 0) shakeT -= dt;
}

// ---------- main ----------
uint32_t lastUs;

void setup() {
  Serial.begin(115200);
  cv.attach((uint16_t*)malloc(W * H * 2));
  tft.initR(TFT_TAB);
  tft.setRotation(0);   // portrait 128x160
  tft.setSPISpeed(27000000);
  cv.setTextWrap(false);
  C_WHITE = rgb(255, 255, 255); C_BLACK = rgb(10, 10, 15);
  cv.fillScreen(rgb(10, 60, 100)); cv.setTextColor(C_WHITE); cv.setCursor(4, 70); cv.print("hold still..."); cv.setCursor(4, 82); cv.print("calibrating sensor");
  tft.drawRGBBitmap(0, 0, cv.getBuffer(), W, H);
  mpuBegin();
  Serial.printf("[aquarium] MPU6050 %s  rest=(%.2f, %.2f, %.2f)\n", mpuOk ? "found" : "NOT found", ax0, ay0, az0);
  randomSeed(esp_random());
  initTank();
  lastUs = micros();
}

void loop() {
  uint32_t now = micros();
  float dt = fminf((now - lastUs) / 1e6f, 0.05f);
  lastUs = now;
  T += dt;
  updateFlow(dt);
  updateFish(dt);
  updateTurtle(dt);
  updateBoat(dt);
  updateParticles(dt);

  drawWater();
  drawTurtle();                                               // turtle swims behind the plants
  drawPlants();
  drawSand();
  for (int i = nFish - 1; i >= 0; i--) drawFish(fish[i]);
  drawParticles();
  drawBoat();
  if (!mpuOk) { cv.setTextColor(rgb(255, 200, 200)); cv.setCursor(2, 1); cv.print("no sensor"); }
  else if (fabsf(flowX) > 8) {                                // flow arrow hint
    float s = flowX > 0 ? 1 : -1, a = constrain(fabsf(flowX) / 60, 0.0f, 1.0f);
    aaLine(64 - 8 * s, 4, 64 + 8 * s, 4, 0.7f, C_WHITE, 120 + 100 * a);
    aaLine(64 + 8 * s, 4, 64 + 5 * s, 2, 0.7f, C_WHITE, 120 + 100 * a); aaLine(64 + 8 * s, 4, 64 + 5 * s, 6, 0.7f, C_WHITE, 120 + 100 * a);
  }
  tft.drawRGBBitmap(0, 0, cv.getBuffer(), W, H);
}
