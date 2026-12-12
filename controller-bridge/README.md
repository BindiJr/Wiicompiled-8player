# Controller bridge, Stage 1

Stage 1 is a one-module prototype: Bluepad32 on a Pico 2 W sends controller
events over USB CDC to a PC diagnostic tool. The game integration is a later
stage. No board is required to inspect the protocol; the live monitor requires
the bridge and a serial port.

## Draft wire protocol v1

USB CDC carries binary frames only. Firmware diagnostics must use a separate
UART or be disabled; text on CDC would corrupt the stream.

Each frame is:

| Field | Size | Meaning |
|---|---:|---|
| Sync | 1 | `0xB5` |
| Length | 1 | Number of following bytes in `type + payload` (1-65) |
| Type | 1 | Frame type below |
| Payload | 0-64 | Type-specific bytes |
| CRC-8 | 1 | CRC-8/SMBUS (poly `0x07`, init `0`), over `length`, `type`, and `payload` |

All multibyte integers are little-endian. The receiver scans for sync and
discards a frame with an invalid length or CRC before resynchronizing.

| Type | Direction | Payload |
|---|---|---|
| `0x01 HELLO` | module → PC | Protocol version `u8`, firmware version major/minor/patch `u8` each, module unique ID `u64`, max pads `u8`, local Bluetooth address `u8[6]` |
| `0x02 PAD_UP` | module → PC | Handle `u8`, Bluetooth address `u8[6]` in Bluepad32 byte order, VID `u16`, PID `u16`, name length `u8`, UTF-8 name (0-31 bytes) |
| `0x03 PAD_STATE` | module → PC | Handle `u8`, sequence `u16`, module timestamp in microseconds `u32`, buttons `u32`, four signed stick axes `s16` (left X/Y, right X/Y; see canonical ranges below), left and right triggers `u16` (0-1023), battery percent `u8` (`0xFF` unknown) |
| `0x04 PAD_DOWN` | module → PC | Handle `u8`, reason `u8` (`0` normal, `1` link loss, `2` local capacity) |
| `0x05 HEARTBEAT` | module → PC | Empty; sent four times per second |
| `0x06 LINK_STATS` | module → PC | Handle `u8`, reports in previous interval `u16`, largest report gap in ms `u16`, RSSI `s8` dBm (`127` unknown) |
| `0x81 RUMBLE` | PC → module | Handle `u8`, weak `u8`, strong `u8`, duration ms `u16` |
| `0x82 PLAYER` | PC → module | Handle `u8`, player-index LED hint `u8` (`0` off, `1-12` assigned; not a game-slot assignment) |
| `0x83 PAIRING` | PC → module | Duration seconds `u16` (`0` stops pairing) |
| `0x84 FORGET` | PC → module | Bluetooth address `u8[6]` |

`PAD_STATE` is emitted for each Bluepad32 gamepad callback, with a wrapping
sequence number per handle and a monotonic module timestamp. Handles are local
to a module and may be reused after `PAD_DOWN`; Bluetooth address is the stable
controller identity. The monitor reports packet gaps but does not infer radio
latency from the timestamp alone: Stage 1 needs a host timestamp at receipt and
a direct-Windows-Bluetooth baseline for the same controller.

### Canonical `PAD_STATE` values

These values are bridge semantics, not the controller's vendor-specific report
layout. Firmware maps Bluepad32's parsed state into them; the host maps them to
SDL/game input.

| Bit / axis | Meaning |
|---|---|
| Button bit 0-3 | South, East, West, North face-button positions |
| Button bit 4-9 | Left shoulder, right shoulder, left trigger click, right trigger click, left-stick click, right-stick click |
| Button bit 10-13 | D-pad Up, Down, Right, Left |
| Button bit 14-17 | System, Select/Back, Start, Capture |
| Button bit 18-31 | Reserved; send as zero in v1 |
| Axis 0-3 | Left X, left Y, right X, right Y; signed `s16`, Bluepad32 range -512..511; negative X is left, negative Y is up |
| Trigger 0-1 | Left trigger, right trigger; `u16`, normalized 0..1023 |

