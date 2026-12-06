// Native nw4r::snd::detail::Voice::ResetDelta (PAL 0x800AB3F0, USA 0x800AB350).
//
// The sound library calls it for every voice each 3 ms audio frame. For each of the voice's AxVoices
// it runs AxVoice::ResetDelta (PAL 0x8008A6F0), which folds the parameter block's pending delta into
// the voice's current value and then resends the mix through AxVoiceParamBlock::SetVoiceMix
// (PAL 0x8008BFE0): 24 16-bit mix values into the parameter block, a bit mask of the non-zero
// outputs, two dirty flags. Each of the three levels brackets its work with OSDisableInterrupts /
// OSRestoreInterrupts. At 8 players the translated chain was ~1.2 ms per frame of game-thread time
// in the PGO + LTO profile (docs/8-player/25-performance-roadmap.md).
//
// This file does the same reads and writes, in the same order, natively. Two differences, neither
// observable:
//   - The 48-byte mix array AxVoice::ResetDelta builds on the guest stack lives on the host stack.
//     The guest bytes it wrote were below the stack pointer after the return (dead).
//   - One interrupt disable/restore pair per AxVoice instead of three nested ones. The inner pairs
//     run with interrupts already disabled, where both hooks leave the flag and the context's mode
//     bit unchanged; nothing else runs inside this native function (no guest code, no alarm, audio
//     or retrace servicing, which are the only readers of the flag), so they are exact no-ops.
// Volatile registers (r0, r3-r6, r11, cr0) are left as they were instead of the translated chain's
// leftovers; callers of a void function don't read them.
//
// MKW_SND_NATIVE_VOICE: unset or 1 = native (default since Dec 4, 2026), 0 = translated,
//   check = native first, then the translated chain from the same starting state; every field either
//   writes is compared (and the interrupt flag), mismatches are logged.
// Checked Dec 4, 2026 at 8 screens: 800,000 calls (2.7 million AxVoices), 0 mismatches; game thread
// busy 14.07 -> 13.08 ms per frame (3 interleaved runs each, docs/8-player/25-performance-roadmap.md).

#include "abi_bridge.h"
#include "env_switches.h"
#include "guest_function_imports.h"
#include "memory.h"
#include "runtime_log.h"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

extern "C" int32_t OS__DisableInterrupts_801a65ac();
extern "C" int32_t OS__RestoreInterrupts_801a65d4(int32_t level);
bool OS_HLE_InterruptsEnabled() noexcept;

