// Install board esp32 by espressif systems
// Installed libraries M5Unified + M5GFX and NimBLE-Arduino
// --
// setup as esp32s3-dev module 
// USB CDC on boot
// Flash Size: 8MB
// Partition Scheme: Huge APP (3MB No OTA/1MB SPIFFS)
// PSRAM: OPI PSRAM
// --
// M5StickS3_se3minit_companion.ino
//

#include <M5Unified.h>
#include <NimBLEDevice.h>
#include <Preferences.h>
#include <math.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>

// Target Airwheel SE3MiniT MAC & GATT UUIDs
// enter you suitcases BT MAC addresss here
static const char* TARGET_MAC = "00:00:00:00:00:00";
static NimBLEUUID SERVICE_UUID("226c0000-6476-4566-7562-66734470666d");
static NimBLEUUID CHAR_WRITE_UUID("226c00aa-6476-4566-7562-66734470666d");
static NimBLEUUID CHAR_NOTIFY_UUID("226c00bb-6476-4566-7562-66734470666d");

// c3nav Indoor Wi-Fi Positioning Config (Update for 40C3 with c3nav secret id/api key)
static const char* C3NAV_WIFI_SSID = "40C3-open";
static const char* C3NAV_WIFI_PASS = ""; // Empty for open network, or set WPA2 password
static const char* C3NAV_API_URL   = "https://c3nav.de";
static const char* C3NAV_API_KEY   = "YOUR_C3NAV_API_KEY";

// Home Tests - against your machine running c3nav_mockup.py - yes http only!
// static const char* C3NAV_WIFI_SSID = "Wifi-network";
// static const char* C3NAV_WIFI_PASS = "password";
// static const char* C3NAV_API_URL   = "http://c3nav_mockup.py-machine-IP:8080/api/v2/positioning/locate/"; /
// static const char* C3NAV_API_KEY   = "test_key";

// Custom Header Color: HTML #093a5d -> RGB565 0x09CB
static const uint16_t HEADER_BLUE = 0x09CB;

static NimBLEClient* pClient = nullptr;
static NimBLERemoteCharacteristic* pWriteChar = nullptr;
static NimBLERemoteCharacteristic* pNotifyChar = nullptr;

Preferences prefs;
M5Canvas canvas(&M5.Display);

// Page Navigation (0=Dashboard, 1=Odometer, 2=RemoteDrive, 3=SettingsMenu, 4=CalWizard)
enum Page { PAGE_DASH = 0, PAGE_ODO = 1, PAGE_DRIVE = 2, PAGE_MENU = 3, PAGE_CAL = 4 };
uint8_t currentPage = PAGE_DASH;

// Live Telemetry State
volatile uint8_t  speedKmh    = 0;
volatile uint16_t rawAdc      = 0;
volatile uint8_t  voltageV    = 0;
volatile uint8_t  rawBatPct   = 0;
volatile uint8_t  motorLoad   = 0;
volatile uint8_t  workMode    = 0x01;
volatile bool     connected   = false;
volatile bool     needsRedraw = true;

// Odometer & Trip State (integrated from live speed + persisted in NVS)
double tripMeters       = 0.0;
double totalMeters      = 0.0;
double lastSavedMeters  = 0.0;
unsigned long lastOdoMs = 0;

// Persistent User Settings (All saved in NVS Flash)
uint8_t gearMode            = 0x00;  // 0x00=LOW, 0x01=HIGH
uint8_t lightColor          = 0x00;  // 0x00..0x07
uint8_t lightEffect         = 0x00;  // 0x00..0x04
uint8_t ledBrightness       = 10;    // 10 .. 100 in steps of 10 (Saved in NVS)
bool    isUnlocked          = true;
bool    alarmActive         = false;
bool    revBeepEnabled      = true;  // Reversing / Remote Beep ON/OFF
bool    bellPulseMode       = false; // false = SOLID, true = PULSE
bool    batCalcMode         = true;  // true = CALC (10S), false = RAW (ESC)
float   batCalVolts         = 0.0f;  // -2.0V .. +2.0V in 0.5V steps
uint8_t revSensIdx          = 1;     // 0=LOW (-0.22), 1=MED (-0.12), 2=HIGH (-0.06)
bool c3navEnabled             = false; // Saved in NVS ("c3nav_on"), toggled in Settings

const float REV_THRESHOLDS[3] = { -0.14f, -0.07f, -0.03f };
const char* REV_SENS_NAMES[3] = { "LOW", "MED", "HIGH" };

// c3nav Runtime State
bool c3navScanning            = false;
unsigned long lastC3navScanMs = 0;
char c3navStatus[24]          = "OFF";

// 6-Axis IMU Guided Calibration & Reverse Detector State
bool    imuCalibrated       = false;
bool    baseInitialized     = false;
float   baseAx = 0.0f, baseAy = 0.0f, baseAz = 0.0f;
float   baseGx = 0.0f, baseGy = 0.0f, baseGz = 0.0f;
float   fwdAx  = 0.0f, fwdAy  = 0.0f, fwdAz  = 0.0f;
float   fwdGx  = 0.0f, fwdGy  = 0.0f, fwdGz  = 0.0f;

// Calibration Wizard Variables
uint8_t calStep             = 0;
unsigned long calTimerMs    = 0;
float   calSumAx = 0.0f, calSumAy = 0.0f, calSumAz = 0.0f;
float   calSumGx = 0.0f, calSumGy = 0.0f, calSumGz = 0.0f;
uint16_t calSamples         = 0;
float   calFwdAx = 0.0f, calFwdAy = 0.0f, calFwdAz = 0.0f;
float   calFwdGx = 0.0f, calFwdGy = 0.0f, calFwdGz = 0.0f;

// Runtime Reverse Launch Evaluation
uint8_t prevMotorLoad       = 0;
unsigned long stoppedSinceMs = 0;
unsigned long launchStartMs = 0;
float   launchImpulse       = 0.0f;
float   lastLaunchScore     = 0.0f;
uint8_t launchCount         = 0;
bool    launchEvaluating    = false;
bool    isImuReversing      = false;

// Runtime Bell & Menu State
bool    manualBellHeld      = false;
bool    bellState           = false;
unsigned long lastBellMs    = 0;
uint8_t menuCursor          = 0;

