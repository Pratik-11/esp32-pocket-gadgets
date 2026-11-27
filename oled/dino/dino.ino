/*
  Dino Runner - ESP32-C3 + 0.96" SSD1306 OLED (I2C, 128x64) + 2x TTP223 touch

  WIRING (ESP32-C3 SuperMini pin numbers = GPIO numbers)
    OLED   VCC -> 3V3     GND -> GND     SDA -> GPIO8    SCL -> GPIO9
    TOUCH1 (JUMP)  VCC -> 3V3   GND -> GND   SIG -> GPIO3
    TOUCH2 (DUCK)  VCC -> 3V3   GND -> GND   SIG -> GPIO4

  CONTROLS
    JUMP : tap = small hop, hold = full jump
    DUCK : on ground = duck under birds, in air = fast fall

  LIBRARIES (Arduino Library Manager): "Adafruit SSD1306" + "Adafruit GFX Library"
  BOARD: "ESP32C3 Dev Module", USB CDC On Boot: Enabled
*/
#include <Wire.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>
#include <Preferences.h>

// ---------- pins / hardware ----------
#define SDA_PIN   8
#define SCL_PIN   9
#define PIN_JUMP  3
#define PIN_DUCK  4
#define TOUCH_ON  HIGH      // TTP223 default. Set LOW if your module's "A" pad is jumpered.
#define OLED_ADDR 0x3C      // some modules are 0x3D
#define I2C_HZ    800000UL  // smooth ~60fps. If screen glitches, drop to 400000UL

// ---------- tuning knobs ----------
const int   W = 128, H = 64, GROUND = 60, DINO_X = 8;
const float GRAV = 800, JUMP_V = 258;             // ~42px jump (screen top) + floaty: 0.65 s in the air
const float START_SPEED = 70, MAX_SPEED = 145, SPEED_GAIN = 0.05f;  // easier: slower start, slower speed-up  // px/s

Adafruit_SSD1306 oled(W, H, &Wire, -1, I2C_HZ, I2C_HZ);
struct Box { int x, y, w, h; };  // must sit above the first function (Arduino auto-prototypes)
Preferences prefs;

// ---------- sprites ('#' = pixel, edit freely) ----------
const char* const DINO_BODY[] = {
  "..........########..",
  "..........##.#####..",
  "..........########..",
  "..........########..",
  "..........####......",
  "..........######....",
  "#........####.......",
  "#.......#####.......",
  "##.....#######......",
  "###...#####.#.......",
  "###########.........",
  ".##########.........",
  "..#########.........",
  "...#######..........",
  "....#####...........",
};
const char* const LEGS_STAND[] = {
  "....##.##...........",
  "....#...#...........",
  "....#...#...........",
  "....##..##..........",
};
const char* const LEGS_RUN_A[] = {
  "....##.##...........",
  "....#...##..........",
  "....#...............",
  "....##..............",
};
const char* const LEGS_RUN_B[] = {
  "....##.##...........",
  "...##...#...........",
  "........#...........",
  "........##..........",
};
const char* const DUCK_BODY[] = {
  "................#########.",
  "#..............##.#######.",
  "##..#####################.",
  "#########################.",
  ".###############.###......",
  "..##############..........",
  "...###########............",
};
const char* const DUCK_LEGS_A[] = {
  "....##..##................",
  "....#....##...............",
  "....##....................",
};
const char* const DUCK_LEGS_B[] = {
  "....##..##................",
  "...##....#................",
  ".........##...............",
};
const char* const BIRD_UP[] = {
  "......#.........",
  "......##........",
  "..#...###.......",
  ".###..####......",
  "################",
  "....###########.",
  ".....#######....",
  "................",
  "................",
  "................",
};
const char* const BIRD_DOWN[] = {
  "................",
  "................",
  "..#.............",
  ".###............",
  "################",
  "....###########.",
  ".....#######....",
  "......###.......",
  "......##........",
  "......#.........",
};
const char* const CLOUD[] = {
  "....#####....",
  "..##.....##..",
  ".#.........#.",
  "#############",
};

#define SPR(a, x, y) spr(a, sizeof(a) / sizeof(*a), x, y)
void spr(const char* const* s, int rows, int x, int y) {
  for (int r = 0; r < rows; r++)
    for (int c = 0; s[r][c]; c++)
      if (s[r][c] == '#') oled.drawPixel(x + c, y + r, SSD1306_WHITE);
}

// ---------- game state ----------
enum State { START, PLAY, OVER } state = START;
enum { CACTUS_S, CACTUS_L, CACTUS_2, BIRD };
struct Obs { float x; uint8_t type; int8_t y; bool on; } obs[4];

float speed, score, jumpH, vy, legDist, nextSpawn, flashT, animT, overT;
bool ducking, night, armed;
uint32_t hi, lastUs;
int lastHundred;
float cloudX[3]; int cloudY[3];
float pebX[10];  uint8_t pebY[10], pebW[10];

