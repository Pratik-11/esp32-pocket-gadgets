# Contributing

Thanks for wanting to help! New apps, animations, bug fixes, wiring notes, photos and GIFs
are all welcome.

## Getting set up

1. Install the [Arduino IDE](https://www.arduino.cc/en/software) or [arduino-cli](https://arduino.github.io/arduino-cli/).
2. Add the ESP32 board package (Espressif, `esp32:esp32`).
3. Install the libraries:
   - Adafruit GFX
   - Adafruit ST7735 and ST7789
   - Adafruit SSD1306
   - WiFiManager (tzapu)
   - ArduinoJson v7
   - TJpg_Decoder
4. Wire up the hardware as described in the [README](README.md).
5. Read [EXPLANATION.md](EXPLANATION.md) for how the rendering and the hub firmwares work.

## Ground rules

- **Never commit secrets.** `secrets.h` is git-ignored; keep it that way. Use `secrets.example.h` for templates.
- **One folder per sketch, named like its `.ino`.** Arduino requires the folder name to match the
  sketch file name, e.g. `tft/cool_face/cool_face.ino`.
- **Standalone sketches stay standalone.** Each one should build and run by itself, with its own
  copy of the small drawing helpers. That duplication is deliberate: it lets an app be developed
  alone and wrapped into a hub later.
- **Don't hand-edit generated files.** `app_*.cpp` in `tft/pixel_hub/` and `oled/moni_dashboard/`
  come from the build scripts. Edit the original sketch and re-run the script. The only exception
  is `oled/moni_dashboard/app_eyes.cpp`, which is hand-written.
- **Keep it small.** Prefer a few clear lines over a new library or abstraction. These boards have
  little RAM, especially the hub with Wi-Fi and TLS.

## Adding a new app to Pixel Hub (colour TFT)

1. **Write it as a standalone sketch** in `tft/<name>/<name>.ino`. Copy the setup from an existing
   app (e.g. `cool_face`):
   - The `Canvas` subclass.
   - `cv.attach(malloc(W * H * 2))` in `setup()`.
   - `tft.initR(INITR_BLACKTAB)` and `setRotation(1)`.
   - One `tft.drawRGBBitmap(...)` at the end of `loop()`.
2. **Use the shared pins:** Touch 1 = GPIO32, Touch 2 = GPIO33. Remember that holding both for 1.5 s
   is reserved for "back to menu" inside the hub.
3. **Register it in `tft/pixel_hub/build_hub.py`:** add `("app_<name>", "<name>/<name>.ino", None)` to `APPS`.
   If it needs hub-only changes, write a patch function using `must(...)`.
4. **Declare it in `tft/pixel_hub/hub.h`:** add `HUB_APP(app_<name>)`.
5. **Add it to the menu in `tft/pixel_hub/pixel_hub.ino`:**
   - A row in the `apps[]` table: name, setup, loop, rotation, whether it stays awake.
   - An accent colour in `ACCENT[]`.
   - An icon `case` in `drawIcon()`.
   - Check the menu still fits the screen (rows are 15 px tall).
6. **Run `python3 build_hub.py`** (it needs `arduino-cli` on your PATH), then build and upload `tft/pixel_hub`.
7. **Watch the serial monitor (115200).** The hub prints free heap every 5 s; make sure Spotify still logs in.

## Adding a new app to moni (OLED)

1. **Write `oled/<name>/<name>.ino`** for the 128×64 SSD1306. Name the touch/button logic with
   `TOUCH_ON` and `pinMode(pin, INPUT)`, so the build script can switch it to buttons.
2. **Add it to `APPS` in `oled/moni_dashboard/build_apps.py`** and run the script.
3. **In `moni_dashboard.ino`:**
   - Declare it with `APP(app_<name>)`.
   - Add a row to `GAMES[]` or `ANIMS[]`.
   - Add a 10×10 icon to `drawIcon()`.

## Testing

There's no automated test suite: these are visual, hardware-bound programs. Before opening a pull request:

- [ ] The standalone sketch builds and runs on the device.
- [ ] If you touched a hub: the hub builds; every menu entry opens and returns with the both-pads hold.
- [ ] No new compiler warnings in your code; no `secrets.h` in the diff.
- [ ] A photo or short GIF in the pull request for anything visual.

## Pull requests

- Keep each pull request focused on one app, fix or doc change.
- Describe what you changed and how you tested it, including which board and screen.
- If you changed pins, wiring or controls, update the README and the sketch's header comment too.

## Reporting bugs

Open an issue with:

- **Hardware:** board, screen, sensors.
- **Which sketch or hub app.**
- **What you expected vs. what happened.**
- **The serial monitor output (115200 baud).** For network problems, the `[hub]` / `[spotify]` lines usually show the cause.
