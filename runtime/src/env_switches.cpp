// See env_switches.h.
#include "env_switches.h"

#include "runtime_log.h"

#include <algorithm>
#include <atomic>
#include <iterator>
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
    {"MKW_BLOOM_STRENGTH", Tier::Test},
    {"MKW_BLOOM_TRACE", Tier::Diagnostic},
    {"MKW_BOOT_SECTION", Tier::Test},
    {"MKW_CAPTURE_DIR", Tier::Diagnostic},
    {"MKW_CAPTURE_DRIFT_PAGE", Tier::Diagnostic},
    {"MKW_CAPTURE_FRAMES", Tier::Diagnostic},
    {"MKW_CAPTURE_STEPS", Tier::Diagnostic},
    {"MKW_CORE_PLACEMENT", Tier::Setting},
    {"MKW_DRAW_REPLAY", Tier::Kill},
    {"MKW_DRAW_REPLAY_BYREF", Tier::Kill},
    {"MKW_DRAW_REPLAY_NATIVE", Tier::Kill},
    {"MKW_DRAW_REPLAY_PROFILE", Tier::Diagnostic},
    {"MKW_DRAW_REPLAY_STUDY", Tier::Diagnostic},
    {"MKW_DRIFT_SIDE_BY_SIDE", Tier::Kill},
    {"MKW_DUAL_DISPLAY", Tier::OptIn},
    {"MKW_DUMP_FST", Tier::Diagnostic},
    {"MKW_EIGHT_VIEW", Tier::Test},
    {"MKW_EIGHT_VIEW_ALERTLOG", Tier::Diagnostic},
    {"MKW_EIGHT_VIEW_ALERT_SCALE", Tier::Kill},
    {"MKW_EIGHT_VIEW_AUDIOLOG", Tier::Diagnostic},
    {"MKW_EIGHT_VIEW_BATTLE", Tier::Setting},
    {"MKW_EIGHT_VIEW_CAMERA", Tier::Setting},
    {"MKW_EIGHT_VIEW_CAMERALOG", Tier::Diagnostic},
    {"MKW_EIGHT_VIEW_COINMATRIX", Tier::Kill},
    {"MKW_EIGHT_VIEW_CULL", Tier::Kill},
    {"MKW_EIGHT_VIEW_CULL_VIEW", Tier::Kill},
    {"MKW_EIGHT_VIEW_DRIVER_NEAR", Tier::Kill},
    {"MKW_EIGHT_VIEW_DRIVER_RANDOM", Tier::Kill},
    {"MKW_EIGHT_VIEW_DRIVER_RINGS", Tier::Kill},
    {"MKW_EIGHT_VIEW_EIGHT_3X3", Tier::Test},
    {"MKW_EIGHT_VIEW_HUDLOG", Tier::Diagnostic}, // ('L' sorts before '_': the table is binary-searched)
    {"MKW_EIGHT_VIEW_HUD_LAP_TOP", Tier::Test},
    {"MKW_EIGHT_VIEW_HUD_ROW", Tier::Test},
    {"MKW_EIGHT_VIEW_HUD_SOLVER", Tier::Test},
    {"MKW_EIGHT_VIEW_INK_SCALE", Tier::Kill},
    {"MKW_EIGHT_VIEW_ITEM_PARITY", Tier::Kill},
    {"MKW_EIGHT_VIEW_ITEM_SOUND_BANK", Tier::Kill},
    {"MKW_EIGHT_VIEW_LAKITULOG", Tier::Diagnostic},
    {"MKW_EIGHT_VIEW_NOTES", Tier::Diagnostic},
    {"MKW_EIGHT_VIEW_PADS", Tier::Test},
    {"MKW_EIGHT_VIEW_PADS_CPU", Tier::Test},
    {"MKW_EIGHT_VIEW_SHARED_KARTS", Tier::Kill},
    {"MKW_EIGHT_VIEW_SHARED_TEAMS", Tier::Kill},
    {"MKW_EIGHT_VIEW_SIX", Tier::Setting},
    {"MKW_EIGHT_VIEW_SPECTATE", Tier::Test},
    {"MKW_EIGHT_VIEW_SPECTATOR_DETAIL", Tier::Kill},
    {"MKW_EIGHT_VIEW_TABLECHECK", Tier::Diagnostic},
    {"MKW_EIGHT_VIEW_TV_DIRECTOR", Tier::Kill},
    {"MKW_EIGHT_VIEW_TV_GRAPHICS", Tier::OptIn},
    {"MKW_EIGHT_VIEW_WIDE_GRIDS", Tier::Kill},
    {"MKW_EXP_BOOT_BIKES", Tier::Test},
    {"MKW_EXP_GIVE", Tier::Test},
    {"MKW_EXP_ITEM", Tier::Test},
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
    {"MKW_EXTRA_MIIS", Tier::Kill},
    {"MKW_EXTRA_PADS_FROM_PORT1", Tier::Test},
    {"MKW_FRAMERATE", Tier::Setting},
    {"MKW_FRAMERATE_SWITCH_AT_FRAME_END", Tier::Kill},
    {"MKW_FRAME_INTERPOLATION", Tier::Setting},
    {"MKW_FRAME_PACE_EARLY", Tier::OptIn},
    {"MKW_FRAME_TRACE", Tier::Diagnostic},
    {"MKW_GLITCH_DARK_FRAMES", Tier::Kill},
    {"MKW_GLITCH_RECORDER", Tier::Kill},
    {"MKW_GLOW", Tier::Test},
    {"MKW_GUEST_HEAP_CHECK", Tier::Diagnostic},
    {"MKW_GX_DL_DIGEST", Tier::Kill},
    {"MKW_GX_FIFO_FAST", Tier::Kill},
    {"MKW_GX_LAYOUT_HASH", Tier::Kill},
    {"MKW_GX_VTX_SHADOW", Tier::Kill},
    {"MKW_GX_VTX_SHADOW_DL", Tier::Kill},
    {"MKW_GX_VTX_SHADOW_DLCACHE", Tier::Kill},
    {"MKW_GX_VTX_SHADOW_FAST", Tier::Kill},
    {"MKW_GX_VTX_SHADOW_INLINE", Tier::Kill},
    {"MKW_HUD_GROUP_NATIVE", Tier::Kill},
    {"MKW_HUD_SIZE", Tier::Setting},
    {"MKW_HUMAN_PLAYERS", Tier::Test},
    {"MKW_LIGHT_ICONS", Tier::OptIn},
    {"MKW_LOD_KART_FAR", Tier::Kill},
    {"MKW_LOD_STUDY", Tier::Diagnostic},
    {"MKW_LOD_STUDY_DIR", Tier::Diagnostic},
    {"MKW_MENU_BOOT", Tier::Test},
    {"MKW_MENU_INTERPOLATION", Tier::Test},
    {"MKW_MENU_LAYOUT_DATA", Tier::OptIn},
    {"MKW_MENU_RULES", Tier::Test},
    {"MKW_MIRROR_WINDOW", Tier::OptIn},
    {"MKW_MODS_DIR", Tier::OptIn},
    {"MKW_NIGHT_RACER_LIGHTING", Tier::Test},
    {"MKW_PACE_TRACE", Tier::Diagnostic},
    {"MKW_PAD_HEALTH", Tier::Diagnostic},
    {"MKW_PAD_WIRELESS_FRIENDLY", Tier::OptIn},
    {"MKW_PERF_SAMPLE", Tier::Diagnostic},
    {"MKW_PERF_SAMPLE_DELAY", Tier::Diagnostic},
    {"MKW_PERF_SAMPLE_FOCUS", Tier::Diagnostic},
    {"MKW_PERF_SAMPLE_FUNC", Tier::Diagnostic},
    {"MKW_PERF_SAMPLE_THREAD", Tier::Diagnostic},
    {"MKW_PERF_SAMPLE_TOP", Tier::Diagnostic},
    {"MKW_PERF_SAMPLE_WINDOW", Tier::Diagnostic},
    {"MKW_PERF_STATS", Tier::Diagnostic},
    {"MKW_PICK_CARDS", Tier::Kill},
    {"MKW_PROCESS_PRIORITY", Tier::Setting},
    {"MKW_RACE_DETERMINISTIC", Tier::Test},
    {"MKW_RACE_MEMDIFF", Tier::Diagnostic},
    {"MKW_RACE_PLAY", Tier::Test},
    {"MKW_RACE_RECORD", Tier::Test},
    {"MKW_RACE_REWIND", Tier::Test},
    {"MKW_RACE_STATE_TRACE", Tier::Diagnostic},
    {"MKW_RACE_TRACE", Tier::Diagnostic},
    {"MKW_RESULTS_EXPORT", Tier::Kill},
    {"MKW_SHADER_WARMUP_WAIT", Tier::Kill},
    {"MKW_SIMPLE_LOG", Tier::Diagnostic},
    {"MKW_SIMPLE_RT_TRICK", Tier::OptIn},
    {"MKW_SND_NATIVE_VOICE", Tier::OptIn},
    {"MKW_SOLO_PLAYER", Tier::Setting},
    {"MKW_SOLO_TESTING", Tier::Setting},
    {"MKW_TEST_ALERT_MEASURE", Tier::Diagnostic},
    {"MKW_TEST_CPU_CLASH", Tier::Test},
    {"MKW_TEST_END_RACE", Tier::Test},
    {"MKW_TEST_EXTRA_MII", Tier::Test},
    {"MKW_TEST_FAST", Tier::Test},
    {"MKW_TEST_FRAMERATE_FLIP", Tier::Test},
    {"MKW_TEST_HEAP_OVERRUN", Tier::Test},
    {"MKW_TEST_HOLD", Tier::Test},
    {"MKW_TEST_HUD_POPUP", Tier::Test},
    {"MKW_TEST_JUMP_PAGE", Tier::Test},
    {"MKW_TEST_KART_DIFF", Tier::Test},
    {"MKW_TEST_LIVE_VIDEO", Tier::Test},
    {"MKW_TEST_MENU_PLAYERS", Tier::Test},
    {"MKW_TEST_NATIVE_CRASH", Tier::Test},
    {"MKW_TEST_NO_POSE", Tier::Test},
    {"MKW_TEST_NO_VOICE", Tier::Test},
    {"MKW_TEST_PADS", Tier::Test},
    {"MKW_TEST_PAD_DROP", Tier::Test},
    {"MKW_TEST_PAD_START", Tier::Test},
    {"MKW_TEST_POW", Tier::Test},
    {"MKW_TEST_RESOLUTION", Tier::Test},
    {"MKW_TEST_RESULTS_PAGES", Tier::Test},
    {"MKW_TEST_ROUND_FROM_CHARS", Tier::Test},
    {"MKW_TEST_SIMPLE", Tier::Test},
    {"MKW_TEST_SIMPLE_RESETUP", Tier::Test},
    {"MKW_TEST_SKIP_INTRO", Tier::Test},
    {"MKW_TEST_SOUNDLOG", Tier::Diagnostic},
    {"MKW_TEST_STALE_VIEW", Tier::Test},
    {"MKW_TEST_STICK", Tier::Test},
    {"MKW_TEST_TRIGGER", Tier::Test},
    {"MKW_TEST_TRIGGER_LOG", Tier::Diagnostic},
    {"MKW_TEXTURE_DETAIL", Tier::Test},
    {"MKW_TIMEBASE_TRACE", Tier::Diagnostic},
    {"MKW_TRIGGER_CLICK", Tier::Setting},
    {"MKW_TWELVE_BATTLE", Tier::Kill},
    {"MKW_TWELVE_LAKITU", Tier::Test},
    {"MKW_TWELVE_NO_PICKS", Tier::Test},
    {"MKW_TWELVE_PICK_ROUND", Tier::Test},
    {"MKW_TWELVE_TEN", Tier::Test},
    {"MKW_TWELVE_VIEW", Tier::Test},
    {"MKW_TWO_PLAYER_VERTICAL", Tier::OptIn},
    {"MKW_UNLOCK_ALL", Tier::Setting},
    {"MKW_VEHICLE_GRID", Tier::OptIn},
    {"MKW_VIEW_CHECK", Tier::Diagnostic},
    {"MKW_VIEW_MATRIX_BATCH", Tier::OptIn},
    {"MKW_VI_DISPLAY_LOCK", Tier::Kill},
};

