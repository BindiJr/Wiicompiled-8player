# 10. Race audio for 8 players: inventory and design (Nov 30, 2026)

Part of the [8-player research notes](README.md). The race audio was written for at most 4 screens.
The 8-view mode reached screens 5–8 one bug report at a time (listeners, pan, star music, kart
volume, voices). This note lists every place the race audio keeps per-screen or per-player state,
what the 8-view code covers today, and a single design to replace the piecemeal fixes.

Addresses are USA unless marked PAL. "Verified" means read in the translated code; "inferred" means
the role is a reading of the code, not yet confirmed in play.

## How the race audio is put together

`Audio::RaceMgr` (instance at `0x809BDBB8`, PAL `0x809C27F8`) is the hub. Its constructor
(`0x80708BE4`):

- reads the screen count into **`+76`** (racedata `+37`; 3 when 4 players race on 3 screens). About
  a dozen functions use `+76` as their loop bound or index limit.
- resets **4** `nw4r::snd::Sound3DListener`s in the sound manager (`+1764`, 88 bytes each).
- creates the per-race sub-managers below.

Each racer has two sound actors, both linked while the race is built:

- `Audio::KartActor` (`Kart::Player +56`): engine, drift, boost, ramp, collision, lap sounds.
- `Audio::CharacterActor` (one per racer, registered at `[0x809BFF90] + 16364 + racer × 4`): the
  driver's voice.

## Inventory

### Per-screen arrays sized for 4 (writes past the end with screen 4–7)

| Structure | Created by | Size | Per-screen layout | Indexed by screen in | Screens 4–7 today |
|---|---|---|---|---|---|
| Sound3DListener array | sound manager `+1764` | 4 × 88 | one listener per screen | `RaceMgr::UpdatePlayerMatrix`, `Engine3D::UpdateAmbientParam` (walks the linked list) | **Covered**: 4 shadow listeners, second `UpdatePlayerMatrix` pass, `Engine3D` run per group of 4 and folded |
| RaceMgr screen data | RaceMgr `+0x84..+0x177` | in RaceMgr | listener matrices and positions per screen | `UpdatePlayerMatrix`, pan | **Covered**: saved and restored around the second pass |
| RaceMgr local kart list | RaceMgr `+24..+36`, count `+40`, total `+41` | 4 pointers | the local players' `KartActor`s, filled by `SetKartSound` (`0x8070BCB0`) | `Calc`, `IsAPlayerInStar/Mega/SquishedOrSmall`, `UpdateLocalPlayerParams` | **Partly**: the three `IsAPlayer…` checks also look at racers 5–8; the list itself has no room for them |
| `SoundTriggerMgr` | `0x80710548` | **24 B** | current trigger area per screen, `+18..+21` (init −1) | `ApplyTrigger`, `KartActor::StartSoundLimited` (plays only if `[+18+screen] == 4`), `ApplyKCLSoundTrigger` | **Not covered.** Screen 4–5 hit padding; 6–7 read and write past the 24-byte object |
| `EchoMgr` | `0x807170B4` | 256 B | 16 + 4 × 60, one echo block per screen | `EchoMgr::SetVolume(mgr, screen, vol)` (`0x8071740C`), from `KartActor::UpdateLapSounds` | **Not covered.** Screen 4 writes past the object |
| `RaceAmbienceMgr` | `0x806F6950` | 400 B | 3 ambiences × 116 B, each with 4 per-screen faders of 28 B | `SetAllAmbiencesVolume(mgr, screen, …)` (`0x806F8038`), `UpdateVeniceAndRingMissionAmbiences` (by `hudPlayerIds`) | **Not covered.** Screen 4 writes into the next ambience |
| `ItemWarningMgr` | `0x80714148` | 68 B (4 warnings) | one warning per screen | `PlayTargetedWarning`, `PlayUntargetedWarning`, `Init` (by `hudPlayerIds`) | **Covered**: grown to 8 warnings at creation |
| `ItemAlterationMgr` | `0x80707F64` | 44 B | item music state (star, mega) | driven by the `IsAPlayer…` checks | Covered through those checks |
| `StreamsMgr` | — | — | loops of 4 × 28 B and per-stream tables (`ChangeStream`, `0x806F5BC4`) | music streams | **Unknown** (inferred: music tracks, likely not per screen) |
| `EngineMgr` | — | — | engine sample tables indexed by vehicle (`× 12`), checks `< 4` | `Update`, `CalcAccelerating` (reads `+76`) | **Unknown** (inferred: per-vehicle, not per-screen) |

### Loops over local players or screens

