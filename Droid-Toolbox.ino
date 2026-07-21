/* Droid Beacon Toolbox (Web Edition) : ruthsarian@gmail.com / JM fork
 *
 * A program to work with droids from the Droid Depot at Galaxy's Edge.
 * All UI is served via an ESP32 web server accessible from a phone browser.
 *
 * Features
 *   - Scan for nearby droids
 *   - Generate location, droid, datapad and random beacons
 *   - Control audio produced by droids
 *
 * WiFi
 *   - AP: SSID "DroidBeacon", Password "R2D2C3PO"  (always available at 192.168.4.1)
 *   - STA: connects to known networks from secrets.h (optional)
 *
 * Connect your phone to the "DroidBeacon" WiFi network, then browse to http://192.168.4.1
 */

#define USE_NVS               // enable non-volatile storage for preferences
//#define SERIAL_DEBUG_ENABLE   // uncomment to enable serial debug/monitor messages

#include <BLEDevice.h>
#include <BLEUtils.h>
#include <BLEScan.h>
#include <BLEAdvertisedDevice.h>
#include <WiFi.h>
#include <WebServer.h>
#include <math.h>

#if __has_include("secrets.h")
  #include "secrets.h"
#endif

#ifndef WIFI_SSID
  #define WIFI_SSID ""
#endif

#ifndef WIFI_PASSWORD
  #define WIFI_PASSWORD ""
#endif

#ifndef WIFI_NETWORKS
  #define WIFI_NETWORKS { { WIFI_SSID, WIFI_PASSWORD } }
#endif

// newer versions of espressif esp32 core use NimBLE conventions.
#ifndef BLE_GAP_CONN_MODE_NON
  #define BLE_GAP_CONN_MODE_NON ADV_TYPE_NONCONN_IND
#endif
#ifndef BLE_ADDR_RANDOM
  #define BLE_ADDR_RANDOM BLE_ADDR_TYPE_RANDOM
#endif

#ifdef USE_NVS
  #include <Preferences.h>
  #define PREF_APP_NAME     "droid-toolbox"
  Preferences preferences;
#endif

// CUSTOMIZATIONS BEGIN

#define MSG_VERSION                         "v0.83.3-web"

#define DEFAULT_BEACON_REACTION_TIME        2
#define MAX_BEACON_CHANGE_INTERVAL          120
#define WIFI_CONNECT_TIMEOUT                8000

// CUSTOMIZATIONS END

// Serial debug macros
#ifdef SERIAL_DEBUG_ENABLE
  #define SERIAL_BEGIN(x)       Serial.begin(x)
  #define SERIAL_PRINT(x)       Serial.print(x)
  #define SERIAL_PRINTLN(x)     Serial.println(x)
  #define SERIAL_PRINT2(x,y)    Serial.print(x,y)
  #define SERIAL_PRINTLN2(x,y)  Serial.println(x,y)
#else
  #define SERIAL_BEGIN(x)
  #define SERIAL_PRINT(x)
  #define SERIAL_PRINTLN(x)
  #define SERIAL_PRINT2(x,y)
  #define SERIAL_PRINTLN2(x,y)
#endif

const char ble_adv_name[]       = "DROIDTLBX";
const char ble_adv_name_droid[] = "DROID";

#define MSG_LEN_MAX       32
#define DROID_ADDR_LEN    20
char wifi_last_status[MSG_LEN_MAX] = "";

const char msg_wifi_connected[]    = "CONNECTED";
const char msg_wifi_disconnected[] = "DISCONNECTED";
const char msg_wifi_connecting[]   = "CONNECTING";
const char msg_wifi_not_set[]      = "WIFI NOT SET";
const char msg_wifi_failed[]       = "WIFI FAILED";
const char msg_unknown_int[]       = "Unknown (%d)";

typedef struct {
  const char* ssid;
  const char* password;
} wifi_network_t;

wifi_network_t known_wifi_networks[] = WIFI_NETWORKS;
#define WIFI_NETWORK_COUNT (sizeof(known_wifi_networks)/sizeof(wifi_network_t))

typedef struct {
  uint8_t id;
  const char *name;
  uint8_t affiliation;
  uint8_t emulatable;
} personality_t;

personality_t droid_personalities[] = {
  { 0x01, "R-Series",   0x01, 1},
  { 0x02, "BB-Series",  0x01, 1},
  { 0x03, "Blue",       0x05, 1},
  { 0x04, "Gray",       0x01, 1},
  { 0x05, "Red",        0x09, 1},
  { 0x06, "Orange",     0x05, 1},
  { 0x07, "Purple",     0x01, 1},
  { 0x08, "Black",      0x09, 1},
  { 0x09, "CB-23",      0x01, 1},
  { 0x0A, "Yellow",     0x05, 1},
  { 0x0B, "C1-Series",  0x05, 1},
  { 0x0C, "D-O",        0x05, 1},
  { 0x0D, "Blue 2",     0x01, 1},
  { 0x0E, "BD Unit",    0x05, 1},
  { 0x0F, "A-LT Unit",  0x01, 1},
  { 0x10, "Drum Kit",   0x01, 1},
  { 0xFE, "Silent",     0x0C, 1},
};

#define DROID_PERSONALITIES_SIZE sizeof(droid_personalities)/sizeof(personality_t)
personality_t* emulatable_personalities[DROID_PERSONALITIES_SIZE];
uint8_t emulatable_personalities_size;

typedef struct {
  uint8_t id;
  const char *name;
} affiliaton_t;

affiliaton_t droid_affiliations[] = {
  { 0x01, "Scoundrel"   },
  { 0x05, "Resistance"  },
  { 0x09, "First Order" },
};

#define DROID_AFFILIATIONS_SIZE  sizeof(droid_affiliations)/sizeof(affiliaton_t)

typedef struct {
  uint8_t id;
  const char *name;
  uint8_t react_byte;
  uint8_t rssi;
} location_t;

location_t locations[] = {
  { 0x01, "Marketplace",   0x00,   0x00 },
  { 0x02, "Droid Depot",   0x00,   0x00 },
  { 0x03, "Resistance",    0x00,   0x00 },
  { 0x04, "Unknown",       0x00,   0x00 },
  { 0x05, "Alert",         0x00,   0x00 },
  { 0x06, "Dok Ondar's",   0x00,   0x00 },
  { 0x07, "First Order",   0x00,   0x00 },
  { 0x03, "Depot+",        0x18,   0x3A },
  { 0x06, "Mkt+",          0x18,   0x3A },
  { 0x05, "Alert!",        0xFF,   0x00 },
  { 0x07, "FO!",           0xFF,   0x00 },
};

#define LOCATIONS_SIZE  sizeof(locations)/sizeof(location_t)

#define NUM_BEACON_PARAMS 4

#define BEACON_PARAM_DROID_ID     0
#define BEACON_PARAM_DROID_AFFL   1
#define BEACON_PARAM_DROID_PAIRED 2
#define BEACON_PARAM_DROID_BDROID 3

#define BEACON_PARAM_LCTN_ID      0
#define BEACON_PARAM_LCTN_REACT   1
#define BEACON_PARAM_LCTN_RSSI    2
#define BEACON_PARAM_LCTN_PARAM4  3

typedef enum {
  DROID,
  LOCATION,
  IBEACON,
} beacon_type_t;

typedef struct {
  const char* name;
  uint8_t     payload[25];
} datapad_t;

datapad_t datapads[] = {
  { "Disneyland", {
      0x4C, 0x00,
      0x02, 0x15,
      0xBE, 0x52, 0x02, 0xC7, 0x40, 0x17, 0x44, 0x89,
      0x9C, 0xB2, 0xD7, 0x3D, 0x62, 0xCD, 0x52, 0x9D,
      0xA0, 0x8E,
      0x00, 0x71,
      0xC0
  } },
  { "Walt Disney World", {
      0x4C, 0x00,
      0x02, 0x15,
      0xBC, 0x85, 0xCE, 0xAA, 0xE2, 0xE2, 0x43, 0x5D,
      0xB0, 0x49, 0x9B, 0x70, 0xD5, 0x15, 0x1C, 0x3B,
      0xA0, 0x29,
      0x00, 0x26,
      0xBA
  } },
};

#define DATAPADS_SIZE  (sizeof(datapads)/sizeof(datapad_t))
#define IBEACON_PAYLOAD_SIZE  25
uint8_t current_datapad_idx = 0;

typedef struct {
  beacon_type_t type;
  uint8_t setting[NUM_BEACON_PARAMS];
} beacon_t;
beacon_t beacon;

#define MAX_DROIDS        20
#define BLE_SCAN_TIME     5

#define PAYLOAD_SIZE      8

