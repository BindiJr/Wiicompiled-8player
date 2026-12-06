// See env_switches.h.
#include "env_switches.h"

#include "runtime_log.h"

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

#if defined(_WIN32)
#include <stdlib.h> // _environ, _putenv_s
#else
extern char** environ;
#endif

namespace EnvSwitches {
namespace {

struct Entry {
    const char* name;
    Tier tier;
};

// Every MKW_* switch the runtime reads, with its tier (docs/8-player/47-env-switches.md has the table with
// where each one is read). A switch not listed here is logged as unknown at start-up.
constexpr Entry kSwitches[] = {
    {"MKW_AUDIO_STATS", Tier::Diagnostic},
    {"MKW_AX_PB_PREFETCH", Tier::Kill},
    {"MKW_BOOT_SECTION", Tier::Test},
    {"MKW_CAPTURE_DIR", Tier::Diagnostic},
    {"MKW_CAPTURE_STEPS", Tier::Diagnostic},
    {"MKW_CORE_PLACEMENT", Tier::Setting},
    {"MKW_DRAW_REPLAY", Tier::OptIn},
    {"MKW_DRAW_REPLAY_BYREF", Tier::Kill},
    {"MKW_DRAW_REPLAY_PROFILE", Tier::Diagnostic},
    {"MKW_DRAW_REPLAY_STUDY", Tier::Diagnostic},
    {"MKW_DUMP_FST", Tier::Diagnostic},
    {"MKW_EIGHT_VIEW", Tier::Setting},
    {"MKW_EIGHT_VIEW_ALERTLOG", Tier::Diagnostic},
    {"MKW_EIGHT_VIEW_AUDIOLOG", Tier::Diagnostic},
    {"MKW_EIGHT_VIEW_BATTLE", Tier::Setting},
    {"MKW_EIGHT_VIEW_COINMATRIX", Tier::Kill},
    {"MKW_EIGHT_VIEW_CULL", Tier::Kill},
    {"MKW_EIGHT_VIEW_DRIVER_NEAR", Tier::Kill},
    {"MKW_EIGHT_VIEW_DRIVER_RANDOM", Tier::Kill},
    {"MKW_EIGHT_VIEW_DRIVER_RINGS", Tier::Kill},
    {"MKW_EIGHT_VIEW_HUDLOG", Tier::Diagnostic},
    {"MKW_EIGHT_VIEW_ITEM_SOUND_BANK", Tier::Kill},
    {"MKW_EIGHT_VIEW_LAKITULOG", Tier::Diagnostic},
    {"MKW_EIGHT_VIEW_NOTES", Tier::Diagnostic},
    {"MKW_EIGHT_VIEW_PADS", Tier::Setting},
    {"MKW_EIGHT_VIEW_PADS_CPU", Tier::Test},
    {"MKW_EIGHT_VIEW_SHARED_KARTS", Tier::Kill},
    {"MKW_EIGHT_VIEW_SHARED_TEAMS", Tier::Kill},
    {"MKW_EIGHT_VIEW_SIX", Tier::Setting},
    {"MKW_EIGHT_VIEW_SPECTATE", Tier::Test},
    {"MKW_EIGHT_VIEW_SPECTATOR_DETAIL", Tier::Kill},
    {"MKW_EIGHT_VIEW_TABLECHECK", Tier::Diagnostic},
    {"MKW_EIGHT_VIEW_TV_DIRECTOR", Tier::Kill},
    {"MKW_EIGHT_VIEW_TV_LIVE_SCALE", Tier::OptIn},
    {"MKW_EIGHT_VIEW_TV_TOWER", Tier::Kill},
    {"MKW_EXP_BOOT_BIKES", Tier::Test},
    {"MKW_EXP_GIVE", Tier::Test},
    {"MKW_EXP_ITEM", Tier::Test},
    {"MKW_EXP_KART_FLAGS", Tier::Test},
    {"MKW_EXP_LOGIC_RATE", Tier::Test},
    {"MKW_EXP_PAD1_SCRIPT", Tier::Test},
    {"MKW_EXP_PAD5_HOLD", Tier::Test},
    {"MKW_EXP_PAD_HOLD_A", Tier::Test},
    {"MKW_EXP_POW_FRAME", Tier::Test},
    {"MKW_EXP_RUMBLE_LOG", Tier::Test},
    {"MKW_EXP_SLOW_FROM", Tier::Test},
    {"MKW_EXP_SLOW_MS", Tier::Test},
    {"MKW_EXP_SLOW_TO", Tier::Test},
    {"MKW_EXP_SWAP_PAD1_PAD5", Tier::Test},
    {"MKW_EXP_THUNDER_SCREEN", Tier::Test},
    {"MKW_EXP_WIPE_FRAME", Tier::Test},
    {"MKW_EXP_WIPE_SCREEN", Tier::Test},
    {"MKW_EXTRA_PADS_FROM_PORT1", Tier::Test},
    {"MKW_FRAMERATE", Tier::Setting},
    {"MKW_FRAME_INTERPOLATION", Tier::Kill},
    {"MKW_FRAME_TRACE", Tier::Diagnostic},
    {"MKW_GUEST_HEAP_CHECK", Tier::Diagnostic},
    {"MKW_GX_DL_DIGEST", Tier::OptIn},
    {"MKW_GX_FIFO_FAST", Tier::Kill},
    {"MKW_GX_LAYOUT_HASH", Tier::Kill},
    {"MKW_GX_VTX_SHADOW", Tier::Kill},
    {"MKW_GX_VTX_SHADOW_DL", Tier::Kill},
    {"MKW_GX_VTX_SHADOW_DLCACHE", Tier::Kill},
    {"MKW_GX_VTX_SHADOW_FAST", Tier::Kill},
    {"MKW_GX_VTX_SHADOW_INLINE", Tier::Kill},
    {"MKW_HUD_GROUP_NATIVE", Tier::Kill},
    {"MKW_HUMAN_PLAYERS", Tier::Test},
    {"MKW_LOD_KART_FAR", Tier::OptIn},
    {"MKW_LOD_SCALE", Tier::OptIn},
    {"MKW_LOD_SCALE_CULL", Tier::OptIn},
    {"MKW_LOD_STUDY", Tier::Diagnostic},
    {"MKW_LOD_STUDY_DIR", Tier::Diagnostic},
    {"MKW_PERF_SAMPLE", Tier::Diagnostic},
    {"MKW_PERF_SAMPLE_DELAY", Tier::Diagnostic},
    {"MKW_PERF_SAMPLE_FOCUS", Tier::Diagnostic},
    {"MKW_PERF_SAMPLE_FUNC", Tier::Diagnostic},
    {"MKW_PERF_SAMPLE_THREAD", Tier::Diagnostic},
    {"MKW_PERF_SAMPLE_TOP", Tier::Diagnostic},
    {"MKW_PERF_SAMPLE_WINDOW", Tier::Diagnostic},
    {"MKW_PERF_STATS", Tier::Diagnostic},
    {"MKW_PROCESS_PRIORITY", Tier::Setting},
    {"MKW_RACE_DETERMINISTIC", Tier::Test},
    {"MKW_RACE_MEMDIFF", Tier::Diagnostic},
    {"MKW_RACE_PLAY", Tier::Test},
    {"MKW_RACE_RECORD", Tier::Test},
    {"MKW_RACE_REWIND", Tier::Test},
    {"MKW_RACE_STATE_TRACE", Tier::Diagnostic},
    {"MKW_RACE_TRACE", Tier::Diagnostic},
    {"MKW_SND_NATIVE_VOICE", Tier::OptIn},
    {"MKW_SOLO_PLAYER", Tier::Setting},
    {"MKW_SOLO_TESTING", Tier::Setting},
    {"MKW_TEST_END_RACE", Tier::Test},
    {"MKW_TEST_HEAP_OVERRUN", Tier::Test},
    {"MKW_TEST_HOLD", Tier::Test},
    {"MKW_TEST_JUMP_PAGE", Tier::Test},
    {"MKW_TEST_KART_DIFF", Tier::Test},
    {"MKW_TEST_MENU_PLAYERS", Tier::Test},
    {"MKW_TEST_NATIVE_CRASH", Tier::Test},
    {"MKW_TEST_NO_POSE", Tier::Test},
    {"MKW_TEST_NO_VOICE", Tier::Test},
    {"MKW_TEST_PADS", Tier::Test},
    {"MKW_TEST_PAD_DROP", Tier::Test},
    {"MKW_TEST_PAD_START", Tier::Test},
    {"MKW_TEST_ROUND_FROM_CHARS", Tier::Test},
    {"MKW_TEST_SOUNDLOG", Tier::Test},
    {"MKW_TEST_STALE_VIEW", Tier::Test},
    {"MKW_TEST_TRIGGER_LOG", Tier::Test},
    {"MKW_TIMEBASE_TRACE", Tier::Diagnostic},
    {"MKW_TRIGGER_CLICK", Tier::Setting},
    {"MKW_UNLOCK_ALL", Tier::Setting},
    {"MKW_VIEW_CHECK", Tier::Diagnostic},
    {"MKW_VI_DISPLAY_LOCK", Tier::Kill},
};

const Entry* Find(const std::string& name) {
    for (const Entry& e : kSwitches) {
        if (name == e.name) {
            return &e;
        }
    }
    return nullptr;
}

const char* TierName(Tier tier) {
    switch (tier) {
    case Tier::Setting: return "setting";
    case Tier::Kill: return "kill switch";
    case Tier::OptIn: return "opt-in";
    case Tier::Test: return "test";
    case Tier::Diagnostic: return "diagnostic";
    }
    return "?";
}

std::vector<std::string>& InEffectList() {
    static auto& list = *new std::vector<std::string>;
    return list;
}

// Every NAME=value pair of the process environment whose name starts with MKW_.
std::vector<std::pair<std::string, std::string>> MkwVariables() {
    std::vector<std::pair<std::string, std::string>> out;
#if defined(_WIN32)
    char** env = _environ;
#else
    char** env = environ;
#endif
    for (char** p = env; p != nullptr && *p != nullptr; ++p) {
        const char* eq = std::strchr(*p, '=');
        if (eq == nullptr || std::strncmp(*p, "MKW_", 4) != 0) {
            continue;
        }
        out.emplace_back(std::string(*p, static_cast<size_t>(eq - *p)), std::string(eq + 1));
    }
    std::sort(out.begin(), out.end());
    return out;
}

void Remove(const std::string& name) {
#if defined(_WIN32)
    _putenv_s(name.c_str(), ""); // an empty value removes the variable
#else
    unsetenv(name.c_str());
#endif
}

} // namespace

void Apply(bool headless) {
    const char* allow = std::getenv("MKW_ALLOW_TEST_SWITCHES");
    const bool testsAllowed = headless || (allow != nullptr && std::strcmp(allow, "1") == 0);
    for (const auto& [name, value] : MkwVariables()) {
        if (name == "MKW_ALLOW_TEST_SWITCHES") {
            continue;
        }
        const Entry* e = Find(name);
        if (e == nullptr) {
            RT_LOGF(RT_TAG_RUNTIME, "env: %s=%s is not a known switch (a typo, or one that was removed)\n",
                    name.c_str(), value.c_str());
            continue;
        }
        if (e->tier == Tier::Test && !testsAllowed) {
            Remove(name);
            RT_LOGF(RT_TAG_RUNTIME, "env: %s=%s IGNORED: a test switch; set MKW_ALLOW_TEST_SWITCHES=1 to use it "
                    "outside a --headless run\n", name.c_str(), value.c_str());
            continue;
        }
        RT_LOGF(RT_TAG_RUNTIME, "env: %s=%s (%s)\n", name.c_str(), value.c_str(), TierName(e->tier));
        // The on-screen line is for windowed play only: a headless run has no window, and its frame
        // captures (Visual-Check.ps1) must not change with the switches a test sets.
        if (!headless && (e->tier == Tier::Kill || e->tier == Tier::OptIn || e->tier == Tier::Test)) {
            InEffectList().push_back(name + "=" + value);
        }
    }
}

const std::vector<std::string>& InEffect() { return InEffectList(); }

} // namespace EnvSwitches
