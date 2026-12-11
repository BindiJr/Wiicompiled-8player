# 39 — Controller rules (draft, Dec 6, 2026)

**Status, checked Dec 10, 2026 (doc 79):** Built, no longer a draft: these rules are what the game does, and `Launcher/Test-ControllerRules.ps1` tests them. This is the current doc for which controller is which player.

One model for which controller is which player, everywhere: title screen, join screen, menus,
races, reconnect windows, F10 and the player lights.

## The rules (what a player sees)

1. **Your number is your seat.** Every connected controller has a number 1-8, and its lights show
   it (Switch-style pads: the Switch's own 1-8 light patterns; Xbox pads over Bluetooth have no
   lights to show). A controller whose lights show N *is* player N, in every menu and race.
2. **Turning a controller on** gives it the lowest free number. Turning one off frees nothing
   else: nobody else's number ever changes because a controller came or went.
3. **Title screen:** whichever controller presses A (or Start) first becomes **player 1**. If
   another controller had number 1, the two swap numbers.
4. **Join screen:** each next controller that presses A becomes the next player, 2, 3, ... 8.
   If another controller (one that hasn't joined) had that number, the two swap.
5. **A joined player keeps their number** until the game goes back to the title screen. Back on
   the title screen, rule 3 starts over (numbers stay as they are until someone presses).
6. **Turning a joined player's controller off and on again** gives it its number back (the game
   shows its "reconnect controller N" window meanwhile). While that window is up, a controller
   that isn't playing can press A to take that player's place instead (players 1-8 alike). If the
   original controller comes back after that, it is a spare with the lowest free number.
   A controller that comes on while players wait for their own controllers is a spare: it never takes
   a waiting player's number by itself (only its A press does), and if no other number is free it has
   none until it presses A or the game is back on the title screen. "Its own controller" means a sure
   match: the same serial number or the same device path; two pads of one model (Xbox pads on the
   wireless adapter have no serial) are not the same pad just because the model matches (user, Dec 6).
7. **F10 → Controllers** can put any controller on any player; the controller that was there swaps
   to the first one's old number. It lasts until the next title screen like any other number.
8. **Nothing is remembered between sessions.** Numbers start in the order controllers are found,
   and the title screen / join screen decide the rest. (Rumble strength is still saved.)

## The model (one owner)

- aurora's port of a controller (`GameController::m_playerIndex`, 0-7) **is** its player number
  minus one. Players 1-4 = the game's ports 1-4, players 5-8 = aurora slots 5-8 (`PAD_CHANMAX + i`).
- Everything else follows from it and is never set on its own:
  - **lights**: SDL's player index = the port (`flush_player_indexes`), Switch pattern by index;
  - **game's players 1-4**: the mod moves the pressing controller onto port N *before* the game sees
    the press, so the game's SectionPad slot N-1 always takes channel N-1;
  - **players 5-8**: their pad is whatever sits on slot 5-8 (`ExtraPadIndex`), no separate list.
- One primitive moves controllers: **swap(controller, number)** — the controller goes to the
  number, whoever was there goes to the controller's old number (or nowhere if it had none). No
  code path ever "clears" a port to make room.
- In-session reconnect memory only: when a controller disappears, its number remembers who it
  was (identity: GUID + serial + path); a returning controller with that identity takes it back if
  it is still free (if a spare took it, the returning controller gets the lowest free number).
  Cleared on the title screen.

## Inventory: every place that sets a port / player / light

