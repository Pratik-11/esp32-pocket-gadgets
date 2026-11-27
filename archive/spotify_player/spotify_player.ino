/*
  SPOTIFY NOW PLAYING - shows the song playing on your Spotify account (phone, PC, ...)
  on a 1.8" ST7735 TFT (160x128) with an ESP32 DevKit + 2x TTP223 touch sensors.

  WIRING (same as the weather station)
    TFT VCC->3V3  GND->GND  SCK->GPIO18  SDA->GPIO23  CS->GPIO5  A0->GPIO2  RESET->GPIO4  LED->3V3
    TOUCH1 SIG -> GPIO32 (next track)     TOUCH2 SIG -> GPIO33 (play / pause)

  SETUP: see SPOTIFY_SETUP.md - create a Spotify developer app, run get_refresh_token.py once
  (it writes secrets.h), then upload. WiFi: reuses the WiFi saved by the weather station;
  if none is saved, join "Pixel-Spotify" with your phone to set it up.

  Network calls run on core 0, drawing on core 1, so the animation never stutters.
  Skip / play-pause need Spotify Premium (Spotify's rule); showing the song works on Free.

  Libraries: Adafruit ST7735 and ST7789, Adafruit GFX, WiFiManager, ArduinoJson, TJpg_Decoder
  Board: "ESP32 Dev Module", Partition Scheme: "Huge APP"
*/
#include <SPI.h>
#include <Adafruit_GFX.h>
#include <Adafruit_ST7735.h>
#include <WiFi.h>
#include <WiFiManager.h>
#include <HTTPClient.h>
#include <WiFiClientSecure.h>
#include <ArduinoJson.h>
#include <TJpg_Decoder.h>
#include <base64.h>
#include "secrets.h"
#include <Fonts/FreeSansBold12pt7b.h>
#include <Fonts/FreeSansBold9pt7b.h>
#include <Fonts/FreeSans9pt7b.h>

#define TFT_CS    5
#define TFT_DC    2
#define TFT_RST   4
#define PIN_NEXT  32
#define PIN_PLAY  33
#define TOUCH_ON  HIGH
#define TFT_TAB   INITR_BLACKTAB
#define DEBUG_TIMING 0
const uint32_t POLL_MS = 1000;            // Spotify allows this rate for one user
// animation colour (ring, spectrum, glow, spindle, artist tint)
const bool THEME_FROM_ALBUM = false;      // true = take the colour from each album cover
const int THEME_R = 30, THEME_G = 215, THEME_B = 96;   // green

const int W = 160, H = 128, ART = 64;
Adafruit_ST7735 tft(TFT_CS, TFT_DC, TFT_RST);
// canvas whose 40 KB frame buffer is attached in setup() (allocating it in a global
// constructor runs before the heap is ready and starves the main task at boot)
struct Canvas : GFXcanvas16 { Canvas() : GFXcanvas16(W, H, false) {} void attach(uint16_t* b) { buffer = b; } };
Canvas cv;

struct RGB8 { int r, g, b; };

// ---------- state shared between the network task (core 0) and the UI (core 1) ----------
SemaphoreHandle_t lock;
struct Track {
  bool active = false, playing = false;
  char title[96] = "", artist[96] = "", album[96] = "", id[40] = "";
  uint32_t progress = 0, duration = 0, at = 0;       // progress_ms sampled at millis() == at
} trk;
uint16_t *artShown, *artNext;            // ART*ART each, heap
volatile bool artReady = false, haveArt = false;
RGB8 artColor = {40, 160, 90};
volatile int netStatus = 0;              // 0 ok, 1 no wifi, 2 no keys, 3 auth error, 4 api error, 5 user not allowed
volatile int cmd = 0;                    // 1 next, 2 toggle play
volatile int cmdResult = 0;              // http code of the last command
char artUrl[200] = "";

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
uint16_t from8(RGB8 c, float k) { return rgb(constrain(c.r * k, 0, 255), constrain(c.g * k, 0, 255), constrain(c.b * k, 0, 255)); }

// ---------- network (runs on core 0) ----------
char accessToken[400] = "";
uint32_t lastReqMs = 0;
int failStreak = 0;                       // consecutive failed polls (for back-off)
uint32_t tokenExpires = 0;

