// Part of eight_view_mode.cpp: pads 5-8.
// Included once from eight_view_mode.cpp, in order, so it is compiled in that file (one translation
// unit, as before the split on Dec 3, 2026). Not a standalone header: don't include it anywhere else.
// Shared state and helpers are in eight_view_mode.cpp above the includes.

// ---- Pads 5-8 drive the spectated racers (MKW_EIGHT_VIEW_PADS=1) --------------------------------
// A racer's kart reads its input from the controller holder in its RaceinfoPlayer (+0x48):
// RaceinfoPlayer::__ct (USA 0x8052F390) points it at one of Input::Manager's 4 real holders for a
// racer with a controller channel, or at an AI holder for a CPU. For each spectated racer an extra
// Input::GCNController (176 bytes, __ct USA 0x8051BB5C) and Input::RealControllerHolder (236 bytes,
// __ct USA 0x8051DC48, SetController USA 0x8051D0E0) are built and put in +0x48, so the kart follows
// pad 5-8 instead of the CPU (which keeps driving its own AI holder, unread).
//
// Per frame, after Input::Manager::Update (USA 0x8051F47C), each extra controller is updated
// (Input::Controller::Update, USA 0x8051A8A0) and then its holder (vtable +0xC, with the manager's
// flag byte +0x4154), as the manager does for its own. GCNController::UpdateImpl skips channels above
// 3 and copies its channel's status from the manager (USA 0x805201B4) into its +0x90, so during the
// update the controller reports channel 0 and that copy is answered with pad 5-8's status.
extern "C" int32_t PAD_HLE_WriteExtraStatus(uint32_t extra, uint32_t guestStatus); // input/pad.cpp
namespace {
struct ExtraPad {
    uint32_t controller = 0;
    uint32_t holder = 0;    // the pad's RealControllerHolder
    uint32_t info = 0;      // the racer's RaceinfoPlayer (+0x48: the holder its kart reads)
    uint32_t aiHolder = 0;  // the racer's own AI holder (Input::Manager +948 + racer * 384)
    uint32_t racer = 0;
    bool finished = false;  // past the line: the CPU drives it from now on, as for players 1-4
    bool onPad = true;      // whose holder +0x48 holds now: the pad's, or the AI's (no pad yet this race)
    bool hadPad = false;    // a pad has been there this race
    bool disconnected = false;   // that pad dropped out (the race was paused for it)
    bool pauseAsked = false;     // paused with the pause menu (no SectionPad slot to borrow)
    uint32_t flagsBeforeCpu = 0; // the kart's flags before it was made a CPU, put back if a pad turns up
};
std::array<ExtraPad, 4> g_extraPads{};
} // namespace

// Players 5-8's extra character voice banks (finish lines) are loaded by the game itself: they are
// local players from the race build on (docs/8-player/20-local-parity.md).

namespace {
std::array<bool, 4> g_extraStartHeld{};    // pad 5-8's Start was down last update
int g_extraPausePending = 0; // updates left for the HUD to pause after a pad 5-8 Start press (expires while paused)
int32_t g_extraPausePad = -1; // the pad 5-8 whose Start press it was
int32_t g_extraPadUpdating = -1; // extra pad whose controller is being updated
uint32_t g_extraPadUpdatingController = 0; // that controller (a race's, or a menu's: eight_view_picks.cpp)
int32_t g_extraPadErr = 0;       // PAD error of the status just copied for it (0 = a pad is there)
// Racers made local players for this race, with the scenario type they had, put back at race end.
std::array<std::pair<uint8_t, uint32_t>, 4> g_madeLocal{};
uint32_t g_madeLocalCount = 0;

uint32_t AiHolderFor(uint32_t racer) {
    return mkw::input::Manager::Get().AiHolder(racer); // 0 when there is no Input::Manager
}

bool PadsForSpectators() {
    // MKW_EIGHT_VIEW_PADS or [eight_player] spectator_pads; a 5-8 player menu pick turns them on too.
    static bool s_kept = false;
    const bool on = RaceSetting(s_kept, EnvOrSetting("MKW_EIGHT_VIEW_PADS", EightPlayerSettingSpectatorPads()));
    return on || g_menuPlayers > 4 || EightViewMenuPlayers() > 4;
}

// How many of the spectated screens get a pad: players 5-N for a menu pick of N, else all four.
uint32_t PadSlotCount() {
    // The menu pick, or the test pick MKW_TEST_MENU_PLAYERS=5..8 (EightViewMenuPlayers answers both).
    const uint32_t players = EightViewMenuPlayers();
    return players > 4 ? players - 4 : 4u;
}
} // namespace

