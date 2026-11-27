# Weather Station — 1.8" TFT (ST7735) + ESP32 DevKit + 2 touch sensors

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
| Touch 1 VCC / GND / SIG | 3V3 / GND / **GPIO32** — next page |
| Touch 2 VCC / GND / SIG | 3V3 / GND / **GPIO33** — refresh / hold 4 s = WiFi setup |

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

## First-time setup
1. Power on and wait for **SETUP** on the screen (about 10 s).
2. Phone: turn **mobile data off**, join WiFi **Pixel-Weather**, choose "stay connected".
3. Open **http://192.168.4.1** -> Configure WiFi -> pick your **2.4 GHz** WiFi, enter its password and your **city** -> Save.
WiFi and city are remembered. To change them later, hold Touch 2 (GPIO33) for 4 seconds.

## Pages (Touch 1 / GPIO32)
1. Dashboard: big clock, date, seconds bar, animated weather, temperature, feels-like, humidity, wind, 3-day strip
2. Clock: smooth analog clock, digital time, AQI badge (colour-coded), PM2.5, current weather
3. 4-day forecast

Data: time from internet NTP; weather, timezone and air quality from Open-Meteo (free, no key), refreshed every 10 min.

## Build & upload
Libraries: "Adafruit ST7735 and ST7789 Library", "Adafruit GFX Library", "WiFiManager" (tzapu), "ArduinoJson".
The sketch is larger than the default app partition, so use **Huge APP**:
```bash
arduino-cli compile --upload -p /dev/ttyUSB0 --fqbn esp32:esp32:esp32:PartitionScheme=huge_app weather_station
```
Arduino IDE: board **ESP32 Dev Module**, **Tools -> Partition Scheme -> Huge APP (3MB No OTA)**, then Upload.

## Troubleshooting
* Edge stripe / shifted image: change `TFT_TAB` to `INITR_GREENTAB` or `INITR_REDTAB`.
* Random specks: shorten the SCK/SDA wires or lower `tft.setSPISpeed(27000000)`.
* Touch inverted: set `TOUCH_ON` to `LOW`.
* Phone says "address unreachable": wait for SETUP on screen, mobile data off, use `http://` not `https://`.