// Remote Drive & Brake State
const int8_t DRIVE_PRESETS[3]  = { 50, 80, -35 };
const char*  DRIVE_LABELS[3]   = { "FWD 50%", "FWD 80%", "REV -35%" };
uint8_t      drivePresetIdx    = 0;
bool         driveArmed        = false;
bool         driveActive       = false;
unsigned long brakeBannerUntil = 0;
unsigned long lastHeartbeatMs  = 0;

const char* COLOR_NAMES[8] = {
  "White", "Red", "Blue", "Green", "Pink", "Turquoise", "Yellow", "Red&Skin"
};

const char* EFFECT_NAMES[5] = {
  "Off", "Waning", "Blinking", "Solid On", "Chill RGB"
};

// Fine 10S Li-Ion Percentage Calculator with ADC - Is broken right now? - remove
//uint8_t getDisplayedBatteryPct() {
//  if (!batCalcMode) return rawBatPct;
//  float fineVolts = (float)voltageV + ((float)(rawAdc & 0xFF) / 256.0f);
//  if (fineVolts <= 30.0f) return 0;
//  if (fineVolts >= 42.0f) return 100;
//  return (uint8_t)(((fineVolts - 30.0f) / 12.0f) * 100.0f + 0.5f);
//}

// Li-Ion Percentage Calculator with Voltage only (can be finetuned against multimeter reading with batCalVolts)
//uint8_t getDisplayedBatteryPct() {
//  if (!batCalcMode) return rawBatPct;
//  float calVolts = (float)voltageV + batCalVolts;
//  if (calVolts <= 30.0f) return 0;
//  if (calVolts >= 42.0f) return 100;
//  return (uint8_t)(((calVolts - 30.0f) / 12.0f) * 100.0f + 0.5f);
//}

// Next iteration for a better Battery Indicator - table taken from https://em3ev.com/ebike-battery-voltage-chart/
// (can be finetuned against multimeter reading with batCalVolts)
uint8_t getDisplayedBatteryPct() {
  if (!batCalcMode) return rawBatPct;

  float v = (float)voltageV + batCalVolts;
  if (v <= 30.0f) return 0;
  if (v >= 42.0f) return 100;

  // EM3ev 36V (10S) voltage curve: 0% to 100% in 10% steps
  static const float vTable[11] = {
    30.0f, 32.7f, 33.8f, 34.8f, 35.8f, 36.9f, 37.9f, 38.9f, 39.9f, 41.0f, 42.0f
  };

  for (uint8_t i = 0; i < 10; i++) {
    if (v <= vTable[i + 1]) {
      float span = vTable[i + 1] - vTable[i];
      float frac = (v - vTable[i]) / span;
      return (uint8_t)((i * 10.0f) + (frac * 10.0f) + 0.5f);
    }
  }
  return 100;
}

// --- Save All User Settings to NVS Flash ---
void saveSettings() {
  prefs.putUChar("gear", gearMode);
  prefs.putUChar("color", lightColor);
  prefs.putUChar("effect", lightEffect);
  prefs.putUChar("led_brt", ledBrightness);
  prefs.putBool("unlocked", isUnlocked);
  prefs.putBool("alarm", alarmActive);
  prefs.putBool("rev_beep", revBeepEnabled);
  prefs.putBool("bell_pulse", bellPulseMode);
  prefs.putBool("bat_calc", batCalcMode);
  prefs.putFloat("bat_cal", batCalVolts);
  prefs.putUChar("rev_sens", revSensIdx);
  prefs.putBool("c3nav_on", c3navEnabled);
}

// --- Packet Helpers ---
bool sendPkt16(uint8_t index, uint8_t value) {
  if (!connected || pWriteChar == nullptr) return false;
  uint8_t buf[16];
  memset(buf, 0xFF, sizeof(buf));
  if (index < 16) *(buf + index) = value;
  return pWriteChar->writeValue(buf, sizeof(buf), true);
}

bool sendPkt18(uint8_t idx16, uint8_t idx17) {
  if (!connected || pWriteChar == nullptr) return false;
  uint8_t buf[18];
  memset(buf, 0xFF, sizeof(buf));
  *(buf + 16) = idx16;
  *(buf + 17) = idx17;
  return pWriteChar->writeValue(buf, sizeof(buf), true);
}

bool sendLedBrightness(uint8_t pct) {
  if (!connected || pWriteChar == nullptr) return false;
  char cmd[20];
  int len = snprintf(cmd, sizeof(cmd), "AT+BRIGH=%u,1", pct);
  return pWriteChar->writeValue((uint8_t*)cmd, len, true);
}

void chimeBell(uint8_t times) {
  for (uint8_t i = 0; i < times; i++) {
    sendPkt16(14, 0x01);
    delay(120);
    sendPkt16(14, 0x00);
    if (i + 1 < times) delay(100);
  }
}

void applySavedSettingsToSuitcase() {
  sendPkt16(4, isUnlocked ? 0x01 : 0x00);
  delay(50);
  sendPkt16(15, gearMode);
  delay(50);
  sendPkt16(12, lightColor);
  delay(50);
  sendPkt16(13, lightEffect);
  delay(20);
  sendLedBrightness(ledBrightness);
  delay(50);
  sendPkt16(0, alarmActive ? 0x01 : 0x00);
}

void armRemoteDrive() {
  if (driveArmed || !connected) return;
  sendPkt16(4, 0x01);
  delay(80);
  sendPkt16(15, 0x01);
  delay(80);
  sendPkt18(0xFF, 0x02);
  delay(120);
  driveArmed = true;
}

void triggerBrakeAndDisarm() {
  driveActive = false;
  brakeBannerUntil = millis() + 1500;
  if (!connected) {
    driveArmed = false;
    needsRedraw = true;
    return;
  }
  sendPkt18(0x00, 0x02);
  delay(80);
  sendPkt18(0x00, 0x01);
  delay(80);
  sendPkt16(15, gearMode);
  driveArmed = false;
  needsRedraw = true;
}

void saveOdometerIfNeeded(bool force = false) {
  if (force || (totalMeters - lastSavedMeters >= 50.0)) {
    prefs.putDouble("total_m", totalMeters);
    lastSavedMeters = totalMeters;
  }
}

int channelToFreqMhz(int ch) {
  if (ch >= 1 && ch <= 13) return 2407 + (ch * 5);
  if (ch == 14) return 2484;
  return 2412;
}

