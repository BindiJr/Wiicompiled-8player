// Part of eight_view_mode.cpp: setup of four-entry per-screen arrays, run with the screen count capped at 4.
// Included once from eight_view_mode.cpp, in order, so it is compiled in that file (one translation
// unit). Not a standalone header: don't include it anywhere else.
// Shared state and helpers are in eight_view_mode.cpp above the includes.
// Split out of detail_culling.part.h on Dec 11, 2026 (same code, by topic).

// Fixed four-entry arrays sized from the race screen count: run their setup with the count capped.
extern "C" void Lakitu_Manager_CreatePlayers_8071e480(CpuContext* ctx) {
    WithScreenCountCapped([&] { MKW_GUEST_NEXT(8071E480)(ctx); });
}
REGISTER_NATIVE_WRAPPER_AS(0x8071E480, Lakitu_Manager_CreatePlayers_8071e480, "Lakitu_Manager_CreatePlayers_8071e480");

extern "C" void Item_GessoMgr_ct_807a90a0(CpuContext* ctx) {
    WithScreenCountCapped([&] { MKW_GUEST_NEXT(807A90A0)(ctx); });
}
REGISTER_NATIVE_WRAPPER_AS(0x807A90A0, Item_GessoMgr_ct_807a90a0, "Item_GessoMgr_ct_807a90a0");

extern "C" void Item_PowMgr_ct_807b1d18(CpuContext* ctx) {
    WithScreenCountCapped([&] { MKW_GUEST_NEXT(807B1D18)(ctx); });
}
REGISTER_NATIVE_WRAPPER_AS(0x807B1D18, Item_PowMgr_ct_807b1d18, "Item_PowMgr_ct_807b1d18");

// Coin Runners coin manager (no MAP names; docs/8-player/24-battle-mode.md). Its init (USA
// 0x8086E778) copies the race screen count to +8100, and the coin builder (USA 0x8086ED74) then
// makes one 2D coin-stack object per screen into a four-entry array at +8104: with 8 screens it
// wrote four pointers past it. Built for 4 screens; screens 5-8 get no 2D coin stack for now.
extern "C" void CoinMgr_Init_8087b4d0(CpuContext* ctx) {
    const uint32_t mgr = ctx->gpr[3];
    WithScreenCountCapped([&] { MKW_GUEST_NEXT(8087B4D0)(ctx); });
    CoinMatrixNoteManager(mgr); // MKW_EIGHT_VIEW_COINMATRIX (coin_matrix.part.h)
    if (g_state.active && IsGuestPointer(mgr) && Scenario().Settings().GameMode().Get() == kGameModeBattle) {
        RT_LOGF("eight-view", "coin manager: per-screen 2D coin stacks for %u screens (race has %u)%c",
                Memory::Read8(mgr + 8100), g_state.screens, 10);
    }
}
REGISTER_NATIVE_WRAPPER_AS(0x8087B4D0, CoinMgr_Init_8087b4d0, "CoinMgr_Init_8087b4d0");

// Coin object init (USA 0x8086D654) and the per-screen 2D coin stack (USA 0x808843D4) read tables
// indexed by screen count - 1 with four entries: 8 read past them (e.g. a range of 4000 instead of
// 20000). Answered with the 4-screen values.
extern "C" void Coin_Init_8087a3ac(CpuContext* ctx) {
    WithScreenCountCapped([&] { MKW_GUEST_NEXT(8087A3AC)(ctx); });
}
REGISTER_NATIVE_WRAPPER_AS(0x8087A3AC, Coin_Init_8087a3ac, "Coin_Init_8087a3ac");

extern "C" void CoinStack2D_80888804(CpuContext* ctx) {
    WithScreenCountCapped([&] { MKW_GUEST_NEXT(80888804)(ctx); });
}
REGISTER_NATIVE_WRAPPER_AS(0x80888804, CoinStack2D_80888804, "CoinStack2D_80888804");

namespace {
void AllocateExtraListeners(CpuContext* ctx, uint32_t raceMgr); // with the audio code below
} // namespace

extern "C" void Audio_RaceMgr_ct_80710688(CpuContext* ctx) {
    const uint32_t raceMgr = ctx->gpr[3];
    WithScreenCountCapped([&] { MKW_GUEST_NEXT(80710688)(ctx); });
    AllocateExtraListeners(ctx, raceMgr);
}
REGISTER_NATIVE_WRAPPER_AS(0x80710688, Audio_RaceMgr_ct_80710688, "Audio_RaceMgr_ct_80710688");
