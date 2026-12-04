# se3minit - the repo for the Airwheel SE3miniT
software for the Airwheel SE3miniT suitcase (currently only a python app and some arduino code ;) )

Reverse engineered bluetooth commands from the Android APK at https://www.airwheel.net/home/app

Tools used JADX (https://github.com/skylot/jadx) and blutter (https://github.com/worawit/blutter)

---

# WHY (now)
As my body is failing me and I still intend to attend interesting and exhausting events, I've been looking for some sort of mobility aid that is transportable by train, without the need for help with lifting and handling by others.

I ended up with one of the lightest options that has a motor, has ample of space for gear and tools - a drivable suitcase.

On 2nd hand marketplaces I've found an Airwheel SE3miniT suitcase cheaply with a total weight of 6kg (including motor, frame etc).

As the battery was broken, I've come up with an replacement battery solution 

-- the instructions and 3d print files are on https://www.thingiverse.com/thing:7437710.

This replacement battery does not (currently) have a battery level indicator. While it is nice to be able to press a button on the battery to see the remaining power left, that is only possible in stationary mode, while you're riding, pressing a button somewhere on the battery and read out an indication at the back of the suitcase is impossible. So I had the glorious idea, to try to figure out the battery level telemetry bluetooth stream the Android App can receive (running the BT app on my phone during an event, where you should keep bluetooth turned off didn't even cross my mind).

Seems I went a bit further.

I think I actually replicated all reasonable functions from the Android App. (if there is something missing please let me know by raising an issue)

---
# Python app
## Requirements
not much just bluez and python3-bleak, besides python3 obviously

Install with:
```text
sudo apt update
sudo apt install -y python3 python3-bleak bluez
```


---


## Pairing
Pairing the suitcase is required prior of running the python app.

While I originally wrote a scanning feature into my python app, the suitcases name was NOT in the realm of what I expected. (and I dropped that option for now)

Hence I opened the Android app and looked up the suitcases bluetooth MAC address once it was connected, and then paired the suitcase on my Debian the normal way: (replace `00:00:00:00:00:00` with your suitcases BT MAC address)
```text
bluetoothctl
scan on
.. wait
pair 00:00:00:00:00:00
trust 00:00:00:00:00:00
quit
```

---

## Usage
enter your suitcases MAC address in the se3minit_python_app.py
```text
nano se3minit_python_app.py
```
run with:
```text
python3 se3minit_python_app.py
```

---
# Arduino code for an M5StickS3
## Requirements
an M5 Stick S3

3d print files for a fitting mount on the suitcase are on https://www.thingiverse.com/thing:7444698.

### Install with Arduino IDE:
```text
sudo apt update
sudo apt install -y arduino
```

### Arduino IDE Build & Flash Settings
* **Libraries Required:** `M5Unified` and `NimBLE-Arduino` 
* **Board:** `ESP32S3 Dev Module`
* **USB CDC On Boot:** `Enabled`
* **Flash Size:** `8MB (64Mb)`
* **Partition Scheme:** `Huge APP (3MB No OTA/1MB SPIFFS)`
* **PSRAM:** `OPI PSRAM`

---

# M5StickS3 Companion Controller for Airwheel SE3MiniT documentation

A standalone ESP32-S3 BLE dashboard, trip odometer, remote drive controller, and 6-axis IMU reversing alarm for the **Airwheel SE3MiniT** motorized suitcase, built for the **M5Stack M5StickS3** (`135 × 240` portrait TFT display).

You can also choose the c3nav version, just obtain an API key onsite, flash firmware and see if you broadcast, and get a location displayed on the odometer screen of you M5StickS3 (c3nav needs to be enabled in settings first). This feature is experimental.

---

## Global Navigation & Header Bar
* **Top Header Bar:** Displays the active screen title, 4 page-indicator dots, and a live **M5StickS3 internal battery icon** (turns cyan while charging).
* **Switch Pages:** **Hold `BtnB`** (`> 0.6s`) from any main screen *(automatically brakes and disarms the motor if leaving the Drive screen)*.

---

## Screens & Button Controls

