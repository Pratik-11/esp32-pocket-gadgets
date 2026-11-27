// Cool animations for ESP32 + 1.8" ST7735 TFT. Same wiring as the spotify_menu sketch.
// Wiring (TFT -> ESP32): SCK 18, SDA 23, CS 5, A0/DC 2, RESET 4, VCC+LED 3V3, GND
// Scenes change every 10 s: plasma -> warp starfield -> spinning 3D cube.
// Touch A on GPIO 32 (optional) skips to the next scene.
// Libraries: Adafruit ST7735 and ST7789, Adafruit GFX

#include <Adafruit_GFX.h>
#include <Adafruit_ST7735.h>

#define TFT_CS   5
#define TFT_DC   2
#define TFT_RST  4
#define TFT_TAB  INITR_BLACKTAB   // wrong colors / junk on an edge? try INITR_GREENTAB or INITR_REDTAB
#define TOUCH_A  32
#define SCENE_MS 10000

Adafruit_ST7735 tft(TFT_CS, TFT_DC, TFT_RST);
GFXcanvas16 cv(160, 128);
uint16_t* px;

int8_t   sinT[256];   // sine table, -127..127
uint16_t pal[256];    // plasma palette

uint16_t rgb(uint8_t r, uint8_t g, uint8_t b) { return ((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3); }

uint16_t wheel(uint8_t p) {
  if (p < 85) return rgb(255 - p * 3, p * 3, 0);
  if (p < 170) { p -= 85; return rgb(0, 255 - p * 3, p * 3); }
  p -= 170; return rgb(p * 3, 0, 255 - p * 3);
}

// ---------- scene 1: plasma ----------
void plasma(uint32_t t) {
  uint8_t f = t / 16;
  for (int y = 0; y < 128; y++) {
    int8_t sy = sinT[(uint8_t)(y * 3 + f * 2)];
    for (int x = 0; x < 160; x++) {
      int v = sinT[(uint8_t)(x * 2 + f)] + sy + sinT[(uint8_t)((x + y) * 2 - f)] + sinT[(uint8_t)(x * y / 64 + f * 3)];
      px[y * 160 + x] = pal[(uint8_t)(v / 2 + f)];
    }
  }
}

// ---------- scene 2: warp starfield ----------
struct Star { float x, y, z; } stars[90];
void resetStar(Star& s);   // explicit prototype: stops Arduino auto-placing one above the struct

void resetStar(Star& s) { s.x = random(-1000, 1000); s.y = random(-1000, 1000); s.z = random(200, 1000); }

void warp(uint32_t t) {
  cv.fillScreen(0);
  for (auto& s : stars) {
    float pz = s.z;
    s.z -= 18;
    if (s.z < 10) { resetStar(s); continue; }
    int x0 = 80 + s.x * 64 / pz, y0 = 64 + s.y * 64 / pz;
    int x1 = 80 + s.x * 64 / s.z, y1 = 64 + s.y * 64 / s.z;
    if (x1 < 0 || x1 >= 160 || y1 < 0 || y1 >= 128) { resetStar(s); continue; }
    uint8_t b = 255 - s.z / 4;
    cv.drawLine(x0, y0, x1, y1, rgb(b, b, 255));
  }
}

// ---------- scene 3: spinning cube + name ----------
const int8_t V[8][3] = {{-1,-1,-1},{1,-1,-1},{1,1,-1},{-1,1,-1},{-1,-1,1},{1,-1,1},{1,1,1},{-1,1,1}};
const uint8_t E[12][2] = {{0,1},{1,2},{2,3},{3,0},{4,5},{5,6},{6,7},{7,4},{0,4},{1,5},{2,6},{3,7}};

void cube(uint32_t t) {
  cv.fillScreen(0);
  float a = t / 900.0, b = t / 1300.0, c = t / 1700.0;
  float pulse = 1 + 0.15 * sin(t / 250.0);
  int P[8][2];
  for (int i = 0; i < 8; i++) {
    float x = V[i][0], y = V[i][1], z = V[i][2], tmp;
    tmp = x * cos(a) - z * sin(a); z = x * sin(a) + z * cos(a); x = tmp;   // Y axis
    tmp = y * cos(b) - z * sin(b); z = y * sin(b) + z * cos(b); y = tmp;   // X axis
    tmp = x * cos(c) - y * sin(c); y = x * sin(c) + y * cos(c); x = tmp;   // Z axis
    float k = 140 * pulse / (z + 4);
    P[i][0] = 80 + x * k;
    P[i][1] = 58 + y * k;
  }
  for (int i = 0; i < 12; i++)
    cv.drawLine(P[E[i][0]][0], P[E[i][0]][1], P[E[i][1]][0], P[E[i][1]][1], wheel(t / 10 + i * 20));
  for (int i = 0; i < 8; i++) cv.fillCircle(P[i][0], P[i][1], 2, ST77XX_WHITE);

  cv.setTextSize(2);
  const char* name = "PIXEL";
  for (int i = 0; i < 5; i++) {
    cv.setTextColor(wheel(t / 6 + i * 40));
    cv.setCursor(50 + i * 12, 108 + sin(t / 150.0 + i) * 3);
    cv.print(name[i]);
  }
}

void (*scenes[])(uint32_t) = { plasma, warp, cube };
const int N = sizeof(scenes) / sizeof(scenes[0]);

void setup() {
  pinMode(TOUCH_A, INPUT_PULLDOWN);   // reads LOW if no touch sensor is connected
  tft.initR(TFT_TAB);
  tft.setSPISpeed(40000000);
  tft.setRotation(1);
  px = cv.getBuffer();
  for (int i = 0; i < 256; i++) {
    sinT[i] = 127 * sin(i * 2 * PI / 256);
    pal[i] = rgb(128 + 127 * sin(i * PI / 32), 128 + 127 * sin(i * PI / 64 + 2), 128 + 127 * sin(i * PI / 128 + 4));
  }
  for (auto& s : stars) resetStar(s);
}

void loop() {
  static int scene = 0;
  static uint32_t sceneStart = 0;
  static bool wasDown = false;
  uint32_t t = millis();

  bool down = digitalRead(TOUCH_A);
  if ((down && !wasDown) || t - sceneStart > SCENE_MS) { scene = (scene + 1) % N; sceneStart = t; }
  wasDown = down;

  scenes[scene](t);
  tft.drawRGBBitmap(0, 0, px, 160, 128);
}