bool touched(int pin) { return digitalRead(pin) == TOUCH_ON; }
bool hit(Box a, Box b) { return a.x < b.x + b.w && b.x < a.x + a.w && a.y < b.y + b.h && b.y < a.y + a.h; }
int  dinoTop() { return ducking ? GROUND - 9 : GROUND - 18 - (int)jumpH; }
int  cactusH(uint8_t t) { return t == CACTUS_L ? 20 : 14; }

void center(const char* s, int y) { oled.setCursor((W - (int)strlen(s) * 6) / 2, y); oled.print(s); }

void reset() {
  speed = START_SPEED; score = jumpH = vy = legDist = flashT = 0;
  nextSpawn = 60; ducking = false; lastHundred = 0;
  for (auto& o : obs) o.on = false;
  night = false; oled.invertDisplay(false);
}

void spawn() {
  for (auto& o : obs) if (!o.on) {
    o.on = true; o.x = W + 2;
    int r = random(100);
    if (score > 200 && r < 25) {
      static const int8_t ys[] = {GROUND - 13, GROUND - 20, GROUND - 32};  // jump / duck / ignore
      o.type = BIRD; o.y = ys[random(3)];
    } else {
      o.type = r < 55 ? CACTUS_S : r < 80 ? CACTUS_L : CACTUS_2;
    }
    // ponytail: gap = jump airtime (~0.5s) * speed + slack. Lower 0.6f to make it harder.
    nextSpawn = speed * 0.8f + 45 + random(0, 70);   // more room between obstacles
    return;
  }
}

// ---------- update ----------
void update(float dt, bool j, bool d) {
  bool onGround = jumpH <= 0;
  if (onGround && j) { vy = JUMP_V; onGround = false; }
  ducking = d && onGround;
  if (!onGround) {
    float g = GRAV;
    if (d) g *= 3;                    // fast fall
    else if (!j && vy > 0) g *= 1.6f; // released early -> shorter hop (gentle)
    vy -= g * dt; jumpH += vy * dt;
    if (jumpH <= 0) { jumpH = 0; vy = 0; }
  }

  float dx = speed * dt;
  score += dx * 0.12f;
  speed = min(MAX_SPEED, START_SPEED + score * SPEED_GAIN);
  legDist += dx;

  for (auto& o : obs) if (o.on && (o.x -= dx) < -22) o.on = false;
  if ((nextSpawn -= dx) <= 0) spawn();

  for (int i = 0; i < 3; i++)
    if ((cloudX[i] -= dx * 0.2f) < -14) { cloudX[i] = W + random(0, 60); cloudY[i] = random(10, 28); }
  for (int i = 0; i < 10; i++)
    if ((pebX[i] -= dx) < -3) { pebX[i] += W + random(3, 20); pebY[i] = GROUND + 1 + random(3); pebW[i] = 1 + random(3); }

  int h = (int)score / 100;
  if (h > lastHundred) { lastHundred = h; flashT = 0.9f; }
  if (flashT > 0) flashT -= dt;
  bool n = ((int)score / 700) & 1;   // day/night swap every 700 pts
  if (n != night) { night = n; oled.invertDisplay(n); }

  // collision (boxes slightly smaller than sprites = fair)
  int ty = dinoTop();
  Box a = ducking ? Box{DINO_X, ty + 1, 25, 8} : Box{DINO_X + 10, ty, 8, 6};
  Box b = ducking ? Box{0, 0, 0, 0}            : Box{DINO_X + 3, ty + 7, 10, 10};   // forgiving body box
  for (auto& o : obs) if (o.on) {
    int x = (int)o.x;
    Box c = o.type == BIRD     ? Box{x, o.y + 3, 16, 4}
          : o.type == CACTUS_2 ? Box{x + 1, GROUND - 13, 17, 14}
          :                      Box{x + 1, GROUND - cactusH(o.type) + 1, 8, cactusH(o.type)};
    if (hit(a, c) || hit(b, c)) {
      state = OVER; overT = 0; armed = false; ducking = false;
      if ((uint32_t)score > hi) { hi = score; prefs.putUInt("hi", hi); }
      return;
    }
  }
}

// ---------- draw ----------
void cactus(int x, int h) {
  int y = GROUND - h + 1;
  oled.fillRoundRect(x + 3, y, 4, h, 2, SSD1306_WHITE);              // trunk
  oled.fillRoundRect(x, y + 2, 2, h / 2 - 1, 1, SSD1306_WHITE);      // left arm
  oled.fillRect(x, y + h / 2, 4, 2, SSD1306_WHITE);
  oled.fillRoundRect(x + 8, y + 4, 2, h / 2 - 2, 1, SSD1306_WHITE);  // right arm
  oled.fillRect(x + 6, y + h / 2 + 1, 4, 2, SSD1306_WHITE);
}

