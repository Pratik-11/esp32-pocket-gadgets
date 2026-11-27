# COSMIC — 1.8" TFT (ST7735) + ESP32 DevKit + 2 touch sensors

## Parts
| Qty | Part |
|---|---|
| 1 | ESP32 DevKit (ESP32-WROOM-32, 30 or 38 pin) |
| 1 | 1.8" TFT SPI display, ST7735, 128x160 (pins: VCC GND CS RESET A0 SDA SCK LED) |
| 2 | TTP223 capacitive touch modules |
| — | jumper wires / breadboard |

## Connections
| TFT pin | ESP32 DevKit |
|---|---|
| VCC | 3V3 |
| GND | GND |
| CS | GPIO5 |
| RESET (RST) | GPIO4 |
| A0 (DC / RS) | GPIO2 |
| SDA (MOSI / DIN) | GPIO23 |
| SCK (CLK) | GPIO18 |
| LED (BL) | 3V3 |

| Touch sensor | ESP32 DevKit |
|---|---|
| Touch 1 VCC / GND / SIG | 3V3 / GND / **GPIO32** — next effect |
| Touch 2 VCC / GND / SIG | 3V3 / GND / **GPIO33** — turbo + new colours |

```
        1.8" TFT (ST7735)                 ESP32 DevKit
      ┌──────────────────┐            ┌────────────────┐
      │ VCC ─────────────┼────────────┤ 3V3            │
      │ GND ─────────────┼────────────┤ GND            │
      │ CS  ─────────────┼────────────┤ GPIO5          │
      │ RST ─────────────┼────────────┤ GPIO4          │
      │ A0  ─────────────┼────────────┤ GPIO2          │
      │ SDA ─────────────┼────────────┤ GPIO23 (MOSI)  │
      │ SCK ─────────────┼────────────┤ GPIO18 (SCK)   │
      │ LED ─────────────┼────────────┤ 3V3            │
      └──────────────────┘            │                │
   Touch1: VCC→3V3 GND→GND SIG ───────┤ GPIO32         │
   Touch2: VCC→3V3 GND→GND SIG ───────┤ GPIO33         │
                                      └────────────────┘
```

## Notes
* Use 3.3 V for the display VCC and LED. (Many red 1.8" boards also accept 5 V on VCC through an onboard regulator, but 3.3 V is always safe.)
* Colours inverted, image shifted, or a noisy border? Change `TFT_TAB` in the sketch to `INITR_GREENTAB` or `INITR_REDTAB`.
* Touch acting inverted? Set `TOUCH_ON` to `LOW`.
* Garbled image? Lower `tft.setSPISpeed(40000000)` to `27000000`.
* GPIO2 is also the on-board LED on many DevKits — it will flicker with the display data, that is normal.

## Controls
* Touch 1 (GPIO32): jump to the next effect
* Touch 2 (GPIO33): toggle turbo speed + shift the colour palette
* Effects auto-cycle every 15 s: Plasma → Warp → Tunnel → Fireworks → Torus

## Build & upload
```bash
arduino-cli lib install "Adafruit ST7735 and ST7789 Library" "Adafruit GFX Library"
arduino-cli compile --upload -p /dev/ttyUSB0 --fqbn esp32:esp32:esp32 tft_cosmic
```
Arduino IDE: board **ESP32 Dev Module**, open `tft_cosmic.ino`, Upload.
If the upload hangs at "Connecting....", hold the **BOOT** button until it starts writing.