### 1. Dashboard (`SE3MiniT`)
* **Top Card:** Suitcase battery percentage (`%`), pack voltage (`V`), and color-coded charge bar.
* **Middle Card:** Centered speed readout (`km/h`)—highlights in orange with a minus sign (`-3 km/h`) when reversing via Remote Drive or IMU detection.
* **Bottom Card:** Live motor load bar (`0–20`), active speed limit (`LOW 6 km/h` / `HIGH 13 km/h`), and active LED color + last IMU launch score (`+0.XX` / `-0.XX`).
* **Controls:**
  * **Hold `BtnA`:** Ring the bell (`SOLID` continuous tone or `PULSE` alarm cadence).
  * **Double-Click `BtnA`:** Toggle `LOW (6 km/h)` ↔ `HIGH (13 km/h)` gear.
  * **Short-Click `BtnB`:** Cycle LED light colors *(auto-enables Solid On if lights were Off)*.

### 2. Odometer (`ODOMETER`)
* **Current Trip (`km`):** Distance accumulated since power-on or last trip reset.
* **Total Odometer (`km`):** Lifetime distance persisted automatically to ESP32 NVS Flash every `50 m` *(survives reboots and suitcase battery swaps)*.
* **c3nav status:** APs found, HTTP code *(for debugging)*.
* **Controls:**
  * **Hold `BtnA`:** Reset Current Trip to `0.00 km`.
  * **Short-Click `BtnB`:** Force-save Total Odometer to Flash immediately.

### 3. Remote Drive (`DRIVE`)
* **Preset Card:** Shows the active drive mode (`FWD 50%`, `FWD 80%`, `REV -35%`).
* **Throttle Card:** Displays live speed and turns green while actively driving.
* **Brake Card:** Highlights bright red (`STOPPED & DISARMED`) when braking/disarming.
* **Controls:**
  * **Short-Click `BtnB`:** Cycle drive presets (`FWD 50%` → `FWD 80%` → `REV -35%`).
  * **Hold `BtnA`:** Arms the motor (`Unlock` → `Control On` → `Remote Mode`) and streams the `200 ms` throttle heartbeat.
  * **Release `BtnA` or Double-Click `BtnA`:** Immediately zeroes throttle, exits Remote Mode, and restores your selected gear.

### 4. Settings Menu (`SETTINGS` — 14 Persistent Items)
* **Controls:** **Short-Click `BtnB`** to scroll down; **Short-Click `BtnA`** to toggle/trigger the highlighted item *(all settings save automatically to NVS Flash and sync to the suitcase upon BLE connection)*:

| Setting | Options | Function |
| :--- | :--- | :--- |
| **`Gear`** | `LOW` / `HIGH` | Sets suitcase top speed (`6 km/h` vs `13 km/h`) |
| **`Color`** | `White`, `Red`, `Blue`, `Green`, `Pink`, `Turquoise`, `Yellow`, `Red&Skin` | Sets the suitcase's LED bar color |
| **`Effect`** | `Off`, `Waning`, `Blinking`, `Solid On`, `Chill RGB` | Sets the LED animation pattern |
| **`LedBrt`** | `10` .. `100` (`10%` steps) | LED brightness setting in `%` |
| **`Lock`** | `OPEN` / `LOCKED` | Electronic motor lock/unlock |
| **`Alarm`** | `ON` / `OFF` | Anti-lost alarm mode |
| **`RevBeep`** | `ON` / `OFF` | Enables/disables the `350 ms` pulsed bell during reversing & remote drive |
| **`RevSens`** | `LOW` / `MED` / `HIGH` | Sets IMU reverse-launch trigger sensitivity (`-0.14`, `-0.07`, `-0.03`) |
| **`BellMod`** | `SOLID` / `PULSE` | Manual Dashboard bell behavior (continuous tone vs `250 ms` alarm pulse) |
| **`BatMode`** | `CALC` / `RAW` | `CALC` computes 10S Li-Ion `%` (`30V–42V`); `RAW` displays the ESC's reported `%` |
| **`BatCal`** | `-2.0V` .. `+2.0V` (`0.5V` steps) | Voltage calibration offset for `BatMode: CALC` |
| **`CalRev`** | `START` / `START*` (`*` = calibrated) | Launches the **3-Step 6-Axis IMU Calibration Wizard** (`Hold Still` → `Drive Forward` → `Drive Reverse`) |
| **`c3nav`** | `ON` / `OFF` | c3nav location mode |
| **`Power`** | `OFF` | Saves all settings & odometer to Flash and powers off the M5StickS3 |