const uint8_t SWGE_LOCATION_BEACON_PAYLOAD[] = {
  0x83, 0x01,
  0x0A,
  0x04,
  0x01,
  0x0C,
  0xA6,
  0x01,
};

const uint8_t SWGE_DROID_BEACON_PAYLOAD[] = {
  0x83, 0x01,
  0x03,
  0x04,
  0x44,
  0x81,
  0x82,
  0x01,
};

uint8_t payload[IBEACON_PAYLOAD_SIZE];
uint8_t payload_len = PAYLOAD_SIZE;

typedef enum {
  SPLASH,
  TOP_MENU,
  BEACON_TYPE_MENU,
  BEACON_DROID_LIST,
  BEACON_LOCATION_LIST,
  BEACON_DATAPAD_LIST,
  BEACON_RANDOM,
  BEACON_ROTATING,
  BEACON_SET_INTERVAL,
  BEACON_ACTIVATE,
  BEACON_ACTIVE,
  BEACON_EXPERT,
  BEACON_EXPERT_ACTIVE,

  SCANNER_SCANNING,
  SCANNER_RESULTS,
  SCANNER_CONNECTING,
  SCANNER_CONNECTED,
  SCANNER_CONNECT_FAILED,

  SETTINGS_MENU,
  SETTINGS_WIFI_CONNECTING,
  SETTINGS_WIFI_STATUS,
  SETTINGS_WIFI_OFF,

  CONNECTED_MENU,

  SOUND_GROUP,
  SOUND_TRACK,
  SOUND_PLAY,
  SOUND_PLAYING,

  VOLUME_UP,
  VOLUME_DOWN,
  VOLUME_TEST,
  VOLUME_TESTING,
} system_state_t;


// BLE globals
const BLEUUID serviceUUID("09b600a0-3e42-41fc-b474-e9c0c8f0c801");
const BLEUUID cmdUUID("09b600b1-3e42-41fc-b474-e9c0c8f0c801");
const BLEUUID notifyUUID("09b600b0-3e42-41fc-b474-e9c0c8f0c801");

BLEScan* pBLEScan = nullptr;
BLEClient* pClient = nullptr;
BLERemoteService* pRemoteService = nullptr;
BLERemoteCharacteristic* pRemoteCharacteristicCmd = nullptr;
BLERemoteCharacteristic* pRemoteCharacteristicNotify = nullptr;
BLEAdvertising* pAdvertising = nullptr;
BLEAdvertisementData oScanResponseData = BLEAdvertisementData();
BLEAdvertisementData* pAdvertisementData = nullptr;

typedef struct {
  uint8_t chipid;
  uint8_t affid;
  BLEAdvertisedDevice* pAdvertisedDevice;
} droid_t;

droid_t droids[MAX_DROIDS];
uint8_t droid_count = 0;
uint8_t current_droid = 0;
uint8_t current_group = 0;
uint8_t current_track = 0;

int8_t droid_volume = 100;
uint8_t selected_item = 0;
uint8_t beacon_rotate_interval = 6;
uint32_t next_beacon_time = 0;
uint8_t current_location_idx = 0xFF;

system_state_t state = TOP_MENU;

// Web server
WebServer server(80);
bool scan_complete = false;
bool action_pending = false;

// -----------------------------------------------------------------------
// Beacon helper functions
// -----------------------------------------------------------------------

personality_t* get_droid_personality(uint8_t id) {
  for (uint8_t i = 0; i < DROID_PERSONALITIES_SIZE; i++) {
    if (droid_personalities[i].id == id) return &droid_personalities[i];
  }
  return nullptr;
}

affiliaton_t* get_droid_affiliation(uint8_t id) {
  for (uint8_t i = 0; i < DROID_AFFILIATIONS_SIZE; i++) {
    if (droid_affiliations[i].id == id) return &droid_affiliations[i];
  }
  return nullptr;
}

location_t* get_location(uint8_t id) {
  for (uint8_t i = 0; i < LOCATIONS_SIZE; i++) {
    if (locations[i].id == id) return &locations[i];
  }
  return nullptr;
}

void init_advertisement_data(const char* name) {
  if (pAdvertisementData != nullptr) delete pAdvertisementData;
  pAdvertisementData = new BLEAdvertisementData();
  pAdvertisementData->setName(name == nullptr ? ble_adv_name : name);
}

void load_payload_location_beacon_data() {
  memcpy(payload, SWGE_LOCATION_BEACON_PAYLOAD, sizeof(uint8_t) * PAYLOAD_SIZE);
  payload_len = PAYLOAD_SIZE;
}

void load_payload_droid_beacon_data() {
  memcpy(payload, SWGE_DROID_BEACON_PAYLOAD, sizeof(uint8_t) * PAYLOAD_SIZE);
  payload_len = PAYLOAD_SIZE;
}

void set_ibeacon(uint8_t idx) {
  if (idx >= DATAPADS_SIZE) idx = 0;
  current_datapad_idx = idx;
  beacon.type = IBEACON;
  beacon.setting[0] = idx;
}

void load_payload_ibeacon_data(uint8_t idx) {
  if (idx >= DATAPADS_SIZE) idx = 0;
  memcpy(payload, datapads[idx].payload, IBEACON_PAYLOAD_SIZE);
  payload_len = IBEACON_PAYLOAD_SIZE;
}

void set_droid_beacon(uint8_t personality) {
  personality_t* p = get_droid_personality(personality);
  if (p != nullptr && p->emulatable != 0) {
    beacon.type = DROID;
    beacon.setting[BEACON_PARAM_DROID_ID]     = p->id;
    beacon.setting[BEACON_PARAM_DROID_AFFL]   = p->affiliation;
    beacon.setting[BEACON_PARAM_DROID_PAIRED] = 1;
    beacon.setting[BEACON_PARAM_DROID_BDROID] = 0;
  } else {
    set_droid_beacon(emulatable_personalities[esp_random() % emulatable_personalities_size]->id);
  }
}

void set_location_beacon(uint8_t location) {
  location_t* l = get_location(location);
  if (l != nullptr) {
    beacon.type = LOCATION;
    beacon.setting[BEACON_PARAM_LCTN_ID]    = l->id;
    beacon.setting[BEACON_PARAM_LCTN_REACT] = DEFAULT_BEACON_REACTION_TIME;
    beacon.setting[BEACON_PARAM_LCTN_RSSI]  = 38;
    beacon.setting[BEACON_PARAM_LCTN_PARAM4]= 0;
  } else {
    set_location_beacon(locations[esp_random() % LOCATIONS_SIZE].id);
  }
}

void set_location_beacon_by_index(uint8_t idx) {
  if (idx >= LOCATIONS_SIZE) { set_location_beacon(0); return; }
  current_location_idx = idx;
  location_t* l = &locations[idx];
  beacon.type = LOCATION;
  beacon.setting[BEACON_PARAM_LCTN_ID]     = l->id;
  beacon.setting[BEACON_PARAM_LCTN_REACT]  = DEFAULT_BEACON_REACTION_TIME;
  beacon.setting[BEACON_PARAM_LCTN_RSSI]   = 38;
  beacon.setting[BEACON_PARAM_LCTN_PARAM4] = 0;
  if (l->react_byte == 0xFF) beacon.setting[BEACON_PARAM_LCTN_REACT] = 22;
  if (l->rssi == 0x3A)       beacon.setting[BEACON_PARAM_LCTN_RSSI]  = 58;
}

void set_random_beacon() {
  if (esp_random() % 2) set_droid_beacon(0);
  else                  set_location_beacon(0);
}

void set_rotating_beacon() {
  static uint8_t old_id = 0;
  do { set_location_beacon(0); } while (old_id == beacon.setting[BEACON_PARAM_LCTN_ID]);
  old_id = beacon.setting[BEACON_PARAM_LCTN_ID];
}

void set_payload_from_beacon() {
  if (beacon.type == IBEACON) {
    load_payload_ibeacon_data(beacon.setting[0]);
  } else if (beacon.type == DROID) {
    load_payload_droid_beacon_data();
    payload[5] = 0x01 + (beacon.setting[BEACON_PARAM_DROID_PAIRED] > 0 ? 0x80 : 0x00);
    payload[6] = 0x80 + (beacon.setting[BEACON_PARAM_DROID_AFFL] * 2);
    payload[7] = beacon.setting[BEACON_PARAM_DROID_ID];
  } else {
    load_payload_location_beacon_data();
    payload[4] = beacon.setting[BEACON_PARAM_LCTN_ID];
    uint8_t r = beacon.setting[BEACON_PARAM_LCTN_REACT];
    payload[5] = (r >= 22) ? 0xFF : r * 12;
    payload[6] = 0x80 + beacon.setting[BEACON_PARAM_LCTN_RSSI];
  }

#if ESP_ARDUINO_VERSION_MAJOR >= 3
  String payload_wstr;
  payload_wstr.reserve(payload_len);
  for (uint8_t i = 0; i < payload_len; i++) payload_wstr += (char)payload[i];
  pAdvertisementData->setManufacturerData(payload_wstr);
#else
  pAdvertisementData->setManufacturerData(std::string(reinterpret_cast<char*>(payload), payload_len));
#endif

  pAdvertising->setAdvertisementData(*pAdvertisementData);
  pAdvertising->setAdvertisementType(BLE_GAP_CONN_MODE_NON);
  pAdvertising->setScanFilter(false, true);
}