Button names describe positions rather than printed letters. The firmware must
configure Bluepad32's mapping consistently so South/East/West/North mean the
same physical positions for every model; verify this against the Pico example
and the game before freezing v1. A trigger at rest is zero. Axis zero is
centered. If a controller has no second stick or triggers, report zero for
those controls. Battery `0xFF` means unknown. Bluepad32's canonical gamepad
structure documents stick axes as `-512..511`, pedals as `0..1023`, and
separate button, D-pad, and miscellaneous-button fields
([`uni_gamepad.h`](https://github.com/ricardoquesada/bluepad32/blob/main/src/components/bluepad32/include/controller/uni_gamepad.h)).

`PLAYER` is a player-index hint for controller LEDs, not a player-slot
assignment. Pairing chooses which module owns a Bluetooth bond; the game
assigns a connected controller to an available player slot. The current frame
set has no explicit pairing-state / command-result response: success can be
observed as `PAD_UP`, but the host cannot yet distinguish "scan started" from
"scan command was ignored." Resolve whether to add that status before the
pairing UI is implemented. The host should start scanning on one selected
module at a time. The first prototype can start pairing from the PC UI; a
physical enclosure button needs a dedicated GPIO and a new module-to-host
`PAIR_REQUEST` event. Pico BOOTSEL is not a normal GPIO input.

One radio per board and roughly four controllers per board remain a measured
target, not a guarantee. The product goal is four modules / sixteen radio
connections; the game's player limit is separate and must be confirmed on the
active WiiCompiled branch.

### Mapping review (Dec 12, 2026): Bluepad32 in, SDL out

Checked against Bluepad32 `main` at d49ff7a (`uni_gamepad.h`) and SDL3's gamepad API. The firmware copies
Bluepad32's bits; nothing is remapped per model in v1.

| Bridge bit | Bluepad32 | SDL3 gamepad |
|---|---|---|
| 0-3 South, East, West, North | `BUTTON_A`, `_B`, `_X`, `_Y` (`buttons` bits 0-3; Bluepad32 names them by position, Xbox letters) | `SDL_GAMEPAD_BUTTON_SOUTH`, `_EAST`, `_WEST`, `_NORTH` |
| 4, 5 shoulders | `BUTTON_SHOULDER_L`, `_R` (bits 4, 5) | `LEFT_SHOULDER`, `RIGHT_SHOULDER` |
| 6, 7 trigger clicks | `BUTTON_TRIGGER_L`, `_R` (bits 6, 7) | none: SDL has trigger axes only; the host ignores these or uses them as a digital fallback |
| 8, 9 stick clicks | `BUTTON_THUMB_L`, `_R` (bits 8, 9) | `LEFT_STICK`, `RIGHT_STICK` |
| 10-13 D-pad Up, Down, Right, Left | `dpad` bits 0-3 (`DPAD_UP`, `_DOWN`, `_RIGHT`, `_LEFT`) | `DPAD_UP`, `DPAD_DOWN`, `DPAD_RIGHT`, `DPAD_LEFT` |
| 14 System | `MISC_BUTTON_SYSTEM` (`misc_buttons` bit 0) | `GUIDE` |
| 15 Select/Back | `MISC_BUTTON_SELECT` (bit 1) | `BACK` |
| 16 Start | `MISC_BUTTON_START` (bit 2) | `START` |
| 17 Capture | `MISC_BUTTON_CAPTURE` (bit 3) | `MISC1` |
| Axes 0-3 | `axis_x`, `axis_y`, `axis_rx`, `axis_ry`, -512..511, Y down positive | `LEFTX`, `LEFTY`, `RIGHTX`, `RIGHTY`, -32768..32767, Y down positive: multiply by 64 |
| Triggers 0, 1 | `brake` (left), `throttle` (right), 0..1023 | `LEFT_TRIGGER`, `RIGHT_TRIGGER`, 0..32767: multiply by 32 |
| Battery | `battery`, 0 unknown, 1 empty .. 255 full | percent; the bridge sends `(battery - 1) * 100 / 254`, `0xFF` unknown |

Open points: Nintendo pads print A/B and X/Y swapped against these positions (Bluepad32 reports positions, so South
is the lower button on every model; the game's own per-model rules decide what a position means). Bluepad32 has
no paddle, touchpad or gyro fields in the frame; v1 leaves them out.

## Layout

- `firmware/`: the Pico 2 W application. `protocol.c/.h` frame encoder; `bridge_app.c` the Bluepad32 platform
  (controller callbacks to frames, host commands to Bluepad32 calls); `main.c` the USB side.
- `tools/bridge_monitor.py`: PC-side decoder, live monitor, and sender of test commands.

## Firmware (stage 1B)

Two contexts. Bluepad32's callbacks and every call into Bluepad32 / BTstack run in the BTstack context (the
radio driver's background context); they never touch USB and never log per report: each frame is built there and
put whole into an 8 KB byte queue. The main loop drains the queue into USB CDC, reads host frames, and hands
commands back to the BTstack context (`btstack_run_loop_execute_on_main_thread`). When the queue is full a frame
is dropped whole, so the host sees a sequence gap, never a torn frame.

- The CDC port carries frames only. Text logs go to the UART pins (GP0/GP1, 115200), not to USB.
- A host "has the port open" when it raises DTR (pyserial and .NET do by default). Until then frames are thrown
  away; on DTR the module sends `HELLO`, then a `PAD_UP` for every connected pad, then live traffic.
- `HEARTBEAT` four times a second; `LINK_STATS` once a second per pad (reports and the largest gap between two
  reports in that second, measured on the module; RSSI not read yet, sent as 127).
- `PAD_DOWN` reason is always 0 for now: Bluepad32's disconnect callback does not say why.
- Commands: `RUMBLE` (weak, strong, duration), `PLAYER` (1-4 one LED each, above that the number in binary),
  `PAIRING` (seconds; 0 stops scanning), `FORGET` (one Classic bond by address; `FF:FF:FF:FF:FF:FF` every bond).
- Pairing is open from power-on in this stage (no host tool sends `PAIRING` yet). Stored bonds are kept across
  power cycles (the stock example deleted them at every start).
- Up to 4 pads (`CONFIG_BLUEPAD32_MAX_DEVICES` in Bluepad32's Pico W settings, used unchanged).

### Building and flashing

Tools (doc 72, stage 1A): Pico SDK 2.3.1, Arm GNU Toolchain 14.2 (arm-none-eabi), picotool and pioasm 2.3.1,
CMake, Ninja, and Bluepad32 `main` at d49ff7a. With the Arm `bin`, CMake and Ninja on PATH:

```powershell
$env:PICO_SDK_PATH = 'D:\mariokart_8_player\pico-tools\pico-sdk'
$env:BLUEPAD32_ROOT = 'D:\mariokart_8_player\pico-tools\bluepad32'
cmake -S controller-bridge/firmware -B D:\mariokart_8_player\pico-tools\build-bridge -G Ninja -DCMAKE_BUILD_TYPE=Release `
    -Dpicotool_DIR=D:\mariokart_8_player\pico-tools\picotool\picotool -Dpioasm_DIR=D:\mariokart_8_player\pico-tools\sdk-tools\pioasm
cmake --build D:\mariokart_8_player\pico-tools\build-bridge
```

Flash: put the Pico in BOOTSEL mode and copy `controller_bridge.uf2` onto its drive. A Pico already running this
firmware (or the stock example) goes to BOOTSEL without the button when its serial port is opened once at 1200
baud.

## Hardware status

Stage 1B runs on one Pico 2 W with one Xbox Wireless Controller (model 1708, Bluetooth Classic); results in doc
72 section 8. Not done: more than one pad, a long run, LE pads, RSSI, the pairing-state reply, game integration.

## Alternate route under consideration: PC-hosted Bluetooth

The BTstack Windows WinUSB port is a real alternative to several Pico modules,
but it is not yet a demonstrated multi-radio controller host. Windows requires
replacing the selected dongle's driver with WinUSB, and the current transport
source has process-global USB handles and no visible USB-path selector. BTstack
documents pinning different USB paths for concurrent examples on its libusb
and Qt ports; that is evidence for the underlying multi-radio idea, not proof
that the Windows port already supports it. A Windows proof would need to show
that separate host processes can claim distinct adapters and pass controller
events and rumble over IPC. A practical first experiment would use two known
USB dongles on a powered hub; the PCIe carrier is only packaging until that
works.

Sources: [BTstack Windows WinUSB port](https://bluekitchen-gmbh.com/btstack/ports/existing_ports/index.html#btstack-port-for-windows-systems-using-the-winusb-driver),
[BTstack transport source](https://github.com/bluekitchen/btstack/blob/master/platform/windows/hci_transport_h2_winusb.c),
[BTstack USB-path examples](https://bluekitchen-gmbh.com/btstack/ports/existing_ports/index.html#btstack-port-for-posix-systems).

## Multi-module PC monitor

Install `pyserial`, then give the monitor every module's serial port from the
repository root:

```powershell
python controller-bridge/tools/bridge_monitor.py COM5 COM6 COM7 COM8
```

The monitor reads each port on its own thread and combines all modules into one
controller inventory. It uses the Bluetooth address as the controller identity
and the `(serial port, local handle)` pair only to route incoming frames, so a
controller seen on another module is recognized as the same device. It displays
the address, module ID, last state time, sequence gaps, and largest host-observed
report gap. `PAD_STATE` traffic is counted but hidden by default; pass `--states`
to print every state frame.
Summary output defaults to once every five seconds; change it with
`--summary-interval 2`. Each summary also shows every pad's latest buttons, sticks and
triggers, the module's own count of reports and largest gap for the last second, and the totals of frames,
bad CRCs and bad lengths. `--buttons` prints a state frame whenever a pad's buttons change;
`--rumble-on-south` sends a `RUMBLE` to a pad when its South button goes down (the PC-to-module path);
`--seconds N` stops after N seconds. If a serial cable is unplugged, that port is reported
and removed from the live inventory; restart the monitor after reconnecting it.

The port defaults to 115200 baud; USB CDC ignores the UART baud rate on most
systems. Use `--baud` only if the selected serial backend requires it. One port
still works as before, for example `...bridge_monitor.py COM5`.
