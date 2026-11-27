# ESP32 Pixel Lab

Two pocket gadgets built on cheap ESP32 boards and tiny screens. Each runs a menu of games,
animations and live-data apps, all hand-drawn in code: no image files, no game engine.

| | **Pixel Hub** | **moni** |
|---|---|---|
| Board | ESP32 DevKit | ESP32-C3 SuperMini |
| Screen | 1.8" ST7735 colour TFT (160×128) | 0.96" SSD1306 OLED (128×64, monochrome) |
| Input | 2 × TTP223 touch pads + MPU6050 motion sensor | 2 × tactile buttons |
| Power | Li-ion + TP4056 + boost + slide switch, deep-sleep auto-off | Li-ion + TP4056, battery % in the menu |
| Code | [`tft/pixel_hub`](tft/pixel_hub) | [`oled/moni_dashboard`](oled/moni_dashboard) |

---

## Pixel Hub (colour TFT)

It boots to a weather station, and a menu opens everything else:

| App | What it does |
|---|---|
| **Weather** | Three tabs: an anti-aliased analog clock with a calendar card, current weather with a 3-day forecast, and an AQI gauge (PM2.5 / PM10). Data from [Open-Meteo](https://open-meteo.com) (free, no API key), time from NTP |
| **Spotify** | Now-playing card: album art, a blurred cover background, progress bar, next / play-pause from the touch pads |
| **Spaceship** | STARFALL, a side-scrolling shooter with particles, screen shake and a saved high score |
| **Breaker** | NEON BRICKS, a brick breaker with power-ups, multi-ball, lasers and glow trails |
| **Sleeping** | An office power-nap animation with a 10-minute timer and alarm |
| **Aquarium** | Portrait fish tank: fish, a turtle, swaying kelp, caustics. Tilt the device and the water and boat follow the MPU6050 |
| **Cool Face** | An animated character: smirk, sunglasses drop, laugh, headphones, surprise, wink |

**Auto-off:**
- After 3 minutes with no movement and no touch, the screen fades and the ESP32 deep-sleeps.
- Moving it (MPU6050 motion interrupt) or touching a pad wakes it.
- Spotify, Sleeping and Cool Face stay awake while open.

**Controls:**
- **Home:** Touch 2 switches tabs; Touch 1 opens the menu.
- **Menu:** Touch 1 moves down; Touch 2 opens.
- **Inside an app:** hold both pads for 1.5 s to go back.

Full wiring, including the battery and slide switch: [`tft/pixel_hub/POWER.md`](tft/pixel_hub/POWER.md).

## moni (OLED)

Opens with a hand-drawn logo assembled from particles, then a menu:

- **Games:** Flappy (Sky Hop), Dino, Snake.
- **Animations:** Eye Roll, Puppy, Studying, Frustration, Travel, Animation (a demoscene show), Shiva (Tandav), Ramayan.

**Controls:** Button 1 = next, Button 2 = open, hold both = back to the menu.

**Wiring:**
- OLED: SDA → GPIO8, SCL → GPIO9.
- Buttons: GPIO3 and GPIO4, each to GND (internal pull-ups, no resistors).
- Battery %: battery+ → 100 kΩ → GPIO0 → 100 kΩ → GND.

---

## Repository layout

```
tft/                     ESP32 DevKit + 1.8" colour TFT
  pixel_hub/             ← the all-in-one firmware (menu + every app below)
  weather_station/       standalone versions of each app: handy for hacking on one at a time
  spotify/               (+ get_refresh_token.py and SPOTIFY_SETUP.md)
  spaceship/  breaker/  sleeping/  aquarium/  cool_face/
  tilt_balls/            motion-sensor ball-pit physics demo
  cosmic/                first TFT test: a space animation (+ wiring notes)
oled/                    ESP32-C3 + 0.96" OLED
  moni_dashboard/        ← the all-in-one firmware (menu + every sketch below)
  flappy/  dino/  snake/  puppy/  faces/  studying/  frustration/  travel/
  animation/  shiva/  ramayan/  sleepless/
archive/                 earlier drafts and experiments, kept for reference
```

## How the "hub" firmwares work

Every app started life as a standalone sketch. Instead of maintaining two copies, a small build
script wraps each sketch into its own C++ namespace and generates `app_*.cpp` files that the hub
compiles in:

- [`tft/pixel_hub/build_hub.py`](tft/pixel_hub/build_hub.py) and [`oled/moni_dashboard/build_apps.py`](oled/moni_dashboard/build_apps.py)
- Each app's `setup()` / `loop()` become `app_x::setup()` / `app_x::loop()`, so names never clash.
- All apps share one display object and one 160×128 frame buffer (40 KB) instead of allocating their own.
- Hub-only tweaks are applied as checked string patches: the script fails loudly if an original sketch changed underneath it. Examples: the weather tabs, smaller particle pools, and keeping Spotify's network task idle while another app is open.

Edit the original sketch, re-run the script, and upload the hub.

## Rendering notes

The TFT apps draw into an off-screen `GFXcanvas16` and push one full frame per loop over SPI,
which avoids flicker. On top of Adafruit GFX they use a few tiny helpers:

- **Anti-aliased lines, discs and ellipses:** distance-based coverage blended into the 16-bit buffer.
- **Smooth text:** a 12 pt font rendered at 2× into a 1-bit canvas, then downsampled 2×2.
- **4×4 Bayer dithering** on gradients, so skies and backgrounds don't band in RGB565.
- **Frame-rate independent animation:** everything eases with `1 - exp(-dt·k)`.

## Building

**Arduino IDE:**
- Board **ESP32 Dev Module** (Pixel Hub) or **ESP32C3 Dev Module** with *USB CDC On Boot: Enabled* (moni).
- For Pixel Hub, set **Partition Scheme → Huge APP (3MB No OTA)**; the firmware is about 1.4 MB.

**Libraries:** Adafruit GFX, Adafruit ST7735 and ST7789, Adafruit SSD1306, WiFiManager (tzapu), ArduinoJson (v7), TJpg_Decoder.

**arduino-cli:**
```bash
# Pixel Hub
arduino-cli compile --upload -p /dev/ttyUSB0 --fqbn esp32:esp32:esp32:PartitionScheme=huge_app tft/pixel_hub
# moni
arduino-cli compile --upload -p /dev/ttyACM0 --fqbn esp32:esp32:esp32c3:CDCOnBoot=cdc oled/moni_dashboard
```

**First boot (Pixel Hub):**
1. The device opens a Wi-Fi called **Pixel-Weather**.
2. Join it from your phone and pick your 2.4 GHz network.
3. Type your city and save.

**Spotify:**
1. Follow [`tft/spotify/SPOTIFY_SETUP.md`](tft/spotify/SPOTIFY_SETUP.md); `get_refresh_token.py` writes `secrets.h`.
2. Copy `secrets.h` next to `pixel_hub.ino` too.
3. Without keys, use `secrets.example.h` (copy it to `secrets.h`) and everything except Spotify works.

`secrets.h` is git-ignored.

## Lessons learned

- **Allocate big buffers in `setup()`, not in global constructors.** A 40 KB canvas built before `main()` crashes the ESP32 at boot.
- **TLS needs about 45 KB of contiguous heap.** With many apps in one firmware, Spotify's login only worked after the frame buffer, text canvas and particle pools were shared or shrunk.
- **Long jumper wires corrupt colours at 40 MHz SPI.** 27 MHz is solid.
- **Some mobile hotspots can't reach certain CDNs at all.** If HTTPS to one host times out while others work, it's the network, not the code.

## More docs

- [EXPLANATION.md](EXPLANATION.md): how the rendering, hub build scripts, networking, sleep/wake and motion code work.
- [CONTRIBUTING.md](CONTRIBUTING.md): setup, ground rules, and step-by-step guides for adding a new app to either gadget.

## License

MIT, see [LICENSE](LICENSE).
