// hud_control_group.cpp - native ControlGroup::Draw (perf experiment, off by default).
//
// ControlGroup::Draw (PAL 0x805C2948, USA 0x805B9FB4) selection-sorts its control array by depth
// (the float at control +0x7C, strict less-than, swapping the minimum into place) on every call,
// then calls each control's Draw (vtable +0x14) with the pass. The 8-view HUD draws the race HUD
// page once per cell plus once for the shared controls, with all 8 players' controls in the group,
// so that O(n^2) sort runs in translated code ~9 times per pass with about twice the controls of a
// 4-player race: its own time grows from 0.02 to 0.23 ms per frame (docs/8-player/17-performance.md).
//
// MKW_HUD_GROUP_NATIVE:
//   unset/0  the game's own function (default)
//   1        the same sort and draw loop done natively: same comparisons, same swaps, same draw
//            calls in the same order, so the result is identical by construction
//   check    the game's own function, plus a native prediction of the sorted order from the array
//            as it was before the call, compared with the order the game left; logs any difference
#include "guest_abi/cpu_context.h"
#include "env_switches.h"
#include "abi_bridge.h"
#include "guest_function_imports.h"
#include "memory.h"
#include "runtime_log.h"

#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <vector>


namespace HudControlGroup {
namespace {

enum class GroupMode { Game, Native, Check };

GroupMode Mode() {
    static const GroupMode mode = [] {
        // Native by default since Dec 2, 2026 (exact in check mode; docs/8-player/25-performance-roadmap.md).
        // MKW_HUD_GROUP_NATIVE=0 runs the game's own function.
        const char* v = EnvSwitches::Get("MKW_HUD_GROUP_NATIVE");
        if (v != nullptr && std::strcmp(v, "0") == 0) {
            return GroupMode::Game;
        }
        if (v != nullptr && std::strcmp(v, "check") == 0) {
            RT_LOGF("hud-group", "ControlGroup::Draw: check mode\n");
            return GroupMode::Check;
        }
        RT_LOGF("hud-group", "ControlGroup::Draw: native sort and draw loop\n");
        return GroupMode::Native;
    }();
    return mode;
}

constexpr uint32_t kGroupData = 0x4;   // UIControl** (sorted in place)
constexpr uint32_t kGroupCount = 0x10; // s32
constexpr uint32_t kCtrlDepth = 0x7C;  // f32 sort key
constexpr uint32_t kVtblDraw = 0x14;   // UIControl::Draw(this, pass)

float Key(uint32_t control) { return Memory::ReadFloat32(control + kCtrlDepth); }

// The game's selection sort, on a host copy of the array.
void SortLikeGame(std::vector<uint32_t>& a) {
    const int32_t n = static_cast<int32_t>(a.size());
    for (int32_t i = 0; i < n - 1; ++i) {
        int32_t min = i;
        float minKey = Key(a[i]);
        for (int32_t j = i + 1; j < n; ++j) {
            const float k = Key(a[j]);
            if (k < minKey) {
                min = j;
                minKey = k;
            }
        }
        if (min != i) {
            const uint32_t t = a[i];
            a[i] = a[min];
            a[min] = t;
        }
    }
}

std::vector<uint32_t> ReadArray(uint32_t group) {
    const int32_t n = static_cast<int32_t>(Memory::Read32(group + kGroupCount));
    const uint32_t data = Memory::Read32(group + kGroupData);
    std::vector<uint32_t> a;
    for (int32_t i = 0; i < n; ++i) {
        a.push_back(Memory::Read32(data + static_cast<uint32_t>(i) * 4u));
    }
    return a;
}

uint64_t g_checked = 0;
uint64_t g_mismatches = 0;

} // namespace
} // namespace HudControlGroup

extern "C" void ControlGroup_Draw_805c2948(CpuContext* ctx) {
    const HudControlGroup::GroupMode mode = HudControlGroup::Mode();
    if (mode == HudControlGroup::GroupMode::Game) {
        MKW_GUEST_NEXT(805C2948)(ctx);
        return;
    }
    const uint32_t group = ctx->gpr[3];
    const uint32_t pass = ctx->gpr[4];
    if (mode == HudControlGroup::GroupMode::Check) {
        std::vector<uint32_t> expected = HudControlGroup::ReadArray(group);
        HudControlGroup::SortLikeGame(expected);
        MKW_GUEST_NEXT(805C2948)(ctx);
        const std::vector<uint32_t> actual = HudControlGroup::ReadArray(group);
        ++HudControlGroup::g_checked;
        if (actual != expected) {
            if (++HudControlGroup::g_mismatches <= 10) {
                RT_LOGF("hud-group", "ControlGroup::Draw MISMATCH: group %08X, %zu controls\n", group, actual.size());
            }
        }
        if (HudControlGroup::g_checked % 20000 == 0) {
            RT_LOGF("hud-group", "ControlGroup::Draw check: %llu calls, %llu mismatches\n",
                    static_cast<unsigned long long>(HudControlGroup::g_checked), static_cast<unsigned long long>(HudControlGroup::g_mismatches));
        }
        return;
    }

    // Native: the sort, written back in place exactly as the game would leave it.
    {
        std::vector<uint32_t> a = HudControlGroup::ReadArray(group);
        std::vector<uint32_t> before = a;
        HudControlGroup::SortLikeGame(a);
        if (a != before) {
            const uint32_t data = Memory::Read32(group + HudControlGroup::kGroupData);
            for (size_t i = 0; i < a.size(); ++i) {
                if (a[i] != before[i]) {
                    Memory::Write32(data + static_cast<uint32_t>(i) * 4u, a[i]);
                }
            }
        }
    }
    // The draw loop, with a 32-byte frame like the game's (callees save LR into the caller's frame).
    uint32_t savedGpr[32];
    std::memcpy(savedGpr, ctx->gpr, sizeof(savedGpr));
    const uint32_t savedLr = ctx->lr;
    const uint32_t savedCr = ctx->cr;
    const uint32_t sp = ctx->gpr[1];
    Memory::Write32(sp - 32, sp); // back chain
    for (int32_t i = 0; i < static_cast<int32_t>(Memory::Read32(group + HudControlGroup::kGroupCount)); ++i) {
        const uint32_t data = Memory::Read32(group + HudControlGroup::kGroupData);
        const uint32_t control = Memory::Read32(data + static_cast<uint32_t>(i) * 4u);
        const uint32_t fn = Memory::Read32(Memory::Read32(control) + HudControlGroup::kVtblDraw);
        ctx->gpr[1] = sp - 32;
        ctx->gpr[3] = control;
        ctx->gpr[4] = pass;
        ctx->ctr = fn;
        InvokeIndirectCpu(fn, ctx);
    }
    std::memcpy(ctx->gpr, savedGpr, sizeof(savedGpr));
    ctx->lr = savedLr;
    ctx->cr = savedCr;
}
REGISTER_NATIVE_WRAPPER_AS(0x805C2948, ControlGroup_Draw_805c2948, "ControlGroup_Draw_805c2948");
