/*
  WOW - a 2-minute demoscene show to grab attention. ESP32-C3 + 0.96" SSD1306 OLED + 2x TTP223
  Wiring: OLED SDA -> GPIO8, SCL -> GPIO9   TOUCH1 (NEXT) -> GPIO3   TOUCH2 (PREV) -> GPIO4

   0:00 Loading... glitch... title drops in and SHATTERS into particles
   0:10 Hyperspace starfield          0:20 3D cube -> 4D tesseract
   0:30 Twisting dot tunnel           0:40 Dithered plasma
   0:50 Digital rain -> message       1:00 Bouncing balls with physics + trails
   1:10 Sine-wave scroller            1:20 Fireworks
   1:30 3D dot torus                  1:40 Spirograph
   1:50 Finale: shockwaves + title zoom, "AGAIN?"
  Every cut has a glitch + flash. Touch skips effects.
*/
#include <Wire.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>

#define SDA_PIN   8
#define SCL_PIN   9
#define PIN_NEXT  3
#define PIN_PREV  4
#define TOUCH_ON  HIGH
#define OLED_ADDR 0x3C
#define I2C_HZ    800000UL

#define WH SSD1306_WHITE
#define BK SSD1306_BLACK
const int W = 128, H = 64;
const float SEG = 10;                      // seconds per effect
const char* TITLE = "HEY YOU!";            // change the headline here
const char* SCROLL_TXT = "   NO VIDEO ... NO IMAGES ... EVERY PIXEL ON THIS TINY SCREEN IS PURE MATH ...   ";

Adafruit_SSD1306 oled(W, H, &Wire, -1, I2C_HZ, I2C_HZ);

struct P3 { float x, y, z; };
struct Part { float x, y, vx, vy, life; };

float T = 0;
int seg = 0;
float segT = 0;

// ---------- helpers ----------
float sm(float k) { k = constrain(k, 0.0f, 1.0f); return k * k * (3 - 2 * k); }
float rnd(float a, float b) { return a + (b - a) * (random(0, 10001) / 10000.0f); }
void star4(int x, int y, int s) { oled.drawFastHLine(x - s, y, 2 * s + 1, WH); oled.drawFastVLine(x, y - s, 2 * s + 1, WH); }
void centerText(const char* s, int y, int size) {
  oled.setTextSize(size);
  oled.setCursor((W - (int)strlen(s) * 6 * size) / 2, y);
  oled.print(s);
  oled.setTextSize(1);
}
int8_t SIN[256];
void initSin() { for (int i = 0; i < 256; i++) SIN[i] = (int8_t)lroundf(127 * sinf(i * 2 * PI / 256)); }
uint8_t DIST[H][W];
void initDist() { for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) DIST[y][x] = (uint8_t)((int)(sqrtf((x - 64) * (x - 64) + (y - 32) * (y - 32) * 4) * 4) & 255); }
const uint8_t BAYER[4][4] = {{0, 8, 2, 10}, {12, 4, 14, 6}, {3, 11, 1, 9}, {15, 7, 13, 5}};

Part parts[400];
int nParts = 0;
void addPart(float x, float y, float vx, float vy, float life) {
  if (nParts < 400) parts[nParts++] = {x, y, vx, vy, life};
}
void stepParts(float dt, float grav, float drag) {
  int j = 0;
  for (int i = 0; i < nParts; i++) {
    Part& p = parts[i];
    p.vy += grav * dt; p.vx *= drag; p.vy *= drag;
    p.x += p.vx * dt; p.y += p.vy * dt; p.life -= dt;
    if (p.life > 0 && p.x > -5 && p.x < W + 5 && p.y < H + 5) parts[j++] = p;
  }
  nParts = j;
}
void drawParts(bool twinkle) {
  for (int i = 0; i < nParts; i++) {
    Part& p = parts[i];
    if (twinkle && p.life < 0.4f && random(3) == 0) continue;
    oled.drawPixel(lroundf(p.x), lroundf(p.y), WH);
  }
}

