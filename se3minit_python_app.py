## Rebuild of Android APK at https://www.airwheel.net/home/app in python for Airwheel SE3miniT
##
## needs
## sudo apt update && sudo apt install -y python3-bleak bluez
##
## gives out telemetry as in speed, battery percentage, battery voltage, load on motor, mode and an echo of commands sent
## you can remote dirve forwards, backwards, stop, ring the bell and set colours and effects
## scanning for a device ID (name) is interesting (mine is called Hi-B-1285U000021, and I scripted a discovery for Airwheel..), so lookup the right MAC address in the app and enter it here



import asyncio
import sys
import termios
import tty
from bleak import BleakClient

## enter your suitcases bluetooth MAC address here
MAC_ADDRESS = "00:00:00:00:00:00"
CHAR_WRITE  = "226c00aa-6476-4566-7562-66734470666d"
CHAR_NOTIFY = "226c00bb-6476-4566-7562-66734470666d"

MODES = {
    0x00: "OFF / INIT",
    0x01: "IDLE / STANDBY",
    0x02: "REMOTE / READY",
    0x04: "RIDING / ACTIVE",
}

LIGHT_COLORS = {
    0x00: "White",
    0x01: "Red",
    0x02: "Blue",
    0x03: "Green",
    0x04: "Pink",
    0x05: "Turquoise",
    0x06: "Yellow",
    0x07: "Red & Skin",
}

LIGHT_EFFECTS = {
    0x00: "Off",
    0x01: "Waning",
    0x02: "Blinking",
    0x03: "Constant On",
    0x04: "Multicolour Chill",
}

GEARS = [
    ("LOW GEAR (~6 km/h)", 0x00),
    ("HIGH GEAR (~13 km/h)", 0x01),
]

active_speed = None
is_armed = False
pause_telem = False
last_telem = ""
gear_idx = 0

def make_pkt16(index: int, value: int) -> bytes:
    buf = bytearray([0xFF] * 16)
    buf.__setitem__(index, value & 0xFF)
    return bytes(buf)

def make_pkt18(idx16: int, idx17: int) -> bytes:
    buf = bytearray([0xFF] * 18)
    buf.__setitem__(16, idx16 & 0xFF)
    buf.__setitem__(17, idx17 & 0xFF)
    return bytes(buf)

def make_brigh_cmd(pct: int) -> bytes:
    clamped = max(10, min(100, int(pct)))
    return f"AT+BRIGH={clamped},1".encode("ascii")

def on_uart(sender, data: bytearray):
    global last_telem
    if pause_telem:
        return
    if len(data) >= 18:
        b = list(data)
        _, _, speed_kmh, b3, b4, voltage_v, bat_pct, current, _, _, _, _, e12, e13, e14, e15, _, mode = b[:18]
        raw_adc = (b3 << 8) | b4
        mode_str = MODES.get(mode, f"0x{mode:02X}")
        gear_str = "HIGH" if e15 == 0x01 else ("LOW" if e15 == 0x00 else f"0x{e15:02X}")
        line = (
            f"[TELEM] Speed={speed_kmh:2d} km/h | Bat={bat_pct:3d}% ({voltage_v}V, ADC:{raw_adc:3d}) "
            f"| Load={current:2d} | Gear={gear_str} | Mode={mode_str} | Echo={e12:02X} {e13:02X} {e14:02X} {e15:02X}"
        )
        if line != last_telem:
            last_telem = line
            print(f"\r{line}\033[K")

async def arm_drive(client: BleakClient):
    global is_armed
    if is_armed:
        return
    await client.write_gatt_char(CHAR_WRITE, make_pkt16(4, 0x01), response=True)   # Unlock
    await asyncio.sleep(0.08)
    await client.write_gatt_char(CHAR_WRITE, make_pkt16(15, 0x01), response=True)  # Control/High-Gear ON
    await asyncio.sleep(0.08)
    await client.write_gatt_char(CHAR_WRITE, make_pkt18(0xFF, 0x02), response=True) # Remote Mode
    await asyncio.sleep(0.12)
    is_armed = True

async def stop_and_disarm(client: BleakClient):
    global active_speed, is_armed
    active_speed = None
    await client.write_gatt_char(CHAR_WRITE, make_pkt18(0x00, 0x02), response=True)
    await asyncio.sleep(0.08)
    if is_armed:
        await client.write_gatt_char(CHAR_WRITE, make_pkt18(0x00, 0x01), response=True)
        await asyncio.sleep(0.08)
        # Restore selected user gear (index 15) instead of forcing 0x00
        _, gear_val = GEARS[gear_idx]
        await client.write_gatt_char(CHAR_WRITE, make_pkt16(15, gear_val), response=True)
        is_armed = False