String escapeJsonStr(const String& s) {
  String out;
  out.reserve(s.length() + 4);
  for (unsigned int i = 0; i < s.length(); i++) {
    char c = s.charAt(i);
    if (c == '"' || c == '\\') out += '\\';
    if (c >= 0x20) out += c;
  }
  return out;
}

void updateC3navPositioning(unsigned long now) {
  if (!c3navEnabled) {
    if (WiFi.getMode() != WIFI_OFF) {
      WiFi.scanDelete();
      WiFi.disconnect(true);
      WiFi.mode(WIFI_OFF);
    }
    if (strcmp(c3navStatus, "OFF") != 0) {
      strcpy(c3navStatus, "OFF");
      if (currentPage == PAGE_ODO) needsRedraw = true;
    }
    c3navScanning = false;
    return;
  }

  if (WiFi.getMode() == WIFI_OFF) {
    WiFi.mode(WIFI_STA);
    if (strlen(C3NAV_WIFI_PASS) > 0) WiFi.begin(C3NAV_WIFI_SSID, C3NAV_WIFI_PASS);
    else WiFi.begin(C3NAV_WIFI_SSID);
    strcpy(c3navStatus, "WIFI...");
    if (currentPage == PAGE_ODO) needsRedraw = true;
    return;
  }

  if (!c3navScanning && (now - lastC3navScanMs >= 45000 || lastC3navScanMs == 0)) {
    if (driveActive) return;
    lastC3navScanMs = now;
    WiFi.scanNetworks(true, true, false, 50); // Fast 50ms/ch async scan (~650ms total)
    c3navScanning = true;
    return;
  }

  if (c3navScanning) {
    int n = WiFi.scanComplete();
    if (n == WIFI_SCAN_RUNNING) return;

    c3navScanning = false;
    if (n <= 0 || WiFi.status() != WL_CONNECTED) {
      snprintf(c3navStatus, sizeof(c3navStatus), "%s",
               (WiFi.status() != WL_CONNECTED) ? "NO WIFI" : "0 APs");
      WiFi.scanDelete();
      if (currentPage == PAGE_ODO) needsRedraw = true;
      return;
    }

    // Build exact c3nav LocateRequestSchema JSON: {"wifi_peers":[...],"ibeacon_peers":[]}
    String json = "{\"wifi_peers\":[";
    int added = 0;
    for (int i = 0; i < n && added < 15; i++) {
      int rssi = WiFi.RSSI(i);
      if (rssi >= 0) continue; // LocateWifiPeerSchema requires NegativeInt (< 0)

      String bssid = WiFi.BSSIDstr(i);
      bssid.toLowerCase();
      String ssid = escapeJsonStr(WiFi.SSID(i));

      if (added > 0) json += ",";
      json += "{\"bssid\":\"" + bssid + "\",";
      json += "\"ssid\":\"" + ssid + "\",";
      json += "\"rssi\":" + String(rssi) + ",";
      json += "\"frequency\":" + String(channelToFreqMhz(WiFi.channel(i))) + "}";
      added++;
    }
    json += "],\"ibeacon_peers\":[]}";
    WiFi.scanDelete();

    HTTPClient http;
    WiFiClient plainClient;
    WiFiClientSecure secureClient;
    secureClient.setInsecure();

    bool begun = (strncmp(C3NAV_API_URL, "https://", 8) == 0)
                   ? http.begin(secureClient, C3NAV_API_URL)
                   : http.begin(plainClient, C3NAV_API_URL);

    if (begun) {
      http.setTimeout(1500);
      http.addHeader("Content-Type", "application/json");
      if (strlen(C3NAV_API_KEY) > 0) {
        http.addHeader("X-API-Key", C3NAV_API_KEY);
      }
      int code = http.POST(json);
      if (code >= 200 && code < 300) {
        String resp = http.getString();
        // Extract "title":"..." from PositioningResult.location if present
        int locIdx = resp.indexOf("\"location\"");
        int titleKey = (locIdx >= 0) ? resp.indexOf("\"title\"", locIdx) : -1;
        if (titleKey >= 0) {
          int q1 = resp.indexOf('"', titleKey + 7);
          int q2 = (q1 >= 0) ? resp.indexOf('"', q1 + 1) : -1;
          if (q1 >= 0 && q2 > q1) {
            String title = resp.substring(q1 + 1, q2);
            snprintf(c3navStatus, sizeof(c3navStatus), "%s", title.c_str());
          } else {
            snprintf(c3navStatus, sizeof(c3navStatus), "OK (%d AP)", added);
          }
        } else {
          snprintf(c3navStatus, sizeof(c3navStatus), "NO MATCH (%d)", added);
        }
      } else {
        snprintf(c3navStatus, sizeof(c3navStatus), "HTTP %d", code);
      }
      http.end();
    } else {
      strcpy(c3navStatus, "ERR URL");
    }
    if (currentPage == PAGE_ODO) needsRedraw = true;
  }
}

void startCalibrationWizard() {
  calStep    = 1;
  calTimerMs = millis();
  calSumAx = calSumAy = calSumAz = 0.0f;
  calSumGx = calSumGy = calSumGz = 0.0f;
  calSamples  = 0;
  currentPage = PAGE_CAL;
  needsRedraw = true;
}