// ---------- 1. intro: loading, glitch, title, shatter ----------
bool shattered = false;
void fxIntro(float u, float dt) {
  if (u < 0.05f) { shattered = false; nParts = 0; }
  if (u < 2.6f) {
    float k = fminf(1, sm(u / 2.4f) + 0.05f * sinf(u * 20));
    centerText("LOADING", 18, 1);
    oled.drawRect(24, 30, 80, 8, WH);
    oled.fillRect(26, 32, lroundf(76 * k), 4, WH);
    char b[8]; snprintf(b, sizeof b, "%d%%", (int)(k * 100)); centerText(b, 42, 1);
  } else if (u < 3.3f) {                                     // glitch noise
    for (int i = 0; i < 14; i++) oled.fillRect(random(0, W), random(0, H), random(4, 60), random(1, 4), WH);
    if (random(2)) centerText("ERR0R", 26, 2);
  } else if (u < 7.2f) {                                     // letters drop in with bounce
    int n = strlen(TITLE), x0 = (W - n * 12) / 2;
    oled.setTextSize(2);
    for (int i = 0; i < n; i++) {
      float t = u - 3.3f - i * 0.12f;
      if (t < 0) continue;
      float y = t < 0.35f ? -16 + (22 + 16) * (t / 0.35f) * (t / 0.35f) : 22 - 6 * fabsf(sinf((t - 0.35f) * 9)) * expf(-(t - 0.35f) * 5);
      oled.setCursor(x0 + i * 12, lroundf(y)); oled.print(TITLE[i]);
    }
    oled.setTextSize(1);
    float w = sm((u - 4.8f) / 0.8f) * 100;
    oled.drawFastHLine(64 - lroundf(w / 2), 42, lroundf(w), WH);
    for (int i = 0; i < 4; i++) { int s = (int)(3 * fmaxf(0, sinf(T * 5 + i * 1.6f))); if (s) star4(16 + i * 32, 10 + (i & 1) * 40, s); }
  } else {
    if (!shattered) {                                        // turn the title's pixels into particles
      shattered = true;
      oled.clearDisplay();
      oled.setTextSize(2); oled.setCursor((W - (int)strlen(TITLE) * 12) / 2, 22); oled.print(TITLE); oled.setTextSize(1);
      for (int y = 20; y < 40; y++)
        for (int x = 0; x < W; x++)
          if (oled.getPixel(x, y)) { float a = atan2f(y - 30, x - 64) + rnd(-0.5f, 0.5f), s = rnd(20, 90); addPart(x, y, cosf(a) * s, sinf(a) * s - 20, rnd(1.2f, 2.6f)); }
      oled.clearDisplay();
    }
    stepParts(dt, 60, 0.985f);
    drawParts(true);
    if (u > 8.4f) centerText("WATCH THIS", 28, 1);
  }
}

// ---------- 2. hyperspace starfield ----------
P3 stars[110];
void fxStars(float u, float dt) {
  static bool init = false;
  if (!init || u < 0.05f) { for (auto& s : stars) s = {rnd(-60, 60), rnd(-40, 40), rnd(1, 60)}; init = true; }
  float spd = 8 + 120 * sm((u - 1) / 6) - 100 * sm((u - 8.5f) / 1.2f);
  for (auto& s : stars) {
    float z0 = s.z;
    s.z -= spd * dt;
    if (s.z < 1) { s = {rnd(-60, 60), rnd(-40, 40), 60}; continue; }
    int x0 = 64 + lroundf(s.x / z0 * 30), y0 = 32 + lroundf(s.y / z0 * 30);
    int x1 = 64 + lroundf(s.x / s.z * 30), y1 = 32 + lroundf(s.y / s.z * 30);
    if (spd > 30) oled.drawLine(x0, y0, x1, y1, WH);
    else { oled.drawPixel(x1, y1, WH); if (s.z < 15) oled.drawPixel(x1 + 1, y1, WH); }
  }
  if (u > 6.8f && u < 7.1f) oled.fillRect(0, 0, W, H, WH);  // jump flash
  if (u < 1.5f) centerText("ENGAGE", 28, 1);
}