namespace {

using MemoryInline::FlatRead16;
using MemoryInline::FlatRead32;
using MemoryInline::FlatWrite16;
using MemoryInline::FlatWrite32;

enum class Mode { Translated, Native, Check };

Mode GetMode() {
    static const Mode mode = [] {
        const char* v = EnvSwitches::Get("MKW_SND_NATIVE_VOICE");
        Mode m = Mode::Native;
        if (v != nullptr && std::strcmp(v, "0") == 0) {
            m = Mode::Translated;
        } else if (v != nullptr && std::strcmp(v, "check") == 0) {
            m = Mode::Check;
        }
        RT_LOGF("snd", "Voice::ResetDelta: %s\n",
                m == Mode::Translated ? "translated (MKW_SND_NATIVE_VOICE=0)"
                                      : m == Mode::Check ? "native (check mode)" : "native");
        return m;
    }();
    return mode;
}

void Original(CpuContext* ctx) { MKW_GUEST_NEXT(800AB3F0)(ctx); }

// Voice: number of channels at +0x90, AxVoices per channel at +0x8C, AxVoice pointers at +0x0C,
// 4 bytes per channel, 16 bytes per AxVoice index.
constexpr uint32_t kVoiceAxVoices = 0x0C;
constexpr uint32_t kVoiceAxVoiceCount = 0x8C;
constexpr uint32_t kVoiceChannelCount = 0x90;
// AxVoice: parameter block pointer at +0, current value (u16) at +8, mix values (u16) from +0x1E.
constexpr uint32_t kAxVpb = 0x00;
constexpr uint32_t kAxCurrent = 0x08;
// Parameter block fields written here.
constexpr uint32_t kVpbSync = 0x1C;      // dirty flags (u32)
constexpr uint32_t kVpbMixCtrl = 0x34;   // non-zero output mask (u32)
constexpr uint32_t kVpbMix = 0x3C;       // 24 x u16
constexpr uint32_t kVpbCurrent = 0x92;   // u16
constexpr uint32_t kVpbDelta = 0x94;     // s16

// Which mix values SetVoiceMix's array takes, as offsets into the AxVoice, in array order. Every
// value is followed by a zero in the array (the high half of a 32-bit entry).
constexpr uint32_t kMixSource[12] = {0x1E, 0x20, 0x24, 0x26, 0x2A, 0x2C, 0x30, 0x32, 0x22, 0x28, 0x2E, 0x34};
// SetVoiceMix's mask bit per array entry (entry 0 first): set when that value is non-zero.
constexpr uint32_t kMixBit[24] = {
    0x1,        0x5,        0x2,        0x6,        0x10000,    0x50000,    0x20000,    0x60000,
    0x200000,   0xA00000,   0x400000,   0xC00000,   0x4000000,  0x14000000, 0x8000000,  0x18000000,
    0x8,        0x18,       0x80000,    0x180000,   0x1000000,  0x3000000,  0x20000000, 0x60000000,
};

void AxVoiceResetDelta(uint32_t ax) {
    const int32_t level = OS__DisableInterrupts_801a65ac();
    if (FlatRead32(ax + kAxVpb) == 0) {
        OS__RestoreInterrupts_801a65d4(level);
        return;
    }
    // The delta, applied under its own (nested, here no-op) interrupt pair.
    uint32_t vpb = FlatRead32(ax + kAxVpb);
    if (vpb != 0) {
        const int32_t delta = static_cast<int16_t>(FlatRead16(vpb + kVpbDelta));
        const uint16_t current = static_cast<uint16_t>(FlatRead16(ax + kAxCurrent) + delta * 96);
        FlatWrite16(ax + kAxCurrent, current);
        FlatWrite16(FlatRead32(ax + kAxVpb) + kVpbCurrent, FlatRead16(ax + kAxCurrent));
        FlatWrite16(FlatRead32(ax + kAxVpb) + kVpbDelta, 0);
        vpb = FlatRead32(ax + kAxVpb);
        FlatWrite32(vpb + kVpbSync, FlatRead32(vpb + kVpbSync) | 0x100);
    }
    // The mix array, read in full before SetVoiceMix writes anything.
    uint16_t mix[24];
    for (int i = 0; i < 12; ++i) {
        mix[2 * i] = FlatRead16(ax + kMixSource[i]);
        mix[2 * i + 1] = 0;
    }
    // SetVoiceMix(ax, mix, immediate = 1), its interrupt pair nested (no-op).
    vpb = FlatRead32(ax + kAxVpb);
    if (vpb != 0) {
        uint32_t mask = 0;
        for (int i = 0; i < 24; ++i) {
            FlatWrite16(vpb + kVpbMix + 2 * i, mix[i]);
            if (mix[i] != 0) {
                mask |= kMixBit[i];
            }
        }
        FlatWrite32(FlatRead32(ax + kAxVpb) + kVpbMixCtrl, mask);
        vpb = FlatRead32(ax + kAxVpb);
        FlatWrite32(vpb + kVpbSync, FlatRead32(vpb + kVpbSync) | 0x12);
    }
    OS__RestoreInterrupts_801a65d4(level);
}

// The loop of Voice::ResetDelta; both counts are re-read on every test, as the original does.
void VoiceResetDelta(uint32_t voice) {
    for (int32_t ch = 0; ch < static_cast<int32_t>(FlatRead32(voice + kVoiceChannelCount)); ++ch) {
        for (int32_t i = 0; i < static_cast<int32_t>(FlatRead32(voice + kVoiceAxVoiceCount)); ++i) {
            const uint32_t ax = FlatRead32(voice + kVoiceAxVoices + 4 * static_cast<uint32_t>(ch) +
                                           16 * static_cast<uint32_t>(i));
            if (ax != 0) {
                AxVoiceResetDelta(ax);
            }
        }
    }
}

// ---- check mode -------------------------------------------------------------------------------

// Everything either version writes for one AxVoice, as raw guest bytes.
struct AxState {
    uint32_t ax = 0;
    uint32_t vpb = 0;
    uint16_t current = 0;
    uint32_t sync = 0;
    uint32_t mixCtrl = 0;
    uint16_t mix[24] = {};
    uint16_t vpbCurrent = 0;
    uint16_t vpbDelta = 0;

