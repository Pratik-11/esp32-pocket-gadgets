/*
  PIXEL HUB - one sketch for the 1.8" ST7735 TFT + ESP32 DevKit:
  weather station home screen + a menu with Spotify, Spaceship, Breaker, Sleeping and Aquarium.

  WIRING
    TFT      VCC->3V3  GND->GND  SCK->GPIO18  SDA->GPIO23  CS->GPIO5  A0->GPIO2  RESET->GPIO4
             LED->GPIO27   (moved from 3V3 so the backlight can turn off when the device sleeps)
    TOUCH1   SIG->GPIO32      TOUCH2  SIG->GPIO33      (touch VCC->3V3, GND->GND)
    MPU6050  VCC->3V3  GND->GND  SCL->GPIO22  SDA->GPIO21  INT->GPIO34   (AD0, XDA, XCL: not connected)
    POWER    battery -> slide switch -> board (see the connection notes in POWER.md)

  CONTROLS
    Home (weather):  TOUCH2 tap = next tab (TIME -> WEATHER -> AQI)   TOUCH1 tap = open the menu
                     TOUCH2 hold 4 s = WiFi/city setup
    Menu:            TOUCH1 = move down          TOUCH2 = open
    Inside an app:   the app's own controls; HOLD BOTH touches 1.5 s = back to the menu

  AUTO-OFF: no movement and no touch for IDLE_MIN minutes -> the screen fades and the ESP32 deep-sleeps.
            Pick it up / move it (MPU6050 INT) or touch a sensor to wake. Spotify and the Sleeping timer
            stay awake while open.

  The apps live in app_*.cpp, generated from the standalone sketches by build_hub.py.
  Board: ESP32 Dev Module, Partition Scheme: Huge APP (3MB No OTA).
  Libraries: Adafruit ST7735 and ST7789, Adafruit GFX, WiFiManager, ArduinoJson, TJpg_Decoder.
*/
#include <SPI.h>
#include <Wire.h>
#include <WiFi.h>
#include <Adafruit_GFX.h>
#include <Adafruit_ST7735.h>
#include <Fonts/FreeSansBold12pt7b.h>
#include <driver/gpio.h>
#include <time.h>
#include "hub.h"

#define TFT_CS    5
#define TFT_DC    2
#define TFT_RST   4
#define PIN_T1    32
#define PIN_T2    33
#define PIN_BL    27        // TFT LED pin
#define PIN_MPU_INT 34      // MPU6050 INT (wakes the board)
#define MPU_ADDR  0x68
#define TOUCH_ON  HIGH
const float IDLE_MIN   = 3;      // minutes without movement/touch before sleeping
const float MOTION_G   = 0.04f;  // change in g that counts as "being used"
const uint8_t WAKE_THR = 12;     // MPU wake threshold, x2 mg (12 = 24 mg, lower = wakes easier)

const int W = 160, H = 128;
Adafruit_ST7735 gTft(TFT_CS, TFT_DC, TFT_RST);
uint16_t* gFrame = nullptr;
volatile bool hubSpotifyActive = false;
struct Canvas : GFXcanvas16 { Canvas() : GFXcanvas16(W, H, false) {} void attach(uint16_t* b) { buffer = b; } };
Canvas cv;
GFXcanvas1 gBig(320, 40);
GFXcanvas1& big = gBig;

struct App { const char* name; void (*setup)(); void (*loop)(); uint8_t rot; bool stayAwake; bool inited; };
App apps[] = {
  {"Weather",   app_weather::setup,   app_weather::loop,   1, false, false},
  {"Spotify",   app_spotify::setup,   app_spotify::loop,   1, true,  false},
  {"Spaceship", app_spaceship::setup, app_spaceship::loop, 1, false, false},
  {"Breaker",   app_breaker::setup,   app_breaker::loop,   1, false, false},
  {"Sleeping",  app_sleeping::setup,  app_sleeping::loop,  1, true,  false},
  {"Aquarium",  app_aquarium::setup,  app_aquarium::loop,  0, false, false},
  {"Cool Face", app_coolface::setup,  app_coolface::loop,  1, true,  false},
};
const int NAPPS = sizeof(apps) / sizeof(apps[0]);
const uint16_t ACCENT[] = {0xFE60, 0x1EEC, 0x3DFF, 0xF8B2, 0x9C1F, 0x2D7F, 0xFD20};

