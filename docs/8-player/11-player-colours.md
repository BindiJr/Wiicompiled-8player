# 11. Player colours: where each one comes from

Every place a player's colour is drawn, so a colour change can be made everywhere at once.

## The colours

| Player | Colour | Where it's defined |
|---|---|---|
| 1 | yellow | the game's table, USA `0x8088FD18` (StaticR), 24 bytes per entry: two s16 RGBA colours (A, B) + 8 bytes |
| 2 | blue | same |
| 3 | pink (red to magenta) | same |
| 4 | green | same |
| 5 | purple | `eight_view_mode.cpp`: `kColours` in `ControlManipulator_GetHudSlotIdColor_805f0440` |
| 6 | brown | same |
| 7 | teal | same |
| 8 | silver | same |

The game's values (A / B):

| Player | A | B |
|---|---|---|
| 1 | 255, 255, 0 | 210, 170, 0 |
| 2 | 0, 111, 255 | 19, 229, 255 |
| 3 | 255, 0, 0 | 255, 79, 255 |
| 4 | 0, 186, 0 | 76, 255, 130 |
| (other slots) | the table's default entry | |

**Players 5–8 have their colours in one place:** `kExtraHudColours` (`divider.part.h`: GetHudSlotIdColor, two colours each). The results-row recolouring (`Retint`, `wipe.part.h`) and the menus (`EightViewSlotColours`) read it directly (the separate `kSlotRgb` copy was removed Dec 5, 2026).

## 1. Through `ControlManipulator::GetHudSlotIdColor` (PAL `0x805F0440`, USA `0x805D596C`)

The game's own colour lookup. The 8-view hook answers slots 4–7 with `kColours`; slots 0–3 go to the game's table. Callers in the game (USA addresses):

| Caller | What it colours | 8-view handling |
|---|---|---|
| `CtrlRaceNameBalloon::UpdateInfo` `0x807E5A1C` | name balloons over karts | spectated racers coloured by their screen (`g_colourSlotOverride`, `CtrlRaceNameBalloon_UpdateInfo_807f0044`) |
| `CtrlRace2DMapCharacter::InitSelf` `0x807E1620` | minimap icon colour | racers 5–8 read as local for the call (`CtrlRace2DMapCharacter_CalculatePosition_807eb3cc`), colour from their screen |
| `CtrlRaceBase::HudSlotColorEnable` `0x807E2674` | per-screen HUD parts (lap, position, item box...) | screens 4–7 get slots 4–7 |
| `CharaName::InitSelf` `0x8082463C`, `MiiName::InitSelf` `0x8082C3AC`, `MachineAbility::InitSelf` `0x8083FE6C` | menu name tags, stats | menus: players 1–4 only |
| `CtrlMenuCharacterSelect::ButtonDriver::SetButtonColours` `0x807DE0A0`, `CtrlMenuCourseSelectCupSub::OnUpdate` `0x807DE7D4`, `CtrlMenuBattleStageSelectCupSub::OnUpdate` `0x8083D41C` | menu cursors and buttons | menus: players 1–4 only |
| `GetHudSlotIdColorSingle` (USA `0x805D5A04`) callers: `PushButton`, `NumericEditBox`, `RadioButtonControl`, `SheetSelectButton`, `TabControl::OptionButton`, `UpDownControl` | menu controls, by the player using them | menus: players 1–4 only |

Changing `kColours` changes all of the race ones at once.

## 2. Layout animations (colours baked into the game's files)

| What | Where | 8-view handling |
|---|---|---|
| Results rows | `result/anim/position_12players_{1..4}p_color.brlan` (Race.szs). Note: these are *not* the HUD table: P1 is orange (255,100,0 / 255,180,0) | rows of players 5–8 run a player 1-4 animation, then every highlight colour is recoloured with `kExtraHudColours` (`RecolourField`, `Retint`) |
| Results rows, team colours | `position_12players_{blue,red}_team_color.brlan` | unchanged |
| Reconnect window frame | `pad_recognize/anim/common_w055_message_connect_{yellow,blue,red,green,white}.brlan` | see 3 |

## 3. The reconnect screen's controller icon (`indicator_font.brfnt`, Font.szs)

The icon is a font character (message 9502, escape `0x14`, in the text pane `text_set_p`). The font holds `???`, a plain bar, and five colour sets (orange, blue, salmon, lime, white) of 4 Wii Remote and 4 GameCube bars. These are close to, but not the same as, the HUD colours.

In 8-player races the icon is replaced by a 4×2 grid (players 1–4 on top, 5–8 below) recoloured from the player-1 icon with the GetHudSlotIdColor colours, so it follows changes to section 1 automatically.

## Checklist for a colour change

1. Players 1–4: the game's table (USA `0x8088FD18`), or answer slots 0–3 in the GetHudSlotIdColor hook too.
2. Players 5–8: `kExtraHudColours` in `divider.part.h` (one table since Dec 5, 2026).
3. Results rows of players 1–4 use their own brlan colours (section 2); they'd need the same recolouring as players 5–8 to follow a change.
4. The reconnect grid follows GetHudSlotIdColor; no separate change.
5. Check in game: name balloons, minimap, the HUD of each screen, the results, the reconnect screen.