int httpOnce(const char* method, const String& url, String* body, const String& payload, bool form);
int httpCall(const char* method, const String& url, String* body, const String& payload = "", bool form = false) {
  int code = httpOnce(method, url, body, payload, form);
  if (code < 0) code = httpOnce(method, url, body, payload, form);   // stale kept-alive socket: retry fresh
  return code;
}
int httpOnce(const char* method, const String& url, String* body, const String& payload, bool form) {
  // a fresh client + request object every call (reusing them returned empty bodies on this core)
  WiFiClientSecure client; client.setInsecure();
  HTTPClient http; http.setTimeout(5000);
  uint32_t t0 = millis();
  if (!http.begin(client, url)) return -1;
  if (form) {
    http.addHeader("Content-Type", "application/x-www-form-urlencoded");
    http.addHeader("Authorization", "Basic " + base64::encode(String(SPOTIFY_CLIENT_ID) + ":" + SPOTIFY_CLIENT_SECRET));
  } else http.addHeader("Authorization", String("Bearer ") + accessToken);
  if (strcmp(method, "GET") != 0 && payload.length() == 0) http.addHeader("Content-Length", "0");   // Spotify needs it (else 411)
  int code = http.sendRequest(method, (uint8_t*)payload.c_str(), payload.length());
  if (body && code > 0) *body = http.getString();
  http.end();
  lastReqMs = millis() - t0;
  if (DEBUG_TIMING) Serial.printf("[t] heap %u blk %u  %s %d %ums %u bytes\n", ESP.getFreeHeap(), ESP.getMaxAllocHeap(), url.indexOf("currently-playing") > 0 ? "now" : (url.indexOf("accounts") > 0 ? "auth" : (url.indexOf("scdn") > 0 ? "art" : "cmd")), code, lastReqMs, body ? body->length() : 0);
  return code;
}

bool refreshToken() {
  String body;
  int code = httpCall("POST", "https://accounts.spotify.com/api/token", &body, String("grant_type=refresh_token&refresh_token=") + SPOTIFY_REFRESH_TOKEN, true);
  Serial.printf("[spotify] token refresh -> %d  (free heap %u, largest block %u)\n", code, ESP.getFreeHeap(), ESP.getMaxAllocHeap());
  if (code != 200) return false;
  JsonDocument d;
  if (deserializeJson(d, body)) return false;
  strlcpy(accessToken, d["access_token"] | "", sizeof accessToken);
  tokenExpires = millis() + ((uint32_t)(d["expires_in"] | 3600) - 120) * 1000;
  return strlen(accessToken) > 0;
}

uint16_t* jpgTarget;
bool jpgOut(int16_t x, int16_t y, uint16_t w, uint16_t h, uint16_t* data) {
  for (int j = 0; j < h; j++)
    for (int i = 0; i < w; i++)
      if (x + i < ART && y + j < ART) jpgTarget[(y + j) * ART + x + i] = data[j * w + i];
  return true;
}
bool fetchArt(const char* httpsUrl) {                        // returns true when the cover is decoded
  // covers are public, and i.scdn.co's ECC P-384 certificate makes the ESP32 TLS handshake fail,
  // so download them over plain http (also faster and lighter on RAM)
  String url = httpsUrl;
  if (url.startsWith("https://")) url = "http://" + url.substring(8);
  WiFiClient client;
  HTTPClient http; http.setTimeout(6000);
  if (!http.begin(client, url)) return false;
  int code = http.GET();
  if (code != 200) {
    Serial.printf("[art] download -> %d\n", code);
    http.end(); return false;
  }
  int len = http.getSize();                                 // -1 when the size isn't announced
  int cap = len > 0 ? len : 60000;
  uint8_t* buf = (uint8_t*)malloc(cap);
  if (!buf) { http.end(); Serial.println("[art] no memory"); return false; }
  WiFiClient* st = http.getStreamPtr();
  int got = 0; uint32_t t0 = millis();
  while (http.connected() && got < cap && (len < 0 || got < len) && millis() - t0 < 6000) {
    int n = st->available();
    if (n) got += st->readBytes(buf + got, min(n, cap - got)); else delay(2);
  }
  http.end();
  jpgTarget = artNext;
  uint16_t w = 0, h = 0;
  TJpgDec.getJpgSize(&w, &h, buf, got);
  TJpgDec.setJpgScale(w >= 512 ? 8 : w >= 256 ? 4 : (w >= 128 ? 2 : 1));
  JRESULT jr = TJpgDec.drawJpg(0, 0, buf, got);
  free(buf);
  Serial.printf("[art] %d bytes, %ux%u, decode %s\n", got, w, h, jr == JDR_OK ? "ok" : "FAILED");
  if (jr != JDR_OK) return false;
  long r = 0, g = 0, b = 0;                                  // average colour drives the background
  for (int i = 0; i < ART * ART; i += 7) { uint16_t c = artNext[i]; r += (c >> 11) << 3; g += ((c >> 5) & 63) << 2; b += (c & 31) << 3; }
  int n = ART * ART / 7 + 1;
  xSemaphoreTake(lock, portMAX_DELAY);
  artColor = {(int)(r / n), (int)(g / n), (int)(b / n)};
  artReady = true;
  xSemaphoreGive(lock);
  return true;
}

