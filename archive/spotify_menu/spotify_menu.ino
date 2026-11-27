// ESP32 + 1.8" ST7735 TFT (128x160) + 2x TTP223 touch
// Home: animated "PIXEL"  ->  Menu  ->  Spotify now-playing + control (via Spotify Web API over WiFi)
//
// Libraries (Library Manager): Adafruit ST7735 and ST7789, Adafruit GFX, ArduinoJson (v7)
//
// Wiring (TFT -> ESP32): VCC 3V3, GND, SCK 18, SDA/MOSI 23, CS 5, A0/DC 2, RESET 4, LED 3V3
// Touch A -> GPIO 32, Touch B -> GPIO 33 (TTP223 outputs HIGH when touched)
//
// Controls:
//   Home    : any touch         -> menu
//   Menu    : A = move, B = open
//   Spotify : A tap = next, A hold = previous, B tap = play/pause, B hold = back to menu

#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <ArduinoJson.h>
#include <Adafruit_GFX.h>
#include <Adafruit_ST7735.h>

// ---------- fill these ----------
const char* WIFI_SSID     = "YOUR_WIFI";
const char* WIFI_PASS     = "YOUR_PASS";
const char* CLIENT_ID     = "YOUR_SPOTIFY_CLIENT_ID";
const char* CLIENT_SECRET = "YOUR_SPOTIFY_CLIENT_SECRET";
const char* REFRESH_TOKEN = "YOUR_REFRESH_TOKEN";
// --------------------------------

#define TFT_CS   5
#define TFT_DC   2
#define TFT_RST  4
#define TFT_TAB  INITR_BLACKTAB   // wrong colors / shifted edge? try INITR_GREENTAB or INITR_REDTAB
#define TOUCH_A  32
#define TOUCH_B  33
#define LONG_MS  700              // hold time for a long press

Adafruit_ST7735 tft(TFT_CS, TFT_DC, TFT_RST);
GFXcanvas16 cv(160, 128);         // off-screen frame buffer -> no flicker

enum Screen { HOME, MENU, SPOTIFY } screen = HOME;
int menuSel = 0;
const char* MENU_ITEMS[] = { "Spotify", "Home" };

