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

// The controller id whose bar in the white set is player <player>'s grid.
// Players 9-12 have no bar of their own in that set: they show player 8's (the 4x3 icon of a 9-12 game is drawn
// from the same glyph, menu_texts.part.h).
uint32_t GridIconId(uint32_t player) {
    player = std::min(player, kEightLocals - 1);
    return player < 4 ? (((player + 1u) << 8) | 0x11u) : (((player - 3u) << 8) | 0x24u);
}

int32_t ConnectBoxPlayer(uint32_t control) {
    if (g_connect.extras == 0 || !IsGuestPointer(g_connect.page)) {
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
void EightViewMenuAfterPadIcon(CpuContext* ctx, uint32_t control) {
    if (g_settingGridIcon) {
        return;
    }
    const int32_t player = ConnectBoxPlayer(control);
    if (player < 0 || EightViewIndicatorGrids(ctx, control) == 0) {
        return;
    }
    const CpuContext saved = *ctx;
    const uint32_t info = ((ctx->gpr[1] - 0x400u) & ~0xFu);
    ctx->gpr[1] = info - 0x100u;
    ctx->gpr[3] = info;
    MKW_GUEST_FUNC(805CD94C)(ctx); // Text::Info::__ct
    Memory::Write32(info + kTextInfoSlot, EightViewPads::kBorrowedSlot);
    Memory::Write8(info + kTextInfoFlag, Memory::Read8(control + kPadControlFlag));
    // The escape 0x14 picks its bar from SectionPad slot <info slot>'s id while the message is set
    // (Text::PaneHandler::SetMessage, USA 0x805C1B10), so slot 4 holds this player's id just now.
    PointSlot4AtGrid(static_cast<uint32_t>(player));
    ctx->gpr[3] = control;
    ctx->gpr[4] = 9502;
    ctx->gpr[5] = info;
    g_settingGridIcon = true;
    MKW_GUEST_NEXT(8063DDB4)(ctx); // LayoutUIControl::SetMessage
    g_settingGridIcon = false;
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