// ---------- 3. cube -> tesseract ----------
void fxHyper(float u) {
  float a = T * 0.9f, b = T * 0.6f, c = T * 0.4f;
  if (u < 4.5f) {                                            // 3D cube
    P3 v[8]; int px[8], py[8];
    for (int i = 0; i < 8; i++) v[i] = {(i & 1) ? 1.f : -1.f, (i & 2) ? 1.f : -1.f, (i & 4) ? 1.f : -1.f};
    for (int i = 0; i < 8; i++) {
      float x = v[i].x, y = v[i].y, z = v[i].z, t;
      t = x * cosf(a) - z * sinf(a); z = x * sinf(a) + z * cosf(a); x = t;
      t = y * cosf(b) - z * sinf(b); z = y * sinf(b) + z * cosf(b); y = t;
      float s = 26 / (z + 3.5f) * (1 + 0.15f * sinf(T * 3));
      px[i] = 64 + lroundf(x * s * 1.3f); py[i] = 32 + lroundf(y * s * 1.3f);
    }
    for (int i = 0; i < 8; i++) for (int j = i + 1; j < 8; j++) { int d = i ^ j; if (d == 1 || d == 2 || d == 4) oled.drawLine(px[i], py[i], px[j], py[j], WH); }
    for (int i = 0; i < 8; i++) oled.fillCircle(px[i], py[i], 1, WH);
  } else {                                                   // 4D tesseract
    float vx[16], vy[16];
    for (int i = 0; i < 16; i++) {
      float x = (i & 1) ? 1 : -1, y = (i & 2) ? 1 : -1, z = (i & 4) ? 1 : -1, w = (i & 8) ? 1 : -1, t;
      t = x * cosf(a) - w * sinf(a); w = x * sinf(a) + w * cosf(a); x = t;     // XW rotation
      t = y * cosf(c) - z * sinf(c); z = y * sinf(c) + z * cosf(c); y = t;     // YZ rotation
      t = z * cosf(b) - w * sinf(b * 0.7f); w = z * sinf(b * 0.7f) + w * cosf(b * 0.7f); z = t;
      float k4 = 1.6f / (3.4f - w);
      x *= k4; y *= k4; z *= k4;
      t = x * cosf(b) - z * sinf(b); z = x * sinf(b) + z * cosf(b); x = t;
      float s = 30 / (z + 4);
      vx[i] = 64 + x * s * 2.7f; vy[i] = 32 + y * s * 2.2f;
    }
    for (int i = 0; i < 16; i++) for (int k = 0; k < 4; k++) { int j = i ^ (1 << k); if (j > i) oled.drawLine(lroundf(vx[i]), lroundf(vy[i]), lroundf(vx[j]), lroundf(vy[j]), WH); }
    if (u < 6) centerText("4D", 2, 1);
  }
}

// ---------- 4. tunnel ----------
void fxTunnel(float u) {
  const int RINGS = 14, DOTS = 28;
  for (int r = RINGS - 1; r >= 0; r--) {
    float z = fmodf(r * 1.0f - T * 4.5f, (float)RINGS);
    if (z < 0) z += RINGS;
    z += 0.7f;
    float cx = 64 + 20 * sinf(T * 0.9f + z * 0.22f), cy = 32 + 10 * cosf(T * 0.7f + z * 0.27f);
    float rad = 52 / z, rot = T * 1.2f + z * 0.35f;
    int px = 0, py = 0, fx = 0, fy = 0;
    for (int d = 0; d <= DOTS; d++) {
      float an = rot + d * 2 * PI / DOTS;
      int x = lroundf(cx + cosf(an) * rad * 1.6f), y = lroundf(cy + sinf(an) * rad);
      if (z < 4.5f) { if (d) oled.drawLine(px, py, x, y, WH); }      // near: solid ring
      else if (d < DOTS && (d & 1) == 0) oled.drawPixel(x, y, WH);    // far: dotted
      px = x; py = y;
      if (!d) { fx = x; fy = y; }
    }
    (void)fx; (void)fy;
  }
}

// ---------- 5. plasma (ordered dither) ----------
void fxPlasma(float u) {
  int t = (int)(T * 40);
  int t2 = (int)(T * 23);
  for (int y = 0; y < H; y++) {
    int sy = SIN[(y * 4 + t) & 255];
    for (int x = 0; x < W; x++) {
      int v = SIN[(x * 3 + t2) & 255] + sy + SIN[((x + y) * 2 - t) & 255] + SIN[(DIST[y][x] + t) & 255];
      int lvl = (v + 508) * 16 / 1016;                       // 0..16
      if (lvl > BAYER[y & 3][x & 3]) oled.drawPixel(x, y, WH);
    }
  }
  if (u > 7.5f) { oled.fillRoundRect(30, 24, 68, 16, 4, BK); oled.drawRoundRect(30, 24, 68, 16, 4, WH); centerText("PLASMA", 28, 1); }
}

