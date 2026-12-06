# 46. Inventory: game code that reads the local player count (Dec 6, 2026)

Part of the [8-player research notes](README.md). Audit finding A2 and backlog item P2-4 in
[note 44](44-technical-audit.md).

## Why

In an 8-player race the mod marks racers 5-8 as **local** (scenario player type), while the race
scenario's local player count (Racedata +0x26) stays 4. Game code that sizes a buffer by that count
and then fills it per local kart writes past the buffer. Three cases were found in playtests and fixed:
- the AI tables (`reconnect.part.h`)
- Ghost Valley's Boos (USA 0x80770128, `detail_culling.part.h`)
- audio's LocalsRacing (`items.part.h`)

This note lists **every** function that reads the count, so the next case doesn't have to be found by
a crash.

## How it was found

The translator keeps every translated function as plain C++ in
`BuildWorkspace/generated/base_translation_sources.bin` (29,456 functions, named by USA address).
[`Launcher/Scan-LocalCount.py`](../../Launcher/Scan-LocalCount.py) reads that bundle:
- It follows the Racedata pointer loaded from `Racedata::sInstance` (USA 0x809B8F68) through each
  function's registers.
- It lists each read of +38, or of +6 off the race scenario.
- Small getters are inlined into their callers, so those callers show the read themselves.

Result: **35 reads in 32 functions**. Each was then read by hand: who calls it, what the count is used
for, and whether the same code or its consumers loop over karts by the local flag.

Rerun the scanner whenever the translator or the game data changes, and compare its output with this
list:

    python -I Launcher/Scan-LocalCount.py "%LOCALAPPDATA%\Programs\WiiCompiled\BuildWorkspace\generated\base_translation_sources.bin" projects/mkwii-ntsc-u/MAP.txt

## Result

**No new overflow.** None of the remaining functions sizes a buffer by the count and then fills it by
the local flag:
- The one count-sized allocation, `Pages::RaceHUD::InitCtrlRaceBase` (`new[](2 × max(1,count) × 408 + 16)`),
  already runs with the count raised to the HUD's slot count (`tv_tower_rows.part.h`,
  `WithHudLocalsRaised`). Checked in the code.
- Its per-frame consumers are hooked the same way.
- The AI loops read a 12-slot table that the mod keeps racers 5-8 out of.

Already handled by the mod (not re-triaged):
- 80770128 (Boos)
- 80731E20 (results)
- 8083525C, 80835A28, 80836FC0 (race HUD)

Checked by the lead reviewer:
- 805702D8 `Kart::BRRESHandle::__ct`: only `count == 3`.
- 80836230: the allocation, and the hook around it.

The other rows below came from a reviewer reading the translated code. Line numbers are in the
extracted `func_<address>.cpp` files.

