# 26. CPU character and vehicle picks with 5-8 players

**Question:** in a 5-8 player VS race, can a CPU get the same character as one of players 5-8? The base game never gives a CPU a character a player picked.

**Answer:** yes, before this fix. The game's CPU picker only knew about players 1-4. Runtime: [`eight_view_cpu_picks.cpp`](../../runtime/src/hle/eight_view_cpu_picks.cpp), called from [`eight_view_picks.cpp`](../../runtime/src/hle/eight_view_picks.cpp). The fix is always on. Its switch, `MKW_EIGHT_VIEW_CPU_PICKS`, was removed in switch cleanup round 2.

## How the game picks the CPUs

Both pickers run at menu time and write into Racedata's menu scenario (`+0xC10`, 12 racers of 240 bytes from `+0xC18`). `Racedata::InitRace` (PAL `0x805302C4`) later copies the menu scenario into the race scenario. CPUs keep their picks for every race of the cup.

- **Characters:** `Pages::CharacterSelect::8083ec28` (PAL `0x8083EC28`, USA `0x808241C8`). It is called from `CharacterSelect::OnButtonDriverClick` and `808243BC` once every menu player has a character. [V]
  - `n` = the menu player count (SectionParams `+292`, read through the inlined leaf `0x8083B9B0`). `total` = `GetActiveRacedataPlayers` (USA `0x8083B8B4`), which counts the menu racers whose type is not 5 (none). That is 12 in VS.
  - It counts racers `0..n-1` per weight class with `GetCharacterWeightClass` (USA `0x80809F90`) and keeps their characters in a list.
  - For each racer `n..total-1`, it draws `Random % 24` until the character:
    - is unlocked (`IsCharacterUnlocked`, USA `0x8080A274`)
    - has a weight class below its cap, `(total + total % 3) / 3` (4 for 12 racers)
    - is not the character of any earlier racer, players and CPUs already picked alike.
  - So all 12 racers have different characters, as far as the picker knows who the players are. The draw always ends: the caps add up to 12, and each class has at least as many unlocked characters as it has room.
- **Vehicles:** `Pages::KartSelect::8084745c` (PAL `0x8084745C`, USA `0x8082A584`). It is called from `KartSelect::OnButtonClick`, `8082A6B8` and `MultiKartSelect::OnUpDownClick` once every player has a vehicle. [V]
  - For each racer from `n` whose type is CPU (1), it picks a random vehicle of its character's weight class.
  - In the VS sections (ids 72-74, 84), it follows the karts/bikes setting (SectionParams `+116`). Elsewhere it allows both.

Neither picker reads its `this`. Both use only SectionMgr's SectionParams count and the global Racedata.

## What went wrong with players 5-8

The 5-8 Players modes run the menus with a count of 4 (see [15](15-player-picks.md)). So:

1. Players 1-4 finish their characters. The picker fills racers 4..11 with CPUs, avoiding players 1-4's characters and each other.
2. Players 5-N pick, either in their own round (bank 1) or on the shared pages. Their picks are written over racers 4..N-1: `WritePicksToMenuScenario`, after the round, after the shared pages, and again before each `InitRace`. Those racers are still CPU type at this point. They become local players when the race is built ([20](20-local-parity.md)).
3. The CPUs left in racers N..11 were picked without knowing players 5-N's characters. Any of them can have one. With 8 players, each of players 5-8's characters is one of the 20 that players 1-4 didn't take, and each of the 4 remaining CPUs has one of those 20 too. So a duplicate is likely in most races.
   - The weight classes are uneven for the same reason. The caps were applied to players 1-4 plus CPUs that were later replaced.
   - Bank 1's own round also calls the picker, with a count of N-4. But it writes into the bank-1 copy of the menu scenario, which is thrown away when bank 0 comes back.

## The fix

The idea is to give the game consistent data and let its own code run. Once players 5-N's picks are in the menu scenario, `EightViewCpuPicksAfterExtraPicks` checks whether any CPU racer N..11 has the character of a racer 0..N-1. If one does:

1. It sets SectionParams' count to N, the real number of players.
2. It calls the game's character picker, then its vehicle picker. The vehicles must be picked again because they depend on the new characters' weight classes.
3. It sets the count back to 4.

The CPUs then avoid every player's character, with weight classes even over all 12 racers, exactly as the game does for 4 players. It runs only at menu time, while the menu section is current, so the vehicle picker sees the karts/bikes setting. It runs in VS, team VS and offline battle (until Dec 5, 2026 only in VS without teams, so in team VS and battle a CPU could keep a player 5–8's character). In team VS and battle it also runs when the team page records players 5–8's characters. It runs:

- at the end of players 5-8's own round (`FinishRound`)
- when the shared pages record their picks (`EightViewPicksSetShared`)

It doesn't run at `InitRace`: the CPUs keep their characters across a cup's races, as in the base game. If nothing clashes, nothing changes. The log shows both lines:

```
[eight-view] cpu picks: CPU has a player's character (racers 1-12 character/vehicle): ...
[eight-view] cpu picks: picked again with the player count (racers 1-12 character/vehicle): ...
```

If players 1-4 later change characters, the picker runs again with a count of 4 and clashes can come back. The fix then runs again when players 5-8's picks are written after the drift select.

## Test (Dec 2, 2026)

Setup: 8 players, through the menus with virtual pads (`MKW_TEST_PADS`, shared pages), Luigi Circuit, in a window. Each entry below is character/vehicle for racers 1-12.

| Run | Players 1-8 | CPUs 9-12 before | CPUs 9-12 after |
| --- | --- | --- | --- |
| 1 | 0 9 2 16 10 6 1 3 | 11 7 **1** **6** | 7 8 11 14 |
| 2 | same | 7 **10** 8 **6** | 7 11 8 14 |

- In both runs, the CPUs the game picked with a count of 4 had players 5-8's characters (shown in bold). For example, Yoshi (10) and Baby Mario (6) each appeared twice.
- After the re-pick, all 12 characters are different.
- The race then built and ran normally: 8 screens, racers 5-8 local, 60 fps, no errors in the log.
- Not tested: a 5-7 player race, and players 5-8's own round (bank 1) rather than the shared pages. The same function runs in both cases.