| Where | What it does now | Under the rules |
|---|---|---|
| aurora `gamepad.cpp` `apply_port_preferences` | places new pads: saved ports decide order, then lowest free; 3 s startup batch | **change**: lowest free number, own number first if it is coming back (session memory); startup batch deleted |
| aurora `gamepad.cpp` saved ports (`controller_ports.dat` port records, `persist_controller_for_player`, identity scoring) | remembers each port's controller across runs, rewritten by every move | **delete** the port part (file keeps rumble strength only) — it is what disagreed with the title screen |
| aurora `gamepad.cpp` `ensure_player_index` / SDL's own index | already removed in the working tree | stays deleted |
| aurora `remove_controller` | nobody moves | **keep**, plus remember the leaving pad's identity on its number |
| aurora `set_player_index` / `flush_player_indexes` | aurora's port → SDL index (lights) | **keep** — the only path to the lights |
| aurora `pad.cpp` `PADSetPortForIndex` | moves a pad, takes the occupant off (-1), saves | **change** to swap, no saving |
| aurora `pad.cpp` `PADClearPort` | empties a port, saves "none" | **keep** for F10 "None" only, no saving |
| runtime `PAD_HLE_TradePorts` | swap of ports 1-4 (+ test pads) | **becomes the one swap**, all 8 numbers |
| runtime `EightViewMenuTitlePress` | moves only controllers *off* ports 1-4 onto an empty port | **change**: any press not on port 1 swaps onto port 1 in the pad read (the user's case) |
| runtime `EightViewJoinRoute` (join screen, pad read) | presser on port p swaps to port N | **keep**, extended to presses from slots 5-8 |
| runtime `PressOrderJoin` (off-port pad joins 1-4) | `PADSetPortForIndex` onto a port, occupant loses its port | **change** to swap onto port N |
| runtime `PressOrderJoin` (players 5-8) | `PADClearPort` old port + `SetExtraPadChoice` | **change** to swap onto slot 4+N (old port gets the slot's previous pad) |
| runtime `PAD_HLE_SetExtraPadChoice` | `PADSetPortForIndex` to slot 5-8, saved | swap, not saved |
| runtime `MenuLockTakeSpareController` (5-8 reconnect window) | spare pad's A takes player 5-8 | **keep** (rule 6); add the same for 1-4 if the game's own window doesn't already take it |
| runtime F10 (`settings_overlay.cpp` player rows) | `PADSetPortForIndex` / `PADClearPort`, saved | swap / clear, not saved (rule 7) |
| runtime `eight_view_pads.cpp` BorrowSlot / ReturnSlot | lends SectionPad slot 4 to pad 5-8 for reconnect / pause windows | **keep** (borrows the game's window, doesn't assign a number) |
| runtime `pads.part.h` UpdateExtraPadDriver | race reconnect for 5-8, reads slot 5-8 | **keep** (follows the number) |
| runtime `boot_race.cpp` AttachFirstGcnController | test race boot attaches port 1 | **keep** (port 1 = player 1 already) |
| runtime solo testing, `SwapPad1WithPad5`, `PAD_HLE_MaskAButton` | test stand-ins; A replay after a move | **keep** (tests / replay only, assign nothing) |
| runtime `MKW_TEST_PADS` port table (`g_testPortPad`) | ports 1-4 only | all 8, so the headless tests run the same swaps |

## Decisions (user, Dec 6, 2026)

- **Rule 8: remembered ports are dropped entirely.** The title and join screens decide every
  session; saved ports could only disagree with them. Before the title screen, lights show the
  order controllers were found, which is accepted. Rumble strength stays saved (a preference, not
  a seat).
- **Rule 6: a spare controller may take a missing player's place**, for players 1-8 alike (today
  only 5-8 can). Limits:
  - only a controller that isn't playing, and only while that player's reconnect window is up;
  - if the original controller comes back after a spare took the place, it becomes a spare itself
    (lowest free number, rule 2) and moves nobody.

## Player lights: cost (measured Dec 6, 2026)

SDL's way of setting a Switch pad's lights (`SDL_SetGamepadPlayerIndex`) holds SDL's one joystick
lock while the Switch driver waits for the pad's answer (100 ms a try, retried), so every pad's input
stops meanwhile. User's Live run, Switch Pro controllers over Bluetooth: **60-280 ms per write**. A
separate thread calling SDL wouldn't help (the input reads need the same lock).

So Switch pads' lights are written by aurora's own **lights thread** (`pad_cache.cpp`, below normal
priority), on its own HID handle, without waiting for the pad's answer and without SDL's lock:
output report 0x01, subcommand 0x30 "set player lights", SDL's own 8 patterns. SDL is told to keep out
(aurora never sets SDL's index for a Switch pad, other than to -1; SDL's player-LED hint stays on so a
pad the thread can't open still lights once at open).
Other pads with lights (DualSense) still go through SDL; Xbox pads have none.

Switch pads are kept out of SDL's own player-index table (index -1, one SDL write when the pad comes
in): SDL rewrites a pad's lights whenever it moves its index for another pad (a new Xbox pad takes its
XInput slot), and that left a Pro Controller's lights wrong after two Xbox pads came in (user, Dec 6).

