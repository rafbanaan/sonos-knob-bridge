# Home Assistant

There are two ways to run the knob, and Home Assistant users can pick either:

| | Bridge | Home Assistant only |
| --- | --- | --- |
| Knob firmware | `firmware/` (PlatformIO) | `esphome/sonos-volume-knob.yaml` |
| Talks to | the bridge container | Home Assistant (ESPHome API) |
| Sonos control | `bridge/` (SoCo) | HA's built in Sonos integration |
| Extra container | yes | no |
| Works when HA is down | yes | no |
| Group volume | one Sonos call | one call per speaker (see below) |

Both use the same hardware (see [WIRING.md](../WIRING.md)) and the same 1c fill
level screen.

The HA side is a package that provides the same scripts and sensors either way:

- `homeassistant/packages/sonos_knob_native.yaml`: uses HA's Sonos integration. No bridge.
- `homeassistant/packages/sonos_knob.yaml`: uses the bridge, for people who run both.

Install **one** of them. Because the names match, the ESPHome knob and the
dashboard card work with both, so you can switch backends without reflashing.

## Group volume without the bridge

HA has no Sonos group volume: volume calls change one speaker at a time, and an
HA group helper would set every speaker to the same level. So
`script.sonos_knob_volume_step` applies the same change to each speaker in the
group.

- The balance is kept: Living Room 30 / Kitchen 20 turned up by 5 becomes 35 / 25.
- Near 0 and 100 the gap shrinks: one speaker stops while the other keeps going,
  and the gap does not come back on the way up.
- It is one call per speaker, so on fast turns the speakers can be a fraction of
  a second apart. Each run waits for Sonos to confirm before the next queued run
  reads the volumes, so no clicks are lost.
- The volume shown is the average of the speakers, which is close to what the
  Sonos app shows as group volume.

## Setup: Home Assistant only (no bridge)

1. Make sure the speakers show up in HA's Sonos integration and are grouped the
   way you want (Sonos app, or `media_player.join` in HA).

2. Enable packages in `configuration.yaml`, if you have not already:

   ```yaml
   homeassistant:
     packages: !include_dir_named packages
   ```

3. Copy `homeassistant/packages/sonos_knob_native.yaml` to `<config>/packages/`.
   Edit the `CONFIGURE` line with your Sonos entity IDs:

   ```jinja
   {% set want = ['media_player.living_room', 'media_player.kitchen'] %}
   ```

   The group must contain exactly these speakers. Which one is the coordinator
   does not matter, and regrouping is picked up automatically.

4. Developer tools > YAML > Check configuration, then restart Home Assistant.
   `sensor.sonos_knob_coordinator` should now show one of your speakers, not
   `none`.

5. Flash the knob (next section).

## Setup: with the bridge

1. Redeploy the bridge so it has `PUT /api/v1/mute`, `/api/v1/playback/play`
   and `/api/v1/playback/pause`.
2. Enable packages as above, copy `homeassistant/packages/sonos_knob.yaml` to
   `<config>/packages/` and replace every `192.168.1.50:8000` with your bridge.
3. Add the API key to `<config>/secrets.yaml` (see
   `homeassistant/secrets.yaml.example`), same value as `SONOS_API_KEY`.
4. Check configuration and restart Home Assistant.

You can keep using the PlatformIO firmware with this, or switch to the ESPHome
knob.

## Setup: ESPHome knob

The README has a full step by step version of this setup ([Option B](../README.md#option-b-home-assistant-only)).

1. Copy `esphome/sonos-volume-knob.yaml` into your ESPHome dashboard (or run
   `esphome run sonos-volume-knob.yaml` from the `esphome/` folder).
2. Fill in `secrets.yaml` from `esphome/secrets.yaml.example`.
3. Check the `substitutions:` block. The pins match WIRING.md. You can also set
   `display_label` (empty shows the Sonos group name), the SPI speed and the
   acceleration timing, which use the same defaults as `config.h.example`.
4. Flash over USB the first time, then adopt the device in HA.
5. **Required:** Settings > Devices & services, then on the ESPHome card select
   the **cogwheel** for the knob, turn on **Allow the device to perform Home
   Assistant actions** and select **Submit**. Without this the screen works but
   turning the knob does nothing.

Later updates go over the air.

### How it behaves

- Turning updates the screen immediately and sends one combined
  `script.sonos_knob_volume_step` call after 80 ms of quiet (or at ±10).
  Acceleration is the same as the PlatformIO firmware: 1, 2 or 3 steps per click.
- Short press: play/pause. Long press (700 ms): mute.
- HA pushes every change to the knob, so there is no polling.
- If HA is unreachable the screen shows "Home Assistant / waiting...". Turns
  made while offline are dropped after 2 s rather than replayed later.
- Only the 1c fill level design is included in the ESPHome version.

## Dashboard card

Paste `homeassistant/dashboard-card.yaml` via Edit dashboard > Add card > Manual.
It uses `media_player.sonos_group`, which both packages create.

| Knob | Dashboard |
| --- | --- |
| Turn (slow / fast) | Tile volume slider, or minus/plus (tap ±2, hold ±10) |
| Short press | Play/pause button tap |
| Long press | Play/pause button hold, or the mute button |

"Turn off" on the media player pauses the group. Nothing is powered down.

## Entities and scripts

Sensors: `sensor.sonos_knob_volume` (0 to 100), `sensor.sonos_knob_playback`
(`PLAYING`, `PAUSED_PLAYBACK`, `STOPPED`, `TRANSITIONING`, `UNKNOWN`),
`sensor.sonos_knob_group` (label), `binary_sensor.sonos_knob_muted`,
`binary_sensor.sonos_knob_group_found`. The native package adds
`sensor.sonos_knob_coordinator`.

Scripts: `script.sonos_knob_volume_step` (`delta`), `script.sonos_knob_volume_set`
(`volume`), `script.sonos_knob_play_pause`, `script.sonos_knob_play`,
`script.sonos_knob_pause`, `script.sonos_knob_mute_toggle`,
`script.sonos_knob_mute_set` (`muted`).

## Troubleshooting

- **Screen works, turning does nothing:** step 5 of the ESPHome setup.
- **"Sonos offline / group not found":** check `sensor.sonos_knob_coordinator`.
  If it is `none`, the speakers are not grouped exactly as listed in the
  `CONFIGURE` line, or an entity ID is misspelled.
- **Screen stays blank:** set `lcd_spi_frequency` to `10MHz`; long breadboard
  wires make fast SPI unreliable.
- **Screen mirrored or colours inverted:** add `transform: {mirror_x: false}` or
  remove `invert_colors: true` in the `display:` block.
- **One click moves two steps, or two clicks move one:** `resolution` in the
  ESPHome file. If clockwise turns the volume down, swap the two encoder pins.
- **Entity IDs ending in `_2`:** an entity with that name already existed, for
  example from the other package. Remove the other package and rename the
  entities.