// -----------------------------------------------------------------------
// BLE scan callback
// -----------------------------------------------------------------------
class MyAdvertisedDeviceCallbacks : public BLEAdvertisedDeviceCallbacks {
  void onResult(BLEAdvertisedDevice advertisedDevice) {
    uint8_t *rawdata, rawdata_len, i, pos;
    uint16_t mfid;

    if (advertisedDevice.getName() != "DROID" || !advertisedDevice.haveManufacturerData()) return;

#if ESP_ARDUINO_VERSION_MAJOR >= 3
    unsigned char rawdata_buf[PAYLOAD_SIZE+1];
    advertisedDevice.getManufacturerData().getBytes(rawdata_buf, PAYLOAD_SIZE+1);
    rawdata = (uint8_t *)&rawdata_buf[0];
#else
    rawdata = (uint8_t*)advertisedDevice.getManufacturerData().data();
#endif

    rawdata_len = advertisedDevice.getManufacturerData().length();
    mfid = rawdata[0] + (rawdata[1] << 8);

    if (rawdata_len != 8 || mfid != 0x0183) return;

    pos = 0;
    if (droid_count > 0) {
      for (pos = 0; pos < droid_count; pos++) {
        if (droids[pos].pAdvertisedDevice->getRSSI() < advertisedDevice.getRSSI()) break;
      }
      if (droid_count == MAX_DROIDS && pos == MAX_DROIDS) return;
      for (i = droid_count; i > pos; i--) {
        if (i < MAX_DROIDS) {
          droids[i] = droids[i - 1];
          droids[i - 1].pAdvertisedDevice = nullptr;
        } else {
          delete droids[i - 1].pAdvertisedDevice;
        }
      }
    }

    droids[pos].chipid = rawdata[rawdata_len - 1];
    droids[pos].affid = (rawdata[rawdata_len - 2] - 0x80) / 2;
    if (droids[pos].pAdvertisedDevice != nullptr) delete droids[pos].pAdvertisedDevice;
    droids[pos].pAdvertisedDevice = new BLEAdvertisedDevice(advertisedDevice);
    if (droid_count < MAX_DROIDS) droid_count++;
  }
};

// -----------------------------------------------------------------------
// Droid connection & audio functions
// -----------------------------------------------------------------------
void notifyCallback(BLERemoteCharacteristic* c, uint8_t* d, size_t l, bool n) {}

void droid_disconnect() {
  if (pClient != nullptr && pClient->isConnected()) pClient->disconnect();
}

bool droid_connect() { return droid_connect((const char*)nullptr); }

bool droid_connect(const char* addr_to_connect) {
  uint8_t login_value[] = { 0x22, 0x20, 0x01 };
  uint8_t cmd_a[] = { 0x27, 0x42, 0x0f, 0x44, 0x44, 0x00, 0x1f, 0x07 };
  uint8_t cmd_b[] = { 0x27, 0x42, 0x0f, 0x44, 0x44, 0x00, 0x18, 0x00 };

  droid_disconnect();

  if (addr_to_connect == nullptr) {
    if (!pClient->connect(droids[current_droid].pAdvertisedDevice)) return false;
#ifdef USE_NVS
    preferences.putString("saved_addr", droids[current_droid].pAdvertisedDevice->getAddress().toString().c_str());
#endif
  } else {
    BLEAddress connect_address(addr_to_connect);
    if (!pClient->connect(connect_address, BLE_ADDR_RANDOM)) return false;
  }

  pRemoteService = pClient->getService(serviceUUID);
  if (pRemoteService == nullptr) { droid_disconnect(); return false; }

  pRemoteCharacteristicCmd = pRemoteService->getCharacteristic(cmdUUID);
  if (pRemoteCharacteristicCmd == nullptr) { droid_disconnect(); return false; }
  pRemoteCharacteristicCmd->registerForNotify(notifyCallback);

  pRemoteCharacteristicNotify = pRemoteService->getCharacteristic(notifyUUID);
  if (pRemoteCharacteristicNotify == nullptr) { droid_disconnect(); return false; }
  pRemoteCharacteristicNotify->registerForNotify(notifyCallback);

  pRemoteCharacteristicCmd->writeValue(login_value, sizeof(login_value)); delay(100);
  pRemoteCharacteristicCmd->writeValue(login_value, sizeof(login_value)); delay(100);
  pRemoteCharacteristicCmd->writeValue(cmd_a, sizeof(cmd_a)); delay(100);
  pRemoteCharacteristicCmd->writeValue(cmd_b, sizeof(cmd_b)); delay(100);

  return true;
}

void droid_play_track() {
  static uint8_t cmd_set_group[]  = { 0x27, 0x42, 0x0f, 0x44, 0x44, 0x00, 0x1f, 0x07 };
  static uint8_t cmd_play_track[] = { 0x27, 0x42, 0x0f, 0x44, 0x44, 0x00, 0x18, 0x00 };

  if (pClient->isConnected() && pRemoteCharacteristicCmd != nullptr) {
    cmd_set_group[7] = current_group % 12;
    cmd_play_track[7] = current_track & 0xFF;
    pRemoteCharacteristicCmd->writeValue(cmd_set_group, sizeof(cmd_set_group)); delay(100);
    pRemoteCharacteristicCmd->writeValue(cmd_play_track, sizeof(cmd_play_track)); delay(100);
  }
}

void droid_set_volume() {
  static uint8_t cmd_set_volume[] = { 0x27, 0x42, 0x0f, 0x44, 0x44, 0x00, 0x0e, 0x1f };
  if (pClient->isConnected() && pRemoteCharacteristicCmd != nullptr) {
    cmd_set_volume[7] = (uint8_t)((droid_volume * 31 + 50) / 100);
    pRemoteCharacteristicCmd->writeValue(cmd_set_volume, sizeof(cmd_set_volume)); delay(100);
  }
}

void ble_scan() {
  droid_disconnect();
  droid_count = 0;
#if ESP_ARDUINO_VERSION_MAJOR >= 3
  BLEScanResults* foundDevices = pBLEScan->start(BLE_SCAN_TIME, false);
#else
  BLEScanResults foundDevices = pBLEScan->start(BLE_SCAN_TIME, false);
#endif
  pBLEScan->clearResults();
}

// -----------------------------------------------------------------------
// WiFi helpers
// -----------------------------------------------------------------------
bool wait_times_wifi_configured() {
  for (uint8_t i = 0; i < WIFI_NETWORK_COUNT; i++) {
    if (known_wifi_networks[i].ssid != nullptr &&
        strlen(known_wifi_networks[i].ssid) > 0 &&
        strcmp(known_wifi_networks[i].ssid, "your_wifi_name") != 0) {
      return true;
    }
  }
  return false;
}

uint8_t wifi_configured_network_count() {
  uint8_t count = 0;
  for (uint8_t i = 0; i < WIFI_NETWORK_COUNT; i++) {
    if (known_wifi_networks[i].ssid != nullptr &&
        strlen(known_wifi_networks[i].ssid) > 0 &&
        strcmp(known_wifi_networks[i].ssid, "your_wifi_name") != 0) {
      count++;
    }
  }
  return count;
}

void wifi_set_status(const char* status) {
  snprintf(wifi_last_status, sizeof(wifi_last_status), "%s", status);
}

void wifi_off() {
  WiFi.disconnect(false);
  WiFi.mode(WIFI_AP);  // keep AP running even when STA disconnects
  WiFi.softAP("DroidBeacon", "R2D2C3PO");
  wifi_set_status(msg_wifi_disconnected);
}

bool wifi_connect_known() {
  uint32_t start_time;

  if (WiFi.status() == WL_CONNECTED) {
    wifi_set_status(msg_wifi_connected);
    return true;
  }

  if (!wait_times_wifi_configured()) {
    wifi_set_status(msg_wifi_not_set);
    return false;
  }

  WiFi.mode(WIFI_AP_STA);
  WiFi.softAP("DroidBeacon", "R2D2C3PO");

  for (uint8_t i = 0; i < WIFI_NETWORK_COUNT; i++) {
    if (known_wifi_networks[i].ssid == nullptr ||
        strlen(known_wifi_networks[i].ssid) == 0 ||
        strcmp(known_wifi_networks[i].ssid, "your_wifi_name") == 0) {
      continue;
    }

    WiFi.disconnect(false);
    delay(100);
    WiFi.begin(known_wifi_networks[i].ssid, known_wifi_networks[i].password);
    wifi_set_status(msg_wifi_connecting);

    start_time = millis();
    while (WiFi.status() != WL_CONNECTED && millis() - start_time < WIFI_CONNECT_TIMEOUT) {
      delay(250);
    }

    if (WiFi.status() == WL_CONNECTED) {
      wifi_set_status(msg_wifi_connected);
      return true;
    }
  }

  wifi_set_status(msg_wifi_failed);
  return false;
}

