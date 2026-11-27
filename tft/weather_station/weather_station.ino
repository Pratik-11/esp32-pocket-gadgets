/*
  WEATHER STATION - live time + weather on a 1.8" ST7735 TFT (160x128) with an ESP32 DevKit
  + 2x TTP223 touch sensors.

  WIRING (same as COSMIC, see CONNECTIONS.md)
    TFT VCC->3V3  GND->GND  SCK->GPIO18  SDA->GPIO23  CS->GPIO5  A0->GPIO2  RESET->GPIO4  LED->3V3
    TOUCH1 SIG -> GPIO32   TOUCH2 SIG -> GPIO33   (touch VCC->3V3, GND->GND)

  FIRST START: the screen asks you to join the WiFi "Pixel-Weather" with your phone.
  A page opens (or go to 192.168.4.1): pick your WiFi, type its password and your city, Save.
  Everything is remembered. Time = internet NTP, timezone + weather = Open-Meteo (free, no key).

  TOUCH1 tap  : next page (dashboard -> big clock -> 4-day forecast)
  TOUCH2 tap  : refresh weather now
  TOUCH2 hold 4 s : forget WiFi/city and open the setup again

  Libraries: Adafruit ST7735 and ST7789, Adafruit GFX, WiFiManager (tzapu), ArduinoJson
  Board: "ESP32 Dev Module"
*/
#include <SPI.h>
#include <Adafruit_GFX.h>
#include <Adafruit_ST7735.h>
#include <WiFi.h>
#include <WiFiManager.h>
#include <HTTPClient.h>
#include <WiFiClientSecure.h>
#include <ArduinoJson.h>
#include <Preferences.h>
#include <time.h>
#include <sys/time.h>

#define TFT_CS    5
#define TFT_DC    2
#define TFT_RST   4
#define PIN_PAGE  32
#define PIN_REFR  33
#define TOUCH_ON  HIGH
#define TFT_TAB   INITR_BLACKTAB     // colours/edges wrong? try INITR_GREENTAB or INITR_REDTAB
const char* AP_NAME = "Pixel-Weather";
const uint32_t REFRESH_MS = 10UL * 60 * 1000;   // weather every 10 min

const int W = 160, H = 128;
Adafruit_ST7735 tft(TFT_CS, TFT_DC, TFT_RST);
GFXcanvas16 cv(W, H);
Preferences prefs;
enum Kind { K_CLEAR, K_PARTLY, K_CLOUDY, K_FOG, K_RAIN, K_SNOW, K_THUNDER };
struct V2 { float x, y; };
struct RGB8 { int r, g, b; };