// kSwitches is sorted by name (checked once in Apply), so this is a binary search.
const Entry* Find(const char* name) {
    const Entry* begin = std::begin(kSwitches);
    const Entry* end = std::end(kSwitches);
    const Entry* it = std::lower_bound(begin, end, name,
                                       [](const Entry& e, const char* n) { return std::strcmp(e.name, n) < 0; });
    return it != end && std::strcmp(it->name, name) == 0 ? it : nullptr;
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

// The values Get answers with, one per kSwitches entry, taken at the end of Apply (never freed).
const char* g_values[sizeof(kSwitches) / sizeof(kSwitches[0])] = {};
std::atomic<bool> g_applied{false};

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
        const Entry* e = Find(name.c_str());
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
    for (size_t i = 1; i < sizeof(kSwitches) / sizeof(kSwitches[0]); ++i) {
        if (std::strcmp(kSwitches[i - 1].name, kSwitches[i].name) >= 0) { // Find's binary search needs this
            RT_LOGF(RT_TAG_RUNTIME, "env: switch table out of order at %s (env_switches.cpp)%c", kSwitches[i].name, 10);
        }
    }
    // MKW_MENU_BOOT (boot_menu.cpp) walks the menus with port 1 alone: players 2-N are solo testing's
    // stand-ins, so it turns solo testing on unless MKW_SOLO_TESTING is given.
    if (const char* menu = std::getenv("MKW_MENU_BOOT"); menu != nullptr && *menu != 0) {
        const char* solo = std::getenv("MKW_SOLO_TESTING");
        if (solo == nullptr || *solo == 0) {
#if defined(_WIN32)
            _putenv_s("MKW_SOLO_TESTING", "1");
#else
            setenv("MKW_SOLO_TESTING", "1", 1);
#endif
            RT_LOGF(RT_TAG_RUNTIME, "env: MKW_SOLO_TESTING=1 (implied by MKW_MENU_BOOT)%c", 10);
        }
    }
    // Every listed switch's value from here on (Get), after the test switches were dropped.
    for (size_t i = 0; i < sizeof(kSwitches) / sizeof(kSwitches[0]); ++i) {
        const char* v = std::getenv(kSwitches[i].name);
        g_values[i] = v != nullptr ? (new std::string(v))->c_str() : nullptr;
    }
    g_applied.store(true, std::memory_order_release);
}

const std::vector<std::string>& InEffect() { return InEffectList(); }

const char* Get(const char* name) {
    if (!g_applied.load(std::memory_order_acquire)) {
        static std::atomic<bool> s_logged{false};
        if (!s_logged.exchange(true)) {
            RT_LOGF(RT_TAG_RUNTIME, "env: %s read before EnvSwitches::Apply (answered from the environment)\n", name);
        }
        return std::getenv(name);
    }
    const Entry* e = Find(name);
    if (e == nullptr) {
        RT_LOGF(RT_TAG_RUNTIME, "env: %s is read but not in the switch table (env_switches.cpp)\n", name);
        return std::getenv(name);
    }
    return g_values[static_cast<size_t>(e - kSwitches)];
}

} // namespace EnvSwitches
