# Sonos Knob — GC9A01 Firmware

This firmware is for:

- Seeed Studio XIAO ESP32-C3
- GC9A01 / GC9A01A 240×240 round SPI LCD
- Rotary encoder module with CLK / DT / SW / + / GND
- Existing local Sonos FastAPI bridge

## Wiring

### GC9A01

| LCD | XIAO ESP32-C3 |
|---|---|
| RST | D3 / GPIO5 |
| CS | D1 / GPIO3 |
| DC | D2 / GPIO4 |
| SDA | D10 / GPIO10 / MOSI |
| SCL | D8 / GPIO8 / SCK |
| GND | GND |
| VCC | 3V3 |

### Encoder

| Encoder | XIAO ESP32-C3 |
|---|---|
| CLK | D4 / GPIO6 |
| DT | D5 / GPIO7 |
| SW | D7 / GPIO20 |
| + | 3V3 |
| GND | GND |

## Setup

1. Copy `include/config.h.example` to `include/config.h`.
2. Enter Wi-Fi credentials.
3. Enter your Sonos bridge IP and API key.
4. Open this folder in PlatformIO.
5. Upload to the XIAO ESP32-C3.

The LCD code uses Adafruit's GC9A01A library rather than U8g2.

Choose the screen design in `include/config.h`:

```cpp
#define SCREEN_DESIGN SCREEN_DESIGN_FILL_LEVEL  // 1c Fill level (default)
#define SCREEN_DESIGN SCREEN_DESIGN_DOT_RING    // 1a Dot ring
```

Both designs show:

- room name (`DISPLAY_LABEL`, or the Sonos group name when empty; long names
  are cut off with "..." or scroll, see `ROOM_LABEL_OVERFLOW`)
- large central volume value
- volume level (fill level or dot ring)
- mute state
- Wi-Fi and bridge errors

See the main README for screenshots, and for regenerating fonts and previews.

## If the display is still blank

Try lowering:

```cpp
#define LCD_SPI_FREQUENCY 20000000
```

to:

```cpp
#define LCD_SPI_FREQUENCY 10000000
```

Long breadboard wires can make high-speed SPI unreliable.

If colors or orientation look wrong, the screen is initialized successfully;
only rotation/color settings need adjustment.
