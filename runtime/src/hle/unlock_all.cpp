// "Unlock everything" (F10 bar, Config.toml [game] unlock_all; MKW_UNLOCK_ALL=1/0 wins when set).
//
// The game asks four functions whether something is unlocked; every menu check goes through them
// (CtrlMenuCupSelectCup::IsCupUnlocked, SectionParams::IsCupUnlockedInOneCC/IsCourseUnlockedInOneCC,
// CtrlMenuCharacterSelect::GetUnlockedStatus and the kart select's IsKartUnlocked/IsCharacterUnlocked
// at USA 0x8080A208/0x8080A274 all call one of these):
//   IsVehicleTypeUnlocked  USA 0x805508C8, PAL 0x8054FB2C
//   IsCupUnlocked          USA 0x805509E0, PAL 0x8054FC44
//   IsCharacterUnlocked    USA 0x80550C74, PAL 0x8054FED8
//   IsKartUnlocked         USA 0x80550E68, PAL 0x805500CC
// With the setting on each answers "unlocked" (r3 = 1) after the game's own check ran. Only the
// answer changes: the license's unlock flags are never written, so the save keeps exactly what was
// earned, and turning the setting off brings the locks back. Hooking these leaves keeps them out of
// the translator's leaf inlining, so a full LocalBuild is needed after adding or removing them.

#include "abi_bridge.h"
#include "env_switches.h"
#include "guest_abi/guest_region.h"
#include "guest_function_imports.h"
#include "runtime_log.h"

#include <cstdint>
#include <cstdlib>
#include <cstring>

bool GameSettingUnlockAll(); // split_screen_experiment.cpp: Config.toml [game] unlock_all

namespace unlock_all {
namespace {
bool UnlockAll() {
    const char* v = EnvSwitches::Get("MKW_UNLOCK_ALL");
    const bool on = v != nullptr && *v != 0 ? std::strcmp(v, "0") != 0 : GameSettingUnlockAll();
    static int s_logged = -1;
    if (s_logged != static_cast<int>(on)) {
        s_logged = static_cast<int>(on);
        RT_LOGF("unlock", "unlock everything %s (the save's own unlocks are unchanged)%c", on ? "on" : "off", 10);
    }
    return on;
}
} // namespace
} // namespace unlock_all

extern "C" void IsVehicleTypeUnlocked_8054fb2c(CpuContext* ctx) {
    MKW_GUEST_NEXT(8054FB2C)(ctx);
    if (unlock_all::UnlockAll()) {
        ctx->gpr[3] = 1;
    }
}
REGISTER_NATIVE_WRAPPER_AS(0x8054FB2C, IsVehicleTypeUnlocked_8054fb2c, "IsVehicleTypeUnlocked_8054fb2c");

extern "C" void IsCupUnlocked_8054fc44(CpuContext* ctx) {
    MKW_GUEST_NEXT(8054FC44)(ctx);
    if (unlock_all::UnlockAll()) {
        ctx->gpr[3] = 1;
    }
}
REGISTER_NATIVE_WRAPPER_AS(0x8054FC44, IsCupUnlocked_8054fc44, "IsCupUnlocked_8054fc44");

extern "C" void IsCharacterUnlocked_8054fed8(CpuContext* ctx) {
    MKW_GUEST_NEXT(8054FED8)(ctx);
    if (unlock_all::UnlockAll()) {
        ctx->gpr[3] = 1;
    }
}
REGISTER_NATIVE_WRAPPER_AS(0x8054FED8, IsCharacterUnlocked_8054fed8, "IsCharacterUnlocked_8054fed8");

extern "C" void IsKartUnlocked_805500cc(CpuContext* ctx) {
    MKW_GUEST_NEXT(805500CC)(ctx);
    if (unlock_all::UnlockAll()) {
        ctx->gpr[3] = 1;
    }
}
REGISTER_NATIVE_WRAPPER_AS(0x805500CC, IsKartUnlocked_805500cc, "IsKartUnlocked_805500cc");
