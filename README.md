# Sonos Physical Volume Knob — V0.1

A local physical Sonos group controller built around an ESP32-C3, EC11 encoder
and a small OLED.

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

## Controls

- Slow turn: volume ±1
- Medium turn: volume ±2
- Fast turn: volume ±3
- Short knob press: play/pause
- Long knob press: mute/unmute
- OLED: group, volume, playback, mute, Wi-Fi/bridge state


## Hardware wiring

This version is configured for the **Seeed Studio XIAO ESP32-C3 (pre-soldered)**,
a rotary encoder module with `CLK / DT / SW / + / GND`, and a **7-pin SPI OLED**.

### Encoder

| Encoder | XIAO |
|---|---|
| CLK | D4 / GPIO6 |
| DT | D5 / GPIO7 |
| SW | D7 / GPIO20 |
| + | 3V3 |
| GND | GND |

### SPI OLED

| OLED | XIAO |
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

## 3. Build with PlatformIO

Open `firmware` as the PlatformIO project, or run:

```bash
cd firmware
pio run
pio run --target upload
pio device monitor
```

The configured PlatformIO target is `seeed_xiao_esp32c3`.

## OLED

Default target:

```text
SSD1306
128x64
4-wire hardware SPI
```

If the panel is SH1106 or another controller, change the U8g2 display constructor in `main.cpp`.

## Encoder tuning

The default is:

```cpp
#define ENCODER_STEPS_PER_DETENT 4
```

If volume changes only every second physical click, try `2`.

If direction is reversed, swap GPIO6 and GPIO7.

## API

```text
GET  /health
GET  /api/v1/status
POST /api/v1/volume/relative
PUT  /api/v1/volume
POST /api/v1/mute/toggle
POST /api/v1/playback/toggle
POST /api/v1/discover
```

All `/api/v1/*` routes require:

```http
X-API-Key: YOUR_KEY
```

## Sonos behavior

The bridge discovers the topology and looks for a group whose complete member
set matches `SONOS_GROUP_MEMBERS`.

It does not permanently save a Sonos group ID.

Volume changes use SoCo's group `set_relative_volume()` operation. Playback is
sent to the group's coordinator.

## Suggested 2.3 housing

```text
Body:  ~45 x 45 x 23-25 mm
Knob:  30-32 mm
OLED:  recessed above knob
USB-C: rear opening aligned to ESP32
Bottom: removable service plate
```

A thin smoked acrylic window over the OLED will hide the raw display module and
make the top face look much cleaner.

## Notes

- Keep this service LAN-only.
- Do not expose bridge port 8000 publicly.
- The ESP32 uses optimistic volume updates for immediate feedback.
- It polls Sonos status every 4 seconds while idle.
- Fast encoder movement is coalesced before sending HTTP requests.