void pollNowPlaying() {
  String body;
  int code = httpCall("GET", "https://api.spotify.com/v1/me/player/currently-playing?additional_types=episode", &body);
  if (code == 401) { tokenExpires = 0; return; }
  static int lastCode = 0;
  static uint32_t logged = 0;
  if (code != lastCode || millis() - logged > 15000) { Serial.printf("[spotify] now-playing %d in %u ms\n", code, lastReqMs); lastCode = code; logged = millis(); }
  if (code == 200 && body.length() == 0) return;                // Spotify occasionally sends an empty 200: keep what we show
  static int idleStreak = 0;
  if (code == 204) {                                          // only go idle after 3 "nothing playing" replies in a row
    if (++idleStreak >= 3) { xSemaphoreTake(lock, portMAX_DELAY); trk.active = false; xSemaphoreGive(lock); }
    netStatus = 0; failStreak = 0; return;
  }
  idleStreak = 0;
  if (code != 200) {
    netStatus = code == 403 ? 5 : 4;
    failStreak++;
    Serial.printf("[spotify] %lus now-playing -> %d (fail #%d, heap %u) %s\n", millis() / 1000, code, failStreak, ESP.getFreeHeap(), body.substring(0, 100).c_str());
    return;
  }
  failStreak = 0;
  JsonDocument filter;
  filter["is_playing"] = true; filter["progress_ms"] = true;
  filter["item"]["id"] = true; filter["item"]["name"] = true; filter["item"]["duration_ms"] = true;
  filter["item"]["artists"][0]["name"] = true;
  filter["item"]["album"]["name"] = true; filter["item"]["album"]["images"][0]["url"] = true; filter["item"]["album"]["images"][0]["width"] = true;
  filter["item"]["show"]["name"] = true; filter["item"]["images"][0]["url"] = true; filter["item"]["images"][0]["width"] = true;
  JsonDocument d;
  DeserializationError je = deserializeJson(d, body, DeserializationOption::Filter(filter));
  if (je || d["item"].isNull()) {
    Serial.printf("[spotify] parse failed: %s, body %u bytes, starts: %.40s\n", je.c_str(), body.length(), body.c_str());
    netStatus = 4; return;
  }
  JsonObject it = d["item"];
  String artists;
  for (JsonObject a : it["artists"].as<JsonArray>()) { if (artists.length()) artists += ", "; artists += (const char*)(a["name"] | ""); }
  if (!artists.length()) artists = it["show"]["name"] | "";
  JsonArray imgs = it["album"]["images"].isNull() ? it["images"].as<JsonArray>() : it["album"]["images"].as<JsonArray>();
  const char* best = nullptr; int bestW = 99999;                 // smallest image that is >= 64 px
  for (JsonObject im : imgs) { int w = im["width"] | 640; if (w >= 64 && w < bestW) { bestW = w; best = im["url"]; } }

  xSemaphoreTake(lock, portMAX_DELAY);
  trk.active = true;
  trk.playing = d["is_playing"] | false;
  strlcpy(trk.title, it["name"] | "", sizeof trk.title);
  strlcpy(trk.artist, artists.c_str(), sizeof trk.artist);
  strlcpy(trk.album, it["album"]["name"] | (it["show"]["name"] | ""), sizeof trk.album);
  strlcpy(trk.id, it["id"] | "", sizeof trk.id);
  trk.progress = (uint32_t)(d["progress_ms"] | 0) + lastReqMs / 2;   // server sampled ~half-way through the request
  trk.duration = it["duration_ms"] | 1; trk.at = millis();
  xSemaphoreGive(lock);
  netStatus = 0;
  { static int lastPlaying = -1; static char lastId[40] = "";
    if ((int)trk.playing != lastPlaying || strcmp(lastId, trk.id) != 0) {
      Serial.printf("[spotify] %lus state: %s, track changed: %s, %u/%u s\n", millis() / 1000, trk.playing ? "PLAYING" : "PAUSED", strcmp(lastId, trk.id) ? "yes" : "no", (unsigned)(trk.progress / 1000), (unsigned)(trk.duration / 1000));
      lastPlaying = trk.playing; strlcpy(lastId, trk.id, sizeof lastId);
    } }
  if (best && strcmp(best, artUrl) != 0 && fetchArt(best)) strlcpy(artUrl, best, sizeof artUrl);   // remember only once it worked (else retry next poll)
}

void netTask(void*) {
  uint32_t nextPoll = 0;
  for (;;) {
    if (WiFi.status() != WL_CONNECTED) { netStatus = 1; vTaskDelay(1000); continue; }
    if (!strlen(SPOTIFY_REFRESH_TOKEN)) { netStatus = 2; vTaskDelay(2000); continue; }
    if (millis() > tokenExpires && !refreshToken()) { netStatus = 3; vTaskDelay(15000); continue; }
    if (cmd) {                                                // skip / play-pause from the touch sensors
      int c = cmd; cmd = 0;
      bool playing; xSemaphoreTake(lock, portMAX_DELAY); playing = trk.playing; xSemaphoreGive(lock);
      int code = c == 1 ? httpCall("POST", "https://api.spotify.com/v1/me/player/next", nullptr)
                        : httpCall("PUT", playing ? "https://api.spotify.com/v1/me/player/pause" : "https://api.spotify.com/v1/me/player/play", nullptr);
      cmdResult = code;
      Serial.printf("[spotify] command %d -> %d\n", c, code);
      vTaskDelay(400);
      nextPoll = 0;
    }
    if (millis() >= nextPoll) {
      pollNowPlaying();
      nextPoll = millis() + POLL_MS + min(failStreak, 5) * 2000;   // back off 2..10 s while failing
      xSemaphoreTake(lock, portMAX_DELAY);
      if (trk.active && trk.playing && trk.duration > trk.progress) {   // be ready the moment the song ends
        uint32_t left = trk.duration - trk.progress;
        if (left + 250 < POLL_MS) nextPoll = millis() + left + 250;
      }
      xSemaphoreGive(lock);
    }
    vTaskDelay(50);
  }
}