void updateImuAndCalibration(unsigned long now, double dtSec) {
  if (!M5.Imu.update()) return;
  auto imu = M5.Imu.getImuData();
  float ax = imu.accel.x, ay = imu.accel.y, az = imu.accel.z;
  // Scale gyro (deg/s) by 0.02 so 10 deg/s pitch kick == 0.20g weight
  float gx = imu.gyro.x * 0.02f;
  float gy = imu.gyro.y * 0.02f;
  float gz = imu.gyro.z * 0.02f;

  // --- Guided 3-Step 6-Axis Calibration Wizard ---
  if (currentPage == PAGE_CAL) {
    if (calStep == 1) {
      if (motorLoad == 0 && speedKmh == 0) {
        calSumAx += ax; calSumAy += ay; calSumAz += az;
        calSumGx += gx; calSumGy += gy; calSumGz += gz;
        calSamples++;
        if (now - calTimerMs >= 2000 && calSamples > 10) {
          baseAx = calSumAx / calSamples; baseAy = calSumAy / calSamples; baseAz = calSumAz / calSamples;
          baseGx = calSumGx / calSamples; baseGy = calSumGy / calSamples; baseGz = calSumGz / calSamples;
          baseInitialized = true;
          calStep = 2;
          calSumAx = calSumAy = calSumAz = 0.0f;
          calSumGx = calSumGy = calSumGz = 0.0f;
          calSamples = 0;
          calTimerMs = 0;
          chimeBell(1);
          needsRedraw = true;
        }
      } else {
        calTimerMs = now;
        calSumAx = calSumAy = calSumAz = 0.0f;
        calSumGx = calSumGy = calSumGz = 0.0f;
        calSamples = 0;
      }
    }
    else if (calStep == 2) {
      if (motorLoad > 0 || speedKmh > 0) {
        if (calTimerMs == 0) calTimerMs = now;
        if (now - calTimerMs <= 500) {
          calSumAx += (ax - baseAx); calSumAy += (ay - baseAy); calSumAz += (az - baseAz);
          calSumGx += (gx - baseGx); calSumGy += (gy - baseGy); calSumGz += (gz - baseGz);
          calSamples++;
        }
        if (now - calTimerMs >= 600 && calSamples >= 5) {
          calFwdAx = calSumAx / calSamples; calFwdAy = calSumAy / calSamples; calFwdAz = calSumAz / calSamples;
          calFwdGx = calSumGx / calSamples; calFwdGy = calSumGy / calSamples; calFwdGz = calSumGz / calSamples;
          calStep = 3;
          calSumAx = calSumAy = calSumAz = 0.0f;
          calSumGx = calSumGy = calSumGz = 0.0f;
          calSamples = 0;
          calTimerMs = 0;
          chimeBell(1);
          needsRedraw = true;
        }
      }
    }
    else if (calStep == 3) {
      if (calTimerMs == 0 && motorLoad == 0 && speedKmh == 0) {
        calTimerMs = 1;
      }
      if (calTimerMs >= 1 && (motorLoad > 0 || speedKmh > 0)) {
        if (calTimerMs == 1) calTimerMs = now;
        if (now - calTimerMs <= 500) {
          calSumAx += (ax - baseAx); calSumAy += (ay - baseAy); calSumAz += (az - baseAz);
          calSumGx += (gx - baseGx); calSumGy += (gy - baseGy); calSumGz += (gz - baseGz);
          calSamples++;
        }
        if (now - calTimerMs >= 600 && calSamples >= 5) {
          float revAx = calSumAx / calSamples, revAy = calSumAy / calSamples, revAz = calSumAz / calSamples;
          float revGx = calSumGx / calSamples, revGy = calSumGy / calSamples, revGz = calSumGz / calSamples;

          // 6-D Difference Vector: (Forward 6D - Reverse 6D)
          float vx = calFwdAx - revAx, vy = calFwdAy - revAy, vz = calFwdAz - revAz;
          float wx = calFwdGx - revGx, wy = calFwdGy - revGy, wz = calFwdGz - revGz;
          float mag = sqrtf(vx*vx + vy*vy + vz*vz + wx*wx + wy*wy + wz*wz);

          if (mag > 0.005f) {
            fwdAx = vx / mag; fwdAy = vy / mag; fwdAz = vz / mag;
            fwdGx = wx / mag; fwdGy = wy / mag; fwdGz = wz / mag;
            imuCalibrated = true;
            prefs.putBool("imu_cal", true);
            prefs.putFloat("fwd_ax", fwdAx); prefs.putFloat("fwd_ay", fwdAy); prefs.putFloat("fwd_az", fwdAz);
            prefs.putFloat("fwd_gx", fwdGx); prefs.putFloat("fwd_gy", fwdGy); prefs.putFloat("fwd_gz", fwdGz);
          }
          chimeBell(2);
          currentPage = PAGE_DASH;
          needsRedraw = true;
        }
      }
    }
    return;
  }

  // --- Normal Runtime 6-Axis Reverse Detection ---
  if (!baseInitialized) {
    baseAx = ax; baseAy = ay; baseAz = az;
    baseGx = gx; baseGy = gy; baseGz = gz;
    baseInitialized = true;
  }

  if (!connected || (motorLoad == 0 && speedKmh == 0)) {
    if (stoppedSinceMs == 0) stoppedSinceMs = now;
    // Only adapt baseline after being completely stopped for >400ms
    if (now - stoppedSinceMs >= 400) {
      baseAx = (0.95f * baseAx) + (0.05f * ax);
      baseAy = (0.95f * baseAy) + (0.05f * ay);
      baseAz = (0.95f * baseAz) + (0.05f * az);
      baseGx = (0.95f * baseGx) + (0.05f * gx);
      baseGy = (0.95f * baseGy) + (0.05f * gy);
      baseGz = (0.95f * baseGz) + (0.05f * gz);
    }
    launchEvaluating = false;
    launchImpulse = 0.0f;
    launchCount = 0;
    if (isImuReversing) {
      isImuReversing = false;
      needsRedraw = true;
    }
    prevMotorLoad = 0;
    return;
  }

  stoppedSinceMs = 0;

  if (prevMotorLoad == 0 && motorLoad > 0) {
    launchStartMs = now;
    launchImpulse = 0.0f;
    launchCount = 0;
    launchEvaluating = true;
  }
  prevMotorLoad = motorLoad;

  if (launchEvaluating && imuCalibrated) {
    float proj = ((ax - baseAx) * fwdAx) + ((ay - baseAy) * fwdAy) + ((az - baseAz) * fwdAz) +
                 ((gx - baseGx) * fwdGx) + ((gy - baseGy) * fwdGy) + ((gz - baseGz) * fwdGz);
    launchImpulse += proj;
    launchCount++;

    if (now - launchStartMs >= 450 && launchCount > 0) {
      lastLaunchScore = launchImpulse / (float)launchCount;
      float thresh = *(REV_THRESHOLDS + revSensIdx);
      bool revDetected = (lastLaunchScore < thresh);
      if (revDetected != isImuReversing) {
        isImuReversing = revDetected;
      }
      needsRedraw = true;
      launchEvaluating = false;
    }
  }
}


