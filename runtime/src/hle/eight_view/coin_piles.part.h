// Part of eight_view_mode.cpp: the Coin Runners coin pile over each kart.
// Included once from eight_view_mode.cpp, in order, so it is compiled in that file (one translation
// unit). Not a standalone header: don't include it anywhere else.
// Shared state and helpers are in eight_view_mode.cpp above the includes.
// Split out of detail_culling.part.h on Dec 11, 2026 (same code, by topic).

// The coin pile over each kart in Coin Runners (one per racer; USA ctor 0x8088395C: racer at +177, the race
// screen count copied to +176 from Racedata +37, ModelDirector at +8). Base game (measured with
// MKW_EIGHT_VIEW_COINMATRIX, Launcher/Test-CoinMatrix.ps1 -Players 4): a racer's pile is drawn on every screen
// but its racer's own while the racer holds coins.
//   - Coins: the generic object update shows or hides the pile with ModelDirector::ToggleVisible (USA
//     0x80558670), which does nothing when the visible-state bit 0x00200000 already says so, and otherwise
//     attaches the model to the scene or takes it out (0x01000000 = out) and sets or clears that bit.
//   - Screens: each frame the pile's update (USA 0x80883B5C) sets ModelDirector bit 0x10000 << s for every
//     screen s below +176 except its racer's, and clears its racer's; UpdateVisibility hides it per screen.
// With 8 screens that loop wrote bits 20-23, and bit 21 is the visible state: set for every racer but racer 6
// (its screen 6 is bit 21), so ToggleVisible(show) took their piles as already shown and never attached them,
// and racer 6's pile was attached and, bit 21 being set, shown on screen 6 too. Only racer 6's pile was ever
// drawn, on every screen including its own (C8M, Dec 6, 2026). Now the update runs with +176 at most 4 (bits
// 16-19 only, as in a 4-player race), and UpdateVisibility shows a pile on screens 4-7 unless the screen is
// its racer's (CoinPileVisibility; screens 0-3 keep the game's own bits).
namespace {
constexpr uint32_t kCoinPileRacerOffset = 177;  // u8
constexpr uint32_t kCoinPileScreenCount = 176;  // u8
constexpr uint32_t kCoinPileModelOffset = 8;    // ModelDirector*
std::array<uint32_t, kPlayerCount> g_coinPiles{};       // pile object per racer (this race)
std::array<uint32_t, kPlayerCount> g_coinPileVtables{}; // its vtable when built, checked before use
} // namespace

// The pile object of a racer, or 0 (also read by coin_matrix.part.h).
uint32_t CoinPileOf(uint32_t racer) {
    if (racer >= kPlayerCount) {
        return 0;
    }
    const uint32_t pile = g_coinPiles[racer];
    return IsGuestPointer(pile) && Memory::Read32(pile) == g_coinPileVtables[racer] ? pile : 0u;
}

void ResetCoinPiles() {
    g_coinPiles = {};
    g_coinPileVtables = {};
}

bool CoinPileVisibility(uint32_t md, uint32_t screen, bool& show) {
    if (screen < kNativeLocals) {
        return false; // screens 0-3: the game's own bits 16-19
    }
    for (uint32_t r = 0; r < kPlayerCount; ++r) {
        const uint32_t pile = CoinPileOf(r);
        if (pile != 0 && Memory::Read32(pile + kCoinPileModelOffset) == md) {
            show = EightViewScreenOfRacer(r) != static_cast<int32_t>(screen);
            return true;
        }
    }
    return false;
}

// USA 0x8088395C(pile, racer): note the pile.
extern "C" void CoinPile_ct_80887d8c(CpuContext* ctx) {
    const uint32_t pile = ctx->gpr[3];
    MKW_GUEST_NEXT(80887D8C)(ctx);
    if (IsGuestPointer(pile)) {
        const uint32_t racer = Memory::Read8(pile + kCoinPileRacerOffset);
        if (racer < kPlayerCount) {
            g_coinPiles[racer] = pile;
            g_coinPileVtables[racer] = Memory::Read32(pile);
        }
    }
}
REGISTER_NATIVE_WRAPPER_AS(0x80887D8C, CoinPile_ct_80887d8c, "CoinPile_ct_80887d8c");

// The pile's per-frame update (USA 0x80883B5C), reached through its vtable (LocalBuild.ps1): screen count
// capped at 4 for the call, so its screen loop writes bits 16-19 only.
extern "C" void CoinPile_Update_80887f8c(CpuContext* ctx) {
    const uint32_t pile = ctx->gpr[3];
    if (g_state.active && IsGuestPointer(pile) && Memory::Read8(pile + kCoinPileScreenCount) > static_cast<int32_t>(kNativeLocals)) {
        const mkw::ScopedGuestWrite<uint8_t> capped(mkw::GuestRef<uint8_t>(pile + kCoinPileScreenCount), static_cast<uint8_t>(kNativeLocals));
        MKW_GUEST_NEXT(80887F8C)(ctx);
        static bool s_logged = false;
        if (!s_logged) {
            s_logged = true;
            RT_LOGF("eight-view", "coin piles: screen bits for screens 1-4 only; screens 5-8 by racer%c", 10);
        }
        return;
    }
    MKW_GUEST_NEXT(80887F8C)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x80887F8C, CoinPile_Update_80887f8c, "CoinPile_Update_80887f8c");