// ---------- UI (core 1) ----------
float T = 0;
float artSlide = 1, discAng = 0, discSpin = 0, bgFade = 1;
char shownId[40] = "";
float toastT = 0; char toast[24] = "";
bool rebuildBg = true;

// blurred album art background, rebuilt once per song
const int BW = 81, BH = 65;               // half-resolution background (it is blurred anyway)
uint8_t* bgRGB;                           // BW*BH*3, heap
uint8_t *blurR, *blurG, *blurB, *blurTmp; // ART*ART each, heap
RGB8 dom = {60, 60, 80}, accent = {30, 215, 96};
void finishBackground();

void boxBlur(uint8_t* ch, int rad) {
  uint8_t* tmp = blurTmp;
  for (int pass = 0; pass < 2; pass++) {
    for (int y = 0; y < ART; y++)                            // horizontal
      for (int x = 0; x < ART; x++) {
        int sum = 0, n = 0;
        for (int k = -rad; k <= rad; k++) { int xx = constrain(x + k, 0, ART - 1); sum += ch[y * ART + xx]; n++; }
        tmp[y * ART + x] = sum / n;
      }
    for (int y = 0; y < ART; y++)                            // vertical
      for (int x = 0; x < ART; x++) {
        int sum = 0, n = 0;
        for (int k = -rad; k <= rad; k++) { int yy = constrain(y + k, 0, ART - 1); sum += tmp[yy * ART + x]; n++; }
        ch[y * ART + x] = sum / n;
      }
  }
}
void buildBackground() {
  long sr = 0, sg = 0, sb = 0; float bestSat = -1;
  for (int i = 0; i < ART * ART; i++) {
    uint16_t c = haveArt ? artShown[i] : rgb(40, 50, 80);
    int r = (c >> 11) << 3, g = ((c >> 5) & 63) << 2, b = (c & 31) << 3;
    blurR[i] = r; blurG[i] = g; blurB[i] = b;
    sr += r; sg += g; sb += b;
    int mx = max(r, max(g, b)), mn = min(r, min(g, b));
    float sat = mx ? (mx - mn) / (float)mx * (mx / 255.0f) : 0;   // vivid + bright
    if (sat > bestSat) { bestSat = sat; accent = {r, g, b}; }
  }
  dom = {(int)(sr / (ART * ART)), (int)(sg / (ART * ART)), (int)(sb / (ART * ART))};
  if (bestSat < 0.25f) accent = {170, 190, 230};                // grey covers: soft blue accent
  if (!THEME_FROM_ALBUM) { accent = {THEME_R, THEME_G, THEME_B}; return finishBackground(); }
  float boost = 255.0f / max(1, max(accent.r, max(accent.g, accent.b)));   // accent at full brightness
  accent = {min(255, (int)(accent.r * boost)), min(255, (int)(accent.g * boost)), min(255, (int)(accent.b * boost))};
  finishBackground();
}
void finishBackground() {
  boxBlur(blurR, 5); boxBlur(blurG, 5); boxBlur(blurB, 5);
  // cover-fit 64x64 -> 160x128 (bilinear), darken with a vignette, dither to 16-bit
  for (int y = 0; y < BH; y++)
    for (int x = 0; x < BW; x++) {
      float u = x * (ART - 1) / (float)(BW - 1), v = (y * 2 + 16) * (ART - 1) / 159.0f;
      int x0 = (int)u, y0 = (int)v, x1 = min(ART - 1, x0 + 1), y1 = min(ART - 1, y0 + 1);
      float fx = u - x0, fy = v - y0;
      auto bl = [&](uint8_t* c) { return (c[y0 * ART + x0] * (1 - fx) + c[y0 * ART + x1] * fx) * (1 - fy) + (c[y1 * ART + x0] * (1 - fx) + c[y1 * ART + x1] * fx) * fy; };
      float dx = (x - BW / 2) / (float)BW, dy = (y - BH / 2) / (float)BH;
      float k = 0.55f - (dx * dx + dy * dy) * 0.9f;               // darker towards the edges
      uint8_t* o = bgRGB + (y * BW + x) * 3;
      o[0] = bl(blurR) * k; o[1] = bl(blurG) * k; o[2] = bl(blurB) * k;
    }
}

