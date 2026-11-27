#!/usr/bin/env python3
"""Regenerates app_*.cpp in this folder from the standalone TFT sketches.
Each sketch is wrapped in its own namespace and shares the hub's display + frame buffer.
Re-run after editing an original sketch:  python3 build_hub.py"""
import os, re, subprocess, tempfile, shutil
HERE = os.path.dirname(os.path.abspath(__file__)); ROOT = os.path.dirname(HERE)   # tft/ - the folder holding the original sketches
CLI = os.path.expanduser("~/.local/bin/arduino-cli")

def must(code, a, b, ns):
    assert a in code, "%s: patch target not found: %r" % (ns, a[:70]); return code.replace(a, b)

def common(code, ns):
    # share one 320x40 text canvas between all apps (saves ~1.6 KB RAM each)
    code = code.replace("GFXcanvas1 big(320, 40);", "static GFXcanvas1& big = gBig;")
    code = must(code, "Adafruit_ST7735 tft(TFT_CS, TFT_DC, TFT_RST);", "static Adafruit_ST7735& tft = gTft;", ns)
    code = re.sub(r"^\s*tft\.initR\(TFT_TAB\);\s*\n", "", code, flags=re.M)
    code = re.sub(r"^\s*Serial\.begin\(115200\);\s*\n", "", code, flags=re.M)
    code = code.replace("cv.attach((uint16_t*)malloc(W * H * 2));", "cv.attach(gFrame);")
    return '#include "hub.h"\n' + code

