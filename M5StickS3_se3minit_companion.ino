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

// Target Airwheel SE3MiniT MAC & GATT UUIDs
// enter you suitcases BT MAC addresss here
static const char* TARGET_MAC = "00:00:00:00:00:00";
static NimBLEUUID SERVICE_UUID("226c0000-6476-4566-7562-66734470666d");
static NimBLEUUID CHAR_WRITE_UUID("226c00aa-6476-4566-7562-66734470666d");
static NimBLEUUID CHAR_NOTIFY_UUID("226c00bb-6476-4566-7562-66734470666d");

// Custom Header Color: HTML #093a5d -> RGB565 0x09CB
static const uint16_t HEADER_BLUE = 0x09CB;

static NimBLEClient* pClient = nullptr;
static NimBLERemoteCharacteristic* pWriteChar = nullptr;
static NimBLERemoteCharacteristic* pNotifyChar = nullptr;
Preferences prefs;

// Page Navigation (0=Dashboard, 1=Odometer, 2=RemoteDrive, 3=SettingsMenu)
enum Page { PAGE_DASH = 0, PAGE_ODO = 1, PAGE_DRIVE = 2, PAGE_MENU = 3 };
uint8_t currentPage = PAGE_DASH;

// Live Telemetry State
volatile uint8_t speedKmh    = 0;
volatile uint8_t voltageV    = 0;
volatile uint8_t batteryPct  = 0;
volatile uint8_t motorLoad   = 0;
volatile uint8_t workMode    = 0x01;
volatile bool    connected   = false;
volatile bool    needsRedraw = true;

// Odometer & Trip State (integrated from live speed + persisted in NVS)
double tripMeters       = 0.0;
double totalMeters      = 0.0;
double lastSavedMeters  = 0.0;
unsigned long lastOdoMs = 0;

// Control & Menu State
uint8_t gearMode     = 0x00; // 0x00=LOW, 0x01=HIGH
uint8_t lightColor   = 0x00; // 0x00..0x07
uint8_t lightEffect  = 0x00; // 0x00..0x04
bool    isUnlocked   = true;
bool    alarmActive  = false;
uint8_t menuCursor   = 0;

// Remote Drive & Brake State
const int8_t DRIVE_PRESETS[]   = { 50, 80, -35 };
const char*  DRIVE_LABELS[]    = { "FWD 50%", "FWD 80%", "REV -35%" };
uint8_t      drivePresetIdx    = 0;
bool         driveArmed        = false;
bool         driveActive       = false;
unsigned long brakeBannerUntil = 0;
unsigned long lastHeartbeatMs  = 0;

const char* COLOR_NAMES[] = {
  "White", "Red", "Blue", "Green", "Pink", "Turquoise", "Yellow", "Red&Skin"
};

const char* EFFECT_NAMES[] = {
  "Off", "Waning", "Blinking", "Solid On", "Chill RGB"
};

// --- Packet Helpers ---
bool sendPkt16(uint8_t index, uint8_t value) {
  if (!connected || pWriteChar == nullptr) return false;
  uint8_t buf[16];
  memset(buf, 0xFF, sizeof(buf));
  if (index < 16) buf[index] = value;
  return pWriteChar->writeValue(buf, sizeof(buf), true);
}

bool sendPkt18(uint8_t idx16, uint8_t idx17) {
  if (!connected || pWriteChar == nullptr) return false;
  uint8_t buf[18];
  memset(buf, 0xFF, sizeof(buf));
  buf[16] = idx16;
  buf[17] = idx17;
  return pWriteChar->writeValue(buf, sizeof(buf), true);
}

// --- Remote Drive Arm / Explicit Brake ---
void armRemoteDrive() {
  if (driveArmed || !connected) return;
  sendPkt16(4, 0x01);          // Unlock
  delay(80);
  sendPkt16(15, 0x01);         // Control Switch ON
  delay(80);
  sendPkt18(0xFF, 0x02);       // Enter Remote Mode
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
  sendPkt18(0x00, 0x02);       // Zero throttle (electronic motor brake)
  delay(80);
  sendPkt18(0x00, 0x01);       // Exit Remote Mode
  delay(80);
  sendPkt16(15, gearMode);     // Restore user gear
  driveArmed = false;
  needsRedraw = true;
}