// ---------- 6. digital rain -> message ----------
float dropY[21]; float dropV[21];
void fxRain(float u) {
  static bool init = false;
  if (!init || u < 0.05f) { for (int i = 0; i < 21; i++) { dropY[i] = rnd(-60, 0); dropV[i] = rnd(18, 45); } init = true; }
  const char* msg = "WAKE  UP";
  int mlen = strlen(msg), mcol = (21 - mlen) / 2;
  float lock = sm((u - 5) / 2.5f);
  for (int c = 0; c < 21; c++) {
    dropY[c] += dropV[c] * 0.025f;
    if (dropY[c] > H + 40) { dropY[c] = rnd(-30, 0); dropV[c] = rnd(18, 45); }
    for (int k = 0; k < 6; k++) {
      int y = lroundf(dropY[c]) - k * 8;
      if (y < -8 || y > H) continue;
      if (c >= mcol && c < mcol + mlen && fabsf(y - 28) < 5 && lock > 0.5f) continue;
      char ch = 33 + ((c * 7 + k * 13 + (int)(T * 12)) % 90);
      if (k == 0) { oled.fillRect(c * 6, y, 6, 8, WH); oled.drawChar(c * 6, y, ch, BK, WH, 1); }
      else if (k < 4 || ((c + k) & 1)) oled.drawChar(c * 6, y, ch, WH, BK, 1);
    }
  }
  if (lock > 0) {
    for (int i = 0; i < mlen; i++) {
      if (msg[i] == ' ') continue;
      bool settled = random(0, 100) < lock * 100;
      char ch = settled ? msg[i] : (char)(33 + random(0, 90));
      int x = (mcol + i) * 6;
      oled.fillRect(x - 1, 27, 7, 10, BK);
      oled.drawChar(x, 28, ch, WH, BK, 1);
    }
  }
}

// ---------- 7. bouncing balls ----------
struct Ball { float x, y, vx, vy, r; float hx[5], hy[5]; };
Ball balls[6];
void fxBalls(float u, float dt) {
  static bool init = false;
  if (!init || u < 0.05f) {
    for (int i = 0; i < 6; i++) { balls[i] = {rnd(10, 118), rnd(5, 30), rnd(-60, 60), rnd(-20, 20), rnd(3, 6)}; for (int k = 0; k < 5; k++) { balls[i].hx[k] = balls[i].x; balls[i].hy[k] = balls[i].y; } }
    init = true;
  }
  for (auto& b : balls) {
    b.vy += 160 * dt; b.x += b.vx * dt; b.y += b.vy * dt;
    if (b.x < b.r) { b.x = b.r; b.vx = fabsf(b.vx); }
    if (b.x > W - 1 - b.r) { b.x = W - 1 - b.r; b.vx = -fabsf(b.vx); }
    if (b.y > H - 1 - b.r) { b.y = H - 1 - b.r; b.vy = -fabsf(b.vy) * 0.92f; if (fabsf(b.vy) < 40) b.vy = -rnd(90, 130); }
  }
  for (int i = 0; i < 6; i++) for (int j = i + 1; j < 6; j++) {   // elastic collisions
    Ball &a = balls[i], &c = balls[j];
    float dx = c.x - a.x, dy = c.y - a.y, d = hypotf(dx, dy), md = a.r + c.r;
    if (d > 0 && d < md) {
      float nx = dx / d, ny = dy / d, p = (a.vx - c.vx) * nx + (a.vy - c.vy) * ny;
      if (p > 0) { a.vx -= p * nx; a.vy -= p * ny; c.vx += p * nx; c.vy += p * ny; }
      float push = (md - d) / 2; a.x -= nx * push; a.y -= ny * push; c.x += nx * push; c.y += ny * push;
    }
  }
  for (auto& b : balls) {
    for (int k = 4; k > 0; k--) { b.hx[k] = b.hx[k - 1]; b.hy[k] = b.hy[k - 1]; }
    b.hx[0] = b.x; b.hy[0] = b.y;
    for (int k = 4; k >= 1; k -= 2) oled.drawCircle(lroundf(b.hx[k]), lroundf(b.hy[k]), max(1, (int)lroundf(b.r) - k / 2), WH);
    oled.fillCircle(lroundf(b.x), lroundf(b.y), lroundf(b.r), WH);
    oled.drawPixel(lroundf(b.x - b.r / 3), lroundf(b.y - b.r / 3), BK);   // shine
  }
}