def weather(c, ns):
    c = must(c, "GFXcanvas16 cv(W, H);", "struct Canvas : GFXcanvas16 { Canvas() : GFXcanvas16(W, H, false) {} void attach(uint16_t* b) { buffer = b; } };\nCanvas cv;", ns)
    c = must(c, "  pinMode(PIN_PAGE, INPUT);", "  cv.attach(gFrame);\n  pinMode(PIN_PAGE, INPUT);", ns)
    # TOUCH1 belongs to the hub (menu); TOUCH2 tap = next tab (TIME -> WEATHER -> AQI)
    c = must(c, '  if (p && !prevP) { page = (page + 1) % 3; Serial.println("[touch] GPIO32 -> next page"); }\n', "", ns)
    c = must(c, '''      toast = "Refreshing..."; toastT = 1.5f;
      cv.fillRoundRect(30, 54, 100, 20, 5, C_BLACK); cv.drawRoundRect(30, 54, 100, 20, 5, C_YELLOW);
      centerText(toast, 60, 1, C_YELLOW);
      tft.drawRGBBitmap(0, 0, cv.getBuffer(), W, H);
      nextTry = 0;''', '''      page = (page + 1) % 3; tabT = 0.9f;''', ns)
    c = must(c, "float holdR = 0;", "float holdR = 0, tabT = 0;", ns)
    c = must(c, '''    case 0: pageDashboard(tm, timeOk); break;
    case 1: pageClock(tm, timeOk); break;
    case 2: pageForecast(); break;''', '''    case 0: pageClock(tm, timeOk); break;
    case 1: pageDashboard(tm, timeOk); break;
    case 2: pageAqi(); break;''', ns)
    c = must(c, '''  if (holdR > 1) {''', '''  if (tabT > 0) {                                   // tab name pops up when switching
    tabT -= dt;
    static const char* TABS[] = {"TIME", "WEATHER", "AIR QUALITY"};
    int w = strlen(TABS[page]) * 6 + 16;
    cv.fillRoundRect((W - w) / 2, 112, w, 14, 7, C_BLACK); cv.drawRoundRect((W - w) / 2, 112, w, 14, 7, C_YELLOW);
    centerText(TABS[page], 115, 1, C_YELLOW);
    for (int i = 0; i < 3; i++) cv.fillCircle(W / 2 - 8 + i * 8, 108, i == page ? 2 : 1, i == page ? C_YELLOW : C_TEXT2);
  }
  if (holdR > 1) {''', ns)
    # TIME tab: analog clock + big digital time + full date (AQI moved to its own tab)
    c = must(c, '''    char b[16];
    snprintf(b, sizeof b, "%02d:%02d", tm.tm_hour, tm.tm_min); drawNum(b, 99, 30, 14, C_WHITE);
    snprintf(b, sizeof b, "%s %d", DOW[tm.tm_wday], tm.tm_mday); shadowText(b, 102, 48, 1, C_TEXT2);
  }
  aqiBadge(98, 4, 60);
  if (wx.aqiValid) { char b[16]; snprintf(b, sizeof b, "PM2.5 %d", (int)lroundf(wx.pm25)); shadowText(b, 100, 58, 1, C_TEXT2); }
  if (wx.valid) {''', '''    static const char* DAYF[] = {"Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday"};
    char b[16];
    snprintf(b, sizeof b, "%02d:%02d", tm.tm_hour, tm.tm_min); float tw = drawNum(b, 98, 6, 14, C_WHITE);
    snprintf(b, sizeof b, "%02d", tm.tm_sec); shadowText(b, 98 + (int)tw - 10, 23, 1, C_TEXT2);
    uint16_t card = mix565(skyTop, C_BLACK, 0.45f);
    cv.fillRoundRect(97, 34, 60, 46, 6, card);
    cv.fillRoundRect(97, 34, 60, 12, 6, rgb(230, 70, 60)); cv.fillRect(97, 40, 60, 6, rgb(230, 70, 60));   // calendar header
    centerTextIn(DAYF[tm.tm_wday], 97, 60, 37, C_WHITE);
    snprintf(b, sizeof b, "%d", tm.tm_mday);
    float dw = drawNum(b, 0, -100, 18, C_WHITE, false);            // measure, then draw centred
    drawNum(b, 127 - dw / 2, 49, 18, C_WHITE);
    snprintf(b, sizeof b, "%s %d", MON[tm.tm_mon], tm.tm_year + 1900);
    centerTextIn(b, 97, 60, 70, C_TEXT2);
  } else drawNum("--:--", 98, 6, 14, C_WHITE);
  if (wx.valid) {''', ns)
    c = must(c, "void pageForecast() {", r'''void centerTextIn(const char* s, int x, int w, int y, uint16_t c) { cv.setTextSize(1); shadowText(s, x + (w - (int)strlen(s) * 6) / 2, y, 1, c); }

// AQI tab: colour gauge with a smooth needle, label, PM2.5 + PM10 cards
void pageAqi() {
  centerText("AIR QUALITY", 3, 1, C_WHITE);
  if (strlen(place)) centerText(place, 13, 1, C_TEXT2);
  if (!wx.aqiValid) { centerText("Getting AQI...", 64, 1, C_WHITE); return; }
  const float cx = 80, cy = 78, r = 46;
  struct Band { int hi; uint16_t c; } bands[] = {{50, rgb(60, 200, 90)}, {100, rgb(250, 220, 60)}, {150, rgb(255, 140, 40)},
                                                 {200, rgb(230, 50, 50)}, {300, rgb(150, 60, 170)}, {400, rgb(120, 20, 40)}};
  auto angOf = [](float v) { return PI + PI * constrain(v, 0.0f, 400.0f) / 400.0f; };
  int lo = 0;
  for (auto& b : bands) {                                         // coloured arc
    for (float v = lo; v < b.hi; v += 4) {
      float a0 = angOf(v), a1 = angOf(fminf(v + 4.5f, b.hi));
      aaLine(cx + cosf(a0) * r, cy + sinf(a0) * r, cx + cosf(a1) * r, cy + sinf(a1) * r, 3.2f, b.c);
    }
    lo = b.hi;
  }
  static float shown = 0;
  shown += (wx.aqi - shown) * 0.08f;                              // needle eases to the value
  float a = angOf(shown);
  aaLine(cx + 1.5f, cy + 1.5f, cx + cosf(a) * (r - 9) + 1.5f, cy + sinf(a) * (r - 9) + 1.5f, 1.4f, C_BLACK, 90);
  aaLine(cx, cy, cx + cosf(a) * (r - 9), cy + sinf(a) * (r - 9), 1.4f, C_WHITE);
  aaDisc(cx, cy, 4, aqiColor(wx.aqi)); aaDisc(cx, cy, 1.5f, C_WHITE);
  char b[16]; snprintf(b, sizeof b, "%d", (int)lroundf(shown));
  float w = drawNum(b, 0, -100, 18, C_WHITE, false);
  drawNum(b, cx - w / 2, cy - 30, 18, C_WHITE);
  bool pulse = wx.aqi > 150 && fmodf(T, 1.2f) < 0.15f;
  centerText(aqiLabel(wx.aqi), cy + 6, 1, pulse ? C_WHITE : aqiColor(wx.aqi));
  uint16_t card = mix565(skyBot, C_BLACK, 0.45f);
  cv.fillRoundRect(6, 100, 70, 24, 5, card); cv.fillRoundRect(84, 100, 70, 24, 5, card);
  cv.setTextColor(C_TEXT2); cv.setCursor(12, 103); cv.print("PM2.5"); cv.setCursor(90, 103); cv.print("PM10");
  snprintf(b, sizeof b, "%d ug/m3", (int)lroundf(wx.pm25)); shadowText(b, 12, 113, 1, C_WHITE);
  snprintf(b, sizeof b, "%d ug/m3", (int)lroundf(wx.pm10)); shadowText(b, 90, 113, 1, C_WHITE);
}

void pageForecast() {''', ns)
    return c