void saveOdometerIfNeeded(bool force = false) {
  if (force || (totalMeters - lastSavedMeters >= 50.0)) {
    prefs.putDouble("total_m", totalMeters);
    lastSavedMeters = totalMeters;
  }
}

// --- BLE Telemetry Callback ---
void notifyCallback(NimBLERemoteCharacteristic* pChar, uint8_t* pData, size_t length, bool isNotify) {
  if (length >= 18) {
    speedKmh   = pData[2];
    voltageV   = pData[5];
    batteryPct = pData[6];
    motorLoad  = pData[7];
    workMode   = pData[17];
    if (pData[15] != 0xFF && !driveArmed) {
      gearMode = pData[15];
    }
    needsRedraw = true;
  }
}

bool connectToSuitcase() {
  if (pClient == nullptr) {
    pClient = NimBLEDevice::createClient();
    pClient->setConnectTimeout(5);
  }

  NimBLEAddress pubAddr(TARGET_MAC, BLE_ADDR_PUBLIC);
  if (!pClient->connect(pubAddr)) {
    NimBLEAddress rndAddr(TARGET_MAC, BLE_ADDR_RANDOM);
    if (!pClient->connect(rndAddr)) return false;
  }

  NimBLERemoteService* pSvc = pClient->getService(SERVICE_UUID);
  if (!pSvc) { pClient->disconnect(); return false; }

  pWriteChar  = pSvc->getCharacteristic(CHAR_WRITE_UUID);
  pNotifyChar = pSvc->getCharacteristic(CHAR_NOTIFY_UUID);
  if (!pWriteChar || !pNotifyChar) { pClient->disconnect(); return false; }

  // Mandatory 16x0xFF wake-up packet before subscribing
  uint8_t wakeup[16];
  memset(wakeup, 0xFF, sizeof(wakeup));
  pWriteChar->writeValue(wakeup, sizeof(wakeup), true);
  delay(200);

  if (pNotifyChar->canNotify()) {
    pNotifyChar->subscribe(true, notifyCallback);
  }

  connected = true;
  needsRedraw = true;
  return true;
}

// --- Portrait UI Drawing Helpers (135 x 240) ---
void drawM5BatteryIcon(int x, int y) {
  int m5Bat = M5.Power.getBatteryLevel();
  if (m5Bat < 0) m5Bat = 100;
  bool charging = M5.Power.isCharging();

  M5.Display.drawRect(x, y, 20, 10, TFT_WHITE);
  M5.Display.fillRect(x + 20, y + 3, 2, 4, TFT_WHITE);
  int fillW = map(constrain(m5Bat, 0, 100), 0, 100, 0, 16);
  uint16_t col = charging ? TFT_CYAN : ((m5Bat > 25) ? TFT_GREEN : TFT_RED);
  if (fillW > 0) M5.Display.fillRect(x + 2, y + 2, fillW, 6, col);
}

void drawHeader(const char* title) {
  M5.Display.fillRect(0, 0, 135, 24, connected ? HEADER_BLUE : TFT_MAROON);
  M5.Display.setTextColor(TFT_WHITE);
  M5.Display.setTextSize(1);
  M5.Display.setCursor(5, 8);
  M5.Display.print(title);

  // Page dots (4 pages)
  for (int i = 0; i < 4; i++) {
    int cx = 76 + (i * 8);
    if (i == currentPage) M5.Display.fillCircle(cx, 12, 2, TFT_WHITE);
    else M5.Display.drawCircle(cx, 12, 2, TFT_LIGHTGREY);
  }

  drawM5BatteryIcon(108, 7);
}

void drawFooter(const char* line1, const char* line2) {
  M5.Display.drawFastHLine(0, 208, 135, TFT_DARKGREY);
  M5.Display.setTextSize(1);
  M5.Display.setTextColor(TFT_SILVER);
  M5.Display.setCursor(4, 213);
  M5.Display.print(line1);
  M5.Display.setCursor(4, 225);
  M5.Display.print(line2);
}

