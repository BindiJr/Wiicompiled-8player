#pragma once

// A newer release of the product, as the launcher found it (Launcher/WiiCompiled.Setup.Windows/UpdateCheck.cs):
// the launcher asks GitHub before starting the game and, when its latest release is newer, passes its
// version and download page in WIICOMPILED_UPDATE_AVAILABLE and WIICOMPILED_UPDATE_URL. The game shows it
// in its own UI, never in a Windows dialog:
// - a toast in the bottom-right corner, in the style of the problem-report notice: once per new version,
//   on the title screen or in the menus (never in a race, never over the startup screen), for about seven
//   seconds, fading out by itself, taking no input;
// - an "Update <version>" item in the F10 bar, the one place to act on it: it opens the download page.
// A game started any other way (dev builds, a test folder) never gets the variables and shows nothing.
namespace UpdateNotice {

// The newer version ("0.9.6-8p.2"), or nullptr when there is none.
const char* AvailableVersion();

// Game thread, every RaceScene::OnCalc: a race is running, so no toast now.
void NoteRaceTick() noexcept;

// Every frame, after the overlay's other notices. startupDone: the startup screen has gone.
void DrawToast(bool startupDone);

// In the F10 bar: an item that opens the download page.
void DrawMenuItem();

} // namespace UpdateNotice