void updateBellController(unsigned long now) {
  if (!connected || currentPage == PAGE_CAL) {
    bellState = false;
    return;
  }

  if (manualBellHeld) {
    if (!bellPulseMode) {
      if (!bellState) {
        bellState = true;
        sendPkt16(14, 0x01);
      }
    } else if (now - lastBellMs >= 250) {
      lastBellMs = now;
      bellState = !bellState;
      sendPkt16(14, bellState ? 0x01 : 0x00);
    }
    return;
  }

  bool isReversingNow = isImuReversing || (driveActive && *(DRIVE_PRESETS + drivePresetIdx) < 0);
  if (isReversingNow && revBeepEnabled) {
    if (now - lastBellMs >= 350) {
      lastBellMs = now;
      bellState = !bellState;
      sendPkt16(14, bellState ? 0x01 : 0x00);
    }
    return;
  }

  if (bellState) {
    bellState = false;
    sendPkt16(14, 0x00);
  }
}

void notifyCallback(NimBLERemoteCharacteristic* pChar, uint8_t* pData, size_t length, bool isNotify) {
  if (length >= 18) {
    speedKmh   = *(pData + 2);
    voltageV   = *(pData + 5);
    rawBatPct  = *(pData + 6);
    motorLoad  = *(pData + 7);
    workMode   = *(pData + 17);
    needsRedraw = true;
  }
}

bool connectToSuitcase() {
  if (pClient == nullptr) {
    pClient = NimBLEDevice::createClient();
    pClient->setConnectTimeout(3);
  }

  NimBLEAddress pubAddr(TARGET_MAC, BLE_ADDR_PUBLIC);
  if (!pClient->connect(pubAddr)) {
    pClient->updateConnParams(12, 24, 0, 400); // 4.0s timeout survives Wi-Fi scans
    NimBLEAddress rndAddr(TARGET_MAC, BLE_ADDR_RANDOM);
    if (!pClient->connect(rndAddr)) return false;
  }

  NimBLERemoteService* pSvc = pClient->getService(SERVICE_UUID);
  if (!pSvc) { pClient->disconnect(); return false; }

  pWriteChar  = pSvc->getCharacteristic(CHAR_WRITE_UUID);
  pNotifyChar = pSvc->getCharacteristic(CHAR_NOTIFY_UUID);
  if (!pWriteChar || !pNotifyChar) { pClient->disconnect(); return false; }

  uint8_t wakeup[16];
  memset(wakeup, 0xFF, sizeof(wakeup));
  pWriteChar->writeValue(wakeup, sizeof(wakeup), true);
  delay(150);

  if (pNotifyChar->canNotify()) {
    pNotifyChar->subscribe(true, notifyCallback);
  }

  connected = true;
  applySavedSettingsToSuitcase();
  needsRedraw = true;
  return true;
}



void drawM5BatteryIcon(int x, int y) {
  int m5Bat = M5.Power.getBatteryLevel();
  if (m5Bat < 0) m5Bat = 100;
  bool charging = M5.Power.isCharging();

  canvas.drawRect(x, y, 20, 10, TFT_WHITE);
  canvas.fillRect(x + 20, y + 3, 2, 4, TFT_WHITE);
  int fillW = map(constrain(m5Bat, 0, 100), 0, 100, 0, 16);
  uint16_t col = charging ? TFT_CYAN : ((m5Bat > 25) ? TFT_GREEN : TFT_RED);
  if (fillW > 0) canvas.fillRect(x + 2, y + 2, fillW, 6, col);
}

void drawHeader(const char* title) {
  canvas.fillRect(0, 0, 135, 24, connected ? HEADER_BLUE : TFT_MAROON);
  canvas.setTextColor(TFT_WHITE);
  canvas.setTextSize(1);
  canvas.setCursor(5, 8);
  canvas.print(title);

  for (int i = 0; i < 4; i++) {
    int cx = 76 + (i * 8);
    if (i == currentPage) canvas.fillCircle(cx, 12, 2, TFT_WHITE);
    else canvas.drawCircle(cx, 12, 2, TFT_LIGHTGREY);
  }

  drawM5BatteryIcon(108, 7);
}

void drawFooter(const char* line1, const char* line2) {
  canvas.drawFastHLine(0, 208, 135, TFT_DARKGREY);
  canvas.setTextSize(1);
  canvas.setTextColor(TFT_SILVER);
  canvas.setCursor(4, 213);
  canvas.print(line1);
  canvas.setCursor(4, 225);
  canvas.print(line2);
}

