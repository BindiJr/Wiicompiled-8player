// Part of eight_view_menu.cpp: the connect screen's player grids.
// Included once from eight_view_menu.cpp, in order, so it is compiled in that file (one translation
// unit, as before the split on Dec 3, 2026). Not a standalone header: don't include it anywhere else.
// Shared state and helpers are in eight_view_menu.cpp above the includes.

// ---- The 4x2 player grid in each connect box -------------------------------------------------------
// A box's controller icon is message 9502 (PadControl::UpdateFromParams -> LayoutUIControl::
// SetMessage with a Text::Info holding the box's player at +120): its escape 0x14 is drawn, at each
// draw, as a character of the indicator font: colour set 0xF108 + 8 * slot, bar from SectionPad
// slot <slot>'s controller id (0-3 Wii Remote channel, 4-7 GameCube channel). eight_view_mode.cpp
// turns the white set (slot 4, codes 0xF128-0xF12F) into the 4x2 grids of players 1-8, as on the
// reconnect screen. So in a 5-8 player game each box's icon is set again with slot 4, and slot 4's id
// made, just for that, the one whose bar is that box's player (slot 4 is the extra controller's, not
// used by a local multiplayer menu); it is put back when the section ends.
uint16_t EightViewIndicatorGrids(CpuContext* ctx, uint32_t control); // eight_view_mode.cpp
namespace {
constexpr uint32_t kTextInfoSize = 0xD0;
constexpr uint32_t kTextInfoSlot = 120;
constexpr uint32_t kTextInfoFlag = 192;
constexpr uint32_t kPadControlFlag = 380;
bool g_slot4Saved = false;
uint32_t g_slot4SavedId = 0;
bool g_settingGridIcon = false;

// The controller id whose bar in the white set is player <player>'s grid (players 1-8).
uint32_t GridIconId(uint32_t player) {
    player = std::min(player, kEightLocals - 1);
    return player < 4 ? (((player + 1u) << 8) | 0x11u) : (((player - 3u) << 8) | 0x24u);
}
// Players 9-12's grids are in bars of players 1 and 2's sets (reconnect.part.h kTwelveGridGlyphs): the SectionPad slot
// whose set it is and the GameCube controller id whose bar it is (player 1's Wii Remote lights 2-4, player 2's GameCube light 1).
struct GridIcon {
    uint32_t slot, id;
};
// (Square icons, the default: player 1's GameCube lights 2-4; with MKW_LIGHT_ICONS=round its Wii Remote lights 2-4.)
GridIcon TwelveGridIcon(uint32_t k) {
    static const bool s_round = [] {
        const char* v = EnvSwitches::Get("MKW_LIGHT_ICONS");
        return v != nullptr && std::strcmp(v, "round") == 0;
    }();
    if (k % 4 == 3) {
        return {1, 0x124};
    }
    return {0, ((2u + k % 4) << 8) | (s_round ? 0x11u : 0x24u)};
}

int32_t ConnectBoxPlayer(uint32_t control) {
    if (!IsGuestPointer(g_connect.page)) { // (2-4 player games too: players 1-4's boxes get their light-pattern icon, M14)
        return -1;
    }
    for (uint32_t k = 0; k < kNativeLocals; ++k) {
        if (control == g_connect.page + kRegisteredBoxes + k * kPadControlSize) {
            return static_cast<int32_t>(k);
        }
    }
    for (uint32_t i = 0; i < g_connect.extras; ++i) {
        if (control == g_connect.box[i]) {
            return static_cast<int32_t>(kNativeLocals + i);
        }
    }
    return -1;
}

void PointSlot4AtGrid(uint32_t player) {
    const mkw::SectionMgr mgr = mkw::SectionMgr::Get();
    if (!mgr.Valid()) {
        return;
    }
    if (!g_slot4Saved) {
        g_slot4Saved = true;
        g_slot4SavedId = mgr.PadSlotId(EightViewPads::kBorrowedSlot).Get();
    }
    mgr.PadSlotId(EightViewPads::kBorrowedSlot).Set(GridIconId(player));
}
} // namespace

