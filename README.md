# se3minit
software for the Airwheel SE3miniT suitcase (currently only a python app, but work in progress)

Reverse engineered bluetooth commands from the Android APK at https://www.airwheel.net/home/app

Tools used JADX (https://github.com/skylot/jadx) and blutter (https://github.com/worawit/blutter)


# Pairing
Pairing the suitcase is required for the python app to run.

While I originally wrote a scanning feature into my python app, the suitcases name was NOT in the realm of what I expected.

Hence I opened the Android app and looked up the suitcases bluetooth MAC address there, and then paired the suitcase on my Debian the normal way:
```text
bluetoothctl
scan on
.. wait
pair 00:00:00:00:00:00
trust 00:00:00:00:00:00
quit
```

# Protocol reference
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
| **`5`** | **Battery Pack Voltage** | `uint8` (`39`..`40`? tested, `0`..`42` expected) | Pack voltage in **Volts (`V`)** |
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

---

### C.2. Remote Motor Drive Commands (18 Bytes, `0xFF`-Padded)
Motor drive uses an **18-byte array filled with `0xFF`**, setting bytes `16` and `17`:

#### 1. Arming Sequence (Run Once Before Sending Throttle)
  Note: while testing it became obvious I need to run a series of 4 commands to start the motor remotely, I think some of those commands get sent when you open a menu/subpage in the Andoid apk.
      I wanted one simple command to run via script, hence these have been put in sequence in the script, same with 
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




     Step 3 - Restore User Gear (16B): idx 15 = 0x00 (Low) or 0x01 (High)