void drawDashboard() {
  drawHeader(connected ? "SE3MiniT" : "SEARCHING");
  if (!connected) {
    canvas.setTextSize(2);
    canvas.setTextColor(TFT_LIGHTGREY);
    canvas.setCursor(8, 56);
    canvas.println("Connecting");
    canvas.setCursor(6, 78);
    canvas.println(" suitcase");
    canvas.setTextSize(1);
    canvas.setTextColor(TFT_SILVER);
    canvas.setCursor(14, 108);
    canvas.println(TARGET_MAC);
    drawFooter("Hold [B]: Next Page", "");
    return;
  }

  uint8_t dispBatPct = getDisplayedBatteryPct();
  canvas.drawRoundRect(6, 28, 123, 44, 6, TFT_DARKGREY);
  uint16_t batCol = (dispBatPct > 30) ? TFT_GREEN : TFT_RED;
  canvas.setTextColor(batCol);
  canvas.setTextSize(2);
  canvas.setCursor(14, 35);
  canvas.printf("%3d%%", dispBatPct);

  canvas.setTextColor(TFT_YELLOW);
  canvas.setCursor(76, 35);
  canvas.printf("%2dV", voltageV);

  canvas.drawRect(14, 57, 107, 8, TFT_LIGHTGREY);
  int barW = map(constrain(dispBatPct, 0, 100), 0, 100, 0, 103);
  if (barW > 0) canvas.fillRect(16, 59, barW, 4, batCol);

  bool isRev = isImuReversing || (driveActive && *(DRIVE_PRESETS + drivePresetIdx) < 0);
  int dispSpeed = isRev ? -((int)speedKmh) : (int)speedKmh;

  char spdBuf[8];
  snprintf(spdBuf, sizeof(spdBuf), "%d", dispSpeed);

  canvas.drawRoundRect(6, 77, 123, 60, 6, isRev ? TFT_ORANGE : TFT_DARKGREY);
  canvas.setTextColor(isRev ? TFT_ORANGE : TFT_WHITE);
  canvas.setTextSize(3);
  canvas.setTextDatum(MC_DATUM);
  canvas.drawString(spdBuf, 40, 107);

  canvas.setTextSize(2);
  canvas.setTextColor(TFT_CYAN);
  canvas.setTextDatum(BR_DATUM);
  canvas.drawString("km/h", 121, 124);
  canvas.setTextDatum(TL_DATUM);
  canvas.drawRoundRect(6, 142, 123, 61, 6, TFT_DARKGREY);
  canvas.setTextSize(1);

  uint8_t clampedLoad = constrain(motorLoad, 0, 20);
  uint16_t loadCol = (clampedLoad >= 15) ? TFT_RED : ((clampedLoad >= 8) ? TFT_ORANGE : TFT_GREEN);
  canvas.setTextColor(TFT_LIGHTGREY);
  canvas.setCursor(14, 149);
  canvas.printf("LOAD:%2d/20", clampedLoad);
  
  canvas.drawRect(78, 149, 43, 7, TFT_LIGHTGREY);
  int loadW = map(clampedLoad, 0, 20, 0, 39);
  if (loadW > 0) canvas.fillRect(80, 151, loadW, 3, loadCol);
  
  canvas.setTextColor(gearMode == 0x01 ? TFT_ORANGE : TFT_SKYBLUE);
  canvas.setCursor(14, 165);
  canvas.printf("GEAR:%s", gearMode == 0x01 ? "HIGH 13 km/h" : "LOW 6 km/h");
  
  canvas.setTextColor(imuCalibrated ? TFT_SILVER : TFT_YELLOW);
  canvas.setCursor(14, 181);
  if (!imuCalibrated) {
  canvas.print("IMU: Run CalRev");
  } else {
  canvas.printf("LED:%s (%+.2f)", *(COLOR_NAMES + lightColor), lastLaunchScore);
  }
 drawFooter("[A]Bell  2x[A]Gear", "[B]Color Hold[B]Page");
 }
 
 void drawOdometerPage() {
  drawHeader("ODOMETER");

  canvas.drawRoundRect(6, 30, 123, 52, 6, TFT_DARKGREY);
  canvas.setTextSize(1);
  canvas.setTextColor(TFT_CYAN);
  canvas.setCursor(14, 39);
  canvas.print("CURRENT TRIP");

  canvas.setTextSize(2);
  canvas.setTextColor(TFT_WHITE);
  canvas.setCursor(14, 57);
  canvas.printf("%.2f km", tripMeters / 1000.0);

  canvas.drawRoundRect(6, 87, 123, 52, 6, TFT_DARKGREY);
  canvas.setTextSize(1);
  canvas.setTextColor(TFT_YELLOW);
  canvas.setCursor(14, 96);
  canvas.print("TOTAL (SAVED)");

  canvas.setTextSize(2);
  canvas.setTextColor(TFT_GREEN);
  canvas.setCursor(14, 114);
  canvas.printf("%.2f km", totalMeters / 1000.0);

  // 40C3 c3nav Status
  canvas.drawRoundRect(6, 144, 123, 58, 6, c3navEnabled ? HEADER_BLUE : TFT_DARKGREY);
  canvas.setTextSize(1);
  canvas.setTextColor(c3navEnabled ? TFT_CYAN : TFT_LIGHTGREY);
  canvas.setCursor(14, 153);
  canvas.print("c3nav WIFI:");
  canvas.setTextColor(c3navEnabled ? TFT_GREEN : TFT_SILVER);
  canvas.setCursor(14, 173);
  canvas.print(c3navStatus);
  
  drawFooter("Hold[A] Reset Trip", "[B]Save  Hold[B]Page");
}

void drawDrivePage() {
  drawHeader("DRIVE");

  canvas.drawRoundRect(6, 30, 123, 46, 6, TFT_DARKGREY);
  canvas.setTextSize(1);
  canvas.setTextColor(TFT_ORANGE);
  canvas.setCursor(12, 36);
  canvas.print("PRESET ([B] CHANGE):");

  canvas.setTextSize(2);
  canvas.setTextColor(TFT_WHITE);
  canvas.setCursor(12, 52);
  canvas.print(*(DRIVE_LABELS + drivePresetIdx));

  bool isRev = isImuReversing || (driveActive && *(DRIVE_PRESETS + drivePresetIdx) < 0);
  int dispSpeed = isRev ? -((int)speedKmh) : (int)speedKmh;

  uint16_t driveCol = driveActive ? TFT_DARKGREEN : TFT_NAVY;
  canvas.fillRoundRect(6, 82, 123, 56, 6, driveCol);
  canvas.setTextSize(1);
  canvas.setTextColor(TFT_LIGHTGREY);
  canvas.setCursor(14, 90);
  canvas.print(driveActive ? "THROTTLE ACTIVE:" : "HOLD [A] TO MOVE");

  canvas.setTextSize(2);
  canvas.setTextColor(TFT_WHITE);
  canvas.setCursor(14, 108);
  canvas.printf("%3d km/h", dispSpeed);

  bool brakedRecently = (millis() < brakeBannerUntil);
  uint16_t brakeCol = brakedRecently ? TFT_RED : TFT_MAROON;
  canvas.fillRoundRect(6, 144, 123, 56, 6, brakeCol);
  canvas.setTextSize(2);
  canvas.setTextColor(TFT_WHITE);
  canvas.setCursor(22, 154);
  canvas.print("BRAKE");
  canvas.setTextSize(1);
  canvas.setCursor(14, 178);
  canvas.print(brakedRecently ? "STOPPED & DISARMED" : "Release or 2x[A]");

  drawFooter("Hold[A]Go 2x[A]Brake", "[B]Mode  Hold[B]Page");
}

