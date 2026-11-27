# How it works

A tour of the ideas behind the code, for anyone who wants to understand or extend it.
For building and wiring, see the [README](README.md).

---

## 1. Drawing a frame (colour TFT)

The ST7735 is driven over SPI. Drawing shapes straight onto the panel causes flicker, because
you see each shape appear one by one. So every TFT app does this instead:

1. **Draw into RAM.** A `GFXcanvas16` holds a full 160×128 picture in RGB565: 40 KB, one `uint16_t` per pixel.
2. **Push it in one go.** `tft.drawRGBBitmap(0, 0, buffer, 160, 128)` sends the finished frame over SPI at 27 MHz.

The canvas is a tiny subclass that lets the buffer be attached later:

```cpp
struct Canvas : GFXcanvas16 {
  Canvas() : GFXcanvas16(W, H, false) {}       // false = don't allocate yet
  void attach(uint16_t* b) { buffer = b; }
};
```

The buffer is `malloc`'d in `setup()`. Allocating 40 KB in a global constructor runs before the
ESP32 heap is fully up and crashes at boot.

### Anti-aliasing on a 16-bit buffer

Adafruit GFX draws hard-edged pixels. The apps add a few small helpers that blend instead:

- **`blendPx(x, y, colour, alpha)`** mixes a colour into the existing pixel per channel (5/6/5 bits).
- **`aaLine(x0, y0, x1, y1, r, colour)`** treats a line as a *capsule*. For every pixel near it, it
  finds the distance `d` to the segment and uses `r + 0.5 − d` (clamped to 0..1) as coverage.
  A disc is just a zero-length line, so `aaDisc` comes for free.
- **`aaEllipse`** uses the same idea with a normalised radius.
- **`addPx`** is additive blending, used for glows, light rays and sparks.

### Smooth text

Built-in fonts look jagged when scaled. `aaText()` renders a FreeSansBold 12 pt string into a 1-bit
`GFXcanvas1` at 2× size, then shrinks it 2×2. Each output pixel's alpha is "how many of the 4
source pixels were set", which gives cheap, good-looking anti-aliased text.

### Dithering

RGB565 has only 32 levels of red and blue, so a smooth sky gradient shows visible bands.
`dith(r, g, b, x, y)` adds a 4×4 **Bayer matrix** offset before cutting the colour down to 16 bits.
The bands turn into a fine, even pattern the eye blends back into a smooth gradient.

### Animation timing

Every loop measures `dt` (seconds since the last frame, capped at 50 ms), and everything moves by
`dt`, so speed doesn't depend on frame rate. Values ease towards targets with
`x += (target − x) · (1 − e^(−k·dt))`, which is smooth and frame-rate independent.
Choreographed animations (Sleeping, Cool Face, the faces) are timelines: a timer picks the current
"scene", and each scene sets targets for eyes, brows, mouth and pose.

---

## 2. The hub firmwares

Both gadgets have a hub: one firmware holding many apps behind a menu. Every app is also a
standalone sketch, which is easier to develop and test.

### One source, two builds

`tft/pixel_hub/build_hub.py` and `oled/moni_dashboard/build_apps.py` turn each standalone sketch
into an `app_<name>.cpp`:

1. **Run Arduino's preprocessor** (`arduino-cli compile --preprocess`) on the TFT sketches. This adds
   the function prototypes Arduino normally inserts for you, so the result is valid plain C++.
   The OLED script wraps its sketches directly, since they need no prototypes.
2. **Move the `#include` lines to the top,** then wrap everything else in `namespace app_<name> { … }`.
   Each app's `setup()` and `loop()` become `app_x::setup()` and `app_x::loop()`, and identical
   global names in different apps (`T`, `cv`, `prefs`…) no longer clash.
3. **Apply checked patches.** Each one is an exact string replacement that **fails the build if the
   target text isn't found**, so an edited original can never silently produce a broken hub.

| Patch | Why |
|---|---|
| Share the display and frame buffer | Each app's `Adafruit_ST7735 tft(...)` becomes a reference to the hub's single `gTft`; `cv.attach(malloc(...))` becomes `cv.attach(gFrame)` |
| Share the text canvas | One `gBig` replaces a copy in every app, saving RAM |
| Weather | Touch 1 is reserved for the menu; Touch 2 switches tabs; adds the TIME and AQI tabs |
| Spotify | Skips the Wi-Fi portal if already connected; network task idles unless Spotify is open; blur scratch memory lives inside the frame buffer |
| Spaceship, Breaker | Smaller particle pools, to save RAM |

### App lifecycle

The hub keeps a table: name, setup, loop, screen rotation, and whether auto-off is allowed.

- **Opening an app** shows a short splash card, sets the rotation (the Aquarium is portrait), and
  calls `setup()` **only the first time**. Coming back resumes where you left off. Games pause
  naturally, because `dt` is capped.
- **Running** means calling the app's `loop()` each frame. The hub checks the touch pads first:
  holding both for 1.5 s returns to the menu.

### Memory budget (ESP32, no PSRAM)

