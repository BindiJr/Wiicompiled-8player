# 24. Battle mode (Balloon Battle, Coin Runners) with 5–8 players: design note (Dec 1, 2026)

Part of the [8-player research notes](README.md). Started as a read-and-design note; the status section says what is built. It lists what the
8-player split screen needs before it can run offline Battle, not only VS.

Addresses are **USA** (the generated code, `func_<USA>`) with the **PAL** address in brackets where a hook would
go (converted with `guest_versions.inc`). **[V]** = read in the translated code; **[I]** = inferred (names,
neighbours, data); treat [I] as a lead. The scanner results of [20](20-local-parity.md) (every direct reader of
the screen count, local count, `hudPlayerIds`, a racer's screen and type) were the starting point: its
"battle only, n/a" rows are the list below, read properly this time.

## Status (Dec 2, 2026): first steps built, headless-tested

Switch: **`MKW_EIGHT_VIEW_BATTLE=1`** (off by default then; **on by default since Dec 5**, `[eight_player] battle = false` or `MKW_EIGHT_VIEW_BATTLE=0` turns it off). Built into `%LOCALAPPDATA%\Programs\WiiCompiled\BattleTest\` and deployed to `Experiment` (Dec 2, 08:05 build;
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
| **The arena select showed players 1–4's karts only** (user, Dec 5). Battle has its own cup and stage selects (`BattleCupSelect` page 120, `BattleStageSelect` 121), built like the VS ones; they now get players 5–8's pictures the same way (hooks PAL `0x80838F70`/`0x80839084`/`0x808393F4`, `0x8083CC68`/`0x8083CD54`/`0x8083CEC8`) | `menu_course_select.part.h` | log "page 120 / 121 has pictures for players 5-6"; screenshots: 6 karts on both |

Still different between pages: the vehicle page shows each player's kart with the driver on it inside the box, and
the drift page shows the karts at the screen's edges; those pictures are karts, not standing drivers, so they don't
line up with the character and team pages. Fixed Dec 5, 2026: in battle and team VS, CPUs could keep players 5–8's
characters (two Toads on Check Teams and in the race), because `eight_view_cpu_picks.cpp` re-picked clashing CPUs only
in VS without teams. It now runs in VS, team VS and battle ([26](26-cpu-character-picks.md)).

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

## Parity gaps for players 5–8 (audit, Dec 5, 2026)

What players 5–8 get differently from players 1–4 in Balloon Battle and Coin Runners, 6 and 8 screens. Read-only
in race code: each row gives the cause and the fix to make, in terms of the race screen table
([38](38-race-screen-table.md): flags `kEvHud`, `kEvLocalAtBuild`, …, fields `bank`, `racer`, `padSlot`).
Addresses are USA (the decompiled shards) with PAL in brackets.

**Runs** (build of Dec 5 14:09, copied to `BattleAudit`; `MKW_EIGHT_VIEW=1`, pads on and CPU-driven, Delfino Pier):

| Run | Setup | Result |
|---|---|---|
| R1 | headless, Balloon, 8 screens, `MKW_BOOT_SECTION=2B`, **no** `MKW_TEST_END_RACE` (natural time-up) | unmapped read `0x524D434D` at time-up (gap 1) |
| R2 | headless, Balloon, plain 4-player battle (8-view off), section `0x2B`, natural time-up | battle ends, **no** unmapped read |
| B8 / B6 / C8 | windowed, section `0x2B`, 8 / 6 screens Balloon, 8 screens Coin Runners, `MKW_TEST_END_RACE=75`, a screenshot every 4 s | battle HUD on all screens; the same unmapped read at the end of each; results and "Next Battle" follow |
| b8 / b6 / c8 | as above without `MKW_BOOT_SECTION` | the boot races battle in **section `0x20` (1-player VS)**: VS HUD (place, LAP 1/3), no battle end (gap 3) |
| menu | 6 players through the menus (`battle_drive.ps1`, virtual pads), twice | stopped on the battle vehicle page both times: only player 1's vehicle pick registered. The menu-pages session's drives pass that page every time: the script's one press per player can land during the page's slide-in and is lost (fixed: two presses). The big red balloon and coin on that page are the game's own battle backdrop |

**Same as players 1–4 (seen in the screenshots):** team-coloured balloons on every kart and screen; the balloon/coin
count at each cell's bottom outer corner in team colours; item windows and roulette; name tags; Blooper ink on screens
5–8; the shared timer and team score; coin piles over the karts; the results rows (players 5–8 get the
player highlight, yellow names, on their team colour; CPUs plain); "The red team wins!" and "Next Battle".

| # | Gap | Cause | Fix (table terms) |
|---|---|---|---|
| 1 | **Done (Dec 5, build #7):** `Kart_PlaceAtBattleEndPoint_8058473c` and a scoped `KMP_GetHolderMSPT_80518b2c` hook (`screens.part.h`) put racers 5–8 300 units beside the end point of the player above (`MSPT[racer-4]`). Checked by the user in real play through the menus to the time limit, three battles (MergePlay `base_1796503909_pid4632`: "battle end: racer N placed beside player M's end point", no unmapped read). Was: **Unmapped read at the end of every 8-view battle raced in section `0x2B`** (the section the menus use: battle sections `0x28`–`0x2B` go by the menu's local count, which is 4 with 5–8 players). Balloon and Coin, 6 and 8 screens, natural time-up and the test switch alike. Not in a plain 4-player `0x2B` battle, not in the `0x20` test boot. The runtime commits a zero-filled block and the game goes on to the results, so it is a wrong read, not a crash in these runs | At time-up `Kart::Sub` `0x80591BE8` [`0x8059840C`] puts each **local** kart on its end-of-battle point: `0x8057DF18` [`0x8058473C`] calls `KMP::Manager::GetHolder<MSPT>(index)` `0x805146B8` [`0x80518B2C`], which returns **0 when the index is ≥ the arena's MSPT count**. The arena has points for 4 local players; racers 5–8 are local from the build (pads), so their index (4–7) has none, and the next read is `Read32(0)` = `0x524D4345` ("RMCE", the disc id at address 0), then a float read at that + 8 = `0x524D434D`. The dump shows `r4 = 4` (racer 5). [13](13-race-state-inventory.md) and [20](20-local-parity.md) list `0x8057DF18` as "safe" from the VS route; battle's end placement is the exception | Hook `0x8058473C` (PAL): for a racer with `kEvLocalAtBuild` whose MSPT point doesn't exist, skip the call (its kart stays where the time ran out, as a CPU's does). For full parity instead: give it the point of the player above it (`MSPT[bank]`) with a sideways offset so the two karts don't overlap. The current `MKW_BOOT_SECTION=2B` "unmapped touch" note in `Pre-Playtest-Check.ps1` is this bug, not a test-only mismatch |
| 2 | **Open** (findings below the table, "Coin Runners coins on screens 5–8"). **Coin Runners: screens 5, 6 and 8 show other players' coin stacks; screen 7 shows none; no screen 5–8 shows its own.** Screen 6 had a stack floating in the sky, and screen 8 had a coin beside a kart that held 0 coins | The coin manager is built for 4 screens (`detail_culling.part.h:968-993`), so only screens 0–3 get a per-screen coin-stack object (`0x808841F0` into `+8104[s]`). Those objects carry the ModelDirector default flags `0x00B00000` (bits 20, 21, 23 = screens 4, 5, 7), the same collision the POW block and the Blooper had (`items.part.h:6-36, 127-185`), so they are drawn on screens 5, 6 and 8 from the wrong camera | As for POW/Blooper: (a) in `ModelDirector::UpdateVisibility` hide the four game stacks on screens ≥ 4 (side table of their ModelDirectors); (b) build four more `0x808841F0` objects in a holder, one per screen with `kEvHud` and `bank >= 0`, indexed by `bank`, updated with their screen folded (`screen - 4`) and shown only on their own screen. Until (b), (a) alone removes the wrong stacks |
| 3 | **The battle test boots and the B6/B8 pre-playtest cases don't test battle's HUD or its end.** Without `MKW_BOOT_SECTION` the boot races battle in the 1-player VS section `0x20`: VS HUD (place, LAP 1/3), VS end. `Launcher/Pre-Playtest-Check.ps1` B6/B8 and doc 38 §4's battle line run that way | `boot_race.cpp` `BootSection()` defaults to `kSectionP1Vs` for battle too | Force `MKW_BOOT_SECTION=2B` in B6/B8 (and doc 38's B6TV/B8), and expect gap 1's read as a known failure until it is fixed. Not race code: left to the conductor |
| 4 | Screen 6 of a 6-screen battle showed **black horizontal stripes** in the one screenshot taken at time-up (timer 00:00.000). In the 8-screen run a thin black bar showed at the edge of screen 8. Seen once each; not reproduced | Unknown. Candidates: the per-cell wipe redraw for spectator screens (`wipe.part.h:419-440`), or gap 1's zero read moving racer 6's kart and camera to the origin for a frame | First check whether it goes away with gap 1's fix; if not, a `MKW_EIGHT_VIEW_HUDLOG` run around time-up |
| 5 | **Done (Dec 5, build #14):** `Audio_RaceMgr_ResultJingle_807121c0` (`results_music.part.h`) raises the race audio screen count to the race table's HUD screens for the call; log "result jingle: chosen from 8 screens' teams". Was: Win/lose jingle after the battle uses players 1–4's teams only | Result music, battle/team case `0x8070A7DC` [`0x80712280`] reads `hudPlayerIds[0..3]` (section C above). Wrong only when players 1–4 are all on the losing side | Hook `0x80712280`: count the teams of every screen with `kEvHud` (`racer` field), not just hud ids 0–3 |
| 6 | **Done (Dec 5, build #14):** `AiHolder_GetRealPlayerCountPerTeam_807398ac` adds racers with `kEvLocalAtBuild` that aren't in the AI's player table. Not seen in a log yet (it logs "AI team balance: …" once when it adds anyone). Was: The AI counts players 5–8 as CPUs when it balances each team | `AiHolder_getRealPlayerCountPerTeam` `0x8072C284` [`0x807398AC`] loops the AI's 4-slot local table (section D). Minor: it tunes how hard the CPUs on each team drive | Hook `0x807398AC`: add racers with `kEvLocalAtBuild` to their team's count |
| 7 | Players 5–8 can't end the battle by idling | Balloon-battle idle check `0x805348BC` [`0x80539404`] asks only controller channels 0–3 (section D) | None needed (the game's own rule for pads it doesn't own); listed for completeness |
| 8 | **Done (Dec 5, build #14):** the warning count is the last screen with `kEvPlayerAudio` + 1; log "item warnings: set up for 6 screens (of 6)" without a TV, 5 with one. Was: TV screen (5 or 7 players) gets an item warning for its CPU | `ItemWarningMgr_Init` count = all screens (`audio_2d.part.h:77-83`); doc 38 X1 | Doc 38 step 3: warning count = last screen with `kEvPlayerAudio` + 1 |


### Coin Runners coins on screens 5–8: findings (Dec 5, 2026, not fixed)

Build #13 tried to give screens 5–8 their own per-screen coin stacks and crashed while the race loaded: the coin
builder (USA `0x8086ED74`) runs once **per coin in the arena's object list** (~90 calls on Delfino Pier), not
once per race, and the hook made four stacks on every call. Build #14 made them once per manager and put them
behind a switch (off). The visual work after that was rolled back (the experimental code is in the side-session
notes, `coin-stacks-experiment.patch`); `detail_culling.part.h` and `per_race_state.part.h` are as in HEAD.
What a next attempt can start from:

- **Two different coin models.** The **per-screen stack** (one per screen, USA ctor `0x808841F0`, screen at
  `+176`, object `+8` its ModelDirector, `+180[0..9]` its coin pieces; screen 1's stack also owns a pool of 10
  shared coin models at USA `0x809C0228`) and the **kart pile** (one per racer, USA ctor `0x8088395C`, racer at
  `+177`, `+178` = racer is local, model load USA `0x80884034`). The user's report ("other players' coins don't
  show across the top/bottom halves", "Daisy has two stacks", "Yoshi shows 5 with 0 coins") is about both.
- **The stack is placed in view space** (`+260..+268`, e.g. x ±349, depth 1100), set each frame from the HUD
  (`CtrlRaceBattlePoint::SetPanePosition` / `SetPositionAnim` → USA `0x807E36B0(manager, slot, pos)`). So every
  screen that draws a stack shows it at the same spot of its own view: with 8 screens the HUD positions put
  stacks beside the karts, not by the count as in a 4-player race.
- **Stack models never reach `ModelDirector::UpdateVisibility`, the ClipInfo check
  (`SetDisableDrawScnOptionsFromClipInfo`) or a per-screen `ToggleVisible`.** They are in the race ScnMgr's
  `+88` list with no ClipInfo (`+68` = 0) and no screen bits 16–19; flag `0x04000000` is set. Hiding them with
  `ModelDirector::ToggleVisible` around each screen's `ScnMgr::DrawModelsImpl` did **not** hide them (a test
  that hid every stack model on screens 5–8 still showed stacks there). The check that keeps a stack on its own
  screen in a 4-player race is still unknown: that is the first thing to find.
- **Pile models do use screen bits**: each pile clears its owner's bit (`0x10000 << screen`) and keeps the rest
  (logged flags: racer 1 `0x05FE0008`, racer 5 `0x05EF0008`, racer 8 `0x057F0008`, CPUs `0x05FF0008`). For
  screens 5–8 these are bits 20–23, which collide with the default flags `0x00B00000` and with the visible-state
  bits 21 and 24 (`ModelDirector::ToggleVisible`), and the check for screens 5–8 behaves as if it read bit
  `16 + (screen & 3)`. That explains: players 1–4's piles hidden on screens 5–8, players 5–8's own piles shown on
  their own screens, racer 6's pile (bit 21) hidden everywhere.
- **`ScnMgrRace::Draw` (USA `0x805A6DB0`) calls `ScnMgr::DrawModelsImpl` with no screen object**, the screen
  taken from a global; its fog/light setup (USA `0x805A36CC`) gets the screen index in r4, a convenient place to
  learn which screen is being drawn. Only with that hook did a per-draw change reach the piles (Toad's own pile
  stopped showing on screen 6).

### Coin Runners kart piles: fixed (Dec 6, 2026), with a reference and a test

Kart piles only; the 2D per-screen coin stacks (gap 2) are still open.

**The base game's rule** (measured in a plain 4-player Coin Runners, 8-player mode off, every screen × racer cell
over ~570 samples, and checked against frame captures): screen S draws racer R's kart pile **iff R holds at least
one coin and R is not the racer on screen S**. A racer with 0 coins has no pile anywhere; nobody sees their own.

**How the game does it.** Coins: the generic object update shows or hides the pile with
`ModelDirector::ToggleVisible` (USA `0x80558670`). That call does nothing when the visible-state bit `0x00200000`
already matches; otherwise it attaches the model to the scene or takes it out (`0x01000000` = out), then sets or
clears the bit. Screens: each frame the pile's update (USA `0x80883B5C`) sets ModelDirector bit `0x10000 << s` for
every screen `s` below its `+176` (the race screen count, copied from Racedata `+37` when built) except its
racer's, and clears its racer's. `ModelDirector::UpdateVisibility` (USA `0x8055888C`, from
`ScnMgr::DrawModelsImpl` for each screen) turns that bit into the g3d options `0x68` (hidden: no DRAW_OPA /
DRAW_XLU) or `0`. The pile stays in the gathered draw list on every screen; `ScnMdlSimple::G3dProc` (USA
`0x80071410`) skips task t when option bit `1 << (t-1)` is set.

**Cause of the 8-player fault.** With 8 screens the loop wrote bits 20–23, and bit 21 is the visible state. It
was set for every racer but racer 6 (whose screen 6 is bit 21), so `ToggleVisible(show)` took their piles as
already shown and never attached them: no pile but racer 6's was ever drawn, on any screen. Racer 6's pile was
attached, and with bit 21 set by `ToggleVisible` it also showed on screen 6. Before the fix: 82 of the 96 cells
were wrong.

**Fix** (`detail_culling.part.h`, coin section): the pile's update runs with `+176` capped at 4, so it writes
bits 16–19 only, as in a 4-player race; `ModelDirector::UpdateVisibility` shows a pile on screens 4–7 unless the
screen is its racer's (`CoinPileVisibility`, beside the POW/Blooper side tables). Piles are noted when built
(USA ctor `0x8088395C`) and dropped with the race. After the fix: 8 players PASS on all cells (two runs), and
4 players unchanged (PASS).

**The test.** `MKW_EIGHT_VIEW_COINMATRIX=1` (`coin_matrix.part.h`, off by default, read only) logs once a second,
per screen, which piles it drew and every racer's coins. `Launcher/Test-CoinMatrix.ps1 -ExeDir <folder>` runs
8-player Coin Runners headless in section `0x2B` and checks every cell (`-Players 4` for the base game, `-Log` to
check a log). The case `C8M` in `Launcher/Pre-Playtest-Check.ps1` runs it. Samples after "test: ending the race"
are not counted: the end-of-battle scene takes every pile away.

### Coin Runners: each screen's own coin count and stack (Dec 6, 2026), with a reference and a test

**The base game** (4-player Coin Runners, 8-player mode off; every sample): each screen shows its racer's coin
count (`CtrlRaceBattlePoint`, value at `+408`) in its bottom outer corner, and beside it a stack of coins while the
racer holds at least one (none at 0 coins). No screen shows another screen's stack.

**How the stack is drawn.** The stack is a 3D object (USA ctor `0x808841F0`: screen `+176`, ModelDirector `+8`),
one per screen, made by the coin manager into a four-entry array (`+8104`, count `+8100`). It is drawn in **one
full-screen layer**, not per screen: its view-space position (`+260..+268`, z 1100) is a point of the full-screen
HUD layout, set every frame from the count's own pane (`CtrlRaceBattlePoint::SetPanePosition` /
`SetPositionAnim` → USA `0x807E36B0(manager, slot, position)`). Screen 1's stack sits at `(-349, 60)`, the
count's x −350, y 60. Measured: all four stacks land at the same full-screen points on every screen, (−0.80,
0.30), (0.80, 0.28), (−0.80, −0.70), (0.80, −0.71) in normalised device coordinates, which are the four counts.

**Cause of the 8-player fault.** The manager stays capped at 4 screens and ignores the position call for slots
4–7, so screens 5–8 had no stack. The HUD moves each count into its cell only while it draws, so the four stacks
kept their 4-player quadrant points, which fall in cells 1, 4, 5 and 8: screen 5 showed screen 3's stack,
screen 8 screen 4's, and none stood beside its own count (test: 10–11 failures, every screen).

**Fix** (`eight_view/coin_stacks.part.h`, after `hud.part.h`): screens 5–8 get a stack each, made once per
coin manager after the game's four (the coin builder runs once per coin, so not once per call: build #13's heap
overrun), and driven by the manager's calls (start: vtable `+12`; per frame `+20`, `+28`). In the position call
every slot's point is moved from its quadrant to its cell the way `PlaceOuterEdge` moves the count
(`kPointFromSide` / `kPointFromBottom` from the cell's outer bottom corner, scaled by the cell), keeping the
stack's offset from the count scaled by `ElementScale()`. It reads the HUD layout's extent from the last shared
draw (`g_hudHalfW/H`, `hud.part.h`), so it follows the grid (4×2, 3×2) and the aspect ratio. The count's 4-player
position is read from the control placing the stack (`SetPanePosition` / `SetPositionAnim`, its root pane): the stack
sits about 32 units above the count, not on it (the first try overlapped the number; user, Dec 6). The stack is drawn
at `ElementScale()` of its size like the count: its own scale (`+236..+244`, also its lift above its point) is set
to the built value times that scale (z is not a depth for this layer: dividing the position by the scale moved it).

**The test.** The same switch logs `coinhud` lines (each screen's stacks with where they land, and every count
slot's value). `Launcher/Test-CoinMatrix.ps1` checks per screen: the count shows its racer's coins; its own stack
is drawn while it has coins, in its own part of the frame, lower half, outer side; none at 0 coins; no other
screen's stack in its part; the stacks' median size is the 4-player one times the element scale. 4 players PASS
(unchanged), 8 players PASS after the fix (FAIL before); the user approved it in play (Dec 6). `-MenuPlayers 6`
runs the 3×2 grid (not run yet).

Not checked (needs ears or a longer run): Lakitu on screens 5–8 (no respawn was caught on them); item sounds and warnings on screens 5–8 by ear; POW and Lightning in
battle (none came up in the runs); whether players 5–8's end-of-battle pose (gap 1's fix) looks right.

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

- ~~The players 5–8 picks round skips battle~~ (plan of Dec 1). Done instead without a round: players 5–8 pick on
  the shared character, team, vehicle and drift pages, as in VS ([15](15-player-picks.md); the vehicle and drift
  pages are the multiplayer ones, 129 and 130, see the correction above).
- ~~Team pick for 5–8: a bank-1 `MultiTeamSelect` round~~. Done on the shared team page (Part 4b, above).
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
5. ~~Players 5–8 have no battle picks round and no team pick~~: done on the shared pages (Dec 3; one picks store,
   Dec 5).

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
4. ~~Teams for 5–8~~: done on the shared team page.
5. ~~Battle picks round~~: done on the shared pages, no round.
6. **3×2 / TV:** check arena `CAME` shots; battle TV director.
7. Polish: result music for 8, AI per-team count, item-frame colours.

## M17: a team marker with no item (parked Dec 11, 2026, not reproduced)

User report, 12-player Coin Runners, Dec 11, 2026: a red team marker (the translucent dome the game draws around a
team's item) hanging in the air in front of player 1's kart with nothing inside it. Screenshots in the conductor's
session notes: `pick-cards\coin12-ring-without-item.png`, `coin12-ring-zoom.png`.

What is known:
- The blue markers in the same frame are fine: each has a banana inside and is cut by the ground. The red one is a
  full circle in the air, so its item was airborne (thrown or about to burst).
- The log has one `arithmetic.h:627 Warning` from `nw4r::ef::Effect::SetRootMtx` under `Item::ObjBomb::OnKill` a few
  seconds before the screenshot: a Bob-omb was being removed. The same warning is in 16 older 8-player logs of the
  playtest build, so it is not new with 12 screens and may be harmless.
- The mod has no code for the team markers (`items.part.h` covers POW blocks, Bloopers and ink only): the marker
  is the game's own effect.
- One 30-minute try: a 75 s automatic 12-player Coin Runners run (check case C12) with 40 saved frames. Nothing
  found, but the run was on Delfino Pier, whose floor is orange; a pixel search for an orange marker can't tell
  there.

Next, if it is picked up again: a run on a course that isn't orange (Funky Stadium), with Bob-ombs forced as the
item, a frame saved every few steps after each `ObjBomb::OnKill`; or more F12 screenshots from play, with a note
whether a Bob-omb had just gone off and whether the marker stays put or moves.
