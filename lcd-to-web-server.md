# LCD to Web Server Migration

## Overview

`Droid-Toolbox.ino` was rewritten to replace the physical TFT LCD display and button navigation with an ESP32-hosted web page accessible from any phone or browser.

**Original:** 5,474 lines  
**New:** 2,090 lines

---

## What Was Removed

- `#include <TFT_eSPI.h>`, `<SPI.h>`, `"OpenFontRender.h"`, `"Aurabesh.h"`
- All display color/size `#define` constants (`SPLASH_*`, `MENU_*`, `BEACON_CONTROL_*`, `DROID_*`, `VOLUME_*`, `SOUNDS_*`, `ACTION_*`)
- Button pin defines (`BUTTON1_PIN`, `BUTTON2_PIN`, `BTN_UP_STATE`, `WAKEUP_BUTTON`, debounce timings)
- `TFT_eSPI tft`, `TFT_eSprite tft`, `LilyGo_Class amoled`, `bool tft_update`, `button_press_t` enum, `button_pins[]`
- List rendering infrastructure (`list_render_options_t`, `list_render_cache_t`, `list_t`, `lists[]`, `list_render_cache[]`, `list_init()`, `list_calculate_dynamic_font_properties()`)
- All display/render/draw functions:
  - `reset_screen()`, `flush_display()`, `update_display()`
  - `display_list()`, `display_captioned_menu()`, `display_set_interval()`
  - `display_beacon_control()`, `display_splash()`, `display_scanner_results()`
  - `display_wait_times()`, `display_wifi_settings()`, `display_trivia()`
  - `display_sounds()`, `display_volume()`, `display_beacon_expert()`
  - `draw_screensaver_stars()`, `draw_death_star_screensaver()`, `draw_hyperspace_screensaver()`, `draw_twin_suns_screensaver()`
  - `render_screensaver()`, `render_current_screen()`, `render_decode_transition()`, `draw_decode_fizz()`
  - `dtb_draw_string()`, `dtb_load_font()`, `dtb_set_font_size()`, `sneaky_beacon_countdown()`
- `button1()`, `button2()`, `button1_handler()`, `button2_handler()`, `button1_single_handler()`, `button_handler()`
- All `LILYGO_AMOLED`, `SINGLE_BUTTON_MODE`, `USE_OFR_FONTS`, `TDISPLAYS3` conditional blocks
- Deep sleep code (`esp_deep_sleep_start`, `esp_sleep_enable_ext0_wakeup`, `rtc_gpio_*`)
- Font-related NVS preferences (`dtb_font`)
- Screensaver states and functions

---

## What Was Kept

- All BLE code: `ble_scan()`, `droid_connect()`, `droid_disconnect()`, `droid_play_track()`, `droid_set_volume()`
- All beacon functions: `set_location_beacon()`, `set_droid_beacon()`, `set_ibeacon()`, `set_random_beacon()`, `set_rotating_beacon()`, `set_payload_from_beacon()`, `init_advertisement_data()`
- All data arrays: `locations[]`, `droid_personalities[]`, `datapads[]`, `emulatable_personalities[]`
- WiFi functions: `wifi_connect_known()`, `wifi_off()`, `wait_times_wifi_configured()`
- Wait times: `fetch_wait_times()`, `parse_wait_times()`, JSON parsing helpers
- Trivia system: `trivia_init()`, `trivia_pick_random()`, `trivia_items[]`
- `USE_NVS` / Preferences (non-font settings)
- Serial debug macros
- `system_state_t` enum (most states retained, screensaver states removed)
- All struct definitions: `beacon_t`, `droid_t`, `wait_time_ride_t`, `personality_t`, `location_t`, `datapad_t`
- All `msg_*` string constants

---

## What Was Added

### Library
```cpp
#include <WebServer.h>   // built-in to ESP32 Arduino core — no new lib_deps needed
```

### WiFi Access Point
The ESP32 now runs in `WIFI_AP_STA` mode:
- **AP always on:** SSID `DroidBeacon`, Password `R2D2C3PO`, IP `192.168.4.1`
- **STA optional:** connects to networks from `secrets.h` for internet access (wait times)

### REST API Endpoints (22 total)

| Method | Path | Description |
|--------|------|-------------|
| GET | `/` | Serve web UI HTML page |
| GET | `/api/status` | JSON: state, beacon info, WiFi IPs, droid count |
| POST | `/api/scan` | BLE scan (~5s), returns droid list JSON |
| GET | `/api/droids` | Last scan results as JSON |
| GET | `/api/locations` | All location beacon presets |
| GET | `/api/personalities` | All emulatable droid personalities |
| GET | `/api/datapads` | All datapad (iBeacon) presets |
| POST | `/api/beacon/location` | Activate location beacon (`idx=N`) |
| POST | `/api/beacon/droid` | Activate droid personality beacon (`idx=N`) |
| POST | `/api/beacon/datapad` | Activate datapad iBeacon (`idx=N`) |
| POST | `/api/beacon/random` | Activate a random beacon |
| POST | `/api/beacon/stop` | Stop active beacon |
| POST | `/api/beacon/expert` | Raw expert beacon (`type=DROID|LOCATION&b0=…&b3=…`) |
| POST | `/api/droid/connect` | Connect to scanned droid (`idx=N`) |
| POST | `/api/droid/disconnect` | Disconnect from droid |
| POST | `/api/droid/sound` | Play sound (`group=N&track=N`) |
| POST | `/api/droid/volume` | Set volume (`volume=0-100`) |
| GET | `/api/waittimes` | Fetch Galaxy's Edge wait times from queue-times.com |
| GET | `/api/trivia` | Get random trivia question + answer |
| POST | `/api/wifi/connect` | Connect to known WiFi from `secrets.h` |
| POST | `/api/wifi/off` | Disconnect WiFi |

### Web UI

Single-page app embedded as a PROGMEM raw string literal. Dark Star Wars theme with gold accents.

**Tabs:**
- **Scanner** — Scan button, droid results table with RSSI bar, Connect button per droid; when connected shows sound group/track controls and volume slider
- **Beacon** — Sub-tabs for Location, Droid, Datapad, Random, Expert; active beacon status bar with Stop button
- **Wait Times** — Fetch button, results for Disneyland and WDW Galaxy's Edge rides
- **Trivia** — Question display, Reveal Answer toggle, Next Question button (250+ Q&A pairs)
- **Settings** — WiFi status (AP IP + STA IP), Connect/Disconnect buttons, device info

---

## platformio.ini Changes

Removed `lib_deps` for `TFT_eSPI` and `OpenFontRender` and all their `build_flags` for pin/driver configuration. Kept `huge_app.csv` partition scheme (required for embedded HTML + BLE + WiFi stack).

---

## How to Use

1. Flash the firmware normally (no new libraries to install)
2. Connect your phone/computer to WiFi: **DroidBeacon** / **R2D2C3PO**
3. Open a browser and go to **http://192.168.4.1**
4. For wait times or other internet features, configure `secrets.h` with your home WiFi credentials

---

## Notes

- BLE and WiFi coexist using the ESP32's built-in radio coexistence (already worked in the original for wait times fetching)
- The `/api/scan` request blocks for ~5 seconds while BLE scans — the browser waits for the response
- Expert beacon: 4 setting bytes (matching `beacon.setting[0..3]`); `b0`–`b3` map to the droid/location parameters
- `wifi_off()` now switches to `WIFI_AP` mode instead of `WIFI_OFF` to keep the AP alive