void draw() {
  oled.clearDisplay();

  for (int i = 0; i < 3; i++) SPR(CLOUD, (int)cloudX[i], cloudY[i]);
  oled.drawFastHLine(0, GROUND, W, SSD1306_WHITE);
  for (int i = 0; i < 10; i++) oled.drawFastHLine((int)pebX[i], pebY[i], pebW[i], SSD1306_WHITE);

  bool flap = ((int)(animT / 0.15f)) & 1;
  for (auto& o : obs) if (o.on) {
    int x = (int)o.x;
    if (o.type == BIRD) { if (flap) SPR(BIRD_UP, x, o.y); else SPR(BIRD_DOWN, x, o.y); }
    else if (o.type == CACTUS_2) { cactus(x, 14); cactus(x + 9, 11); }
    else cactus(x, cactusH(o.type));
  }

  // dino: leg cadence tied to distance so feet match ground speed
  int ty = dinoTop();
  bool stepB = ((int)(legDist / 7)) & 1;
  if (ducking) {
    SPR(DUCK_BODY, DINO_X, ty);
    if (stepB) SPR(DUCK_LEGS_B, DINO_X, ty + 7); else SPR(DUCK_LEGS_A, DINO_X, ty + 7);
  } else {
    SPR(DINO_BODY, DINO_X, ty);
    if (state != PLAY || jumpH > 0) SPR(LEGS_STAND, DINO_X, ty + 15);
    else if (stepB) SPR(LEGS_RUN_B, DINO_X, ty + 15);
    else SPR(LEGS_RUN_A, DINO_X, ty + 15);
    if (state == OVER) {                       // X_X eye
      oled.fillRect(DINO_X + 11, ty, 3, 3, SSD1306_BLACK);
      oled.drawLine(DINO_X + 11, ty, DINO_X + 13, ty + 2, SSD1306_WHITE);
      oled.drawLine(DINO_X + 13, ty, DINO_X + 11, ty + 2, SSD1306_WHITE);
    } else if (state == START && fmodf(animT, 3.0f) < 0.15f) {
      oled.drawPixel(DINO_X + 12, ty + 1, SSD1306_WHITE);  // blink
    }
  }

  // score (blinks on every 100)
  char buf[24];
  oled.setTextSize(1);
  if (hi) { snprintf(buf, sizeof buf, "HI %05lu", (unsigned long)hi); oled.setCursor(W - 84, 0); oled.print(buf); }
  if (!(flashT > 0 && fmodf(flashT, 0.3f) < 0.15f)) {
    snprintf(buf, sizeof buf, "%05lu", (unsigned long)score); oled.setCursor(W - 30, 0); oled.print(buf);
  }

  if (state == START) {
    if (fmodf(animT, 1.0f) < 0.7f) center("TOUCH TO START", 22);
  } else if (state == OVER) {
    oled.fillRect(30, 16, 68, 22, SSD1306_BLACK);
    center("GAME OVER", 18);
    if (armed) center("touch=retry", 28);
  }
  oled.display();
}

// ---------- main ----------
void setup() {
  pinMode(PIN_JUMP, INPUT);
  pinMode(PIN_DUCK, INPUT);
  Wire.begin(SDA_PIN, SCL_PIN);
  if (!oled.begin(SSD1306_SWITCHCAPVCC, OLED_ADDR, true, false)) {
    for (;;) delay(1000);  // OLED not found: check wiring / OLED_ADDR
  }
  oled.setTextColor(SSD1306_WHITE);
  prefs.begin("dino", false);
  hi = prefs.getUInt("hi", 0);
  randomSeed(esp_random());
  for (int i = 0; i < 3; i++) { cloudX[i] = 20 + i * 45 + random(20); cloudY[i] = random(10, 28); }
  for (int i = 0; i < 10; i++) { pebX[i] = random(W); pebY[i] = GROUND + 1 + random(3); pebW[i] = 1 + random(3); }
  reset();
  lastUs = micros();
}

void loop() {
  uint32_t now = micros();
  float dt = (now - lastUs) / 1e6f;
  lastUs = now;
  if (dt > 0.05f) dt = 0.05f;   // avoid tunnelling through cacti after a hiccup
  animT += dt;

  bool j = touched(PIN_JUMP), d = touched(PIN_DUCK);
  switch (state) {
    case START:
      if (j || d) { reset(); state = PLAY; }
      break;
    case PLAY:
      update(dt, j, d);
      break;
    case OVER:
      overT += dt;
      if (overT > 0.5f && !j && !d) armed = true;   // must release first: no accidental restart
      if (armed && (j || d)) { reset(); state = PLAY; }
      break;
  }
  draw();
}