void drawMenuPage() {
  drawHeader("SETTINGS");

  const char* items[14] = {
    "Gear", "Color", "Effect", "LedBrt", "Lock", "Alarm",
    "RevBeep", "RevSens", "BellMod", "BatMode", "BatCal", "CalRev", "c3nav", "Power"
  };

  uint8_t topIdx = (menuCursor >= 8) ? (menuCursor - 7) : 0;

  char valBuf[16];
  for (int row = 0; row < 8; row++) {
    int i = topIdx + row;
    int y = 25 + (row * 22);
    if (i == menuCursor) {
      canvas.fillRoundRect(4, y, 127, 20, 4, HEADER_BLUE);
      canvas.setTextColor(TFT_YELLOW);
    } else {
      canvas.drawRoundRect(4, y, 127, 20, 4, TFT_DARKGREY);
      canvas.setTextColor(TFT_WHITE);
    }
    canvas.setTextSize(1);
    canvas.setCursor(10, y + 6);
    canvas.print(*(items + i));

    switch (i) {
      case 0:  snprintf(valBuf, sizeof(valBuf), "%s", gearMode == 0x01 ? "HIGH" : "LOW"); break;
      case 1:  snprintf(valBuf, sizeof(valBuf), "%s", *(COLOR_NAMES + lightColor)); break;
      case 2:  snprintf(valBuf, sizeof(valBuf), "%s", *(EFFECT_NAMES + lightEffect)); break;
      case 3:  snprintf(valBuf, sizeof(valBuf), "%u%%", ledBrightness); break;
      case 4:  snprintf(valBuf, sizeof(valBuf), "%s", isUnlocked ? "OPEN" : "LOCKED"); break;
      case 5:  snprintf(valBuf, sizeof(valBuf), "%s", alarmActive ? "ON" : "OFF"); break;
      case 6:  snprintf(valBuf, sizeof(valBuf), "%s", revBeepEnabled ? "ON" : "OFF"); break;
      case 7:  snprintf(valBuf, sizeof(valBuf), "%s", *(REV_SENS_NAMES + revSensIdx)); break;
      case 8:  snprintf(valBuf, sizeof(valBuf), "%s", bellPulseMode ? "PULSE" : "SOLID"); break;
      case 9:  snprintf(valBuf, sizeof(valBuf), "%s", batCalcMode ? "CALC" : "RAW"); break;
      case 10:  snprintf(valBuf, sizeof(valBuf), "%+.1fV", batCalVolts); break;
      case 11: snprintf(valBuf, sizeof(valBuf), "%s", imuCalibrated ? "START*" : "START"); break;
      case 12: snprintf(valBuf, sizeof(valBuf), "%s", c3navEnabled ? "ON" : "OFF"); break;
      case 13: snprintf(valBuf, sizeof(valBuf), "OFF"); break;
    }
    canvas.setCursor(66, y + 6);
    canvas.print(valBuf);
  }

  drawFooter("[A]Change  [B]Next", "Hold [B]: Next Page");
}

void drawCalibrationPage() {
  drawHeader("IMU CAL");

  canvas.drawRoundRect(6, 32, 123, 168, 6, TFT_ORANGE);
  canvas.setTextColor(TFT_YELLOW);
  canvas.setTextSize(2);
  canvas.setCursor(14, 42);
  canvas.printf("STEP %d/3", calStep);

  canvas.setTextSize(1);
  canvas.setTextColor(TFT_WHITE);

  if (calStep == 1) {
    canvas.setCursor(14, 74);
    canvas.println("KEEP SUITCASE");
    canvas.setCursor(14, 88);
    canvas.println("COMPLETELY STILL");
    canvas.setTextColor(TFT_CYAN);
    canvas.setCursor(14, 118);
    canvas.println("Measuring resting");
    canvas.setCursor(14, 132);
    canvas.println("gravity angle...");
  }
  else if (calStep == 2) {
    canvas.setCursor(14, 74);
    canvas.println("DRIVE FORWARD");
    canvas.setCursor(14, 88);
    canvas.println("FROM STANDSTILL");
    canvas.setTextColor(TFT_GREEN);
    canvas.setCursor(14, 118);
    canvas.println("Squeeze forward");
    canvas.setCursor(14, 132);
    canvas.println("lever for 1 sec...");
  }
  else if (calStep == 3) {
    canvas.setCursor(14, 74);
    canvas.println("STOP, THEN");
    canvas.setCursor(14, 88);
    canvas.println("DRIVE REVERSE!");
    canvas.setTextColor(TFT_ORANGE);
    canvas.setCursor(14, 118);
    canvas.println("Hold reverse lever");
    canvas.setCursor(14, 132);
    canvas.println("for 1 second...");
  }

  drawFooter("[B] Cancel Wizard", "Auto-chimes on step");
}

void drawUI() {
  canvas.fillScreen(TFT_BLACK);
  switch (currentPage) {
    case PAGE_DASH:  drawDashboard();       break;
    case PAGE_ODO:   drawOdometerPage();    break;
    case PAGE_DRIVE: drawDrivePage();       break;
    case PAGE_MENU:  drawMenuPage();        break;
    case PAGE_CAL:   drawCalibrationPage(); break;
  }
  M5.Display.startWrite();
  canvas.pushSprite(0, 0);
  M5.Display.endWrite();
}

void setup() {
  auto cfg = M5.config();
  M5.begin(cfg);
  M5.Display.setRotation(0);
  M5.Display.setBrightness(100);
  canvas.createSprite(135, 240);

  prefs.begin("se3minit", false);
  totalMeters     = prefs.getDouble("total_m", 0.0);
  gearMode        = prefs.getUChar("gear", 0x00);
  lightColor      = prefs.getUChar("color", 0x00);
  lightEffect     = prefs.getUChar("effect", 0x00);
  ledBrightness   = prefs.getUChar("led_brt", 10);
  isUnlocked      = prefs.getBool("unlocked", true);
  alarmActive     = prefs.getBool("alarm", false);
  revBeepEnabled  = prefs.getBool("rev_beep", true);
  revSensIdx      = prefs.getUChar("rev_sens", 1);
  if (revSensIdx > 2) revSensIdx = 1;
  bellPulseMode   = prefs.getBool("bell_pulse", false);
  batCalcMode     = prefs.getBool("bat_calc", true);
  batCalVolts     = prefs.getFloat("bat_cal", 0.0f);
  c3navEnabled    = prefs.getBool("c3nav_on", false);

  imuCalibrated   = prefs.getBool("imu_cal", false);
  if (imuCalibrated) {
    fwdAx = prefs.getFloat("fwd_ax", 0.0f);
    fwdAy = prefs.getFloat("fwd_ay", 0.0f);
    fwdAz = prefs.getFloat("fwd_az", 0.0f);
    fwdGx = prefs.getFloat("fwd_gx", 0.0f);
    fwdGy = prefs.getFloat("fwd_gy", 0.0f);
    fwdGz = prefs.getFloat("fwd_gz", 0.0f);
  }

  lastSavedMeters = totalMeters;
  lastOdoMs       = millis();

  WiFi.mode(WIFI_OFF);
  drawUI();

  NimBLEDevice::init("M5StickS3-SE3");
  NimBLEDevice::setPower(ESP_PWR_LVL_P9);
}


