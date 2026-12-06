// MKW_EXP_KART_FLAGS=1 (testing, docs/8-player/43): checks the kart status bits the "Simple" controls
// would read, against Kinoko's names. Once per race step (called from RaceScene::OnCalc in
// split_screen_experiment.cpp, no hook of its own), for racers 1-12:
// - a line whenever KartStatus +0x4 / +0x8 / +0xC / +0x10 changes, with the bits that went on and off;
// - a line per jump at landing: air frames, whether Trickable / JumpPad / TrickStart / InATrick were seen;
// - a line per trick press the racer's controller holder hands the kart (+58: 1 up 2 down 3 left 4 right).
// Read only; writes nothing to the game.

#include "memory.h"
#include "env_switches.h"
#include "mkw/guest_types.h"
#include "runtime_log.h"

#include <array>
#include <cstdint>
#include <cstdlib>

namespace {
constexpr uint32_t kRacers = 12;

struct RacerProbe {
    std::array<uint32_t, 4> words{};
    bool seen = false;
    uint32_t air = 0;
    bool trickable = false, jumpPad = false, trickStart = false, inTrick = false, wheelie = false;
};
std::array<RacerProbe, kRacers> g_probe{};
uint32_t g_step = 0;
} // namespace

void KartFlagsProbeStep() {
    static const bool s_on = EnvSwitches::Get("MKW_EXP_KART_FLAGS") != nullptr;
    if (!s_on) {
        return;
    }
    const mkw::Raceinfo raceinfo = mkw::Raceinfo::Get();
    const uint32_t stage = raceinfo.Valid() ? raceinfo.RaceStage().Get() : 0;
    if (stage != 2) {
        if (g_step != 0) {
            g_probe = {};
            g_step = 0;
        }
        return;
    }
    ++g_step;
    const mkw::KartObjectManager karts = mkw::KartObjectManager::Get();
    if (!karts.Valid()) {
        return;
    }
    const mkw::RaceScenario scenario = mkw::Racedata::Get().Race();
    for (uint32_t r = 0; r < kRacers; ++r) {
        const mkw::KartStatus status = karts.Status(r);
        if (!status.Valid()) {
            continue;
        }
        const uint32_t base = status.Address();
        RacerProbe& p = g_probe[r];
        const std::array<uint32_t, 4> now = {Memory::Read32(base + 0x4), Memory::Read32(base + 0x8),
                                             Memory::Read32(base + 0xC), Memory::Read32(base + 0x10)};
        const uint32_t air = Memory::Read32(base + 0x1C);
        const auto jumpPadType = static_cast<int32_t>(Memory::Read32(base + 0x74));
        const uint32_t kart = scenario.Valid() ? scenario.Player(r).KartId().Get() : 0xFFu;
        if (!p.seen || now != p.words) {
            const std::array<uint32_t, 4> on = {now[0] & ~p.words[0], now[1] & ~p.words[1], now[2] & ~p.words[2],
                                                now[3] & ~p.words[3]};
            const std::array<uint32_t, 4> off = {p.words[0] & ~now[0], p.words[1] & ~now[1], p.words[2] & ~now[2],
                                                 p.words[3] & ~now[3]};
            RT_LOGF("kartflags",
                    "step %u racer %u kart %02X air %u pad %d | +4 %08X +8 %08X +C %08X +10 %08X | on %08X %08X %08X "
                    "%08X off %08X %08X %08X %08X%c",
                    g_step, r + 1, kart, air, jumpPadType, now[0], now[1], now[2], now[3], on[0], on[1], on[2], on[3],
                    off[0], off[1], off[2], off[3], 10);
            p.words = now;
            p.seen = true;
        }
        // Jump summary (Kinoko: Trickable +8 0x40000000, JumpPad +4 0x40000000, TrickStart +8 0x20,
        // InATrick +8 0x40, Wheelie +4 0x20000000).
        p.wheelie |= (now[0] & 0x20000000u) != 0;
        if (air > 0) {
            p.air = air;
            p.trickable |= (now[1] & 0x40000000u) != 0;
            p.jumpPad |= (now[0] & 0x40000000u) != 0 || jumpPadType >= 0;
            p.trickStart |= (now[1] & 0x20u) != 0;
            p.inTrick |= (now[1] & 0x40u) != 0;
        } else if (p.air > 0) {
            if (p.air >= 4) {
                RT_LOGF("kartflags", "step %u racer %u kart %02X jump %u frames%s%s%s%s%c", g_step, r + 1, kart, p.air,
                        p.trickable ? " trickable" : "", p.jumpPad ? " jump-pad" : "", p.trickStart ? " trick-start" : "",
                        p.inTrick ? " in-trick" : "", 10);
            }
            p.air = 0;
            p.trickable = p.jumpPad = p.trickStart = p.inTrick = false;
        }
        // Trick presses as the kart reads them.
        if (raceinfo.PlayersArray() != 0) {
            const mkw::RaceinfoPlayer info = raceinfo.Player(r);
            const uint32_t holder = info.Valid() ? info.ControllerHolder().Get() : 0;
            if (mkw::IsGuestPointer(holder) && Memory::Read8(holder + 58) != 0) {
                RT_LOGF("kartflags", "step %u racer %u trick press %u (air %u, +4 %08X +8 %08X)%c", g_step, r + 1,
                        Memory::Read8(holder + 58), air, now[0], now[1], 10);
            }
        }
    }
}
