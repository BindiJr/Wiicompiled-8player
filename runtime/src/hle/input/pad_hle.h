#pragma once

// The controller layer's functions that other files call (defined in hle/input/pad.cpp, pad_health.cpp and
// trigger_feel.cpp). Include this instead of re-declaring a prototype by hand: a hand-written copy that drifts
// from the definition is not caught by the compiler (docs/8-player/44-technical-audit.md E1, doc 79 A4).
//
// "extra" is a player past the game's four: 0 = player 5 ... kExtraLocals - 1 = player 12.

#include <cstdint>

#include <SDL3/SDL_gamepad.h>
#include <dolphin/pad.h>

extern "C" {

// Vibration (F10 setting). Off stops every motor.
bool PAD_HLE_RumbleEnabled();
void PAD_HLE_SetRumbleEnabled(bool enabled);
// Stops every extra player's controller left rumbling (vibration switched off, race over, shutdown).
void PAD_HLE_StopExtraMotors();

// Hides A on a port for the next reads (a press already used by a menu).
void PAD_HLE_MaskAButton(uint32_t port, uint32_t reads);

// Test and solo-testing inputs.
bool PAD_HLE_TestPadsActive();     // MKW_TEST_PADS virtual controllers
bool PAD_HLE_TestPadsUnplug();
int32_t PAD_HLE_TestPortPad(uint32_t port);
bool PAD_HLE_SoloTesting();        // F10's solo testing, as in effect this run (the CPU drives the other players)
bool PAD_HLE_SoloTestingSetting(); // as set now (a race keeps its own)
int32_t PAD_HLE_SoloPlayer();      // MKW_SOLO_PLAYER: the player a solo tester races as
void PAD_HLE_SoloPress(uint32_t slot, uint16_t buttons, uint32_t reads);
void PAD_HLE_NoteRaceTick();

void PAD_HLE_TradePorts(uint32_t from, uint32_t to);

// Extra players' controllers.
bool PAD_HLE_ExtraStatus(uint32_t extra, PADStatus* status); // false (status err set) when no pad is there
int32_t PAD_HLE_WriteExtraStatus(uint32_t extra, uint32_t guestStatus);
void PAD_HLE_SetExtraPadChoice(uint32_t extra, int32_t choice); // a swap, as F10
int32_t PAD_HLE_GetExtraPadIndex(uint32_t extra);
bool PAD_HLE_ControllerAHeld(uint32_t index);

} // extern "C"

// C++ linkage (they take or return SDL types).
SDL_GamepadButton PAD_HLE_LabelFaceButton(SDL_Gamepad* gamepad, uint16_t padButton);
bool PAD_HLE_IsGameCubePad(SDL_Gamepad* gamepad); // GameCube adapter or NSO GameCube pad (trigger_feel.cpp)
void PAD_HLE_TriggerFeel(PADStatus* statuses);    // trigger_feel.cpp

// Connection log and wireless-friendly traffic (pad_health.cpp; MKW_PAD_HEALTH, MKW_PAD_WIRELESS_FRIENDLY).
void PAD_HLE_HealthOnRead(const PADStatus* statuses);
void PAD_HLE_SetHealthMeasuring(bool on);
bool PAD_HLE_HealthMeasuring();
void PAD_HLE_SetWirelessFriendly(bool on);
bool PAD_HLE_WirelessFriendly();