// ---------- 8. sine scroller over light bars ----------
void fxScroller(float u) {
  for (int i = 0; i < 3; i++) {                              // dithered bars sweeping up and down
    int cy = 32 + lroundf(26 * sinf(T * 1.6f + i * 2.1f));
    for (int y = cy - 4; y <= cy + 4; y++) {
      if (y < 0 || y >= H) continue;
      int lvl = 12 - abs(y - cy) * 3;
      for (int x = 0; x < W; x++) if (lvl > BAYER[y & 3][x & 3]) oled.drawPixel(x, y, WH);
    }
  }
  int len = strlen(SCROLL_TXT);
  float off = u * 55;
  oled.setTextSize(2);
  for (int i = 0; i < len; i++) {
    int x = lroundf(i * 12 - off) + 128;
    if (x < -12 || x > W) continue;
    int y = 24 + lroundf(14 * sinf(x * 0.05f + T * 4));
    oled.fillRect(x - 1, y - 1, 13, 17, BK);
    oled.setCursor(x, y); oled.print(SCROLL_TXT[i]);
  }
  oled.setTextSize(1);
}

// ---------- 9. fireworks ----------
struct Rocket { float x, y, vy, fuse; bool live; };
Rocket rockets[4];
void fxFireworks(float u, float dt) {
  static float nextLaunch = 0;
  if (u < 0.05f) { nParts = 0; nextLaunch = 0.2f; for (auto& r : rockets) r.live = false; }
  if (u > nextLaunch && u < 9) {
    for (auto& r : rockets) if (!r.live) { r = {rnd(20, 108), 64, rnd(-85, -65), rnd(0.6f, 0.9f), true}; break; }
    nextLaunch = u + rnd(0.35f, 0.8f);
  }
  for (auto& r : rockets) {
    if (!r.live) continue;
    r.y += r.vy * dt; r.vy += 30 * dt; r.fuse -= dt;
    oled.drawFastVLine(lroundf(r.x), lroundf(r.y), 3, WH);
    if (random(2)) oled.drawPixel(lroundf(r.x + rnd(-1, 1)), lroundf(r.y + 4), WH);
    if (r.fuse <= 0) {
      r.live = false;
      int n = 50; bool ring = random(2);
      for (int i = 0; i < n; i++) {
        float a = i * 2 * PI / n, s = ring ? 38 : rnd(10, 45);
        addPart(r.x, r.y, cosf(a) * s, sinf(a) * s, rnd(0.9f, 1.6f));
      }
    }
  }
  stepParts(dt, 35, 0.97f);
  drawParts(true);
  for (int x = 0; x < W; x += 2) oled.drawPixel(x, H - 1, WH);
  if (u > 7) centerText("WOW", 22, 3);
}

// ---------- 10. 3D dot torus ----------
void fxTorus(float u) {
  float a = T * 0.8f, b = T * 0.5f;
  float ca = cosf(a), sa = sinf(a), cb = cosf(b), sb = sinf(b);
  for (int i = 0; i < 24; i++) {
    float th = i * 2 * PI / 24, ct = cosf(th), st = sinf(th);
    for (int j = 0; j < 10; j++) {
      float ph = j * 2 * PI / 10 + T * 0.5f, cp = cosf(ph), sp = sinf(ph);
      float x = (2 + cp) * ct, y = (2 + cp) * st, z = sp;
      float y1 = y * ca - z * sa, z1 = y * sa + z * ca;
      float x2 = x * cb - z1 * sb, z2 = x * sb + z1 * cb;
      float s = 40 / (z2 + 6);
      int px = 64 + lroundf(x2 * s * 1.25f), py = 32 + lroundf(y1 * s);
      if (z2 < -0.5f) oled.fillRect(px, py, 2, 2, WH); else oled.drawPixel(px, py, WH);
    }
  }
}

