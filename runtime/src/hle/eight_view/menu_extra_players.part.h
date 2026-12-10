// Part of eight_view_menu.cpp: what the four select pages (character, vehicle, drift, team) share for
// players 5-8. Included once from eight_view_menu.cpp, in order, so it is compiled in that file (one
// translation unit). Not a standalone header: don't include it anywhere else.
//
// - ReadExtraStep / ExtraMoved / ExtraButtons: one way to read pad 5-8 on every page, with the same rules
//   as the game's cursors for players 1-4: the D-pad if any of it is down, else the stick (pressed past
//   40, held while past 30); a held direction moves on its first update, then every 15; the update a
//   cursor moves, A and B wait, and an A or B held through a move counts only once released; an A or B
//   still down from the page before doesn't count. A pad that isn't there gives no input, and the player's pick stays: the game's own reconnect screen waits for the pad
//   (eight_view_picks.cpp, "A pad 5-8 that goes away in the 8-player menus"), as for players 1-4.
// - ExtraSound: a page sound for player 5+i, as UIControl::PlaySound plays it for player 1+i. The "OK"
//   sound's note goes by the order of picking on the page (PickSoundNote, menu_team_select.part.h).
// - HeldNext: a page's "next page" call held back until players 5-8 have picked; let go only while
//   players 1-4 are still all picked too (one of them can take a pick back while the page waits; the
//   game then asks again once they pick).
// The picks themselves are kept in eight_view_picks.cpp (eight_view_picks.h).
namespace {

struct ExtraSlot {
    bool picked = false;
    bool aHeld = true, bHeld = true;       // last update's A and B (true at first: no press until released)
    bool aLocked = false, bLocked = false; // held through a move: not counted until released
    uint32_t dirBits = 0;                  // direction held: 1 up, 2 down, 4 right, 8 left
    int32_t held = -1;                     // updates a direction has been held (-1 none)
};

struct ExtraStep {
    bool there = false;
    bool a = false, b = false; // down now
    uint32_t dirBits = 0;
    bool tick = false; // a held direction asks for a move this update
};

// Pad 5+i's status this update (mapped, from the frame's read), and whether the pad is there. (A
// controller is never both on ports 1-4 and players 5-8's, eight_view_pads.h.)
bool ExtraPadStatus(uint32_t i, PADStatus& status) {
    status = PADStatus{};
    return PAD_HLE_ExtraStatus(i, &status) && status.err == PAD_ERR_NONE;
}

// Pad 5+i this update. leftRightOnly: a list that only moves left / right (the vehicle select's).
ExtraStep ReadExtraStep(uint32_t i, ExtraSlot& slot, bool leftRightOnly = false) {
    ExtraStep step;
    PADStatus status{};
    step.there = ExtraPadStatus(i, status);
    const uint16_t buttons = step.there ? status.button : 0;
    step.a = (buttons & PAD_BUTTON_A) != 0;
    step.b = (buttons & PAD_BUTTON_B) != 0;
    const uint16_t pad = leftRightOnly ? (PAD_BUTTON_LEFT | PAD_BUTTON_RIGHT)
                                       : (PAD_BUTTON_UP | PAD_BUTTON_DOWN | PAD_BUTTON_LEFT | PAD_BUTTON_RIGHT);
    if (buttons & pad) {
        if (!leftRightOnly) {
            step.dirBits |= (buttons & PAD_BUTTON_UP) ? 1u : (buttons & PAD_BUTTON_DOWN) ? 2u : 0u;
        }
        step.dirBits |= (buttons & PAD_BUTTON_RIGHT) ? 4u : (buttons & PAD_BUTTON_LEFT) ? 8u : 0u;
    } else if (step.there) {
        constexpr int32_t kOn = 40, kHold = 30; // pressed past 40, held while past 30
        const auto past = [&](uint32_t bit) { return (slot.dirBits & bit) != 0 ? kHold : kOn; };
        if (!leftRightOnly) {
            if (status.stickY > past(1u)) step.dirBits |= 1u;
            else if (status.stickY < -past(2u)) step.dirBits |= 2u;
        }
        if (status.stickX > past(4u)) step.dirBits |= 4u;
        else if (status.stickX < -past(8u)) step.dirBits |= 8u;
    }
    if (step.dirBits == 0) {
        slot.held = -1;
    } else {
        slot.held = slot.held < 0 ? 0 : slot.held + 1;
        step.tick = slot.held == 0 || (slot.held >= 15 && slot.held % 15 == 0);
    }
    slot.dirBits = step.dirBits;
    return step;
}

// The page moved player 5+i's cursor this update: A and B held through it wait for their release.
void ExtraMoved(ExtraSlot& slot, const ExtraStep& step) {
    slot.aLocked = slot.aLocked || step.a;
    slot.bLocked = slot.bLocked || step.b;
}

struct ExtraPress {
    bool a = false, b = false;
};
// A and B pressed this update (none the update the cursor moved, or while `blocked`).
ExtraPress ExtraButtons(ExtraSlot& slot, const ExtraStep& step, bool moved, bool blocked = false) {
    ExtraPress press;
    if (!step.a) slot.aLocked = false;
    if (!step.b) slot.bLocked = false;
    if (!moved && !blocked) {
        press.a = step.a && !slot.aHeld && !slot.aLocked;
        press.b = step.b && !slot.bHeld && !slot.bLocked;
    }
    slot.aHeld = step.a;
    slot.bHeld = step.b;
    return press;
}

// A slot as a page shows: nothing picked, A and B counted once released.
void ResetExtraSlot(ExtraSlot& slot) {
    slot = ExtraSlot{};
}

constexpr uint32_t kSoundOk = 8; // SE_UI_BTN_OK: a pick's sound (sequence transposed by its variable 0)
void PickSoundNote(CpuContext* ctx, int32_t gamePlayer, int32_t extra); // menu_team_select.part.h
bool g_extraSoundPlaying = false; // (ExtraSound's own call: not a player 1-4's sound)

// UIControl::PlaySound(control, sound, player) (USA 0x8060C32C): player 5+i's with player 1+i's table.
void ExtraSound(CpuContext* ctx, uint32_t control, uint32_t sound, uint32_t i) {
    if (sound == 0 || sound > 0x1000 || !IsGuestPointer(control)) {
        return;
    }
    const CpuContext saved = *ctx;
    ctx->gpr[3] = control;
    ctx->gpr[4] = sound;
    ctx->gpr[5] = i % kNativeLocals;
    g_extraSoundPlaying = true;
    MKW_GUEST_FUNC(8063D74C)(ctx);
    g_extraSoundPlaying = false;
    *ctx = saved;
    if (sound == kSoundOk) {
        PickSoundNote(ctx, -1, static_cast<int32_t>(i));
    }
}

// ---- A page's way on, held while players 5-8 pick ------------------------------------------------
enum class HeldKind : uint32_t {
    kWithDelay, // Menu::LoadNextPageWithDelayById(page, id, delay)
    kById,      // Menu::LoadNextPageById(page, id, button)
    kSection,   // Menu::ChangeSectionById(page, section, button)
};
struct HeldNext {
    bool holding = false;
    uint32_t page = 0;
    HeldKind kind = HeldKind::kWithDelay;
    uint32_t id = 0, button = 0;
    double delay = 0.0;
};

// Whether players 1-4 have all picked on the page: each menu player's holder in the page's
// ControlsManipulatorManager (Page vtable +112: GetManipulatorManager; holders of 92 bytes from +84)
// has its byte +80 cleared once the player has picked (every select page's OnBackPress reads it:
// cleared takes the pick back, set goes back a page for player 1).
// Bit p set: menu player 1+p has picked on the page (0xFFFFFFFF when the page can't say).
uint32_t GamePickedMask(CpuContext* ctx, uint32_t page) {
    const uint32_t vtable = IsGuestPointer(page) ? Memory::Read32(page) : 0;
    const uint32_t fn = IsGuestPointer(vtable) ? Memory::Read32(vtable + 112) : 0;
    if (!IsGuestPointer(fn)) {
        return 0xFFFFFFFFu;
    }
    const CpuContext saved = *ctx;
    ctx->gpr[3] = page;
    ctx->gpr[12] = fn;
    ctx->ctr = fn;
    InvokeIndirectCpu(fn, ctx);
    const uint32_t cmm = ctx->gpr[3];
    *ctx = saved;
    if (!IsGuestPointer(cmm)) {
        return 0xFFFFFFFFu;
    }
    uint32_t mask = 0;
    for (uint32_t p = 0; p < kNativeLocals; ++p) {
        mask |= (Memory::Read8(cmm + 84 + p * 92 + 80) == 0 ? 1u : 0u) << p;
    }
    return mask;
}

bool GamePlayersPicked(CpuContext* ctx, uint32_t page) {
    const uint32_t mask = GamePickedMask(ctx, page);
    const mkw::SectionParams params = mkw::SectionParams::Get();
    const uint32_t players = params.Valid() ? std::min<uint32_t>(params.MenuPlayerCount().Get(), kNativeLocals) : kNativeLocals;
    const uint32_t all = (1u << players) - 1u;
    return (mask & all) == all;
}

// (Test, MKW_TEST_PADS: logs when players 1-4 become all picked on a page, or stop being so.)
void TestLogGamePicks(CpuContext* ctx, uint32_t page, const char* what) {
    static uint32_t s_page = 0;
    static bool s_picked = false;
    if (!PAD_HLE_TestPadsActive()) {
        return;
    }
    const bool picked = GamePlayersPicked(ctx, page);
    {
        // Each player 1-4's "picked" (holder byte +80 clear) as it changes.
        static uint32_t s_bytes = 0xFFFFFFFFu;
        const uint32_t bytes = GamePickedMask(ctx, page) & 0xFu;
        if (bytes != s_bytes) {
            RT_LOGF("eight-view", "test: %s page: players 1-4 picked %c%c%c%c%c", what, (bytes & 1) ? '1' : '-',
                    (bytes & 2) ? '2' : '-', (bytes & 4) ? '3' : '-', (bytes & 8) ? '4' : '-', 10);
            s_bytes = bytes;
        }
    }
    if (page != s_page || picked != s_picked) {
        if (page == s_page || picked) {
            RT_LOGF("eight-view", "test: players 1-4 %s their %s%c", picked ? "have all picked" : "no longer all picked", what, 10);
        }
        s_page = page;
        s_picked = picked;
    }
}

// The page's call (its arguments in ctx), held.
void HoldNext(HeldNext& held, CpuContext* ctx, HeldKind kind) {
    held.holding = true;
    held.page = ctx->gpr[3];
    held.kind = kind;
    held.id = ctx->gpr[4];
    held.button = ctx->gpr[5];
    held.delay = ctx->fpr[1].d;
}

// Each update of a page with a held call: dropped if a player 1-4 took their pick back (the game calls
// again once they pick); made once players 5-8 have all picked (`extrasDone`). Returns whether it was
// made; `before` runs first (the page's picks recorded).
template <typename Before>
bool UpdateHeldNext(HeldNext& held, CpuContext* ctx, bool extrasDone, const char* what, Before before) {
    if (!held.holding) {
        return false;
    }
    if (!GamePlayersPicked(ctx, held.page)) {
        held.holding = false;
        RT_LOGF("eight-view", "menu: a player 1-4 took back their %s; the page waits for them again%c", what, 10);
        return false;
    }
    if (!extrasDone) {
        return false;
    }
    held.holding = false;
    before();
    const CpuContext saved = *ctx;
    ctx->gpr[3] = held.page;
    ctx->gpr[4] = held.id;
    ctx->gpr[5] = held.button;
    ctx->fpr[1].d = held.delay;
    if (held.kind != HeldKind::kWithDelay && EightViewPicksRoundFromHeld(ctx)) {
        MKW_GUEST_NEXT(80837720)(ctx); // Menu::LoadNextPageById: a 9-12 game's players 9-N pick next
        *ctx = saved;
        RT_LOGF("eight-view", "menu: players 5-%u have picked their %s; players %u-%u next%c", kNativeLocals + ExtraPlayers(), what,
                kEightLocals + 1, EightViewMenuTwelvePlayers(), 10);
        return true;
    }
    switch (held.kind) {
    case HeldKind::kWithDelay:
        MKW_GUEST_NEXT(8083761C)(ctx); // Menu::LoadNextPageWithDelayById, as the page asked
        break;
    case HeldKind::kById:
        MKW_GUEST_NEXT(80837720)(ctx); // Menu::LoadNextPageById
        break;
    case HeldKind::kSection:
        MKW_GUEST_NEXT(80837E40)(ctx); // Menu::ChangeSectionById
        break;
    }
    *ctx = saved;
    RT_LOGF("eight-view", "menu: players 5-%u have picked their %s; on%c", kNativeLocals + ExtraPlayers(), what, 10);
    return true;
}

// Solo testing (input/pad.cpp): once player 1 has picked on a select page, the other players pick, one
// at a time, through their stand-in pads: A where their cursor is (on the character page a move down
// first, so stacked cursors part and no two pick one character). `extraPicked(i)`: player 5+i has.
template <typename ExtraPicked>
void SoloPicks(CpuContext* ctx, uint32_t page, bool moveFirst, ExtraPicked extraPicked) {
    static uint32_t s_page = 0, s_wait = 0;
    static std::array<uint32_t, kMaxLocals> s_presses{};
    if (!PAD_HLE_SoloTesting() || !IsGuestPointer(page)) {
        return;
    }
    if (page != s_page) {
        s_page = page;
        s_wait = 30;
        s_presses = {};
    }
    if (s_wait > 0) {
        --s_wait;
        return;
    }
    const uint32_t mask = GamePickedMask(ctx, page);
    if (mask == 0xFFFFFFFFu || (mask & 1u) == 0) {
        return; // player 1 first
    }
    const mkw::SectionParams params = mkw::SectionParams::Get();
    const uint32_t gamePlayers = params.Valid() ? std::min<uint32_t>(params.MenuPlayerCount().Get(), kNativeLocals) : 1u;
    int32_t slot = -1;
    for (uint32_t p = 1; p < gamePlayers && slot < 0; ++p) {
        if ((mask & (1u << p)) == 0) {
            slot = static_cast<int32_t>(p);
        }
    }
    for (uint32_t i = 0; i < ExtraPlayers() && slot < 0; ++i) {
        if (!extraPicked(i)) {
            slot = static_cast<int32_t>(kNativeLocals + i);
        }
    }
    if (slot < 0) {
        return;
    }
    uint32_t& presses = s_presses[static_cast<uint32_t>(slot)];
    const bool move = moveFirst && presses % 2 == 0;
    PAD_HLE_SoloPress(static_cast<uint32_t>(slot), move ? PAD_BUTTON_DOWN : PAD_BUTTON_A, 6);
    ++presses;
    s_wait = 20;
}

// Solo testing in a round of its own (a 9-12 player game's players 9-N): bank 1's players pick through their stand-in
// pads (player 5+first+i), first to last; none of them is the real controller's.
void SoloRoundPicks(CpuContext* ctx, uint32_t page, bool moveFirst, uint32_t first, uint32_t count) {
    static uint32_t s_page = 0, s_wait = 0;
    static std::array<uint32_t, kNativeLocals> s_presses{};
    if (!PAD_HLE_SoloTesting() || !IsGuestPointer(page)) {
        return;
    }
    if (page != s_page) {
        s_page = page;
        s_wait = 30;
        s_presses = {};
    }
    if (s_wait > 0) {
        --s_wait;
        return;
    }
    const uint32_t mask = GamePickedMask(ctx, page);
    if (mask == 0xFFFFFFFFu) {
        return;
    }
    for (uint32_t p = 0; p < count && p < kNativeLocals; ++p) {
        if ((mask & (1u << p)) == 0) {
            uint32_t& presses = s_presses[p];
            const bool move = moveFirst && presses % 2 == 0;
            PAD_HLE_SoloPress(kNativeLocals + first + p, move ? PAD_BUTTON_DOWN : PAD_BUTTON_A, 6);
            ++presses;
            s_wait = 20;
            return;
        }
    }
}

// Solo testing in the game's own 2-4 player modes (no players 5-8): players 2-4 pick the same way,
// from each select page's update. In a round, its players.
void SoloPicksNoExtras(CpuContext* ctx, uint32_t page, bool moveFirst) {
    uint32_t first = 0, count = 0;
    if (EightViewPicksRoundSlots(&first, &count)) {
        SoloRoundPicks(ctx, page, moveFirst, first, count);
    } else if (ExtraPlayers() == 0) {
        SoloPicks(ctx, page, moveFirst, [](uint32_t) { return true; });
    }
}

// Whether `page` is a page of this id (Page +4).
bool IsPage(uint32_t page, uint32_t id) {
    return IsGuestPointer(page) && Memory::Read32(page + 4) == id;
}
} // namespace