void drawDashboard() {
  drawHeader(connected ? "SE3MiniT" : "SEARCHING");
  if (!connected) {
    M5.Display.setTextSize(2);
    M5.Display.setTextColor(TFT_LIGHTGREY);
    M5.Display.setCursor(10, 70);
    M5.Display.println("Linking...");
    M5.Display.setTextSize(1);
    M5.Display.setCursor(10, 100);
    M5.Display.println(TARGET_MAC);
    drawFooter("Hold [B]: Next Page", "");
    return;
  }

  // Speed Card
  M5.Display.drawRoundRect(6, 30, 123, 66, 6, TFT_DARKGREY);
  M5.Display.setTextColor(TFT_WHITE);
  M5.Display.setTextSize(5);
  M5.Display.setCursor(16, 42);
  M5.Display.printf("%2d", speedKmh);

  M5.Display.setTextSize(2);
  M5.Display.setTextColor(TFT_CYAN);
  M5.Display.setCursor(80, 62);
  M5.Display.print("km/h");

  // Suitcase Battery & Voltage Card
  M5.Display.drawRoundRect(6, 102, 123, 46, 6, TFT_DARKGREY);
  uint16_t batCol = (batteryPct > 30) ? TFT_GREEN : TFT_RED;
  M5.Display.setTextColor(batCol);
  M5.Display.setTextSize(2);
  M5.Display.setCursor(14, 110);
  M5.Display.printf("%3d%%", batteryPct);

  M5.Display.setTextColor(TFT_YELLOW);
  M5.Display.setCursor(76, 110);
  M5.Display.printf("%2dV", voltageV);

  // Battery Progress Bar
  M5.Display.drawRect(14, 132, 107, 8, TFT_LIGHTGREY);
  int barW = map(constrain(batteryPct, 0, 100), 0, 100, 0, 103);
  if (barW > 0) M5.Display.fillRect(16, 134, barW, 4, batCol);

  // Gear & LED Box
  M5.Display.drawRoundRect(6, 154, 123, 46, 6, TFT_DARKGREY);
  M5.Display.setTextSize(1);
  M5.Display.setTextColor(gearMode == 0x01 ? TFT_ORANGE : TFT_SKYBLUE);
  M5.Display.setCursor(12, 162);
  M5.Display.printf("GEAR: %s", gearMode == 0x01 ? "HIGH (13k)" : "LOW (6k)");

  M5.Display.setTextColor(TFT_LIGHTGREY);
  M5.Display.setCursor(12, 178);
  M5.Display.printf("LED: %s", COLOR_NAMES[lightColor]);

  drawFooter("[A]Bell  2x[A]Gear", "[B]Color Hold[B]Page");
}

void drawOdometerPage() {
  drawHeader("ODOMETER");

  // Current Trip Box
  M5.Display.drawRoundRect(6, 32, 123, 76, 6, TFT_DARKGREY);
  M5.Display.setTextSize(1);
  M5.Display.setTextColor(TFT_CYAN);
  M5.Display.setCursor(14, 40);
  M5.Display.print("CURRENT TRIP");

  M5.Display.setTextSize(2);
  M5.Display.setTextColor(TFT_WHITE);
  M5.Display.setCursor(14, 62);
  M5.Display.printf("%.2f km", tripMeters / 1000.0);

  // Persistent Total Odometer Box
  M5.Display.drawRoundRect(6, 116, 123, 82, 6, TFT_DARKGREY);
  M5.Display.setTextSize(1);
  M5.Display.setTextColor(TFT_YELLOW);
  M5.Display.setCursor(14, 124);
  M5.Display.print("TOTAL (SAVED)");

  M5.Display.setTextSize(2);
  M5.Display.setTextColor(TFT_GREEN);
  M5.Display.setCursor(14, 148);
  M5.Display.printf("%.2f km", totalMeters / 1000.0);

  drawFooter("Hold[A] Reset Trip", "[B]Save  Hold[B]Page");
}