| Address | Name | When | Use of count | Kart-local iteration? | Verdict | Evidence |
|---|---|---|---|---|---|---|
| 8072752C | (AI, called from AI::CPUDrivingRace::Update 807273DC) | every race frame, per CPU | (b) loop bound `i < count` over AI::Manager +0x54 real-player table (GetRealPlayerKartAIController, read only); "store" in the TSV is only a stack spill | No; table is 12 slots, filled by IsRealLocal (5-8 excluded by mod) | SAFE (memory) / BEHAVIOUR: proximity check that sets/clears bit 0x01000000 at ctrl+4 → +12 only considers players 1-4 | L195-199 count, L222-285 loop, L230 +84 read, L304-314 flag write |
| 80722738 | (AI, called from 807228C0) | race frame (AI target pick) | (b) loop bound over +0x54 table, null-checked; count<=0 falls to 12-slot loop | No | SAFE / BEHAVIOUR: CPUs only pick P1-4 here | L77-88, L100-223, L254-355 (12 bound) |
| 8072A600 | (AI, from 8072A708, near AI::PlayerKart actions) | race frame | (b) explicitly clamped to 0..4, random start index, loop over +0x54 table (read) | No | SAFE / BEHAVIOUR: random real player is among P1-4 | L74-108 clamp, L134 GetRandomValue, L146-267 loop |
| 8072BF08 | AI::Manager::GetLocalPlayerCount | getter | returns byte; only ever inlined (80722738, 8072752C, 8072A600, 80731B44, 80731E20) | — | SAFE (covered by its callers) | func_8072BF08.cpp L14 |
| 80731B44 | AI race sub-object init (from 8073169C; the AI::Manager::Init path) | race setup | (e)-ish: `cpuCount = AIManager+20 - count`, clamped 0..12, indexes a 13x12-byte stack table of per-type CPU-driver counts, then creates that many from pools | Count sizing already matched by mod (5-8 filed as CPU, so CPU table holds total-4) | SAFE (clamped; this is the path the mod's AI-table fix targets) | L71-110 clamp, L112-145 table index, L163-1018 creation loops |
| 8059D430 | RaceCameraMgr::__ct | race setup | (d) `count == 3` (only when screens == 4 and a global == 4) sets +38 "empty 4th screen" flag → 6 cameras | No (cameras come from screen count / hudPlayerIds; mod hooks ctor [805A8468]) | BEHAVIOUR ONLY | L168-226, L283-299 |
| 80708BE4 | Audio::RaceMgr::__ct | race setup | (d) `count == 3` with screens == 4 → listener count 3; listener count bounds loops over 4 fixed listeners | No; listener count comes from screen count, which the mod caps (hooked [80710688], WithScreenCountCapped + extra listeners) | BEHAVIOUR ONLY | L286-314, L327-346, L461-578 |
| 806CEF14 | (Objects::TruckChimSmk helper; never called: no reference in StaticR.rel, doc 20) | never | (b) loop `i < count` over KartObjectManager karts[i] (kart index, not local flag), XZ distance check, read only | Assumes locals are kart indices 0..count-1 | BEHAVIOUR ONLY: racers 5-8 (karts 4-7) never trigger the "near" result | L70-78, L81-211 |
| 807EACCC | CtrlRaceResult::FillName | results / leaderboard pages | (d) `count >= 2` bool (multi vs single naming) | No | BEHAVIOUR ONLY | L71-94 |
| 80813FD8 | (object next to Kinoko_nm, animation update) | race frame | (d) `count == 1` (and mode != 5) picks direct anim call vs rate-clamped path | No | BEHAVIOUR ONLY | L59-81 |
| 80884740 | (per-screen 2D coin stack update; its ctor is USA 0x808843D4) | race frame | (d) skip if screen idx == 3 && count == 3 | Indexes by screen (+176) via camera table, not by count | BEHAVIOUR ONLY | L315-335 |
| 80859F10 | Pages::GPVSLeaderboardUpdate::Func_0x6c | results page | (d) `count == 2` adjusts license win/loss stats using hudPlayerIds[0..1] | No | BEHAVIOUR ONLY | L264-388 |
| 80833C54 | Pages::TTSplits::__ct | TT results page build | (e) `count >= 2` bool → PageManipulatorManager::Init (vtable +16) "multiplayer" flag, player mask 1 | No | BEHAVIOUR ONLY | L141-166 |
| 8083A3B4 | Pages::Leaderboard::__ct | results page build | (e) same as TTSplits: `count >= 2` bool → PageManipulatorManager::Init | No | BEHAVIOUR ONLY | L92-117 |
| 80834BD4 | Pages::RaceHUD::InitActions | HUD page init | (e) mask `(1<<count)-1` + `count >= 2` bool → PageManipulatorManager::Init (vtable +16) | No | BEHAVIOUR ONLY: only pads of players 1-4 drive the HUD page (pause from 5-8 handled separately by the RaceMenu hook) | L57-226 |
| 8083523C | Pages::RaceHUD::GetLocalPlayerCount | vf getter | returns max(1, count); no direct callers in translated code (vtable only) | — | BEHAVIOUR ONLY (returns 4); UNCLEAR who reads it — settle by locating its RaceHUD vtable slot | L18-34 |
| 80836078 | Pages::RaceHUD::GetCtrlRaceBaseCount | HUD page init | (a)-feeder: per-player control count = max(1,count) × enabled groups | Hooked [80857B08], count raised to HudSlots | SAFE (handled) | L45-118 |
| 80836230 | Pages::RaceHUD::InitCtrlRaceBase | HUD page init | (a) `new[](2*max(1,count)*408 + 16)` CtrlRaceBase array at page+88, build loop `< max(1,count)` | Hooked [80857CC0], count raised to HudSlots for the whole call | SAFE (handled; consumers Before/AfterControlUpdate also hooked) | L113-190 alloc, L1703-1712 loop bound |
| 80837054 | Pages::RaceHUD::UpdateRaceBalloons | race frame | (b) loop `< max(1,count)` over RaceBalloons (196 B) at page+468 | Hooked [80858AE4], raised; array built for 8 slots in InitCtrlRaceBase | SAFE (handled) | L57-119 |
| 80837F9C | Pages::RaceMenu::OnActivate | pause menu open | (e) mask `(1<<count)-1` + multi bool → manipulator +284 (vtable +28) | Hooked [80859A2C], raised to 5 for a pad-5-8 pause | BEHAVIOUR ONLY (mask math is safe for any count ≤ 31) | L156-327 |
| 80838514 | Pages::RaceMenu::OnDispose | pause menu close | (b) loop `< max(1,count)` over InputManager controller holders (stride 236, base [0x809B8F4C]) writing +8 | Not local-flag driven; correct while count ≤ 4 | SAFE as long as count is 4 here (note below) | L30-92 |
| 8083B4D8 (+8083B514, 8083B5B8 = its switch arms) | RacePauseMgr pause-page-id getter (called from Raceinfo::Update) | every race frame / on pause | (d) switch on count 1..4 → page ids 32-43; other values → -1 | No | BEHAVIOUR ONLY (count 5-8 would give -1 = no pause page) | L83-379 |
| 80602394 | Pages::BattlePause::GetButtonsBRCTRName | pause page | (d) `count == 1` picks 1P vs multi BRCTR | No | BEHAVIOUR ONLY | L18-36 |
| 80602458 | Pages::VSPause::GetButtonsBRCTRName | pause page | (d) `count == 1` | No | BEHAVIOUR ONLY | L18-35 |

## Behaviour that follows from the count staying 4 (not memory bugs)

- **CPU behaviour.** CPUs measure "near a player", pick targets and rubber-band only against players
  1-4 (8072752C, 80722738, 8072A600). Players 5-8 are invisible to that logic. This is worth knowing for
  balance in 8-player races.
- **Pause page.** The pause page id comes from a switch on counts 1-4 (8083B4D8). A count of 5-8 there
  gives -1, meaning no pause page. The mod raises the count to 5 only inside `RaceMenu::OnActivate`, so
  this is fine today.
- **RaceMenu::OnDispose (80838514).** It loops `< max(1,count)` over the 4 controller holders. If the count
  is ever raised around this call, it writes holder index 4 past the end. **Keep the count raises narrow.**

## Still open

- **8083523C `Pages::RaceHUD::GetLocalPlayerCount`.** It returns 4 in an 8-player race and is called only
  through the RaceHUD vtable, so its readers were not found. To settle it:
  - find the vtable slot (dump RaceHUD's vtable) and grep the sources for that slot, or
  - add a logging hook on PAL 0x80856CCC that prints the caller (lr) in an 8-player race.
- **Not covered by the scan:**
  - functions handed the scenario as an argument, with no `sInstance` load
  - fixed 4-entry arrays indexed by local player number that never read the count (the remaining half
    of old audit item A6)
- **The guest heap check** (`MKW_GUEST_HEAP_CHECK`, `heap_check.part.h`) catches an overrun of this kind
  in headless runs if one is still out there.