void drawBg(float bright) {                                    // 2x bilinear upscale + dither
  uint16_t* p = cv.getBuffer();
  int kb = bright * 256;
  for (int y = 0; y < H; y++) {
    int y0 = y >> 1, y1 = min(BH - 1, y0 + 1), fy = (y & 1) ? 128 : 0;
    for (int x = 0; x < W; x++) {
      int x0 = x >> 1, x1 = min(BW - 1, x0 + 1), fx = (x & 1) ? 128 : 0;
      const uint8_t *a = bgRGB + (y0 * BW + x0) * 3, *b = bgRGB + (y0 * BW + x1) * 3, *c = bgRGB + (y1 * BW + x0) * 3, *d = bgRGB + (y1 * BW + x1) * 3;
      int ch[3];
      for (int i = 0; i < 3; i++) {
        int top = (a[i] * (256 - fx) + b[i] * fx) >> 8, bot = (c[i] * (256 - fx) + d[i] * fx) >> 8;
        ch[i] = (((top * (256 - fy) + bot * fy) >> 8) * kb) >> 8;
      }
      *p++ = dith(ch[0], ch[1], ch[2], x, y);
    }
  }
}

void bokeh(bool playing) {                                     // soft glowing dots drifting up
  for (int i = 0; i < 7; i++) {
    float sp = 4 + (i % 3) * 2.5f;
    float y = fmodf(140 - T * sp * (playing ? 1 : 0.3f) - i * 23, 150) - 10;
    float x = fmodf(i * 37 + 12 + sinf(T * 0.5f + i) * 6, 160);
    float r = 3 + (i % 4);
    aaDisc(x, y, r, rgb(accent.r, accent.g, accent.b), 22 + (i % 3) * 8);
  }
}

// smooth text: render at 2x into a 1-bit strip, average each 2x2 block => anti-aliased, then scroll
GFXcanvas1 big(152, 40);
void aaText(const char* s, const GFXfont* font, int x, int y, int w, uint16_t color, float speed, float startDelay) {
  big.setFont(font); big.setTextWrap(false); big.setTextColor(1);
  int16_t bx, by; uint16_t tw, th;
  big.getTextBounds(s, 0, 30, &bx, &by, &tw, &th);
  int W2 = w * 2, off = 0;
  bool scroll = (int)tw > W2;
  if (scroll) { float span = tw + 40, cyc = span / (speed * 2); float q = fmodf(T, cyc + startDelay); off = q < startDelay ? 0 : (int)((q - startDelay) * speed * 2); }
  big.fillScreen(0);
  big.setCursor(-bx - off, 30); big.print(s);
  if (scroll) { big.setCursor(-bx - off + tw + 40, 30); big.print(s); }
  for (int j = 0; j < 20; j++)
    for (int i = 0; i < w; i++) {
      int c = big.getPixel(2 * i, 2 * j) + big.getPixel(2 * i + 1, 2 * j) + big.getPixel(2 * i, 2 * j + 1) + big.getPixel(2 * i + 1, 2 * j + 1);
      if (!c) continue;
      int a = c * 64;
      if (scroll) { if (i < 6 && off > 0) a = a * i / 6; if (i > w - 7) a = a * (w - 1 - i) / 6; }   // soft fade at the edges
      blendPx(x + i, y + j - 8, color, min(255, a));
    }
}

void timeStr(char* b, uint32_t ms) { uint32_t s = ms / 1000; sprintf(b, "%u:%02u", (unsigned)(s / 60), (unsigned)(s % 60)); }