// ---------- small drawing helpers (menu + splash) ----------
uint16_t rgb(uint8_t r, uint8_t g, uint8_t b) { return ((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3); }
const uint8_t BAYER4[4][4] = {{0, 8, 2, 10}, {12, 4, 14, 6}, {3, 11, 1, 9}, {15, 7, 13, 5}};
inline uint16_t dith(int r, int g, int b, int x, int y) {
  int t = BAYER4[y & 3][x & 3];
  r = constrain(r + (t >> 1), 0, 255); g = constrain(g + (t >> 2), 0, 255); b = constrain(b + (t >> 1), 0, 255);
  return ((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3);
}
inline void blendPx(int x, int y, uint16_t c, uint8_t a) {
  if ((unsigned)x >= (unsigned)W || (unsigned)y >= (unsigned)H || !a) return;
  uint16_t* p = gFrame + y * W + x;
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
void aaText(const char* s, int x, int y, uint16_t c, bool center = false) {   // bold 12pt drawn at half size = smooth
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
void push() { gTft.drawRGBBitmap(0, 0, gFrame, W, H); }

void drawIcon(int i, float x, float y, float T) {
  switch (i) {
    case 0: aaDisc(x - 2, y - 2, 3.4f, rgb(255, 205, 60)); aaDisc(x + 1, y + 2, 2.8f, 0xFFFF); aaDisc(x + 4, y + 1, 3.2f, 0xFFFF); aaDisc(x - 2, y + 3, 2.2f, 0xFFFF); break;
    case 1: aaDisc(x, y, 5.5f, rgb(30, 215, 96));
            for (int k = 0; k < 3; k++) aaLine(x - 3 + k * 0.4f, y - 2 + k * 2, x + 3 - k * 0.6f, y - 2.5f + k * 2.2f, 0.55f, rgb(10, 30, 15)); break;
    case 2: cv.fillTriangle(x + 6, y, x - 4, y - 4, x - 4, y + 4, rgb(120, 220, 255));
            aaDisc(x - 6 + sinf(T * 30) * 0.6f, y, 1.6f, rgb(255, 150, 40)); break;
    case 3: for (int k = 0; k < 3; k++) cv.fillRect(x - 7 + k * 5, y - 5, 4, 3, k == 1 ? rgb(255, 80, 200) : rgb(80, 220, 255));
            aaDisc(x + sinf(T * 3) * 3, y + 2, 1.5f, 0xFFFF); cv.fillRect(x - 4, y + 5, 8, 2, rgb(255, 230, 90)); break;
    case 4: aaDisc(x, y, 4.5f, rgb(255, 235, 170)); aaDisc(x + 2, y - 1.5f, 4, rgb(253, 210, 178));
            cv.setTextColor(rgb(90, 90, 170)); cv.setCursor(x + 3, y - 7 + sinf(T * 2) * 1); cv.print('z'); break;
    case 5: aaLine(x - 3, y, x + 3, y, 2.6f, rgb(255, 130, 40));
            cv.fillTriangle(x - 4, y, x - 8, y - 3 + sinf(T * 8), x - 8, y + 3 + sinf(T * 8), rgb(255, 130, 40));
            aaDisc(x + 3.5f, y - 0.8f, 0.8f, 0); aaLine(x, y - 2.5f, x, y + 2.5f, 0.5f, 0xFFFF); break;
    case 6: aaDisc(x, y + 1, 5, rgb(244, 196, 150)); aaDisc(x, y - 3, 4.5f, rgb(45, 32, 28));             // boy face with shades
            cv.fillTriangle(x - 3, y - 6, x + 1, y - 6, x + 3, y - 10, rgb(45, 32, 28));
            cv.fillRect(x - 5, y, 4, 2, 0); cv.fillRect(x + 1, y, 4, 2, 0); cv.drawFastHLine(x - 1, y, 2, 0);
            aaLine(x - 2, y + 3.5f, x + 2, y + 3.5f + sinf(T * 3) * 0.5f, 0.5f, rgb(90, 40, 40)); break;
  }
}

// ---------- MPU6050 (activity + wake-on-motion) ----------
bool mpuOk = false;
bool mpuWrite(uint8_t reg, uint8_t v) { Wire.beginTransmission(MPU_ADDR); Wire.write(reg); Wire.write(v); return Wire.endTransmission() == 0; }
uint8_t mpuRead8(uint8_t reg) { Wire.beginTransmission(MPU_ADDR); Wire.write(reg); Wire.endTransmission(false); Wire.requestFrom(MPU_ADDR, 1); return Wire.available() ? Wire.read() : 0; }
bool mpuAccel(float& x, float& y, float& z) {
  Wire.beginTransmission(MPU_ADDR); Wire.write(0x3B);
  if (Wire.endTransmission(false) != 0 || Wire.requestFrom(MPU_ADDR, 6) != 6) return false;
  int16_t a = (Wire.read() << 8) | Wire.read(), b = (Wire.read() << 8) | Wire.read(), c = (Wire.read() << 8) | Wire.read();
  x = a / 16384.0f; y = b / 16384.0f; z = c / 16384.0f; return true;
}
void mpuNormal() {                                   // undo the sleep setup: normal, ±2 g, no interrupt
  mpuOk = mpuWrite(0x6B, 0x00);
  if (!mpuOk) return;
  mpuWrite(0x6C, 0x00); mpuWrite(0x38, 0x00); mpuWrite(0x37, 0x00); mpuWrite(0x1C, 0x00); mpuRead8(0x3A);
}
void mpuArmWake() {                                  // low-power accel cycling + motion interrupt on INT
  mpuWrite(0x1C, 0x01);                              // high-pass filter for motion detect
  mpuWrite(0x1F, WAKE_THR); mpuWrite(0x20, 1);
  mpuWrite(0x37, 0x20);                              // INT active high, latched
  mpuWrite(0x38, 0x40);                              // motion interrupt
  mpuWrite(0x6C, 0x47);                              // wake 5 Hz, gyros off
  mpuWrite(0x6B, 0x28);                              // cycle mode, temp sensor off
  delay(50); mpuRead8(0x3A);                         // clear anything pending
}

// ---------- hub state ----------
int cur = 0, sel = 0;
bool inMenu = false, menuLock = false;
float selY = 0, menuT = 0, bothHold = 0, t1Hold = 0;
bool prevT1 = false, prevT2 = false;
uint32_t lastActive = 0, lastMpu = 0;
float lastAx = 0, lastAy = 0, lastAz = 0;

void splash(int i) {                                 // short card when an app opens
  gTft.setRotation(1);
  for (int f = 0; f <= 12; f++) {
    float k = f / 12.0f;
    for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) gFrame[y * W + x] = dith(8 + 10 * k, 10 + 8 * k, 26 + 20 * k, x, y);
    float r = 8 + 16 * (1 - (1 - k) * (1 - k));
    aaDisc(80, 50, r + 3, ACCENT[i], 60); aaDisc(80, 50, r, rgb(20, 22, 45));
    cv.setTextSize(1);
    drawIcon(i, 80, 50, k * 2);
    aaText(apps[i].name, 0, 92, 0xFFFF, true);
    if (i) { cv.setTextColor(rgb(150, 160, 200)); cv.setCursor(10, 112); cv.print("hold both touch = menu"); }
    push();
  }
  delay(450);
}
void enterApp(int i) {
  if (i) splash(i);
  cur = i; inMenu = false;
  gTft.setRotation(apps[i].rot);
  hubSpotifyActive = (i == 1);
  if (!apps[i].inited) { apps[i].inited = true; apps[i].setup(); }
}
void openMenu() {
  inMenu = true; menuLock = true; sel = cur; selY = sel;
  hubSpotifyActive = false;
  gTft.setRotation(1);
}

void drawMenu(float dt) {
  menuT += dt;
  selY += (sel - selY) * fminf(1, dt * 14);
  if (fabsf(sel - selY) > 2) selY = sel;                       // wrapped around: jump
  for (int y = 0; y < H; y++) { float k = y / (float)H; for (int x = 0; x < W; x++) gFrame[y * W + x] = dith(255 - 6 * k, 222 - 26 * k, 190 - 30 * k, x, y); }   // peach gradient
  for (int s = 0; s < 14; s++) {                               // drifting dust
    float x = fmodf(s * 37 + menuT * (3 + s % 3), W), y = 20 + (s * 53) % 104;
    blendPx(x, y, 0xFFFF, 90 + 60 * sinf(menuT * 2 + s));
  }
  aaText("pixel", 6, 9, rgb(110, 50, 35));
  time_t now = time(nullptr);
  if (now > 1700000000) { struct tm tm; localtime_r(&now, &tm); char b[8]; snprintf(b, sizeof b, "%02d:%02d", tm.tm_hour, tm.tm_min); cv.setTextColor(rgb(130, 75, 55)); cv.setCursor(126, 4); cv.print(b); }
  cv.drawFastHLine(6, 17, 148, rgb(225, 160, 125));
  const int top = 20, rowH = 15;
  float hy = top + selY * rowH;
  uint16_t ac = ACCENT[sel];
  cv.fillRoundRect(4, hy, 152, rowH - 1, 7, rgb(255, 246, 238));
  for (int k = 0; k < 3; k++) cv.drawRoundRect(4 - k, hy - k, 152 + 2 * k, rowH - 1 + 2 * k, 7 + k, k ? rgb(240, 190, 160) : ac);
  for (int i = 0; i < NAPPS; i++) {
    float y = top + i * rowH + rowH / 2.0f - 0.5f;
    cv.setTextSize(1);
    drawIcon(i, 17, y, menuT);
    if (i == sel) {
      aaText(apps[i].name, 32, y - 3, rgb(70, 30, 25));
      float a = 0.5f + 0.5f * sinf(menuT * 6);
      aaLine(143 + a * 2, y - 3, 147 + a * 2, y, 0.8f, ac); aaLine(147 + a * 2, y, 143 + a * 2, y + 3, 0.8f, ac);
    } else { cv.setTextColor(rgb(140, 85, 65)); cv.setCursor(32, y - 3); cv.print(apps[i].name); }
  }
  push();
}

// ---------- sleep ----------
bool activityNow(bool t1, bool t2) {
  if (t1 || t2) return true;
  if (!mpuOk) return false;
  float x, y, z;
  if (!mpuAccel(x, y, z)) return false;
  bool moved = fabsf(x - lastAx) + fabsf(y - lastAy) + fabsf(z - lastAz) > MOTION_G;
  lastAx = x; lastAy = y; lastAz = z;
  return moved;
}
void goToSleep() {
  // fade the current picture out; any touch or movement cancels
  int fw = gTft.width(), fh = gTft.height();
  for (int f = 0; f < 24; f++) {
    for (int i = 0; i < fw * fh; i++) { uint16_t c = gFrame[i]; gFrame[i] = ((((c >> 11) * 7) >> 3) << 11) | (((((c >> 5) & 63) * 7) >> 3) << 5) | (((c & 31) * 7) >> 3); }
    gTft.drawRGBBitmap(0, 0, gFrame, fw, fh);
    delay(60);
    if (activityNow(digitalRead(PIN_T1) == TOUCH_ON, digitalRead(PIN_T2) == TOUCH_ON)) { lastActive = millis(); return; }
  }
  Serial.println("[hub] idle -> deep sleep");
  mpuArmWake();
  gTft.sendCommand(ST77XX_DISPOFF); gTft.sendCommand(ST77XX_SLPIN);
  digitalWrite(PIN_BL, LOW);
  gpio_hold_en((gpio_num_t)PIN_BL); gpio_deep_sleep_hold_en();
  WiFi.disconnect(true); WiFi.mode(WIFI_OFF);
  esp_sleep_enable_ext1_wakeup((1ULL << PIN_T1) | (1ULL << PIN_T2) | (1ULL << PIN_MPU_INT), ESP_EXT1_WAKEUP_ANY_HIGH);
  esp_deep_sleep_start();
}

// ---------- main ----------
uint32_t lastUs;

void setup() {
  Serial.begin(115200);
  gpio_hold_dis((gpio_num_t)PIN_BL);
  pinMode(PIN_BL, OUTPUT); digitalWrite(PIN_BL, HIGH);
  pinMode(PIN_T1, INPUT); pinMode(PIN_T2, INPUT); pinMode(PIN_MPU_INT, INPUT);
  Wire.begin(21, 22); Wire.setClock(400000);
  mpuNormal();
  Serial.printf("[hub] boot (wake cause %d), MPU6050 %s\n", (int)esp_sleep_get_wakeup_cause(), mpuOk ? "ok" : "not found - auto-off disabled");
  gFrame = (uint16_t*)malloc(W * H * 2);
  cv.attach(gFrame); cv.setTextWrap(false);
  gTft.initR(INITR_BLACKTAB);
  gTft.setRotation(1);
  gTft.setSPISpeed(27000000);
  for (int f = 0; f <= 16; f++) {                               // "pixel" boot splash
    float k = f / 16.0f;
    for (int i = 0; i < W * H; i++) gFrame[i] = dith(8, 10, 26, i % W, i / W);
    aaDisc(80, 58, 30 * k, rgb(40, 60, 140), 90); aaDisc(80, 58, 22 * k, rgb(60, 90, 200), 90);
    aaText("pixel", 0, 64, rgb(255 * k, 255 * k, 255 * k), true);
    push();
  }
  delay(400);
  lastActive = millis();
  enterApp(0);                                                  // home = weather (connects WiFi)
  lastActive = millis();
  lastUs = micros();
}

void loop() {
  uint32_t now = micros();
  float dt = fminf((now - lastUs) / 1e6f, 0.05f);
  lastUs = now;
  bool t1 = digitalRead(PIN_T1) == TOUCH_ON, t2 = digitalRead(PIN_T2) == TOUCH_ON;

  if (millis() - lastMpu > 100 || t1 || t2) { lastMpu = millis(); if (activityNow(t1, t2)) lastActive = millis(); }
  bool stay = !inMenu && apps[cur].stayAwake;
  if (stay) lastActive = millis();
  if (mpuOk && millis() - lastActive > IDLE_MIN * 60000UL) goToSleep();

  if (inMenu) {
    if (menuLock) { if (!t1 && !t2) menuLock = false; }         // wait until fingers are lifted
    else {
      if (t1 && !prevT1) sel = (sel + 1) % NAPPS;               // TOUCH1: move down
      if (!t2 && prevT2) enterApp(sel);                         // TOUCH2 (on release): open
    }
    prevT1 = t1; prevT2 = t2;
    if (inMenu) drawMenu(dt);
    return;
  }

  bothHold = (t1 && t2) ? bothHold + dt : 0;
  if (bothHold > 1.5f) { bothHold = 0; openMenu(); prevT1 = t1; prevT2 = t2; return; }
  if (cur == 0) {                                               // home: TOUCH1 tap opens the menu
    if (t1) t1Hold += dt;
    if (!t1 && prevT1 && t1Hold < 1 && !t2) { t1Hold = 0; prevT1 = t1; prevT2 = t2; openMenu(); return; }
    if (!t1) t1Hold = 0;
  }
  prevT1 = t1; prevT2 = t2;
  static uint32_t beat = 0;                                     // status line on the serial monitor every 5 s
  if (millis() - beat > 5000) { beat = millis(); Serial.printf("[hub] app=%s spotifyNet=%d heap=%u largest=%u wifi=%d\n", apps[cur].name, (int)hubSpotifyActive, ESP.getFreeHeap(), ESP.getMaxAllocHeap(), (int)WiFi.status()); }
  apps[cur].loop();
}