// After LayoutUIControl::SetMessage(box, 9502, info) (eight_view_mode.cpp): set again with slot 4.
void SetGridIcon(CpuContext* ctx, uint32_t control, uint32_t player, bool lendSlot4 = false);
void EightViewMenuAfterPadIcon(CpuContext* ctx, uint32_t control) {
    if (g_settingGridIcon) {
        return;
    }
    const int32_t player = ConnectBoxPlayer(control);
    if (player < 0 || EightViewIndicatorGrids(ctx, control) == 0) {
        return;
    }
    SetGridIcon(ctx, control, static_cast<uint32_t>(player));
}

// A reconnect window (eight_view_mode.cpp, any player 1-12, in menus and races): their icon, set as on the connect
// boxes, with SectionPad slot 4's id lent for the call only (a race's slot 4 is a pad 5-8's).
void EightViewSetReconnectGridIcon(CpuContext* ctx, uint32_t control, uint32_t player) {
    if (!g_settingGridIcon && player < kMaxLocals && EightViewIndicatorGrids(ctx, control) != 0) {
        SetGridIcon(ctx, control, player, true);
    }
}

// Message 9502 set again on a box with player's grid: players 1-8 through slot 4 (the white set), players 9-12
// through slot 0 or 1 (TwelveGridIcon), whose id is theirs just for the call.
void SetGridIcon(CpuContext* ctx, uint32_t control, uint32_t player, bool lendSlot4) {
    const CpuContext saved = *ctx;
    const uint32_t info = ((ctx->gpr[1] - 0x400u) & ~0xFu);
    ctx->gpr[1] = info - 0x100u;
    ctx->gpr[3] = info;
    MKW_GUEST_FUNC(805CD94C)(ctx); // Text::Info::__ct
    const bool twelve = player >= kEightLocals;
    const GridIcon icon = twelve ? TwelveGridIcon(player - kEightLocals) : GridIcon{EightViewPads::kBorrowedSlot, GridIconId(player)};
    Memory::Write32(info + kTextInfoSlot, icon.slot);
    Memory::Write8(info + kTextInfoFlag, Memory::Read8(control + kPadControlFlag));
    // The escape 0x14 picks its bar from SectionPad slot <info slot>'s id while the message is set
    // (Text::PaneHandler::SetMessage, USA 0x805C1B10), so that slot holds this player's id just now.
    const mkw::SectionMgr mgr = mkw::SectionMgr::Get();
    std::optional<mkw::ScopedGuestWrite<uint32_t>> lent; // (players 9-12: slot 0 or 1's id, for the call only)
    if ((twelve || lendSlot4) && mgr.Valid()) {
        lent.emplace(mgr.PadSlotId(icon.slot), icon.id);
    } else if (!twelve) {
        PointSlot4AtGrid(player);
    }
    ctx->gpr[3] = control;
    ctx->gpr[4] = 9502;
    ctx->gpr[5] = info;
    g_settingGridIcon = true;
    MKW_GUEST_NEXT(8063DDB4)(ctx); // LayoutUIControl::SetMessage
    g_settingGridIcon = false;
    lent.reset();
    *ctx = saved;
}

void EightViewMenuForgetCharacterMarks(); // below: the section's pages go, and their marks
void EightViewMenuForgetSelectPages();    // below: likewise, players 5-8's state on the select pages
// SectionMgr::ExitSection (eight_view_picks.cpp's hook): slot 4's id back.
void EightViewMenuSectionExit() {
    if (g_slot4Saved) {
        const mkw::SectionMgr mgr = mkw::SectionMgr::Get();
        if (mgr.Valid()) {
            mgr.PadSlotId(EightViewPads::kBorrowedSlot).Set(g_slot4SavedId);
        }
        g_slot4Saved = false;
    }
    g_connect = {};
    EightViewMenuForgetCharacterMarks();
    EightViewMenuForgetSelectPages();
}

int32_t ConnectBoxPlayerOf(uint32_t control) { return ConnectBoxPlayer(control); }
void PointSlot4AtGridFor(int32_t player) { PointSlot4AtGrid(static_cast<uint32_t>(player)); }

// LayoutUIControl::Draw(control, pass) (eight_view_mode.cpp's hook, before the game's): nothing to do
// for now (kept for draw-time changes to the connect boxes).
void EightViewMenuBeforeControlDraw(uint32_t control) {
    (void)control;
}
void EightViewMenuAfterControlDraw(uint32_t control) {
    (void)control;
}