// Whether a racer is driven by one of pads 5-8 (for boot_race.cpp's CPU-driving test modes).
bool EightViewPadDriven(uint32_t racer) {
    // Test switch: MKW_EIGHT_VIEW_PADS_CPU=1 lets the CPU-driving test modes drive racers 5-8 too
    // (still local players), so items and the like can be checked without pads.
    static const bool s_cpu = std::getenv("MKW_EIGHT_VIEW_PADS_CPU") != nullptr;
    if (!g_state.active || !PadsForSpectators() || s_cpu) {
        return false;
    }
    for (uint32_t i = 0; i < g_state.spectatedCount && i < 4; ++i) {
        if (g_state.spectated[i] == racer && IsGuestPointer(g_extraPads[i].holder)) {
            return true;
        }
    }
    return false;
}

// Whether a pads 5-8 racer is driven by the CPU for now because its pad isn't there (see
// UpdateExtraPadDriver). Its kart is a local player's, so boot_race.cpp's IsCPU hooks report it as
// a CPU for the AI to steer it, as they do for the CPU-driven test modes.
namespace {
// Who drives a pads 5-8 racer, decided each input update from whether its pad is there:
//  - a pad is there: the player, through the pad's holder;
//  - no pad yet this race (F10 "None", a saved pad that isn't connected, fewer pads than players):
//    the racer is a CPU, exactly as the spectated CPUs are without pads mode: the AI holder in
//    +0x48 and the kart's CPU flag (kart status +0x14 bit 0x1, not the local bit 0x2). Nothing is
//    faked per call: the game sees one consistent CPU. If a pad turns up, the player takes over;
//  - the pad dropped out mid-race: as in the base game, the race pauses and the kart waits for its
//    player (no CPU takeover); the pad picks up again when it reconnects.
void UpdateExtraPadDriver(ExtraPad& pad, bool padThere) {
    if (pad.finished || !IsGuestPointer(pad.info) || !IsGuestPointer(pad.aiHolder)) {
        return;
    }
    const mkw::RaceinfoPlayer info(pad.info);
    const mkw::KartStatus kart = mkw::KartObjectManager::Get().Status(pad.racer);
    if (padThere) {
        if (!pad.onPad) {
            pad.onPad = true;
            info.ControllerHolder().Set(pad.holder);
            if (kart.Valid() && pad.flagsBeforeCpu != 0) {
                kart.Flags().Set(pad.flagsBeforeCpu);
            }
            RT_LOGF("eight-view", "pads: a pad turned up for racer %u; the player drives it now%c", pad.racer + 1, 10);
        }
        if (pad.disconnected) {
            RT_LOGF("eight-view", "pads: racer %u's pad is back%c", pad.racer + 1, 10);
        }
        pad.hadPad = true;
        pad.disconnected = false;
        pad.pauseAsked = false;
        return;
    }
    if (pad.hadPad) {
        if (!pad.disconnected) {
            pad.disconnected = true; // the reconnect screen asks for it (EightViewAfterSectionPadUpdate)
            RT_LOGF("eight-view", "pads: racer %u's pad disconnected%c", pad.racer + 1, 10);
        }
        return;
    }
    if (pad.onPad) {
        pad.onPad = false;
        info.ControllerHolder().Set(pad.aiHolder);
        if (kart.Valid()) {
            pad.flagsBeforeCpu = kart.Flags().Get();
            kart.Flags().Set((pad.flagsBeforeCpu & ~mkw::KartStatus::kFlagLocal) | mkw::KartStatus::kFlagCpu);
        }
        RT_LOGF("eight-view", "pads: racer %u has no pad; it races as a CPU%c", pad.racer + 1, 10);
    }
}
} // namespace