#ifdef USE_NVS
bool wifi_has_saved_network() {
  return preferences.getString("wifi_ssid", "").length() > 0;
}

bool wifi_connect_saved() {
  String ssid = preferences.getString("wifi_ssid", "");
  String pass = preferences.getString("wifi_pass", "");
  if (ssid.length() == 0) return false;

  WiFi.mode(WIFI_AP_STA);
  WiFi.softAP("DroidBeacon", "R2D2C3PO");
  WiFi.disconnect(false);
  delay(100);
  WiFi.begin(ssid.c_str(), pass.c_str());
  wifi_set_status(msg_wifi_connecting);

  uint32_t start_time = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - start_time < WIFI_CONNECT_TIMEOUT) {
    delay(250);
  }

  if (WiFi.status() == WL_CONNECTED) {
    wifi_set_status(msg_wifi_connected);
    return true;
  }
  wifi_set_status(msg_wifi_failed);
  return false;
}
#endif

// tries the user-saved network (set via the web UI) first, then falls back
// to any networks compiled in via secrets.h
bool wifi_connect_any() {
  if (WiFi.status() == WL_CONNECTED) {
    wifi_set_status(msg_wifi_connected);
    return true;
  }
#ifdef USE_NVS
  if (wifi_connect_saved()) return true;
#endif
  return wifi_connect_known();
}

// -----------------------------------------------------------------------
// Web server JSON helper
// -----------------------------------------------------------------------
void sendJSON(int code, const String& json) {
  server.sendHeader("Access-Control-Allow-Origin", "*");
  server.send(code, "application/json", json);
}

String jsonEscape(const String& in) {
  String out;
  out.reserve(in.length() + 4);
  for (size_t i = 0; i < in.length(); i++) {
    char c = in[i];
    if (c == '"' || c == '\\') out += '\\';
    out += c;
  }
  return out;
}