Lights are written when a pad's number changes, once for a newly connected pad, and 1.5 s after the
game switches Steam Input layouts (focus changes): never on a timer. The log has `player-light writes (lights thread, input not
held) since the last report: N, avg, max` at most once a minute. The packet carries neutral rumble, so a
pad that is rumbling right then stops for one packet (SDL sends its rumble again).

## Walk-through: every place a controller matters

"Follows" = reads the player's controller through its port/slot, so number, lights and controls agree
by construction.

| Place | Players 1-4 | Players 5-8 | Checked |
|---|---|---|---|
| Title screen | first press swapped to port 1 in the pad read | — | TITLE2 (headless) |
| Join screen | next press swapped to port N | swapped to slot 5+i (`SetExtraPadChoice`) | JOIN8 (headless) |
| Character / kart / drift / team / course pages | game's SectionPad slot N-1 = port N: follows | slot 5+i statuses (`PAD_HLE_ExtraStatus`): follows | real pads |
| Race, battle, Coin Runners | race channel from SectionPad: follows | race table pad slot i = slot 5+i: follows | real pads |
| Pause | game's own: follows | lent SectionPad slot 4 (`BorrowSlot`), reads slot 5+i: follows | real pads |
| Results / awards | game's own | (no input) | real pads |
| Reconnect, menus and races | game's window; a spare's A takes the place (pad read) | menu-lock window; a spare's A takes the place (pad read + `MenuLockTakeSpareController`) | TAKEOVER (headless) |
| (a 9th controller, no number) | its A takes a missing player's place (`SpareWithoutNumberTakesOver`) | same | real pads |
| F10 controller list | swap (`PADSetPortForIndex`) | swap | real pads |
| Solo testing ("drive as N") | **exception**: the one real pad stays player 1's (port 1, lights 1) while it drives player N; the stand-ins have no controller | same | — |

### Checklist with real pads (Live)

1. Title: press A with any pad but the one showing 1 → it shows 1, and is player 1 in the menus.
2. Join 4-8 players in a scrambled order → each pad shows its player number; the box and cursor it
   moves on every select page are its own; in the race it drives its own kart.
3. Pause in a race with player 2 and with player 6 → the pause menu answers that pad.
4. Turn player 3's pad off in a race → reconnect window for 3; turn it on → it is player 3 again
   (lights 3). Again, but press A on a spare pad instead → the spare is player 3.
5. F10 → Controllers: swap players 1 and 2 → their lights swap; each drives the other kart now.
6. Back to the title, then a new game → numbers start over from the title press.
7. Throughout: no input hiccup when a pad joins or when you alt-tab back in (light writes), and the
   lights stay on (they are no longer re-sent on a timer).

## Steam Input takes the lights while the game has focus (user playtest, Dec 6, 2026)

With `[controller] steam_input_override` on (the default), the game tells Steam to use app 480's
(Spacewar's) controller layout while its window has focus (`steam://forceinputappid/480`). With Steam
Input on for Switch pads in that app's settings, Steam then holds the Switch pads and sets their player
lights itself, over the game's: the user's lights were right only while the game was unfocused or
closed, though Switch Pro Steam Input is off in their global settings. With `steam_input_override =
false` the lights stay right (user confirmed). Input itself was unaffected either way.

**Decision (user, Dec 6, 2026): `steam_input_override` is off by default** in the 8-player build
(`runtime_config.h`: the fallback and the default Config.toml). Setting it to `true` in Config.toml
brings the Steam layout switch back.
