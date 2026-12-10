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

## Layout

- `firmware/`: protocol encoder used by the future Pico application.
- `tools/bridge_monitor.py`: PC-side decoder and live serial monitor.

## Hardware status

Not built or flashed. Bluepad32/Pico SDK integration, pairing controls,
controller callbacks, rumble/LED commands, and the 30-minute multi-pad run
remain to be done with a Pico 2 W. The protocol is now concrete enough for that
work to proceed without touching game code.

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
`--summary-interval 2`. If a serial cable is unplugged, that port is reported
and removed from the live inventory; restart the monitor after reconnecting it.

The port defaults to 115200 baud; USB CDC ignores the UART baud rate on most
systems. Use `--baud` only if the selected serial backend requires it. One port
still works as before, for example `...bridge_monitor.py COM5`.