// ---------- card-style player (layout from the user's reference design) ----------
// signed distance to a rounded rectangle (negative inside) - used for AA corners and borders
float rrDist(float px, float py, float x, float y, float w, float h, float r) {
  float qx = fabsf(px - (x + w / 2)) - (w / 2 - r), qy = fabsf(py - (y + h / 2)) - (h / 2 - r);
  float ox = fmaxf(qx, 0), oy = fmaxf(qy, 0);
  return sqrtf(ox * ox + oy * oy) + fminf(fmaxf(qx, qy), 0) - r;
}
void pillOutline(float x, float y, float w, float h, uint16_t c, uint8_t a = 255) {
  for (int py = (int)y - 1; py <= (int)(y + h) + 1; py++)
    for (int px = (int)x - 1; px <= (int)(x + w) + 1; px++) {
      float cov = 0.6f - fabsf(rrDist(px, py, x, y, w, h, h / 2));
      if (cov > 0) blendPx(px, py, c, (uint8_t)(a * fminf(1, cov)));
    }
}
void pillFill(float x, float y, float w, float h, uint16_t c, uint8_t a = 255) {
  for (int py = (int)y - 1; py <= (int)(y + h) + 1; py++)
    for (int px = (int)x - 1; px <= (int)(x + w) + 1; px++) {
      float cov = 0.5f - rrDist(px, py, x, y, w, h, h / 2);
      if (cov > 0) blendPx(px, py, c, (uint8_t)(a * fminf(1, cov)));
    }
}
// album art scaled to the card size once per song
const int CARD = 56;
uint16_t* art56;
void scaleArt() {
  for (int y = 0; y < CARD; y++)
    for (int x = 0; x < CARD; x++) {
      float u = x * (ART - 1) / (float)(CARD - 1), v = y * (ART - 1) / (float)(CARD - 1);
      int x0 = (int)u, y0 = (int)v, x1 = min(ART - 1, x0 + 1), y1 = min(ART - 1, y0 + 1);
      float fx = u - x0, fy = v - y0;
      uint16_t c00 = artShown[y0 * ART + x0], c10 = artShown[y0 * ART + x1], c01 = artShown[y1 * ART + x0], c11 = artShown[y1 * ART + x1];
      auto ch = [&](int sh, int m) { return (int)((((c00 >> sh) & m) * (1 - fx) + ((c10 >> sh) & m) * fx) * (1 - fy) + (((c01 >> sh) & m) * (1 - fx) + ((c11 >> sh) & m) * fx) * fy + 0.5f); };
      art56[y * CARD + x] = haveArt ? ((ch(11, 31) << 11) | (ch(5, 63) << 5) | ch(0, 31)) : rgb(45, 45, 60);
    }
}
void drawCard(float x, float y, float fade) {                 // rounded art + thin white border + soft shadow
  for (int py = (int)y; py < (int)y + CARD + 4; py++)
    for (int px = (int)x; px < (int)x + CARD + 4; px++) {
      float d = rrDist(px, py, x + 2, y + 3, CARD, CARD, 6);
      if (d < 3) blendPx(px, py, 0, (uint8_t)(70 * fminf(1, (3 - d) / 3)));
    }
  for (int j = 0; j < CARD; j++)
    for (int i = 0; i < CARD; i++) {
      float d = rrDist(x + i, y + j, x, y, CARD, CARD, 6);
      float cov = fminf(1, 0.5f - d);
      if (cov > 0) blendPx(x + i, y + j, art56[j * CARD + i], (uint8_t)(255 * cov * fade));
    }
  for (int py = (int)y - 1; py <= (int)y + CARD; py++)
    for (int px = (int)x - 1; px <= (int)x + CARD; px++) {
      float cov = 0.7f - fabsf(rrDist(px, py, x, y, CARD, CARD, 6));
      if (cov > 0) blendPx(px, py, rgb(255, 255, 255), (uint8_t)(230 * fminf(1, cov)));
    }
}
void heart(float cx, float cy, float s, uint16_t c) {
  aaDisc(cx - s * 0.5f, cy - s * 0.2f, s * 0.55f, c); aaDisc(cx + s * 0.5f, cy - s * 0.2f, s * 0.55f, c);
  for (int i = 0; i <= 6; i++) { float k = i / 6.0f; aaLine(cx - s * 1.0f * (1 - k), cy + s * 0.1f + k * s * 0.8f, cx + s * 1.0f * (1 - k), cy + s * 0.1f + k * s * 0.8f, 0.6f, c); }
}
void iconPrev(float x, float y, uint16_t c) { aaLine(x - 4, y - 3.5f, x - 4, y + 3.5f, 0.8f, c); cv.fillTriangle(x + 4, y - 4, x + 4, y + 4, x - 3, y, c); }
void iconNext(float x, float y, uint16_t c) { aaLine(x + 4, y - 3.5f, x + 4, y + 3.5f, 0.8f, c); cv.fillTriangle(x - 4, y - 4, x - 4, y + 4, x + 3, y, c); }

