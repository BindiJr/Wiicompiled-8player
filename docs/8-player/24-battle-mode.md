# 24. Battle mode (Balloon Battle, Coin Runners) with 5–8 players: design note (Dec 1, 2026)

Part of the [8-player research notes](README.md). Started as a read-and-design note; the status section says what is built. It lists what the
8-player split screen needs before it can run offline Battle, not only VS.

Addresses are **USA** (the generated code, `func_<USA>`) with the **PAL** address in brackets where a hook would
go (converted with `guest_versions.inc`). **[V]** = read in the translated code; **[I]** = inferred (names,
neighbours, data); treat [I] as a lead. The scanner results of [20](20-local-parity.md) (every direct reader of
the screen count, local count, `hudPlayerIds`, a racer's screen and type) were the starting point: its
"battle only, n/a" rows are the list below, read properly this time.

## Status (Dec 2, 2026): first steps built, headless-tested

Switch: **`MKW_EIGHT_VIEW_BATTLE=1`** (off by default). Built into `%LOCALAPPDATA%\Programs\WiiCompiled\BattleTest\` and deployed to `Experiment` (Dec 2, 08:05 build;
the previous exe is kept as `Experiment\WiiCompiled.exe.before-battle`).

| Done | Where | Checked |
|---|---|---|
| `Activate()` (and the archive / flyover predictions) accept `gameMode` 3 with the switch | `ModeSupported()` | 8 screens in Balloon Battle and Coin Runners |
| Test boot `--race-battle=balloon\|coin` (Block Plaza, or `--race=0x20..0x29`): gameMode 3, 50cc, battleType, teams on, racers alternate red/blue | `boot_race.cpp` | — |
| `BattleMultiHUD::GetCtrlRaceNameBalloonCount` → 16 | PAL `0x80633878` | 16 name balloons built |
| `BattleAddPoint_%d_%d` owned by its slot (was drawn as a shared control) | `IsPerPlayerFormat()` | owners 0–7 in the HUD log |
| Balloon / coin count at the cell's bottom outer corner, the pop-up 142 units in and 45 up (`kPointFromSide` 88, `kPointFromBottom` 60) | `PlaceOuterEdge` | same side as the item window in every cell (positions set from the 4-player layout, not by eye) |
| Coin manager built for 4 screens; the two count tables answered for 4 | PAL `0x8087B4D0`, `0x8087A3AC`, `0x80888804` | "coin manager: per-screen 2D coin stacks for 4 screens (race has 8)" |
| Results rows keep team colours | `TeamsOn()` | built (in `Experiment` since the 07:46 build), not playtested |

Test runs (headless, `MKW_BOOT_SECTION=2B --race-players=4 --race-cpu`, `MKW_EIGHT_VIEW_PADS=1
MKW_EIGHT_VIEW_PADS_CPU=1`, 80–100 s each): Balloon Battle and Coin Runners both reach the battle with 8 screens, 67 HUD
controls, Lakitus for screens 5–8, **0 unmapped guest reads**. Section `0x2B` is the 4-player offline battle for
**both** modes; `0x2D` builds a different HUD (`score.brctr`, no point controls), so it isn't the offline coin
section. Frame pacing: 30 interpolated to 60 for much of the run (p90 work ~21–23 ms, other work on the machine).

```powershell
$env:MKW_EIGHT_VIEW = "1"; $env:MKW_EIGHT_VIEW_BATTLE = "1"; $env:MKW_EIGHT_VIEW_PADS = "1"; $env:MKW_EIGHT_VIEW_PADS_CPU = "1"; $env:MKW_BOOT_SECTION = "2B"; & "$env:LOCALAPPDATA\Programs\WiiCompiled\Experiment\WiiCompiled.exe" --race-battle=balloon --race-players=4 --race-cpu
```

Not checked yet (needs eyes on a window): what the HUD looks like, balloons on every screen, the team score bar
and timer at the top centre (a column border in 4×2), end of battle, results and "next battle", the menu route.

## Status (Dec 3, 2026): team select for players 5–8; user playtest notes

User playtest (PGO build in `Experiment`, `MKW_EIGHT_VIEW_BATTLE=1`): battle itself works for 5–8 players (every
screen and HUD). Reported: the red/blue team select offers players 1–4 only; button-layout changes from races don't
carry into battle; the minimaps don't fully leave the screen on pause and at the start.

**Battle menu flow** (from `Section::CreatePageById` and the pages' `LoadNextPage*` calls [V]): CharacterSelect
(107) → with teams, **MultiTeamSelect (131)** (`CharacterSelect::OnButtonDriverClick` USA `0x80823548`) →
VSTeamsView (116, the team confirmation) → vehicles → drift → BattleSettings / cups / arenas. **Correction (Dec 3,
afternoon):** in the multiplayer battle menus the vehicle and drift pages are the same shared pages as in VS (129 and
130): a 6-player battle run with virtual pads logged "players 1-4 have picked vehicles; waiting for players 5-6" and
the same for drift, and players 5–6 got the battle karts (`-allkart_BT`, 2 vehicles each). So players 5–8 do pick a
battle kart and a drift type. (BattleKartSelect 118 / DriftSelect 109 are the 1-player pages.)

| Done (built into `BattleTest`, 09:27 and 09:33 builds; not deployed) | Where | Checked |
|---|---|---|
| **Team select for players 5–8** on the game's page, as the shared drift page does: per player a box (`MultiNULL4S` "nP"), Blue/Red buttons (`TeamSelect_4` `ButtonBlue`/`ButtonRed`, messages 3507/3506, `flag_set_p` = `flag_blue`/`flag_red`) and their driver model (bank 1), two columns like the drift page. Pads 5–8: any direction switches, A picks, B un-picks. The page's way on (`LoadNextPageWithDelayById` to 116) waits for them; then racers 4–7 get their teams (`+0xCC`) and `AssignCPUTeams` (PAL `0x8084CE1C`) runs again with the menu count at 4 + N, so only racers 8–11 are balanced as CPUs. `MKW_EIGHT_VIEW_SHARED_TEAMS=0` turns it off | `eight_view_menu.cpp` Part 4b; hooks `MultiTeamSelect::OnInit/OnActivate/AfterControlUpdate` (PAL `0x8084BB34`/`0x8084C444`/`0x8084C714`) | windowed menu boot (`--race-battle=balloon --race-cpu`, `MKW_BOOT_SECTION=54`, `MKW_TEST_MENU_PLAYERS=8`, `MKW_TEST_JUMP_PAGE=131`): "team boxes for players 5-8", no fault. **Layout not seen yet** |
| Players 5–8's shared-page picks now reach battle races (`WritePicksToMenuScenario` was VS-only) | `eight_view_picks.cpp` | — |
| Race start logs every racer's team (`teams (racers 1-12, * = has a screen)`) | `Activate()` | boot: `0* 1* 0* 1* 0* 1* 0* 1* 0 1 0 1` |
| Typed views: `ScenarioPlayer::Team()`, `Settings::BattleType()`, `kGameModeBattle`, `kModeFlagTeams`, `SectionParams` (menu count, teams) | `mkw/guest_types.h` | built |

Team values: **0 = red, 1 = blue** (corrected Dec 3, afternoon: seen on the team page and on the team
confirmation; the button variant names `ButtonBlue`/`ButtonRed` and the flag pane names don't match the colours
shown: button 0 reads "Red Team"). The earlier logs' R/B letters for players 5–8 were the wrong way round; the
teams themselves were right.

### Fixes, Dec 3 afternoon (built into `BattleTest`; not deployed)

Checked with a scripted 6-player battle menu run in a window (virtual pads: join, Battle, Balloon Battle,
characters, teams, Check Teams, vehicles, drift; with `-Reload` also back to the characters, players 5–6 on other
characters, and on again). Screenshots every second.

| Fix | Where | Checked |
|---|---|---|
| **Crash entering the battle vehicle page** (user: "fatal error", log `base_1796319051_pid52836`: unmapped read in `ResAnmChr::GetAnmResult_ST`, "rio_eye"). Players 5–8's driver rides the kart on the vehicle pages with on-kart animations that `MenuDriverModelMgr::PrepareDriverOnKartAnms` (USA `0x8084D93C`) links from **files of the kart archive** (`MenuModelBRRESHandle::LinkDriverAnim` → `ArchiveMgr::GetKartArchiveFile`), into a transformator of its own (driver model +16). Reloading the archive (race karts → battle karts, or another character) freed those files while the driver still used them. Now, before the archive is freed: the driver back on its own transformator (`ModelDirector::ChangeTransformator`, +12) and +16 cleared (`MenuDriverModel::SwitchState` skips a 0) until the next `MenuKartModelMgr::Load` prepares new ones. Linking them again at once instead panicked: it allocates a transformator from a heap closed by then (`ExpHeap::Alloc` "DAME DAME") | `menu_kart_select.part.h` `DetachExtraDriverAnims` | reload run: "player 6's driver off the old karts' animations", new karts loaded, on to the arenas, no fault |
| **Characters jump between the battle menu pages** (user). On Team Settings players 1–4's drivers stood behind their Red/Blue buttons and 5–8's at the screen's edges. Now every driver stays where the character select showed it (same columns and rows, `EightViewColumnRow`, placed against its `model_null` pane as on the character select), with its Red/Blue box beside it towards the middle (`kTeamBoxFromModel` 75) | `menu_team_select.part.h` `LayOutTeamPage` | screenshots: characters → Team Settings with no jump |
| **Check Teams lit only players 1–4's rows** (user). `CtrlMenuTeamConfirmTeam::InitSelf` (USA `0x807E06B0`) lights a row when the racer's index is below the menu player count (SectionParams +292, 4). Now the count is 4 + N while the rows are made | `menu_team_select.part.h`, hook PAL `0x807E9F5C` | log "team confirmation rows lit for players 1-6"; screenshot: 6 rows lit |
| **Team Settings wrong on the first visit, fine after B and back** (user). Players 1–4's drivers showed at the game's own size and 4-player spot (players 3–4 over the row below). Their draw place (+76.., `UIControl::CalculatePosition`, USA `0x8060C130`: screen place + slide offset) is only worked out when a control slides in, and on the first visit they don't: it stayed 0,0 at scale 1 (logged). Now worked out after every placing | `LayOutTeamPage` | first visit screenshots: every driver at its character select spot and size |
| **Players 5–8's drivers vanished and popped back between pages** (user). Two causes: the team page asked for their driver model again (`ModelRenderer::RequestCharacterModel` reloads it) although the character select had loaded the same one; and their drivers slid out with the page while players 1–4's held still. Now: no new request when bank 1's slot already holds the character (only the character at +380 and `SetModelPositionOnAnim`); and `DriverModelControl::SetPositionAnim` (USA `0x80636900`, hook PAL `0x805F37E4`) gives their controls player 1's +384 flag (set: the picture doesn't slide) | `SetTeamModel`, `DriverModelControl_SetPositionAnim_805f37e4` | screenshots every 0.25 s: characters → Team Settings, all 6 drivers hold still |
| **Players 5–8's buttons in the other order** (Blue/Red; user). Their buttons now take the game's own box's button places, child for child | `LayOutTeamPage` | screenshot: Red left, Blue right on every row |
| **Players 5–8 kept the character select's "picked" pose** (user). `MenuDriverModel::SwitchState` (USA `0x8084C850`) as the game does for players 1–4: 0 (standing) when the page opens, 1 on a team pick, 0 on B | `SetExtraDriverState` | screenshots |
| **Players 5–8 started on the other team's button** (user). They alternated red/blue on purpose; now they start where the game starts player 1 (SectionParams +372), then on their own last pick | `MultiTeamSelect_OnActivate` | — |
| **Check Teams showed CPUs' characters for players 5–8** (and lit those rows). Their characters reached menu racers 4–7 only after the drift select; now when the team page finishes | `ApplyExtraTeams` | screenshot: Toad (red) and Baby Mario (blue) lit in their columns |

Still different between pages: the vehicle page shows each player's kart with the driver on it inside the box, and
the drift page shows the karts at the screen's edges; those pictures are karts, not standing drivers, so they don't
line up with the character and team pages. Also open: in battle and team VS, CPUs can keep players 5–8's characters
(two Toads on Check Teams and in the race): `eight_view_cpu_picks.cpp` re-picks clashing CPUs only in VS without teams.

**Minimap on pause / at the start.** The battle map (`map_4`) has `race_null` directly under its root like the
race map (pane dump under `MKW_EIGHT_VIEW_HUDLOG`: root scale 1.30, `race_null` 220×220 with a hidden `coin`
child), so the parked-offset fix of note 06 already applied to it; how far a parked map must go depends on how tall
the map is. **Changed (09:42 `BattleTest` build, not deployed):** a map whose `race_null` sits 300 or more of its
360 units from its place (parked before the start, or slid out for the pause menu) isn't drawn at all, icons
included (`DrawSharedHud`, `kMapParkedFrom`), for every course and arena. Headless coin battle: runs, no fault; not
looked at in a window.

**Tricks with RB in battle (user, Dec 3).** Not the pad layout: every pad in the user's battle runs had RB → D-pad
up (8BitDo session checked the logs). The game's trick code (`Kart::Trick::UpdateNext` USA `0x8056F2D4`) has no
game-mode check: it needs the kart's trick-ramp/jump status bits and the trick input from the racer's input holder,
the same path as in VS for players 1–8. Likely the arena's ramp wasn't a trick ramp; to check, try D-pad up at the
same spot.

**Button layout (open).** Nothing in the controller code (`pad.cpp`, the F10 mapping, Steam Input) checks race vs
battle. Players 5–8 do get the shared drift page in battle (see the correction above), so the drift type is not the
cause either. Still waiting for the user to say which change they mean.

## Summary

- **Most of the 8-player work carries over.** Battle is a race scenario like VS: same screens, cameras, kart
  build, Lakitu, items, culling, audio. The hooks in [06](06-eight-view-mode.md) and the build-as-local switch
  ([20](20-local-parity.md)) are not keyed to VS except `Activate()`'s `gameMode == 1` test.
- **Battle-only code that assumes 4 screens is small and concentrated** in two places: the Coin Runners coin
  manager (a 4-entry per-screen array, a real heap overrun at 8 screens) and the battle HUD (two per-player
  controls our HUD code doesn't know yet, and the battle HUD page's name-balloon count).
- **Teams are always on in battle** (modeFlags bit `0x2`). The game colours HUD, name balloons, minimap and
  results by **team**, not by player, and it does so per slot through `hudPlayerIds`, so slots 4–7 already get
  red/blue. One of *our* hooks (results rows) undoes that for players 5–8 and must learn about teams.
- **Players 5–8 have no team pick today**; the menu gives racers 4–7 CPU-balanced teams. The data fix is the
  same as for characters: write their teams in at `Racedata::InitRace`.
- **The 3×2 / TV screen** works the same in battle, but the TV camera and the TV director are lap-based and need a
  battle variant.

## How battle is set up (what the game does)

| What | Where | Notes |
|---|---|---|
| Mode | race settings `gameMode` (Racedata `+0xB70`) = **3** offline battle (7–10 online) | [V] `GMDataBalloonBattle::Update` treats 7–10 as online |
| Balloon or coin | `battleType` (Racedata `+0xB78`): 0 balloon, 1 coin | menu: `BattleModeSelect::OnButtonClick` `0x80821758` [`0x8083B8D0`] writes the menu scenario's `+5992` (1 or 0) and goes to `CharacterSelect` (107) [V] |
| Teams | modeFlags (Racedata `+0xB90`) bit `0x2`; `RacedataScenario::AreTeamsEnabled` `0x8052C3C4` | `BattleModeSelect` ORs `0x2` into the menu scenario's modeFlags (`+6016`) [V]: battle is always team battle |
| A racer's team | scenario player `+0xCC` (Racedata `+0x28 + r*0xF0 + 0xCC` = `+244 + r*240`), `RacedataPlayer::GetTeam` `0x805291D0` | 0 / 1 [V] |
| A racer's score | scenario player `+0xD8` (u16) | summed per team by `RacedataScenario::BlueTeamHasMorePoints` `0x80529160` [V] |
| Rules data | `minigame.kmg` (`KMGHolder`, `ConvertArenaIdToIdx` `0x805337FC`) | parameters indexed by player count − 2 (2..12 racers), not by screens [V] |
| Game-mode object | `GMDataBalloonBattle` / `GMDataCoinBattle` (`Update` `0x80534A2C` / `0x80534CDC`) | per racer, no screen or local-count reads [V] (scan below) |
| Race sections | `0x28`–`0x2B` balloon, `0x2C`/`0x2D` coin (note 06) | chosen from the menu's local count, before our screen count is raised |
| HUD page | `Pages::BattleMultiHUD` (`__ct` `0x805F3B40`) | see "HUD" |

### Teams in the menus [V]

`MultiTeamSelect::AssignCPUTeams` (`0x80857600`) reads the menu local count (`SectionParams +292`, via
`GetLocalPlayerCount` `0x8083B9B0`), counts the teams of menu-scenario racers 0..count−1 (`+0xC18 + r*240 + 0xCC`),
then gives every CPU racer from `count` to 11 a team so the sides balance (alternating by racer parity, then
filling). With 5–8 players the menu count is 4 (bank 0, [15](15-player-picks.md)), so **racers 4–7 (players
5–8) are assigned as CPUs**. Each side has up to 6 racers (12 total), which 8 humans + 4 CPUs still fit.

Team-select layouts exist for 2 and 4 players (`TeamSelect_2`, `TeamSelect_4`; `MultiTeamSelect`, `__ct`
`0x805FACBC`). `CtrlMenuTeamConfirmTeam` shows the result. Players 5–8 would need a bank-1 round, as for
characters.

## Inventory: what assumes 4 screens or 4 local players

### A. Coin Runners coin manager — **blocker (heap overrun)**

Identified from the object names in `StaticR.rel` ("coin", 「積上げコイン」 stacked coins, 「積上げコイン2D」 stacked
coins 2D). No MAP names.

| Function | Role | What it does with the counts |
|---|---|---|
| `0x8086E684` [`0x8087B3DC`] | coin manager `CreateInstance`, called every race by `ObjectsMgr::CreateInstance` `0x80816C70` | |
| `0x8086E778` [`0x8087B4D0`] | coin manager init (~17 KB object) | copies the player count to `+7916` and the **screen count** (`+37`) to `+8100`; fills KMG parameters by arena and player count; only for `gameMode` 3 or 9/10 [V] |
| `0x8086ED74` [`0x8087BACC`] | builds the coin objects, from `ObjectsMgr::CreateAllObjects` `0x80813378` when the arena's object list names coins | `new` + `0x80865E48` per field coin (entries `+12 + n*28`); `0x8088395C` per **racer** into `+8052[r]` (12 entries; the coin pile over each kart); `0x808841F0` per **screen** into **`+8104[s]` for s < `+8100`** — a 4-entry inline array, `+8120` is the next field [V] |
| `0x8086D654` [`0x8087A3AC`] | coin object init (vtable) | reads a float table `0x808D77D8[screens − 1]`: `30000, 20000, 20000, 20000`, then the next table `8000, 4000, 4000, 4000`. With 8 screens it reads **4000** instead of 20000 [V values; meaning inferred: a draw or LOD distance] |
| `0x808843D4` [`0x80888804`] | per-screen 2D coin object | byte table `[n][screens − 1]`: reads past a row at 8 (note 20) |
| `0x80884740` [`0x80888B70`] | per-screen 2D coin object | special case for the 3-player 4th (TV) screen: `localCount == 3` and screen ≠ 3 [V]; never true with local count 4 |
| `0x8086D9C0` [`0x8087A718`], `0x80874C3C` [`0x80881994`] | coin update / manager update | per coin, per racer [V, note 20] |

**Effect today:** with 8 screens in a coin battle, `0x8086ED74` writes 4 pointers past `+8104` and the per-screen
objects 5–8 are built; Coin Runners would corrupt the manager. Balloon arenas name no coins, so `0x8086ED74` is
probably never called in Balloon Battle [I].

**Fix (proposed):** the same pattern as Lakitu and `GessoMgr`:
1. Run `0x8086E778` with the screen count at 4, so `+8100` = 4 and only screens 0–3 get a 2D coin object.
2. Answer `0x8086D654` and `0x808843D4` with the screen count at 4 for the call (the 4-player values).
3. Later, a second set of four `0x808841F0` objects for screens 4–7 in a holder, updated and drawn with their screen
   index folded, if the 2D coin display matters on screens 5–8 (check in play what it shows first).

### B. Battle HUD — **blocker for a usable HUD**

`Pages::RaceHUD::InitCtrlRaceBase` (`0x80836230` [`0x80857CC0`], hooked) builds, per local slot, in a loop
over the local count [V]:

| Control | Variant name | Battle? | 8-view today |
|---|---|---|---|
| `CtrlRaceRankNum` | `CtrlRaceRankNum_%d_%d` | no | placed |
| `CtrlRaceLap` | `CtrlRaceLap_%d_%d` | no | placed |
| `CtrlRaceItemWindow` | `CtrlRaceItemWindow_%d_%d` | yes | placed |
| **`CtrlRaceBattlePoint`** (balloons or coins held) | `CtrlRacePoint_%d_%d` | yes | **no placement**: the snprintf hook gives it a slot (`CtrlRace` prefix), but `PlaceOuterEdge` has no margins for it |
| **`CtrlRaceBattleAddPoint`** (the +1 / −1 pop) | `BattleAddPoint_%d_%d` | yes | **wrong**: the variant is remapped to a quadrant, but the control's owner is −1 (the hook only owns names starting `CtrlRace` or `count`), so it is drawn as a *shared* control at its 4-player quadrant spot, unclipped |
| countdown | `CountGO_%d_%d` | yes | as in VS |

Then shared controls: `CtrlRaceTime_%d` (the battle timer, one for all), the minimap, `RaceBalloons`, name and
item balloons, and **`CtrlRaceBattleTotalPoint`** (`battle_total_point`, the red/blue team score bar). Which are
built comes from the page's `GetEnabledCtrlRaceBases`: VS multi `0x87C`, battle multi `0x8CE` (`0x806029CC`)
[V]. Bit `0x2` is the timer and `0x80` the point controls; rank (`0x10`) and lap (`0x20`) are off in battle [I,
from the order of the tests].

| Item | Today | Needed |
|---|---|---|
| `BattleMultiHUD::GetCtrlRaceNameBalloonCount` `0x806029C4` [`0x80633878`] | returns 4 | the same hook as `VSMultiHUD` (`0x806339F8`, returns 16) |
| `BattleAddPoint` owner | −1 | treat `BattleAddPoint_%d_%d` as per-player in the snprintf hook (owner = slot) |
| Placement | rank/lap/item margins only | margins for the point and add-point controls (MK8DX battle: balloon/coin count at the cell's bottom outer corner, where the place sits in VS) |
| `CtrlRaceBattlePoint::SetPanePosition` / `SetPositionAnim` `0x807E34EC` / `0x807E3700` | pick pane positions for 1, 2 or 3–4 screens | none: 8 falls into the 3–4 case [V]; our root-pane move does the rest |
| Team score bar, timer | drawn once, full screen, top centre | keep shared; check they don't cover a column border in 4×2 (centre line) and the middle column in 3×2 |
| HUD colours | team colours | none: `CtrlRaceBase::HudSlotColorEnable` `0x807E2674` uses the team of `hudPlayerIds[slot]` when modeFlags has `0x2` [V], so slots 4–7 get red/blue from the cupId bytes |

The HUD's item-window clip, the race-start slide-in, the per-cell wipe, the divider and the minimap scale are not
mode-specific.

### C. Results and scoring

| Function | Reads | Status |
|---|---|---|
| **Our** `CtrlRaceResult::Fill` hook (PAL `0x807F5FEC`) and `SetHighlight` (PAL `0x807F5D24`) | remap animation-group-4 requests 4–7 for racers 5–8 to a player colour; `RecolourResultRow` repaints the row | **Was a bug in any team mode** (team VS too): `Fill` (`0x807EB9C4`) asks for animation **5 or 6 (team red/blue)** when modeFlags has `0x2` [V], and the hook turned those into player colours. **Fixed (Dec 1, 2026, not yet built):** `TeamsOn()` (modeFlags `0x2`) skips the remap in the `AnimationGroup::SetAnimation` hook and the row repaint (`NoteResultRow`) |
| `CtrlRaceResultTeam::Load` `0x807EBEF4` [`0x807F651C`], `InitSelf` `0x807EC3BC` [`0x807F69E4`] | local count `+38` (== 2 → name style), the MiiGroup by racer | safe [V] |
| `Pages::BattleLeaderboardUpdate::FillRows` `0x8083AD40` [`0x8085EA64`] | `hudPlayerIds[0]` | player 1's license tallies only (note 13); safe |
| `TeamVSLeaderboardBase::CalcTeamScoreDiff`, `BattleLeaderboardTotal::FillRows`, `CtrlResultAddPoint::*`, `CtrlRaceBattleSetPoint::*` | none of the counts | safe [V scan] |
| Result music, battle/team case `0x8070A7DC` [`0x80712280`] | `hudPlayerIds[0..3]` | win/lose jingle from players 1–4's teams only. Minor: wrong only when 1–4 are all on the losing side |

### D. Game-mode logic, end of battle, respawn

| Function | Finding |
|---|---|
| `GMDataBalloonBattle::CanRaceEnd` `0x80534C28` [`0x80539770`], `GMDataCoinBattle::CanRaceEnd` `0x80534F3C` [`0x80539A84`] | end when every racer in Raceinfo has the finished flag (or an online flag) [V]. Not local-based, so **our VS `CanRaceEnd` hook isn't needed** |
| `0x805348BC` [`0x80539404`] (balloon battle idle check) | for local racers with a controller channel 0–3 (`+0x6`), asks `Input::Manager` whether that pad has been idle 2 min (`0x8051F160`, 236-byte holders) [V]. Racers 5–8 have channel −1 and are skipped: safe, they just can't trigger the idle end |
| `GMDataBalloonBattle::OnItemCollision` / `OnKartCollision` / `OnOOBCollision`, coin equivalents, `GMDataBattle::Init`, `HandlePositionTracking` | no screen, local-count or `hudPlayerIds` reads [V scan] |
| Respawn | the same `Lakitu::Manager::DoEnableRespawnAction` path as VS: covered by the holder (note 06) |
| After the bell | finished karts get the AI holder (`RaceinfoPlayer::EndRace`; our hook does it for 5–8, not VS-specific); `AI::Player::OnStartPostBattleDriving` `0x80728DCC` [`0x80732F84`] |
| Kart balloons | per racer (`Kart::Link::GetBalloonsPosition` `0x8058A168`); the scanner found no screen or local reads in their code [I]. Check in play that 5–8's balloons show on every screen |
| AI | `AiHolder_getRealPlayerCountPerTeam` `0x8072C284` [`0x807398AC`] loops the AI's 4-slot local table (`+84`) [V]: players 5–8 count as CPUs (rule 3 of note 20). Its caller `0x80731E20` tunes CPUs per team [I]; minor |
| Battle 3D renderer | `ScnMgrCreator::CreateRace` makes a different `RendererWithModels` subclass in battle (PAL ctor `0x805B48AC`, USA `0x805A9984`; note 01). 8-view hooks no renderer `Draw`, so it should not matter, but its `Draw` hasn't been read [risk] |

### E. Menus

Battle flow [V for the hops read, I for the rest]: Multiplayer → `BattleModeSelect` (balloon/coin; sets teams)
→ `CharacterSelect` (107) → `BattleKartSelect` (kart or bike; `OnButtonClick` `0x80851C70` → page 109) → team
select (`MultiTeamSelect`, its `OnButtonClick` `0x80856EFC` → page 116) → battle settings / cup →
`BattleStageSelect::LoadNextPage` `0x808528C8` [`0x8083CFE8`] (`SetBattleArenas`, then `ChangeSectionById`). Log
the page ids in one menu run to confirm the order.

- The players 5–8 picks round ([15](15-player-picks.md)) **skips battle**: they would race CPU characters.
  Battle needs the round with `BattleKartSelect` (its own inline per-player arrays, `GetLocalPlayerCount`
  `0x8085235C`) in place of `MultiKartSelect`.
- **Team pick for 5–8:** a bank-1 `MultiTeamSelect` round (`TeamSelect_4` layout, `SectionParams +372` is
  banked already). Until then, the game's balance assigns them.
- Cursor and button colours in `CtrlMenuBattleStageSelectCupSub::OnUpdate` `0x8083D41C` are players 1–4
  only, like the VS cup select (note 11).

## Teams vs. our player colours

In battle the game shows **team colours everywhere a VS race shows player colours**: the HUD (`HudSlotColorEnable`),
the name balloons (`CtrlRaceNameBalloon::UpdateInfo` `0x807E5A1C` reads modeFlags), the minimap icons
(`CtrlRace2DMapCharacter::CalculatePosition` `0x807E1B20`), the results rows and the standings highlight
(`0x807EB6FC`) [V: each reads modeFlags `0x2`]. Players 5–8's purple/brown/teal/silver only show where the game
uses the slot colour regardless (the item frame borrowed from a human slot, the minimap cone). Recommendation: let
the game's team colours win in battle, and make our colour hooks step aside when teams are on (only the results
remap needs a change; the name-balloon and minimap swaps take the team branch already now that racers 5–8 are
local).

## 3×2 and the TV screen in battle

- **Layout:** nothing mode-specific. 5–6 players get 3×2; a spare screen (5 or 7 players) is a TV screen.
- **TV camera:** the auto camera (`AutoCameraMoverRace`) cuts between the course's KMP `CAME` cameras. Battle
  arenas have cameras for the opening pan; whether they have usable race-end shots is unknown [risk]. If not, keep
  the chase camera on the TV screen in battle (the Racedata helper hook already forces 0 for spectator screens).
- **TV director** ([22](22-tv-director-ideas.md)) scores laps and completion gaps, which battle doesn't have. A
  battle variant: follow two karts of opposite teams close together, a racer who just lost a balloon or coins, the
  leader of the leading team in the last 30 s; keep "airtime for every human".
- **TV racer** is a CPU on a team. With teams on, its results row is team-coloured by the game (the TV racer's
  screen is already hidden for `Fill`).

## Known blockers

1. **Coin manager per-screen array** (`0x8086ED74` writing `+8104[8]`): heap corruption in Coin Runners.
2. **`Activate()` is VS-only** (`gameMode != 1` returns). Battle needs `gameMode == 3` allowed, behind a switch.
3. ~~**Results remap breaks team colours** for racers 5–8~~ (also hit team VS). Fixed in code (Dec 1, 2026), not yet built or playtested.
4. **Battle HUD:** no name-balloon count hook for `BattleMultiHUD`; `BattleAddPoint` drawn as a shared control;
   no placement for the point controls.
5. **Players 5–8 have no battle picks round and no team pick** (CPU characters and CPU-balanced teams).

## Likely hook points

| PAL | USA | Function | Hook |
|---|---|---|---|
| `0x805302C4` | — | `Racedata::InitRace` (existing) | `Activate()`: allow `gameMode == 3`; write racers 4–7's teams (`+0xCC`) from the picks, then let the game balance racers 8–11 |
| `0x8087B4D0` | `0x8086E778` | coin manager init | screen count 4 for the call |
| `0x8087A3AC`, `0x80888804` | `0x8086D654`, `0x808843D4` | per-screen-count tables | screen count 4 for the call |
| `0x80633878` | `0x806029C4` | `BattleMultiHUD::GetCtrlRaceNameBalloonCount` | 16, like VS |
| `0x80011938` | — | snprintf (existing) | `BattleAddPoint_%d_%d` owned by its slot |
| `0x807F5FEC`, `0x807F5D24` | `0x807EB9C4`, `0x807EB6FC` | results `Fill` / highlight (existing) | no remap or repaint with teams on (**done**, `TeamsOn()`) |
| `0x8084CE1C` | `0x80857600` | `MultiTeamSelect::AssignCPUTeams` | menu count 8 for the call once 5–8 pick teams (it reads racers, not 4-arrays [V]) |
| `0x80712280` | `0x8070A7DC` | result music, team case | optional: count all 8 human screens |

## Risks

- **Not run.** Nothing in battle has been booted with 8 screens. The boot shortcut (`--race-players`,
  `MKW_BOOT_SECTION`) sets up a VS race; a battle boot needs `gameMode` 3, `battleType` and an arena course id.
- The coin manager is identified from strings, not symbols; its other fields (`+8120` onward) and their readers
  are unknown.
- Per-screen ModelDirector bits (`0x10000 << screen`) in battle-only objects (the coin pile over each kart, the
  2D coins, balloons) were not searched: any `Enable/DisableScreen(s)` loop to the screen count would clear
  bits 20–23 (note 13's latent class).
- The battle renderer subclass's `Draw` was not read.
- Battle arenas are small: 8 cameras close together raise the draw cost less than a course does, but 12 karts
  with balloons on 8 screens is still worth a `MKW_PERF_STATS` run.

## Suggested order of work

1. **Test boot for battle** (`--race-battle=balloon|coin`, arena id, 4 CPU-driven locals) and a switch
   `MKW_EIGHT_VIEW_BATTLE=1` that lets `Activate()` run for `gameMode == 3`.
2. **Balloon Battle first** (no coin manager): name-balloon count hook, `BattleAddPoint` ownership, point-control
   placement (the results remap is already off with teams). Playtest end of battle, respawns, the team score bar, results and
   "next battle".
3. **Coin Runners:** cap the coin manager to 4 screens and the two count tables; check what the per-screen 2D coin
   object shows and whether screens 5–8 need a holder.
4. **Teams for 5–8:** write their teams at `InitRace` (env pick first, e.g. `MKW_EIGHT_VIEW_TEAMS=RBRB`), then the
   bank-1 `MultiTeamSelect` round.
5. **Battle picks round** (`BattleKartSelect` in bank 1).
6. **3×2 / TV:** check arena `CAME` shots; battle TV director.
7. Polish: result music for 8, AI per-team count, item-frame colours.