void loop() {
  M5.update();
  unsigned long now = millis();

  if (brakeBannerUntil > 0 && now >= brakeBannerUntil) {
    brakeBannerUntil = 0;
    if (currentPage == PAGE_DRIVE) needsRedraw = true;
  }

  double dtSec = (now - lastOdoMs) / 1000.0;
  if (dtSec >= 0.05) {
    lastOdoMs = now;
    if (connected && speedKmh > 0 && currentPage != PAGE_CAL) {
      double dist = (speedKmh / 3.6) * dtSec;
      tripMeters  += dist;
      totalMeters += dist;
      saveOdometerIfNeeded(false);
      if (currentPage == PAGE_ODO) needsRedraw = true;
    }
  }

  // Keep c3nav Wi-Fi positioning running, if suitcase BLE disconnects
  updateC3navPositioning(now);


  if (pClient == nullptr || !pClient->isConnected()) {
    if (connected) {
      connected      = false;
      driveArmed     = false;
      driveActive    = false;
      manualBellHeld = false;
      bellState      = false;
      isImuReversing = false;
      if (currentPage == PAGE_CAL) currentPage = PAGE_DASH;
      saveOdometerIfNeeded(true);
      drawUI();
    }
    connectToSuitcase();
    delay(200);
    return;
  }

  updateImuAndCalibration(now, dtSec);
  updateBellController(now);

  if (currentPage == PAGE_CAL) {
    if (M5.BtnB.wasClicked() || M5.BtnB.wasHold()) {
      currentPage = PAGE_MENU;
      needsRedraw = true;
    }
    if (needsRedraw) {
      needsRedraw = false;
      drawUI();
    }
    delay(15);
    return;
  }

  if (M5.BtnB.wasHold()) {
    if (currentPage == PAGE_DRIVE) triggerBrakeAndDisarm();
    manualBellHeld = false;
    currentPage = (currentPage + 1) % 4;
    needsRedraw = true;
  }
  else {
    switch (currentPage) {
      case PAGE_DASH:
        if (M5.BtnA.wasDoubleClicked()) {
          manualBellHeld = false;
          gearMode = (gearMode == 0x00) ? 0x01 : 0x00;
          sendPkt16(15, gearMode);
          saveSettings();
          needsRedraw = true;
        } else if (M5.BtnA.wasPressed()) {
          manualBellHeld = true;
          lastBellMs = 0;
        }
        if (M5.BtnA.wasReleased()) {
          manualBellHeld = false;
        }
        if (M5.BtnB.wasClicked()) {
          lightColor = (lightColor + 1) % 8;
          sendPkt16(12, lightColor);
          if (lightEffect == 0x00) {
            lightEffect = 0x03;
            delay(40);
            sendPkt16(13, lightEffect);
          }
          saveSettings();
          needsRedraw = true;
        }
        break;

      case PAGE_ODO:
        if (M5.BtnA.wasHold()) {
          tripMeters = 0.0;
          needsRedraw = true;
        }
        if (M5.BtnB.wasClicked()) {
          saveOdometerIfNeeded(true);
          needsRedraw = true;
        }
        break;

      case PAGE_DRIVE:
        if (M5.BtnB.wasClicked() && !driveActive) {
          drivePresetIdx = (drivePresetIdx + 1) % 3;
          needsRedraw = true;
        }
        if (M5.BtnA.wasDoubleClicked()) {
          triggerBrakeAndDisarm();
        }
        else if (M5.BtnA.isPressed()) {
          if (!driveActive) {
            armRemoteDrive();
            driveActive = true;
            lastBellMs = 0;
            needsRedraw = true;
          }
          if (now - lastHeartbeatMs >= 200) {
            lastHeartbeatMs = now;
            uint8_t spdByte = (uint8_t)(*(DRIVE_PRESETS + drivePresetIdx));
            sendPkt18(spdByte, 0x02);
          }
        } else if (driveActive) {
          triggerBrakeAndDisarm();
        }
        break;

      case PAGE_MENU:
        if (M5.BtnB.wasClicked()) {
          menuCursor = (menuCursor + 1) % 14;
          needsRedraw = true;
        }
        if (M5.BtnA.wasClicked()) {
          switch (menuCursor) {
            case 0: gearMode = (gearMode == 0x00) ? 0x01 : 0x00; sendPkt16(15, gearMode); break;
            case 1: lightColor = (lightColor + 1) % 8; sendPkt16(12, lightColor); break;
            case 2: lightEffect = (lightEffect + 1) % 5; sendPkt16(13, lightEffect); break;
            case 3: 
              ledBrightness += 10;
              if (ledBrightness > 100) ledBrightness = 10;
              sendLedBrightness(ledBrightness);
              break;
            case 4: isUnlocked = !isUnlocked; sendPkt16(4, isUnlocked ? 0x01 : 0x00); break;
            case 5: alarmActive = !alarmActive; sendPkt16(0, alarmActive ? 0x01 : 0x00); break;
            case 6: revBeepEnabled = !revBeepEnabled; break;
            case 7: revSensIdx = (revSensIdx + 1) % 3; break;
            case 8: bellPulseMode = !bellPulseMode; break;
            case 9: batCalcMode = !batCalcMode; break;
            case 10:
              batCalVolts += 0.5f;
              if (batCalVolts > 2.01f) batCalVolts = -2.0f;
              break;
            case 11:
              startCalibrationWizard();
              break;
            case 12:
              c3navEnabled = !c3navEnabled;
              lastC3navScanMs = 0;
              break;
            case 13:
              saveSettings();
              saveOdometerIfNeeded(true);
              canvas.fillScreen(TFT_BLACK);
              M5.Display.startWrite();
              canvas.pushSprite(0, 0);
              M5.Display.endWrite();
              delay(150);
              M5.Power.powerOff();
              break;
          }
          saveSettings();
          needsRedraw = true;
        }
        break;
    }
  }

  if (needsRedraw) {
    needsRedraw = false;
    drawUI();
  }

  delay(15);
}