void drawPlayer(const Track& t, RGB8 col, float dt) {
  bool playing = t.playing;
  if (rebuildBg) { buildBackground(); scaleArt(); rebuildBg = false; bgFade = 0; }
  bgFade = fminf(1, bgFade + dt * 2.5f);
  drawBg(bgFade * 0.85f);                                     // a bit darker, like the reference
  bokeh(playing);
  artSlide = fminf(1, artSlide + dt * 2.2f);
  float intro = 1 - powf(1 - artSlide, 3);
  uint16_t white = rgb(255, 255, 255), soft = rgb(200, 200, 215), green = rgb(THEME_R, THEME_G, THEME_B);

  // top bar: round logo + outlined search pill with "Artist - Song"
  aaDisc(10, 10, 6.5f, green);
  aaDisc(9, 12.5f, 1.8f, white); aaLine(10.6f, 12.5f, 10.6f, 6.5f, 0.6f, white); aaLine(10.6f, 6.5f, 13, 7.5f, 0.7f, white);   // note
  pillOutline(20, 3, 136, 14, rgb(235, 235, 245), 220);
  { float sx = 28, sy = 9.5f; for (int i = 0; i < 24; i++) { float a = i * PI / 12; blendPx(sx + cosf(a) * 2.6f, sy + sinf(a) * 2.6f, white, 220); } aaLine(sx + 2, sy + 2, sx + 4, sy + 4, 0.6f, white); }   // search icon
  char head[200]; snprintf(head, sizeof head, "%s - %s", t.artist, t.title);
  aaText(head, &FreeSans9pt7b, 36, 6, 116, white, 14, 2.5f);

  // album card
  float ax = 6 - (1 - intro) * 20;
  drawCard(ax, 24, intro);

  // right panel
  const int tx = 68, tw = 156 - tx;
  float tf = fminf(1, artSlide * 1.5f);
  int ty = (int)((1 - tf) * 6);
  cv.setTextColor(soft); cv.setCursor(tx, 25 + ty); cv.print("PLAYING MUSIC");
  char up[96]; int i = 0; for (; t.title[i] && i < 95; i++) up[i] = toupper((uint8_t)t.title[i]); up[i] = 0;
  aaText(up, &FreeSansBold12pt7b, tx, 40 + ty, tw, white, 16, 3.0f);
  aaText(t.artist, &FreeSans9pt7b, tx, 51 + ty, tw, soft, 12, 3.0f);

  // green "on playing" pill with tiny bouncing bars, heart + dots
  float py = 66 + ty;
  pillFill(tx, py, 60, 11, playing ? green : rgb(90, 95, 110));
  cv.setTextColor(white); cv.setCursor(tx + 5, py + 2); cv.print(playing ? "playing" : "paused");
  if (playing) for (int b = 0; b < 3; b++) { float h = 1.5f + 3 * fabsf(sinf(T * 6 + b * 1.7f)); aaLine(tx + 50 + b * 2.6f, py + 8.5f, tx + 50 + b * 2.6f, py + 8.5f - h, 0.55f, white); }
  heart(147, py + 5, 3.2f + (playing ? 0.5f * powf(fmaxf(0, sinf(T * 5)), 4) : 0), white);
  for (int d = 0; d < 3; d++) aaDisc(135, py + 1.5f + d * 3.5f, 1.0f, white);   // "more" dots

  // bottom: progress line with knob + controls
  uint32_t prog = t.progress + (playing ? millis() - t.at : 0);
  if (prog > t.duration) prog = t.duration;
  float k = t.duration ? prog / (float)t.duration : 0;
  const float lx0 = 8, lx1 = 152, ly = 98;
  aaLine(lx0, ly, lx1, ly, 0.7f, rgb(255, 255, 255), 90);
  aaLine(lx0, ly, lx0 + (lx1 - lx0) * k, ly, 0.8f, white);
  aaDisc(lx0 + (lx1 - lx0) * k, ly, 3.0f, white);
  char a[12], b[12]; timeStr(a, prog); timeStr(b, t.duration);
  cv.setTextColor(soft); cv.setCursor(8, 106); cv.print(a);
  cv.setCursor(152 - strlen(b) * 6, 106); cv.print(b);
  iconPrev(60, 113, white);
  if (playing) { aaLine(77, 108.5f, 77, 117.5f, 1.1f, white); aaLine(83, 108.5f, 83, 117.5f, 1.1f, white); }
  else cv.fillTriangle(76, 108, 76, 118, 85, 113, white);
  iconNext(100, 113, white);
}

void drawIdle(const char* l1, const char* l2) {
  if (rebuildBg) { buildBackground(); scaleArt(); rebuildBg = false; }
  drawBg(1);
  bokeh(true);
  float bob = sinf(T * 2.5f) * 4;
  uint16_t w = rgb(235, 235, 245);
  aaDisc(70, 60 + bob, 7, w); aaDisc(94, 54 + bob * 0.8f, 7, w);                     // music note
  aaLine(76, 60 + bob, 76, 28 + bob, 1.6f, w); aaLine(100, 54 + bob * 0.8f, 100, 22 + bob * 0.8f, 1.6f, w);
  aaLine(76, 28 + bob, 100, 22 + bob * 0.8f, 2.4f, w);
  aaText(l1, &FreeSansBold9pt7b, (W - (int)strlen(l1) * 5) / 2, 90, 150, rgb(255, 255, 255), 14, 2);
  cv.setTextColor(rgb(170, 175, 195)); cv.setCursor((W - strlen(l2) * 6) / 2, 104); cv.print(l2);
}

// ---------- WiFi setup screen ----------
void portalScreen(WiFiManager*) {
  cv.fillScreen(rgb(10, 20, 50));
  cv.setTextColor(rgb(255, 220, 80)); cv.setTextSize(2); cv.setCursor(44, 8); cv.print("WIFI"); cv.setTextSize(1);
  cv.setTextColor(0xFFFF);
  cv.setCursor(4, 34); cv.print("Phone: mobile data OFF");
  cv.setCursor(4, 48); cv.print("Join WiFi: Pixel-Spotify");
  cv.setCursor(4, 62); cv.print("Open http://192.168.4.1");
  cv.setCursor(4, 76); cv.print("Pick your WiFi -> Save");
  tft.drawRGBBitmap(0, 0, cv.getBuffer(), W, H);
  vTaskDelay(1);                                             // let other tasks breathe
}