// -----------------------------------------------------------------------
// HTML page (PROGMEM)
// -----------------------------------------------------------------------
const char HTML_PAGE[] PROGMEM = R"rawhtml(<!DOCTYPE html>
<html lang="en">
<head>
<meta charset="UTF-8">
<meta name="viewport" content="width=device-width, initial-scale=1.0">
<title>Droid Beacon Toolbox</title>
<style>
*{box-sizing:border-box;margin:0;padding:0}
body{background:#0a0a0f;color:#c8c8d0;font-family:'Courier New',Courier,monospace;min-height:100vh}
h1{text-align:center;color:#FFD700;padding:12px 0 6px;font-size:1.3em;letter-spacing:2px;text-shadow:0 0 10px #FFD70080}
.subtitle{text-align:center;color:#888;font-size:0.75em;margin-bottom:10px}
nav{display:flex;overflow-x:auto;background:#111118;border-bottom:2px solid #FFD70040}
nav button{flex:1;min-width:80px;padding:10px 8px;background:none;border:none;color:#888;cursor:pointer;font-family:inherit;font-size:0.8em;letter-spacing:1px;transition:all 0.2s;white-space:nowrap}
nav button.active{color:#FFD700;border-bottom:3px solid #FFD700;background:#1a1a25}
nav button:hover{color:#c8c8d0;background:#1a1a22}
.tab{display:none;padding:14px}
.tab.active{display:block}
.card{background:#111118;border:1px solid #2a2a3a;border-radius:6px;padding:14px;margin-bottom:12px}
.card h2{color:#FFD700;font-size:0.95em;margin-bottom:10px;letter-spacing:1px}
.card h3{color:#aaa;font-size:0.85em;margin:10px 0 6px}
button.btn{display:inline-block;padding:8px 18px;background:#1a1a28;border:1px solid #FFD70060;color:#FFD700;cursor:pointer;font-family:inherit;font-size:0.85em;border-radius:4px;margin:4px 2px;transition:all 0.2s}
button.btn:hover{background:#FFD700;color:#0a0a0f}
button.btn.danger{border-color:#CC000060;color:#CC0000}
button.btn.danger:hover{background:#CC0000;color:#fff}
button.btn.active-btn{background:#FFD700;color:#0a0a0f}
button.btn:disabled{opacity:0.4;cursor:default}
.status-bar{background:#0d0d18;border:1px solid #2a2a3a;border-radius:4px;padding:8px 12px;font-size:0.8em;color:#aaa;margin-bottom:10px}
.status-bar span{color:#FFD700}
table{width:100%;border-collapse:collapse;font-size:0.82em}
th{color:#FFD700;border-bottom:1px solid #2a2a3a;padding:6px 4px;text-align:left}
td{padding:6px 4px;border-bottom:1px solid #1a1a25;vertical-align:middle}
tr:hover td{background:#13131e}
.radio-list{max-height:220px;overflow-y:auto;margin:6px 0}
.radio-list label{display:flex;align-items:center;padding:6px 8px;border-radius:4px;cursor:pointer;font-size:0.85em;gap:8px}
.radio-list label:hover{background:#1a1a28}
.radio-list input[type=radio]{accent-color:#FFD700}
.subtabs{display:flex;flex-wrap:wrap;gap:4px;margin-bottom:10px}
.subtab{padding:5px 12px;background:#0d0d18;border:1px solid #2a2a3a;border-radius:4px;color:#888;cursor:pointer;font-family:inherit;font-size:0.78em}
.subtab.active{background:#1a1a28;border-color:#FFD700;color:#FFD700}
.subtabpanel{display:none}
.subtabpanel.active{display:block}
.spinner{display:inline-block;width:14px;height:14px;border:2px solid #FFD70040;border-top-color:#FFD700;border-radius:50%;animation:spin 0.8s linear infinite;vertical-align:middle;margin-right:6px}
@keyframes spin{to{transform:rotate(360deg)}}
input[type=number],input[type=text],input[type=password],select{background:#0d0d18;border:1px solid #2a2a3a;color:#c8c8d0;padding:5px 8px;border-radius:4px;font-family:inherit;font-size:0.85em;width:70px}
input[type=range]{accent-color:#FFD700;width:100%;margin:6px 0}
.hex-row{display:flex;flex-wrap:wrap;gap:6px;margin:8px 0}
.hex-row label{font-size:0.75em;color:#888;display:flex;flex-direction:column;align-items:center;gap:2px}
.hex-row input{width:54px}
.info{color:#888;font-size:0.78em;margin:4px 0}
.ok{color:#4CAF50}.err{color:#CC0000}.warn{color:#FFD700}
.rssi-bar{display:inline-block;width:40px;height:8px;background:#1a1a28;border-radius:2px;vertical-align:middle;overflow:hidden}
.rssi-fill{height:100%;background:#FFD700;border-radius:2px}
.sound-row{display:flex;align-items:center;gap:10px;flex-wrap:wrap;margin:6px 0}
.sound-row label{font-size:0.82em;color:#aaa}
.vol-row{display:flex;align-items:center;gap:10px;flex-wrap:wrap;margin:6px 0}
.vol-row label{font-size:0.82em;color:#aaa;min-width:60px}
#vol-display{color:#FFD700;font-size:1.1em;min-width:36px}
.beacon-status{background:#1a1a08;border:1px solid #FFD70080;border-radius:4px;padding:8px 12px;margin-bottom:10px;font-size:0.85em}
.beacon-status span{color:#FFD700}
</style>
</head>
<body>
<h1>&#9733; DROID BEACON TOOLBOX &#9733;</h1>
<div class="subtitle">Droid Depot Utility &bull; Black Spire Outpost</div>

<nav>
  <button class="active" onclick="showTab('scanner',this)">SCANNER</button>
  <button onclick="showTab('beacon',this)">BEACON</button>
  <button onclick="showTab('settings',this)">SETTINGS</button>
</nav>

<!-- SCANNER TAB -->
<div id="tab-scanner" class="tab active">
  <div class="card">
    <h2>&#x1F4E1; DROID SCANNER</h2>
    <p class="info">Scan for Droid Depot droids nearby via Bluetooth.</p>
    <button class="btn" id="scan-btn" onclick="doScan()">&#x1F50D; Scan for Droids</button>
    <span id="scan-spinner" style="display:none"><span class="spinner"></span>Scanning (~5s)...</span>
  </div>
  <div class="card" id="droids-card" style="display:none">
    <h2>FOUND DROIDS</h2>
    <table>
      <thead><tr><th>Name</th><th>Chip</th><th>Affiliation</th><th>Signal</th><th></th></tr></thead>
      <tbody id="droids-tbody"></tbody>
    </table>
  </div>
  <div class="card" id="connected-card" style="display:none">
    <h2>&#x1F916; DROID CONNECTED</h2>
    <div class="sound-row">
      <label>Group:</label>
      <input type="number" id="sound-group" min="0" max="11" value="0" style="width:60px">
      <label>Track:</label>
      <input type="number" id="sound-track" min="0" max="88" value="0" style="width:60px">
      <button class="btn" onclick="playSound()">&#9654; Play</button>
    </div>
    <div class="vol-row">
      <label>Volume:</label>
      <input type="range" id="vol-slider" min="0" max="100" value="100" oninput="document.getElementById('vol-display').textContent=this.value">
      <span id="vol-display">100</span>
      <button class="btn" onclick="setVolume()">Set</button>
    </div>
    <button class="btn danger" onclick="disconnectDroid()">Disconnect</button>
  </div>
</div>

<!-- BEACON TAB -->
<div id="tab-beacon" class="tab">
  <div id="beacon-active-bar" class="beacon-status" style="display:none">
    &#x1F4E1; Beacon Active: <span id="beacon-active-label">---</span>
    <button class="btn danger" style="float:right;margin:0" onclick="stopBeacon()">Stop Beacon</button>
  </div>
  <div class="subtabs">
    <button class="subtab active" onclick="showSubtab('loc',this)">Location</button>
    <button class="subtab" onclick="showSubtab('drd',this)">Droid</button>
    <button class="subtab" onclick="showSubtab('pad',this)">Datapad</button>
    <button class="subtab" onclick="showSubtab('rnd',this)">Random</button>
    <button class="subtab" onclick="showSubtab('exp',this)">Expert</button>
  </div>

  <!-- Location sub-tab -->
  <div id="subtab-loc" class="subtabpanel active card">
    <h2>LOCATION BEACON</h2>
    <div class="radio-list" id="loc-list"></div>
    <button class="btn" onclick="activateLocation()">&#x1F4E1; Activate</button>
  </div>

  <!-- Droid sub-tab -->
  <div id="subtab-drd" class="subtabpanel card">
    <h2>DROID BEACON</h2>
    <div class="radio-list" id="drd-list"></div>
    <button class="btn" onclick="activateDroid()">&#x1F4E1; Activate</button>
  </div>

  <!-- Datapad sub-tab -->
  <div id="subtab-pad" class="subtabpanel card">
    <h2>DATAPAD BEACON</h2>
    <p class="info">Emulate the Play Disney Parks app iBeacon for Galaxy's Edge.</p>
    <div class="radio-list" id="pad-list"></div>
    <button class="btn" onclick="activateDatapad()">&#x1F4E1; Activate</button>
  </div>

  <!-- Random sub-tab -->
  <div id="subtab-rnd" class="subtabpanel card">
    <h2>RANDOM BEACON</h2>
    <p class="info">Activate a randomly selected droid or location beacon.</p>
    <button class="btn" onclick="activateRandom()">&#x1F3B2; Activate Random</button>
    <div id="rnd-result" class="info" style="margin-top:8px"></div>
  </div>

  <!-- Expert sub-tab -->
  <div id="subtab-exp" class="subtabpanel card">
    <h2>EXPERT BEACON</h2>
    <p class="info">Set raw beacon bytes (hex 0-255). Type selects DROID or LOCATION encoding.</p>
    <div style="margin:8px 0">
      <label style="font-size:0.85em;color:#aaa">Type: </label>
      <select id="exp-type" style="width:auto">
        <option value="DROID">DROID</option>
        <option value="LOCATION">LOCATION</option>
      </select>
    </div>
    <div class="hex-row" id="exp-bytes-row"></div>
    <button class="btn" onclick="activateExpert()">&#x1F4E1; Activate Expert Beacon</button>
  </div>
</div>

<!-- SETTINGS TAB -->
<div id="tab-settings" class="tab">
  <div class="card">
    <h2>&#x2699; WIFI SETTINGS</h2>
    <div class="status-bar" id="wifi-status-bar">Loading...</div>
    <button class="btn" onclick="connectWifi()">Reconnect</button>
    <button class="btn danger" onclick="disconnectWifi()">Disconnect WiFi</button>
    <h3>Set Home Network</h3>
    <button class="btn" onclick="scanWifi()">&#x1F50D; Scan for Networks</button>
    <span id="wifi-scan-spinner" style="display:none"><span class="spinner"></span>Scanning...</span>
    <div class="radio-list" id="wifi-scan-list"></div>
    <input type="text" id="wifi-ssid-input" placeholder="Network name (SSID)" style="width:100%;margin:4px 0">
    <input type="password" id="wifi-pass-input" placeholder="Password" style="width:100%;margin:4px 0">
    <button class="btn" onclick="saveWifi()">Save &amp; Connect</button>
    <button class="btn danger" onclick="forgetWifi()">Forget Saved WiFi</button>
  </div>
  <div class="card">
    <h2>DEVICE INFO</h2>
    <div class="status-bar" id="device-info">Loading...</div>
  </div>
</div>

<script>
var connectedDroidIdx = -1;

 function showTab(id, btn) {
  document.querySelectorAll('.tab').forEach(t => t.classList.remove('active'));
  document.querySelectorAll('nav button').forEach(b => b.classList.remove('active'));
  document.getElementById('tab-' + id).classList.add('active');
  btn.classList.add('active');
  if (id === 'settings') refreshStatus();
}

 function showSubtab(id, btn) {
  document.querySelectorAll('.subtabpanel').forEach(p => p.classList.remove('active'));
  document.querySelectorAll('.subtab').forEach(b => b.classList.remove('active'));
  document.getElementById('subtab-' + id).classList.add('active');
  btn.classList.add('active');
}

 function rssiBar(rssi) {
  var pct = Math.max(0, Math.min(100, (rssi + 100) * 2));
  var color = pct > 60 ? '#4CAF50' : pct > 30 ? '#FFD700' : '#CC0000';
  return '<span class="rssi-bar"><span class="rssi-fill" style="width:' + pct + '%;background:' + color + '"></span></span> ' + rssi + 'dBm';
}

 function api(method, url, body) {
  var opts = { method: method, headers: {} };
  if (body) { opts.headers['Content-Type'] = 'application/x-www-form-urlencoded'; opts.body = body; }
  return fetch(url, opts).then(r => r.json());
}

 function doScan() {
  var btn = document.getElementById('scan-btn');
  var sp = document.getElementById('scan-spinner');
  btn.disabled = true; sp.style.display = 'inline';
  api('POST', '/api/scan').then(data => {
    btn.disabled = false; sp.style.display = 'none';
    renderDroids(data.droids || []);
  }).catch(() => { btn.disabled = false; sp.style.display = 'none'; });
}

 function renderDroids(droids) {
  var card = document.getElementById('droids-card');
  var tbody = document.getElementById('droids-tbody');
  tbody.innerHTML = '';
  if (!droids.length) { card.style.display = 'block'; tbody.innerHTML = '<tr><td colspan="5" style="color:#888;text-align:center">No droids found</td></tr>'; return; }
  card.style.display = 'block';
  droids.forEach(function(d, i) {
    var tr = document.createElement('tr');
    tr.innerHTML = '<td>' + esc(d.name) + '</td><td>0x' + d.chip.toString(16).toUpperCase().padStart(2,'0') + '</td><td>' + esc(d.affiliation) + '</td><td>' + rssiBar(d.rssi) + '</td><td><button class="btn" onclick="connectDroid(' + i + ')">Connect</button></td>';
    tbody.appendChild(tr);
  });
}

 function connectDroid(idx) {
  api('POST', '/api/droid/connect', 'idx=' + idx).then(data => {
    if (data.ok) { connectedDroidIdx = idx; document.getElementById('connected-card').style.display = 'block'; }
    else alert('Connect failed: ' + (data.error || 'unknown'));
  });
}

 function disconnectDroid() {
  api('POST', '/api/droid/disconnect').then(() => { connectedDroidIdx = -1; document.getElementById('connected-card').style.display = 'none'; });
}

 function playSound() {
  var g = document.getElementById('sound-group').value;
  var t = document.getElementById('sound-track').value;
  api('POST', '/api/droid/sound', 'group=' + g + '&track=' + t);
}

 function setVolume() {
  var v = document.getElementById('vol-slider').value;
  api('POST', '/api/droid/volume', 'volume=' + v);
}

// Beacon lists
 function loadBeaconLists() {
  api('GET', '/api/locations').then(data => {
    var el = document.getElementById('loc-list');
    el.innerHTML = '';
    (data || []).forEach(function(loc, i) {
      var lbl = document.createElement('label');
      lbl.innerHTML = '<input type="radio" name="loc" value="' + i + '"' + (i===0?' checked':'') + '> ' + esc(loc.name);
      el.appendChild(lbl);
    });
  });
  api('GET', '/api/personalities').then(data => {
    var el = document.getElementById('drd-list');
    el.innerHTML = '';
    (data || []).forEach(function(p, i) {
      var lbl = document.createElement('label');
      lbl.innerHTML = '<input type="radio" name="drd" value="' + i + '"' + (i===0?' checked':'') + '> ' + esc(p.name);
      el.appendChild(lbl);
    });
  });
  api('GET', '/api/datapads').then(data => {
    var el = document.getElementById('pad-list');
    el.innerHTML = '';
    (data || []).forEach(function(d, i) {
      var lbl = document.createElement('label');
      lbl.innerHTML = '<input type="radio" name="pad" value="' + i + '"' + (i===0?' checked':'') + '> ' + esc(d.name);
      el.appendChild(lbl);
    });
  });
  // Expert byte inputs
  var row = document.getElementById('exp-bytes-row');
  row.innerHTML = '';
  var labels = ['B0','B1','B2','B3','B4','B5','B6','B7'];
  labels.forEach(function(lbl, i) {
    var wrap = document.createElement('label');
    wrap.innerHTML = lbl + '<input type="number" id="exp-b' + i + '" min="0" max="255" value="0">';
    row.appendChild(wrap);
  });
}

 function activateLocation() {
  var sel = document.querySelector('input[name="loc"]:checked');
  if (!sel) return;
  api('POST', '/api/beacon/location', 'idx=' + sel.value).then(data => { if (data.ok) refreshBeaconStatus(); });
}
 function activateDroid() {
  var sel = document.querySelector('input[name="drd"]:checked');
  if (!sel) return;
  api('POST', '/api/beacon/droid', 'idx=' + sel.value).then(data => { if (data.ok) refreshBeaconStatus(); });
}
 function activateDatapad() {
  var sel = document.querySelector('input[name="pad"]:checked');
  if (!sel) return;
  api('POST', '/api/beacon/datapad', 'idx=' + sel.value).then(data => { if (data.ok) refreshBeaconStatus(); });
}
 function activateRandom() {
  api('POST', '/api/beacon/random').then(data => {
    if (data.ok) { document.getElementById('rnd-result').textContent = 'Active: ' + (data.name || ''); refreshBeaconStatus(); }
  });
}
 function stopBeacon() {
  api('POST', '/api/beacon/stop').then(() => { document.getElementById('beacon-active-bar').style.display = 'none'; });
}
 function activateExpert() {
  var bytes = [];
  for (var i = 0; i < 8; i++) bytes.push(parseInt(document.getElementById('exp-b' + i).value) || 0);
  var btype = document.getElementById('exp-type').value;
  api('POST', '/api/beacon/expert', 'type=' + btype + '&b0=' + bytes[0] + '&b1=' + bytes[1] + '&b2=' + bytes[2] + '&b3=' + bytes[3] + '&b4=' + bytes[4] + '&b5=' + bytes[5] + '&b6=' + bytes[6] + '&b7=' + bytes[7]).then(data => { if (data.ok) refreshBeaconStatus(); });
}

 function refreshBeaconStatus() {
  api('GET', '/api/status').then(data => {
    var bar = document.getElementById('beacon-active-bar');
    var lbl = document.getElementById('beacon-active-label');
    if (data.beaconActive) { bar.style.display = 'block'; lbl.textContent = data.beaconName || data.beaconType; }
    else { bar.style.display = 'none'; }
  });
}

// Settings / WiFi
 function refreshStatus() {
  api('GET', '/api/status').then(data => {
    var bar = document.getElementById('wifi-status-bar');
    var info = document.getElementById('device-info');
    var wifiStr = data.wifiConnected ? '<span class="ok">Connected</span> &bull; STA IP: <span>' + data.wifiIP + '</span>' : '<span class="warn">Not connected to internet</span>';
    if (data.wifiSavedSSID) wifiStr += ' &bull; Saved network: <span>' + esc(data.wifiSavedSSID) + '</span>';
    bar.innerHTML = 'AP: <span>' + data.apIP + '</span> &bull; ' + wifiStr;
    info.innerHTML = 'State: <span>' + data.state + '</span> &bull; Droids found: <span>' + data.droidCount + '</span> &bull; Droid connected: <span>' + (data.droidConnected ? 'Yes' : 'No') + '</span>';
  });
}
 function connectWifi() { api('POST', '/api/wifi/connect').then(() => { setTimeout(refreshStatus, 10000); }); }
 function disconnectWifi() { api('POST', '/api/wifi/off').then(() => setTimeout(refreshStatus, 1000)); }

 function scanWifi() {
  var sp = document.getElementById('wifi-scan-spinner');
  var list = document.getElementById('wifi-scan-list');
  sp.style.display = 'inline';
  list.innerHTML = '';
  api('GET', '/api/wifi/scan').then(data => {
    sp.style.display = 'none';
    if (!data.length) { list.innerHTML = '<div class="info">No networks found</div>'; return; }
    list.innerHTML = data.map(function(n) {
      var bars = Math.max(0, Math.min(4, Math.round((n.rssi + 100) / 15)));
      return '<label onclick="document.getElementById(\'wifi-ssid-input\').value=' + JSON.stringify(n.ssid) + '">' +
        (n.secure ? '&#x1F512; ' : '&#x1F513; ') + esc(n.ssid) +
        ' <span class="rssi-bar"><span class="rssi-fill" style="width:' + (bars * 25) + '%"></span></span></label>';
    }).join('');
  }).catch(() => { sp.style.display = 'none'; });
}

 function saveWifi() {
  var ssid = document.getElementById('wifi-ssid-input').value.trim();
  var pass = document.getElementById('wifi-pass-input').value;
  if (!ssid) { alert('Enter a network name (SSID) first.'); return; }
  api('POST', '/api/wifi/save', 'ssid=' + encodeURIComponent(ssid) + '&password=' + encodeURIComponent(pass)).then(() => {
    setTimeout(refreshStatus, 10000);
  });
}

 function forgetWifi() {
  api('POST', '/api/wifi/forget').then(() => {
    document.getElementById('wifi-ssid-input').value = '';
    document.getElementById('wifi-pass-input').value = '';
    refreshStatus();
  });
}

 function esc(s) { return String(s).replace(/&/g,'&amp;').replace(/</g,'&lt;').replace(/>/g,'&gt;').replace(/"/g,'&quot;'); }

// Init
window.addEventListener('load', function() {
  loadBeaconLists();
  refreshBeaconStatus();
  refreshStatus();
});
</script>
</body>
</html>
)rawhtml";

// -----------------------------------------------------------------------
// API Handlers
// -----------------------------------------------------------------------

void handleRoot() {
  server.sendHeader("Access-Control-Allow-Origin", "*");
  server.send_P(200, "text/html", HTML_PAGE);
}

void handleStatus() {
  String beaconType = "NONE";
  String beaconName = "";
  bool beaconActive = (state == BEACON_ACTIVE || state == BEACON_EXPERT_ACTIVE);

  if (beaconActive) {
    if (beacon.type == DROID) {
      beaconType = "DROID";
      personality_t* p = get_droid_personality(beacon.setting[BEACON_PARAM_DROID_ID]);
      beaconName = (p != nullptr) ? p->name : "Unknown";
    } else if (beacon.type == IBEACON) {
      beaconType = "DATAPAD";
      uint8_t di = beacon.setting[0];
      if (di < DATAPADS_SIZE) beaconName = datapads[di].name;
    } else {
      beaconType = "LOCATION";
      if (current_location_idx < LOCATIONS_SIZE)
        beaconName = locations[current_location_idx].name;
      else {
        location_t* l = get_location(beacon.setting[BEACON_PARAM_LCTN_ID]);
        if (l) beaconName = l->name;
      }
    }
  }

  String stateStr = "idle";
  if (state == SCANNER_SCANNING)  stateStr = "scanning";
  else if (beaconActive)           stateStr = "beacon_active";
  else if (state == SCANNER_CONNECTED || state == CONNECTED_MENU || state == SOUND_GROUP || state == SOUND_TRACK || state == SOUND_PLAY || state == SOUND_PLAYING || state == VOLUME_UP || state == VOLUME_DOWN || state == VOLUME_TEST || state == VOLUME_TESTING)
    stateStr = "droid_connected";

  bool droidConnected = (pClient != nullptr && pClient->isConnected());
  bool wifiConnected  = (WiFi.status() == WL_CONNECTED);
  String staIP = wifiConnected ? WiFi.localIP().toString() : "";
  String apIP  = WiFi.softAPIP().toString();
#ifdef USE_NVS
  String savedSsid = preferences.getString("wifi_ssid", "");
#else
  String savedSsid = "";
#endif

  String json = "{";
  json += "\"state\":\"" + stateStr + "\",";
  json += "\"beaconActive\":" + String(beaconActive ? "true" : "false") + ",";
  json += "\"beaconType\":\"" + beaconType + "\",";
  json += "\"beaconId\":" + String(beaconActive ? beacon.setting[0] : 0) + ",";
  json += "\"beaconName\":\"" + beaconName + "\",";
  json += "\"droidConnected\":" + String(droidConnected ? "true" : "false") + ",";
  json += "\"droidCount\":" + String(droid_count) + ",";
  json += "\"wifiConnected\":" + String(wifiConnected ? "true" : "false") + ",";
  json += "\"wifiIP\":\"" + staIP + "\",";
  json += "\"wifiSavedSSID\":\"" + jsonEscape(savedSsid) + "\",";
  json += "\"apIP\":\"" + apIP + "\"";
  json += "}";

  sendJSON(200, json);
}

void handleScan() {
  ble_scan();
  current_droid = 0;
  state = SCANNER_RESULTS;

  // Build JSON array of droids
  String json = "{\"ok\":true,\"count\":" + String(droid_count) + ",\"droids\":[";
  for (uint8_t i = 0; i < droid_count; i++) {
    if (i > 0) json += ",";
    personality_t* p = get_droid_personality(droids[i].chipid);
    affiliaton_t*  a = get_droid_affiliation(droids[i].affid);
    String name = (p != nullptr) ? p->name : String("Unknown (0x") + String(droids[i].chipid, HEX) + ")";
    String aff  = (a != nullptr) ? a->name : String("Unknown");
    String addr = droids[i].pAdvertisedDevice->getAddress().toString().c_str();
    int rssi = droids[i].pAdvertisedDevice->getRSSI();
    json += "{\"idx\":" + String(i) + ",";
    json += "\"name\":\"" + name + "\",";
    json += "\"chip\":" + String(droids[i].chipid) + ",";
    json += "\"affiliation\":\"" + aff + "\",";
    json += "\"address\":\"" + addr + "\",";
    json += "\"rssi\":" + String(rssi) + "}";
  }
  json += "]}";
  sendJSON(200, json);
}

void handleLocations() {
  String json = "[";
  for (uint8_t i = 0; i < LOCATIONS_SIZE; i++) {
    if (i > 0) json += ",";
    json += "{\"idx\":" + String(i) + ",\"id\":" + String(locations[i].id) + ",\"name\":\"" + String(locations[i].name) + "\"}";
  }
  json += "]";
  sendJSON(200, json);
}

void handlePersonalities() {
  String json = "[";
  bool first = true;
  for (uint8_t i = 0; i < emulatable_personalities_size; i++) {
    if (!first) json += ",";
    first = false;
    json += "{\"idx\":" + String(i) + ",\"id\":" + String(emulatable_personalities[i]->id) + ",\"name\":\"" + String(emulatable_personalities[i]->name) + "\"}";
  }
  json += "]";
  sendJSON(200, json);
}

void handleDatapads() {
  String json = "[";
  for (uint8_t i = 0; i < DATAPADS_SIZE; i++) {
    if (i > 0) json += ",";
    json += "{\"idx\":" + String(i) + ",\"name\":\"" + String(datapads[i].name) + "\"}";
  }
  json += "]";
  sendJSON(200, json);
}

void handleBeaconLocation() {
  if (!server.hasArg("idx")) { sendJSON(400, "{\"ok\":false,\"error\":\"missing idx\"}"); return; }
  uint8_t idx = (uint8_t)server.arg("idx").toInt();
  if (pAdvertising) pAdvertising->stop();
  set_location_beacon_by_index(idx);
  init_advertisement_data(nullptr);
  set_payload_from_beacon();
  pAdvertising->start();
  state = BEACON_ACTIVE;

  personality_t* p = nullptr;
  location_t* l = &locations[idx < LOCATIONS_SIZE ? idx : 0];
  String json = "{\"ok\":true,\"beaconType\":\"LOCATION\",\"name\":\"" + String(l->name) + "\"}";
  sendJSON(200, json);
}

void handleBeaconDroid() {
  if (!server.hasArg("idx")) { sendJSON(400, "{\"ok\":false,\"error\":\"missing idx\"}"); return; }
  uint8_t idx = (uint8_t)server.arg("idx").toInt();
  if (idx >= emulatable_personalities_size) idx = 0;
  if (pAdvertising) pAdvertising->stop();
  set_droid_beacon(emulatable_personalities[idx]->id);
  init_advertisement_data(nullptr);
  set_payload_from_beacon();
  pAdvertising->start();
  state = BEACON_ACTIVE;
  String json = "{\"ok\":true,\"beaconType\":\"DROID\",\"name\":\"" + String(emulatable_personalities[idx]->name) + "\"}";
  sendJSON(200, json);
}

void handleBeaconDatapad() {
  if (!server.hasArg("idx")) { sendJSON(400, "{\"ok\":false,\"error\":\"missing idx\"}"); return; }
  uint8_t idx = (uint8_t)server.arg("idx").toInt();
  if (idx >= DATAPADS_SIZE) idx = 0;
  if (pAdvertising) pAdvertising->stop();
  set_ibeacon(idx);
  init_advertisement_data(nullptr);
  set_payload_from_beacon();
  pAdvertising->start();
  state = BEACON_ACTIVE;
  String json = "{\"ok\":true,\"beaconType\":\"DATAPAD\",\"name\":\"" + String(datapads[idx].name) + "\"}";
  sendJSON(200, json);
}

void handleBeaconRandom() {
  if (pAdvertising) pAdvertising->stop();
  set_random_beacon();
  init_advertisement_data(nullptr);
  set_payload_from_beacon();
  pAdvertising->start();
  state = BEACON_ACTIVE;
  String name;
  if (beacon.type == DROID) {
    personality_t* p = get_droid_personality(beacon.setting[BEACON_PARAM_DROID_ID]);
    name = (p != nullptr) ? p->name : "Unknown";
  } else {
    location_t* l = get_location(beacon.setting[BEACON_PARAM_LCTN_ID]);
    name = (l != nullptr) ? l->name : "Unknown";
  }
  String json = "{\"ok\":true,\"beaconType\":\"" + String(beacon.type == DROID ? "DROID" : "LOCATION") + "\",\"name\":\"" + name + "\"}";
  sendJSON(200, json);
}

void handleBeaconStop() {
  if (pAdvertising) pAdvertising->stop();
  state = TOP_MENU;
  next_beacon_time = 0;
  sendJSON(200, "{\"ok\":true}");
}

void handleDroids() {
  String json = "{\"count\":" + String(droid_count) + ",\"droids\":[";
  for (uint8_t i = 0; i < droid_count; i++) {
    if (i > 0) json += ",";
    personality_t* p = get_droid_personality(droids[i].chipid);
    affiliaton_t*  a = get_droid_affiliation(droids[i].affid);
    String name = (p != nullptr) ? p->name : String("Unknown");
    String aff  = (a != nullptr) ? a->name : String("Unknown");
    int rssi = droids[i].pAdvertisedDevice->getRSSI();
    json += "{\"idx\":" + String(i) + ",\"name\":\"" + name + "\",\"chip\":" + String(droids[i].chipid) + ",\"affiliation\":\"" + aff + "\",\"rssi\":" + String(rssi) + "}";
  }
  json += "]}";
  sendJSON(200, json);
}

void handleDroidConnect() {
  if (!server.hasArg("idx")) { sendJSON(400, "{\"ok\":false,\"error\":\"missing idx\"}"); return; }
  uint8_t idx = (uint8_t)server.arg("idx").toInt();
  if (idx >= droid_count) { sendJSON(400, "{\"ok\":false,\"error\":\"invalid idx\"}"); return; }
  current_droid = idx;
  if (droid_connect()) {
    state = CONNECTED_MENU;
    sendJSON(200, "{\"ok\":true}");
  } else {
    state = SCANNER_RESULTS;
    sendJSON(200, "{\"ok\":false,\"error\":\"connection failed\"}");
  }
}

void handleDroidDisconnect() {
  droid_disconnect();
  state = SCANNER_RESULTS;
  sendJSON(200, "{\"ok\":true}");
}

void handleDroidSound() {
  if (server.hasArg("group")) current_group = (uint8_t)server.arg("group").toInt() % 12;
  if (server.hasArg("track")) current_track = (uint8_t)server.arg("track").toInt() & 0xFF;
  droid_play_track();
  sendJSON(200, "{\"ok\":true,\"group\":" + String(current_group) + ",\"track\":" + String(current_track) + "}");
}

void handleDroidVolume() {
  if (server.hasArg("volume")) {
    int v = server.arg("volume").toInt();
    droid_volume = (int8_t)constrain(v, 0, 100);
  }
  droid_set_volume();
  sendJSON(200, "{\"ok\":true,\"volume\":" + String(droid_volume) + "}");
}

void handleWifiConnect() {
  state = SETTINGS_WIFI_CONNECTING;
  // respond immediately, connection happens in loop
  sendJSON(200, "{\"ok\":true,\"message\":\"Connecting...\"}");
  action_pending = true;
}

void handleWifiOff() {
  wifi_off();
  state = TOP_MENU;
  sendJSON(200, "{\"ok\":true}");
}

void handleWifiScan() {
  int n = WiFi.scanNetworks();
  String json = "[";
  for (int i = 0; i < n; i++) {
    if (i) json += ",";
    json += "{\"ssid\":\"" + jsonEscape(WiFi.SSID(i)) + "\",";
    json += "\"rssi\":" + String(WiFi.RSSI(i)) + ",";
    json += "\"secure\":" + String(WiFi.encryptionType(i) != WIFI_AUTH_OPEN ? "true" : "false") + "}";
  }
  json += "]";
  WiFi.scanDelete();
  sendJSON(200, json);
}

void handleWifiSave() {
  String ssid = server.hasArg("ssid") ? server.arg("ssid") : "";
  String pass = server.hasArg("password") ? server.arg("password") : "";
  ssid.trim();

  if (ssid.length() == 0) {
    sendJSON(400, "{\"ok\":false,\"error\":\"SSID required\"}");
    return;
  }

#ifdef USE_NVS
  preferences.putString("wifi_ssid", ssid);
  preferences.putString("wifi_pass", pass);
#endif

  state = SETTINGS_WIFI_CONNECTING;
  sendJSON(200, "{\"ok\":true,\"message\":\"Saved. Connecting...\"}");
  action_pending = true;
}

void handleWifiForget() {
#ifdef USE_NVS
  preferences.remove("wifi_ssid");
  preferences.remove("wifi_pass");
#endif
  wifi_off();
  state = TOP_MENU;
  sendJSON(200, "{\"ok\":true}");
}

void handleBeaconExpert() {
  // Read type
  String btype = server.hasArg("type") ? server.arg("type") : "DROID";
  beacon.type = (btype == "LOCATION") ? LOCATION : DROID;

  // Read 8 bytes
  for (uint8_t i = 0; i < NUM_BEACON_PARAMS; i++) {
    String key = "b" + String(i);
    if (server.hasArg(key)) beacon.setting[i] = (uint8_t)server.arg(key).toInt();
  }

  if (pAdvertising) pAdvertising->stop();

  if (beacon.type == DROID && server.hasArg("b3") && server.arg("b3").toInt() != 0) {
    init_advertisement_data(ble_adv_name_droid);
  } else {
    init_advertisement_data(nullptr);
  }

  set_payload_from_beacon();
  pAdvertising->start();
  state = BEACON_EXPERT_ACTIVE;

  sendJSON(200, "{\"ok\":true}");
}

// -----------------------------------------------------------------------
// setup()
// -----------------------------------------------------------------------
void setup() {
  SERIAL_BEGIN(115200);

  // Initialize BLE
  BLEDevice::init(ble_adv_name);
  pClient = BLEDevice::createClient();

  pBLEScan = BLEDevice::getScan();
  pBLEScan->setAdvertisedDeviceCallbacks(new MyAdvertisedDeviceCallbacks());
  pBLEScan->setActiveScan(true);
  pBLEScan->setInterval(100);
  pBLEScan->setWindow(99);

  pAdvertising = BLEDevice::getAdvertising();
  oScanResponseData.setName(ble_adv_name);
  pAdvertising->setScanResponseData(oScanResponseData);

  // Initialize droid array
  for (uint8_t i = 0; i < MAX_DROIDS; i++) droids[i].pAdvertisedDevice = nullptr;

  // Populate emulatable personalities
  emulatable_personalities_size = 0;
  for (uint8_t i = 0; i < DROID_PERSONALITIES_SIZE; i++) {
    if (droid_personalities[i].emulatable != 0) {
      emulatable_personalities[emulatable_personalities_size++] = &droid_personalities[i];
    }
  }

  set_random_beacon();

  // Initialize NVS
#ifdef USE_NVS
  preferences.begin(PREF_APP_NAME, false);
#endif

  // Start WiFi: AP always on, try STA if configured
  WiFi.mode(WIFI_AP_STA);
  WiFi.softAP("DroidBeacon", "R2D2C3PO");
  SERIAL_PRINT("AP IP: ");
  SERIAL_PRINTLN(WiFi.softAPIP().toString().c_str());

#ifdef USE_NVS
  if (wifi_has_saved_network() || wait_times_wifi_configured()) {
    wifi_connect_any();
  }
#else
  if (wait_times_wifi_configured()) {
    wifi_connect_known();
  }
#endif

  // Register web server routes
  server.on("/",                   HTTP_GET,  handleRoot);
  server.on("/api/status",         HTTP_GET,  handleStatus);
  server.on("/api/scan",           HTTP_POST, handleScan);
  server.on("/api/locations",      HTTP_GET,  handleLocations);
  server.on("/api/personalities",  HTTP_GET,  handlePersonalities);
  server.on("/api/datapads",       HTTP_GET,  handleDatapads);
  server.on("/api/beacon/location",HTTP_POST, handleBeaconLocation);
  server.on("/api/beacon/droid",   HTTP_POST, handleBeaconDroid);
  server.on("/api/beacon/datapad", HTTP_POST, handleBeaconDatapad);
  server.on("/api/beacon/random",  HTTP_POST, handleBeaconRandom);
  server.on("/api/beacon/stop",    HTTP_POST, handleBeaconStop);
  server.on("/api/beacon/expert",  HTTP_POST, handleBeaconExpert);
  server.on("/api/droids",         HTTP_GET,  handleDroids);
  server.on("/api/droid/connect",  HTTP_POST, handleDroidConnect);
  server.on("/api/droid/disconnect",HTTP_POST,handleDroidDisconnect);
  server.on("/api/droid/sound",    HTTP_POST, handleDroidSound);
  server.on("/api/droid/volume",   HTTP_POST, handleDroidVolume);
  server.on("/api/wifi/connect",   HTTP_POST, handleWifiConnect);
  server.on("/api/wifi/off",       HTTP_POST, handleWifiOff);
  server.on("/api/wifi/scan",      HTTP_GET,  handleWifiScan);
  server.on("/api/wifi/save",      HTTP_POST, handleWifiSave);
  server.on("/api/wifi/forget",    HTTP_POST, handleWifiForget);

  server.begin();
  SERIAL_PRINTLN("Web server started.");
  SERIAL_PRINTLN("Ready! Connect to WiFi 'DroidBeacon' (pass: R2D2C3PO) then browse to http://192.168.4.1");
}

// -----------------------------------------------------------------------
// loop()
// -----------------------------------------------------------------------
void loop() {
  server.handleClient();

  switch (state) {
    case SETTINGS_WIFI_CONNECTING:
      if (action_pending) {
        action_pending = false;
        wifi_connect_any();
        state = TOP_MENU;
      }
      break;

    case SETTINGS_WIFI_OFF:
      wifi_off();
      state = TOP_MENU;
      break;

    case SCANNER_SCANNING:
      ble_scan();
      current_droid = 0;
      state = SCANNER_RESULTS;
      break;

    case SCANNER_CONNECTING:
      if (droid_connect()) {
        state = SCANNER_CONNECTED;
      } else {
        state = SCANNER_CONNECT_FAILED;
      }
      break;

    case SCANNER_CONNECTED:
      delay(500);
      state = CONNECTED_MENU;
      break;

    case SCANNER_CONNECT_FAILED:
      delay(500);
      state = SCANNER_RESULTS;
      break;

    case SOUND_PLAYING:
      droid_play_track();
      state = SOUND_PLAY;
      break;

    case VOLUME_TESTING:
      droid_set_volume();
      droid_play_track();
      state = VOLUME_TEST;
      break;

    case BEACON_ACTIVE:
    case BEACON_EXPERT_ACTIVE:
      if (next_beacon_time != 0 && millis() >= next_beacon_time) {
        pAdvertising->stop();
        set_rotating_beacon();
        next_beacon_time = millis() + (beacon_rotate_interval * 10000);
        init_advertisement_data(nullptr);
        set_payload_from_beacon();
        pAdvertising->start();
      }
      break;

    default:
      break;
  }
}
