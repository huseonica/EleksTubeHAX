# XCOOL clock – build notes

Personal notes for rebuilding this clock's firmware. No secrets in here; they live only in the
git-ignored `include/_USER_DEFINES.h`.

## Hardware

- XCOOL-branded EleksTube IPS **Gen2**
- ESP32-PICO-D4, 4 MB flash (`partition_4MB.csv`)
- USB serial via CH340; the port shows up as `/dev/cu.usbserial-*` (the number changes after re-plugging)

## Build and flash

- PlatformIO env: `EleksTube_Gen2`
- PlatformIO Core is installed in its own venv: `~/.platformio-venv/bin/pio`
- Upload speed is **460800** (set in `platformio.ini`); 921600 fails on this CH340 with
  "Serial data stream stopped"
- Close any serial monitor before uploading, or the port is busy

```sh
# Firmware only (keeps clock faces and saved settings)
pio run -e EleksTube_Gen2 -t upload

# Clock faces only (LittleFS image from data/)
pio run -e EleksTube_Gen2 -t uploadfs

# Serial monitor
pio device monitor -b 115200
```

Add `--upload-port /dev/cu.usbserial-XXX` if PlatformIO picks the wrong port.

## Settings: `include/_USER_DEFINES.h`

- Git-ignored. If lost, copy `include/_USER_DEFINES - empty.h` to `include/_USER_DEFINES.h` and
  fill it in again.
- Wi-Fi: hard-coded credentials, `WIFI_USE_WPS` commented out (UniFi doesn't support WPS).
  SSID `<your-iot-ssid>` (2.4 GHz only; the ESP32 can't use 5 GHz).
- `MQTT_HOME_ASSISTANT` enabled: broker `<broker-ip>`, port `1883`, user `<mqtt-user>`.
  Use the IP, not `homeassistant.local`: the firmware's MQTT client doesn't resolve mDNS names.
- Geolocation (IP-API) left at defaults. Night dimming (`DIMMING`) is commented out (2026-10-14): displays
  and LEDs stay at normal brightness 24/7; Home Assistant controls the LED schedule.
- The Wi-Fi password ends up in clear text in the firmware `.bin` too, so don't share build output.

## Clock faces

- Max **8** sets. The firmware reads at most 9 names, and its face counter reports 0 faces when
  all 9 slots exist.
- Slot N = files `data/N0.bmp` to `data/N9.bmp` (slot 1 = `10.bmp`–`19.bmp`).
- Use 256-color (8-bit) or 4-bit BMPs, max 135x240. The images are centred on the screen.
  24-bit sets are ~3x larger and 8 of them won't fit.
- LittleFS partition is ~2.75 MB (0x2b0000); `pio run -e EleksTube_Gen2 -t buildfs` fails if data/ is too big.
- `data/clockfaces.txt`: one name per line in slot order. These become the Home Assistant
  effect list for the main display.
- Candidate sets live in `assets/other graphics/`.
- Backup of the stock faces: `../EleksTubeHAX-XCOOL-backups/data.backup-20260930-082051/` (next to this
  repo in the Dropbox "Other Coding Projects" folder)

## Custom changes (branch `gen2-custom-faces`, tag `xcool-v1`)

1. 8-face lineup in `data/` + upload speed 460800.
2. Backlight saturation: Home Assistant `hs_color` saturation is now honoured for the Constant, Pulse
   and Breath patterns (s=100 pure color, s=0 white, in between = pastel). Changing the
   color from the clock's menu resets saturation to 100. Saturation is stored in padding bytes
   of the saved backlight config, so older saved settings still load (see commit message).
3. Alarm countdown mode (`src/CountdownMode.cpp`), sent by Home Assistant during the home alarm's
   exit/entry delays. Display-only, RAM-only, and it always falls back to the clock:
   - Command topic `elekstubehax/elekstubeg2-xxxxxx/countdown/set`:
     `{"mode":"exit","seconds":60}`, `{"mode":"entry","seconds":30}`, `{"mode":"stop"}`.
     Seconds must be 1..600. A repeated start of the same mode only resyncs if it is more than 1 s off.
   - Status topic `elekstubehax/elekstubeg2-xxxxxx/countdown` (`active`, `mode`, `seconds`, `hidden`),
     and the HA entity `binary_sensor.elekstube_ips_tube_clock_gen2_xxxxxx_countdown_active`.
   - Tubes 2-5 show M M S S; tubes 1 and 6 and the LEDs pulse amber (exit) or red (entry).
     The pulse periods and the 30 s / 10 s thresholds are one constants block at the top of
     `CountdownMode.cpp`.
   - Ends by itself at 0. On end, display on/off, dimming and the backlight come back as they were;
     main/back light commands received meanwhile are applied afterwards. Any button press hides it
     until the next start (a same-mode resync keeps it hidden).
   - Digit images are loaded in 12 ms slices between pulse frames; there isn't enough RAM to
     preload a face's 10 images.

4. Now playing mode (`src/NowPlayingMode.cpp`), driven by Home Assistant. RAM-only, like the countdown:
   - Command topic `elekstubehax/elekstubeg2-xxxxxx/nowplaying/set`, JSON with `state`
     (`playing` | `paused` | `stop`), `title`, `artist`, `album`, `playlist`, `position`, `duration` (seconds),
     `index`, `total`, `next`, `format`, `shuffle`, `repeat`. Any field but `state` may be missing.
   - Status topic `elekstubehax/elekstubeg2-xxxxxx/nowplaying` (`active`, `state`, `hidden`, `title`), and the HA
     entity `binary_sensor.elekstube_ips_tube_clock_gen2_xxxxxx_now_playing_active`.
   - Tube 1 play/pause icon, tube 2 track info (ASCII only, accents folded; long lines scroll one at a
     time), tubes 3-6 time remaining (elapsed instead if `duration` is missing). LEDs untouched.
   - Counts locally, resyncs on every message if more than 1 s off. Ends on `stop`, or with no message for
     remaining + 60 s (playing) / 10 min (paused). A button press hides it until the title changes or a
     new start after `stop`. The countdown has priority and hands back to now playing when it ends.
   - The digit drawing shared with the countdown is in `src/SlicedDigits.cpp`.
5. Diagnostics: `SLOW LOOP:` serial lines for any main loop over 1 s (time per part), and an
   `MQTT connection lost ...` line with RSSI and the longest gap between MQTT loops.

## Upstream

- Upstream repo: https://github.com/aly-fly/EleksTubeHAX, based on tag `v1.3.13`.
- Remote is named `upstream` and its push URL is `no_push`, so `git fetch upstream` works but
  pushes fail on purpose.

## Gotchas

- The Mac's desk is a Wi-Fi dead spot (~-81 dBm). After flashing over USB, move the clock back near
  the AP or Wi-Fi and MQTT will drop.
- After a firmware reflash the serial log should show Wi-Fi connected, NTP sync, geolocation and
  MQTT connected. Wi-Fi disconnect reasons seen so far: 2 (auth expired), 8, 39.