uint16_t rgb(uint8_t r, uint8_t g, uint8_t b) { return ((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3); }
const uint16_t GREEN = rgb(30, 215, 96), GREY = rgb(150, 150, 150), DARK = rgb(40, 40, 40);

uint16_t wheel(uint8_t p) {
  if (p < 85) return rgb(255 - p * 3, p * 3, 0);
  if (p < 170) { p -= 85; return rgb(0, 255 - p * 3, p * 3); }
  p -= 170; return rgb(p * 3, 0, 255 - p * 3);
}

// ---------- touch: 0 none, 1 tap, 2 long (reported on release) ----------
struct Btn { uint8_t pin; bool down; uint32_t t; };
Btn btnA{TOUCH_A}, btnB{TOUCH_B};
int readBtn(Btn& b);   // explicit prototype: stops Arduino auto-placing one above the struct

int readBtn(Btn& b) {
  bool now = digitalRead(b.pin);
  if (now && !b.down) { b.down = true; b.t = millis(); }
  else if (!now && b.down) {
    b.down = false;
    uint32_t d = millis() - b.t;
    if (d < 30) return 0;          // glitch
    return d >= LONG_MS ? 2 : 1;
  }
  return 0;
}

// ---------- Spotify ----------
String token;
uint32_t tokenExp = 0;
struct Song { String title, artist; bool playing = false, ok = false; uint32_t prog = 0, dur = 1, at = 0; } song;
uint32_t nextPoll = 0;

bool refreshToken() {
  WiFiClientSecure c; c.setInsecure();   // ponytail: no cert pinning; add Spotify root CA if you care
  HTTPClient h;
  h.begin(c, "https://accounts.spotify.com/api/token");
  h.setAuthorization(CLIENT_ID, CLIENT_SECRET);
  h.addHeader("Content-Type", "application/x-www-form-urlencoded");
  int code = h.POST(String("grant_type=refresh_token&refresh_token=") + REFRESH_TOKEN);
  if (code == 200) {
    JsonDocument d;
    deserializeJson(d, h.getString());
    token = d["access_token"].as<String>();
    tokenExp = millis() + (d["expires_in"].as<uint32_t>() - 60) * 1000;
  } else {
    Serial.printf("token refresh failed: %d\n", code);
  }
  h.end();
  return code == 200;
}

int api(const char* method, const char* path, String* body = nullptr) {
  if (token.isEmpty() || (int32_t)(millis() - tokenExp) >= 0)
    if (!refreshToken()) return -1;
  WiFiClientSecure c; c.setInsecure();
  HTTPClient h;
  h.begin(c, String("https://api.spotify.com/v1/me/player") + path);
  h.addHeader("Authorization", "Bearer " + token);
  if (strcmp(method, "GET")) h.addHeader("Content-Length", "0");  // Spotify wants it on empty PUT/POST
  int code = h.sendRequest(method, (uint8_t*)nullptr, 0);
  if (body && code == 200) *body = h.getString();
  h.end();
  if (code == 401) token = "";     // force refresh next call
  return code;
}

void pollSong() {
  String body;
  int code = api("GET", "/currently-playing", &body);
  if (code != 200) { song.ok = false; return; }   // 204 = nothing playing
  JsonDocument filter;
  filter["is_playing"] = true;
  filter["progress_ms"] = true;
  filter["item"]["name"] = true;
  filter["item"]["duration_ms"] = true;
  filter["item"]["artists"][0]["name"] = true;
  JsonDocument d;
  if (deserializeJson(d, body, DeserializationOption::Filter(filter))) { song.ok = false; return; }
  song.title   = d["item"]["name"] | "Unknown";
  song.artist  = d["item"]["artists"][0]["name"] | "";
  song.playing = d["is_playing"];
  song.prog    = d["progress_ms"];
  song.dur     = max<uint32_t>(1, d["item"]["duration_ms"] | 1);
  song.at      = millis();
  song.ok      = true;
}

// ponytail: HTTPS calls block the loop ~0.5s, so animation hitches on each poll; move polling to a core-0 task if it bothers you
void control(const char* method, const char* path) {
  api(method, path);
  nextPoll = millis() + 500;       // let Spotify catch up, then refresh
}

// ---------- drawing ----------
void drawStars(uint32_t t) {
  for (int i = 0; i < 30; i++) {
    int speed = 15 + (i % 3) * 15;
    int x = ((i * 67 - (int)(t / speed)) % 160 + 160) % 160;
    int y = (i * 41 + 7) % 128;
    uint8_t b = 255 - (i % 3) * 80;
    cv.drawPixel(x, y, rgb(b, b, b));
  }
}

void drawHome(uint32_t t) {
  drawStars(t);
  const char* name = "PIXEL";
  cv.setTextSize(4);                               // 24x32 per char
  for (int i = 0; i < 5; i++) {
    int y = 40 + sin(t / 200.0 + i * 0.8) * 12;
    cv.setTextColor(wheel((t / 8 + i * 40) & 0xFF));
    cv.setCursor(20 + i * 24, y);
    cv.print(name[i]);
  }
  if ((t / 600) % 2) {
    cv.setTextSize(1);
    cv.setTextColor(GREY);
    cv.setCursor(35, 112);
    cv.print("touch to start");
  }
}

void drawMenu(uint32_t t) {
  drawStars(t);
  cv.setTextSize(2);
  cv.setTextColor(ST77XX_WHITE);
  cv.setCursor(56, 8);
  cv.print("MENU");
  for (int i = 0; i < 2; i++) {
    int y = 40 + i * 34;
    bool sel = i == menuSel;
    cv.fillRoundRect(16, y, 128, 26, 6, sel ? GREEN : DARK);
    cv.setTextColor(sel ? ST77XX_BLACK : ST77XX_WHITE);
    cv.setCursor(28, y + 6);
    cv.print(MENU_ITEMS[i]);
  }
}

void printTime(int x, int y, uint32_t ms) {
  cv.setCursor(x, y);
  cv.printf("%u:%02u", ms / 60000, (ms / 1000) % 60);
}

void drawSpotify(uint32_t t) {
  cv.setTextSize(1);
  cv.setTextColor(GREEN);
  cv.setCursor(4, 4);
  cv.print("Spotify");
  cv.fillCircle(152, 7, 3, WiFi.isConnected() ? GREEN : ST77XX_RED);

  if (!WiFi.isConnected() || !song.ok) {
    cv.setTextColor(GREY);
    cv.setCursor(20, 60);
    cv.print(WiFi.isConnected() ? "Nothing playing..." : "Connecting WiFi...");
    return;
  }

  // title marquee
  cv.setTextSize(2);
  cv.setTextColor(ST77XX_WHITE);
  cv.setTextWrap(false);
  int w = song.title.length() * 12;
  if (w <= 156) { cv.setCursor((160 - w) / 2, 18); cv.print(song.title); }
  else {
    int off = (t / 25) % (w + 40);
    cv.setCursor(-off, 18);            cv.print(song.title);
    cv.setCursor(-off + w + 40, 18);   cv.print(song.title);
  }

  cv.setTextSize(1);
  cv.setTextColor(GREY);
  int aw = song.artist.length() * 6;
  cv.setCursor(max(0, (160 - aw) / 2), 38);
  cv.print(song.artist);

  // equalizer
  for (int i = 0; i < 14; i++) {
    float a = sin(t / 90.0 * (1 + i * 0.37) + i) * 0.5 + 0.5;
    float b = sin(t / 170.0 + i * 1.3) * 0.5 + 0.5;
    int h = song.playing ? 3 + a * b * 44 : 3;
    cv.fillRect(10 + i * 10, 100 - h, 7, h, wheel(80 + i * 4 + h));  // green -> teal
  }

  // progress (interpolated between polls)
  uint32_t p = song.prog + (song.playing ? millis() - song.at : 0);
  if (p > song.dur) p = song.dur;
  cv.fillRect(10, 106, 140, 3, DARK);
  cv.fillRect(10, 106, 140UL * p / song.dur, 3, GREEN);
  cv.setTextColor(GREY);
  printTime(10, 113, p);
  printTime(124, 113, song.dur);
  if (!song.playing) { cv.setTextColor(ST77XX_WHITE); cv.setCursor(62, 113); cv.print("PAUSED"); }
}

// ---------- main ----------
void setup() {
  Serial.begin(115200);
  pinMode(TOUCH_A, INPUT);
  pinMode(TOUCH_B, INPUT);
  tft.initR(TFT_TAB);
  tft.setSPISpeed(40000000);
  tft.setRotation(1);                 // landscape 160x128
  tft.fillScreen(ST77XX_BLACK);
  WiFi.begin(WIFI_SSID, WIFI_PASS);   // connects in background, auto-reconnects
}

void loop() {
  uint32_t t = millis();
  int a = readBtn(btnA), b = readBtn(btnB);

  switch (screen) {
    case HOME:
      if (a || b) screen = MENU;
      break;
    case MENU:
      if (a) menuSel = (menuSel + 1) % 2;
      if (b) { screen = menuSel == 0 ? SPOTIFY : HOME; nextPoll = 0; }
      break;
    case SPOTIFY:
      if (b == 2) { screen = MENU; break; }
      if (!WiFi.isConnected()) break;
      if (a == 1) control("POST", "/next");
      if (a == 2) control("POST", "/previous");
      if (b == 1) {
        if (song.playing) song.prog += millis() - song.at;     // freeze bar where it is
        song.at = millis();
        song.playing = !song.playing;                          // instant feedback
        control("PUT", song.playing ? "/play" : "/pause");
      }
      if ((int32_t)(t - nextPoll) >= 0) { pollSong(); nextPoll = millis() + 3000; }
      break;
  }

  cv.fillScreen(ST77XX_BLACK);
  if (screen == HOME) drawHome(t);
  else if (screen == MENU) drawMenu(t);
  else drawSpotify(t);
  tft.drawRGBBitmap(0, 0, cv.getBuffer(), 160, 128);
}