// The reconnect screen for pads 5-8.
//
// The base game's "reconnect the controller" screen (Pages::RecognizePad) works from SectionPad, the
// section's list of 5 controller slots (SectionMgr +0x34). Slot i (+4 + i * 16) is {current id,
// new id, status, holder}; +0x58 is a mask of the slots in use, copied each SectionPad::Update from the
// top page's input manager. A slot is fine when its status is 0, its current id isn't 0 and the new id
// (recomputed each update from the holder's controller) equals it. Every frame the page asks
// SectionPad::GetFirstDeactivatedPad for the first slot in the mask that isn't fine; when there is one,
// it pauses the race and asks for that slot's controller until the slot is fine again.
//
// Pads 5-8 never joined in the menus, so they have no slot. A local race uses slots 0-3; slot 4 is
// for the menus' extra controller and isn't in a race page's mask. A pad 5-8 that drops out borrows
// it: after each SectionPad::Update the slot is written as that pad's (its holder, its controller id
// as current id, and as new id only while the pad is there) and its bit added to the mask. The game
// then shows its own reconnect screen for it, and closes it when the pad is back. The slot keeps that
// pad until another pad 5-8 drops out while it's there, and is put back at the end of the race.
namespace {
constexpr uint32_t kSectionPadSlots = 4;      // SectionPad +4: 5 slots of 16 bytes
constexpr uint32_t kSectionPadMask = 0x58;    // slots in use
constexpr uint32_t kBorrowedSlot = 4;
constexpr uint32_t kGcnTypeId = 0x24;         // SectionPad::CalculateID's code for a GameCube controller
int32_t g_slotPad = -1;                       // the pad 5-8 holding the borrowed slot
int32_t g_pauseSlotPad = -1;                  // the pad 5-8 that opened the pause menu (menu player 5)
bool g_pauseMenuSeen = false;                 // its pause menu has been up
uint32_t g_pauseWait = 0;                     // updates waited for it to come up
uint32_t g_slotSectionPad = 0;                // the SectionPad it was borrowed from
std::array<uint32_t, 4> g_slotSaved{};        // the slot as it was

uint32_t BorrowedSlotAddress(uint32_t sectionPad) {
    return sectionPad + kSectionPadSlots + kBorrowedSlot * 16;
}

// The id the borrowed slot carries for pad 5-8 (index 0-3): a GameCube controller's id
// ((channel + 1) << 8 | 0x24, SectionPad::CalculateID) for channel 0-3. The reconnect icon is drawn
// from it: message 9502's escape 0x14 takes the slot's colour set (slots 0-3 player colours, slot 4
// the white set) and, from the id, the bar for that type and channel. With channel 0-3 the white
// GameCube bars 1-4 are picked, which hold players 5-8's grids (MakeIndicatorGrids). (Channel 4-7
// has no bar: "???".) The id is only compared with itself (current and new id of slot 4).
uint32_t ExtraPadControllerId(uint32_t padIndex) {
    return ((1u + padIndex) << 8) | kGcnTypeId;
}

} // namespace

// The pad 5-8 (0-3) holding SectionPad slot 4 (reconnect screen, pause menu), or -1; for
// eight_view_menu.cpp's reconnect window colours.
int32_t EightViewMenuLockPad(); // eight_view_picks.cpp: the same in the menus (a pad 5-8 gone there)
int32_t EightViewBorrowedSlotPad() {
    return g_slotPad >= 0 ? g_slotPad : EightViewMenuLockPad();
}

// Whether an 8-player race is running, for eight_view_picks.cpp (the race's reconnect code above
// takes over from the menus').
bool EightViewRaceActive() {
    return g_state.active;
}

namespace {
void ReturnBorrowedSlot() {
    if (g_slotPad >= 0 && IsGuestPointer(g_slotSectionPad)) {
        const uint32_t slot = BorrowedSlotAddress(g_slotSectionPad);
        for (uint32_t k = 0; k < 4; ++k) {
            Memory::Write32(slot + k * 4, g_slotSaved[k]);
        }
    }
    g_slotPad = -1;
    g_slotSectionPad = 0;
    g_pauseSlotPad = -1;
    g_pauseMenuSeen = false;
    g_pauseWait = 0;
}

// The section's top page (SectionMgr +0 -> Section: +852 page stack, +892 its depth).
uint32_t TopPage() {
    const uint32_t sectionMgr = Memory::Read32(MKW_GADDR(809C1E38));
    const uint32_t section = IsGuestPointer(sectionMgr) ? Memory::Read32(sectionMgr) : 0;
    if (!IsGuestPointer(section)) {
        return 0;
    }
    const uint32_t depth = Memory::Read32(section + 892);
    return depth >= 1 && depth <= 10 ? Memory::Read32(section + 852 + (depth - 1) * 4) : 0;
}
} // namespace


