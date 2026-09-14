# Wiring — XIAO ESP32-C3 + SPI OLED + Rotary Encoder

This wiring is for:

- Seeed Studio XIAO ESP32-C3 (pre-soldered)
- Rotary encoder module with `CLK / DT / SW / + / GND`
- 7-pin SPI OLED with `RST / CS / DC / SDA / SCL / GND / VCC`

## Encoder

| Encoder | XIAO pin | ESP32-C3 GPIO |
|---|---:|---:|
| CLK | D4 | GPIO6 |
| DT | D5 | GPIO7 |
| SW | D7 | GPIO20 |
| + | 3V3 | 3.3 V |
| GND | GND | GND |

Use **3.3 V** for `+`, not 5 V.

## OLED

| OLED | XIAO pin | ESP32-C3 GPIO | Function |
|---|---:|---:|---|
| RST | D3 | GPIO5 | Display reset |
| CS | D1 | GPIO3 | Chip select |
| DC | D2 | GPIO4 | Data/command |
| SDA | D10 | GPIO10 | SPI MOSI/data |
| SCL | D8 | GPIO8 | SPI SCK/clock |
| GND | GND | — | Ground |
| VCC | 3V3 | — | 3.3 V |

On this display, `SDA` and `SCL` are SPI signals: `SDA = MOSI`, `SCL = SCK`.

## Complete diagram

```text
SEEED STUDIO XIAO ESP32-C3
┌───────────────────────────────┐
│ D1 / GPIO3  ───────── OLED CS │
│ D2 / GPIO4  ───────── OLED DC │
│ D3 / GPIO5  ──────── OLED RST│
│                               │
│ D4 / GPIO6  ───── Encoder CLK │
│ D5 / GPIO7  ───── Encoder DT  │
│ D7 / GPIO20 ───── Encoder SW  │
│                               │
│ D8 / GPIO8  ─────── OLED SCL  │ ← SPI clock
│ D10/GPIO10 ──────── OLED SDA  │ ← SPI MOSI
│                               │
│ 3V3 ─────────────── OLED VCC  │
│  └──────────────── Encoder +  │
│                               │
│ GND ─────────────── OLED GND  │
│  └──────────────── Encoder GND│
│                               │
│ USB-C ───────────── Power      │
└───────────────────────────────┘
```

## Display assumption

The included firmware assumes an `SSD1306 128x64 4-wire SPI` display.
If your module is SH1106/SH1107/SSD1327/ST7735/ST7789 or another controller,
the pin wiring can be similar but the display library constructor must change.