void drawDrivePage() {
  drawHeader("DRIVE");

  // Preset Mode Card
  M5.Display.drawRoundRect(6, 30, 123, 46, 6, TFT_DARKGREY);
  M5.Display.setTextSize(1);
  M5.Display.setTextColor(TFT_ORANGE);
  M5.Display.setCursor(12, 36);
  M5.Display.print("PRESET ([B] CHANGE):");

  M5.Display.setTextSize(2);
  M5.Display.setTextColor(TFT_WHITE);
  M5.Display.setCursor(12, 52);
  M5.Display.print(DRIVE_LABELS[drivePresetIdx]);

  // Throttle Status Card
  uint16_t driveCol = driveActive ? TFT_DARKGREEN : TFT_NAVY;
  M5.Display.fillRoundRect(6, 82, 123, 56, 6, driveCol);
  M5.Display.setTextSize(1);
  M5.Display.setTextColor(TFT_LIGHTGREY);
  M5.Display.setCursor(14, 90);
  M5.Display.print(driveActive ? "THROTTLE ACTIVE:" : "HOLD [A] TO MOVE");

  M5.Display.setTextSize(2);
  M5.Display.setTextColor(TFT_WHITE);
  M5.Display.setCursor(14, 108);
  M5.Display.printf("%2d km/h", speedKmh);

  // Explicit Brake / Stop Card
  bool brakedRecently = (millis() < brakeBannerUntil);
  uint16_t brakeCol = brakedRecently ? TFT_RED : TFT_MAROON;
  M5.Display.fillRoundRect(6, 144, 123, 56, 6, brakeCol);
  M5.Display.setTextSize(2);
  M5.Display.setTextColor(TFT_WHITE);
  M5.Display.setCursor(22, 154);
  M5.Display.print("BRAKE");
  M5.Display.setTextSize(1);
  M5.Display.setCursor(14, 178);
  M5.Display.print(brakedRecently ? "STOPPED & DISARMED" : "Release or 2x[A]");
  drawFooter("Hold[A]Go 2x[A]Brake", "[B]Mode  Hold[B]Page");
  }

void drawMenuPage() {
  drawHeader("SETTINGS");

  const char* items[] = {
    "Gear",
    "Color",
    "Effect",
    "Lock",
    "Alarm",
    "Bell"
  };

  char valBuf[16];
  for (int i = 0; i < 6; i++) {
    int y = 28 + (i * 29);
    if (i == menuCursor) {
      M5.Display.fillRoundRect(4, y, 127, 25, 4, HEADER_BLUE);
      M5.Display.setTextColor(TFT_YELLOW);
    } else {
      M5.Display.drawRoundRect(4, y, 127, 25, 4, TFT_DARKGREY);
      M5.Display.setTextColor(TFT_WHITE);
    }
    M5.Display.setTextSize(1);
    M5.Display.setCursor(10, y + 8);
    M5.Display.print(items[i]);

    switch (i) {
      case 0: snprintf(valBuf, sizeof(valBuf), "%s", gearMode == 0x01 ? "HIGH" : "LOW"); break;
      case 1: snprintf(valBuf, sizeof(valBuf), "%s", COLOR_NAMES[lightColor]); break;
      case 2: snprintf(valBuf, sizeof(valBuf), "%s", EFFECT_NAMES[lightEffect]); break;
      case 3: snprintf(valBuf, sizeof(valBuf), "%s", isUnlocked ? "OPEN" : "LOCKED"); break;
      case 4: snprintf(valBuf, sizeof(valBuf), "%s", alarmActive ? "ON" : "OFF"); break;
      case 5: snprintf(valBuf, sizeof(valBuf), "RING"); break;
    }
    M5.Display.setCursor(66, y + 8);
    M5.Display.print(valBuf);
  }

  drawFooter("[A]Change  [B]Next", "Hold [B]: Next Page");
}