    bool operator==(const AxState& o) const {
        return ax == o.ax && vpb == o.vpb && current == o.current && sync == o.sync && mixCtrl == o.mixCtrl &&
               std::memcmp(mix, o.mix, sizeof(mix)) == 0 && vpbCurrent == o.vpbCurrent && vpbDelta == o.vpbDelta;
    }
};

std::vector<uint32_t> AxVoicesOf(uint32_t voice) {
    std::vector<uint32_t> out;
    const int32_t channels = static_cast<int32_t>(FlatRead32(voice + kVoiceChannelCount));
    const int32_t count = static_cast<int32_t>(FlatRead32(voice + kVoiceAxVoiceCount));
    for (int32_t ch = 0; ch < channels; ++ch) {
        for (int32_t i = 0; i < count; ++i) {
            const uint32_t ax = FlatRead32(voice + kVoiceAxVoices + 4 * static_cast<uint32_t>(ch) +
                                           16 * static_cast<uint32_t>(i));
            if (ax != 0) {
                out.push_back(ax);
            }
        }
    }
    return out;
}

AxState Capture(uint32_t ax) {
    AxState s;
    s.ax = ax;
    s.vpb = FlatRead32(ax + kAxVpb);
    s.current = FlatRead16(ax + kAxCurrent);
    if (s.vpb != 0) {
        s.sync = FlatRead32(s.vpb + kVpbSync);
        s.mixCtrl = FlatRead32(s.vpb + kVpbMixCtrl);
        for (int i = 0; i < 24; ++i) {
            s.mix[i] = FlatRead16(s.vpb + kVpbMix + 2 * i);
        }
        s.vpbCurrent = FlatRead16(s.vpb + kVpbCurrent);
        s.vpbDelta = FlatRead16(s.vpb + kVpbDelta);
    }
    return s;
}

void Restore(const AxState& s) {
    FlatWrite16(s.ax + kAxCurrent, s.current);
    if (s.vpb != 0) {
        FlatWrite32(s.vpb + kVpbSync, s.sync);
        FlatWrite32(s.vpb + kVpbMixCtrl, s.mixCtrl);
        for (int i = 0; i < 24; ++i) {
            FlatWrite16(s.vpb + kVpbMix + 2 * i, s.mix[i]);
        }
        FlatWrite16(s.vpb + kVpbCurrent, s.vpbCurrent);
        FlatWrite16(s.vpb + kVpbDelta, s.vpbDelta);
    }
}

struct CheckStats {
    uint64_t calls = 0;
    uint64_t axVoices = 0;
    uint64_t mismatches = 0;
    uint64_t sinceReport = 0;
} g_check;

void Checked(CpuContext* ctx) {
    const uint32_t voice = ctx->gpr[3];
    const std::vector<uint32_t> axs = AxVoicesOf(voice);
    std::vector<AxState> before;
    before.reserve(axs.size());
    for (uint32_t ax : axs) {
        before.push_back(Capture(ax));
    }
    const bool irqBefore = OS_HLE_InterruptsEnabled();

    VoiceResetDelta(voice);
    std::vector<AxState> native;
    native.reserve(axs.size());
    for (uint32_t ax : axs) {
        native.push_back(Capture(ax));
    }
    const bool irqNative = OS_HLE_InterruptsEnabled();

    // Back to the starting state (in reverse, in case two AxVoices share a parameter block).
    for (size_t i = before.size(); i-- > 0;) {
        Restore(before[i]);
    }
    const CpuContext saved = *ctx;
    Original(ctx);
    const uint32_t r1After = ctx->gpr[1];
    bool nonvolatileOk = r1After == saved.gpr[1];
    for (int r = 13; r < 32; ++r) {
        nonvolatileOk = nonvolatileOk && ctx->gpr[r] == saved.gpr[r];
    }
    const bool irqTranslated = OS_HLE_InterruptsEnabled();

    ++g_check.calls;
    g_check.axVoices += axs.size();
    for (size_t i = 0; i < axs.size(); ++i) {
        const AxState translated = Capture(axs[i]);
        if (!(translated == native[i])) {
            if (++g_check.mismatches <= 20) {
                RT_LOGF("snd",
                        "Voice::ResetDelta check: MISMATCH voice 0x%08X ax 0x%08X vpb 0x%08X: current %04X/%04X "
                        "sync %08X/%08X mixCtrl %08X/%08X vpbCurrent %04X/%04X delta %04X/%04X mix0 %04X/%04X "
                        "(native/translated)\n",
                        voice, axs[i], translated.vpb, native[i].current, translated.current, native[i].sync,
                        translated.sync, native[i].mixCtrl, translated.mixCtrl, native[i].vpbCurrent,
                        translated.vpbCurrent, native[i].vpbDelta, translated.vpbDelta, native[i].mix[0],
                        translated.mix[0]);
            }
        }
    }
    if (irqNative != irqTranslated || !nonvolatileOk) {
        if (++g_check.mismatches <= 20) {
            RT_LOGF("snd",
                    "Voice::ResetDelta check: MISMATCH voice 0x%08X: interrupts %d -> native %d, translated %d; "
                    "nonvolatile registers %s\n",
                    voice, irqBefore ? 1 : 0, irqNative ? 1 : 0, irqTranslated ? 1 : 0,
                    nonvolatileOk ? "kept" : "CHANGED");
        }
    }
    if (++g_check.sinceReport >= 200000) {
        g_check.sinceReport = 0;
        RT_LOGF("snd", "Voice::ResetDelta check: %llu calls, %llu AxVoices, %llu mismatches\n",
                static_cast<unsigned long long>(g_check.calls), static_cast<unsigned long long>(g_check.axVoices),
                static_cast<unsigned long long>(g_check.mismatches));
    }
}

} // namespace

extern "C" void SndVoiceResetDelta_800ab3f0(CpuContext* ctx) {
    switch (GetMode()) {
    case Mode::Translated:
        Original(ctx);
        return;
    case Mode::Native:
        VoiceResetDelta(ctx->gpr[3]);
        return;
    case Mode::Check:
        Checked(ctx);
        return;
    }
}
REGISTER_NATIVE_WRAPPER_AS(0x800AB3F0, SndVoiceResetDelta_800ab3f0, "SndVoiceResetDelta_800ab3f0");
