# Wiring — XIAO ESP32-C3 + GC9A01 round LCD + Rotary Encoder

This wiring is for:

- Seeed Studio XIAO ESP32-C3 (pre-soldered)
- Rotary encoder module with `CLK / DT / SW / + / GND`
- GC9A01 1.28" round SPI LCD (240×240) with `RST / CS / DC / SDA / SCL / GND / VCC`

## Encoder

| Encoder | XIAO pin | ESP32-C3 GPIO |
|---|---:|---:|
| CLK | D4 | GPIO6 |
| DT | D5 | GPIO7 |
| SW | D7 | GPIO20 |
| + | 3V3 | 3.3 V |
| GND | GND | GND |

Use **3.3 V** for `+`, not 5 V.

## Display

| LCD | XIAO pin | ESP32-C3 GPIO | Function |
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
│ D1 / GPIO3  ────────── LCD CS │
│ D2 / GPIO4  ────────── LCD DC │
│ D3 / GPIO5  ───────── LCD RST│
│                               │
│ D4 / GPIO6  ───── Encoder CLK │
│ D5 / GPIO7  ───── Encoder DT  │
│ D7 / GPIO20 ───── Encoder SW  │
│                               │
│ D8 / GPIO8  ──────── LCD SCL  │ ← SPI clock
│ D10/GPIO10 ───────── LCD SDA  │ ← SPI MOSI
│                               │
│ 3V3 ──────────────── LCD VCC  │
│  └──────────────── Encoder +  │
│                               │
│ GND ──────────────── LCD GND  │
│  └──────────────── Encoder GND│
│                               │
│ USB-C ───────────── Power      │
└───────────────────────────────┘
```

## Display assumption

The included firmware targets a `GC9A01 / GC9A01A 240x240` round SPI LCD via
the Adafruit_GC9A01A library. Another 240×240 SPI panel (for example ST7789)
can use the same wiring, but the display driver in `main.cpp` must change.