| Function | Bound | What it does | Screens 4–7 today |
|---|---|---|---|
| `RaceMgr::UpdateLocalPlayerParams` (`0x80709A70`) | `hudPlayerIds[0..3]`, `+76` | per-player audio parameters | Not covered |
| `RaceMgr::SortAndToggleActors` (`0x8070B0B4`) | `+76` (10 reads) | picks which actors may sound (voice budget) | Not covered (inferred: racers 5–8 count as non-local here) |
| `RaceMgr::SetRaceState` (`0x8070A020`) | compares with 4 | race-state music and fanfares | Unknown |
| `RaceRSARPlayer::PlaySound` (`0x8070EB64`) | RaceMgr `+64` < 4, `hudPlayerIds` | race sounds for a player | Unknown |
| `RSARPlayer::PlaySound` (`0x8070CED8`) | `hudPlayerIds`, `+76` | non-3D sounds on a player's screen (ids 116, 218, 227–230) | **Covered**: pan set by the screen's column |
| `SoundTriggerMgr::IsPlayerAheadOfOtherLocal` (`0x807110B8`) | `hudPlayerIds` | trigger zones shared between local players | Not covered |
| `Audio::Manager::Calc` (`0x8070FB98`) | `+76` | per-frame audio update | Unknown |

### Decided once, when the race is built

Racers 5–8 are built as CPUs and turned into local players after the race starts. Anything the
audio decided while linking keeps the CPU answer:

| Actor field | Set by | Meaning | Screens 4–7 today |
|---|---|---|---|
| `CharacterActor +1786` | `CharacterActor::Link` (`0x8085F66C`), from kart status `+0x14` bit 0x2 | voice plays as a player's | **Covered** (voice fix: set to 1 when racers 5–8 become local) |
| `CharacterActor +1773` | same, from racedata `+45` (screen) | screen for the voice's pan | **Covered** (same fix); only used for pan, safe for 4–7 |
| `KartActor +224` | `KartActor::Link` (`0x80700B90`) | kart sounds play as a player's | **Partly**: `SetNonLocalVolumeAndPriority` runs as local per call. The flag itself stays 0, so `StartSoundLimited`, `HoldSoundLimited`, `PlayEngineSound`, `SetRoadState`, `UpdateLapSounds`, `ApplyKCLSoundTrigger`, `PlayCannonSound` and `PlayObjectCollisionSounds` still take the CPU path |
| `KartActor +179` | same, from racedata `+45` | screen, passed on to `SoundTriggerMgr`, `EchoMgr`, `RaceAmbienceMgr` | Left at −1 on purpose: a 4–7 value would write past the tables above |
| `KartActor +96` bits 0x300 | same, for local players | sound mode for a player's kart | Not set |
| RaceMgr local kart list | `KartActor::Link` → `SetKartSound` | see above | No room |

This is why the user still hears player 5 miss drift and mini-turbo sounds and parts of the trick
reaction (Nov 30 playtest): those go through the `KartActor` paths gated on `+224`.

## What the current approach costs

The fixes so far are of two kinds, each written for one structure:

1. **Second pass with a shadow copy** (listeners): run the game's 4-screen code again with pointers
   moved to a copy for screens 4–7. Sound, but built only around listeners.
2. **Patch after the fact** (voice, kart volume): find a field set while racers 5–8 were CPUs and
   correct it, or pretend for the length of one call. Each new symptom needs a new search.

Turning racers 5–8's `KartActor` into a real local player's, the obvious next fix, would break
three structures in the first table (`SoundTriggerMgr`, `EchoMgr`, `RaceAmbienceMgr`). So the
piecemeal route has reached the point where each fix needs other structures extended first.

## Proposed design: two banks of four screens