def spotify(c, ns):
    c = must(c, '  wm.autoConnect("Pixel-Spotify");', '  if (WiFi.status() != WL_CONNECTED) wm.autoConnect("Pixel-Spotify");   // the hub is usually connected already', ns)
    c = must(c, "  for (;;) {\n", "  for (;;) {\n    if (!hubSpotifyActive) { vTaskDelay(300); continue; }   // idle while another app is open\n    static uint32_t hb = 0; if (millis() - hb > 5000) { hb = millis(); Serial.printf(\"[spotify] net alive, status %d, heap %u, largest %u\\n\", netStatus, ESP.getFreeHeap(), ESP.getMaxAllocHeap()); }\n", ns)
    # memory: the hub has ~30 KB less free heap than the standalone sketch, and TLS needs ~45 KB+.
    # blur scratch -> the shared frame buffer (drawBg repaints all of it right after), smaller net stack
    c = must(c, "  blurR = (uint8_t*)malloc(ART * ART); blurG = (uint8_t*)malloc(ART * ART); blurB = (uint8_t*)malloc(ART * ART); blurTmp = (uint8_t*)malloc(ART * ART);",
             "  blurR = (uint8_t*)gFrame; blurG = blurR + ART * ART; blurB = blurG + ART * ART; blurTmp = blurB + ART * ART;   // scratch inside the frame buffer", ns)
    c = must(c, 'xTaskCreatePinnedToCore(netTask, "spotify-net", 16384,', 'xTaskCreatePinnedToCore(netTask, "spotify-net", 10240,', ns)
    c = must(c, "  if (body && code > 0) *body = http.getString();", "  if (code < 0) { char e[100] = \"\"; client.lastError(e, sizeof e); Serial.printf(\"[spotify] %s failed: %d %s (tls: %s) heap %u blk %u\\n\", method, code, http.errorToString(code).c_str(), e, ESP.getFreeHeap(), ESP.getMaxAllocHeap()); }\n  if (body && code > 0) *body = http.getString();", ns)
    c = must(c, "HTTPClient http; http.setTimeout(5000);", "HTTPClient http; http.setTimeout(8000); http.setConnectTimeout(20000);   // slow hotspots can take 10 s+ to reach Spotify", ns)
    return c

def aquarium(c, ns):
    return must(c, "  tft.setRotation(0);   // portrait 128x160", "  tft.setRotation(0);   // portrait 128x160 (the hub also sets this on every entry)", ns)

def spaceship(c, ns):   # fewer particles in the hub: leaves RAM for Spotify's secure connection
    return must(c, "NPART = 260", "NPART = 130", ns)
def breaker(c, ns):
    return must(c, "Part parts[300];", "Part parts[150];", ns)

APPS = [("app_weather", "weather_station/weather_station.ino", weather),
        ("app_spotify", "spotify/spotify.ino", spotify),
        ("app_spaceship", "spaceship/spaceship.ino", spaceship),
        ("app_breaker", "breaker/breaker.ino", breaker),
        ("app_sleeping", "sleeping/sleeping.ino", None),
        ("app_aquarium", "aquarium/aquarium.ino", aquarium),
        ("app_coolface", "cool_face/cool_face.ino", None)]

tmp = tempfile.mkdtemp()
for ns, src, patch in APPS:
    code = open(os.path.join(ROOT, src)).read()
    code = common(code, ns)
    if patch: code = patch(code, ns)
    d = os.path.join(tmp, ns); os.makedirs(d)
    open(os.path.join(d, ns + ".ino"), "w").write(code)
    for extra in ("secrets.h",):
        p = os.path.join(os.path.dirname(os.path.join(ROOT, src)), extra)
        if os.path.exists(p): shutil.copy(p, d)
    open(os.path.join(d, "hub.h"), "w").write("")
    pre = subprocess.run([CLI, "compile", "--preprocess", "--fqbn", "esp32:esp32:esp32", d], capture_output=True, text=True)
    assert pre.returncode == 0, pre.stderr
    body = pre.stdout
    includes = re.findall(r'^#include\s*[<"][^>"]+[>"].*$', body, re.M)
    body = re.sub(r'^#include\s*[<"][^>"]+[>"].*$\n?', "", body, flags=re.M)
    body = re.sub(r"^#line .*$\n?", "", body, flags=re.M)                # errors point into this .cpp
    out = "// GENERATED by build_hub.py from ../%s - edit the original, then re-run the script.\n" % src
    out += "\n".join(dict.fromkeys(includes)) + "\nnamespace %s {\n%s\n}  // namespace %s\n" % (ns, body, ns)
    open(os.path.join(HERE, ns + ".cpp"), "w").write(out)
    print("wrote", ns + ".cpp")
shutil.rmtree(tmp)
