# Sonos Physical Volume Knob — V0.1

A local physical Sonos group controller built around an ESP32-C3, EC11 encoder
and a 1.28" round GC9A01 display (240×240).

```text
ESP32-C3 knob
    │ HTTP / JSON
    ▼
FastAPI + SoCo bridge
Docker on Unraid/Linux
    │ local Sonos LAN
    ▼
Sonos group
```

Already run Home Assistant? There is also an ESPHome version of the knob that
uses Home Assistant's own Sonos integration, so you don't need the bridge
container at all. Same hardware, same fill-level screen. See
[Home Assistant](#home-assistant) below.

## Controls

- Slow turn: volume ±1
- Medium turn: volume ±2
- Fast turn: volume ±3
- Short knob press: play/pause
- Long knob press: mute/unmute
- Display: room/group name, volume, mute, Wi-Fi/bridge state

## Screen designs

Two designs are built in. Pick one in `firmware/include/config.h`:

```cpp
#define SCREEN_DESIGN SCREEN_DESIGN_FILL_LEVEL   // 1c Fill level (default)
// #define SCREEN_DESIGN SCREEN_DESIGN_DOT_RING  // 1a Dot ring
```

### 1c Fill level (default)

A light panel that fills up with a sage "liquid" as the volume rises. The
surface is a gentle wave; it goes flat and grey when the group is muted.

| Volume | Muted | Status |
|:---:|:---:|:---:|
| ![Fill level](docs/screens/fill-level.png) | ![Fill level, muted](docs/screens/fill-level-muted.png) | ![Fill level, status screen](docs/screens/fill-level-status.png) |

### 1a Dot ring

A dark panel with a ring of 40 dots. Lit dots fade from sage to terracotta as
the volume rises, and turn grey when muted.

| Volume | Muted | Status |
|:---:|:---:|:---:|
| ![Dot ring](docs/screens/dot-ring.png) | ![Dot ring, muted](docs/screens/dot-ring-muted.png) | ![Dot ring, status screen](docs/screens/dot-ring-status.png) |

Both designs show the room name at the top. It comes from `DISPLAY_LABEL` in
`config.h`, or from the Sonos group name reported by the bridge when
`DISPLAY_LABEL` is empty.

A name too wide for the screen (wider than 164 px on Fill level, 150 px on
Dot ring) is cut off with "..." by default, or scrolls sideways with
`ROOM_LABEL_OVERFLOW ROOM_LABEL_SCROLL`:

```cpp
#define ROOM_LABEL_OVERFLOW ROOM_LABEL_ELLIPSIS  // cut off with "..." (default)
// #define ROOM_LABEL_OVERFLOW ROOM_LABEL_SCROLL // scroll sideways
```

| Fill level, cut off | Fill level, scrolling | Dot ring, cut off | Dot ring, scrolling |
|:---:|:---:|:---:|:---:|
| ![Fill level, long name cut off](docs/screens/fill-level-long-name.png) | ![Fill level, long name scrolling](docs/screens/fill-level-scroll.png) | ![Dot ring, long name cut off](docs/screens/dot-ring-long-name.png) | ![Dot ring, long name scrolling](docs/screens/dot-ring-scroll.png) |

Scrolling moves 25 px per second, pausing for 1.5 s whenever the start of the
name comes back. Only the rows of the name are redrawn. The status screen is shown while starting, while
connecting to the bridge, without Wi-Fi and when the bridge is offline.

The numbers use [Caprasimo](https://fonts.google.com/specimen/Caprasimo) and
the labels [Figtree](https://fonts.google.com/specimen/Figtree) (both SIL Open
Font License), pre-rendered as anti-aliased bitmaps in
`firmware/src/screen_fonts.h`. See [Changing the screens](#changing-the-screens).


## Hardware wiring

This version is configured for the **Seeed Studio XIAO ESP32-C3 (pre-soldered)**,
a rotary encoder module with `CLK / DT / SW / + / GND`, and a **GC9A01 1.28"
round SPI LCD (240×240)** with `RST / CS / DC / SDA / SCL / GND / VCC`.

### Encoder

| Encoder | XIAO |
|---|---|
| CLK | D4 / GPIO6 |
| DT | D5 / GPIO7 |
| SW | D7 / GPIO20 |
| + | 3V3 |
| GND | GND |

### GC9A01 display

| Display | XIAO |
|---|---|
| RST | D3 / GPIO5 |
| CS | D1 / GPIO3 |
| DC | D2 / GPIO4 |
| SDA | D10 / GPIO10 / MOSI |
| SCL | D8 / GPIO8 / SCK |
| GND | GND |
| VCC | 3V3 |

Power both modules from **3.3 V**. See `WIRING.md` for the complete diagram.

## 1. Configure and run the bridge

Copy `.env.example` to `.env` and edit:

```env
SONOS_GROUP_MEMBERS=Living Room,Kitchen
SONOS_BRIDGE_PORT=8000
SONOS_API_KEY=replace-with-a-random-key
SONOS_DISCOVERY_TIMEOUT=5
SONOS_GROUP_CACHE_SECONDS=30
LOG_LEVEL=INFO
```

Start:

```bash
docker compose up -d --build
```

`network_mode: host` is intentional because Sonos discovery uses local
multicast/SSDP.

Test:

```bash
curl http://SERVER_IP:8000/health
```

```bash
curl -X POST \
  -H "X-API-Key: YOUR_KEY" \
  http://SERVER_IP:8000/api/v1/discover
```

```bash
curl \
  -H "X-API-Key: YOUR_KEY" \
  http://SERVER_IP:8000/api/v1/status
```

Test group volume:

```bash
curl -X POST \
  -H "X-API-Key: YOUR_KEY" \
  -H "Content-Type: application/json" \
  -d '{"delta":1}' \
  http://SERVER_IP:8000/api/v1/volume/relative
```

The two Sonos speakers must already be grouped in Sonos. V0.1 does not create
groups automatically.

## 2. Configure firmware

Copy:

```text
firmware/include/config.h.example
```

to:

```text
firmware/include/config.h
```

Set Wi-Fi, bridge IP and the same API key:

```cpp
#define WIFI_SSID "YOUR_WIFI"
#define WIFI_PASSWORD "YOUR_PASSWORD"
#define BRIDGE_URL "http://192.168.1.50:8000"
#define BRIDGE_API_KEY "YOUR_KEY"
```

`config.h` is ignored by git, so your credentials stay local. When updating
from an older version, compare your `config.h` with `config.h.example`. Options
added after the first release (`SCREEN_DESIGN`, `DISPLAY_LABEL`,
`ROOM_LABEL_OVERFLOW`, `BRIDGE_OFFLINE_AFTER_FAILURES`,
`STATUS_POLL_OFFLINE_MS`) fall back to their defaults when missing; all other
options are required and the build fails without them.

All options:

| Option | Default | Meaning |
|---|---|---|
| `WIFI_SSID`, `WIFI_PASSWORD` | — | Wi-Fi credentials |
| `DEVICE_HOSTNAME` | `sonos-volume-knob` | Hostname on your network |
| `BRIDGE_URL` | — | Base URL of the bridge |
| `BRIDGE_API_KEY` | — | Same value as `SONOS_API_KEY` |
| `PIN_LCD_*`, `PIN_ENCODER_*` | XIAO pins above | GPIO assignment |
| `ENCODER_STEPS_PER_DETENT` | `4` | Quadrature steps per click |
| `LONG_PRESS_MS` | `700` | Hold time for mute |
| `ENCODER_FLUSH_MS` | `80` | Idle time before a volume change is sent |
| `STATUS_POLL_MS` | `4000` | Status poll interval, measured from the end of the previous poll |
| `STATUS_POLL_OFFLINE_MS` | `20000` | Longest poll interval; polls back off towards it while the bridge keeps failing |
| `BRIDGE_OFFLINE_AFTER_FAILURES` | `3` | Failed requests in a row before the "Bridge offline" screen |
| `ACCEL_MEDIUM_MS`, `ACCEL_FAST_MS` | `150`, `75` | Click intervals for ±2 / ±3 steps |
| `HTTP_TIMEOUT_MS` | `1200` | Connect timeout and reply timeout for bridge requests (the reply timeout is rounded down to whole seconds by the ESP32 HTTP library) |
| `LCD_SPI_FREQUENCY` | `20000000` | Display SPI clock |
| `SCREEN_DESIGN` | `SCREEN_DESIGN_FILL_LEVEL` | `SCREEN_DESIGN_FILL_LEVEL` (1c) or `SCREEN_DESIGN_DOT_RING` (1a) |
| `DISPLAY_LABEL` | `""` | Room name on screen; empty uses the Sonos group name |
| `ROOM_LABEL_OVERFLOW` | `ROOM_LABEL_ELLIPSIS` | Long room names: `ROOM_LABEL_ELLIPSIS` (cut off with "...") or `ROOM_LABEL_SCROLL` |

## 3. Build with PlatformIO

Open `firmware` as the PlatformIO project, or run:

```bash
cd firmware
pio run
pio run --target upload
pio device monitor
```

The configured PlatformIO target is `seeed_xiao_esp32c3`.

## Display

Default target:

```text
GC9A01 / GC9A01A
240x240 round IPS
4-wire hardware SPI (Adafruit_GC9A01A)
```

The screen is drawn in 20-row bands from a 9.6 KB buffer, and a volume change
only redraws the rows that changed, and clicks made during a redraw are shown
as soon as the band being drawn is done.

If the display stays blank or shows noise, lower `LCD_SPI_FREQUENCY` to
`10000000`; long breadboard wires make high-speed SPI unreliable.

## Changing the screens

The screen code lives in `firmware/src/screens.cpp` and has no Arduino
dependencies, so it also builds on a desktop machine. To render the README
previews after changing it:

```bash
g++ -std=c++17 -O2 -I firmware/src -o preview \
    firmware/tools/preview.cpp firmware/src/screens.cpp
./preview docs/screens
```

The preview tool also checks that partial redraws (volume changes and
scrolling) match a full redraw.

To regenerate the fonts (for example to add characters or change a size), edit
the `FONTS` list in `firmware/tools/make_fonts.py` and run:

```bash
pip install pillow
python firmware/tools/make_fonts.py
```

Room names are rendered with printable ASCII only; other characters (such as
accented letters) are skipped.

## Encoder tuning

The default is:

```cpp
#define ENCODER_STEPS_PER_DETENT 4
```

If volume changes only every second physical click, try `2`.

If direction is reversed, swap GPIO6 and GPIO7.

The firmware learns the encoder's rest (detent) position from the pin state at
power-on, and counts a click each time the knob settles there again. Avoid
turning the knob while it starts up.

## API

```text
GET  /health
GET  /api/v1/status
POST /api/v1/volume/relative
PUT  /api/v1/volume
POST /api/v1/mute/toggle
PUT  /api/v1/mute             {"muted": true|false}
POST /api/v1/playback/toggle
POST /api/v1/playback/play
POST /api/v1/playback/pause
POST /api/v1/discover
```

The knob uses the toggles. `PUT /mute`, `/playback/play` and `/playback/pause`
are idempotent versions for Home Assistant and other automations, so sending
"pause" twice never starts playback again.

All `/api/v1/*` routes require:

```http
X-API-Key: YOUR_KEY
```

## Project layout

```text
bridge/                 FastAPI + SoCo bridge (Docker)
firmware/
  include/config.h.example
  src/main.cpp          Wi-Fi, bridge API, encoder, button
  src/screens.cpp       Screen designs (1a Dot ring, 1c Fill level)
  src/screen_fonts.h    Generated fonts
  tools/make_fonts.py   Font generator
  tools/preview.cpp     Desktop preview renderer
docs/screens/           Screen previews used in this README
docs/home-assistant.md  Home Assistant setup (both options)
esphome/                ESPHome version of the knob (Home Assistant)
homeassistant/          HA packages and dashboard card
```

## Sonos behavior

The bridge discovers the topology and looks for a group whose complete member
set matches `SONOS_GROUP_MEMBERS`.

It does not permanently save a Sonos group ID. The group is cached for
`SONOS_GROUP_CACHE_SECONDS`; once that expires, requests keep using the cached
group while discovery runs again in the background, so they stay fast. If a
command cannot reach the speaker at all, the bridge rediscovers and tries once
more. A command that may already have reached the speaker (for example a
timeout while waiting for its reply) is not repeated, so a mute toggle or a
volume step is never applied twice.

Volume changes use SoCo's group `set_relative_volume()` operation. Playback is
sent to the group's coordinator.

## Suggested 2.3 housing

```text
Body:  ~45 x 45 x 23-25 mm
Knob:  30-32 mm
LCD:   1.28" round, recessed above knob
USB-C: rear opening aligned to ESP32
Bottom: removable service plate
```

A thin smoked acrylic window over the display will hide the raw module and
make the top face look much cleaner.

## Home Assistant

Two ways to use the knob with Home Assistant. The full guide is in
[docs/home-assistant.md](docs/home-assistant.md).

| | Bridge | Home Assistant only |
| --- | --- | --- |
| Knob firmware | `firmware/` (PlatformIO) | `esphome/sonos-volume-knob.yaml` |
| Sonos control | this bridge (SoCo) | HA's built in Sonos integration |
| Extra container | yes | no |
| Works when HA is down | yes | no |
| Group volume | one Sonos call | one call per speaker |

- **No bridge:** flash `esphome/sonos-volume-knob.yaml` and install
  `homeassistant/packages/sonos_knob_native.yaml`.
- **With the bridge:** install `homeassistant/packages/sonos_knob.yaml` to get the
  same group as a media player in HA. Works with either knob firmware.

Both packages create the same entities and scripts, so the ESPHome knob and
`homeassistant/dashboard-card.yaml` work with either one. Install only one.

## Notes

- Keep this service LAN-only.
- Do not expose bridge port 8000 publicly.
- The ESP32 uses optimistic volume updates for immediate feedback. Clicks not
  yet sent stay included in the shown volume when a reply arrives.
- It polls Sonos status every 4 seconds while idle, backing off to every 20
  seconds while the bridge is unreachable.
- A single failed request does not show "Bridge offline"; that takes 3 in a
  row.
- Fast encoder movement is coalesced before sending HTTP requests.
- The encoder and its push button are read in pin-change interrupts, so
  clicks and presses made while a request to the bridge or a redraw is in
  progress are not lost. They are applied as soon as it finishes, with
  acceleration and short/long press timing based on when they happened.
