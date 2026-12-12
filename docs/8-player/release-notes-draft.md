# Release notes, draft for the next release

**Draft, not published.** Written Dec 11, 2026 against `eight-player-split-screen` at `0021545`. It covers
everything since the last published release, v0.9.6-8p.4 (Dec 8, 2026). Version: **0.9.7-12p.1**. It
replaces v0.9.7-8p.1, published earlier the same day under the old name "WiiCompiled 8P"; the game is the same.

---

## WiiCompiled 12-Player 0.9.7-12p.1: 12 players

The last release stopped at 8 players. This one goes to 12, which is every kart the game has.

**New name.** The mod is now called WiiCompiled 12-Player (it was "WiiCompiled 8P"), and version numbers end in
`-12p.N` instead of `-8p.N`. Installing over an older version keeps your settings and saves: the setup moves
the install folder and the data folder (settings, saves, logs, screenshots) from their `WiiCompiled8P` names to
`WiiCompiled12P`, and replaces the old "WiiCompiled 8P" shortcuts and Apps & Features entry with new-named ones.
Close the game before running the setup.

### New

- **9 to 12 players.** The multiplayer menu has a "9-12 Players" button next to "5-8 Players". 9 players get a
  3x3 grid; 10 to 12 get 4x3. With 10 or 11 players the spare screens are TV screens.
- **VS races, Balloon Battle and Coin Runners all work with up to 12.** Every screen has its own place, lap, item
  box, name tags, sound and Lakitu, and in Coin Runners its own coin stack.
- **New pick pages.** Everyone chooses character, vehicle and drift type at the same time, each on their own card,
  and the pages keep the same layout from one to the next, with vehicle names at full size. Classic and Modern
  controls sit side by side on the drift page.
- **Player colours for all 12**, on the connect page, the pick cards and the results rows. In team battles,
  players 5 to 12's karts now show their team colour in the menus (they were always red).
- **Teams with up to 12 players**, in races and battles: team select and the team confirmation page work at 12,
  and "Check Teams" lists every player.
- **F12 takes a screenshot** (saved to `%LOCALAPPDATA%\WiiCompiled12P\Screenshots`).
- **The F10 bar is reorganised** into Picture, Frame rate, Players, Controllers and Audio.
- **Split-screen frame rate "Auto"** (60 fps while your PC keeps up, otherwise 30 smoothed to 60) is now the
  default for every split-screen race, not only 5 players and up.
- **Race HUD size** setting (85 to 140%) under F10 > Players.
- **Picture options**, all optional, with the game's own look as the default: smoother shading on karts and
  drivers, smooth shadows, shadows that fade with distance, glow styles, "Racers at night" to make karts easier
  to see on dark courses, and "Texture detail: Sharp" for crisper close-up textures and less grain in gradients.
- Controllers that drop out mid-race get a reconnect cell for players 9 to 12 too, and rumble reaches players 9
  to 12's own controllers.

### Fixed

- **TV screen camera:** after a blue shell it used to stay on the shell shot; it now goes back to the race. Blue
  and red shell shots follow the kart the shell is actually after.
- **Blooper ink** covers the same share of each small screen as it does in a 4-player race (it was too small).
- **Battle and Coin Runners HUD:** the +1 / -1 pop-up now has its box and stays inside its own screen, beside the
  count, and the count at the top of the middle screens with 6 screens is full size again.
- No black frame when the game changes between 60 and 30 fps.

### Faster

- Each screen now draws only what is inside its own view (the game's own check let through about a fifth more).
  About 0.3 ms a frame less at 8 screens and 0.4 to 0.65 ms at 12, with identical pictures.
- Two drawing speed-ups that the playtest builds had been running with are now on for everyone: unchanged
  geometry is reused from one frame to the next, and unchanged display lists are recognised without re-reading
  them. A plain install now runs the same way as the builds played at the events.
- Faster number handling in the translated game code, with identical results.
- A retrained build profile.
- Based on upstream WiiCompiled 0.9.7.

### Good to know

- Grand Prix and Time Trials are 1 player and online is 1 to 2 players on one PC, as in the original game. The
  extra players are for VS races, Balloon Battle and Coin Runners.

### Known issues

- 12-player Coin Runners can sometimes show a stray team marker. Teams with 9 to 12 players are new and little
  played.
- Windows only. Retro Rewind is untested. GameCube adapters and Wii Remotes are untested beyond 4 players.
- Rumble for players 9 to 12 has not been tried on real controllers yet.

### Installing

Run `WiiCompiled12P-Setup.exe` and choose your own Mario Kart Wii disc image. Windows may warn that the setup is
unsigned. The game is built on your PC from your disc; nothing from the game is in the download. It installs
beside an ordinary WiiCompiled and does not touch it.

If you installed v0.9.7-8p.1 earlier today, the game will not tell you about this one (it has the same release
number); run the new setup to get the new name. Nothing else differs.

---

## Before publishing (for the maintainer, delete this section)

- The tag must be `v0.9.7-12p.1`, equal to `<Version>` in `Launcher/Directory.Build.props` (set on
  `w/rebrand-12p`); the release workflow refuses a tag that does not match.
- If the upstream merge (U2) lands first, add a line for it.
- Not checked: an upgrade over an installed v0.9.6-8p.4 or v0.9.7-8p.1 (the move to the new folders; see the
  Mark upgrade test in the hand-off); PAL and NTSC-J installs.
- After publishing, update the front page's "published release is older than this page" line.