---



# Protocol reference
the interesting part
* **Protocol Family:** `smart_box` (`226c0000` UART bridge)
* **Primary Service UUID:** `226c0000-6476-4566-7562-66734470666d`
  * **Write Characteristic:** `226c00aa-6476-4566-7562-66734470666d` *(Write With Response, Handle 12)*
  * **Notify Characteristic:** `226c00bb-6476-4566-7562-66734470666d` *(Notify, Handle 14, CCCD `0x2902` Handle 16)*

## A. Connection & Wake-Up Sequence
1. Connect to `00:00:00:00:00:00`.
2. Write the **16-byte `0xFF` wake-up packet** to `226c00aa` **before** enabling notifications
   (subscribing prior to this wake-up write fails with `ATT error 0x0e`): `FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF`
4. Wait ~`200 ms`, then subscribe (`start_notify`) to `226c00bb`.
5. All writes to `226c00aa` must use **Write With Response** (`response=True`).

---

## B. Incoming Telemetry Packet (`226c00bb` — 18 Bytes)

Notifications stream continuously on `226c00bb` as 18-byte frames (`0x12`).
* **Example frame:** `00 00 06 00 4A 27 64 13 00 00 00 00 05 04 01 00 00 04`

| Byte Index | Field | Encoding / Range | Notes |
| :---: | :--- | :--- | :--- |
| `0..1` | Header / Status | `uint8` | Typically `0x00 0x00` |
| **`2`** | **Current Speed** | `uint8` (`0`..`20`) | Speed in **km/h** |
| **`3..4`** | **Battery Fine ADC** | `uint16` big-endian | `(b3 << 8) \| b4`, increments while charging |
| **`5`** | **Battery Pack Voltage** | `uint8` (`30`..`42`, app-clamped at `43`) | Pack voltage in **Volts (`V`)** |
| **`6`** | **Battery Percentage** | `uint8` (`0`..`100`) | Charge level in **`%`** (3-sample debounced) |
| **`7`** | **Motor Load / Current** | `uint8` | `0` when idle; rises under load (e.g., `3`..`19`) |
| `8..11` | Trip / Odometer | `uint16` × 2 | Distance counters |
| **`12`** | **Echo: Light Color** | `uint8` (`0x00`..`0x07` / `0xFF`) | Echoes last LED color (`0xFF` = unchanged) |
| **`13`** | **Echo: Light Effect** | `uint8` (`0x00`..`0x04` / `0xFF`) | Echoes last LED effect (`0xFF` = unchanged) |
| **`14`** | **Echo: Bell State** | `uint8` (`0x00` / `0x01` / `0xFF`) | Echoes bell (`0x01` = ringing, `0x00` = off) |
| **`15`** | **Echo: Gear / Control** | `uint8` (`0x00` / `0x01` / `0xFF`) | `0x00` = Low Gear, `0x01` = High Gear / Control |
| `16` | Reserved / Sub-status | `uint8` | Typically `0x00` |
| **`17`** | **Work Mode** | `uint8` | `0x01` = Idle/Standby<br>`0x02` = Remote/Ready<br>`0x04` = Riding/Active |

---

## C. Outgoing Control Packets (`226c00aa`)

### C.1. Single-Parameter Control Commands (16 Bytes, `0xFF`-Padded)
All single-setting commands use a **16-byte array filled with `0xFF`**, modifying only one target byte index:

| Feature | Byte Index | Values | Example Payload (Hex) |
| :--- | :---: | :--- | :--- |
| **Anti-Lost Alarm** | `0` | `0x01` = On, `0x00` = Off | `01 FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF` |
| **Unlock / Lock** | `4` | `0x01` = Unlock, `0x00` = Lock | `FF FF FF FF 01 FF FF FF FF FF FF FF FF FF FF FF` |
| **Light Color** | `12` | `0x00`..`0x07` *(see table below)* | `FF FF FF FF FF FF FF FF FF FF FF FF 02 FF FF FF` |
| **Light Effect** | `13` | `0x00`..`0x04` *(see table below)* | `FF FF FF FF FF FF FF FF FF FF FF FF FF 03 FF FF` |
| **Bell / Horn** | `14` | `0x01` = Ring, `0x00` = Silence | `FF FF FF FF FF FF FF FF FF FF FF FF FF FF 01 FF` |
| **Gear / Control** | `15` | `0x00` = Low Gear (~6 km/h)<br>`0x01` = High Gear (~13 km/h) | `FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF 01` |

#### LED Light Color Values (Byte Index `12`)
* `0x00` = White
* `0x01` = Red
* `0x02` = Blue
* `0x03` = Green
* `0x04` = Pink
* `0x05` = Turquoise
* `0x06` = Yellow
* `0x07` = Red & Skin

#### LED Light Effect Values (Byte Index `13`)
* `0x00` = Off
* `0x01` = Waning
* `0x02` = Blinking
* `0x03` = Constant On
* `0x04` = Multicolour Chill
* *(Note: Values `0x05` and above produce no visible effect on SE3MiniT)*

#### ASCII `AT+` Commands for brightness setting:
Adjust front LED strip brightness directly via strings such as `AT+BRIGH=<pct>,1` (ranging from `10` to `100`).

---

### C.2. Remote Motor Drive Commands (18 Bytes, `0xFF`-Padded)
Motor drive uses an **18-byte array filled with `0xFF`**, setting bytes `16` and `17`:

#### 1. Arming Sequence (Run Once Before Sending Throttle)
  Note: while testing it became obvious I need to run a series of 4 commands to start the motor remotely, some of those commands get sent when you open a menu/subpage in the Android apk.
      I wanted one simple command to run via script, hence these have been put in sequence in the script, the movement itself are single impulses, in order to sustain movement, you need to resend the command ever 200ms, the stop command also quits the remote mode.
1. **Unlock (`16B`):** `idx 4 = 0x01` *(wait ~80 ms)*
2. **Enable Control (`16B`):** `idx 15 = 0x01` *(wait ~80 ms)*
3. **Enter Remote Mode (`18B`):** `idx 16 = 0xFF, idx 17 = 0x02` *(wait ~120 ms; Mode byte `17` becomes `0x02`)*

#### 2. Continuous Throttle (Must Repeat Every `~200 ms`)
* **Format (`18B`):** `FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF <speed_int8> 02`
* **Byte `16` (`<speed_int8>`):** Signed 8-bit throttle percentage (`speed & 0xFF`):
  * **Forward:** `+1` to `+100` (`0x01`..`0x64`, e.g., `50%` = `0x32`, `80%` = `0x50`)
  * **Reverse:** `-1` to `-60` (`0xFF`..`0xC4`, e.g., `-35%` = `0xDD`)
  * **Stop:** `0` (`0x00`)
* **Byte `17`:** `0x02` (Active Remote Mode)

#### 3. Stop & Disarm Sequence
1. **Zero Throttle (`18B`):** `idx 16 = 0x00, idx 17 = 0x02` *(wait ~80 ms)*
2. **Exit Remote Mode (`18B`):** `idx 16 = 0x00, idx 17 = 0x01` *(wait ~80 ms)*
3. **Restore User Gear (`16B`):** `idx 15 = 0x00` (Low) or `0x01` (High)

# NOTE of warning:
current testing for the app and the M5StickS3 show something is wrong with the battery percentage reading I get from the telemetry stream.
Whether this is only broken for me, as I use a replacement battery and have different ADC readings compared to the original battery, or whether this is an error in the manufacturers software I don't know. and cannot test.
Solution is easy - I implement a different voltage - percentage curve and ignore the telemetry stream (* under the assumption the voltage reading as actually correct - verify with multi-meter!)
