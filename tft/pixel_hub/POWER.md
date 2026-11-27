# PIXEL HUB - full wiring

## Display (1.8" ST7735, 128x160)
| TFT pin | ESP32 DevKit |
|---|---|
| VCC | 3V3 |
| GND | GND |
| SCK | GPIO18 |
| SDA | GPIO23 |
| CS | GPIO5 |
| A0 (DC) | GPIO2 |
| RESET | GPIO4 |
| **LED** | **GPIO27** (moved from 3V3 so the backlight turns off in sleep) |

## Touch sensors (TTP223)
| | ESP32 |
|---|---|
| Touch 1 SIG | GPIO32 |
| Touch 2 SIG | GPIO33 |
| VCC / GND | 3V3 / GND |

## Motion sensor (MPU6050)
| MPU6050 | ESP32 |
|---|---|
| VCC | 3V3 |
| GND | GND |
| SCL | GPIO22 |
| SDA | GPIO21 |
| **INT** | **GPIO34** (wakes the board when it is moved) |

## Slide switch + battery (power on/off)

```
 3.7V Li-ion (+) ──► TP4056 B+          TP4056 OUT+ ──► SLIDE SWITCH middle pin
 3.7V Li-ion (-) ──► TP4056 B-          SLIDE SWITCH side pin ──► MT3608 IN+
                                        MT3608 OUT+ (set to 5.0 V) ──► ESP32 VIN (5V)
 TP4056 OUT- ──► MT3608 IN- ──► MT3608 OUT- ──► ESP32 GND     (all grounds together)
```

- Switch ON = battery feeds the board. Switch OFF = everything is fully off.
- The TP4056 charges the battery from its own USB port, even with the switch off.
- Set the MT3608 to 5.0 V with a multimeter **before** connecting it to the ESP32.
- When the ESP32's own USB cable is plugged in, the board runs from USB whatever the switch says.