bool prevN, prevP;
uint32_t lastUs;

void setup() {
  Serial.begin(115200);
  pinMode(PIN_NEXT, INPUT);
  pinMode(PIN_PLAY, INPUT);
  cv.attach((uint16_t*)malloc(W * H * 2));
  tft.initR(TFT_TAB);
  tft.setRotation(1);
  tft.setSPISpeed(27000000);
  cv.setTextWrap(false);
  cv.fillScreen(0); cv.setTextColor(0xFFFF); cv.setCursor(30, 60); cv.print("Connecting WiFi...");
  tft.drawRGBBitmap(0, 0, cv.getBuffer(), W, H);
  WiFiManager wm;
  wm.setConnectTimeout(10);
  wm.setAPCallback(portalScreen);
  wm.autoConnect("Pixel-Spotify");                             // reuses the WiFi saved earlier
  WiFi.setSleep(false);                                      // WiFi power-save adds ~100 ms per packet => slow TLS
  Serial.printf("[spotify] wifi %s, RSSI %d dBm\n", WiFi.status() == WL_CONNECTED ? "connected" : "FAILED", WiFi.RSSI());
  TJpgDec.setSwapBytes(false);
  TJpgDec.setCallback(jpgOut);
  bgRGB = (uint8_t*)calloc(BW * BH * 3, 1);
  art56 = (uint16_t*)calloc(CARD * CARD, 2);
  artShown = (uint16_t*)calloc(ART * ART, 2); artNext = (uint16_t*)calloc(ART * ART, 2);
  blurR = (uint8_t*)malloc(ART * ART); blurG = (uint8_t*)malloc(ART * ART); blurB = (uint8_t*)malloc(ART * ART); blurTmp = (uint8_t*)malloc(ART * ART);
  lock = xSemaphoreCreateMutex();
  xTaskCreatePinnedToCore(netTask, "spotify-net", 16384, nullptr, 1, nullptr, 0);
  lastUs = micros();
}

void loop() {
  uint32_t now = micros();
  float dt = fminf((now - lastUs) / 1e6f, 0.05f);
  lastUs = now;
  T += dt;

  bool n = digitalRead(PIN_NEXT) == TOUCH_ON, p = digitalRead(PIN_PLAY) == TOUCH_ON;
  static float both = 0;
  both = (n && p) ? both + dt : 0;
  if (both > 4) {                                            // hold both 4 s: choose a different WiFi
    WiFiManager wm; wm.setAPCallback(portalScreen); wm.setConfigPortalTimeout(0);
    wm.resetSettings(); wm.startConfigPortal("Pixel-Spotify");
    ESP.restart();
  }
  if (both > 1) { n = false; p = false; prevN = prevP = true; }
  if (n && !prevN) { cmd = 1; strcpy(toast, "Next track"); toastT = 1.2f; cmdResult = 0; }
  if (p && !prevP) { cmd = 2; strcpy(toast, "Play / Pause"); toastT = 1.2f; cmdResult = 0; }
  prevN = n; prevP = p;
  if (cmdResult == 403) { strcpy(toast, "Needs Premium"); toastT = 2; cmdResult = 0; }
  if (cmdResult == 404) { strcpy(toast, "No active device"); toastT = 2; cmdResult = 0; }

  Track t; RGB8 col;
  xSemaphoreTake(lock, portMAX_DELAY);
  t = trk; col = artColor;
  if (artReady) { memcpy(artShown, artNext, ART * ART * 2); artReady = false; haveArt = true; rebuildBg = true; }
  xSemaphoreGive(lock);
  if (strcmp(t.id, shownId) != 0) { strlcpy(shownId, t.id, sizeof shownId); artSlide = 0; }   // new song: slide in

  if (netStatus == 2) drawIdle("Spotify keys missing", "run get_refresh_token.py");
  else if (netStatus == 1) drawIdle("No WiFi", "check your router");
  else if (netStatus == 3) drawIdle("Spotify login failed", "re-run get_refresh_token.py");
  else if (netStatus == 5) drawIdle("Add your account in", "Dashboard > User Mgmt");
  else if (!t.active) drawIdle("Nothing playing", "play a song on your phone");
  else drawPlayer(t, col, dt);

  if (toastT > 0) {
    toastT -= dt;
    int w = strlen(toast) * 6 + 12;
    cv.fillRoundRect((W - w) / 2, 52, w, 18, 6, rgb(0, 0, 0));
    cv.drawRoundRect((W - w) / 2, 52, w, 18, 6, rgb(255, 255, 255));
    cv.setTextColor(rgb(255, 255, 255)); cv.setCursor((W - w) / 2 + 6, 57); cv.print(toast);
  }
  tft.drawRGBBitmap(0, 0, cv.getBuffer(), W, H);
  vTaskDelay(1);                                             // let other tasks breathe
}