void drawUI() {
  M5.Display.startWrite();
  M5.Display.fillScreen(TFT_BLACK);
  switch (currentPage) {
    case PAGE_DASH:  drawDashboard();    break;
    case PAGE_ODO:   drawOdometerPage(); break;
    case PAGE_DRIVE: drawDrivePage();    break;
    case PAGE_MENU:  drawMenuPage();     break;
  }
  M5.Display.endWrite();
}

void setup() {
  auto cfg = M5.config();
  M5.begin(cfg);
  M5.Display.setRotation(0); // Portrait mode (135 x 240, BtnA at bottom)
  M5.Display.setBrightness(100);

  prefs.begin("se3minit", false);
  totalMeters     = prefs.getDouble("total_m", 0.0);
  lastSavedMeters = totalMeters;
  lastOdoMs       = millis();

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

  if (now - lastOdoMs >= 250) {
    double dtSec = (now - lastOdoMs) / 1000.0;
    lastOdoMs = now;
    if (connected && speedKmh > 0) {
      double dist = (speedKmh / 3.6) * dtSec;
      tripMeters  += dist;
      totalMeters += dist;
      saveOdometerIfNeeded(false);
      if (currentPage == PAGE_ODO) needsRedraw = true;
    }
  }

  if (pClient == nullptr || !pClient->isConnected()) {
    if (connected) {
      connected   = false;
      driveArmed  = false;
      driveActive = false;
      saveOdometerIfNeeded(true);
      drawUI();
    }
    connectToSuitcase();
    delay(400);
    return;
  }

  // Global Page Switch: Hold Button B (>600ms)
  if (M5.BtnB.wasHold()) {
    if (currentPage == PAGE_DRIVE) triggerBrakeAndDisarm();
    currentPage = (currentPage + 1) % 4;
    needsRedraw = true;
  }
  else {
    switch (currentPage) {
      case PAGE_DASH:
        if (M5.BtnA.wasDoubleClicked()) {
          gearMode = (gearMode == 0x00) ? 0x01 : 0x00;
          sendPkt16(15, gearMode);
          needsRedraw = true;
        } else if (M5.BtnA.wasPressed()) {
          sendPkt16(14, 0x01);
        }
        if (M5.BtnA.wasReleased()) {
          sendPkt16(14, 0x00);
        }
        if (M5.BtnB.wasClicked()) {
          lightColor = (lightColor + 1) % 8;
          sendPkt16(12, lightColor);
          if (lightEffect == 0x00) {
            lightEffect = 0x03;
            delay(40);
            sendPkt16(13, lightEffect);
          }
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
            needsRedraw = true;
          }
          if (now - lastHeartbeatMs >= 200) {
            lastHeartbeatMs = now;
            uint8_t spdByte = (uint8_t)DRIVE_PRESETS[drivePresetIdx];
            sendPkt18(spdByte, 0x02);
          }
        } else if (driveActive) {
          triggerBrakeAndDisarm();
        }
        break;

      case PAGE_MENU:
        if (M5.BtnB.wasClicked()) {
          menuCursor = (menuCursor + 1) % 6;
          needsRedraw = true;
        }
        if (M5.BtnA.wasClicked()) {
          switch (menuCursor) {
            case 0:
              gearMode = (gearMode == 0x00) ? 0x01 : 0x00;
              sendPkt16(15, gearMode);
              break;
            case 1:
              lightColor = (lightColor + 1) % 8;
              sendPkt16(12, lightColor);
              break;
            case 2:
              lightEffect = (lightEffect + 1) % 5;
              sendPkt16(13, lightEffect);
              break;
            case 3:
              isUnlocked = !isUnlocked;
              sendPkt16(4, isUnlocked ? 0x01 : 0x00);
              break;
            case 4:
              alarmActive = !alarmActive;
              sendPkt16(0, alarmActive ? 0x01 : 0x00);
              break;
            case 5:
              sendPkt16(14, 0x01);
              delay(300);
              sendPkt16(14, 0x00);
              break;
            case 6:
              saveOdometerIfNeeded(true);
              M5.Power.powerOff();
          }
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

