# 72 — Modular wireless controller bridge (study, Dec 9, 2026)

Backlog row C1, step 5 ("Bluepad32 hubs"), worked out as a design. At the time of this study, **no code,
hardware, or tests existed**. The isolated `codex/controller-bridge-stage1` branch now has a frame encoder,
wire-format draft, and serial monitor; there is still no Bluepad32 firmware or hardware result. Every
outside claim below has its source. Things nobody has checked are marked *unverified* and remain stage 1
measurements.

## Current planning status (Dec 10, 2026)

- The recommended architecture is still **Route B**: independent Pico radios, USB CDC streams, and one
  WiiCompiled-side bridge source. The host sees serial ports, not multiple Bluetooth radios.
- The long-term hardware target is **four modules with a provisional four controllers each (16 total)**.
  The game's supported player count is a separate cap: a 12-player game build would use up to three full
  modules, with the fourth as spare or later capacity.
- The in-progress protocol and monitor live under `controller-bridge/`; the current wire-format text there
  supersedes the first-draft table below. The button/axis definitions still need review against Bluepad32
  and the SDL mapping before firmware is written.
- Important correction: do not plan to use Pico BOOTSEL as an ordinary pairing button. BOOTSEL is wired to
  the flash chip select, not a normal RP2350 GPIO; Raspberry Pi's example reads it only by temporarily
  suspending flash access. Start pairing from the PC UI. If the finished box needs a physical button, wire a
  dedicated GPIO and add a module-to-host pairing-request event. See
  [Raspberry Pi's BOOTSEL explanation](https://www.raspberrypi.com/news/how-to-add-a-reset-button-to-your-raspberry-pi-pico/).

Note on names: the backlog row C1 calls the serial-packet idea "route A" and standard USB gamepads "route B".
This doc follows the conductor's brief instead: **route A = standard USB HID gamepads, route B = our own
protocol read by a new input source in the game.**

## The answer in short

- **Board: Raspberry Pi Pico 2 W ($7)**, for the prototype and for the final build. It is the only cheap board
  that has Bluetooth Classic (which Switch Pro, DualShock 4, DualSense and Wii U Pro pads need) and native USB at
  the same time. Its Bluetooth stack licence covers any use, including paid events.
- **About 4 controllers per module.** That is Bluepad32's default and what every project built on it claims.
  More than 4 is untested.
- **Route B (our own protocol, one input source in the game) is what makes it feel like one bridge.** Each
  connected controller becomes its own SDL "virtual gamepad" inside the game. Players stay on their numbers
  because the game identifies each pad by the controller's own Bluetooth address, whichever module it uses.
  Rumble and lights go back to whichever module holds that controller.
- **Route A (standard USB gamepads, SDL's SInput format) also works and needs no game code**, but a module
  cannot report one controller leaving on its own: a USB device can't drop one of its interfaces. So it is
  the "works in any game" fallback, not the main design.
- **Stages:** 1 module on the PC → 3 modules on a USB hub, merged by the game → later, all of that inside one
  box with an internal hub and one cable. A coordinator chip is not needed (see "Single box").
- **Prior art:** Bluepad32 (the Bluetooth host, Apache-2.0) is the base. Joypad OS (Apache-2.0) is the best
  reference and is already a working one-controller-per-board bridge. GP2040-CE (MIT) has no Bluetooth host.

## 1. Hardware

### Which chips do Bluetooth Classic

| Board | Classic (BR/EDR) | Native USB device | Bluepad32 | Price |
|---|---|---|---|---|
| **Pico 2 W** (RP2350 + CYW43439) | yes | yes (RP2350 USB 1.1 full speed) | yes, all listed pads | **$7** |
| Pico W (RP2040 + CYW43439) | yes | yes | yes, all listed pads | $6 |
| Original ESP32 (WROOM-32 DevKitC) | yes | **no**, only a USB-to-serial chip (up to 3 Mbps) | yes, all listed pads | ~$8-10 |
| ESP32-S3 / C3 / C5 / C6 / H2 | **no**, BLE only | S3 yes | only a subset of pads | ~$8-15 |

Sources:
- Bluepad32 README: "The original ESP32, Pico W, and Pico 2 W support all listed controllers"; the S3/C3/C5/C6/H2
  "support only a subset" — https://github.com/ricardoquesada/bluepad32
- `docs/supported_gamepads.md`: the S3/C3/C5/C6/H2 "do **not** support `BR/EDR`" —
  https://github.com/ricardoquesada/bluepad32/blob/main/docs/supported_gamepads.md
- Raspberry Pi docs: Pico W / Pico 2 W use the CYW43439 with "Support for Bluetooth Classic" —
  https://www.raspberrypi.com/documentation/microcontrollers/pico-series.html
- Bluepad32's Pico W example links `pico_btstack_classic` and needs Pico SDK 2.3.0 or newer
  (`examples/pico_w/CMakeLists.txt`, `docs/plat_picow.md`).
- ESP32 DevKitC: "Single USB-to-UART bridge chip, providing transfer rates up to 3 Mbps" —
  https://docs.espressif.com/projects/esp-dev-kits/en/latest/esp32/esp32-devkitc/user_guide.html
- Prices: Pico W $6 and Pico 2 W $7 (official, raspberrypi.com product page and launch post); ESP32-DevKitC
  roughly $8-10 at DigiKey (non-US pages, US price not confirmed).

Which pads need Classic (Bluepad32 `supported_gamepads.md`): DualSense, DualShock 4/3, Switch Pro, Joy-Con,
Wii U Pro, Wii Remote and 8BitDo pads are Classic. Switch 2 pads, Xbox Series (model 1914), Steam and Stadia
pads are BLE. The Xbox One S pad (1708) is Classic on old firmware and BLE from v5. **Both kinds work on the
Pico 2 W and the original ESP32.**

### Can the Pico W run Bluepad32 and be a USB device at once?

Yes. Bluepad32's own Pico W example already has USB stdio on (`pico_enable_stdio_usb(... 1)`), which in the
Pico SDK is a TinyUSB CDC (serial) device. So "Bluetooth host plus USB serial device" is the example as it
ships. Projects that do Bluetooth host plus USB *gamepad* on a Pico W: PicoSwitch-WirelessGamepadAdapter
(Bluepad32 + TinyUSB, "Multiple gamepads support (4 max)", its roadmap says multi-pad "needs better testing")
— https://github.com/juan518munoz/PicoSwitch-WirelessGamepadAdapter ; OGX-Mini (Bluetooth "in early testing")
— https://github.com/wiredopposite/OGX-Mini ; and Joypad OS (below).

### Why the Pico 2 W over the Pico W and the ESP32

- **Pico 2 W over Pico W:** same radio, same price give or take $1, but the RP2350 has about twice the RAM
  (520 KB against 264 KB). Bluepad32 says more connected pads cost more RAM (Kconfig help for
  `BLUEPAD32_MAX_DEVICES`), so the headroom matters if we try 5-6 pads per module.
- **Pico 2 W over the original ESP32:** native USB (no serial chip, and route A becomes possible), and the
  licence. Bluepad32 sits on BTstack, whose licence allows use "solely for personal benefit and not for any
  commercial purpose" (https://github.com/bluekitchen/btstack/blob/master/LICENSE). Raspberry Pi's licence
  grant covers commercial use on "Pico W, Pico WH, Pico 2 W, Pico 2 WH, and RM2"
  (`pico-sdk/src/rp2_common/pico_btstack/LICENSE.RP`). Club use is non-commercial either way, but a paid-entry
  event on ESP32 boards is a grey area; on Pico boards it is covered. (Not legal advice.)
- **The ESP32 is still a fine backup:** with route B the module talks serial anyway, so an ESP32 module can
  speak the same protocol through its USB-to-serial chip and sit next to Pico modules.
- Pico 2 W has only its on-board antenna. If range or crowding at events turns out to be a problem, the
  ESP32-DevKitC-32UE (U.FL connector for an external antenna, ~$10) is the board to try. *Unverified* whether
  it's needed; stage 1 measures it.

### Parts lists (rough US prices, Dec 2026)

**Prototype, 1 module (~$20-25):**

| Part | Qty | ~Price |
|---|---|---|
| Raspberry Pi Pico 2 W (or Pico 2 WH, headers already fitted, ~$8) | 1 (+1 spare) | $7-14 |
| USB-A to micro-USB data cable, 1-2 m (gets the board away from the PC case) | 1 | $5 |
| Small case or 3D print (optional) | 1 | $0-5 |

For the first prototype, start pairing from the PC monitor/UI, so no button wiring is needed. For a physical
box button later, use a separate GPIO input on a designated module and add a `PAIR_REQUEST` frame.

**Bridge, 3 modules = 12 players (~$60-80):**

| Part | Qty | ~Price |
|---|---|---|
| Raspberry Pi Pico 2 W | 3 (+1 spare) | $28 |
| **Powered** USB 2.0 hub, 4-7 ports, with its own power supply | 1 | $20-30 |
| USB data cables 1 m (spread the modules apart) | 3 | $10-15 |
| Cases | 3 | $0-15 |
| Optional: Pico 2 (no W, $5) or a status LED strip, for the single box later | — | — |

A USB 2.0 hub on purpose: USB 3.0 ports and hubs leak noise into the 2.4 GHz band (a long-known issue, Intel
white paper "USB 3.0 Radio Frequency Interference Impact on 2.4 GHz Wireless Devices", 2012). Keep modules
off USB 3 ports and away from USB 3 cables.

## 2. Controllers per module, airtime, latency

**Limits that exist in code:**
- Bluepad32 `BLUEPAD32_MAX_DEVICES`: default 4, no maximum given, "The higher the number, the more RAM it will
  take" (`src/components/bluepad32/Kconfig`).
- Pico W example `btstack_config.h`: `MAX_NR_HCI_CONNECTIONS 4`, `MAX_NR_HID_HOST_CONNECTIONS 4`,
  `MAX_NR_L2CAP_CHANNELS 6`. A Classic HID pad normally opens 2 L2CAP channels (control and interrupt), so 6
  already looks tight for 4 Classic pads. *Unverified*: whether these can be raised, and the CYW43439's own
  Classic connection limit.
- ESP32: `BTDM_CTRL_BR_EDR_MAX_ACL_CONN` range 1-7 (Bluepad32's example sets 5).
- Bluetooth Classic itself: a piconet has at most 7 active devices besides the host (Bluetooth core spec).

**In practice:** every Bluepad32-based adapter says "up to 4". There is an old issue titled "More than three
Xboxone handles will cause problems" (bluepad32 #91). No reliable report of more than 4 per board was found.
**Working assumption: 4 per module.** A 12-player setup needs 3 modules; 16-radio capacity needs 4. Test 5-6 only as exploratory headroom after 4 is stable, not as a product promise.

**Airtime:** the busiest pads are PlayStation pads, which report every 1-4 ms; a Switch Pro reports about every
15 ms. Four DualSense pads on one radio are the worst case. That is also why several modules beat one radio
even before Windows' own limits: each module is its own piconet with its own schedule.

**Latency.** No Bluepad32 measurement exists. The nearest one is BlueRetro (another ESP32 Bluetooth adapter),
controller press to adapter output: PS4/PS5 ≈ 5.4 ms, Xbox One 8.8, Switch Pro 12.4, Wii U Pro 13.2,
8BitDo 16.2 ms (https://hackaday.io/project/170365/log/187443). DS4Windows' notes give the pads' own Bluetooth
intervals as DS4 ~4 ms, DualSense ~3 ms, Switch Pro ~16 ms
(https://kanuan.github.io/DS4WSite/troubleshooting/input-delay-bt). Most of that is the pad's own report
interval, which a PC's Bluetooth radio pays too. What the bridge adds is the hop to the PC: one USB full-speed
frame (1 ms) plus the PC reader thread handing it to SDL. **Expected: about 1-2 ms more than a pad paired
straight to the PC**, against a 16.7 ms game frame. *Unverified*; stage 1 measures it (timestamps in the frames,
below).

## 3. Prior art (what to reuse)

| Project | What it really does | Licence | Use it for |
|---|---|---|---|
| **Bluepad32** (ricardoquesada) | Bluetooth host library for ESP32 / Pico W / Pico 2 W: pad parsing, pairing, rumble (`play_dual_rumble`), player LEDs (`set_player_leds`, 4-bit), lightbar; each connection carries the pad's Bluetooth address (`uni_bt_conn_t.btaddr`). No USB output. | Apache-2.0, on BTstack (see licence above) | **The firmware's base.** |
| **Joypad OS** (joypad-ai/joypad-os, formerly USBRetro) | Universal controller firmware for RP2040 / Pico W / Pico 2 W, ESP32-S3, nRF52840. Inputs: USB host (up to 10 pads via a hub), Bluetooth (Classic + BLE on Pico W), more. 14 USB output modes (HID, SInput, XInput, PS3/4, Switch, ..., CDC) plus retro consoles. Rumble and LEDs passed back. Its `bt2usb` build defaults to SInput. **But: "Max players: 1 per USB device output"** — several pads can only be merged into one. ~1.8k stars, monthly releases. | Apache-2.0 (keep NOTICE, don't use the Joypad name) | Reference for SInput output, feedback forwarding, pad quirks. **As-is it already gives "one Pico 2 W per player"** (stage 0 below). |
| **GP2040-CE** | Firmware for building *one* controller (arcade sticks) on RP2040; 14 USB modes; USB-host add-ons; no Bluetooth host (the Pico W fork GP2040-BT was archived Apr 2026). One pad per board. | MIT | USB descriptors per mode, as reference only. |
| OGX-Mini | Pico W / Pico 2 W / ESP32 adapter, USB out; `MAX_GAMEPADS` > 1 only in DInput/Switch modes. Bluetooth "early testing". | MIT + Apache-2.0/BTstack for Bluetooth builds | Read its `MAX_GAMEPADS` code before writing a multi-pad USB descriptor. |
| BlueRetro (darthcloud) | ESP32, 4+ pads, but outputs to retro consoles; archived Dec 2025. | Apache-2.0 | Latency numbers above; nothing else. |
| HID Remapper (jfedor2) | Pico W Bluetooth → USB HID remapper, aimed at mice/keyboards. | MIT | Nothing directly. |

Sources: the repos' READMEs and LICENSE files; Joypad OS output modes:
https://github.com/joypad-ai/joypad-os/blob/main/docs/output/usb-device.md ; GP2040-CE:
https://github.com/OpenStickCommunity/GP2040-CE ; GP2040-BT archived: https://github.com/OpenStickCommunity/GP2040-BT .

## 4. Host side: route A vs route B

What the game already does (aurora `lib/gamepad.cpp`, doc 39 controller rules): a controller's port *is* its
player number; nobody moves when someone else comes or goes; a controller that drops out and returns gets its
number back **only on a sure match: the same serial or the same device path**
(`place_new_controllers`, "Coming back: only on a sure match"). Player lights follow the port: Switch pads get
a raw light packet from aurora's lights thread (`pad_cache.cpp`), every other pad gets
`SDL_SetGamepadPlayerIndex`. So the bridge has to give SDL **a serial that belongs to the controller**, and
has to turn a player index into that controller's lights.

Facts from the SDL the game builds (SDL 3.4.10, `connect-ws\Dependencies\SDL`):
- Windows paths name the USB interface (`\\?\HID#VID_..&PID_..&MI_nn#<instance>#...`): **a path can never
  follow a controller from one module to another; only a serial can.**
- **SInput** (`src/joystick/hidapi/SDL_hidapi_sinput.c`, new in SDL 3.4): a HID gamepad format made for
  microcontrollers, VID 0x2E8A (Raspberry Pi) PID 0x10C6 and a few others (`SDL_IsJoystickSInputController`).
  SDL asks the device for its FEATURES, and bytes 18-23 of the reply **become the gamepad's serial**
  (`HIDAPI_SetDeviceSerial`). It has rumble, a raw player-LED command (`SINPUT_DEVICE_COMMAND_PLAYERLED` with
  SDL's player index) and RGB. `IsSupportedDevice` does not check the interface number, so every interface of a
  composite device should become its own pad (*unverified on Windows*). On by default (follows the HIDAPI hint;
  the game doesn't turn it off).
- Emulating Sony or Nintendo pads would also let us choose the serial (DS4 feature report 0x12, Switch Pro
  status reply), but it means pretending to be another company's product, and DS4 player colours repeat after 7.
  SInput is made for this; use it.
- Xbox 360 emulation: avoid. XInput has 4 slots.
- **SDL virtual gamepads** (`SDL_AttachVirtualJoystick`): any number, callbacks for `Rumble`, `SetLED`,
  `SetPlayerIndex`, and the game can pick the vendor/product so SDL treats it as, say, a PS4 or Switch Pro pad.
  **But no serial and no path** (`VIRTUAL_JoystickGetDevicePath` returns NULL, no serial field).

### Route A — each module is standard USB gamepads (SInput)

```
 pads ))) [Pico 2 W: Bluepad32 → 4 SInput interfaces] ══USB══ hub ══ PC ── SDL HIDAPI SInput ── aurora
```

- **Good:** no game code at all. Steam, other games, any SDL 3.4 app sees them. Rumble and player LEDs work
  through SDL's SInput driver. 4 interfaces fit easily (RP2350/RP2040 USB has 16 endpoints; 4 gamepads at 1 ms
  is a few percent of a full-speed bus).
- **The problem:** a USB device's set of interfaces is fixed while it is plugged in. When one controller turns
  off, the module can't make just that pad disappear; it can only keep reporting a pad at rest, or re-enumerate
  the whole module, which drops its other three players for a second and shows three "reconnect" windows.
  And SDL reads the serial once, when the pad opens, so a serial per controller only holds if interface *k*
  keeps the same controller.
- **Stable slots in route A** therefore means: the serial is **module serial + interface number** (a fixed
  "port", like a GameCube adapter), and the module itself keeps controller X on interface *k* (stored in flash).
  Players then keep their number per module port, not per controller. A controller moved to another module
  becomes a new pad. The game never learns that a controller turned off (no reconnect window). That is good
  enough for "plug into any PC", not for "one continuous bridge".
- **One Pico per player** removes the problem (each controller is its own USB device, so unplug = gone, and
  Joypad OS does this today). 12 boards and 12 radios, though, and the user asked for ~4 per module.

### Route B — our own protocol, merged by the game (recommended)

```
 pads ))) [module 1: Bluepad32 + USB CDC serial] ═╗
 pads ))) [module 2]                              ═╬═ hub ═ PC ─ game: bridge input source ─┬─ SDL virtual gamepad per controller ─ aurora (unchanged rules)
 pads ))) [module 3]                              ═╝                                         └─ rumble / player index → the module holding that controller
 wired pads and pads paired to Windows ───────────────────────────── SDL as today ───────────┘
```

- One module = one USB serial port (CDC; an ESP32 module = its USB-to-serial chip, same protocol).
- The game's **bridge input source** (one thread) finds the modules, reads their frames, and for every
  controller that connects it attaches an **SDL virtual gamepad**; when the controller (or its whole module)
  goes away it detaches it. From there on, aurora treats it like any other SDL pad: same port rules, same title
  and join screens, same F10, same reconnect windows.
- **Identity:** the controller's Bluetooth address. The one aurora change: let the bridge source tell aurora
  "SDL pad #N has serial AA-BB-..." (virtual pads have none), read in `controller_identity()`. Then "coming back"
  works by controller, whichever module it reconnects through.
- **Rumble / lights:** the virtual pad's `Rumble` and `SetPlayerIndex` callbacks send a frame to the module
  that holds that controller now (the source keeps address → module). Bluepad32 turns the index into the pad's
  player LEDs (4-bit) or lightbar. Players 9-12 need their own 4-LED patterns (doc 66 step 5 already plans
  that for Switch pads).
- **Losing a module** = its serial port closes: only its pads are detached (their players get the usual
  reconnect windows). The other modules are untouched.
- **Coexists** with wired pads and pads paired to Windows: those still come through SDL as now. (Don't pair
  the same controller to both Windows and a module.)
- **Choosing the SDL type:** create the virtual pad with the real controller's vendor/product (Bluepad32
  knows the model), so aurora's per-type defaults (face-button layout, `g_defaultButtons...`) apply as they do
  for that pad over plain Bluetooth.

**Why B:** it is the only route where a controller turning off, coming back on another module, or a module
dying behaves exactly like the game's existing rules for any pad. The price is game code (one new source file,
a small aurora hook) and a firmware protocol we own.

**Both, one firmware:** the module firmware can offer route A as a second mode (a build or a held-button
choice): SInput with "module + port" serials, for other games and for the stage 0 check. Route B's CDC link
and route A's SInput interfaces can even be on the same USB device, with the game telling the module which to
use; *unverified* whether that is worth it.

### Wire protocol history (route B)

The table below is the original first draft. The current working wire format and canonical state definitions
are in [`controller-bridge/README.md`](../../controller-bridge/README.md); treat that as the current protocol
source, while pairing-state acknowledgements and module-requested pairing remain open.

Framed, little-endian, each frame `[0xB5][len][type][payload][crc8]`, module → PC unless marked.

| Frame | Payload |
|---|---|
| `HELLO` | protocol version, firmware version, module serial (from the flash's unique ID), max pads, radio address |
| `PAD_UP` | handle (0-7 on this module), Bluetooth address (6), model / vendor / product, name |
| `PAD_STATE` | handle, sequence number, module timestamp (µs), buttons (32 bits), 6 axes (16 bits), battery |
| `PAD_DOWN` | handle, reason (turned off, out of range, link lost) |
| `LINK_STATS` (1/s) | per pad: reports per second, biggest gap, RSSI — this *is* C1 step 1's connection log, for free |
| `HEARTBEAT` (4/s) | — (a module that stops sending is treated as lost after ~1 s, even if Windows keeps the port) |
| PC → `RUMBLE` | handle, weak, strong (0-255), duration ms |
| PC → `PLAYER` | handle, player number 1-12 (module picks the LED pattern), or 0 = off |
| PC → `PAIRING` | on (seconds) / off |
| PC → `FORGET` | Bluetooth address (drop its bond) |

`PAD_STATE` is sent on every report from the pad (not on a timer), so no latency is added on the module.
The timestamps let stage 1 measure radio-to-game latency and gaps per pad.

## 5. Slots and pairing

- **Player numbers stay the game's job** (doc 39): bridge pads join the same pool as every other pad. The
  bridge never decides who is player 3; the title and join screens do. "Your number is your seat" then works
  across modules, because the identity is the controller's address.
- **Pairing** (a new pad): start with a PC UI action (later: F10 -> Controllers -> "Pair a controller"). The
  coordinator selects one module with free capacity (initial policy: fewest connected/bonded pads; only one
  module scans at a time, so radios cannot race to claim the same pad). Put the controller into its own
  pairing mode; it bonds to that module. Bonds should survive module reboot, but this must be verified on the
  Pico Bluepad32 platform. For a future physical button on the finished box, use a dedicated GPIO on a
  designated Pico and add a module-to-host `PAIR_REQUEST` event. Do not rely on BOOTSEL as a normal input.
- **Reconnecting:** Classic pads (DS4, Switch Pro) page the host they last bonded with, so a pad goes back to
  *its* module on its own. It keeps its player number anyway (identity = address), so "which module" never
  shows in the game.
- **Moving a pad to another module** (its module died, or to rebalance): forget it on the old one, pair on
  the new one. Player number unchanged.
- **Module full** (4 pads): it refuses new connections; pairing goes to another module. With 3 modules × 4
  there is no spare seat, so a fourth module is the event spare.
- **Lights:** pad lights show the player number, as for every pad (rule 1). Bluepad32 gives Switch-style pads
  a 4-bit pattern and PlayStation pads a lightbar colour; the bridge source passes the number, the module picks.
- **Health view:** `LINK_STATS` feeds C1 step 1's per-controller log and the connect screen's health view.

## 6. Game side (for later; files only read for this study)

| What | Where |
|---|---|
| Bridge input source: find modules, read frames, one SDL virtual gamepad per pad, callbacks back | **new** `runtime/src/input/bridge_input.cpp/.h` (a new folder next to `runtime/src/hle/input/`) |
| Start / stop it (setting, off by default) | `runtime/src/main.cpp` (near the SDL hints, ~l.1670), `include/runtime_config.h` |
| Identity for virtual pads (serial from the bridge) | aurora `lib/gamepad.cpp` `controller_identity()` / `place_new_controllers()`, a small API in `include/aurora/pad_cache.h` |
| Player index → lights | nothing: aurora already calls `SDL_SetGamepadPlayerIndex` for non-Switch pads (`lib/input/pad_cache.cpp`), which reaches the virtual pad's `SetPlayerIndex` |
| Rumble | nothing: `PADControlMotorForIndex` → SDL rumble → the virtual pad's `Rumble` callback |
| F10 pairing / module list | `runtime/src/settings_overlay.cpp` (a shared file: one owner per round) |
| 12 pads | doc 66 step 5 (`PAD_MAX_CONTROLLERS` 12, light patterns 9-12) — the bridge doesn't need it to start |
| Tests | a fake module (a script speaking the protocol over a virtual COM pair, or an in-process fake) so headless tests need no hardware |

`runtime/src/hle/input/pad.cpp` and `eight_view_pads.cpp` need **no change**: they reach pads through aurora's
port list, and virtual pads are ordinary entries there. Route A needs no game change at all.

## 7. Risks

| Risk | Why | What we do |
|---|---|---|
| **2.4 GHz crowding at events** (Wi-Fi, phones, other Bluetooth) | Bluetooth hops around it (adaptive frequency hopping), but a crowded hall costs retries = gaps | modules spread out, up high, line of sight; 2.4 GHz Wi-Fi of the event PC off; Pico's own Wi-Fi off (firmware); `LINK_STATS` shows gaps live; ESP32-32UE with an external antenna as the backup |
| USB 3 noise | USB 3 ports/cables radiate in the 2.4 GHz band | USB 2.0 hub, 1 m cables, modules away from the PC |
| 4 Classic pads may not fit the Pico W's BTstack settings | `MAX_NR_L2CAP_CHANNELS 6` looks low for 4 HID pads (unverified) | stage 1 raises the limits and tests 4, 5, 6 DualSense/Switch Pro pads |
| Latency | the pad's own Bluetooth interval dominates; bridge adds ~1-2 ms (unverified) | timestamps in `PAD_STATE`; compare against the same pad paired to Windows |
| Reconnection | Classic pads reconnect to their bonded module; a dead module strands its pads | spare module; F10 "forget / pair on another"; player numbers survive the move |
| SDL virtual pads and aurora's input thread | aurora opens pads on its own input thread (`pad_cache.cpp`); virtual pads are new to that path | stage 2 starts with a fake module in headless tests before hardware |
| Route A on Windows | composite device with several SInput interfaces not tested; a pad turning off can't be reported | route A stays the fallback; stage 0/1 checks that SDL lists each interface |
| Licence | BTstack non-commercial outside Raspberry Pi boards | Pico 2 W; firmware stays open source (Apache-2.0, as Bluepad32) |
| Firmware bugs per pad model | many pad quirks (8BitDo, third-party Switch pads) | Bluepad32 already carries them; test the event's own pad mix |
| Bluepad32 callback thread | raw API callbacks run on BTstack's thread; blocking USB/log output can delay Bluetooth processing | queue a copied state record and let a separate USB task serialize it ([raw API guide](https://bluepad32.readthedocs.io/en/stable/programmers_guide_raw/)) |
| Bond persistence | each controller is bonded to one module; behavior after power loss has not been observed on this custom Pico platform | reboot each module and controller; confirm bond and address survive before promising automatic reconnect |
| Pair button | BOOTSEL uses the flash chip-select line, not an ordinary GPIO | PC UI first; dedicated GPIO plus `PAIR_REQUEST` event in the packaged unit |
| Pair command result | current `PAIRING` command has no explicit module status reply | add pairing-state / command-result frame if the UI needs to distinguish scan-start failure from a pairing timeout |

## 8. Staged plan

The Pico arrives soon, so start with a measured bring-up rather than building the enclosure or trying six pads
immediately. Keep the game integration behind a later gate.

**Stage 0 - optional reference check.** Flash a released Joypad OS `bt2usb` build to see whether SInput gives a
useful one-controller-per-board fallback on this PC. Skip it if setup delays the custom firmware path; it is
not a prerequisite for Route B.

**Stage 1A - board and library smoke test.** Install the supported Pico SDK, build Bluepad32's Pico 2 W
example, flash it, and verify USB enumeration plus one controller from the user's actual collection. Record
exact model/firmware/mode and the button used to enter pairing mode. Confirm whether the Pico Bluepad32 port
connects, reports input, disconnects cleanly, and reconnects after a board reboot. Do not change the project
protocol until this stock example proves the library and board work together.

**Stage 1A result (Dec 12, 2026): passed with the user's first controller.** Bluepad32's stock `examples/pico_w`
on the user's Pico 2 W, one Xbox pad.

| Item | Value |
|---|---|
| Board | Raspberry Pi Pico 2 W (RP2350; `PICO_BOARD=pico2_w`); after flashing it enumerates as a USB serial device, VID 2E8A PID 0009 (COM3 here), the example's console |
| Tools (all under `D:\mariokart_8_player\pico-tools`, nothing system-wide) | Pico SDK 2.3.1 with its submodules; Arm GNU Toolchain 14.2.rel1 (arm-none-eabi, mingw zip); prebuilt picotool 2.3.1 and pioasm (raspberrypi/pico-sdk-tools v2.3.1-0); the build toolkit's CMake and Ninja |
| Bluepad32 | `main` at d49ff7a (Nov 23, 2026). The last stable tag 4.2.0 does not compile against SDK 2.3.1's BTstack (`hids_client_*` became `hids_host_*`); `main` does. Pin this commit for 1B |
| Build | `cmake -S bluepad32/examples/pico_w -B build-example -G Ninja -DPICO_BOARD=pico2_w -DCMAKE_BUILD_TYPE=Release -Dpicotool_DIR=<pico-tools>/picotool/picotool -Dpioasm_DIR=<pico-tools>/sdk-tools/pioasm` with `PICO_SDK_PATH` set and the Arm `bin` on PATH; 450 steps, well under a minute; output `bluepad32_picow_example_app.uf2` (1.26 MB) |
| Flash | Pico in BOOTSEL mode (drive H:), copy the `.uf2` onto it; it reboots into the firmware by itself |
| Controller | Xbox Wireless Controller, USB VID 045E PID 02FD: **model 1708** (Xbox One S era, 2 face buttons beside the Xbox button, no Share button) |
| Mode and firmware | **Bluetooth Classic (BR/EDR)**, found by inquiry (class of device 0x000508), not LE. Bluepad32 logs "Assuming it is firmware v4.8" for this PID over BR/EDR, so the pad's firmware is a 3.x / 4.x one; the exact version was not read (the Xbox Accessories app shows it). Updating it to 5.x would move it to Bluetooth LE |
| Pairing steps | Pad on (Xbox button), hold the pair button on the top edge about 3 s until the Xbox button blinks fast; the example scans all the time. Found at +0 s, link up at +8 s, "device ready" at +10 s; secure simple pairing auto-accepted by the example |
| Input | Left and right stick, A, B, X, Y seen in the console output; reports every 7-15 ms while a stick moves. Not exercised: triggers, bumpers, D-pad, the menu buttons |
| Rumble | Works: the example plays a 250 ms rumble on A and on B, and the pad rumbled (the user noticed it). X / Y drive player LEDs / light bar, which this pad lacks |
| Disconnect | Pad turned off (Xbox button held): both L2CAP channels closed, "device disconnected", device deleted, no errors |
| Reconnect after a Pico reboot | Pico unplugged and replugged (port back after 4 s); one press of the Xbox button and the pad connected by itself 3 s after the port came back, ready 8 s after, **without the pair button**. The log shows a new pairing confirmation on that reconnect (auto-accepted), so whether the Pico kept its link key over the power cycle is not settled; check it in 1C |
| Side effect | The pad is now paired to the Pico, not to the PC's own Bluetooth; it has to be re-paired to use it on the PC directly |

The full console log is in `D:\mariokart_8_player\session-notes\bridge-1a\serial-xbox1708-dec12.log`. The example's
console is text on USB CDC; the project protocol (1B) needs binary frames only on that port, so its diagnostics go
elsewhere, as the wire-format notes already say.

**Stage 1B - one-controller wire path.** Add the project firmware callback, canonical state mapping, CDC
framing, and PC monitor. Prove PAD_UP / PAD_STATE / PAD_DOWN, CRC recovery, host receipt gaps, and one rumble
command. Keep Bluetooth callbacks short: Bluepad32/BTstack are not thread-safe, and raw-API callbacks run on
the BTstack thread. Copy callback data to a queue; do not log or block on USB there.

**Stage 1B result (Dec 12, 2026): the one-controller wire path works.**
Project firmware `controller-bridge/firmware` (0.1.0, protocol 1) on the same Pico 2 W and Xbox 1708 pad, read by
`controller-bridge/tools/bridge_monitor.py` (pyserial 3.5). How the firmware is built is in
`controller-bridge/README.md`.

| Check | Result |
|---|---|
| Frames | `HELLO` (module ID 707C669FAF0C490C, 4 pads, radio 2C:CF:67:E7:93:52), `PAD_UP`, `PAD_STATE`, `PAD_DOWN`, `HEARTBEAT` (4/s), `LINK_STATS` (1/s) all decoded; a program that opens the port gets `HELLO` and the connected pads first |
| USB link | 2,225 state frames in one session: 0 sequence gaps, 0 bad CRC, 0 bad length |
| Inputs | A, B, X, Y, both bumpers, both trigger clicks, both stick clicks, D-pad in all four directions, View, Menu: each on its canonical bit. Both sticks reach -512..511 on both axes; both triggers 0..1023 |
| Not received | **The Xbox button** (bit 14): with this pad's 3.x / 4.x firmware it arrives on a HID page Bluepad32 does not parse (its log: "Unsupported page: 0x000c, usage: 0x0223"). Controller firmware 5.x (Bluetooth LE) is the likely fix; not tried |
| Report rate | 100-124 reports a second while a stick moves (the module's count); gap between reports: median 7.5 ms, 95% under 22.5 ms, 99% under 30 ms. The pad sends nothing while nothing changes |
| Rumble from the PC | `--rumble-on-south`: 5 A presses, 5 `RUMBLE` frames sent, executed in the BTstack context. Whether the user felt all five was not confirmed |
| Pad off / on | `PAD_DOWN`, then `PAD_UP` with the same address and handle about 20 frames later, twice |
| Pico unplug / replug | The user: one press of the Xbox button and the pad was back, no pair button; the monitor showed the pad connected afterwards. The firmware keeps its bonds (the stock example deleted them at start), but the monitor was not recording at that moment, so key reuse against a silent re-pair is not shown by a log |
| Longer run | About 3 minutes of ordinary play instead of 10 (the user judged 10 unnecessary): 4,885 state frames, 5,774 frames in all, 0 sequence gaps, 0 bad CRC. Up to 123 reports a second; gap between reports median 7.5 ms, 95% under 67 ms, largest 97 ms (the pad sends nothing while nothing changes, so long gaps under a held trigger are the pad's, not losses). Two `PAD_DOWN` / `PAD_UP` pairs, reason unknown (`PAD_DOWN` has no reason yet): the pad timing out or the user turning it off; not a lost USB frame |
| Not done | A second pad; `PLAYER`, `PAIRING`, `FORGET` are written and not exercised; RSSI |

Logs: `D:\mariokart_8_player\session-notes\bridge-1a\monitor-1b-*.log`. The game does not see the pad yet: that
is Stage 2 (the user tried it in the game on Dec 12 and asked).

**Stage 1C - radio capacity and reliability.** First run one pad for 30 minutes including disconnect/reconnect
and Pico reboot. Then test 2 and 4 pads, including the highest-report-rate models available. Record per-pad
report rate, gap distribution, disconnects, and whether bonds/identities survive reboot. Compare the same pad
on native PC Bluetooth. Treat 5-6 pads as exploratory only, not as a launch requirement. Do not claim four per
module until this passes on the actual board and controller mix.

**Stage 2 - host pairing coordinator and game integration.** Build a PC-side coordinator that opens pairing on
one eligible module at a time, selects a module with free capacity, remembers Bluetooth-address-to-module
ownership, and keeps player-slot assignment in the game. Resolve command acknowledgement / pairing-state
reporting before adding the UI. Use a fake module for software work; then make one real Pico appear as one
in-process SDL virtual gamepad and route rumble back. Add the Aurora identity hook so reconnects across modules
match the existing player identity rules. Keep the integration setting off by default until playtested.

**Stage 3 - three modules and the 12-player game path.** Run 12 controllers on three modules plus one wired
controller through a 12-player race. Verify pairing picks only one radio, unplugging a module drops only its
controllers, and a re-paired controller gets its saved player identity. If the active game branch has a
smaller player cap, first prove the bridge inventory separately and don't imply the hardware changed the game
limit.

**Stage 4 - 16-radio load and packaging.** Add the fourth module and test all 16 provisional radio slots at
once, even if the game build consumes only 12. Repeat the run with the final USB hub, cable spacing, antenna
orientation, and enclosure. Add a physical pairing button only after the UI path works; wire it to a dedicated
GPIO on one Pico and add `PAIR_REQUEST`, then make the host coordinator select the actual scanning module.
Measure sustained disconnect/gap rates before calling the unit reliable.
## 9. Open questions for the user

- Which pads will the event use (mix of PlayStation, Switch Pro, 8BitDo, Xbox)? It decides how many
  PlayStation pads share a radio.
- Stage 0 (SInput fallback) is optional; priority is the custom Route B stage 1.
