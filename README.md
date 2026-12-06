# Sonos Physical Volume Knob — V0.1

A local physical Sonos group controller built around an ESP32-C3, EC11 encoder
and a 1.28" round GC9A01 display (240×240).

```text
Option A                          Option B
ESP32-C3 knob                     ESP32-C3 knob (ESPHome)
    │ HTTP / JSON                     │ ESPHome API
    ▼                                 ▼
FastAPI + SoCo bridge             Home Assistant
Docker on Unraid/Linux            Sonos integration
    │ local Sonos LAN                 │ local Sonos LAN
    ▼                                 ▼
Sonos group                       Sonos group
```

Run it with a small Docker bridge (no Home Assistant needed), or straight from
Home Assistant without any extra container. See [Setup](#setup) for a step by
step guide for both.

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

## Setup

There are two ways to run the knob. Both use the same hardware and the same
fill level screen; the difference is what talks to your Sonos speakers.

| | Option A: Docker bridge | Option B: Home Assistant only |
| --- | --- | --- |
| You need | a Linux server, NAS or Unraid box running Docker | Home Assistant OS or Supervised (with the Sonos integration) |
| Knob firmware | `firmware/` (PlatformIO) | `esphome/sonos-volume-knob.yaml` (ESPHome) |
| Talks to Sonos via | this bridge (SoCo), in Docker | Home Assistant's own Sonos integration |
| Works when Home Assistant is down | yes | no |
| Group volume | one Sonos group call | the same change sent to each speaker |
| Home Assistant dashboard card | optional, see [A8](#a8-optional-add-it-to-home-assistant) | included |

Pick **A** if you don't run Home Assistant, or want the knob to keep working
when it is down. Pick **B** if you already run Home Assistant and don't want an
extra container.

Before either option: build the knob as described in
[Hardware wiring](#hardware-wiring), and group your Sonos speakers the way you
want them in the Sonos app. The knob controls an existing group; it does not
create one.

### Option A: Docker bridge

```text
Knob (firmware/)  ──HTTP──▶  bridge in Docker  ──LAN──▶  Sonos group
```

#### A1. Pick a server

Any always-on machine with Docker on the **same network as the Sonos speakers**
(same subnet/VLAN; discovery uses multicast). Give it a fixed IP with a DHCP
reservation in your router, for example `192.168.1.50`. The knob will use that
address.

#### A2. Choose your settings

You need two values:

- `SONOS_GROUP_MEMBERS`: the speakers in the group, comma separated, exactly as
  they are named in the Sonos app, for example `Living Room,Kitchen`. The group
  must contain exactly these speakers.
- `SONOS_API_KEY`: a random secret shared by the bridge and the knob. Generate
  one with:

  ```bash
  openssl rand -hex 24
  ```

Optional: `SONOS_BRIDGE_PORT` (default `8000`), `SONOS_DISCOVERY_TIMEOUT`
(`5`), `SONOS_GROUP_CACHE_SECONDS` (`30`), `LOG_LEVEL` (`INFO`).

#### A3. Start the bridge

**With Docker Compose** on the command line:

```bash
git clone https://github.com/rafbanaan/sonos-knob-bridge.git
cd sonos-knob-bridge
cp .env.example .env
nano .env                      # fill in the values from A2
docker compose up -d --build
docker compose logs -f         # Ctrl+C to stop watching
```

**Or with Portainer:**

1. Stacks > **Add stack**, give it a name such as `sonos-knob-bridge`.
2. Build method: **Repository**.
3. Repository URL: `https://github.com/rafbanaan/sonos-knob-bridge`,
   reference `refs/heads/main`, compose path `docker-compose.yml`.
   If the repository is private, turn on **Authentication** and use a GitHub
   personal access token with read access to it.
4. Under **Environment variables**, add `SONOS_GROUP_MEMBERS` and
   `SONOS_API_KEY` (plus any optional ones).
5. **Deploy the stack**. To update later, open the stack and use
   **Pull and redeploy**.

`network_mode: host` in `docker-compose.yml` is intentional: Sonos discovery
uses multicast, which does not pass through Docker's bridge network. That is
also why there is no `ports:` mapping.

#### A4. Check the bridge

Replace `SERVER_IP` and `YOUR_KEY`:

```bash
curl http://SERVER_IP:8000/health
# {"status":"ok"}

curl -X POST -H "X-API-Key: YOUR_KEY" http://SERVER_IP:8000/api/v1/discover
# lists every speaker and group; "target_group_found": true means your group was found

curl -H "X-API-Key: YOUR_KEY" http://SERVER_IP:8000/api/v1/status
# current group, volume, mute and playback

curl -X POST -H "X-API-Key: YOUR_KEY" -H "Content-Type: application/json" \
  -d '{"delta":1}' http://SERVER_IP:8000/api/v1/volume/relative
# the group should get one step louder
```

If `target_group_found` is `false`, compare the groups in the `/discover`
output with `SONOS_GROUP_MEMBERS`. Do not continue until this works.

#### A5. Configure the knob

Copy `firmware/include/config.h.example` to `firmware/include/config.h` and
set your Wi-Fi, the bridge address from A1 and the key from A2:

```cpp
#define WIFI_SSID "YOUR_WIFI"
#define WIFI_PASSWORD "YOUR_PASSWORD"
#define BRIDGE_URL "http://192.168.1.50:8000"
#define BRIDGE_API_KEY "YOUR_KEY"
```

The ESP32-C3 only connects to **2.4 GHz** Wi-Fi. `config.h` is ignored by git,
so your credentials stay local. All other options are in
[Firmware options](#firmware-options).

#### A6. Flash the knob

**With VS Code and PlatformIO (recommended):**

1. Install [VS Code](https://code.visualstudio.com), open **Extensions**, search
   for **PlatformIO IDE** and install it. The first start installs PlatformIO
   itself, which takes a few minutes; wait until it says it is done and reload
   VS Code when asked.
2. **File > Open Folder** and pick the `firmware` folder (the one with
   `platformio.ini` in it), not the whole repository. PlatformIO only picks up
   the project when that file is at the top of the folder you open.
3. Check that `firmware/include/config.h` exists and is filled in (A5).
4. Connect the XIAO with a USB-C cable that carries data (some cables only charge).
5. Click the **→ (Upload)** arrow in the blue status bar at the bottom, or use
   the PlatformIO icon in the sidebar > **Project Tasks** >
   **seeed_xiao_esp32c3** > **General** > **Upload**. The first build downloads
   the ESP32 platform and libraries, so it takes a few minutes; later uploads
   take seconds.
6. Click the **plug icon (Serial Monitor)** in the status bar to watch the log
   (115200 baud, set in `platformio.ini`).

If the upload can't find the board:

- Hold the **BOOT** button on the XIAO while plugging it in, then upload again.
  After the upload, press **RESET** (or replug) to start the new firmware.
- Close the Serial Monitor before uploading; it keeps the port busy.
- With several boards connected, pick the right port with the port selector in
  the status bar (it says **Auto** by default).

**Or from the command line:**

```bash
cd firmware
pio run --target upload
pio device monitor
```

#### A7. Connect

Power the knob. The screen shows:

1. **Starting**, then **Connecting / to Sonos...** while it joins Wi-Fi and
   reaches the bridge.
2. The room name and volume once it is connected. Turn the knob: the volume
   in the Sonos app should follow.

If it stops at a status screen:

| Screen | Check |
| --- | --- |
| No Wi-Fi | SSID and password in `config.h`, and that the network is 2.4 GHz |
| Bridge offline | `BRIDGE_URL` and `BRIDGE_API_KEY` in `config.h`; that A4 works from another device; that no firewall blocks port 8000 |

The serial monitor (`pio device monitor`) logs every request and error.

#### A8. (Optional) Add it to Home Assistant

You can control the same group from a Home Assistant dashboard while the
bridge keeps doing the work:

1. In `configuration.yaml`, enable packages if you haven't already:

   ```yaml
   homeassistant:
     packages: !include_dir_named packages
   ```

2. Copy `homeassistant/packages/sonos_knob.yaml` to `<config>/packages/` and
   replace every `192.168.1.50:8000` in it with your bridge address.
3. Add the key to `<config>/secrets.yaml`:

   ```yaml
   sonos_bridge_api_key: YOUR_KEY
   ```

4. Developer tools > YAML > **Check configuration**, then restart Home Assistant.
5. Add the card: edit a dashboard > **Add card** > **Manual**, and paste
   `homeassistant/dashboard-card.yaml`.

You now have `media_player.sonos_group` in Home Assistant. The knob keeps
working when Home Assistant is down.

### Option B: Home Assistant only

```text
Knob (esphome/)  ──ESPHome API──▶  Home Assistant  ──Sonos integration──▶  Sonos group
```

No Docker and no bridge. B3 installs ESPHome as a Home Assistant app, which
needs Home Assistant OS or Supervised. On a Container install, run ESPHome
separately with its own Docker image instead of B3; everything else is the
same.

#### B1. Add your Sonos speakers to Home Assistant

1. Settings > **Devices & services**. Sonos is usually found automatically
   under **Discovered**; select **Add**. If not: **Add integration** > **Sonos**.
2. Find the speakers' entity IDs: Settings > Devices & services > **Entities**,
   search for `media_player`. Note the ones in your group, for example
   `media_player.living_room` and `media_player.kitchen`.

#### B2. Install the Home Assistant package

1. Open your configuration folder, for example with the **File editor** or
   **Studio Code Server** app.
2. In `configuration.yaml`, enable packages if you haven't already:

   ```yaml
   homeassistant:
     packages: !include_dir_named packages
   ```

3. Create a `packages` folder next to `configuration.yaml` and copy
   `homeassistant/packages/sonos_knob_native.yaml` into it.
4. In that file, find the `CONFIGURE` line and put in your entity IDs from B1:

   ```jinja
   {% set want = ['media_player.living_room', 'media_player.kitchen'] %}
   ```

   The group must contain exactly these speakers. Which one leads the group
   does not matter, and regrouping is picked up automatically.

5. Developer tools > YAML > **Check configuration**, then restart Home Assistant.
6. Check it: Developer tools > **States**, search `sonos_knob`.
   `sensor.sonos_knob_coordinator` should show one of your speakers (not `none`)
   and `sensor.sonos_knob_volume` the group volume.

#### B3. Install ESPHome

Settings > **Apps** > **Install app**, search for **ESPHome Device Builder**,
install and start it, and turn on **Show in sidebar**.

#### B4. Add the knob to ESPHome

1. Generate an encryption key for the connection between the knob and Home
   Assistant:

   ```bash
   openssl rand -base64 32
   ```

2. In ESPHome, open the **secrets** editor and add:

   ```yaml
   wifi_ssid: "YOUR_WIFI"
   wifi_password: "YOUR_PASSWORD"
   sonos_knob_api_key: "THE_KEY_FROM_STEP_1"
   sonos_knob_ota_password: "ANY_PASSWORD"
   ```

   (Also in `esphome/secrets.yaml.example`.) The ESP32-C3 only connects to
   **2.4 GHz** Wi-Fi.

3. Create a **new device** named `sonos-volume-knob` and replace its whole
   configuration with the contents of `esphome/sonos-volume-knob.yaml`.
4. Optional: in the `substitutions:` block at the top, set `display_label` to a
   fixed room name. Empty shows the Sonos group name. The pins already match
   [Hardware wiring](#hardware-wiring).

#### B5. Flash the knob

The first install has to go over USB; after that, updates are wireless.
Pick one of these:

**From the ESPHome Device Builder (easiest):**

1. Connect the XIAO to your computer over USB-C.
2. In ESPHome, choose **Install** on the device and pick the USB option. That
   works from Chrome or Edge. If your browser can't reach the board, download
   the firmware instead and flash it at [web.esphome.io](https://web.esphome.io)
   or with VS Code (next option).
3. The first build takes a few minutes because it downloads the toolchain and
   fonts.

**With VS Code and PlatformIO:**

ESPHome no longer builds through PlatformIO (since ESPHome 2026.7 it uses
ESP-IDF directly), so you can't open the ESPHome file as a PlatformIO project.
You can still use VS Code with the PlatformIO extension to *flash* the firmware
that ESPHome builds:

1. In ESPHome, choose **Install** > **Manual download** and pick the factory
   format. You get a file like `sonos-volume-knob.factory.bin`.
2. In VS Code with the **PlatformIO IDE** extension (see A6), open a PlatformIO
   terminal: PlatformIO icon in the sidebar > **Quick Access** >
   **Miscellaneous** > **New Terminal**.
3. Install PlatformIO's flashing tool once (skip this if you already built the
   Option A firmware, which installs it):

   ```bash
   pio pkg install -g -t platformio/tool-esptoolpy
   ```

4. Connect the XIAO and flash the file (use the full path to the download):

   ```bash
   pio pkg exec -p tool-esptoolpy -- esptool.py --chip esp32c3 write_flash 0x0 sonos-volume-knob.factory.bin
   ```

   It finds the port by itself. With several boards connected, add the port
   before `write_flash`, for example `--port COM5` on Windows or
   `--port /dev/ttyACM0` on Linux. Use `0x0` only with the factory file.
   Newer esptool versions print a warning that `esptool.py` and `write_flash`
   are deprecated; that is harmless, and these names work with both old and
   new versions.
5. Press **RESET** on the XIAO (or replug it), then watch it start with
   `pio device monitor -b 115200`.

**From a VS Code terminal with the ESPHome command line:**

If you'd rather build and flash without the Device Builder, install ESPHome
locally (`pip install esphome`, Python 3.12 or newer), put your
`secrets.yaml` next to `esphome/sonos-volume-knob.yaml` (copy it from
`esphome/secrets.yaml.example`) and run:

```bash
cd esphome
esphome run sonos-volume-knob.yaml
```

It builds, asks which port to flash to, and then shows the log.

If the board is not detected with any of these, hold the **BOOT** button on the
XIAO while plugging it in, then try again.

#### B6. Connect it to Home Assistant

1. Settings > **Devices & services**. The knob appears under **Discovered** as
   **Sonos Volume Knob**. Select **Add** and enter the encryption key from B4.
2. **Required:** on the ESPHome integration card, select the **cogwheel** for
   the knob, turn on **Allow the device to perform Home Assistant actions** and
   select **Submit**.

   Without this the screen works but turning the knob does nothing.

#### B7. Check it

The screen shows **Home Assistant / waiting...** until Home Assistant connects,
then the room name and volume. Turn the knob: the volume in the Sonos app
should follow. A short press plays or pauses, a long press mutes.

| Screen | Check |
| --- | --- |
| No Wi-Fi | Wi-Fi secrets, and that the network is 2.4 GHz |
| Home Assistant / waiting... | B6 step 1; that the encryption key matches |
| Sonos offline / group not found | `sensor.sonos_knob_coordinator` (B2 step 6); the speakers must be grouped exactly as in the `CONFIGURE` line |
| Volume shows, turning does nothing | B6 step 2 |

Device logs are under the knob's **Logs** in ESPHome.

#### B8. Add the dashboard card

Edit a dashboard > **Add card** > **Manual**, and paste
`homeassistant/dashboard-card.yaml`. It gives the same controls as the knob:
a volume slider, minus/plus, play/pause (hold to mute) and a mute button.

### Switching between options

The two Home Assistant packages create the same entities and scripts, so the
ESPHome knob and the dashboard card work with either one. Install only one
package at a time. More details, including how group volume works without the
bridge, are in [docs/home-assistant.md](docs/home-assistant.md).

## Firmware options

These apply to the PlatformIO firmware (Option A). The ESPHome version has the
equivalent settings in the `substitutions:` block of
`esphome/sonos-volume-knob.yaml`.

When updating from an older version, compare your `config.h` with
`config.h.example`. Options added after the first release (`SCREEN_DESIGN`,
`DISPLAY_LABEL`, `ROOM_LABEL_OVERFLOW`, `ENCODER_REVERSE`, `BRIDGE_OFFLINE_AFTER_FAILURES`,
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
| `ENCODER_REVERSE` | `0` | `1` flips the turning direction |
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

If turning right lowers the volume, set this in `config.h` and upload again:

```cpp
#define ENCODER_REVERSE 1
```

Swapping the CLK and DT wires (GPIO6 and GPIO7) does the same in hardware.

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