void EightViewAfterSectionPadUpdate(CpuContext* ctx, uint32_t sectionPad) {
    if (!g_state.active || !PadsForSpectators() || !IsGuestPointer(sectionPad)) {
        return;
    }
    const uint32_t slot = BorrowedSlotAddress(sectionPad);
    const bool holderDisconnected = g_slotPad >= 0 && g_extraPads[static_cast<size_t>(g_slotPad)].disconnected;
    if (!holderDisconnected) {
        for (uint32_t i = 0; i < g_extraPads.size(); ++i) {
            ExtraPad& pad = g_extraPads[i];
            if (!pad.disconnected || pad.finished || static_cast<int32_t>(i) == g_slotPad) {
                continue;
            }
            if (g_slotPad < 0) {
                if ((Memory::Read32(sectionPad + kSectionPadMask) & (1u << kBorrowedSlot)) != 0) {
                    // The slot is someone's: fall back to pausing the race.
                    static bool s_logged = false;
                    if (!s_logged) {
                        s_logged = true;
                        RT_LOGF("eight-view", "pads: SectionPad slot %u is in use; pausing instead%c", kBorrowedSlot, 10);
                    }
                    if (!pad.pauseAsked) {
                        pad.pauseAsked = true;
                        g_extraPausePending = 3;
                        g_extraPausePad = -1; // (as player 1: not an earlier Start press's pad)
                    }
                    return;
                }
                for (uint32_t k = 0; k < 4; ++k) {
                    g_slotSaved[k] = Memory::Read32(slot + k * 4);
                }
                g_slotSectionPad = sectionPad;
            }
            g_slotPad = static_cast<int32_t>(i);
            RT_LOGF("eight-view", "pads: racer %u's pad takes SectionPad slot %u for the reconnect screen%c",
                    pad.racer + 1, kBorrowedSlot, 10);
            break;
        }
    }
    // The pause menu from pads 5-8 (RaceHUD_BeforeControlUpdate): the pad that opened it holds the slot
    // while it is up, so it works the menu as menu player 5 (ControlsManipulatorManager reads player
    // i's input from SectionPad slot i's holder). A pad waiting to be reconnected comes first.
    if (g_pauseSlotPad >= 0) {
        const uint32_t top = TopPage();
        if (top != 0 && top != g_hudPage) {
            g_pauseMenuSeen = true;
        } else if (g_pauseMenuSeen || ++g_pauseWait > 120) { // back to the race
            const bool reconnecting = g_slotPad >= 0 && g_extraPads[static_cast<size_t>(g_slotPad)].disconnected;
            if (!reconnecting) {
                ReturnBorrowedSlot();
            }
            g_pauseSlotPad = -1;
            g_pauseMenuSeen = false;
            g_pauseWait = 0;
        }
    }
    if (g_pauseSlotPad >= 0 && (g_slotPad < 0 || !g_extraPads[static_cast<size_t>(g_slotPad)].disconnected)) {
        if (g_slotPad < 0) {
            for (uint32_t k = 0; k < 4; ++k) {
                g_slotSaved[k] = Memory::Read32(slot + k * 4);
            }
            g_slotSectionPad = sectionPad;
        }
        g_slotPad = g_pauseSlotPad;
    }
    if (g_slotPad < 0) {
        return;
    }
    const ExtraPad& pad = g_extraPads[static_cast<size_t>(g_slotPad)];
    const uint32_t id = ExtraPadControllerId(static_cast<uint32_t>(g_slotPad));
    Memory::Write32(slot + 0, id);
    Memory::Write32(slot + 4, pad.disconnected ? 0u : id);
    Memory::Write32(slot + 8, 0);
    Memory::Write32(slot + 12, pad.holder);
    Memory::Write32(sectionPad + kSectionPadMask, Memory::Read32(sectionPad + kSectionPadMask) | (1u << kBorrowedSlot));
}