| What | Approximate size |
|---|---|
| Wi-Fi stack | ~50 KB |
| Frame buffer | 40 KB |
| Spotify's art, cover and background buffers | ~40 KB |
| Spotify network task stack | 10 KB |
| **A TLS (HTTPS) session** | **~35–45 KB, contiguous** |

The first version of the hub left about 83 KB free and Spotify's login failed with a TLS error.
Sharing buffers and trimming particle pools brought it to about 99 KB, the same as the standalone
sketch, and login worked. The hub prints `heap` and `largest` free block every 5 s on the serial
monitor for exactly this reason.

---

## 3. Networking (Pixel Hub)

- **Wi-Fi setup.** [WiFiManager](https://github.com/tzapu/WiFiManager) tries the saved network.
  If that fails, it opens an access point (`Pixel-Weather`) with a captive page to pick a network
  and type a city. The connect timeout is short (8 s), so a stale saved network doesn't hang the boot.
- **Weather.** Open-Meteo is called in three steps: geocode the city name to latitude/longitude,
  get the forecast, get air quality. Results are parsed with ArduinoJson and refreshed every
  10 minutes. The time zone offset from the forecast feeds `configTime()`, so NTP shows local time.
- **Smooth clock.** The analog clock reads `gettimeofday()` for both whole and fractional seconds.
  Mixing `time()` with `millis()` made the second hand jump backwards once a second.
- **Spotify.** It runs on a FreeRTOS task pinned to **core 0**, while drawing stays on core 1:
  - Refreshes the access token with the stored refresh token.
  - Polls `/me/player/currently-playing` about once a second.
  - Downloads the album JPEG (over plain HTTP: the CDN's certificate chain was unreliable on the
    ESP32) and decodes it with TJpg_Decoder.
  - A mutex guards the data shared with the UI.
  - Every request uses a fresh `WiFiClientSecure` and `HTTPClient`, because reused objects
    returned empty bodies on this core version.

---

## 4. Sleep and wake

When nothing has moved or been touched for `IDLE_MIN` minutes:

1. Fade the current frame to black, cancelling if anything moves.
2. Put the MPU6050 into low-power cycle mode with its **motion interrupt** armed: high-pass filter,
   threshold `WAKE_THR`, latched active-high INT pin.
3. Send the panel `DISPOFF` + `SLPIN`, switch the backlight GPIO low, and hold that pin low through deep sleep.
4. `esp_sleep_enable_ext1_wakeup()` on GPIO32 | GPIO33 | GPIO34 (touch pads and MPU INT), then `esp_deep_sleep_start()`.

Waking is a normal reboot. `setup()` puts the MPU back into normal mode and clears the interrupt.

---

## 5. Motion

- **Tilt to flow (Aquarium).** At boot the MPU6050's resting reading is averaged as "flat".
  Tilt is the difference from that, low-pass filtered. The sideways component drives a water
  current that pushes fish, bubbles, plankton and kelp.
- **Real water level.** The surface line is drawn at the **actual tilt angle** (`asin` of the
  sideways g), through a damped spring for slosh. Water stays level with the real world while the
  screen rotates around it. The boat sits on that surface and takes its slope, so it rolls exactly
  as much as you tilt.
- **Shake** is detected from total acceleration minus 1 g, or a gyro spike. It scatters fish and kicks up sand.
- **Tilt Balls** feeds the tilt straight into gravity for 50–150 balls, with circle-circle
  collisions solved over 3 sub-steps per frame for stable stacking.

---

## 6. The OLED gadget (moni)

The SSD1306 is 1-bit and 128×64, so the style is different:

- **No anti-aliasing.** Clarity comes from clean geometry. The `moni` logo is built from rounded
  rectangles with even 5 px strokes, not a scaled bitmap font.
- **Particle splash.** The logo is drawn once off-screen and every lit pixel becomes a particle.
  Particles fly in from a ring outside the screen, each with a delay based on its x position.
  After landing, the crisp logo replaces them and the "o" becomes an eye.
- **Buttons.** Each button goes from its GPIO to GND with the internal pull-up enabled, so
  "pressed" reads `LOW`. The dashboard's build script rewrites `TOUCH_ON HIGH → LOW` and
  `INPUT → INPUT_PULLUP` in every app, so the originals still work with TTP223 touch pads.
- **Battery %.** A 1:2 divider on GPIO0, read with `analogReadMilliVolts()` and smoothed;
  3.3 V maps to 0 % and 4.2 V to 100 %.
- **No FPU.** The ESP32-C3 has no floating-point unit, so heavy maths (sine tables, sprite
  rotations) is precomputed where it matters.

---

## 7. Game feel

The games use small, classic tricks:

- **Easier jumps:** variable jump height (releasing early increases gravity) and slightly smaller-than-sprite hitboxes.
- **Impact:** hit-stop (a few frozen frames on impact), screen shake that decays, flashes and rings.
- **Fair difficulty:** obstacle spacing scales with speed, so it's always physically possible to clear.
- **High scores** saved in flash with `Preferences`.