// ---------- 11. spirograph ----------
void fxSpiro(float u) {
  float R = 5, r = 3 + floorf(u / 3.4f), d = 4.5f;
  float draw = fmodf(u, 3.4f) / 3.0f;
  int steps = (int)(fminf(1, draw) * 600);
  float rot = T * 0.4f;
  int px = 0, py = 0;
  for (int i = 0; i <= steps; i++) {
    float t = i * 0.06f;
    float x = (R - r) * cosf(t) + d * cosf((R - r) / r * t), y = (R - r) * sinf(t) - d * sinf((R - r) / r * t);
    float xr = x * cosf(rot) - y * sinf(rot), yr = x * sinf(rot) + y * cosf(rot);
    int sx = 64 + lroundf(xr * 5), sy = 32 + lroundf(yr * 3.2f);
    if (i) oled.drawLine(px, py, sx, sy, WH);
    px = sx; py = sy;
  }
  if (steps < 600) oled.fillCircle(px, py, 2, WH);
}

// ---------- 12. finale ----------
void fxFinale(float u) {
  for (int i = 0; i < 4; i++) {                              // shockwave rings
    float q = fmodf(u * 0.8f + i * 0.25f, 1);
    oled.drawCircle(64, 32, lroundf(q * 80), WH);
  }
  for (int i = 0; i < 10; i++) { int s = (int)(2.5f * fmaxf(0, sinf(T * 6 + i * 1.3f))); if (s) star4((i * 37) % W, (i * 23) % H, s); }
  int size = u < 2 ? 1 : (u < 3.5f ? 2 : 3);
  const char* t = u < 7 ? "WOW!" : "AGAIN?";
  int w = strlen(t) * 6 * size + 8, h = 8 * size + 6;
  oled.fillRoundRect((W - w) / 2, (H - h) / 2, w, h, 4, BK);
  oled.drawRoundRect((W - w) / 2, (H - h) / 2, w, h, 4, WH);
  centerText(t, (H - 8 * size) / 2 + 1, size);
}

// ---------- glitch transitions ----------
bool rowBuf[W];
void glitch(int bands) {
  for (int b = 0; b < bands; b++) {
    int y0 = random(0, H - 6), hgt = random(2, 7), sh = random(-14, 15);
    for (int y = y0; y < y0 + hgt; y++) {
      for (int x = 0; x < W; x++) rowBuf[x] = oled.getPixel(x, y);
      for (int x = 0; x < W; x++) { int sx = x - sh; oled.drawPixel(x, y, (sx >= 0 && sx < W && rowBuf[sx]) ? WH : BK); }
    }
  }
}

// ---------- main ----------
bool prevN, prevP;
uint32_t lastUs;
const int N_SEG = 12;

void setup() {
  pinMode(PIN_NEXT, INPUT);
  pinMode(PIN_PREV, INPUT);
  Wire.begin(SDA_PIN, SCL_PIN);
  if (!oled.begin(SSD1306_SWITCHCAPVCC, OLED_ADDR, true, false)) for (;;) delay(1000);
  oled.setTextColor(WH);
  randomSeed(esp_random());
  initSin();
  initDist();
  lastUs = micros();
}

void loop() {
  uint32_t now = micros();
  float dt = fminf((now - lastUs) / 1e6f, 0.05f);
  lastUs = now;
  T += dt; segT += dt;
  if (segT >= SEG) { segT -= SEG; seg = (seg + 1) % N_SEG; nParts = 0; }
  bool n = digitalRead(PIN_NEXT) == TOUCH_ON, pv = digitalRead(PIN_PREV) == TOUCH_ON;
  if (n && !prevN)  { seg = (seg + 1) % N_SEG; segT = 0; nParts = 0; }
  if (pv && !prevP) { seg = (seg + N_SEG - 1) % N_SEG; segT = 0; nParts = 0; }
  prevN = n; prevP = pv;

  oled.clearDisplay();
  oled.setTextColor(WH);
  float u = segT;
  switch (seg) {
    case 0: fxIntro(u, dt); break;
    case 1: fxStars(u, dt); break;
    case 2: fxHyper(u); break;
    case 3: fxTunnel(u); break;
    case 4: fxPlasma(u); break;
    case 5: fxRain(u); break;
    case 6: fxBalls(u, dt); break;
    case 7: fxScroller(u); break;
    case 8: fxFireworks(u, dt); break;
    case 9: fxTorus(u); break;
    case 10: fxSpiro(u); break;
    case 11: fxFinale(u); break;
  }
  if (u > SEG - 0.3f) glitch(6);                               // glitch out ...
  if (u < 0.2f) glitch(4);                                     // ... and in
  oled.invertDisplay(u < 0.06f);                               // flash on every cut
  oled.display();
}