async def drive_heartbeat(client: BleakClient):
    while True:
        if active_speed is not None:
            await client.write_gatt_char(CHAR_WRITE, make_pkt18(active_speed, 0x02), response=True)
        await asyncio.sleep(0.2)

def print_help():
    print("\n--- SE3MiniT Instant-Key Console ---")
    print("  [w]         -> Drive FORWARD (50%)")
    print("  [x]         -> Drive REVERSE (-35%)")
    print("  [Space / s] -> INSTANT STOP & Disarm")
    print("  [g]         -> Toggle Gear: LOW (~6 km/h, idx15=00) <-> HIGH (~13 km/h, idx15=01)")
    print("  [b]         -> Ring Bell (0.5s)")
    print("  [l]         -> Cycle Light Color (White, Red, Blue, Green, Pink, Turquoise, Yellow, Red & Skin)")
    print("  [e]         -> Cycle Light Effect (Off, Waning, Blinking, Constant On, Multicolour Chill)")
    print("  [d]         -> Dim LED Brightness (-10%, down to 10%)")
    print("  [u]         -> Increase LED Brightness (+10%, up to 100%)")
    print("  [c]         -> Custom cmd ('gear 0/1/2', 'fwd 80', 'rev 40', 'color red', 'effect chill', 'lock', 'unlock')")
    print("  [h]         -> Show Help")
    print("  [q]         -> Stop & Quit\n")

