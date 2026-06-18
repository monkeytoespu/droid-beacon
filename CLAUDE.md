# CLAUDE.md

This file provides guidance to Claude Code (claude.ai/code) when working with code in this repository.

## Build Commands

```sh
# Compile only
python3 -m platformio run -e lilygo-t-display

# Compile and upload to board
python3 -m platformio run -e lilygo-t-display -t upload

# Serial monitor
python3 -m platformio device monitor --baud 115200
```

If upload stalls, unplug the board, hold the top-left button while reconnecting USB, then re-run upload.

## Branches

- `main` — original TFT LCD / physical button version (~5,474 lines, uses TFT_eSPI + OpenFontRender)
- `web-server-ui` — current active development: LCD replaced with ESP32 web server UI (~1,468 lines)

All active work happens on `web-server-ui`.

## Architecture (web-server-ui branch)

Everything lives in a single file: `Droid-Toolbox.ino`. The structure from top to bottom:

1. **Defines and includes** — `USE_NVS` toggle, BLE headers, `<WebServer.h>`, optional `secrets.h`
2. **Data tables** — `locations[]`, `droid_personalities[]`, `droid_affiliations[]`, `datapads[]` structs and arrays
3. **BLE globals** — `BLEAdvertising`, `BLEScan`, `pAdvertisementData`, `beacon_t beacon`, scan results
4. **Beacon helpers** — `init_advertisement_data()`, `load_payload_*()`, `set_*_beacon()`, `set_payload_from_beacon()`
5. **BLE client** — `droid_connect()`, `droid_disconnect()`, `droid_play_track()`, `droid_set_volume()`, `ble_scan()`
6. **WiFi helpers** — `wifi_connect_known()`, `wifi_off()`, `wait_times_wifi_configured()`
7. **HTTP handlers** (22 endpoints) — `handleRoot()`, `handleStatus()`, `handleScan()`, etc.
8. **HTML page** — `const char HTML_PAGE[] PROGMEM = R"rawhtml(...)rawhtml";` — single-page app ~500 lines of HTML/CSS/JS
9. **`setup()` / `loop()`** — registers all routes, starts AP + optional STA, runs `server.handleClient()` in loop

### WiFi / networking

The ESP32 runs in `WIFI_AP_STA` mode:
- AP always on: SSID `DroidBeacon`, password `R2D2C3PO`, IP `192.168.4.1`
- STA optional: connects to networks defined in `secrets.h` (needed for wait times via queue-times.com)
- `wifi_off()` drops to `WIFI_AP` mode (keeps AP alive, just disconnects STA)

### secrets.h

Not committed. Copy from `secrets.example.h` and define `WIFI_NETWORKS`:
```cpp
#define WIFI_NETWORKS { { "ssid", "password" } }
```

### PlatformIO gotcha — JS prototype injection

PlatformIO's `InoToCPPConverter` scans the `.ino` file for C++ function signatures to auto-generate prototypes. Its regex anchors at `^`, so any JavaScript `function foo() {` line at column 0 inside the embedded HTML PROGMEM string will be mistakenly matched, injecting invalid C++ prototypes and breaking compilation with `'function' does not name a type`.

**Fix already applied:** all JS function declarations inside the `HTML_PAGE` PROGMEM string have a single leading space, which breaks the `^` anchor. If you add new JavaScript functions to the HTML, indent them by at least one space.

### `huge_app.csv` partition scheme

Required in `platformio.ini` because the embedded HTML + BLE + WiFi stack exceeds the default partition size. Do not change the partition scheme.