// ---------- colours ----------
uint16_t rgb(uint8_t r, uint8_t g, uint8_t b) { return ((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3); }
uint16_t mix565(uint16_t a, uint16_t b, float k) {
  uint8_t r1 = (a >> 11) << 3, g1 = ((a >> 5) & 63) << 2, b1 = (a & 31) << 3;
  uint8_t r2 = (b >> 11) << 3, g2 = ((b >> 5) & 63) << 2, b2 = (b & 31) << 3;
  return rgb(r1 + (r2 - r1) * k, g1 + (g2 - g1) * k, b1 + (b2 - b1) * k);
}
const uint16_t C_WHITE = 0xFFFF, C_BLACK = 0, C_YELLOW = 0xFFE0;
uint16_t C_SUN, C_CLOUD, C_DARKCLOUD, C_RAIN, C_TEXT2;

// ---------- weather data ----------

struct Weather {
  bool valid = false;
  float temp = 0, feels = 0, wind = 0;
  int hum = 0, code = 0;
  bool isDay = true;
  int dcode[4] = {0}; float dmax[4] = {0}, dmin[4] = {0};
  long utcOffset = 0;
  bool aqiValid = false; int aqi = 0; float pm25 = 0, pm10 = 0;
} wx;
char city[40] = "";
char place[40] = "";
float lat = 0, lon = 0;
bool haveLoc = false;
uint32_t lastFetch = 0, nextTry = 0;
bool fetching = false, fetchFailed = false;

// ---------- helpers ----------
float T = 0;
int page = 0;
float subSec = 0;                 // fraction of the current second (same source as tm)
void centerText(const char* s, int y, int size, uint16_t c) {
  cv.setTextSize(size); cv.setTextColor(c);
  cv.setCursor((W - (int)strlen(s) * 6 * size) / 2, y); cv.print(s); cv.setTextSize(1);
}
void shadowText(const char* s, int x, int y, int size, uint16_t c) {
  cv.setTextSize(size);
  cv.setTextColor(C_BLACK); cv.setCursor(x + 1, y + 1); cv.print(s);
  cv.setTextColor(c); cv.setCursor(x, y); cv.print(s);
  cv.setTextSize(1);
}
const char* describe(int c) {
  if (c == 0) return "Clear";
  if (c <= 2) return "Pt. cloudy";
  if (c == 3) return "Overcast";
  if (c == 45 || c == 48) return "Fog";
  if (c >= 51 && c <= 57) return "Drizzle";
  if (c >= 61 && c <= 67) return "Rain";
  if (c >= 71 && c <= 77) return "Snow";
  if (c >= 80 && c <= 82) return "Showers";
  if (c == 85 || c == 86) return "Snow showers";
  if (c >= 95) return "Thunderstorm";
  return "--";
}
Kind kindOf(int c) {
  if (c == 0) return K_CLEAR;
  if (c <= 2) return K_PARTLY;
  if (c == 3) return K_CLOUDY;
  if (c == 45 || c == 48) return K_FOG;
  if ((c >= 71 && c <= 77) || c == 85 || c == 86) return K_SNOW;
  if (c >= 95) return K_THUNDER;
  return K_RAIN;
}
String urlEncode(const char* s) {
  String o; char b[4];
  for (; *s; s++) { if (isalnum((uint8_t)*s)) o += *s; else { snprintf(b, sizeof b, "%%%02X", (uint8_t)*s); o += b; } }
  return o;
}

// ---------- dithering: hides the colour steps of the 16-bit display (no banding) ----------
const uint8_t BAYER4[4][4] = {{0, 8, 2, 10}, {12, 4, 14, 6}, {3, 11, 1, 9}, {15, 7, 13, 5}};
inline uint16_t dith(int r, int g, int b, int x, int y) {
  int t = BAYER4[y & 3][x & 3];
  r = min(255, r + (t >> 1)); g = min(255, g + (t >> 2)); b = min(255, b + (t >> 1));
  return ((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3);
}
RGB8 mix8(RGB8 a, RGB8 b, float k) { return {(int)(a.r + (b.r - a.r) * k), (int)(a.g + (b.g - a.g) * k), (int)(a.b + (b.b - a.b) * k)}; }
uint16_t to565(RGB8 c) { return rgb(c.r, c.g, c.b); }

// ---------- anti-aliased drawing (edge pixels are blended with what is underneath) ----------
inline void blendPx(int x, int y, uint16_t c, uint8_t a) {
  if ((unsigned)x >= (unsigned)W || (unsigned)y >= (unsigned)H || !a) return;
  uint16_t* p = cv.getBuffer() + y * W + x;
  if (a >= 250) { *p = c; return; }
  uint16_t o = *p;
  uint32_t r = ((c >> 11) * a + (o >> 11) * (255 - a)) >> 8;
  uint32_t g = (((c >> 5) & 63) * a + ((o >> 5) & 63) * (255 - a)) >> 8;
  uint32_t bl = ((c & 31) * a + (o & 31) * (255 - a)) >> 8;
  *p = (r << 11) | (g << 5) | bl;
}
// thick line with round ends; coverage from the distance to the segment => smooth edges
void aaLine(float x0, float y0, float x1, float y1, float r, uint16_t c, uint8_t alpha = 255) {
  int minx = floorf(fminf(x0, x1) - r - 1), maxx = ceilf(fmaxf(x0, x1) + r + 1);
  int miny = floorf(fminf(y0, y1) - r - 1), maxy = ceilf(fmaxf(y0, y1) + r + 1);
  float dx = x1 - x0, dy = y1 - y0, L2 = dx * dx + dy * dy;
  for (int y = max(0, miny); y <= min(H - 1, maxy); y++)
    for (int x = max(0, minx); x <= min(W - 1, maxx); x++) {
      float t = L2 > 0 ? constrain(((x - x0) * dx + (y - y0) * dy) / L2, 0.0f, 1.0f) : 0;
      float ex = x - (x0 + t * dx), ey = y - (y0 + t * dy);
      float cov = r + 0.5f - sqrtf(ex * ex + ey * ey);
      if (cov > 0) blendPx(x, y, c, (uint8_t)(alpha * fminf(1, cov)));
    }
}
void aaDisc(float cx, float cy, float r, uint16_t c, uint8_t alpha = 255) { aaLine(cx, cy, cx, cy, r, c, alpha); }
void aaRing(float cx, float cy, float r, float w, uint16_t c) {
  for (int y = max(0, (int)(cy - r - w - 1)); y <= min(H - 1, (int)(cy + r + w + 1)); y++)
    for (int x = max(0, (int)(cx - r - w - 1)); x <= min(W - 1, (int)(cx + r + w + 1)); x++) {
      float d = fabsf(hypotf(x - cx, y - cy) - r);
      float cov = w / 2 + 0.5f - d;
      if (cov > 0) blendPx(x, y, c, (uint8_t)(255 * fminf(1, cov)));
    }
}
// smooth slanted "segment" digits for the big numbers. returns the width drawn
const uint8_t SEG[10] = {0x3F, 0x06, 0x5B, 0x4F, 0x66, 0x6D, 0x7D, 0x07, 0x7F, 0x6F};   // gfedcba
float drawNum(const char* s, float x, float y, float h, uint16_t c, bool shadow = true) {
  float w = h * 0.5f, t = h * 0.075f, g = t * 1.2f, sl = 0.12f, x0 = x;
  for (int pass = shadow ? 0 : 1; pass < 2; pass++) {
    uint16_t col = pass ? c : rgb(0, 0, 0);
    uint8_t al = pass ? 255 : 110;
    float ox = pass ? 0 : 1.2f, oy = pass ? 0 : 1.2f;
    x = x0;
    for (const char* p = s; *p; p++) {
      auto P = [&](float px, float py) -> V2 { return {x + px + (h - py) * sl + ox, y + py + oy}; };
      if (*p == ':') {
        V2 a = P(t, h * 0.3f), b = P(t, h * 0.72f);
        aaDisc(a.x, a.y, t * 1.1f, col, al); aaDisc(b.x, b.y, t * 1.1f, col, al);
        x += t * 4; continue;
      }
      if (*p == ' ') { x += t * 4; continue; }
      uint8_t m = *p == '-' ? 0x40 : (*p >= '0' && *p <= '9' ? SEG[*p - '0'] : 0);
      V2 sg[7][2] = {{P(g, 0), P(w - g, 0)}, {P(w, g), P(w, h / 2 - g)}, {P(w, h / 2 + g), P(w, h - g)},
                     {P(g, h), P(w - g, h)}, {P(0, h / 2 + g), P(0, h - g)}, {P(0, g), P(0, h / 2 - g)}, {P(g, h / 2), P(w - g, h / 2)}};
      for (int i = 0; i < 7; i++) if (m & (1 << i)) aaLine(sg[i][0].x, sg[i][0].y, sg[i][1].x, sg[i][1].y, t, col, al);
      x += w + t * 3.5f;
    }
  }
  return x - x0;
}

// ---------- weather icons (animated, anti-aliased) ----------
void cloud(float x, float y, float s, uint16_t c) {
  aaDisc(x, y, s, c); aaDisc(x + s * 1.1f, y - s * 0.6f, s * 1.25f, c); aaDisc(x + s * 2.3f, y, s, c);
  aaLine(x, y + s * 0.35f, x + s * 2.3f, y + s * 0.35f, s * 0.65f, c);
}
void sun(float x, float y, float r) {
  for (int i = 0; i < 8; i++) {
    float a = i * PI / 4 + T * 0.6f, l = r + 6 + sinf(T * 3 + i) * 1.2f;
    aaLine(x + cosf(a) * (r + 3), y + sinf(a) * (r + 3), x + cosf(a) * l, y + sinf(a) * l, 0.9f, C_SUN);
  }
  aaDisc(x, y, r, C_SUN);
  aaDisc(x - r * 0.3f, y - r * 0.3f, r * 0.35f, rgb(255, 245, 190), 180);
}
void moon(float x, float y, float r, uint16_t bg) {
  aaDisc(x, y, r, rgb(245, 240, 200));
  aaDisc(x + r * 0.5f, y - r * 0.35f, r * 0.95f, bg);
}
void drawIcon(int code, bool day, int x, int y, float sc, uint16_t bg) {   // centred at x,y
  Kind k = kindOf(code);
  float s = fmaxf(3, 7 * sc);
  float drift = sinf(T * 0.8f) * 2 * sc;
  if (k == K_CLEAR) { if (day) sun(x, y, 9 * sc); else moon(x, y, 9 * sc, bg); return; }
  if (k == K_PARTLY) {
    if (day) sun(x + 5 * sc, y - 5 * sc, 7 * sc); else moon(x + 5 * sc, y - 5 * sc, 7 * sc, bg);
    cloud(x - 12 * sc + drift, y + 4 * sc, s, C_CLOUD);
    return;
  }
  uint16_t cc = k == K_THUNDER ? C_DARKCLOUD : C_CLOUD;
  if (k == K_CLOUDY) cloud(x - 4 * sc - drift, y - 6 * sc, s - 1, mix565(C_CLOUD, C_DARKCLOUD, 0.5f));
  cloud(x - 12 * sc + drift, y, s, cc);
  float by = y + s + 2;
  if (k == K_RAIN || k == K_THUNDER)
    for (int i = 0; i < 5; i++) {
      float q = fmodf(T * 1.6f + i * 0.37f, 1);
      int dx = x - 10 * sc + i * 5 * sc, dy = by + q * 12 * sc;
      aaLine(dx, dy, dx - 1.5f, dy + 4 * sc, 0.7f, C_RAIN);
    }
  if (k == K_SNOW)
    for (int i = 0; i < 5; i++) {
      float q = fmodf(T * 0.6f + i * 0.31f, 1);
      int dx = x - 10 * sc + i * 5 * sc + sinf(T * 2 + i) * 2, dy = by + q * 12 * sc;
      aaDisc(dx, dy, 1.3f * sc + 0.4f, C_WHITE);
    }
  if (k == K_THUNDER && fmodf(T, 2.3f) < 0.18f) {
    int lx = x - 2 * sc, ly = by;
    cv.fillTriangle(lx, ly, lx + 6 * sc, ly, lx - 2 * sc, ly + 9 * sc, C_YELLOW);
    cv.fillTriangle(lx - 2 * sc, ly + 6 * sc, lx + 5 * sc, ly + 6 * sc, lx - 4 * sc, ly + 15 * sc, C_YELLOW);
  }
  if (k == K_FOG)
    for (int i = 0; i < 4; i++) {
      int o = sinf(T + i) * 4 * sc;
      cv.drawFastHLine(x - 14 * sc + o, by + i * 4 * sc, 26 * sc, mix565(C_CLOUD, bg, 0.3f));
    }
}

// ---------- sky background ----------
uint16_t skyTop, skyBot;
void sky(int hour, bool day) {
  RGB8 top, bot;
  if (!day) { top = {5, 8, 30}; bot = {25, 30, 70}; }
  else if (hour < 8 || hour >= 17) { top = {60, 70, 160}; bot = {250, 150, 90}; }    // dawn / dusk
  else { top = {30, 110, 210}; bot = {140, 200, 245}; }
  Kind k = kindOf(wx.code);
  if (wx.valid && (k == K_RAIN || k == K_THUNDER || k == K_CLOUDY || k == K_FOG)) { top = mix8(top, {70, 75, 90}, 0.6f); bot = mix8(bot, {120, 125, 140}, 0.6f); }
  skyTop = to565(top); skyBot = to565(bot);
  uint16_t* p = cv.getBuffer();
  for (int y = 0; y < H; y++) {
    RGB8 c = mix8(top, bot, y / (float)(H - 1));
    for (int x = 0; x < W; x++) *p++ = dith(c.r, c.g, c.b, x, y);
  }
  if (!day) for (int i = 0; i < 25; i++) { int x = (i * 53 + 7) % W, y = (i * 37) % 70; if (fmodf(T + i * 0.37f, 3) < 2.6f) cv.drawPixel(x, y, rgb(200, 200, 255)); }
}

// ---------- air quality (US AQI scale) ----------
const char* aqiLabel(int a) {
  if (a <= 50) return "Good"; if (a <= 100) return "Moderate"; if (a <= 150) return "Sensitive";
  if (a <= 200) return "Unhealthy"; if (a <= 300) return "V.Unhlthy"; return "Hazardous";
}
uint16_t aqiColor(int a) {
  if (a <= 50) return rgb(60, 200, 90); if (a <= 100) return rgb(250, 220, 60); if (a <= 150) return rgb(255, 140, 40);
  if (a <= 200) return rgb(230, 50, 50); if (a <= 300) return rgb(150, 60, 170); return rgb(120, 20, 40);
}
void aqiBadge(int x, int y, int w) {
  if (!wx.aqiValid) return;
  uint16_t bg = aqiColor(wx.aqi), fg = wx.aqi <= 150 ? C_BLACK : C_WHITE;
  bool pulse = wx.aqi > 150 && fmodf(T, 1.2f) < 0.15f;        // warn when unhealthy
  cv.fillRoundRect(x, y, w, 22, 4, pulse ? C_WHITE : bg);
  if (pulse) fg = C_BLACK;
  char b[16]; snprintf(b, sizeof b, "AQI %d", wx.aqi);
  cv.setTextColor(fg); cv.setCursor(x + (w - (int)strlen(b) * 6) / 2, y + 3); cv.print(b);
  const char* l = aqiLabel(wx.aqi);
  cv.setCursor(x + (w - (int)strlen(l) * 6) / 2, y + 12); cv.print(l);
}

// ---------- pages ----------
static const char* DOW[] = {"Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"};
static const char* MON[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};

void statusDot() {
  if (fetching) cv.fillCircle(154, 4, 2, C_YELLOW);
  else if (fetchFailed) { cv.setTextColor(rgb(255, 80, 80)); cv.setCursor(152, 0); cv.print("!"); }
  if (WiFi.status() != WL_CONNECTED) { cv.setTextColor(rgb(255, 80, 80)); cv.setCursor(130, 0); cv.print("WiFi"); }
}

void pageDashboard(struct tm& tm, bool timeOk) {
  char b[32];
  // time + date
  if (timeOk) {
    snprintf(b, sizeof b, "%02d%c%02d", tm.tm_hour, subSec < 0.5f ? ':' : ' ', tm.tm_min);
    float tw = drawNum(b, 6, 5, 22, C_WHITE);
    snprintf(b, sizeof b, "%02d", tm.tm_sec);
    drawNum(b, 10 + tw, 17, 10, C_TEXT2);
    snprintf(b, sizeof b, "%s %d %s", DOW[tm.tm_wday], tm.tm_mday, MON[tm.tm_mon]);
    shadowText(b, 6, 30, 1, C_WHITE);
  } else drawNum("--:--", 6, 5, 22, C_WHITE);
  // seconds progress bar
  if (timeOk) {                                        // smooth seconds bar
    float k = (tm.tm_sec + subSec) / 60.0f;
    aaLine(6, 41, 92, 41, 1.0f, mix565(skyTop, C_BLACK, 0.45f));
    aaLine(6, 41, 6 + 86 * k, 41, 1.0f, C_SUN);
    aaDisc(6 + 86 * k, 41, 2.0f, C_SUN);
  }

  if (!wx.valid) { centerText("Getting weather...", 64, 1, C_WHITE); return; }
  drawIcon(wx.code, wx.isDay, 128, 24, 1.15f, skyTop);
  // temperature
  snprintf(b, sizeof b, "%d", (int)lroundf(wx.temp));
  float tx = 8 + drawNum(b, 8, 50, 26, C_WHITE);
  aaRing(tx + 3, 53, 2.6f, 1.6f, C_WHITE);                               // degree sign
  shadowText("C", (int)tx + 8, 50, 2, C_WHITE);
  // details
  shadowText(describe(wx.code), 84, 50, 1, C_WHITE);
  snprintf(b, sizeof b, "Feels %d%cC", (int)lroundf(wx.feels), 247); shadowText(b, 84, 60, 1, C_TEXT2);
  snprintf(b, sizeof b, "Hum %d%%", wx.hum); shadowText(b, 84, 70, 1, C_TEXT2);
  snprintf(b, sizeof b, "Wind %dkm/h", (int)lroundf(wx.wind)); shadowText(b, 84, 80, 1, C_TEXT2);
  shadowText(place, 6, 84, 1, C_YELLOW);
  // 3-day strip
  cv.fillRoundRect(2, 94, 156, 33, 4, mix565(skyBot, C_BLACK, 0.45f));
  time_t now = time(nullptr);
  for (int d = 1; d <= 3; d++) {
    int x = 2 + (d - 1) * 52;
    struct tm t2; time_t td = now + (long)d * 86400 + wx.utcOffset; gmtime_r(&td, &t2);
    cv.setTextColor(C_WHITE); cv.setCursor(x + 4, 97); cv.print(DOW[t2.tm_wday]);
    drawIcon(wx.dcode[d], true, x + 38, 104, 0.55f, mix565(skyBot, C_BLACK, 0.45f));
    snprintf(b, sizeof b, "%d/%d", (int)lroundf(wx.dmax[d]), (int)lroundf(wx.dmin[d]));
    cv.setTextColor(C_TEXT2); cv.setCursor(x + 4, 115); cv.print(b);
  }
}

void pageClock(struct tm& tm, bool timeOk) {
  const float cx = 49, cy = 64, r = 44;
  // face: soft radial gradient + bright rim
  uint16_t edge = mix565(skyTop, C_BLACK, 0.65f), mid = mix565(skyTop, C_BLACK, 0.35f);
  RGB8 m8 = {(mid >> 11) << 3, ((mid >> 5) & 63) << 2, (mid & 31) << 3}, e8 = {(edge >> 11) << 3, ((edge >> 5) & 63) << 2, (edge & 31) << 3};
  for (int y = (int)(cy - r - 1); y <= (int)(cy + r + 1); y++)
    for (int x = (int)(cx - r - 1); x <= (int)(cx + r + 1); x++) {
      float d = hypotf(x - cx, y - cy);
      if (d > r + 0.5f || (unsigned)x >= (unsigned)W || (unsigned)y >= (unsigned)H) continue;
      RGB8 c = mix8(m8, e8, fminf(1, d / r));
      uint16_t col = dith(c.r, c.g, c.b, x, y);
      if (d > r - 0.5f) blendPx(x, y, col, (uint8_t)(255 * (r + 0.5f - d))); else cv.getBuffer()[y * W + x] = col;
    }
  aaRing(cx, cy, r + 0.5f, 2.0f, mix565(C_WHITE, skyTop, 0.15f));
  for (int m = 0; m < 60; m++) {                                         // minute dots + hour ticks
    float a = m * PI / 30, s = sinf(a), c = -cosf(a);
    if (m % 5) aaDisc(cx + s * (r - 4), cy + c * (r - 4), 0.6f, mix565(C_WHITE, edge, 0.35f));
    else aaLine(cx + s * (r - (m % 15 ? 8 : 10)), cy + c * (r - (m % 15 ? 8 : 10)), cx + s * (r - 4), cy + c * (r - 4), m % 15 ? 0.9f : 1.4f, C_WHITE);
  }
  cv.setTextColor(mix565(C_WHITE, edge, 0.25f));
  cv.setCursor(cx - 5, cy - r + 13); cv.print("12");
  cv.setCursor(cx + r - 18, cy - 3); cv.print("3");
  cv.setCursor(cx - 2, cy + r - 20); cv.print("6");
  cv.setCursor(cx - r + 13, cy - 3); cv.print("9");
  if (timeOk) {
    float sec = tm.tm_sec + subSec;                                      // same clock source => no back-jump
    float mn = tm.tm_min + sec / 60, hr = (tm.tm_hour % 12) + mn / 60;
    float ah = hr * PI / 6, am = mn * PI / 30, as = sec * PI / 30;
    auto hand = [&](float a, float len, float tail, float w, uint16_t c) {
      float s = sinf(a), co = -cosf(a);
      aaLine(cx - s * tail + 1.5f, cy - co * tail + 1.5f, cx + s * len + 1.5f, cy + co * len + 1.5f, w, C_BLACK, 90);   // shadow
      aaLine(cx - s * tail, cy - co * tail, cx + s * len, cy + co * len, w, c);
    };
    hand(ah, 22, 4, 2.2f, C_WHITE);
    hand(am, 34, 5, 1.5f, C_WHITE);
    uint16_t red = rgb(255, 75, 60);
    hand(as, 38, 10, 0.6f, red);
    aaDisc(cx - sinf(as) * 8, cy + cosf(as) * 8, 2.0f, red);            // counterweight
    aaDisc(cx, cy, 3.0f, red);
    aaDisc(cx, cy, 1.2f, C_WHITE);
    char b[16];
    snprintf(b, sizeof b, "%02d:%02d", tm.tm_hour, tm.tm_min); drawNum(b, 99, 30, 14, C_WHITE);
    snprintf(b, sizeof b, "%s %d", DOW[tm.tm_wday], tm.tm_mday); shadowText(b, 102, 48, 1, C_TEXT2);
  }
  aqiBadge(98, 4, 60);
  if (wx.aqiValid) { char b[16]; snprintf(b, sizeof b, "PM2.5 %d", (int)lroundf(wx.pm25)); shadowText(b, 100, 58, 1, C_TEXT2); }
  if (wx.valid) {
    drawIcon(wx.code, wx.isDay, 112, 86, 0.65f, skyBot);
    char b[12]; snprintf(b, sizeof b, "%d%cC", (int)lroundf(wx.temp), 247); shadowText(b, 124, 82, 1, C_WHITE);
    shadowText(describe(wx.code), 98, 108, 1, C_TEXT2);
  }
}

void pageForecast() {
  centerText("4-DAY FORECAST", 2, 1, C_WHITE);
  if (!wx.valid) return;
  time_t now = time(nullptr);
  for (int d = 0; d < 4; d++) {
    int y = 14 + d * 28;
    cv.fillRoundRect(3, y, 154, 26, 4, mix565(skyTop, C_BLACK, 0.35f));
    struct tm t2; time_t td = now + (long)d * 86400 + wx.utcOffset; gmtime_r(&td, &t2);
    cv.setTextColor(C_WHITE); cv.setCursor(8, y + 4); cv.print(d == 0 ? "Today" : DOW[t2.tm_wday]);
    cv.setTextColor(C_TEXT2); cv.setCursor(8, y + 15); cv.print(describe(wx.dcode[d]));
    drawIcon(wx.dcode[d], true, 104, y + 12, 0.6f, mix565(skyTop, C_BLACK, 0.35f));
    char b[12]; snprintf(b, sizeof b, "%d", (int)lroundf(wx.dmax[d])); shadowText(b, 124, y + 4, 1, rgb(255, 170, 90));
    snprintf(b, sizeof b, "%d", (int)lroundf(wx.dmin[d])); shadowText(b, 124, y + 15, 1, rgb(140, 200, 255));
    // temperature bar
    int lo = constrain((int)wx.dmin[d] + 10, 0, 50), hi = constrain((int)wx.dmax[d] + 10, 0, 50);
    cv.drawFastHLine(140, y + 13, 14, mix565(skyTop, C_BLACK, 0.6f));
    cv.drawFastHLine(140 + lo * 14 / 50, y + 13, max(1, (hi - lo) * 14 / 50), rgb(255, 200, 80));
  }
}

// ---------- network ----------
bool httpGetJson(const String& url, JsonDocument& doc) {
  WiFiClientSecure client; client.setInsecure();
  HTTPClient http; http.setTimeout(8000);
  if (!http.begin(client, url)) return false;
  int code = http.GET();
  bool ok = false;
  if (code == 200) {
    DeserializationError e = deserializeJson(doc, http.getString());
    ok = !e;
    if (e) Serial.printf("[http] json error %s\n", e.c_str());
  }
  Serial.printf("[http] %d  %s  heap=%u\n", code, url.substring(8, 60).c_str(), ESP.getFreeHeap());
  http.end();
  return ok;
}
bool geocodeName(const String& name) {
  JsonDocument doc;
  if (!httpGetJson(String("https://geocoding-api.open-meteo.com/v1/search?count=1&name=") + urlEncode(name.c_str()), doc)) return false;
  JsonObject r = doc["results"][0];
  if (r.isNull()) return false;
  lat = r["latitude"]; lon = r["longitude"];
  strlcpy(place, r["name"] | city, sizeof place);
  return true;
}
// full name first; if the search finds nothing (it can miss multi-word names), try each word, last word first
bool geocode() {
  String full = city;
  bool ok = geocodeName(full);
  for (int end = full.length(); !ok && end > 0;) {
    int start = full.lastIndexOf(' ', end - 1);
    String word = full.substring(start + 1, end);
    if (word.length() >= 3 && word != full) ok = geocodeName(word);
    end = start;
  }
  if (ok) { strlcpy(place, city, sizeof place); haveLoc = true; }
  Serial.printf("[weather] location %s  %.3f,%.3f\n", ok ? "found" : "NOT FOUND", lat, lon);
  return ok;
}
bool fetchWeather() {
  fetching = true;
  if (!haveLoc && !geocode()) { fetching = false; return false; }
  char url[360];
  snprintf(url, sizeof url, "https://api.open-meteo.com/v1/forecast?latitude=%.4f&longitude=%.4f"
           "&current=temperature_2m,relative_humidity_2m,apparent_temperature,weather_code,wind_speed_10m,is_day"
           "&daily=weather_code,temperature_2m_max,temperature_2m_min&timezone=auto&forecast_days=4", lat, lon);
  JsonDocument doc;
  bool ok = httpGetJson(url, doc);
  if (ok) {
    JsonObject c = doc["current"];
    wx.temp = c["temperature_2m"]; wx.feels = c["apparent_temperature"]; wx.hum = c["relative_humidity_2m"];
    wx.wind = c["wind_speed_10m"]; wx.code = c["weather_code"]; wx.isDay = (int)c["is_day"] == 1;
    for (int d = 0; d < 4; d++) {
      wx.dcode[d] = doc["daily"]["weather_code"][d]; wx.dmax[d] = doc["daily"]["temperature_2m_max"][d]; wx.dmin[d] = doc["daily"]["temperature_2m_min"][d];
    }
    long off = doc["utc_offset_seconds"];
    if (!wx.valid || off != wx.utcOffset) configTime(off, 0, "pool.ntp.org", "time.google.com");
    wx.utcOffset = off;
    wx.valid = true;
    char aurl[200];
    snprintf(aurl, sizeof aurl, "https://air-quality-api.open-meteo.com/v1/air-quality?latitude=%.4f&longitude=%.4f&current=us_aqi,pm2_5,pm10", lat, lon);
    JsonDocument adoc;
    if (httpGetJson(aurl, adoc) && !adoc["current"]["us_aqi"].isNull()) {
      wx.aqi = adoc["current"]["us_aqi"]; wx.pm25 = adoc["current"]["pm2_5"]; wx.pm10 = adoc["current"]["pm10"];
      wx.aqiValid = true;
    }
  }
  fetching = false;
  return ok;
}

// ---------- setup screens ----------
void showMessage(const char* l1, const char* l2, const char* l3, const char* l4) {
  cv.fillScreen(rgb(10, 20, 50));
  centerText(l1, 14, 2, C_YELLOW);
  centerText(l2, 50, 1, C_WHITE);
  centerText(l3, 66, 1, C_WHITE);
  centerText(l4, 90, 1, C_TEXT2);
  tft.drawRGBBitmap(0, 0, cv.getBuffer(), W, H);
}
void onPortal(WiFiManager*) {
  String ip = WiFi.softAPIP().toString();
  Serial.printf("[weather] setup WiFi '%s' is up, portal at http://%s\n", AP_NAME, ip.c_str());
  cv.fillScreen(rgb(10, 20, 50));
  centerText("SETUP", 4, 2, C_YELLOW);
  cv.setTextColor(C_WHITE);
  cv.setCursor(4, 26); cv.print("1 Phone: mobile data OFF");
  cv.setCursor(4, 40); cv.print("2 Join WiFi:");
  cv.setTextColor(C_YELLOW); cv.setCursor(82, 40); cv.print(AP_NAME);
  cv.setTextColor(C_WHITE);
  cv.setCursor(4, 54); cv.print("3 Choose 'stay connected'");
  cv.setCursor(4, 68); cv.print("4 Open in browser:");
  cv.setTextColor(C_YELLOW); centerText((String("http://") + ip).c_str(), 82, 1, C_YELLOW);
  cv.setTextColor(C_TEXT2);
  cv.setCursor(4, 100); cv.print("Configure WiFi -> pick yours,");
  cv.setCursor(4, 112); cv.print("password + city -> Save");
  tft.drawRGBBitmap(0, 0, cv.getBuffer(), W, H);
}

void startWifi(bool forcePortal) {
  WiFiManager wm;
  wm.setDebugOutput(true);
  WiFiManagerParameter pCity("city", "Your city (for weather)", city, 39);
  wm.addParameter(&pCity);
  wm.setAPCallback(onPortal);
  wm.setConnectTimeout(8);              // give up on a bad saved WiFi quickly
  wm.setConfigPortalTimeout(0);          // stay in setup until it is done
  showMessage("WEATHER", "Connecting to WiFi...", "(setup opens in ~8 s", " if it can't connect)");
  bool ok = forcePortal ? wm.startConfigPortal(AP_NAME) : wm.autoConnect(AP_NAME);
  String typed = pCity.getValue(); typed.trim();
  if (typed.length() && strcmp(typed.c_str(), city) != 0) {
    strlcpy(city, typed.c_str(), sizeof city);
    prefs.putString("city", city);
    haveLoc = false;
  }
  Serial.printf("[weather] wifi %s, city '%s'\n", ok ? "connected" : "FAILED", city);
  if (!ok) { showMessage("NO WIFI", "Setup timed out.", "Restarting...", ""); delay(3000); ESP.restart(); }
  if (!strlen(city)) { showMessage("NO CITY", "Hold TOUCH2 for 4 s", "to enter your city", ""); delay(3000); }
}

// ---------- main ----------
bool prevP, prevR;
float holdR = 0;
float toastT = 0; const char* toast = "";
uint32_t lastUs;

void setup() {
  Serial.begin(115200);
  delay(200);
  Serial.println("\n[weather] boot");
  pinMode(PIN_PAGE, INPUT);
  pinMode(PIN_REFR, INPUT);
  tft.initR(TFT_TAB);
  tft.setRotation(1);
  tft.setSPISpeed(27000000);            // 40 MHz can corrupt colours over long jumper wires
  cv.setTextWrap(false);
  C_SUN = rgb(255, 210, 60); C_CLOUD = rgb(235, 240, 248); C_DARKCLOUD = rgb(90, 95, 110); C_RAIN = rgb(110, 170, 255); C_TEXT2 = rgb(215, 230, 255);
  prefs.begin("weather", false);
  prefs.getString("city", city, sizeof city);
  { String c = city; c.trim(); strlcpy(city, c.c_str(), sizeof city); }
  startWifi(false);
  nextTry = 0;
  lastUs = micros();
}

void loop() {
  uint32_t now = micros();
  float dt = fminf((now - lastUs) / 1e6f, 0.1f);
  lastUs = now;
  T += dt;

  bool p = digitalRead(PIN_PAGE) == TOUCH_ON, r = digitalRead(PIN_REFR) == TOUCH_ON;
  if (p && !prevP) { page = (page + 1) % 3; Serial.println("[touch] GPIO32 -> next page"); }
  if (r && !prevR) Serial.println("[touch] GPIO33 pressed");
  if (r) holdR += dt;
  else {
    if (prevR && holdR < 1) {                       // short tap: refresh with visible feedback
      toast = "Refreshing..."; toastT = 1.5f;
      cv.fillRoundRect(30, 54, 100, 20, 5, C_BLACK); cv.drawRoundRect(30, 54, 100, 20, 5, C_YELLOW);
      centerText(toast, 60, 1, C_YELLOW);
      tft.drawRGBBitmap(0, 0, cv.getBuffer(), W, H);
      nextTry = 0;
    }
    holdR = 0;
  }
  prevP = p; prevR = r;
  if (holdR > 4) {                                  // forget settings, open setup
    holdR = 0;
    WiFiManager wm; wm.resetSettings();
    prefs.putString("city", ""); city[0] = 0; haveLoc = false; wx.valid = false;
    startWifi(true);
    nextTry = 0;
  }

  if (WiFi.status() == WL_CONNECTED && strlen(city) && millis() >= nextTry) {
    bool ok = fetchWeather();
    Serial.printf("[weather] fetch %s  temp=%.1f code=%d\n", ok ? "ok" : "FAILED", wx.temp, wx.code);
    fetchFailed = !ok;
    lastFetch = millis();
    nextTry = millis() + (ok ? REFRESH_MS : 20000);   // quick retry if the server hiccups
  }

  struct tm tm;
  struct timeval tv; gettimeofday(&tv, nullptr);
  bool timeOk = tv.tv_sec > 1700000000;                 // NTP has synced
  localtime_r(&tv.tv_sec, &tm);
  subSec = tv.tv_usec / 1e6f;
  sky(timeOk ? tm.tm_hour : 12, wx.valid ? wx.isDay : true);
  switch (page) {
    case 0: pageDashboard(tm, timeOk); break;
    case 1: pageClock(tm, timeOk); break;
    case 2: pageForecast(); break;
  }
  statusDot();
  if (toastT > 0) {
    toastT -= dt;
    const char* msg = fetchFailed ? "Update failed" : "Updated!";
    cv.fillRoundRect(30, 54, 100, 20, 5, C_BLACK); cv.drawRoundRect(30, 54, 100, 20, 5, C_YELLOW);
    centerText(msg, 60, 1, C_YELLOW);
  }
  if (holdR > 1) { char b[24]; snprintf(b, sizeof b, "reset in %d", 4 - (int)holdR); centerText(b, 60, 1, C_YELLOW); }
  tft.drawRGBBitmap(0, 0, cv.getBuffer(), W, H);
}