async def key_loop(client: BleakClient):
    global active_speed, pause_telem, gear_idx
    print_help()
    fd = sys.stdin.fileno()
    old_settings = termios.tcgetattr(fd)
    light_color = 0x00
    light_effect = 0x00
    light_brightness = 100
    loop = asyncio.get_running_loop()

    try:
        tty.setcbreak(fd)
        while True:
            ch = await loop.run_in_executor(None, sys.stdin.read, 1)
            key = ch.lower()

            if key in ("q", "\x03"):
                await stop_and_disarm(client)
                break
            elif key in (" ", "s"):
                await stop_and_disarm(client)
                print(">>> EMERGENCY STOP & DISARMED <<<")
            elif key == "w":
                await arm_drive(client)
                active_speed = 50
                print(">>> FORWARD 50% (press Space or 's' to stop) <<<")
            elif key == "x":
                await arm_drive(client)
                active_speed = -35
                print(">>> REVERSE -35% (press Space or 's' to stop) <<<")
            elif key == "g":
                gear_idx = (gear_idx + 1) % len(GEARS)
                label, val = GEARS[gear_idx]
                await client.write_gatt_char(CHAR_WRITE, make_pkt16(15, val), response=True)
                print(f">>> Gear Switched -> {label} (idx 15 = 0x{val:02X}) <<<")
            elif key == "b":
                await client.write_gatt_char(CHAR_WRITE, make_pkt16(14, 0x01), response=True)
                await asyncio.sleep(0.5)
                await client.write_gatt_char(CHAR_WRITE, make_pkt16(14, 0x00), response=True)
            elif key == "l":
                light_color = (light_color + 1) % 8
                await client.write_gatt_char(CHAR_WRITE, make_pkt16(12, light_color), response=True)
                if light_effect == 0x00:
                    light_effect = 0x03
                    await asyncio.sleep(0.06)
                    await client.write_gatt_char(CHAR_WRITE, make_pkt16(13, light_effect), response=True)
                print(f">>> Light Color: {LIGHT_COLORS[light_color]} (0x{light_color:02X}) | Effect: {LIGHT_EFFECTS[light_effect]} <<<")
            elif key == "e":
                light_effect = (light_effect + 1) % 5
                await client.write_gatt_char(CHAR_WRITE, make_pkt16(13, light_effect), response=True)
                print(f">>> Light Effect: {LIGHT_EFFECTS[light_effect]} (0x{light_effect:02X}) | Color: {LIGHT_COLORS[light_color]} <<<")
            elif key == "d":
                light_brightness = max(10, light_brightness - 10)
                await client.write_gatt_char(CHAR_WRITE, make_brigh_cmd(light_brightness), response=True)
                print(f">>> LED Brightness: {light_brightness}% (AT+BRIGH={light_brightness},1) <<<")
            elif key == "u":
                light_brightness = min(100, light_brightness + 10)
                await client.write_gatt_char(CHAR_WRITE, make_brigh_cmd(light_brightness), response=True)
                print(f">>> LED Brightness: {light_brightness}% (AT+BRIGH={light_brightness},1) <<<")
            elif key == "h":
                print_help()
            elif key == "c":
                pause_telem = True
                termios.tcsetattr(fd, termios.TCSADRAIN, old_settings)
                print("\nCustom cmd ('gear 0/1/2', 'fwd 80', 'rev 40', 'color pink', 'effect chill', 'lock', 'unlock'): ", end="", flush=True)
                line = await loop.run_in_executor(None, sys.stdin.readline)
                tty.setcbreak(fd)
                pause_telem = False

                cmd = line.strip().lower()
                if cmd.startswith("gear "):
                    val = int(cmd.split().pop(), 16)
                    await client.write_gatt_char(CHAR_WRITE, make_pkt16(15, val), response=True)
                    print(f">>> Gear idx 15 -> 0x{val:02X} <<<")
                elif cmd.startswith("fwd"):
                    parts = cmd.split()
                    spd = max(1, min(100, int(parts.pop(1)) if len(parts) > 1 else 50))
                    await arm_drive(client)
                    active_speed = spd
                    print(f">>> FORWARD {spd}% (press Space or 's' to stop) <<<")
                elif cmd.startswith("rev"):
                    parts = cmd.split()
                    spd = max(1, min(60, int(parts.pop(1)) if len(parts) > 1 else 35))
                    await arm_drive(client)
                    active_speed = -spd
                    print(f">>> REVERSE -{spd}% (press Space or 's' to stop) <<<")
                elif cmd.startswith("color "):
                    arg = cmd[6:].strip()
                    matched = next((k for k, v in LIGHT_COLORS.items() if arg in v.lower()), None)
                    val = matched if matched is not None else int(arg, 16)
                    light_color = val
                    await client.write_gatt_char(CHAR_WRITE, make_pkt16(12, val), response=True)
                    print(f">>> Light Color -> {LIGHT_COLORS.get(val, hex(val))} <<<")
                elif cmd.startswith("effect "):
                    arg = cmd[7:].strip()
                    matched = next((k for k, v in LIGHT_EFFECTS.items() if arg in v.lower()), None)
                    val = matched if matched is not None else int(arg, 16)
                    light_effect = val
                    await client.write_gatt_char(CHAR_WRITE, make_pkt16(13, val), response=True)
                    print(f">>> Light Effect -> {LIGHT_EFFECTS.get(val, hex(val))} <<<")
                elif cmd.startswith("bright "):
                    val = max(10, min(100, int(cmd.split()[1])))
                    light_brightness = val
                    await client.write_gatt_char(CHAR_WRITE, make_brigh_cmd(val), response=True)
                    print(f">>> LED Brightness -> {val}% (AT+BRIGH={val},1) <<<")
                elif cmd == "unlock":
                    await client.write_gatt_char(CHAR_WRITE, make_pkt16(4, 0x01), response=True)
                elif cmd == "lock":
                    await stop_and_disarm(client)
                    await client.write_gatt_char(CHAR_WRITE, make_pkt16(4, 0x00), response=True)
                elif cmd.startswith("alarm "):
                    val = 0x01 if cmd.split().pop() == "1" else 0x00
                    await client.write_gatt_char(CHAR_WRITE, make_pkt16(0, val), response=True)
    finally:
        termios.tcsetattr(fd, termios.TCSADRAIN, old_settings)

async def main():
    print(f"Connecting to {MAC_ADDRESS}...")
    try:
        async with BleakClient(MAC_ADDRESS, timeout=15.0) as client:
            print("Connected! Initializing telemetry...")
            await client.write_gatt_char(CHAR_WRITE, bytes([0xFF] * 16), response=True)
            await asyncio.sleep(0.2)
            await client.start_notify(CHAR_NOTIFY, on_uart)
            hb_task = asyncio.create_task(drive_heartbeat(client))
            try:
                await key_loop(client)
            finally:
                hb_task.cancel()
    except EOFError:
        pass
    print("\nDisconnected cleanly.")

if __name__ == "__main__":
    try:
        asyncio.run(main())
    except KeyboardInterrupt:
        print("\nDisconnected.")
