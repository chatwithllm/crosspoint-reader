# Home Assistant panel

The Home Assistant entry on the home screen opens a 2x2 control panel. It is
aimed at the Xteink X4 Pro. Touch taps a control. The side page buttons and the
front Left/Right keys move the highlight. Confirm runs the highlighted control.
Back leaves the panel.

Wi-Fi turns on when the panel opens, using the network already saved in
CrossPoint, and turns off when the panel closes.

## Setup

1. In Home Assistant, create a long-lived access token.
2. Copy `docs/ha_panel.example.json` to the SD card as `/.crosspoint/ha_panel.json`.
3. Set `base_url` to your Home Assistant URL. If `base_url` is omitted, the
   firmware uses `http://192.168.20.11:8123`.
4. Put the token in `token`. On the next open the firmware rewrites the file,
   stores that value as XOR-obfuscated `token_obf` (same device key as
   `/.crosspoint/opds_tokens.json`), and removes the plaintext `token`.
   The token is not written to the serial log.

The file is tied to this device after obfuscation. A copy made on another
reader will not decode. If `token_obf` decodes, that value is used. If it does
not decode because it is too long, the token is rejected. If it does not
decode for another reason and a plaintext `token` is also present, the
plaintext is used and then rewritten. An `http://` base URL sends the token on the local network
without TLS.

## What the tiles call

Home Assistant tokens are not limited to one entity, so the firmware refuses
any other entity or service:

| Tile | Entity | Actions |
| --- | --- | --- |
| Study Dimmer | `light.study_room_dimmer` | Brightness steps of 10%. `0` calls `light.turn_off`. The center toggles. |
| Study Blinds | `cover.study_blinds` | Open sets tilt to 50, Close sets tilt to 0, Stop calls `cover.stop_cover_tilt`. |
| Evening Lights | `input_boolean.evening_lights_automation` | `input_boolean.toggle`. |
| Water | `sensor.waterflowrate_water_flow` and `sensor.total_water_consumption_daily` | Read only. The unit comes from the sensor attributes. |

`dimmer_entity` and the other entity fields are checked against that list. A
different id is not requested. The next save rewrites those fields to the
ids above.

Refresh reads all four tiles again. Each request times out after about 5
seconds. The status line shows one of: Connecting, No saved Wi-Fi, Offline,
Token missing, Bad base_url, Working, Error, or Updated plus a clock. The
clock stays `--:--` until the device time is in 2025 or later.

## Limits

This has not been run on a device. The panel keeps Wi-Fi up and delays auto
sleep until you leave it. Closing the panel disconnects Wi-Fi without
rebooting. Sleep still lets a plugin use that connection first, then turns
the radio off. If Home Assistant does not answer, each request waits about 5
seconds, so a full refresh can take about 25 seconds before the power button
is handled. A windowed e-ink update is not exposed by the display HAL, so a
tile change is redrawn into the framebuffer and sent with the fast
differential refresh.