Treat race audio as two banks: bank 0 is screens 0–3 (the game's own state), bank 1 is screens
4–7. Every per-screen structure in the first table gets a second copy for bank 1, made once when
the race audio is created. One mechanism swaps bank 1 in around the code that works per screen and
swaps it back after.

1. **One table of per-screen state.** Each row: where the bank-0 copy lives (object + offset +
   length, or the object pointer itself), how to make the bank-1 copy (allocate, copy, or construct
   with the game's own constructor). The rows are the first table above: listeners, RaceMgr screen
   data, local kart list (+ count), `SoundTriggerMgr`, `EchoMgr` blocks, `RaceAmbienceMgr` faders,
   item warnings.
2. **One swap.** `EnterBank(1)` swaps every row's bank-1 copy in (or repoints the manager pointer
   at the bank-1 object); `LeaveBank()` restores. The existing listener pass becomes one user of
   it.
3. **Screen index = slot within the bank.** A racer on screen 6 is "bank 1, slot 2". Actors keep
   the slot (0–3) in their screen fields, so every 4-entry table they index stays in range, and the
   bank decides which copy they hit.
4. **Run per-screen work once per bank.** Where the game runs per-screen work (the listener update,
   `UpdateLocalPlayerParams`, the trigger and lap updates for a kart actor), run it for bank 0 as
   the game does, then inside `EnterBank(1)` for bank 1. Work that only reads per-screen state
   (`Engine3D` mixing) folds the two results, as now.
5. **Racers 5–8 as local players from the start.** With bank 1 in place, racers 5–8's actors can
   link as local players (`+224 = 1`, screen = slot, `+96` bits, into bank 1's kart list) instead
   of being patched afterwards, and the voice fix becomes unnecessary.
6. **A voice budget for 8 players.** `SortAndToggleActors` limits how many actors may sound. With 8
   local players it needs per-category limits sized for 8 (each player's own engine and voice
   first, other karts after), or the AX voice pool runs out (to measure: active voices in an
   8-player race).

### Costs and risks

- The swap points must cover every caller that indexes by screen. The tables above are the list to
  check, plus anything found by testing with a guard (see below).
- Bank-1 copies of `SoundTriggerMgr` and `EchoMgr` need the game's own constructors run on them,
  or their sub-objects (faders, echo effects) are uninitialised.
- Hooks must avoid functions reached through generated indirect dispatch (most `Audio::` methods
  are): hook direct callers or creation functions instead, and boot-test every build.

### Guard while building it

Before turning racers 5–8 into real local players, add a debug check (test switch) that fills the
4 bytes past `SoundTriggerMgr`, the end of `EchoMgr` and each ambience with a pattern and reports
when the pattern changes. That catches any per-screen write that misses a swap.

## Progress (Nov 30, 2026)

Code: [`eight_view_audio.cpp`](../../runtime/src/hle/eight_view_audio.cpp).

- **Stage 1 (done):** `SoundTriggerMgr` grown to 8 screens (28 bytes, new bytes −1); `EchoMgr` grown to
  8 blocks (blocks 4–7 copied from block 0; its update still walks 4); ambience volume changes for
  screens 4–7 dropped (`SetAllAmbiencesVolume`, `SetAmbienceVolume`); each of the three objects
  allocated 8 bytes longer with a pattern checked every frame in `RaceMgr::Calc`.
  `MKW_EIGHT_VIEW_AUDIO_GROW=0` turns it off.
- **Stage 2 (done):** when racers 5–8 become local, their `KartActor` gets screen 4–7 (`+179`),
  `+224 = 1` and `+96 |= 0x300`, as `Link` sets for a local player, only if stage 1 grew both
  managers. Checked headless (Coconut Mall, 150 s, CPUs driving racers 5–8 as local players): all
  four set up, no runtime error, no guard report, one screen-6 ambience change dropped.
  `MKW_EIGHT_VIEW_AUDIO_KART=0` turns it off. Not yet checked by ear.
- **Stage 3, ambience (done):** a second `RaceAmbienceMgr` ("shadow"), copied from the real one when
  it's built, whose faders 0–3 stand for screens 4–7. `PlayAmbience`, `SetAmbienceVolume` and
  `SetAllAmbiencesVolume` for screen 4–7 run the game's own code on the shadow with the screen
  lowered by 4 (the shadow's sound pointers copied from the real manager first; `PlayAmbience` runs
  on the real manager so the sound starts there, and the fader value it wrote is moved to the shadow).
  In an 8-screen race `Ambience::Update` runs natively over all 8 faders: each fader's own `Calc`,
  clamp to 0..1, volume = average of 8 (0 stops the sound), pan = column-weighted (−1, −0.4, +0.4, +1).
  `MKW_EIGHT_VIEW_AUDIO_AMBIENCE=0` goes back to dropping screens 4–7.
- **Stage 3, leading local player (done):** `UpdateLocalPlayerParams` also weighs screens 4–7's
  owners for the leader the race music follows (RaceMgr `+60..+63`).
  Both checked headless (Moo Moo Meadows, 180 s): no runtime error, no guard report. Not yet heard.
- **Stage 3, still to do:** the sound budget (`SortAndToggleActors`, which reads the screen count
  ten times); the 4-slot local kart list (`RaceMgr +24`), whose remaining reader besides the
  star/mega/squished checks is `Calc`'s per-player work.

Hooks on `Audio::` methods need a full LocalBuild the first time (they're in the generated
indirect-dispatch table); a ninja-only build of a new one stops at boot.

## Open questions

- `StreamsMgr`, `EngineMgr`, `SetRaceState`, `RaceRSARPlayer::PlaySound` and `Manager::Calc`: per
  screen, per vehicle or global? (Read each, then mark the table.)
- Which `KartActor` sounds, exactly, are skipped with `+224 = 0`? (Log `StartSoundLimited` results
  per racer in a CPU race with racers 5–8 local.)
- How many AX voices an 8-player race uses at peak, with all actors local.
