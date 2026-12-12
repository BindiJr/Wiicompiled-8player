#include "settings_overlay.h"
#include "hle/input/pad_hle.h"
#include "env_switches.h"
#include "gx_worker.h"
#include "audio_backend.h"
#include "aurora_events.h"
#include "controller_button_names.h"
#include "controller_mapping_wizard.h"
#include "input_bindings.h"
#include "motion_trick.h"
#include "game_graphics_options.h"
#include "hle_stubs.h"
#include "music_attenuation.h"
#include "problem_report.h"
#include "perf_stats.h"
#include "system_bridge.h"
#include "runtime_config.h"
#include "runtime_log.h"
#include "runtime_product.h"
#include "update_notice.h"
#include "wiimote_host.h"
#include "hle/eight_view_tv_board.h"
#include "hle/eight_view_hud_tune.h"

#include <future>
#include <imgui.h>
#include <SDL3/SDL_events.h>
#include <aurora/pad_cache.h>
#include <SDL3/SDL_gamepad.h>
#include <SDL3/SDL_keyboard.h>
#include <SDL3/SDL_mouse.h>
#include <SDL3/SDL_scancode.h>
#include <SDL3/SDL_timer.h>

#include <array>
#include <algorithm>
#include <atomic>
#include <cctype>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <iostream>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#include <Windows.h>
#include <shellapi.h>
#endif

#include <dolphin/pad.h>

// The face button playing GC A/B/X/Y on this pad, by printed label (pad.cpp).
#include <dolphin/vi.h>
#include <aurora/aurora.h>
#include <aurora/gfx.h>

extern "C" int g_gxFrameCount;

void EightViewRequestEndRace(); // hle/eight_view_mode.cpp: test switch MKW_TEST_END_RACE (F9)

// Defined in runtime/src/hle/audio/ax_mix.cpp. That header is private to the HLE
// directory and is not on this target's include path.
namespace AxDspHle {
void SetMixWorkerEnabled(bool enabled);
}
void PipelinePopInLogTick() noexcept; // hle/pipeline_popin_log.cpp (audit T4)

const char* SplitScreenFrameRateLabel(); // split_screen_experiment.cpp

// Controller connection health (input/pad_health.cpp).
std::vector<std::string> PAD_HLE_HealthLines();

void GxApplyNightRacerLighting(uint32_t preset); // gx_bloom.cpp: night racer lighting (the F10 video menu applies a change)
void GxApplyBloomRacerMask(bool enabled);        // gx_bloom.cpp: the glow leaves racers out (F10 > Picture > Advanced)

namespace settings_overlay {
namespace {

const char* GraphicsApiDisplayName() {
    switch (aurora_get_backend()) {
    case BACKEND_D3D11: return "Direct3D 11";
    case BACKEND_D3D12: return "Direct3D 12";
    case BACKEND_METAL: return "Metal";
    case BACKEND_VULKAN: return "Vulkan";
    case BACKEND_OPENGL: return "OpenGL";
    case BACKEND_OPENGLES: return "OpenGL ES";
    case BACKEND_WEBGPU: return "WebGPU";
    case BACKEND_NULL: return "Null";
    case BACKEND_AUTO: return "Automatic";
    }
    return "Unknown";
}

bool g_topBarVisible = false;
bool g_exitPromptOpen = false;
bool g_restartPromptOpen = false;
bool g_rumbleEnabled = RuntimeConfigFile::RumbleEnabled(true);
int g_controllerPort = 0;
float g_resolutionScale = RuntimeConfigFile::ResolutionMultiplier(1.0f);
int g_audioVolumePercent = static_cast<int>(std::lround(RuntimeConfigFile::AudioVolume(1.0f) * 100.0f));
int g_musicVolumePercent = static_cast<int>(std::lround(RuntimeConfigFile::MusicVolume(1.0f) * 100.0f));
int g_soundEffectsVolumePercent =
    static_cast<int>(std::lround(RuntimeConfigFile::SoundEffectsVolume(1.0f) * 100.0f));
int g_uiVolumePercent = static_cast<int>(std::lround(RuntimeConfigFile::UiVolume(1.0f) * 100.0f));
int g_voicesVolumePercent = static_cast<int>(std::lround(RuntimeConfigFile::VoicesVolume(1.0f) * 100.0f));
bool g_audioMuted = RuntimeConfigFile::AudioMuted(false);
int32_t g_muteHotkey = RuntimeConfigFile::MuteHotkey(SDL_SCANCODE_BACKSLASH);
bool g_audioMixWorker = RuntimeConfigFile::AudioMixWorkerEnabled(true);
bool g_attenuateMusicWhenMediaPlays = RuntimeConfigFile::AttenuateMusicWhenMediaPlays(false);
int FrameInterpolationModeFor(uint32_t fps) {
    switch (fps) {
    case 120:
        return 1;
    case 180:
        return 2;
    case 240:
        return 3;
    case 300:
        return 4;
    case 360:
        return 5;
    default:
        return 0;
    }
}
// The saved choice; MKW_FRAME_INTERPOLATION=0|120|180|... overrides it for the run, applied in
// InitializeRuntimeSettings (after EnvSwitches::Apply: this initializer runs before main). The 30 -> 60
// interpolation of split-screen races is the split-screen frame rate setting instead.
int g_frameInterpolationMode = FrameInterpolationModeFor(RuntimeConfigFile::FrameInterpolationFps(0));
// Set by the split-screen frame rate controller (split_screen_experiment.cpp) for the current race:
// -1 the user's interpolation choice, 0 off, 60 at least 60 (the game runs at 30 there).
int g_raceInterpolationOverride = -1;
int g_displayMode = [] {
    const std::string mode = RuntimeConfigFile::DisplayMode("windowed");
    if (mode == "borderless") {
        return static_cast<int>(AURORA_DISPLAY_MODE_BORDERLESS);
    }
    if (mode == "exclusive") {
        return static_cast<int>(AURORA_DISPLAY_MODE_EXCLUSIVE);
    }
    return static_cast<int>(AURORA_DISPLAY_MODE_WINDOWED);
}();
bool g_skipUnreadyPipelines = RuntimeConfigFile::SkipUnreadyPipelines(true);
bool g_vsync = RuntimeConfigFile::Vsync();
// Anti-aliasing: MSAA samples (1 = off) take effect at the next start; forced anisotropy at once.
int g_msaaChoice = [] {
    switch (RuntimeConfigFile::Msaa()) {
    case 2: return 1;
    case 4: return 2;
    case 8: return 3;
    default: return 0;
    }
}();
// Live changes (MSAA samples, per-pixel lighting 0/1) the menu asks for; ApplyLiveVideoChanges applies
// them between two frames. 0 / -1 = none.
std::atomic<uint32_t> g_liveMsaaRequest{0};
std::atomic<int> g_livePerPixelLightingRequest{-1};
bool g_forceAnisotropy = RuntimeConfigFile::ForceAnisotropy();
// Per-pixel lighting (doc 55): applied before the first pipeline is built; a change takes effect at the next start.
const bool g_perPixelLightingAtStart = [] {
    const bool enabled = RuntimeConfigFile::PerPixelLighting(false);
    aurora_set_per_pixel_lighting(enabled);
    return enabled;
}();
bool g_perPixelLighting = g_perPixelLightingAtStart;
// Texture detail (doc 82): applied before the first texture and pipeline.
bool g_textureDetailSharp = [] {
    const bool sharp = RuntimeConfigFile::TextureDetailSharp(false);
    aurora_set_texture_detail(sharp);
    return sharp;
}();
// Softer shadow edges (doc 55): blur radius of the game's shadow mask, in Wii pixels.
constexpr float kShadowSoftRadius = 2.0f;
bool g_shadowSoftEdges = [] {
    const bool enabled = RuntimeConfigFile::ShadowSoftEdges(false);
    aurora_set_shadow_soft_edges(enabled ? kShadowSoftRadius : 0.f);
    return enabled;
}();
// Bloom strength in percent of the game's own (doc 57; read by the bloom hook, gx_bloom.cpp).
int g_bloomStrength = static_cast<int>(RuntimeConfigFile::BloomStrength(100u));
// Bloom threshold and blur (doc 57; aurora redraws the game's glow textures).
bool g_bloomSoftThreshold = [] {
    const bool enabled = RuntimeConfigFile::BloomSoftThreshold();
    aurora_set_bloom_soft_threshold(enabled);
    return enabled;
}();
bool g_bloomModernBlur = [] {
    const bool enabled = RuntimeConfigFile::BloomModernBlur();
    aurora_set_bloom_modern_blur(enabled);
    return enabled;
}();
// Racer light at night ([video] racer_light, doc 57 night readability): bit 1 soft (the light maps' highlights rolled
// off), bit 2 crisp (light-map lookups per pixel), bit 4 bloom keeps racers out. gx_bloom.cpp applies the saved
// value at the first light map; the menu applies a change at once.
uint32_t g_nightRacerLighting = RuntimeConfigFile::NightRacerLighting(1u); // G7: 0 original, 1 balanced, 2 subtle
// The glow leaves racers out ([video] bloom_racer_mask, U3; gx_bloom.cpp applies the saved value at start).
bool g_bloomRacerMask = RuntimeConfigFile::BloomRacerMask();
// Kart shadows fade out with distance and height instead of popping (doc 55; read by the shadow hook).
bool g_shadowFade = RuntimeConfigFile::ShadowFade(false);
// Shadows fade where they fall on walls (doc 55; aurora rebuilds the surface direction from the depth).
bool g_shadowWallFade = [] {
    const bool enabled = RuntimeConfigFile::ShadowWallFade(false);
    aurora_set_shadow_wall_fade(enabled);
    return enabled;
}();
bool g_disableCopyFilter = RuntimeConfigFile::DisableCopyFilter(true);
bool g_showFps = RuntimeConfigFile::ShowFps(true);
// The debug overlay is a hidden option: only `[video] debug_options = true` shows it, and without
// that it stays off even if debug_overlay was saved as true earlier.
const bool g_debugOptions = RuntimeConfigFile::DebugOptions(false);
bool g_debugOverlay = g_debugOptions && RuntimeConfigFile::DebugOverlay(false);
bool g_lateTickStart = RuntimeConfigFile::LateTickStart(false);
bool g_vblankPacedPresents = RuntimeConfigFile::VblankPacedPresents(false);
bool g_forceAspect = RuntimeConfigFile::ForceAspectEnabled();
bool g_widescreen = RuntimeConfigFile::WidescreenEnabled(true);
#if defined(__APPLE__)
bool g_metalFxSpatialUpscaling = RuntimeConfigFile::MetalFxSpatialUpscaling(false);
#endif
uint32_t g_disabledPostProcessingPaths = RuntimeConfigFile::DisabledPostProcessingPaths(0);
std::array<int32_t, PAD_MAX_CONTROLLERS> g_configuredControllerIndices = [] {
    std::array<int32_t, PAD_MAX_CONTROLLERS> indices{};
    indices.fill(std::numeric_limits<int32_t>::min());
    return indices;
}();

using ControllerNames::kNativeButtons;
using ControllerNames::NativeButtonItem;
constexpr const auto& kControllerButtons = ControllerNames::kGameCubeButtons;
// Per-player bindings persist as [controller] "<key>_<player>"; keep the config side's player count
// honest against aurora's player slots (8: ports 1-4, then players 5-8).
static_assert(RuntimeConfigFile::kControllerPortCount == PAD_MAX_CONTROLLERS);

// Classic Controller Pro layout, indexed like kControllerButtons: the SNES-style
// diamond (A right, B bottom, X top, Y left) with digital bumpers driving the GC
// triggers and Z on Back/Select (the same home the NSO GC default gives it).
constexpr std::array<const char*, PAD_BUTTON_COUNT> kClassicProPreset = {
    "east",           // A
    "south",          // B
    "north",          // X
    "west",           // Y
    "start",          // Start
    "back",           // Z
    "left_shoulder",  // L
    "right_shoulder", // R
    "dpad_up", "dpad_down", "dpad_left", "dpad_right",
};

// PlayStation layout: bumpers drive the GC triggers, Z moves to Create/Share.
constexpr std::array<const char*, PAD_BUTTON_COUNT> kPlayStationPreset = {
    "south", "east", "west", "north", "start", "back",
    "left_shoulder", "right_shoulder",
    "dpad_up", "dpad_down", "dpad_left", "dpad_right",
};

struct ResolutionItem {
    const char* label;
    float scale;
};

using Clock = std::chrono::steady_clock;

constexpr auto kCursorAutoHideDelay = std::chrono::seconds(5);
Clock::time_point g_lastMouseActivity{Clock::now()};
bool g_cursorHidden = false;

constexpr std::array<std::string_view, 3> kDisplayModeConfigNames = {
    "windowed", "borderless", "exclusive",
};

uint64_t g_presentedFrame = 0;
std::atomic_bool g_strapInputAccepted = false;
std::atomic_uint64_t g_startupDismissFrame = UINT64_MAX;
constexpr uint64_t kStrapTransitionCoverFrames = 60;
std::atomic_bool g_bootShadersReady = false;
bool g_bootShaderNotice = false;
// Game audio stays silent while the start-up cover is up (see AudioBackend::SetStartupHold).
bool g_startupAudioHeld = false;
Clock::time_point g_bootShaderWaitStart{};
constexpr uint32_t kBootShaderNoticeThreshold = 100;
constexpr auto kBootShaderWaitLimit = std::chrono::minutes(3);

constexpr std::array<ResolutionItem, 8> kResolutions = {{
    {"Auto", 0.0f}, {"1x (Wii)", 1.0f}, {"1.5x", 1.5f}, {"2x", 2.0f},
    {"3x", 3.0f}, {"4x", 4.0f}, {"6x", 6.0f}, {"8x", 8.0f},
}};

// "3x (2962x1584)": the choice with the size it renders at in this window (doc 55).
std::string ResolutionLabelWithSize(const ResolutionItem& item) {
    const AuroraRenderSize size = aurora_get_render_size_for_scale(item.scale);
    if (size.width == 0 || size.height == 0) {
        return item.label;
    }
    return std::string(item.label) + " (" + std::to_string(size.width) + "x" + std::to_string(size.height) + ")";
}

// One line on how the chosen render size reaches the screen: as is, shrunk, or enlarged.
std::string ResolutionShownNote(float scale) {
    const AuroraRenderSize size = aurora_get_render_size_for_scale(scale);
    if (size.picture_width == 0 || size.picture_height == 0 || size.shown_width == 0 || size.shown_height == 0) {
        return {};
    }
    // The picture is the part of the render the game shows (its display copy), not all of it.
    const std::string shown = std::to_string(size.shown_width) + "x" + std::to_string(size.shown_height);
    const float sx = static_cast<float>(size.picture_width) / static_cast<float>(size.shown_width);
    const float sy = static_cast<float>(size.picture_height) / static_cast<float>(size.shown_height);
    const float s = std::min(sx, sy);
    char buffer[200];
    if (std::fabs(sx - 1.f) < 0.01f && std::fabs(sy - 1.f) < 0.01f) {
        std::snprintf(buffer, sizeof(buffer), "Shown at %s, one drawn pixel per screen pixel.", shown.c_str());
    } else if (s >= 1.f) {
        std::snprintf(buffer, sizeof(buffer), "Shown at %s: drawn %.1fx larger and shrunk (sharper, more GPU work).",
                      shown.c_str(), s);
    } else {
        std::snprintf(buffer, sizeof(buffer), "Shown at %s: drawn smaller and enlarged %.1fx (softer).",
                      shown.c_str(), 1.f / s);
    }
    std::string note = buffer;
    if (std::fabs(sy / sx - 1.f) > 0.02f) {
        std::snprintf(buffer, sizeof(buffer), sy > sx ? " Widened %.2fx (the Wii's pixel shape)."
                                                       : " Narrowed %.2fx (the Wii's pixel shape).",
                      sy > sx ? sy / sx : sx / sy);
        note += buffer;
    }
    return note;
}

// The resolution the menu marks as recommended: about twice the window's width (supersampling, shrunk
// with the area downscale), capped at the largest choice. Event PCs vary, so it is a hint, not the default.
float RecommendedResolutionScale() {
    const ImGuiIO& io = ImGui::GetIO();
    const float windowWidth = io.DisplaySize.x * (io.DisplayFramebufferScale.x > 0.f ? io.DisplayFramebufferScale.x : 1.f);
    constexpr float kWiiWidth = 640.f;
    for (const auto& item : kResolutions) {
        if (item.scale > 0.f && kWiiWidth * item.scale >= 2.f * windowWidth - 1.f) {
            return item.scale;
        }
    }
    return kResolutions.back().scale;
}

constexpr std::array<uint32_t, 6> kFrameInterpolationTargetFps{0, 120, 180, 240, 300, 360};

// The interpolation target aurora gets: the user's choice, unless the split-screen frame rate
// controller overrides it for the current race.
uint32_t EffectiveInterpolationFps() {
    const uint32_t user = kFrameInterpolationTargetFps[static_cast<size_t>(g_frameInterpolationMode)];
    if (g_raceInterpolationOverride == 0) {
        return 0;
    }
    if (g_raceInterpolationOverride > 0) {
        return std::max<uint32_t>(user, static_cast<uint32_t>(g_raceInterpolationOverride));
    }
    return user;
}

void ApplyInterpolationFps() {
    GX_SYNC_INLINE();
    aurora_set_frame_interpolation_fps(EffectiveInterpolationFps());
}

bool IsHighResolutionScale(float scale) {
    return std::fabs(scale - 6.0f) < 0.001f || std::fabs(scale - 8.0f) < 0.001f;
}

bool IsHighFrameRateMode() {
    return kFrameInterpolationTargetFps[static_cast<size_t>(g_frameInterpolationMode)] > 60;
}

void SetResolutionScale(float scale) {
    GX_SYNC_INLINE();
    g_resolutionScale = scale;
    VISetFrameBufferScale(scale);
    RuntimeConfigFile::SetResolutionMultiplier(scale);
}

// Set when smooth motion above 60 fps lowered the sharpness (6x and 8x don't run with it); the Picture and Frame
// rate menus show it instead of changing the setting silently (doc 77).
std::string g_resolutionLimitNote;

void LimitResolutionForFrameRate() {
    if (IsHighFrameRateMode() && IsHighResolutionScale(g_resolutionScale)) {
        char note[160];
        std::snprintf(note, sizeof(note), "Sharpness lowered from %gx to 4x: 6x and 8x don't run with smooth motion "
                      "above 60 fps.", static_cast<double>(g_resolutionScale));
        g_resolutionLimitNote = note;
        SetResolutionScale(4.0f);
    }
}

using ControllerNames::FindNativeButton;

uint32_t ConfiguredNativeButton(const NativeButtonItem& item, const std::string& token) {
    if (!PADIsAxisButton(item.nativeButton)) return item.nativeButton;
    const size_t separator = token.find('@');
    if (separator == std::string::npos) return item.nativeButton;
    uint32_t threshold = 0;
    const char* end = token.data() + token.size();
    const auto parsed = std::from_chars(token.data() + separator + 1, end, threshold);
    if (parsed.ec != std::errc{} || parsed.ptr != end || threshold < 1 || threshold > 100)
        return item.nativeButton;
    return PADAxisButtonIdentity(item.nativeButton) | (threshold << 8);
}

struct ControllerBindingPair {
    std::string primary;
    std::string secondary;
};


// Config values hold up to two comma-separated button names ("dpad_up" or
// "dpad_up,left_shoulder"); pressing either one counts as the GC button.
ControllerBindingPair SplitControllerBinding(const std::string& value) {
    const size_t comma = value.find(',');
    if (comma == std::string::npos) {
        return {ControllerNames::TrimToken(value), {}};
    }
    return {ControllerNames::TrimToken(value.substr(0, comma)), ControllerNames::TrimToken(value.substr(comma + 1))};
}

using ControllerNames::NativeButtonForValue;

std::string NativeBindingConfig(uint32_t binding) {
    std::string value = NativeButtonForValue(binding).configName;
    if (PADIsAxisButton(binding)) value += '@' + std::to_string(PADAxisButtonThreshold(binding));
    return value;
}


void SetTopBarVisible(bool visible) {
    if (g_topBarVisible == visible) {
        return;
    }
    g_topBarVisible = visible;
}

// Aurora's defaults go by button position, and differ by pad: its Xbox table copies the GameCube's
// positions (GC B sits left of A, so Xbox X is B and Xbox B is X), its Switch Pro table puts GC A on
// the bottom button (labelled B on a Nintendo-style pad). Players 5-8 instead read the face buttons
// by their printed label (pad.cpp, PAD_HLE_LabelFaceButton). So that a pad gets the same layout
// whichever player it lands on, a port with nothing configured gets the base game's GameCube controls
// on the buttons carrying those letters (indexed like kControllerButtons; docs/8-player/
// 41-controller-layout.md): A accelerates, B brakes and drifts, X looks behind, RB is the GameCube Z
// (also look behind, on the GameCube's right shoulder), LT / RT are the analog L (items) and R
// (hop / drift; trigger_feel.cpp makes it press at the click, as on a GameCube pad), the D-pad does
// wheelies and tricks, Start pauses. F10 > Controls > "Right bumper does tricks" ([controller]
// right_bumper_trick) instead makes RB a second trick button and moves Z to View / Minus.
// A GameCube pad (adapter, NSO GameCube controller) keeps aurora's mapping, which is its real
// layout, and so does a single Joy-Con held sideways (no RB, no letters where the face buttons sit).
// (Before Dec 3, 2026 only Xbox pads got this; an 8BitDo in Switch mode on ports 1-4 had A and B
// swapped against the same pad on players 5-8, depending on which player it was given. From Dec 3
// to Dec 6, 2026 RB was always the trick button and Z sat on View.)

constexpr std::array<const char*, PAD_BUTTON_COUNT> kRacePreset = {
    nullptr,          // A: by label (PAD_HLE_LabelFaceButton)
    nullptr,          // B: by label
    nullptr,          // X: by label
    nullptr,          // Y: by label
    "start",          // Start
    "right_shoulder", // Z (where the GameCube has it); "back" with right_bumper_trick
    nullptr,          // L: keep aurora's (the analog trigger)
    nullptr,          // R: keep aurora's (the analog trigger)
    "dpad_up", "dpad_down", "dpad_left", "dpad_right",
};
constexpr const char* kTrickZ = "back";             // Z with right_bumper_trick
constexpr const char* kTrickAlt = "right_shoulder"; // second button for D-pad up with right_bumper_trick

bool KeepsAuroraLayout(SDL_Gamepad* gamepad) {
    switch (aurora_GetGamepadType(gamepad)) {
    case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_LEFT:
    case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_RIGHT:
        return true;
    default:
        return PAD_HLE_IsGameCubePad(gamepad);
    }
}

void ApplyLabelMatchedRaceDefaults(uint32_t port, uint32_t controllerIndex) {
    SDL_Gamepad* gamepad = PADGetSDLGamepadForIndex(controllerIndex);
    if (gamepad == nullptr || KeepsAuroraLayout(gamepad)) {
        return;
    }
    for (size_t i = 0; i < kControllerButtons.size(); ++i) {
        if (RuntimeConfigFile::PortControllerButton(port, i)) {
            return; // the user set up this port's buttons; leave all of them to the config
        }
    }
    const bool rbTrick = RuntimeConfigFile::RightBumperTrick();
    for (size_t i = 0; i < kControllerButtons.size(); ++i) {
        const uint16_t padButton = kControllerButtons[i].padButton;
        const SDL_GamepadButton face = PAD_HLE_LabelFaceButton(gamepad, padButton);
        if (face != SDL_GAMEPAD_BUTTON_INVALID) {
            PADSetButtonMapping(port, PADButtonMapping{static_cast<u32>(face), padButton});
        } else if (kRacePreset[i] == nullptr) {
            continue;
        } else if (const NativeButtonItem* native =
                       FindNativeButton(padButton == PAD_TRIGGER_Z && rbTrick ? kTrickZ : kRacePreset[i])) {
            PADSetButtonMapping(port, PADButtonMapping{native->nativeButton, padButton});
        }
        uint32_t alt = PAD_NATIVE_BUTTON_INVALID;
        if (padButton == PAD_BUTTON_UP && rbTrick) {
            if (const NativeButtonItem* native = FindNativeButton(kTrickAlt)) {
                alt = native->nativeButton;
            }
        }
        PADSetAltButtonMapping(port, PADButtonMapping{alt, padButton});
    }
    const char* name = aurora_GetGamepadName(gamepad);
    const auto position = [&](uint16_t padButton) {
        switch (PAD_HLE_LabelFaceButton(gamepad, padButton)) {
        case SDL_GAMEPAD_BUTTON_SOUTH: return "bottom";
        case SDL_GAMEPAD_BUTTON_EAST: return "right";
        case SDL_GAMEPAD_BUTTON_WEST: return "left";
        case SDL_GAMEPAD_BUTTON_NORTH: return "top";
        default: return "?";
        }
    };
    RT_LOG(RT_TAG_CONFIG) << "port " << (port + 1) << ": " << (name != nullptr ? name : "controller") << " (vid "
                          << std::hex << aurora_GetGamepadVendor(gamepad) << ", pid " << aurora_GetGamepadProduct(gamepad)
                          << std::dec << ", type " << static_cast<int>(aurora_GetGamepadType(gamepad))
                          << "), label-matched race layout: A " << position(PAD_BUTTON_A) << ", B "
                          << position(PAD_BUTTON_B)
                          << (rbTrick ? " (B brake/drift, X look behind, RB trick, View Z)"
                                      : " (GameCube: B brake/drift, X look behind, RB Z look behind)")
                          << std::endl;
}

// Stick dead zones by pad type (docs/8-player/45-dead-zones.md). The zone is applied radially and
// rescaled past it (adapter.cpp, apply_radial_dead_zone), and the game's own 15-unit zone is
// cancelled (pad.cpp, GameMainStickAxis), so this zone is the only one. The game steers in 15 steps,
// and the first step only comes 1/14 of the remaining travel past this zone, so a kart starts to
// steer at about zone + 6%: the values below put that at ~12% (Switch Pro), ~14% (PlayStation) and
// ~24% (everything else, as with aurora's old 8000, Microsoft's XInput figure).
// Only a port whose pad still has a default zone (aurora's 8000, an earlier test build's 3900, or one
// of these) gets its type's value, so a zone the user saved in the pad's .controller file stays.
// Triggers are not touched: trigger_feel.cpp relies on the click point.
constexpr uint16_t kWideStickDeadZone = 5900;        // ~18%: Xbox, GameCube, Joy-Cons, unknown
constexpr uint16_t kPreciseStickDeadZone = 2000;     // ~6%: Switch Pro, 8BitDo in Switch mode
constexpr uint16_t kPlayStationStickDeadZone = 2600; // ~8%: DualShock 4 / DualSense

uint16_t TypeStickDeadZone(SDL_Gamepad* gamepad) {
    const uint16_t vendor = aurora_GetGamepadVendor(gamepad);
    const uint16_t product = aurora_GetGamepadProduct(gamepad);
    if (vendor == 0x057e && (product == 0x0337 || product == 0x2073)) {
        return kWideStickDeadZone; // GameCube adapter / NSO GameCube pad (reports as a Switch Pro)
    }
    switch (aurora_GetGamepadType(gamepad)) {
    case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_PRO: return kPreciseStickDeadZone; // incl. 8BitDo in Switch mode
    case SDL_GAMEPAD_TYPE_PS3:
    case SDL_GAMEPAD_TYPE_PS4:
    case SDL_GAMEPAD_TYPE_PS5: return kPlayStationStickDeadZone;
    default: return kWideStickDeadZone; // Xbox, Joy-Cons (drift-prone), unknown
    }
}

bool IsDefaultStickDeadZone(uint16_t zone) {
    return zone == 8000 || zone == 3900 || zone == kWideStickDeadZone || zone == kPreciseStickDeadZone ||
           zone == kPlayStationStickDeadZone;
}

void ApplyTypeDeadZones(uint32_t port, uint32_t controllerIndex) {
    SDL_Gamepad* gamepad = PADGetSDLGamepadForIndex(controllerIndex);
    PADDeadZones* zones = gamepad != nullptr ? PADGetDeadZones(port) : nullptr;
    if (zones == nullptr || !IsDefaultStickDeadZone(zones->stickDeadZone) ||
        !IsDefaultStickDeadZone(zones->substickDeadZone)) {
        return; // no pad, or the user saved their own zone for this pad
    }
    const uint16_t zone = TypeStickDeadZone(gamepad);
    if (zones->stickDeadZone == zone && zones->substickDeadZone == zone) {
        return;
    }
    zones->stickDeadZone = zone;
    zones->substickDeadZone = zone;
    RT_LOG(RT_TAG_CONFIG) << "port " << (port + 1) << ": stick dead zone " << (zone * 100 / 32767) << "% (type "
                          << static_cast<int>(aurora_GetGamepadType(gamepad)) << ")" << std::endl;
}

void ApplyConfiguredMappings() {
    for (uint32_t port = 0; port < PAD_MAX_CONTROLLERS; ++port) {
        const int32_t controllerIndex = PADGetIndexForPort(port);
        if (controllerIndex == g_configuredControllerIndices[port]) {
            continue;
        }
        g_configuredControllerIndices[port] = controllerIndex;
        if (controllerIndex < 0) {
            continue;
        }
        ApplyTypeDeadZones(port, static_cast<uint32_t>(controllerIndex));
        // The [controller] bindings are positional and describe whatever pad the
        // user set them up with (usually an Xbox layout: a = south), so they are
        // per-port overrides over a shared fallback. A Wii U Pro Controller has a
        // fixed, known layout (A on the east position) that aurora already maps
        // by name; applying configured bindings on top swaps A/B and X/Y.
        if (const char* name = PADGetNameForControllerIndex(static_cast<uint32_t>(controllerIndex));
            name != nullptr && std::string_view(name).find("Wii U Pro") != std::string_view::npos) {
            continue;
        }

        uint32_t count = 0;
        if (PADGetButtonMappings(port, &count) == nullptr || count != PAD_BUTTON_COUNT) {
            continue;
        }
        ApplyLabelMatchedRaceDefaults(port, static_cast<uint32_t>(controllerIndex));
        for (size_t i = 0; i < kControllerButtons.size(); ++i) {
            const auto& configured = RuntimeConfigFile::PortControllerButton(port, i);
            if (!configured) {
                continue;
            }
            const ControllerBindingPair binding = SplitControllerBinding(*configured);
            if (const NativeButtonItem* native = FindNativeButton(binding.primary)) {
                PADSetButtonMapping(port, PADButtonMapping{ConfiguredNativeButton(*native, binding.primary), kControllerButtons[i].padButton});
            } else {
                RT_LOG(RT_TAG_CONFIG) << "Unknown controller." << kControllerButtons[i].configKey
                          << " button '" << binding.primary << "'" << std::endl;
            }
            uint32_t altNative = PAD_NATIVE_BUTTON_INVALID;
            if (!binding.secondary.empty()) {
                if (const NativeButtonItem* native = FindNativeButton(binding.secondary)) {
                    altNative = ConfiguredNativeButton(*native, binding.secondary);
                } else {
                    RT_LOG(RT_TAG_CONFIG) << "Unknown controller." << kControllerButtons[i].configKey
                              << " secondary button '" << binding.secondary << "'" << std::endl;
                }
            }
            PADSetAltButtonMapping(port, PADButtonMapping{altNative, kControllerButtons[i].padButton});
        }
    }
}

bool g_wiiRemotesEnabled = RuntimeConfigFile::WiiRemotesEnabled();
const bool g_wiiRemotesAtLaunch = g_wiiRemotesEnabled;
bool g_wiiRemotesSaveFailed = false;
bool g_wiiAutoPair = RuntimeConfigFile::WiiAutoPairEnabled(true);
bool g_wiiSensorBarAbove = RuntimeConfigFile::WiiSensorBarAbove(false);
int g_wiiIrSensitivity = RuntimeConfigFile::WiiIrSensitivity(3);


constexpr float kControllerMenuWidth = 460.0f;

void PushMenuTextWrap() {
    ImGui::PushTextWrapPos(0.0f);
}

std::string WiiRemoteLabel(const Wiimote::SlotInfo& info) {
    std::string label = info.model;
    if (!info.extension.empty()) {
        label += " + " + info.extension;
    }
    return label;
}

// Wireless-friendly rumble (input/pad_health.cpp, doc 40 C1): fewer rumble messages for Bluetooth pads. Under
// "Controller vibration", greyed while vibration is off (doc 77). The connection measurement is in F10 > Testing.
void DrawWirelessFriendlyRumble() {
    ImGui::Indent();
    bool friendly = PAD_HLE_WirelessFriendly();
    ImGui::BeginDisabled(!g_rumbleEnabled);
    if (ImGui::Checkbox("Fewer rumble messages (for wireless controllers)", &friendly)) {
        PAD_HLE_SetWirelessFriendly(friendly);
    }
    ImGui::EndDisabled();
    if (!g_rumbleEnabled) {
        ImGui::SameLine();
        ImGui::TextDisabled("(needs Controller vibration on)");
    }
    ImGui::Unindent();
}

// Pairing, the console's Wii Remote settings and the driver switch; applies to every remote.
void DrawWiiRemoteSetup() {
    if (!ImGui::CollapsingHeader("Wii Remote setup (Bluetooth)")) {
        return;
    }
    ImGui::Indent();
    // The on/off switch first: the rest is greyed while it is off (doc 77).
    if (ImGui::Checkbox("Use Wii Remotes", &g_wiiRemotesEnabled)) {
        g_wiiRemotesSaveFailed = !RuntimeConfigFile::SetWiiRemotesEnabled(g_wiiRemotesEnabled);
        if (g_wiiRemotesSaveFailed) g_wiiRemotesEnabled = !g_wiiRemotesEnabled;
        g_restartPromptOpen = g_wiiRemotesEnabled != g_wiiRemotesAtLaunch && !g_wiiRemotesSaveFailed;
    }
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("Takes effect after restarting the game. Turn this off to use a Wii U Pro Controller as a gamepad.");
    }
    if (g_wiiRemotesSaveFailed) {
        ImGui::TextColored(ImVec4(1.0f, 0.4f, 0.4f, 1.0f), "Could not save this setting to Config.toml.");
    }
    if (g_wiiRemotesEnabled != g_wiiRemotesAtLaunch) {
        ImGui::TextColored(ImVec4(1.0f, 0.75f, 0.25f, 1.0f), "Restart the game to apply this change.");
    }
    ImGui::BeginDisabled(!g_wiiRemotesEnabled);
    if (!g_wiiRemotesEnabled) {
        ImGui::TextDisabled("The options below need Use Wii Remotes on.");
    }
    PushMenuTextWrap();
    const std::string notice = Wiimote::PlatformNotice();
    if (!notice.empty()) {
        ImGui::TextColored(ImVec4(1.0f, 0.75f, 0.25f, 1.0f), "%s", notice.c_str());
    }
    const Wiimote::PairingInfo pairing = Wiimote::Pairing();
    if (pairing.supported) {
        ImGui::TextUnformatted("Press the red SYNC button (or 1 and 2) on the Wii Remote, like on a Wii.");
        ImGui::TextDisabled("Paired before? Just press any button on it.");
    } else if (g_wiiRemotesEnabled) {
        ImGui::TextUnformatted("Pair the Wii Remote in your system's Bluetooth settings, then press any button on it.");
    }
    ImGui::PopTextWrapPos();
    ImGui::BeginDisabled(!pairing.supported);
    if (ImGui::Button("Pair a Wii Remote")) {
        Wiimote::StartPairing();
    }
    ImGui::EndDisabled();
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("Searches for a minute, like pressing SYNC on the console.");
    }
    ImGui::SameLine();
    if (pairing.searching) {
        ImGui::TextDisabled("Searching...");
    } else if (!pairing.status.empty()) {
        ImGui::TextDisabled("%s", pairing.status.c_str());
    }
    if (const size_t waiting = Wiimote::WaitingRemotes(); waiting != 0) {
        ImGui::TextDisabled("%zu more Wii Remote%s connected; joins when a player leaves.", waiting,
                            waiting == 1 ? "" : "s");
    }
    if (ImGui::Checkbox("Look for Wii Remotes automatically", &g_wiiAutoPair)) {
        RuntimeConfigFile::SetWiiAutoPairEnabled(g_wiiAutoPair);
    }
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("While no Wii Remote is connected, keep searching for one in pairing mode.\n"
                          "Searching can briefly disturb Bluetooth headphones.");
    }
    ImGui::SetNextItemWidth(160.0f);
    int sensorBar = g_wiiSensorBarAbove ? 1 : 0;
    if (ImGui::Combo("Sensor bar", &sensorBar, "Below TV\0Above TV\0")) {
        g_wiiSensorBarAbove = sensorBar == 1;
        RuntimeConfigFile::SetWiiSensorBarAbove(g_wiiSensorBarAbove);
    }
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("Takes effect the next time the game starts.");
    }
    ImGui::SetNextItemWidth(160.0f);
    if (ImGui::SliderInt("Pointer sensitivity", &g_wiiIrSensitivity, 1, 5, "%d", ImGuiSliderFlags_AlwaysClamp)) {
        RuntimeConfigFile::SetWiiIrSensitivity(g_wiiIrSensitivity);
    }
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("The sensor bar sensitivity from the Wii settings.\nTakes effect the next time the game starts.");
    }
    ImGui::EndDisabled();
    ImGui::Unindent();
}

// The Wii Remote the game has on this player's channel.
void DrawWiiRemoteDetails(uint32_t port, const Wiimote::SlotInfo& info) {
    ImGui::Text("%s", WiiRemoteLabel(info).c_str());
    if (info.battery >= 0) {
        ImGui::SameLine();
        ImGui::TextDisabled("Battery %d/4", info.battery);
    }
    PushMenuTextWrap();
    if (info.asleep) {
        ImGui::TextUnformatted("Disconnected by the game. Press any button on it to reconnect.");
    } else if (info.link == Bluetooth::LinkState::Ready) {
        ImGui::TextUnformatted("The game reads it like a real Wii Remote. Nothing to set up.");
    } else {
        ImGui::TextUnformatted("Connecting to the game...");
    }
    ImGui::PopTextWrapPos();
    if (!info.asleep && ImGui::Button("Disconnect")) {
        Wiimote::Disconnect(port);
    }
}

const char* KeyBindingName(int scancode) {
    switch (scancode) {
    case PAD_KEY_MOUSE_LEFT: return "Mouse left";
    case PAD_KEY_MOUSE_RIGHT: return "Mouse right";
    case PAD_KEY_MOUSE_MIDDLE: return "Mouse middle";
    case PAD_KEY_MOUSE_X1: return "Mouse side 1";
    case PAD_KEY_MOUSE_X2: return "Mouse side 2";
    case PAD_KEY_INVALID: return "Unmapped";
    default:
        return scancode >= 0 && scancode < SDL_SCANCODE_COUNT
            ? SDL_GetScancodeName(static_cast<SDL_Scancode>(scancode)) : "Unknown";
    }
}

enum class RebindKind { KeyboardButton, KeyboardAxis, Controller, MuteHotkey };
struct RebindState {
    bool active = false;
    bool openPopup = false;
    RebindKind kind{};
    uint32_t port = 0;
    uint16_t target = 0;
    bool secondary = false;
    SDL_JoystickID instance = 0;
    Clock::time_point deadline{};
    std::string label;
    std::array<bool, SDL_SCANCODE_COUNT> keys{};
    uint32_t mouse = 0;
    std::array<bool, SDL_GAMEPAD_BUTTON_COUNT> buttons{};
    std::array<bool, SDL_GAMEPAD_AXIS_COUNT> axesReady{};
} g_rebind;

void BeginRebind(RebindKind kind, uint16_t target, const char* label, bool secondary = false) {
    g_rebind = {};
    g_rebind.active = true;
    g_rebind.openPopup = true;
    g_rebind.kind = kind;
    g_rebind.port = static_cast<uint32_t>(g_controllerPort);
    g_rebind.target = target;
    g_rebind.secondary = secondary;
    g_rebind.label = label;
    g_rebind.deadline = Clock::now() + std::chrono::seconds(10);
    int count = 0;
    const bool* keys = SDL_GetKeyboardState(&count);
    std::copy_n(keys, std::min(count, static_cast<int>(g_rebind.keys.size())), g_rebind.keys.begin());
    g_rebind.mouse = SDL_GetMouseState(nullptr, nullptr);
    const int index = PADGetIndexForPort(g_rebind.port);
    if (kind == RebindKind::Controller && index >= 0) {
        if (auto* pad = PADGetSDLGamepadForIndex(index)) {
            g_rebind.instance = aurora_GetGamepadID(pad);
            for (int i = 0; i < SDL_GAMEPAD_BUTTON_COUNT; ++i)
                g_rebind.buttons[i] = aurora_GetGamepadButton(pad, static_cast<SDL_GamepadButton>(i));
            for (int i = 0; i < SDL_GAMEPAD_AXIS_COUNT; ++i)
                g_rebind.axesReady[i] = std::abs(static_cast<int>(aurora_GetGamepadAxis(pad, static_cast<SDL_GamepadAxis>(i)))) < 8000;
        }
    }
}

void CompleteRebind(uint32_t value) {
    const auto& capture = g_rebind;
    if (capture.kind == RebindKind::Controller) {
        const int index = PADGetIndexForPort(capture.port);
        auto* pad = index >= 0 ? PADGetSDLGamepadForIndex(index) : nullptr;
        if (pad == nullptr || aurora_GetGamepadID(pad) != capture.instance) {
            g_rebind.active = false;
            return;
        }
        if (capture.secondary) PADSetAltButtonMapping(capture.port, {value, capture.target});
        else PADSetButtonMapping(capture.port, {value, capture.target});
        uint32_t count = 0, altCount = 0;
        auto* primary = PADGetButtonMappings(capture.port, &count);
        auto* alternate = PADGetAltButtonMappings(capture.port, &altCount);
        uint32_t primaryValue = PAD_NATIVE_BUTTON_INVALID, alternateValue = PAD_NATIVE_BUTTON_INVALID;
        for (uint32_t i = 0; i < count; ++i)
            if (primary[i].padButton == capture.target) primaryValue = primary[i].nativeButton;
        for (uint32_t i = 0; i < altCount; ++i)
            if (alternate[i].padButton == capture.target) alternateValue = alternate[i].nativeButton;
        std::string config = NativeBindingConfig(primaryValue);
        if (alternateValue != PAD_NATIVE_BUTTON_INVALID) config += ',' + NativeBindingConfig(alternateValue);
        for (size_t i = 0; i < kControllerButtons.size(); ++i)
            if (kControllerButtons[i].padButton == capture.target)
                RuntimeConfigFile::SetPortControllerButton(capture.port, i, config);
    } else if (capture.kind == RebindKind::MuteHotkey) {
        g_muteHotkey = static_cast<int32_t>(value);
        RuntimeConfigFile::SetMuteHotkey(g_muteHotkey);
        g_rebind.active = false;
        return;
    } else if (capture.kind == RebindKind::KeyboardButton) {
        PADSetKeyButtonBinding(capture.port, {static_cast<int32_t>(value), capture.target});
    } else {
        PADSetKeyAxisBinding(capture.port, {static_cast<int32_t>(value), capture.target, 1});
    }
    PADSerializeMappings();
    g_rebind.active = false;
}

void DrawRebindPrompt() {
    if (g_rebind.openPopup) {
        ImGui::OpenPopup("Rebind input");
        g_rebind.openPopup = false;
    }
    if (!ImGui::BeginPopupModal("Rebind input", &g_rebind.active, ImGuiWindowFlags_AlwaysAutoResize)) {
        g_rebind.active = false;
        return;
    }
    if (g_rebind.active) {
        ImGui::Text("Rebind: %s", g_rebind.label.c_str());
        ImGui::TextUnformatted(g_rebind.kind == RebindKind::Controller
            ? "Press a controller button, pull a trigger, or move a stick."
            : g_rebind.kind == RebindKind::MuteHotkey
                ? "Press a keyboard key."
                : "Press a keyboard key or click a mouse button.");
        ImGui::TextUnformatted("Release any held input first. Backspace or Delete clears the mapping.");
        ImGui::TextUnformatted("Escape can be bound. F10 is reserved for settings.");
        const float remaining = std::chrono::duration<float>(g_rebind.deadline - Clock::now()).count();
        ImGui::Text("Unmapped in %d seconds", std::max(0, static_cast<int>(std::ceil(remaining))));
        const bool clear = ImGui::Button("Clear mapping");
        ImGui::SameLine();
        if (ImGui::Button("Cancel")) g_rebind.active = false;
        // UI clicks must not become mouse bindings (buttons activate on release).
        const bool overControl = ImGui::IsAnyItemHovered();
        if (g_rebind.active && (clear || remaining <= 0.0f)) {
            CompleteRebind(g_rebind.kind == RebindKind::Controller ? PAD_NATIVE_BUTTON_DISABLED
                                                                  : static_cast<uint32_t>(PAD_KEY_INVALID));
        } else if (g_rebind.active && SDL_GetKeyboardFocus() != nullptr && g_rebind.kind != RebindKind::Controller) {
            int count = 0;
            const bool* keys = SDL_GetKeyboardState(&count);
            for (int i = 1; i < std::min(count, static_cast<int>(SDL_SCANCODE_COUNT)) && g_rebind.active; ++i) {
                if (keys[i] && !g_rebind.keys[i] && i != SDL_SCANCODE_F10) CompleteRebind(i);
                g_rebind.keys[i] = keys[i];
            }
            const uint32_t mouse = SDL_GetMouseState(nullptr, nullptr);
            for (int i = 1; i <= 5 && g_rebind.active; ++i)
                if (!overControl && g_rebind.kind != RebindKind::MuteHotkey &&
                    (mouse & ~g_rebind.mouse & (1u << (i - 1))) != 0) CompleteRebind(static_cast<uint32_t>(-i - 1));
            g_rebind.mouse = mouse;
        } else if (g_rebind.active && SDL_GetKeyboardFocus() != nullptr && g_rebind.kind == RebindKind::Controller) {
            auto* pad = aurora_GetGamepadFromID(g_rebind.instance);
            if (pad != nullptr) {
                for (int i = 0; i < SDL_GAMEPAD_BUTTON_COUNT && g_rebind.active; ++i) {
                    const bool pressed = aurora_GetGamepadButton(pad, static_cast<SDL_GamepadButton>(i));
                    if (pressed && !g_rebind.buttons[i]) CompleteRebind(i);
                    g_rebind.buttons[i] = pressed;
                }
                for (int i = 0; i < SDL_GAMEPAD_AXIS_COUNT && g_rebind.active; ++i) {
                    const int value = aurora_GetGamepadAxis(pad, static_cast<SDL_GamepadAxis>(i));
                    if (std::abs(value) < 8000) g_rebind.axesReady[i] = true;
                    if (g_rebind.axesReady[i] && std::abs(value) >= 16384)
                        CompleteRebind(PADEncodeAxisButton(i, value < 0));
                }
            }
        }
    }
    if (!g_rebind.active) ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
}

void DrawKeyBinding(const char* label, int scancode, RebindKind kind, uint16_t target,
                    float width = 220.0f) {
    const std::string caption = std::string(KeyBindingName(scancode)) + "##binding";
    if (ImGui::Button(caption.c_str(), ImVec2(width, 0.0f))) BeginRebind(kind, target, label);
    ImGui::SameLine(0.0f, ImGui::GetStyle().ItemInnerSpacing.x);
    ImGui::TextUnformatted(label);

}

void ApplyKeyboardPreset(uint32_t port) {
    const std::array<int, PAD_BUTTON_COUNT> keys = {
        PAD_KEY_MOUSE_LEFT, SDL_SCANCODE_SPACE, SDL_SCANCODE_E, SDL_SCANCODE_Q,
        SDL_SCANCODE_RETURN, PAD_KEY_MOUSE_MIDDLE, SDL_SCANCODE_LSHIFT, PAD_KEY_MOUSE_RIGHT,
        SDL_SCANCODE_UP, SDL_SCANCODE_DOWN, SDL_SCANCODE_LEFT, SDL_SCANCODE_RIGHT,
    };
    for (size_t i = 0; i < keys.size(); ++i)
        PADSetKeyButtonBinding(port, {keys[i], kControllerButtons[i].padButton});
    const std::array<int, PAD_AXIS_COUNT> axes = {
        SDL_SCANCODE_D, SDL_SCANCODE_A, SDL_SCANCODE_W, SDL_SCANCODE_S,
        SDL_SCANCODE_L, SDL_SCANCODE_J, SDL_SCANCODE_I, SDL_SCANCODE_K,
        SDL_SCANCODE_LSHIFT, PAD_KEY_MOUSE_RIGHT,
    };
    uint32_t axisCount = 0;
    auto* mappings = PADGetKeyAxisBindings(port, &axisCount);
    for (uint32_t i = 0; i < axisCount; ++i)
        PADSetKeyAxisBinding(port, {axes[i], mappings[i].padAxis, 1});
    PADSerializeMappings();
}

bool KeyboardActive(uint32_t port) {
    uint32_t count = 0;
    return PADGetKeyButtonBindings(port, &count) != nullptr;
}

void SetKeyboardActive(uint32_t port, bool active) {
    if (KeyboardActive(port) == active) return;
    PADSetKeyboardActive(port, active);
    PADSerializeMappings();
    uint32_t count = 0;
    auto* buttons = PADGetKeyButtonBindings(port, &count);
    if (active && buttons != nullptr && std::all_of(buttons, buttons + count, [](const auto& binding) {
            return binding.scancode == PAD_KEY_INVALID;
        })) {
        ApplyKeyboardPreset(port);
    }
}

void DrawKeyboardSettings(uint32_t port) {
    PushMenuTextWrap();
    ImGui::TextUnformatted("Default: WASD to steer, mouse left to accelerate, Space to brake.");
    ImGui::PopTextWrapPos();
    if (!ImGui::CollapsingHeader("Customize keys")) return;
    ImGui::Indent();
    if (ImGui::Button("Reset to WASD + mouse")) ApplyKeyboardPreset(port);
    uint32_t count = 0;
    auto* buttons = PADGetKeyButtonBindings(port, &count);
    ImGui::SeparatorText("Buttons");
    for (uint32_t i = 0; buttons != nullptr && i < count; ++i) {
        ImGui::PushID(static_cast<int>(i));
        DrawKeyBinding(PADGetButtonName(buttons[i].padButton), buttons[i].scancode, RebindKind::KeyboardButton,
                       buttons[i].padButton);
        ImGui::PopID();
    }
    ImGui::SeparatorText("Sticks and triggers");
    uint32_t axisCount = 0;
    auto* axes = PADGetKeyAxisBindings(port, &axisCount);
    for (uint32_t i = 0; axes != nullptr && i < axisCount; ++i) {
        ImGui::PushID(static_cast<int>(count + i));
        const char* direction = PADGetAxisDirectionLabel(axes[i].padAxis);
        const std::string label = std::string(PADGetAxisName(axes[i].padAxis)) + " " +
                                  (direction != nullptr ? direction : "");
        DrawKeyBinding(label.c_str(), axes[i].scancode, RebindKind::KeyboardAxis, axes[i].padAxis);
        ImGui::PopID();
    }
    ImGui::Unindent();
}

int ExpressionResizeCallback(ImGuiInputTextCallbackData* data) {
    if (data->EventFlag == ImGuiInputTextFlags_CallbackResize) {
        auto* text = static_cast<std::string*>(data->UserData);
        text->resize(static_cast<size_t>(data->BufTextLen));
        data->Buf = text->data();
    }
    return 0;
}

void DrawExpressionSettings() {
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + 440.0f);
    ImGui::TextDisabled(
        "Optional. An expression overrides nothing: its result is combined with the "
        "button mapping above. Operators ! & | ^ and functions if, min, max, clamp, "
        "timer, toggle, hold, tap, pulse, smooth, deadzone behave as they do in Dolphin.");
    ImGui::PopTextWrapPos();

    static std::array<std::string, InputBindings::kControls.size()> errors;
    static std::array<std::string, InputBindings::kControls.size()> buffers;
    static std::string importStatus;
    static int loadedPort = -1;
    static bool reloadBuffers = true;
    const auto port = static_cast<uint32_t>(g_controllerPort);

    if (loadedPort != g_controllerPort || reloadBuffers) {
        for (size_t i = 0; i < buffers.size(); ++i) {
            buffers[i] = InputBindings::GetExpression(port, i);
        }
        errors.fill(std::string());
        loadedPort = g_controllerPort;
        reloadBuffers = false;
    }

    if (ImGui::Button("Import from Dolphin")) {
        const std::string path = InputBindings::DefaultDolphinConfigPath();
        std::string summary;
        std::string error;
        if (InputBindings::ImportDolphinConfig(path, g_controllerPort + 1, port, summary, error) < 0) {
            importStatus = error;
        } else {
            importStatus = summary;
            errors.fill(std::string());
            reloadBuffers = true;
        }
    }
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("Reads [GCPad%d] from %%APPDATA%%\\Dolphin Emulator\\Config\\GCPadNew.ini,\n"
                          "or GCPadNew.ini next to the executable.", g_controllerPort + 1);
    }
    if (!importStatus.empty()) {
        ImGui::TextDisabled("%s", importStatus.c_str());
    }

    for (size_t i = 0; i < InputBindings::kControls.size(); ++i) {
        ImGui::PushID(static_cast<int>(i) + 2000);
        std::string& text = buffers[i];
        ImGui::SetNextItemWidth(300.0f);
        if (ImGui::InputText(InputBindings::kControls[i].label, text.data(), text.capacity() + 1,
                             ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_CallbackResize,
                             ExpressionResizeCallback, &text)) {
            std::string error;
            errors[i] = InputBindings::SetExpression(port, i, text, error) ? std::string() : error;
        }
        if (InputBindings::IsActive(port, i)) {
            ImGui::SameLine();
            ImGui::TextColored(ImVec4(0.4f, 0.9f, 0.4f, 1.0f), "active");
        }
        if (!errors[i].empty()) {
            ImGui::TextColored(ImVec4(1.0f, 0.65f, 0.3f, 1.0f), "%s", errors[i].c_str());
        }
        ImGui::PopID();
    }
}

void DrawRumbleSettings() {
    ImGui::Separator();
    if (ImGui::Checkbox("Controller vibration", &g_rumbleEnabled)) {
        PAD_HLE_SetRumbleEnabled(g_rumbleEnabled);
        RuntimeConfigFile::SetRumbleEnabled(g_rumbleEnabled);
        if (!g_rumbleEnabled) {
            // Stop whatever is already running: the game will not send another
            // motor command until its own state machine decides to.
            constexpr std::array<uint32_t, PAD_CHANMAX> stopAll{
                PAD_MOTOR_STOP_HARD, PAD_MOTOR_STOP_HARD, PAD_MOTOR_STOP_HARD, PAD_MOTOR_STOP_HARD,
            };
            PADControlAllMotors(stopAll.data());
            PAD_HLE_StopExtraMotors();
        }
    }
    DrawWirelessFriendlyRumble();
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("Applies to every player, 1-8.");
    }
}

// ---- Older controllers (DirectInput) ------------------------------------------------------------
// SDL's DirectInput backend is off by default (main.cpp): while on, every controller plug or unplug
// re-enumerates DirectInput devices on the game thread (~110 ms each). Pads that speak only
// DirectInput then go unseen, so Windows' own list of HID gamepads and joysticks (raw input, well
// under a millisecond) is compared every few seconds with the joysticks SDL opened, and one SDL
// didn't open is named in F10 and on the startup screen, pointing at the setting.
bool g_directInputEnabled = RuntimeConfigFile::DirectInputEnabled();
const bool g_directInputAtLaunch = g_directInputEnabled;
bool g_directInputSaveFailed = false;

struct UnopenedController {
    uint16_t vendor = 0;
    uint16_t product = 0;
    std::string name;
};
std::vector<UnopenedController> g_unopenedControllers;
Clock::time_point g_unopenedCheckedAt{};
constexpr auto kUnopenedCheckInterval = std::chrono::seconds(3);

#if defined(_WIN32)
// The device's product string, or "" (hid.dll is loaded on first use; the runtime doesn't link it).
std::string HidProductName(HANDLE device) {
    using GetProductString = BOOLEAN(__stdcall*)(HANDLE, PVOID, ULONG);
    static const GetProductString getProduct = [] {
        HMODULE hid = LoadLibraryW(L"hid.dll");
        return hid != nullptr ? reinterpret_cast<GetProductString>(GetProcAddress(hid, "HidD_GetProductString"))
                              : nullptr;
    }();
    UINT length = 0;
    if (getProduct == nullptr || GetRawInputDeviceInfoW(device, RIDI_DEVICENAME, nullptr, &length) != 0 || length == 0) {
        return {};
    }
    std::wstring path(length, L'\0');
    if (GetRawInputDeviceInfoW(device, RIDI_DEVICENAME, path.data(), &length) == static_cast<UINT>(-1)) {
        return {};
    }
    const HANDLE file = CreateFileW(path.c_str(), 0, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        return {};
    }
    wchar_t text[128]{};
    const bool ok = getProduct(file, text, sizeof(text)) != 0;
    CloseHandle(file);
    if (!ok || text[0] == 0) {
        return {};
    }
    char utf8[256]{};
    WideCharToMultiByte(CP_UTF8, 0, text, -1, utf8, sizeof(utf8) - 1, nullptr, nullptr);
    return utf8;
}
#endif

// HID gamepads and joysticks Windows lists that SDL has no joystick for.
std::vector<UnopenedController> FindUnopenedControllers() {
    std::vector<UnopenedController> found;
#if defined(_WIN32)
    UINT count = 0;
    if (GetRawInputDeviceList(nullptr, &count, sizeof(RAWINPUTDEVICELIST)) != 0 || count == 0) {
        return found;
    }
    std::vector<RAWINPUTDEVICELIST> devices(count);
    count = GetRawInputDeviceList(devices.data(), &count, sizeof(RAWINPUTDEVICELIST));
    if (count == static_cast<UINT>(-1)) {
        return found;
    }
    std::vector<std::pair<uint16_t, uint16_t>> opened;
    int joysticks = 0;
    if (SDL_JoystickID* ids = SDL_GetJoysticks(&joysticks)) {
        for (int i = 0; i < joysticks; ++i) {
            opened.emplace_back(SDL_GetJoystickVendorForID(ids[i]), SDL_GetJoystickProductForID(ids[i]));
        }
        SDL_free(ids);
    }
    for (UINT i = 0; i < count; ++i) {
        if (devices[i].dwType != RIM_TYPEHID) {
            continue;
        }
        RID_DEVICE_INFO info{};
        info.cbSize = sizeof(info);
        UINT size = sizeof(info);
        if (GetRawInputDeviceInfoW(devices[i].hDevice, RIDI_DEVICEINFO, &info, &size) == static_cast<UINT>(-1)) {
            continue;
        }
        // Generic desktop page: 0x04 joystick, 0x05 gamepad.
        if (info.hid.usUsagePage != 0x01 || (info.hid.usUsage != 0x04 && info.hid.usUsage != 0x05)) {
            continue;
        }
        const auto vendor = static_cast<uint16_t>(info.hid.dwVendorId);
        const auto product = static_cast<uint16_t>(info.hid.dwProductId);
        // Devices SDL leaves alone on purpose: Valve's (Steam Input's own), and Wii Remotes,
        // which belong to the game's Bluetooth stack.
        if (vendor == 0x28DE || (vendor == 0x057E && (product == 0x0306 || product == 0x0330))) {
            continue;
        }
        const auto same = [&](const auto& v) { return v.first == vendor && v.second == product; };
        if (std::any_of(opened.begin(), opened.end(), same) ||
            std::any_of(found.begin(), found.end(), [&](const UnopenedController& c) {
                return c.vendor == vendor && c.product == product;
            })) {
            continue;
        }
        UnopenedController controller{vendor, product, HidProductName(devices[i].hDevice)};
        if (controller.name.empty()) {
            char id[32];
            std::snprintf(id, sizeof(id), "controller %04X:%04X", vendor, product);
            controller.name = id;
        }
        found.push_back(std::move(controller));
    }
#endif
    return found;
}

void UpdateUnopenedControllers() {
    const auto now = Clock::now();
    if (g_unopenedCheckedAt != Clock::time_point{} && now - g_unopenedCheckedAt < kUnopenedCheckInterval) {
        return;
    }
    // The scan runs on a worker: its SDL joystick queries take SDL's controller lock, which the device
    // rescan after a plug or unplug holds for 100 ms or more, and this is called on the game thread
    // every frame. Its result is taken on a later frame.
    static std::future<std::vector<UnopenedController>> s_scan;
    if (s_scan.valid()) {
        if (s_scan.wait_for(std::chrono::seconds(0)) != std::future_status::ready) {
            return;
        }
    } else {
        g_unopenedCheckedAt = now;
        try {
            s_scan = std::async(std::launch::async, [] { return FindUnopenedControllers(); });
        } catch (const std::system_error&) {
        }
        return;
    }
    std::vector<UnopenedController> found = s_scan.get();
    for (const UnopenedController& c : found) {
        const bool known = std::any_of(g_unopenedControllers.begin(), g_unopenedControllers.end(),
                                       [&](const UnopenedController& o) { return o.vendor == c.vendor && o.product == c.product; });
        if (!known) {
            RT_LOG(RT_TAG_CONFIG) << "controller not opened: " << c.name << " ("
                                  << (g_directInputAtLaunch ? "DirectInput is on; SDL doesn't support it"
                                                            : "it may need F10 > Controls > Older controllers")
                                  << ")" << std::endl;
        }
    }
    g_unopenedControllers = std::move(found);
}

// One line for the startup screen, or "".
std::string UnopenedControllerNotice() {
    if (g_unopenedControllers.empty() || g_directInputAtLaunch) {
        return {};
    }
    return g_unopenedControllers.size() == 1 ? "A controller wasn't recognised: see Controls in F10"
                                             : "Some controllers weren't recognised: see Controls in F10";
}

void DrawDirectInputSetting() {
    if (ImGui::Checkbox("Older controllers (DirectInput)", &g_directInputEnabled)) {
        g_directInputSaveFailed = !RuntimeConfigFile::SetDirectInputEnabled(g_directInputEnabled);
        if (g_directInputSaveFailed) g_directInputEnabled = !g_directInputEnabled;
        g_restartPromptOpen = g_directInputEnabled != g_directInputAtLaunch && !g_directInputSaveFailed;
    }
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("For controllers that only work through DirectInput, such as some older USB pads and arcade\n"
                          "sticks. Leave it off otherwise: while it's on, plugging in or unplugging any controller\n"
                          "makes the game stutter. Takes effect after restarting the game.");
    }
    if (g_directInputSaveFailed) {
        ImGui::TextColored(ImVec4(1.0f, 0.4f, 0.4f, 1.0f), "Could not save this setting to Config.toml.");
    }
    if (g_directInputEnabled != g_directInputAtLaunch) {
        ImGui::TextColored(ImVec4(1.0f, 0.75f, 0.25f, 1.0f), "Restart the game to apply this change.");
    }
    for (const UnopenedController& c : g_unopenedControllers) {
        PushMenuTextWrap();
        if (g_directInputAtLaunch) {
            ImGui::TextDisabled("%s is connected but not supported.", c.name.c_str());
        } else {
            ImGui::TextColored(ImVec4(1.0f, 0.75f, 0.25f, 1.0f),
                               "%s is connected but wasn't recognised. Turn on Older controllers above and restart.",
                               c.name.c_str());
        }
        ImGui::PopTextWrapPos();
    }
}

const char* TrickDirectionLabel(MotionTrick::Direction direction) {
    switch (direction) {
    case MotionTrick::Direction::Up: return "up";
    case MotionTrick::Direction::Down: return "down";
    case MotionTrick::Direction::Left: return "left";
    case MotionTrick::Direction::Right: return "right";
    default: return "";
    }
}

// "Right bumper does tricks" ([controller] right_bumper_trick, every player): off is the base game's
// GameCube layout (RB = Z, look behind); on, RB is a second trick button and Z moves to View / Minus.
// Ports whose buttons are set up in "Customize buttons" keep theirs.
void DrawRightBumperSetting() {
    bool enabled = RuntimeConfigFile::RightBumperTrick();
    if (ImGui::Checkbox("Right bumper does tricks", &enabled) && RuntimeConfigFile::SetRightBumperTrick(enabled)) {
        g_configuredControllerIndices.fill(std::numeric_limits<int32_t>::min()); // re-apply every port's layout
    }
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("Off (the game's own GameCube controls): RB looks behind, like the GameCube's Z.\n"
                          "On: RB also does tricks and wheelies (like D-pad up), and View / Minus looks behind.\n"
                          "Applies to every player whose buttons aren't customized.");
    }
}

void DrawMotionTrickSettings(uint32_t port) {
    const MotionTrick::PortStatus status = MotionTrick::Status(port);
    const bool hasMotion = MotionTrick::PortHasMotion(port) && !status.sensorsUnavailable;
    bool enabled = MotionTrick::Enabled();
    ImGui::BeginDisabled(!hasMotion && !enabled);
    if (ImGui::Checkbox("Shake to trick", &enabled)) {
        MotionTrick::SetEnabled(enabled);
    }
    ImGui::EndDisabled();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
        ImGui::SetTooltip(hasMotion
            ? "Flick the controller to trick off ramps, or to wheelie on a bike, like shaking a Wii Remote.\n"
              "The flick direction picks the trick. The D-pad keeps working. Applies to every player."
            : "Steam Input can hide a controller's motion sensor; turn it off for this game to use it here.");
    }
    if (!hasMotion) {
        ImGui::SameLine();
        ImGui::TextDisabled("(no motion sensor)");
        return;
    }
    if (!enabled) {
        return;
    }

    ImGui::Indent();
    int sensitivity = MotionTrick::Sensitivity();
    ImGui::SetNextItemWidth(160.0f);
    if (ImGui::SliderInt("Sensitivity##motion", &sensitivity, MotionTrick::kMinSensitivity,
                         MotionTrick::kMaxSensitivity, "%d", ImGuiSliderFlags_AlwaysClamp)) {
        MotionTrick::SetSensitivity(sensitivity);
    }
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("Higher reacts to smaller flicks. Lower it if you trick or wheelie by accident while steering.");
    }

    constexpr float kMeterScale = 1.5f;
    const ImVec2 meterPos = ImGui::GetCursorScreenPos();
    const ImVec2 meterSize(160.0f, ImGui::GetFrameHeight() * 0.6f);
    ImGui::ProgressBar(std::min(status.intensity / kMeterScale, 1.0f), meterSize, "");
    const float thresholdX = meterPos.x + meterSize.x / kMeterScale;
    ImGui::GetWindowDrawList()->AddLine(ImVec2(thresholdX, meterPos.y), ImVec2(thresholdX, meterPos.y + meterSize.y),
                                        ImGui::GetColorU32(ImGuiCol_Text), 2.0f);
    ImGui::SameLine();
    const bool recent = status.lastTrick != MotionTrick::Direction::None &&
                        MotionTrick::NowUs() - status.lastTrickUs < 700'000;
    if (recent) {
        ImGui::TextColored(ImVec4(0.4f, 0.9f, 0.4f, 1.0f), "Trick! (%s)", TrickDirectionLabel(status.lastTrick));
    } else {
        ImGui::TextDisabled("Flick to test");
    }
    ImGui::Unindent();
}

void DrawGamepadMapping(uint32_t port) {
    uint32_t mappingCount = 0;
    PADButtonMapping* mappings = PADGetButtonMappings(port, &mappingCount);
    if (mappings == nullptr || mappingCount != PAD_BUTTON_COUNT) {
        return;
    }

    uint32_t altMappingCount = 0;
    PADButtonMapping* altMappings = PADGetAltButtonMappings(port, &altMappingCount);

    const auto writeBinding = [port](size_t index, uint32_t primaryNative, uint32_t altNative) {
        std::string value = NativeBindingConfig(primaryNative);
        if (altNative != PAD_NATIVE_BUTTON_INVALID) {
            value += ',';
            value += NativeBindingConfig(altNative);
        }
        RuntimeConfigFile::SetPortControllerButton(port, index, value);
    };

    // Which rows show the second-binding button without one being bound yet;
    // reset when the user switches ports so a stale "+" click doesn't linger.
    static std::array<bool, PAD_BUTTON_COUNT> altRowExpanded{};
    static int altRowExpandedPort = -1;
    if (altRowExpandedPort != static_cast<int>(port)) {
        altRowExpandedPort = static_cast<int>(port);
        altRowExpanded.fill(false);
    }

    ImGui::TextUnformatted("Layout:");
    ImGui::SameLine();
    if (ImGui::SmallButton("GameCube")) {
        PADRestoreDefaultMapping(port);
        uint32_t restoredCount = 0;
        if (PADButtonMapping* restored = PADGetButtonMappings(port, &restoredCount)) {
            for (size_t i = 0; i < kControllerButtons.size(); ++i) {
                const auto it = std::find_if(restored, restored + restoredCount, [&](const PADButtonMapping& mapping) {
                    return mapping.padButton == kControllerButtons[i].padButton;
                });
                if (it != restored + restoredCount) {
                    RuntimeConfigFile::SetPortControllerButton(port, i, NativeButtonForValue(it->nativeButton).configName);
                }
            }
        }
        altRowExpanded.fill(false);
        PADSerializeMappings();
        mappings = PADGetButtonMappings(port, &mappingCount);
    }
    const auto applyPreset = [&](const std::array<const char*, PAD_BUTTON_COUNT>& preset) {
        for (size_t i = 0; i < kControllerButtons.size(); ++i) {
            if (const NativeButtonItem* native = FindNativeButton(preset[i])) {
                PADSetButtonMapping(port, PADButtonMapping{native->nativeButton, kControllerButtons[i].padButton});
                PADSetAltButtonMapping(port,
                                       PADButtonMapping{PAD_NATIVE_BUTTON_INVALID, kControllerButtons[i].padButton});
                RuntimeConfigFile::SetPortControllerButton(port, i, preset[i]);
            }
        }
        altRowExpanded.fill(false);
        PADSerializeMappings();
        mappings = PADGetButtonMappings(port, &mappingCount);
    };
    ImGui::SameLine();
    if (ImGui::SmallButton("Classic Controller Pro")) {
        applyPreset(kClassicProPreset);
    }
    ImGui::SameLine();
    if (ImGui::SmallButton("PlayStation")) {
        applyPreset(kPlayStationPreset);
    }

    ImGui::TextDisabled("Click a binding, then press the input to use. Triggers: LT/L2, RT/R2.");
    ImGui::TextDisabled("Bindings are saved for this port; ports never rebound use the shared mapping.");
    const float bindingWidth = ImGui::CalcTextSize("Right shoulder (RB / R1)").x +
                               ImGui::GetFrameHeight() + ImGui::GetStyle().FramePadding.x * 2.0f;
    const float bindingX = ImGui::GetCursorPosX() + ImGui::CalcTextSize("D-pad Right").x +
                           ImGui::GetStyle().ItemSpacing.x * 2.0f;
    for (size_t i = 0; i < kControllerButtons.size(); ++i) {
        auto mappingIt = std::find_if(mappings, mappings + mappingCount, [&](const PADButtonMapping& mapping) {
            return mapping.padButton == kControllerButtons[i].padButton;
        });
        if (mappingIt == mappings + mappingCount) {
            continue;
        }
        PADButtonMapping* altIt = nullptr;
        if (altMappings != nullptr && altMappingCount == PAD_BUTTON_COUNT) {
            const auto it = std::find_if(altMappings, altMappings + altMappingCount, [&](const PADButtonMapping& mapping) {
                return mapping.padButton == kControllerButtons[i].padButton;
            });
            if (it != altMappings + altMappingCount) {
                altIt = it;
            }
        }

        const NativeButtonItem& current = NativeButtonForValue(mappingIt->nativeButton);
        ImGui::PushID(static_cast<int>(i));
        const auto drawThreshold = [&](PADButtonMapping* mapping, bool secondary) {
            if (!PADIsAxisButton(mapping->nativeButton)) return;
            int threshold = static_cast<int>(PADAxisButtonThreshold(mapping->nativeButton));
            ImGui::SetNextItemWidth(bindingWidth);
            if (ImGui::SliderInt(secondary ? "##altThreshold" : "##primaryThreshold", &threshold,
                                 1, 100, "Threshold: %d%%", ImGuiSliderFlags_AlwaysClamp)) {
                const PADButtonMapping updated = {
                    PADAxisButtonIdentity(mapping->nativeButton) | (static_cast<uint32_t>(threshold) << 8),
                    mapping->padButton,
                };
                if (secondary) PADSetAltButtonMapping(port, updated);
                else PADSetButtonMapping(port, updated);
            }
            if (ImGui::IsItemDeactivatedAfterEdit()) {
                writeBinding(i, mappingIt->nativeButton,
                             altIt != nullptr ? altIt->nativeButton : PAD_NATIVE_BUTTON_INVALID);
                PADSerializeMappings();
            }
        };
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(kControllerButtons[i].label);
        ImGui::SameLine(bindingX);
        ImGui::BeginGroup();
        const std::string primaryCaption = std::string(current.label) + "##primary";
        if (ImGui::Button(primaryCaption.c_str(), ImVec2(bindingWidth, 0.0f))) {
            BeginRebind(RebindKind::Controller, kControllerButtons[i].padButton, kControllerButtons[i].label);
        }
        drawThreshold(mappingIt, false);
        ImGui::EndGroup();
        if (altIt != nullptr) {
            const bool altBound = altIt->nativeButton != PAD_NATIVE_BUTTON_INVALID;
            if (!altBound && !altRowExpanded[i]) {
                ImGui::SameLine();
                if (ImGui::SmallButton("+")) {
                    altRowExpanded[i] = true;
                    BeginRebind(RebindKind::Controller, kControllerButtons[i].padButton, kControllerButtons[i].label, true);
                }
                if (ImGui::IsItemHovered()) {
                    ImGui::SetTooltip("Add a second binding; pressing either one works");
                }
            } else {
                ImGui::SameLine();
                ImGui::TextUnformatted("or");
                ImGui::SameLine();
                ImGui::BeginGroup();
                const char* altLabel = altBound ? NativeButtonForValue(altIt->nativeButton).label : "None";
                const std::string altCaption = std::string(altLabel) + "##alt";
                if (ImGui::Button(altCaption.c_str(), ImVec2(bindingWidth, 0.0f))) {
                    BeginRebind(RebindKind::Controller, kControllerButtons[i].padButton, kControllerButtons[i].label, true);
                }
                drawThreshold(altIt, true);
                ImGui::EndGroup();
            }
        }
        ImGui::PopID();
    }
}

std::string ControllerLabel(uint32_t index) {
    const char* name = PADGetNameForControllerIndex(index);
    return name != nullptr ? name : "Unknown controller";
}

// One row per player: the device combo replaces separate assign/unassign/keyboard controls.
void DrawPlayerRow(uint32_t port) {
    const bool keyboard = KeyboardActive(port);
    const int32_t assigned = PADGetIndexForPort(port);
    std::string preview = "None";
    if (keyboard) {
        preview = "Keyboard and mouse";
    } else if (assigned >= 0) {
        preview = ControllerLabel(static_cast<uint32_t>(assigned));
    } else if (const Wiimote::SlotInfo remote = Wiimote::Slot(port); remote.attached) {
        preview = WiiRemoteLabel(remote);
    }

    ImGui::PushID(static_cast<int>(port));
    const std::string label = "Player " + std::to_string(port + 1);
    ImGui::AlignTextToFramePadding();
    if (ImGui::RadioButton(label.c_str(), g_controllerPort == static_cast<int>(port))) {
        g_controllerPort = static_cast<int>(port);
    }
    // Sized for two digits: players 10-12's labels ran into the device list.
    ImGui::SameLine(ImGui::CalcTextSize("Player 00").x + ImGui::GetFrameHeight() + 16.0f);
    ImGui::SetNextItemWidth(-FLT_MIN);
    if (ImGui::BeginCombo("##device", preview.c_str())) {
        g_controllerPort = static_cast<int>(port);
        if (ImGui::Selectable("None", !keyboard && assigned < 0)) {
            SetKeyboardActive(port, false);
            PADClearPort(port);
            g_configuredControllerIndices.fill(std::numeric_limits<int32_t>::min());
        }
        const uint32_t controllerCount = PADCount();
        for (uint32_t index = 0; index < controllerCount; ++index) {
            std::string item = ControllerLabel(index);
            for (uint32_t other = 0; other < PAD_MAX_CONTROLLERS; ++other) {
                if (other != port && PADGetIndexForPort(other) == static_cast<s32>(index)) {
                    item += " (Player " + std::to_string(other + 1) + ")";
                    break;
                }
            }
            ImGui::PushID(static_cast<int>(index));
            if (ImGui::Selectable(item.c_str(), !keyboard && assigned == static_cast<int32_t>(index))) {
                SetKeyboardActive(port, false);
                PADSetPortForIndex(index, port);
                g_configuredControllerIndices.fill(std::numeric_limits<int32_t>::min());
                ApplyConfiguredMappings();
            }
            ImGui::PopID();
        }
        if (ImGui::Selectable("Keyboard and mouse", keyboard)) {
            SetKeyboardActive(port, true);
        }
        ImGui::EndCombo();
    }
    ImGui::PopID();
}

void DrawControllerSettings() {
    ImGui::Dummy(ImVec2(kControllerMenuWidth, 0.0f));
    // Players 1-8: ports 1-4, then players 5-8 (5-8 Players on the main menu), aurora's player slots
    // 5-8 with the same controller memory, mappings, keyboard and expressions.
    for (uint32_t port = 0; port < PAD_MAX_CONTROLLERS; ++port) {
        DrawPlayerRow(port);
    }
    bool anyRemote = false;
    for (uint32_t player = 0; player < PAD_MAX_CONTROLLERS; ++player) {
        anyRemote |= Wiimote::Slot(player).attached;
    }
    if (PADCount() == 0 && !anyRemote) {
        ImGui::TextDisabled("No controller detected. Plug one in, or pair a Wii Remote below.");
    }

    const uint32_t port = static_cast<uint32_t>(g_controllerPort);
    ImGui::SeparatorText(("Player " + std::to_string(port + 1)).c_str());
    const Wiimote::SlotInfo remote = Wiimote::Slot(port);
    if (remote.attached) {
        DrawWiiRemoteDetails(port, remote);
        if (KeyboardActive(port) || PADGetIndexForPort(port) >= 0) {
            ImGui::Spacing();
        }
    }
    if (KeyboardActive(port)) {
        DrawKeyboardSettings(port);
    } else if (PADGetIndexForPort(port) < 0) {
        if (!remote.attached) {
            ImGui::TextDisabled("No device. Pick one in the list above.");
        }
    } else {
        ImGui::TextUnformatted("Ready to play.");
        DrawMotionTrickSettings(port);
        DrawRightBumperSetting();
        if (ImGui::CollapsingHeader("Customize buttons")) {
            ImGui::Indent();
            DrawGamepadMapping(port);
            if (ImGui::TreeNode("Advanced: Dolphin expressions")) {
                DrawExpressionSettings();
                ImGui::TreePop();
            }
            ImGui::Unindent();
        }
    }

    ImGui::Spacing();
    controller_mapping_wizard::DrawSetupList();
    DrawWiiRemoteSetup();
    DrawRumbleSettings();
    if (ImGui::TreeNode("Advanced##controllers")) {
        DrawDirectInputSetting();
        ImGui::TreePop();
    }
}

// Under "Mute game music while other music plays": what it sees now.
void DrawMediaStatus() {
    if (g_attenuateMusicWhenMediaPlays) {
        if (MusicAttenuation::IsExternalMediaPlaying()) {
            ImGui::TextDisabled("External media is playing; game music is muted.");
        } else if (!MusicAttenuation::IsMediaControlInitializationComplete()) {
            ImGui::TextDisabled("Checking external audio...");
        } else if (!MusicAttenuation::IsMediaControlAvailable()) {
#if defined(__APPLE__)
            ImGui::TextDisabled("External audio detection unavailable (requires macOS 14.2 or later).");
#else
            ImGui::TextDisabled("Media controls are unavailable.");
#endif
        } else {
            ImGui::TextDisabled("No external media is currently playing.");
        }
    }
}

void DrawAudioSettings() {
    ImGui::SetNextItemWidth(220.0f);
    if (ImGui::SliderInt("Master", &g_audioVolumePercent, 0, 100, "%d%%")) {
        const float volume = static_cast<float>(g_audioVolumePercent) / 100.0f;
        AudioBackend::Instance().SetMasterVolume(volume);
        RuntimeConfigFile::SetAudioVolume(volume);
    }
    if (ImGui::SliderInt("Music", &g_musicVolumePercent, 0, 100, "%d%%")) {
        const float volume = static_cast<float>(g_musicVolumePercent) / 100.0f;
        MusicAttenuation::SetMusicVolume(volume);
        RuntimeConfigFile::SetMusicVolume(volume);
    }
    if (ImGui::SliderInt("Sound effects", &g_soundEffectsVolumePercent, 0, 100, "%d%%")) {
        const float volume = static_cast<float>(g_soundEffectsVolumePercent) / 100.0f;
        MusicAttenuation::SetSoundEffectsVolume(volume);
        RuntimeConfigFile::SetSoundEffectsVolume(volume);
    }
    if (ImGui::SliderInt("Menu sounds", &g_uiVolumePercent, 0, 100, "%d%%")) {
        const float volume = static_cast<float>(g_uiVolumePercent) / 100.0f;
        MusicAttenuation::SetUiVolume(volume);
        RuntimeConfigFile::SetUiVolume(volume);
    }
    if (ImGui::SliderInt("Voices", &g_voicesVolumePercent, 0, 100, "%d%%")) {
        const float volume = static_cast<float>(g_voicesVolumePercent) / 100.0f;
        MusicAttenuation::SetVoicesVolume(volume);
        RuntimeConfigFile::SetVoicesVolume(volume);
    }
    const float labelColumn = ImGui::GetCursorPosX() + ImGui::CalcItemWidth();
    if (ImGui::Checkbox("Mute", &g_audioMuted)) {
        AudioBackend::Instance().SetMuted(g_audioMuted);
        RuntimeConfigFile::SetAudioMuted(g_audioMuted);
    }
    ImGui::SameLine();
    DrawKeyBinding("Mute shortcut", g_muteHotkey, RebindKind::MuteHotkey, 0,
                   std::max(60.0f, labelColumn - ImGui::GetCursorPosX()));
    ImGui::Separator();
    if (ImGui::Checkbox("Mute game music while other music plays",
                        &g_attenuateMusicWhenMediaPlays)) {
        MusicAttenuation::SetEnabled(g_attenuateMusicWhenMediaPlays);
        RuntimeConfigFile::SetAttenuateMusicWhenMediaPlays(g_attenuateMusicWhenMediaPlays);
    }
#if defined(__APPLE__)
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip(
            "Detects other apps with active audio output on macOS 14.2 or later. "
            "Apps that keep an output stream running silently may keep game music muted.");
    }
#endif
    DrawMediaStatus();
    if (!ImGui::TreeNode("Advanced##audio")) {
        return;
    }
    if (ImGui::Checkbox("Mix sound on its own thread", &g_audioMixWorker)) {
        // Applies immediately: SetMixWorkerEnabled joins any in-flight mix
        // before switching, so the change never lands mid-frame.
        AxDspHle::SetMixWorkerEnabled(g_audioMixWorker);
        RuntimeConfigFile::SetAudioMixWorker(g_audioMixWorker);
    }
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip(
            "Runs the AX/DSP voice mix off the game thread. Turn this off if you "
            "suspect an audio problem; the mix then runs inline as it used to.");
    }
    ImGui::TreePop();
}


// Hint lines under a control: greyed, wrapped at the menu's width.
void Hint(const char* text) {
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + 400.0f);
    ImGui::TextDisabled("%s", text);
    ImGui::PopTextWrapPos();
}

// A checkbox that does nothing while another option is off (or on): greyed, with the reason.
bool DependentCheckbox(const char* label, bool* value, bool available, const char* reason) {
    ImGui::BeginDisabled(!available);
    const bool changed = ImGui::Checkbox(label, value);
    ImGui::EndDisabled();
    if (!available) {
        ImGui::SameLine();
        ImGui::TextDisabled("(%s)", reason);
    }
    return changed;
}

// The F10 bar's "Players" menu (doc 77): the multi-player screens' saved settings (Config.toml [eight_player], and
// unlock_all). They apply from the next race. An MKW_EIGHT_VIEW* environment variable, when set, wins over them.
void DrawPlayersSettings() {
    const auto row = [](const char* label, bool value, bool (*save)(bool), const char* help, const char* env) {
        bool on = value;
        if (ImGui::Checkbox(label, &on)) {
            save(on);
        }
        Hint(help);
        const char* set = EnvSwitches::Get(env);
        if (set != nullptr && *set != 0) {
            ImGui::TextDisabled("Overridden this run by %s=%s.", env, set);
        }
    };
    {
        // Race HUD size (doc 40 H1): one factor on the item, lap and place sizes at every player count; applies at once.
        static const uint32_t kSizes[] = {85, 100, 120, 140};
        const char* sizeEnv = EnvSwitches::Get("MKW_HUD_SIZE");
        const bool sizeLocked = sizeEnv != nullptr && *sizeEnv != 0;
        const uint32_t size = RuntimeConfigFile::EightPlayerHudSize();
        char sizeLabel[16];
        std::snprintf(sizeLabel, sizeof(sizeLabel), "%u%%", size);
        ImGui::BeginDisabled(sizeLocked);
        ImGui::SetNextItemWidth(140.0f);
        if (ImGui::BeginCombo("Race HUD size", sizeLabel)) {
            for (const uint32_t s : kSizes) {
                char label[16];
                std::snprintf(label, sizeof(label), "%u%%", s);
                if (ImGui::Selectable(label, s == size)) {
                    RuntimeConfigFile::SetEightPlayerHudSize(s);
                }
            }
            ImGui::EndCombo();
        }
        ImGui::EndDisabled();
        Hint("The item box, lap and place, at any player count. With 6-12 screens, a size that doesn't fit is "
             "shrunk to fit.");
        if (sizeLocked) {
            ImGui::TextDisabled("Set for this run by MKW_HUD_SIZE=%s (not saved).", sizeEnv);
        }
    }
    ImGui::Separator();
    row("5-6 players on six screens", RuntimeConfigFile::EightPlayerSixScreen(),
        &RuntimeConfigFile::SetEightPlayerSixScreen,
        "5 or 6 players race on a 3x2 grid; with 5, the spare screen is a TV view. Off: the 8-screen grid with "
        "chase cameras on the spare screens.",
        "MKW_EIGHT_VIEW_SIX");
    row("Battle with 5-8 players", RuntimeConfigFile::EightPlayerBattle(), &RuntimeConfigFile::SetEightPlayerBattle,
        "Balloon Battle and Coin Runners on the 8-player screens. Off: the game's 4-screen battle.",
        "MKW_EIGHT_VIEW_BATTLE");
    ImGui::Separator();
    // (2-4 player races always use the game's own split screen since Dec 6, 2026: the old "Spectator
    // screens in 2-4 player races" and "Pads 5-8 drive the spectator screens' racers" rows are gone.
    // MKW_EIGHT_VIEW / MKW_EIGHT_VIEW_PADS remain as test switches for the headless checks.)
    row("Unlock everything", RuntimeConfigFile::UnlockAll(), &RuntimeConfigFile::SetUnlockAll,
        "Every cup, course, character and vehicle can be picked. Your save isn't changed: turn this off and "
        "only what you've earned is unlocked again.",
        "MKW_UNLOCK_ALL");
}

// The Testing menu (doc 77): developer and test tools, shown with `[video] debug_options = true`, and while solo
// testing is on (so it can be turned off; the banner at the top left points here).
bool TestingMenuShown() {
    return g_debugOptions || PAD_HLE_SoloTesting() || PAD_HLE_SoloTestingSetting() || g_debugOverlay;
}

void DrawTestingSettings() {
    {
        // Solo testing and its player: the boxes show what is in effect. While MKW_SOLO_TESTING or
        // MKW_SOLO_PLAYER sets it for this run they are locked, so a run's override is never saved to
        // Config.toml (conductor, Dec 5, 2026). Unchecking turns solo off at once on the menus (the pads read
        // the setting live); a race keeps the player it started with.
        const char* soloEnv = EnvSwitches::Get("MKW_SOLO_TESTING");
        const bool soloLocked = soloEnv != nullptr && *soloEnv != 0;
        bool solo = PAD_HLE_SoloTestingSetting();
        ImGui::BeginDisabled(soloLocked || PAD_HLE_TestPadsActive());
        if (ImGui::Checkbox("Solo testing: the CPU plays the other players", &solo)) {
            RuntimeConfigFile::SetEightPlayerSoloTesting(solo);
        }
        ImGui::EndDisabled();
        Hint("For testing the multi-player menus and races alone: the other players join on their own, pick "
             "as soon as player 1 has picked on a page, and the CPU drives them in races (they stay players). "
             "Turning it on or off applies at once on the menus; a race under way keeps going as it started.");
        if (solo != PAD_HLE_SoloTesting()) {
            ImGui::TextColored(ImVec4(1.0f, 0.75f, 0.25f, 1.0f), "The race under way keeps solo testing %s until it ends.",
                               solo ? "off" : "on");
        }
        if (soloLocked) {
            ImGui::TextDisabled("Set for this run by MKW_SOLO_TESTING=%s (not saved).", soloEnv);
        } else if (PAD_HLE_TestPadsActive()) {
            ImGui::TextDisabled("Off this run: MKW_TEST_PADS scripts every pad.");
        }

        // Which player the solo tester races as (with solo testing on): any of 1-12 (2-4 in a 2-4 player
        // game, 5-8 in a 5-8 player game, 5-12 in a 9-12 player game).
        ImGui::Indent();
        const char* playerEnv = EnvSwitches::Get("MKW_SOLO_PLAYER");
        const bool playerLocked = playerEnv != nullptr && *playerEnv != 0;
        ImGui::BeginDisabled(!solo || playerLocked);
        static const uint32_t kPlayers[] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12};
        const uint32_t saved = RuntimeConfigFile::EightPlayerSoloPlayer();
        const uint32_t current = playerLocked ? static_cast<uint32_t>(std::atoi(playerEnv)) : saved;
        char preview[16];
        std::snprintf(preview, sizeof(preview), "Player %u", current >= 1 && current <= 12 ? current : 1u);
        ImGui::SetNextItemWidth(140.0f);
        if (ImGui::BeginCombo("Drive as player", preview)) {
            for (const uint32_t p : kPlayers) {
                char label[16];
                std::snprintf(label, sizeof(label), "Player %u", p);
                if (ImGui::Selectable(label, p == current)) {
                    RuntimeConfigFile::SetEightPlayerSoloPlayer(p);
                }
            }
            ImGui::EndCombo();
        }
        ImGui::EndDisabled();
        if (!solo) {
            ImGui::SameLine();
            ImGui::TextDisabled("(needs Solo testing on)");
        }
        Hint("Your controller drives this player's kart in races, and the CPU drives every other player, player 1 "
             "too. Pick one the race has (2-4 in a 2-4 player game, 5-8 in a 5-8 player game, 5-12 in a 9-12 "
             "player game); otherwise you drive player 1. The menus stay on your controller. Applies from the next "
             "race.");
        if (playerLocked) {
            ImGui::TextDisabled("Set for this run by MKW_SOLO_PLAYER=%s (not saved).", playerEnv);
        }
        ImGui::Unindent();
    }
    ImGui::Separator();
    // Debug: the HUD solver's margin, gap and lap size and each grid's element size, live (doc 40 T7).
    if (ImGui::TreeNode("HUD tuning (not saved)")) {
        EightViewHudTuning* t = EightViewHudTune();
        ImGui::SetNextItemWidth(220.0f);
        ImGui::SliderFloat("Margin (share of cell height)", &t->marginShare, 0.0f, 0.2f, "%.3f");
        ImGui::SetNextItemWidth(220.0f);
        ImGui::SliderFloat("Least margin (units)", &t->marginMin, 0.0f, 30.0f, "%.1f");
        ImGui::SetNextItemWidth(220.0f);
        ImGui::SliderFloat("Gap (share of cell height)", &t->gapShare, 0.0f, 0.1f, "%.3f");
        ImGui::SetNextItemWidth(220.0f);
        ImGui::SliderFloat("Lap size (of the place)", &t->lapRel, 0.5f, 1.2f, "%.2f");
        for (uint32_t i = 0; i < EightViewHudTuning::kGrids; ++i) {
            char label[48];
            std::snprintf(label, sizeof(label), "Element, %u-screen grid##%u", t->gridScreens[i], i);
            ImGui::SetNextItemWidth(220.0f);
            ImGui::SliderFloat(label, &t->element[i], 0.3f, 1.2f, "%.2f");
        }
        if (ImGui::Button("Copy values")) {
            std::string text;
            char line[96];
            std::snprintf(line, sizeof(line), "margin share %.3f, least margin %.1f, gap share %.3f, lap %.2f\n",
                          t->marginShare, t->marginMin, t->gapShare, t->lapRel);
            text += line;
            for (uint32_t i = 0; i < EightViewHudTuning::kGrids; ++i) {
                std::snprintf(line, sizeof(line), "element %u screens: %.2f\n", t->gridScreens[i], t->element[i]);
                text += line;
            }
            ImGui::SetClipboardText(text.c_str());
        }
        ImGui::SameLine();
        if (ImGui::Button("Reset")) {
            EightViewHudTuneReset();
        }
        ImGui::TreePop();
    }
    // Controller connection health (input/pad_health.cpp, doc 40 C1): per pad, its report rate, longest gap,
    // lag spikes and drops over the last 10 s, while measuring.
    bool measuring = PAD_HLE_HealthMeasuring();
    if (ImGui::Checkbox("Measure each controller's connection", &measuring)) {
        PAD_HLE_SetHealthMeasuring(measuring);
    }
    if (measuring) {
        ImGui::Indent();
        const std::vector<std::string> lines = PAD_HLE_HealthLines();
        if (lines.empty()) {
            ImGui::TextDisabled("First numbers after 10 seconds.");
        }
        for (const std::string& line : lines) {
            ImGui::TextUnformatted(line.c_str());
        }
        ImGui::Unindent();
    }
    if (g_debugOptions) {
        ImGui::Separator();
        if (ImGui::Checkbox("Advanced debug overlay", &g_debugOverlay)) {
            PerfStats::SetOverlayEnabled(g_debugOverlay);
            RuntimeConfigFile::SetDebugOverlay(g_debugOverlay);
        }
        Hint("Frame time graphs for game frames and for every presented frame (interpolated included), "
             "interpolation health and renderer stats. Forces Show FPS on.");
#if defined(_WIN32)
        // The display vblank grid comes from DWM; elsewhere the option would do nothing (U2, upstream #465).
        if (ImGui::Checkbox("Pace presents on display vblanks", &g_vblankPacedPresents)) {
            aurora_set_vblank_paced_presents(g_vblankPacedPresents);
            RuntimeConfigFile::SetVblankPacedPresents(g_vblankPacedPresents);
        }
        Hint("With VSync and frame interpolation on Windows, times each present against the display's "
             "refresh instead of the game's frame grid: short system stalls drop fewer frames.");
#endif
    }
}

// Glow (doc 77): one choice over the bloom keys. The separate keys stay under "Advanced picture"; a mix that
// matches no preset shows as Custom.
enum class Glow { Off, Original, Soft, Clean, Custom };

Glow CurrentGlow() {
    if ((g_disabledPostProcessingPaths & 0x10u) != 0) {
        return Glow::Off;
    }
    if (g_bloomStrength >= 100 && !g_bloomSoftThreshold && !g_bloomModernBlur) {
        return Glow::Original;
    }
    if (g_bloomStrength == 50 && !g_bloomSoftThreshold && !g_bloomModernBlur) {
        return Glow::Soft;
    }
    if (g_bloomStrength >= 100 && g_bloomSoftThreshold && g_bloomModernBlur) {
        return Glow::Clean;
    }
    return Glow::Custom;
}

void SetGlowOff(bool off) {
    if (off) {
        g_disabledPostProcessingPaths |= 0x10u;
    } else {
        g_disabledPostProcessingPaths &= ~0x10u;
        if (g_bloomStrength == 0) {
            // An old "None" (strength 0) reads as Off; turning the glow on brings the game's strength back.
            g_bloomStrength = 100;
            RuntimeConfigFile::SetBloomStrength(100u);
        }
    }
    RuntimeGameGraphicsOptions::SetDisabledPostProcessingPaths(g_disabledPostProcessingPaths);
    RuntimeConfigFile::SetDisabledPostProcessingPaths(g_disabledPostProcessingPaths);
}

void SetBloomSoft(bool on) {
    g_bloomSoftThreshold = on;
    GX_SYNC_INLINE();
    aurora_set_bloom_soft_threshold(on);
    RuntimeConfigFile::SetBloomSoftThreshold(on);
}

void SetBloomModern(bool on) {
    g_bloomModernBlur = on;
    GX_SYNC_INLINE();
    aurora_set_bloom_modern_blur(on);
    RuntimeConfigFile::SetBloomModernBlur(on);
}

void SetGlow(Glow glow) {
    if (glow == Glow::Off || glow == Glow::Custom) {
        SetGlowOff(glow == Glow::Off);
        return;
    }
    SetGlowOff(false);
    g_bloomStrength = glow == Glow::Soft ? 50 : 100;
    RuntimeConfigFile::SetBloomStrength(static_cast<uint32_t>(g_bloomStrength));
    SetBloomSoft(glow == Glow::Clean);
    SetBloomModern(glow == Glow::Clean);
}

// Shadows (doc 77): Original (the game's) or Smooth (fade with distance, soft edges, fade on walls).
enum class Shadows { Original, Smooth, Custom };

Shadows CurrentShadows() {
    if (!g_shadowFade && !g_shadowSoftEdges && !g_shadowWallFade) {
        return Shadows::Original;
    }
    if (g_shadowFade && g_shadowSoftEdges && g_shadowWallFade) {
        return Shadows::Smooth;
    }
    return Shadows::Custom;
}

void SetShadowSoft(bool on) {
    g_shadowSoftEdges = on;
    GX_SYNC_INLINE();
    aurora_set_shadow_soft_edges(on ? kShadowSoftRadius : 0.f);
    RuntimeConfigFile::SetShadowSoftEdges(on);
}

void SetShadowWall(bool on) {
    g_shadowWallFade = on;
    GX_SYNC_INLINE();
    aurora_set_shadow_wall_fade(on);
    RuntimeConfigFile::SetShadowWallFade(on);
}

void SetShadowDistanceFade(bool on) {
    g_shadowFade = on;
    RuntimeConfigFile::SetShadowFade(on);
}

void DrawSharpness() {
    const auto resolutionIt = std::find_if(kResolutions.begin(), kResolutions.end(), [](const ResolutionItem& item) {
        return std::fabs(item.scale - g_resolutionScale) < 0.001f;
    });
    const std::string resolutionLabel =
        resolutionIt != kResolutions.end() ? ResolutionLabelWithSize(*resolutionIt) : std::string("Custom");
    ImGui::SetNextItemWidth(220.0f);
    if (ImGui::BeginCombo("Sharpness", resolutionLabel.c_str())) {
        const float recommendedScale = RecommendedResolutionScale();
        for (const auto& resolution : kResolutions) {
            const bool selected = std::fabs(resolution.scale - g_resolutionScale) < 0.001f;
            const bool disabled = IsHighFrameRateMode() && IsHighResolutionScale(resolution.scale);
            const bool recommended = std::fabs(resolution.scale - recommendedScale) < 0.001f;
            std::string itemLabel = ResolutionLabelWithSize(resolution);
            if (recommended) {
                itemLabel += "  recommended";
            }
            if (disabled) {
                itemLabel += "  (not with smooth motion above 60 fps)";
            }
            itemLabel += "###";
            itemLabel += resolution.label;
            ImGui::BeginDisabled(disabled);
            if (ImGui::Selectable(itemLabel.c_str(), selected)) {
                SetResolutionScale(resolution.scale);
                g_resolutionLimitNote.clear();
            }
            ImGui::EndDisabled();
        }
        ImGui::EndCombo();
    }
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + 400.0f);
    ImGui::TextDisabled("How large the game is drawn. Higher is sharper and costs more; split screen shares it. "
                        "Auto: the window's size.");
    if (const std::string note = ResolutionShownNote(g_resolutionScale); !note.empty()) {
        ImGui::TextDisabled("%s", note.c_str());
    }
    if (!g_resolutionLimitNote.empty()) {
        ImGui::TextColored(ImVec4(1.0f, 0.75f, 0.25f, 1.0f), "%s", g_resolutionLimitNote.c_str());
    }
    ImGui::PopTextWrapPos();
}

// The F10 bar's "Picture" menu (doc 77): sharpness, edges, shape and window, then the look, then Advanced.
void DrawPictureSettings() {
    g_displayMode = static_cast<int>(aurora_get_display_mode());
    DrawSharpness();
    {
        static constexpr const char* kMsaaNames[] = {"Off", "2x", "4x", "8x"};
        static constexpr uint32_t kMsaaSamples[] = {1, 2, 4, 8};
        ImGui::SetNextItemWidth(220.0f);
        if (ImGui::Combo("Smooth edges", &g_msaaChoice, kMsaaNames, IM_ARRAYSIZE(kMsaaNames))) {
            RuntimeConfigFile::SetMsaa(kMsaaSamples[g_msaaChoice]);
            g_liveMsaaRequest.store(kMsaaSamples[g_msaaChoice], std::memory_order_release);
        }
        Hint("Removes jagged edges and shimmer on distant floors. 4x is a good choice. (MSAA)");
    }
    ImGui::SetNextItemWidth(220.0f);
    if (ImGui::BeginCombo("Screen shape", g_widescreen ? "16:9" : "4:3")) {
        if (ImGui::Selectable("16:9", g_widescreen)) {
            g_widescreen = true;
            RuntimeConfigFile::SetWidescreen(true);
            SetMkwWidescreen(true);
        }
        if (ImGui::Selectable("4:3", !g_widescreen)) {
            g_widescreen = false;
            RuntimeConfigFile::SetWidescreen(false);
            SetMkwWidescreen(false);
        }
        ImGui::EndCombo();
    }
    if (g_widescreen != MkwWidescreenInUse()) {
        Hint("Applies at the next menu or race.");
    }
    if (ImGui::Checkbox("Black bars if the window is another shape", &g_forceAspect)) {
        SetMkwForceAspect(g_forceAspect);
        RuntimeConfigFile::SetForceAspect(g_forceAspect);
    }
    static constexpr const char* kDisplayModes[] = {
        "Windowed",
        "Borderless fullscreen",
        "Exclusive fullscreen",
    };
    ImGui::SetNextItemWidth(220.0f);
    if (ImGui::Combo("Window", &g_displayMode, kDisplayModes, static_cast<int>(std::size(kDisplayModes)))) {
        const auto mode = static_cast<AuroraDisplayMode>(g_displayMode);
        aurora_set_display_mode(mode);
        const AuroraDisplayMode activeMode = aurora_get_display_mode();
        if (activeMode == mode) {
            RuntimeConfigFile::SetDisplayMode(std::string(kDisplayModeConfigNames[static_cast<size_t>(g_displayMode)]));
        } else {
            g_displayMode = static_cast<int>(activeMode);
        }
    }
    if (g_displayMode == AURORA_DISPLAY_MODE_EXCLUSIVE) {
        Hint("Sets the monitor to the refresh rate closest to the game's (60 Hz, or the smooth motion rate).");
    }

    ImGui::SeparatorText("Look");
    {
        const char* glowEnv = std::getenv("MKW_GLOW");
        const bool glowLocked = RuntimeConfigFile::GlowOverride().has_value();
        static constexpr const char* kGlowNames[] = {"Off", "Original", "Soft", "Clean", "Custom"};
        const Glow glow = CurrentGlow();
        ImGui::BeginDisabled(glowLocked);
        ImGui::SetNextItemWidth(220.0f);
        if (ImGui::BeginCombo("Glow", kGlowNames[static_cast<int>(glow)])) {
            for (int i = 0; i < 4; ++i) {
                if (ImGui::Selectable(kGlowNames[i], static_cast<int>(glow) == i)) {
                    SetGlow(static_cast<Glow>(i));
                }
            }
            ImGui::EndCombo();
        }
        ImGui::EndDisabled();
        Hint("The halo around bright things. Original: the game's. Soft: half as strong. Clean: only real "
             "highlights glow, in a tighter halo. Off applies at once; turning it back on shows from the next "
             "menu or race.");
        if (glow == Glow::Custom) {
            Hint("Custom: set under Advanced picture.");
        }
        if (glowLocked) {
            ImGui::TextDisabled("Set for this run by MKW_GLOW=%s (not saved).", glowEnv != nullptr ? glowEnv : "");
        }
    }
    {
        static constexpr const char* kNightRacerLighting[] = {"Original", "Balanced", "Subtle"};
        int nightLighting = static_cast<int>(std::min(g_nightRacerLighting, 2u));
        ImGui::SetNextItemWidth(220.0f);
        if (ImGui::Combo("Racers at night", &nightLighting, kNightRacerLighting,
                         static_cast<int>(std::size(kNightRacerLighting)))) {
            g_nightRacerLighting = static_cast<uint32_t>(nightLighting);
            GX_SYNC_INLINE();
            ::GxApplyNightRacerLighting(g_nightRacerLighting);
            RuntimeConfigFile::SetNightRacerLighting(g_nightRacerLighting);
        }
        Hint("How drivers are lit on night courses. Original: the game's warm orange. Balanced: a moonlit white, "
             "no brighter than in daylight. Subtle: dimmer still.");
    }
    {
        static constexpr const char* kShadowNames[] = {"Original", "Smooth", "Custom"};
        const Shadows shadows = CurrentShadows();
        ImGui::SetNextItemWidth(220.0f);
        if (ImGui::BeginCombo("Shadows", kShadowNames[static_cast<int>(shadows)])) {
            for (int i = 0; i < 2; ++i) {
                if (ImGui::Selectable(kShadowNames[i], static_cast<int>(shadows) == i)) {
                    const bool smooth = i == 1;
                    SetShadowDistanceFade(smooth);
                    SetShadowSoft(smooth);
                    SetShadowWall(smooth);
                }
            }
            ImGui::EndCombo();
        }
        Hint(g_msaaChoice != 0
                 ? "Smooth: shadows fade out instead of popping. (Their softer edges and the fade on walls are "
                   "off with Smooth edges.)"
                 : "Smooth: shadows fade out instead of popping, with softer edges, and fade on walls.");
    }
    {
        static constexpr const char* kTextureDetail[] = {"Original", "Sharp"};
        ImGui::SetNextItemWidth(220.0f);
        if (ImGui::BeginCombo("Texture detail", kTextureDetail[g_textureDetailSharp ? 1 : 0])) {
            for (int i = 0; i < 2; ++i) {
                if (ImGui::Selectable(kTextureDetail[i], (g_textureDetailSharp ? 1 : 0) == i)) {
                    g_textureDetailSharp = i == 1;
                    GX_SYNC_INLINE();
                    aurora_set_texture_detail(g_textureDetailSharp);
                    RuntimeConfigFile::SetTextureDetailSharp(g_textureDetailSharp);
                }
            }
            ImGui::EndCombo();
        }
        Hint("Sharp: crisper close-up textures, less grain in gradients. The grain part applies from the next "
             "course.");
    }
    if (ImGui::Checkbox("Sharper floors and walls at an angle", &g_forceAnisotropy)) {
        GX_SYNC_INLINE();
        aurora_set_force_texture_anisotropy(g_forceAnisotropy);
        RuntimeConfigFile::SetForceAnisotropy(g_forceAnisotropy);
    }
    Hint("(16x anisotropic filtering)");
    if (ImGui::Checkbox("Smoother shading on karts and drivers", &g_perPixelLighting)) {
        RuntimeConfigFile::SetPerPixelLighting(g_perPixelLighting);
        g_livePerPixelLightingRequest.store(g_perPixelLighting ? 1 : 0, std::memory_order_release);
    }
    Hint("(per-pixel lighting)");

    if (ImGui::TreeNode("Advanced picture")) {
        const bool glowOn = (g_disabledPostProcessingPaths & 0x10u) == 0;
        ImGui::BeginDisabled(!glowOn || RuntimeConfigFile::GlowOverride().has_value());
        {
            static constexpr const char* kStrengths[] = {"Game's own", "Half"};
            int choice = g_bloomStrength >= 100 ? 0 : 1;
            ImGui::SetNextItemWidth(160.0f);
            if (ImGui::Combo("Glow strength", &choice, kStrengths, 2)) {
                g_bloomStrength = choice == 0 ? 100 : 50;
                RuntimeConfigFile::SetBloomStrength(static_cast<uint32_t>(g_bloomStrength));
            }
        }
        bool soft = g_bloomSoftThreshold;
        if (ImGui::Checkbox("Only real highlights glow", &soft)) {
            SetBloomSoft(soft);
        }
        bool modern = g_bloomModernBlur;
        if (ImGui::Checkbox("Tighter glow, sized to each screen", &modern)) {
            SetBloomModern(modern);
        }
        ImGui::EndDisabled();
        if (DependentCheckbox("Keep racers out of the glow", &g_bloomRacerMask, glowOn, "needs Glow on")) {
            GX_SYNC_INLINE();
            ::GxApplyBloomRacerMask(g_bloomRacerMask);
            RuntimeConfigFile::SetBloomRacerMask(g_bloomRacerMask);
        }
        if (!glowOn) {
            Hint("These need Glow on.");
        }
        ImGui::Separator();
        bool fade = g_shadowFade;
        if (ImGui::Checkbox("Shadows fade with distance", &fade)) {
            SetShadowDistanceFade(fade);
        }
        bool softEdges = g_shadowSoftEdges;
        if (DependentCheckbox("Softer shadow edges", &softEdges, g_msaaChoice == 0, "not with Smooth edges")) {
            SetShadowSoft(softEdges);
        }
        bool wall = g_shadowWallFade;
        if (DependentCheckbox("Shadows fade on walls", &wall, g_msaaChoice == 0, "not with Smooth edges")) {
            SetShadowWall(wall);
        }
        ImGui::Separator();
        // disable_copy_filter, shown the positive way round: ticked = the Wii's filter is on.
        bool copyFilter = !g_disableCopyFilter;
        if (ImGui::Checkbox("The Wii's slight vertical blur", &copyFilter)) {
            g_disableCopyFilter = !copyFilter;
            GX_SYNC_INLINE();
            aurora_set_disable_copy_filter(g_disableCopyFilter);
            RuntimeConfigFile::SetDisableCopyFilter(g_disableCopyFilter);
        }
        Hint("The console's anti-flicker filter on screen copies. Off is sharper. (copy filter)");
        if (ImGui::Checkbox("Hide new objects until they're ready", &g_skipUnreadyPipelines)) {
            GX_SYNC_INLINE();
            aurora_set_skip_unready_pipelines(g_skipUnreadyPipelines);
            RuntimeConfigFile::SetSkipUnreadyPipelines(g_skipUnreadyPipelines);
        }
        Hint("Instead of a hitch while a new shader compiles, the object shows a few frames late. "
             "(skip draws while shaders compile)");
#if defined(__APPLE__)
        const bool metalFxSupported = aurora_is_metalfx_spatial_supported();
        ImGui::BeginDisabled(!metalFxSupported);
        if (ImGui::Checkbox("MetalFX spatial upscaling", &g_metalFxSpatialUpscaling)) {
            aurora_set_metalfx_spatial(g_metalFxSpatialUpscaling);
            RuntimeConfigFile::SetMetalFxSpatialUpscaling(g_metalFxSpatialUpscaling);
        }
        ImGui::EndDisabled();
        switch (aurora_get_metalfx_status()) {
        case AURORA_METALFX_ACTIVE:
            ImGui::TextDisabled("Active: upscaling the game image before the overlay.");
            break;
        case AURORA_METALFX_NOT_UPSCALING:
            ImGui::TextDisabled("Choose a lower Sharpness to use MetalFX.");
            break;
        case AURORA_METALFX_UNSUPPORTED:
            ImGui::TextDisabled("Requires macOS 13+, Metal, and a MetalFX-capable GPU.");
            break;
        case AURORA_METALFX_ERROR:
            ImGui::TextDisabled("Unavailable after a renderer error; toggle off and on to retry.");
            break;
        case AURORA_METALFX_DISABLED:
            if (metalFxSupported) {
                ImGui::TextDisabled("Render below output resolution for sharper lower-cost output.");
            } else {
                ImGui::TextDisabled("MetalFX spatial upscaling is unavailable on this device.");
            }
            break;
        }
#endif
        ImGui::Separator();
        ImGui::TextDisabled("Graphics API: %s", GraphicsApiDisplayName());
        ImGui::TreePop();
    }
}

// The F10 bar's "Frame rate" menu (doc 77): smooth motion, the split-screen rate, VSync, input lag, the FPS readout.
// The hints say how the first two combine (split_screen_experiment.cpp overrides the interpolation in its races).
void DrawFrameRateSettings() {
    constexpr std::array<const char*, kFrameInterpolationTargetFps.size()> kFrameInterpolationModes{
        "Off", "120 fps", "180 fps", "240 fps", "300 fps", "360 fps",
    };
    const char* currentFrameInterpolationMode =
        kFrameInterpolationModes[static_cast<size_t>(g_frameInterpolationMode)];
    bool frameInterpolationModeChanged = false;
    ImGui::SetNextItemWidth(220.0f);
    if (ImGui::BeginCombo("Smooth motion in races", currentFrameInterpolationMode)) {
        for (int mode = 0; mode < static_cast<int>(kFrameInterpolationModes.size()); ++mode) {
            const bool selected = g_frameInterpolationMode == mode;
            if (ImGui::Selectable(kFrameInterpolationModes[static_cast<size_t>(mode)], selected)) {
                g_frameInterpolationMode = mode;
                frameInterpolationModeChanged = true;
            }
            if (selected) {
                ImGui::SetItemDefaultFocus();
            }
        }
        ImGui::EndCombo();
    }
    if (frameInterpolationModeChanged) {
        const uint32_t targetFps = kFrameInterpolationTargetFps[static_cast<size_t>(g_frameInterpolationMode)];
        ApplyInterpolationFps();
        RuntimeConfigFile::SetFrameInterpolationFps(targetFps);
        LimitResolutionForFrameRate();
        if (aurora_get_display_mode() == AURORA_DISPLAY_MODE_EXCLUSIVE) {
            // Re-apply exclusive mode so the display refresh tracks the new target.
            aurora_set_display_mode(AURORA_DISPLAY_MODE_EXCLUSIVE);
        }
    }
    Hint("Adds in-between frames so motion looks smoother (frame interpolation; experimental, you may see "
         "artifacts). Off on the menus.");
    const double refreshRate = aurora_get_display_refresh_rate();
    const uint32_t targetFps = kFrameInterpolationTargetFps[static_cast<size_t>(g_frameInterpolationMode)];
    if (refreshRate > 0.0) {
        char line[160];
        if (targetFps > 0 && targetFps > refreshRate + 1.0) {
            std::snprintf(line, sizeof(line), "Your monitor runs at %.0f Hz: above that, frames come unevenly%s.",
                          refreshRate, g_vsync ? "" : " (VSync is off)");
            ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + 400.0f);
            ImGui::TextColored(ImVec4(1.0f, 0.75f, 0.25f, 1.0f), "%s", line);
            ImGui::PopTextWrapPos();
        } else {
            std::snprintf(line, sizeof(line), "Your monitor runs at %.0f Hz.", refreshRate);
            Hint(line);
        }
    }
    if (!g_resolutionLimitNote.empty()) {
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + 400.0f);
        ImGui::TextColored(ImVec4(1.0f, 0.75f, 0.25f, 1.0f), "%s", g_resolutionLimitNote.c_str());
        ImGui::PopTextWrapPos();
    }
    ImGui::Separator();
    {
        // Races with 3 or more screens (the game draws those at 30 fps); split_screen_experiment.cpp.
        constexpr std::array<const char*, 4> kValues{"auto", "60", "60i", "30"};
        constexpr std::array<const char*, 4> kLabels{
            "Auto", "60", "60 smoothed (game at 30)", "30 (the game's own)",
        };
        const auto saved = RuntimeConfigFile::SplitScreenFrameRate();
        int current = 0; // not set = Auto (every split-screen race since U3)
        for (size_t i = 0; i < kValues.size(); ++i) {
            if (saved && *saved == kValues[i]) {
                current = static_cast<int>(i);
            }
        }
        ImGui::SetNextItemWidth(220.0f);
        if (ImGui::BeginCombo("Split-screen frame rate", kLabels[static_cast<size_t>(current)])) {
            for (size_t i = 0; i < kValues.size(); ++i) {
                const bool selected = current == static_cast<int>(i);
                if (ImGui::Selectable(kLabels[i], selected)) {
                    RuntimeConfigFile::SetSplitScreenFrameRate(kValues[i]);
                }
                if (selected) {
                    ImGui::SetItemDefaultFocus();
                }
            }
            ImGui::EndCombo();
        }
        static constexpr const char* kHints[] = {
            "Races with 3-12 screens. Auto: 60 while this PC keeps up, else 30 smoothed to 60, else 30; it tries "
            "60 again by itself. Smooth motion above applies at 60 and at least 60 when smoothed; at 30 it is off.",
            "Races with 3-12 screens run at 60. Smooth motion above applies.",
            "Races with 3-12 screens: the game runs at 30, shown at 60 (or the smooth motion rate if higher).",
            "Races with 3-12 screens run at the game's own 30. Smooth motion is off in them.",
        };
        Hint(kHints[current]);
    }
    ImGui::Separator();
    if (ImGui::Checkbox("Wait for the monitor (VSync)", &g_vsync)) {
        aurora_enable_vsync(g_vsync);
        RuntimeConfigFile::SetVsync(g_vsync);
    }
    Hint("Even frame pacing and no tearing; may add a little input lag.");
    if (ImGui::Checkbox("Lower input lag (about 10 ms)", &g_lateTickStart)) {
        VI_HLE_SetLateTickStart(g_lateTickStart);
        RuntimeConfigFile::SetLateTickStart(g_lateTickStart);
    }
    Hint("Reads your input just before each frame instead of right after the last one. A frame that doesn't "
         "finish in time is shown one frame late, so turn this off if you see stutter.");
    // The debug overlay builds on the FPS readout, so it holds the checkbox on without
    // touching the saved show_fps value.
    bool showFps = g_showFps || g_debugOverlay;
    ImGui::BeginDisabled(g_debugOverlay);
    if (ImGui::Checkbox("Show FPS", &showFps)) {
        g_showFps = showFps;
        RuntimeConfigFile::SetShowFps(g_showFps);
    }
    ImGui::EndDisabled();
}

// The problem report's progress and result (problem_report.h), bottom left, for 8 seconds.
// While solo testing is in effect, a small banner at the top left, so a setting left on from testing is
// seen before an event's race (otherwise players 2-8 drive nothing: the CPU has their karts).
void DrawSoloTestingBanner() {
    // Also the environment switches that change what the game does (kill, opt-in and test switches,
    // env_switches.h), so one left set from testing is seen before an event's race.
    const std::vector<std::string>& switches = EnvSwitches::InEffect();
    const bool solo = PAD_HLE_SoloTesting();
    if (!solo && switches.empty()) {
        return;
    }
    ImGui::SetNextWindowPos(ImVec2(10.0f, 10.0f), ImGuiCond_Always);
    ImGui::SetNextWindowBgAlpha(0.6f);
    constexpr ImGuiWindowFlags kFlags = ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoDecoration |
                                        ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoInputs |
                                        ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoNav |
                                        ImGuiWindowFlags_NoSavedSettings;
    if (ImGui::Begin("Solo testing banner", nullptr, kFlags)) {
        if (solo) {
            ImGui::TextColored(ImVec4(1.0f, 0.75f, 0.25f, 1.0f), "Solo testing: the CPU drives the other players (F10 > Testing)");
        }
        if (!switches.empty()) {
            std::string line = "Test switches: ";
            for (size_t i = 0; i < switches.size(); ++i) {
                line += (i == 0 ? "" : ", ") + switches[i];
            }
            ImGui::TextColored(ImVec4(1.0f, 0.75f, 0.25f, 1.0f), "%s", line.c_str());
        }
    }
    ImGui::End();
}

void DrawProblemReportNotice() {
    const std::string status = ProblemReport::LastStatus();
    if (status.empty() || ProblemReport::SecondsSinceStatus() > 8.0) {
        return;
    }
    const ImGuiIO& io = ImGui::GetIO();
    ImGui::SetNextWindowPos(ImVec2(10.0f, io.DisplaySize.y - 10.0f), ImGuiCond_Always, ImVec2(0.0f, 1.0f));
    ImGui::SetNextWindowBgAlpha(0.7f);
    constexpr ImGuiWindowFlags kFlags = ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoDecoration |
                                        ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoInputs |
                                        ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoNav |
                                        ImGuiWindowFlags_NoSavedSettings;
    if (ImGui::Begin("Problem report", nullptr, kFlags)) {
        ImGui::TextUnformatted(status.c_str());
    }
    ImGui::End();
}

namespace debug_overlay {

constexpr float kGraphWindowMs = 2000.0f;
constexpr float kGameFrameMs = 1000.0f / 60.0f;
constexpr ImVec2 kGraphSize{420.0f, 90.0f};
constexpr ImU32 kNativeColor = IM_COL32(235, 235, 235, 255);
constexpr ImU32 kInterpolatedColor = IM_COL32(90, 200, 120, 255);
constexpr ImU32 kMissedColor = IM_COL32(255, 80, 80, 255);
constexpr ImU32 kLateColor = IM_COL32(255, 220, 60, 255);
// A present this far past its scheduled slot is visibly mistimed.
constexpr float kLatePresentMs = 1.0f;
constexpr ImU32 kBusyColor = IM_COL32(255, 170, 60, 220);
constexpr ImU32 kWaitColor = IM_COL32(110, 160, 255, 200);
constexpr ImVec4 kHeaderColor{0.55f, 0.8f, 1.0f, 1.0f};
constexpr ImVec4 kWarnColor{1.0f, 0.75f, 0.25f, 1.0f};

struct StepSample {
    float ms = 0.0f;     // duration, also the plotted height
    float overlay = -1;  // optional second series (negative: none)
    ImU32 color = kNativeColor;
};

// Time-axis step plot: every sample is as wide as it lasted, so a hitch reads as a wide, tall
// step and graphs sharing kGraphWindowMs line up in time. Newest sample is at the right edge.
void DrawStepGraph(const char* id, const StepSample* samples, size_t count, float yMaxMs,
                   std::initializer_list<std::pair<float, const char*>> references, ImU32 overlayColor) {
    ImDrawList* draw = ImGui::GetWindowDrawList();
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    const ImVec2 end{origin.x + kGraphSize.x, origin.y + kGraphSize.y};
    ImGui::Dummy(kGraphSize);
    ImGui::PushID(id);
    draw->AddRectFilled(origin, end, IM_COL32(0, 0, 0, 110));
    const auto yOf = [&](float ms) {
        return end.y - std::clamp(ms / yMaxMs, 0.0f, 1.0f) * kGraphSize.y;
    };
    for (const auto& [ms, label] : references) {
        if (ms <= 0.0f || ms > yMaxMs) {
            continue;
        }
        const float y = yOf(ms);
        draw->AddLine(ImVec2(origin.x, y), ImVec2(end.x, y), IM_COL32(255, 255, 255, 60));
        draw->AddText(ImVec2(origin.x + 2.0f, y - ImGui::GetTextLineHeight()), IM_COL32(255, 255, 255, 120), label);
    }
    char top[32];
    std::snprintf(top, sizeof(top), "%.0f ms", yMaxMs);
    draw->AddText(ImVec2(end.x - ImGui::CalcTextSize(top).x - 2.0f, origin.y), IM_COL32(255, 255, 255, 120), top);

    const float pixelsPerMs = kGraphSize.x / kGraphWindowMs;
    float right = end.x;
    float previousY = -1.0f;
    float previousOverlayY = -1.0f;
    for (size_t i = count; i-- > 0 && right > origin.x;) {
        const StepSample& sample = samples[i];
        const float left = std::max(origin.x, right - sample.ms * pixelsPerMs);
        const float y = yOf(sample.ms);
        draw->AddLine(ImVec2(left, y), ImVec2(right, y), sample.color, 1.5f);
        if (previousY >= 0.0f) {
            draw->AddLine(ImVec2(right, y), ImVec2(right, previousY), sample.color, 1.0f);
        }
        previousY = y;
        if (sample.overlay >= 0.0f) {
            const float overlayY = yOf(sample.overlay);
            draw->AddLine(ImVec2(left, overlayY), ImVec2(right, overlayY), overlayColor, 1.0f);
            if (previousOverlayY >= 0.0f) {
                draw->AddLine(ImVec2(right, overlayY), ImVec2(right, previousOverlayY), overlayColor, 1.0f);
            }
            previousOverlayY = overlayY;
        }
        right = left;
    }
    ImGui::PopID();
}

// Events per second over the time the counted samples actually cover; a long hitch can make that
// more than the nominal one-second window.
float PerSecond(size_t count, float coveredMs) {
    return coveredMs > 0.0f ? static_cast<float>(count) * 1000.0f / coveredMs : 0.0f;
}

// Y range that keeps the expected frame time in the lower half and still shows spikes.
float GraphRange(float expectedMs, float worstMs) {
    float range = std::max(expectedMs * 2.0f, 8.0f);
    while (range < worstMs && range < 100.0f) {
        range *= 2.0f;
    }
    return range;
}

struct WindowStats {
    float fps = 0.0f;
    float onePercentLowFps = 0.0f;
    float worstMs = 0.0f;
    size_t count = 0;
};

// Stats over the newest samples covering `windowMs`.
template <typename T, typename F>
WindowStats ComputeStats(const T* samples, size_t count, float windowMs, F&& durationOf) {
    WindowStats stats;
    std::vector<float> durations;
    float total = 0.0f;
    for (size_t i = count; i-- > 0 && total < windowMs;) {
        const float ms = durationOf(samples[i]);
        if (ms <= 0.0f) {
            continue;
        }
        durations.push_back(ms);
        total += ms;
    }
    if (durations.empty() || total <= 0.0f) {
        return stats;
    }
    stats.count = durations.size();
    stats.fps = 1000.0f * static_cast<float>(durations.size()) / total;
    const size_t p99 = std::min(durations.size() - 1, durations.size() * 99 / 100);
    std::nth_element(durations.begin(), durations.begin() + static_cast<ptrdiff_t>(p99), durations.end());
    stats.onePercentLowFps = durations[p99] > 0.0f ? 1000.0f / durations[p99] : 0.0f;
    stats.worstMs = *std::max_element(durations.begin(), durations.end());
    return stats;
}

// Interpolation counters are cumulative; the overlay shows them as per-second rates.
struct InterpolationRates {
    Clock::time_point sampledAt{};
    AuroraFrameInterpolationDiagnostics last{};
    uint64_t lastSkippedSlots = 0;
    float sealedPerSecond = 0.0f;
    float lowMatchPercent = 0.0f;
    float replayUnsafePercent = 0.0f;
    float slotReductionsPerSecond = 0.0f;
    float lateSealDropsPerSecond = 0.0f;
    float skippedSlotsPerSecond = 0.0f;
};
InterpolationRates g_interpolationRates;

std::array<float, PerfStats::kFrameHistorySize> g_matchHistory{};
size_t g_matchHistoryWrite = 0;
uint64_t g_matchSampledFrame = UINT64_MAX;

void UpdateInterpolationRates(const AuroraFrameInterpolationDiagnostics& now) {
    InterpolationRates& rates = g_interpolationRates;
    const auto time = Clock::now();
    const uint64_t skipped = aurora_get_skipped_interpolation_slots();
    if (rates.sampledAt == Clock::time_point{} || now.framesSealed < rates.last.framesSealed) {
        rates.sampledAt = time;
        rates.last = now;
        rates.lastSkippedSlots = skipped;
        return;
    }
    const float seconds = std::chrono::duration<float>(time - rates.sampledAt).count();
    if (seconds < 1.0f) {
        return;
    }
    const auto delta = [](uint64_t current, uint64_t previous) {
        return static_cast<float>(current >= previous ? current - previous : 0);
    };
    const float sealed = delta(now.framesSealed, rates.last.framesSealed);
    rates.sealedPerSecond = sealed / seconds;
    rates.lowMatchPercent = sealed > 0 ? 100.0f * delta(now.framesLowMatch, rates.last.framesLowMatch) / sealed : 0;
    rates.replayUnsafePercent =
        sealed > 0 ? 100.0f * delta(now.framesReplayUnsafe, rates.last.framesReplayUnsafe) / sealed : 0;
    rates.slotReductionsPerSecond = delta(now.slotReductions, rates.last.slotReductions) / seconds;
    rates.lateSealDropsPerSecond = delta(now.lateSealDrops, rates.last.lateSealDrops) / seconds;
    rates.skippedSlotsPerSecond = delta(skipped, rates.lastSkippedSlots) / seconds;
    rates.sampledAt = time;
    rates.last = now;
    rates.lastSkippedSlots = skipped;
}

void SectionHeader(const char* text) {
    ImGui::Spacing();
    ImGui::TextColored(kHeaderColor, "%s", text);
}

void Legend(ImU32 color, const char* label) {
    ImGui::SameLine();
    ImGui::ColorButton(label, ImGui::ColorConvertU32ToFloat4(color),
                       ImGuiColorEditFlags_NoTooltip | ImGuiColorEditFlags_NoBorder,
                       ImVec2(ImGui::GetTextLineHeight() * 0.6f, ImGui::GetTextLineHeight() * 0.6f));
    ImGui::SameLine(0.0f, 3.0f);
    ImGui::TextDisabled("%s", label);
}

void DrawPresentSection(uint32_t targetFps) {
    static std::array<AuroraPresentSample, 1024> history{};
    const uint32_t count = aurora_get_present_history(history.data(), static_cast<uint32_t>(history.size()));
    const WindowStats stats =
        ComputeStats(history.data(), count, 1000.0f, [](const AuroraPresentSample& s) { return s.intervalMs; });

    std::vector<StepSample> steps;
    steps.reserve(count);
    float interpolatedMs = 0.0f;
    float totalMs = 0.0f;
    float waitTotal = 0.0f;
    float waitWorst = 0.0f;
    size_t waitCount = 0;
    for (uint32_t i = 0; i < count; ++i) {
        const auto& sample = history[i];
        if (sample.intervalMs <= 0.0f) {
            continue;
        }
        steps.push_back({.ms = sample.intervalMs,
                         .overlay = sample.waitMs,
                         .color = sample.lateMs > kLatePresentMs ? kLateColor
                                  : sample.interpolated          ? kInterpolatedColor
                                                                 : kNativeColor});
    }
    float covered = 0.0f;
    size_t latePresents = 0;
    for (uint32_t i = count; i-- > 0 && covered < 1000.0f;) {
        const auto& sample = history[i];
        covered += sample.intervalMs;
        totalMs += sample.intervalMs;
        if (sample.interpolated) {
            interpolatedMs += sample.intervalMs;
        }
        waitTotal += sample.waitMs;
        waitWorst = std::max(waitWorst, sample.waitMs);
        latePresents += sample.lateMs > kLatePresentMs ? 1 : 0;
        ++waitCount;
    }

    SectionHeader("Presented frames (every frame sent to the display)");
    if (stats.count == 0) {
        ImGui::TextDisabled("No presents yet");
        return;
    }
    ImGui::Text("%.1f fps   1%% low %.1f   worst %.2f ms", stats.fps, stats.onePercentLowFps, stats.worstMs);
    ImGui::Text("interpolated %.0f%% of screen time   present wait avg %.2f / max %.2f ms",
                totalMs > 0 ? 100.0f * interpolatedMs / totalMs : 0.0f,
                waitCount ? waitTotal / static_cast<float>(waitCount) : 0.0f, waitWorst);
    if (latePresents > 0) {
        ImGui::TextColored(kWarnColor, "late presents %.1f/s: shown more than %.0f ms after their slot",
                           PerSecond(latePresents, covered), kLatePresentMs);
    }
    const float expectedMs = targetFps > 60 ? 1000.0f / static_cast<float>(targetFps) : kGameFrameMs;
    char targetLabel[32];
    std::snprintf(targetLabel, sizeof(targetLabel), "%u fps", targetFps > 60 ? targetFps : 60u);
    DrawStepGraph("presents", steps.data(), steps.size(), GraphRange(expectedMs, stats.worstMs),
                  {{expectedMs, targetLabel}, {kGameFrameMs, "60 fps"}}, kWaitColor);
    ImGui::TextDisabled("Legend:");
    Legend(kNativeColor, "native");
    Legend(kInterpolatedColor, "interpolated");
    Legend(kLateColor, "late");
    Legend(kWaitColor, "present wait");
}

void DrawGameFrameSection() {
    std::array<PerfStats::FrameSample, PerfStats::kFrameHistorySize> history{};
    const size_t count = PerfStats::CopyFrameHistory(history.data(), history.size());
    SectionHeader("Game frames (60 Hz simulation + GX)");
    if (count == 0) {
        ImGui::TextDisabled("Collecting...");
        return;
    }
    const WindowStats stats = ComputeStats(history.data(), count, 1000.0f,
                                           [](const PerfStats::FrameSample& s) { return s.intervalMs; });
    std::vector<StepSample> steps;
    steps.reserve(count);
    for (size_t i = 0; i < count; ++i) {
        steps.push_back({.ms = history[i].intervalMs,
                         .overlay = history[i].busyMs,
                         .color = history[i].missedRetrace ? kMissedColor : kNativeColor});
    }
    float busyTotal = 0.0f;
    float busyWorst = 0.0f;
    size_t busyCount = 0;
    size_t missed = 0;
    float covered = 0.0f;
    for (size_t i = count; i-- > 0 && covered < 1000.0f;) {
        covered += history[i].intervalMs;
        busyTotal += history[i].busyMs;
        busyWorst = std::max(busyWorst, history[i].busyMs);
        missed += history[i].missedRetrace ? 1 : 0;
        ++busyCount;
    }
    const float busyAverage = busyCount ? busyTotal / static_cast<float>(busyCount) : 0.0f;
    ImGui::Text("%.1f fps   1%% low %.1f   worst %.2f ms", stats.fps, stats.onePercentLowFps, stats.worstMs);
    if (missed > 0) {
        ImGui::TextColored(kWarnColor, "missed vblank %.1f/s: those frames lose their interpolated slots",
                           PerSecond(missed, covered));
    }
    ImGui::Text("game thread busy avg %.2f / max %.2f ms (budget %.2f ms, %.0f%% used)", busyAverage, busyWorst,
                kGameFrameMs, 100.0f * busyAverage / kGameFrameMs);
    DrawStepGraph("game", steps.data(), steps.size(), GraphRange(kGameFrameMs, stats.worstMs),
                  {{kGameFrameMs, "16.7 ms"}}, kBusyColor);
    ImGui::TextDisabled("Legend:");
    Legend(kNativeColor, "frame time");
    Legend(kMissedColor, "missed vblank");
    Legend(kBusyColor, "game thread busy");
}

void DrawInterpolationSection(uint32_t targetFps) {
    SectionHeader("Frame interpolation");
    AuroraFrameInterpolationDiagnostics diagnostics{};
    aurora_get_frame_interpolation_diagnostics(&diagnostics);
    UpdateInterpolationRates(diagnostics);
    if (targetFps <= 60 || diagnostics.targetFps == 0) {
        ImGui::TextDisabled("Off");
        return;
    }
    const float matchPercent =
        diagnostics.matchable ? 100.0f * static_cast<float>(diagnostics.matches) / diagnostics.matchable : 100.0f;
    if (g_matchSampledFrame != g_presentedFrame) {
        g_matchSampledFrame = g_presentedFrame;
        g_matchHistory[g_matchHistoryWrite] = matchPercent;
        g_matchHistoryWrite = (g_matchHistoryWrite + 1) % g_matchHistory.size();
    }
    const auto& rates = g_interpolationRates;
    ImGui::Text("target %u fps   slots %u/%u   %s%s", diagnostics.targetFps, diagnostics.activeSamples,
                diagnostics.targetSamples, diagnostics.eligible ? "active" : "inactive",
                diagnostics.replaySafe ? "" : ", replay unsafe");
    ImGui::Text("draws matched %.0f%% (%u/%u, %u candidates)", matchPercent, diagnostics.matches,
                diagnostics.matchable, diagnostics.candidates);
    // Matched but rejected by the motion gate: these repeat the end pose in every slot, which looks
    // like duplicated frames while every timing number stays healthy.
    ImGui::TextColored(diagnostics.frozen > 0 ? kWarnColor : ImGui::GetStyleColorVec4(ImGuiCol_Text),
                       "frozen transforms %u (moved %u, turned %u, bad %u)   camera-arc %u", diagnostics.frozen,
                       diagnostics.frozenMoved, diagnostics.frozenTurned,
                       diagnostics.frozen - std::min(diagnostics.frozen, diagnostics.frozenMoved + diagnostics.frozenTurned),
                       diagnostics.rotationCompensated);
    const ImVec4 lowColor = rates.lowMatchPercent > 10.0f ? kWarnColor : ImGui::GetStyleColorVec4(ImGuiCol_Text);
    ImGui::TextColored(lowColor, "low-match frames %.0f%%   replay-unsafe frames %.0f%%", rates.lowMatchPercent,
                       rates.replayUnsafePercent);
    const bool dropping =
        rates.skippedSlotsPerSecond > 0.5f || rates.lateSealDropsPerSecond > 0.5f || rates.slotReductionsPerSecond > 0.5f;
    ImGui::TextColored(dropping ? kWarnColor : ImGui::GetStyleColorVec4(ImGuiCol_Text),
                       "slots dropped %.0f/s   late seals %.0f/s   slot reductions %.0f/s", rates.skippedSlotsPerSecond,
                       rates.lateSealDropsPerSecond, rates.slotReductionsPerSecond);
    // Unmatched draws render their end-frame pose in every slot: low match means parts of the
    // scene move at 60 Hz even though presents run at the target rate.
    std::array<float, PerfStats::kFrameHistorySize> ordered{};
    for (size_t i = 0; i < ordered.size(); ++i) {
        ordered[i] = g_matchHistory[(g_matchHistoryWrite + i) % g_matchHistory.size()];
    }
    ImGui::PlotLines("##match", ordered.data(), static_cast<int>(ordered.size()), 0, "draws matched % (per game frame)",
                     0.0f, 100.0f, ImVec2(kGraphSize.x, 45.0f));
}

void DrawRendererSection(double refreshRate, bool vsync) {
    SectionHeader("Renderer");
    const AuroraStats* stats = aurora_get_stats();
    ImGui::Text("%s   display %.0f Hz   VSync %s", GraphicsApiDisplayName(), refreshRate, vsync ? "on" : "off");
    if (stats != nullptr) {
        ImGui::Text("%u draws (%u merged)   %u pipelines   %u compiling", stats->drawCallCount,
                    stats->mergedDrawCallCount, stats->createdPipelines, stats->queuedPipelines);
        ImGui::Text("upload/frame: vtx %.1f KB  idx %.1f KB  uni %.1f KB  tex %.1f KB", stats->lastVertSize / 1024.0f,
                    stats->lastIndexSize / 1024.0f, stats->lastUniformSize / 1024.0f,
                    stats->lastTextureUploadSize / 1024.0f);
    }
}

} // namespace debug_overlay

void DrawFpsOverlay() {
    AuroraPresentTiming presentTiming{};
    aurora_get_present_timing(&presentTiming);
    const uint32_t targetFps = kFrameInterpolationTargetFps[static_cast<size_t>(g_frameInterpolationMode)];
    const double refreshRate = aurora_get_display_refresh_rate();
    const bool interpolationInactive = targetFps > 60 && !aurora_display_shows_interpolation();
    const bool unevenPacing =
        !g_vsync && !interpolationInactive && refreshRate > 0.0 && targetFps > refreshRate + 1.0;
    PerfStats::SetOverlayEnabled(g_debugOverlay);
    const bool showFps = g_showFps || g_debugOverlay;
    if (!showFps && !unevenPacing && !interpolationInactive) {
        return;
    }

    const ImGuiIO& io = ImGui::GetIO();
    constexpr float kMargin = 10.0f;
    const float top = g_topBarVisible ? ImGui::GetFrameHeight() + kMargin : kMargin;
    ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x - kMargin, top), ImGuiCond_Always, ImVec2(1.0f, 0.0f));
    ImGui::SetNextWindowBgAlpha(0.55f);
    constexpr ImGuiWindowFlags kFlags = ImGuiWindowFlags_AlwaysAutoResize |
                                         ImGuiWindowFlags_NoDecoration |
                                         ImGuiWindowFlags_NoFocusOnAppearing |
                                         ImGuiWindowFlags_NoInputs |
                                         ImGuiWindowFlags_NoMove |
                                         ImGuiWindowFlags_NoNav |
                                         ImGuiWindowFlags_NoSavedSettings;
    if (ImGui::Begin("FPS Overlay", nullptr, kFlags)) {
        if (showFps && presentTiming.sampleCount == 0) {
            ImGui::TextUnformatted("FPS: --");
        } else if (showFps) {
            // Present timing includes the additional frames produced by
            // interpolation, so this remains the actual displayed FPS.
            ImGui::Text("FPS: %.1f", presentTiming.framesPerSecond);
            // Replay-unsafe frames hold the presented cadence with duplicated
            // slots, so the counter alone reads 180 while the motion on screen
            // is 60 Hz. Surface the divergence instead of hiding it.
            if (presentTiming.effectiveFramesPerSecond <
                presentTiming.framesPerSecond * 0.95) {
                ImGui::TextColored(ImVec4(1.0f, 0.75f, 0.25f, 1.0f), "Motion: %.1f",
                                   presentTiming.effectiveFramesPerSecond);
            }
        }
        if (g_showFps) {
            if (const char* label = SplitScreenFrameRateLabel()) {
                ImGui::TextUnformatted(label);
            }
        }
        if (interpolationInactive) {
            ImGui::TextColored(ImVec4(1.0f, 0.75f, 0.25f, 1.0f),
                               "%u FPS interpolation has no effect on a %.0f Hz display.", targetFps,
                               refreshRate);
        }
        if (unevenPacing) {
            ImGui::TextColored(ImVec4(1.0f, 0.75f, 0.25f, 1.0f),
                               "%u FPS interpolation on a %.0f Hz display without VSync is not smooth.\n"
                               "Enable VSync for smooth motion.",
                               targetFps, refreshRate);
        }
        if (g_debugOverlay) {
            ImGui::SetWindowFontScale(0.9f);
            debug_overlay::DrawPresentSection(targetFps);
            debug_overlay::DrawGameFrameSection();
            debug_overlay::DrawInterpolationSection(targetFps);
            debug_overlay::DrawRendererSection(refreshRate, g_vsync);
            ImGui::SetWindowFontScale(1.0f);
        }
    }
    ImGui::End();
}

void DrawShaderCompilationStatus() {
    const uint32_t queuedPipelines = aurora_get_queued_pipeline_count();
    if (queuedPipelines == 0) {
        return;
    }

    constexpr float kMargin = 10.0f;
    const float top = g_topBarVisible ? ImGui::GetFrameHeight() + kMargin : kMargin;
    ImGui::SetNextWindowPos(ImVec2(kMargin, top), ImGuiCond_Always);
    ImGui::SetNextWindowBgAlpha(0.55f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(7.0f, 4.0f));
    constexpr ImGuiWindowFlags kFlags = ImGuiWindowFlags_AlwaysAutoResize |
                                        ImGuiWindowFlags_NoDecoration |
                                        ImGuiWindowFlags_NoFocusOnAppearing |
                                        ImGuiWindowFlags_NoInputs |
                                        ImGuiWindowFlags_NoMove |
                                        ImGuiWindowFlags_NoNav |
                                        ImGuiWindowFlags_NoSavedSettings;
    if (ImGui::Begin("Shader Compilation Status", nullptr, kFlags)) {
        ImGui::SetWindowFontScale(0.85f);
        ImGui::Text("%u shader%s compiling", queuedPipelines, queuedPipelines == 1 ? "" : "s");
    }
    ImGui::End();
    ImGui::PopStyleVar();
}

void DrawStartupScreen() {
    if (!StartupScreenVisible()) {
        return;
    }

    const ImGuiViewport* viewport = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(viewport->Pos, ImGuiCond_Always);
    ImGui::SetNextWindowSize(viewport->Size, ImGuiCond_Always);
    ImGui::SetNextWindowBgAlpha(1.0f);
    ImGui::PushStyleColor(ImGuiCol_WindowBg, IM_COL32(0, 0, 0, 255));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
    constexpr ImGuiWindowFlags kFlags = ImGuiWindowFlags_NoDecoration |
                                        ImGuiWindowFlags_NoFocusOnAppearing |
                                        ImGuiWindowFlags_NoInputs |
                                        ImGuiWindowFlags_NoMove |
                                        ImGuiWindowFlags_NoNav |
                                        ImGuiWindowFlags_NoSavedSettings |
                                        ImGuiWindowFlags_NoBringToFrontOnFocus;
    if (ImGui::Begin("Wiicompiled Startup", nullptr, kFlags)) {
        ImGui::SetWindowFontScale(1.25f);
        const char* const kTitle = RuntimeProduct::Active().displayName.data();
        const ImVec2 titleSize = ImGui::CalcTextSize(kTitle);
        const float titleX = std::max(0.0f, (viewport->Size.x - titleSize.x) * 0.5f);
        const float startY = std::max(0.0f, (viewport->Size.y - titleSize.y) * 0.5f);
        ImGui::SetCursorPos(ImVec2(titleX, startY));
        ImGui::TextUnformatted(kTitle);
        float nextY = startY + titleSize.y + 12.0f;
        if (g_bootShaderNotice && !g_bootShadersReady.load(std::memory_order_relaxed)) {
            ImGui::SetWindowFontScale(0.9f);
            char line[96];
            std::snprintf(line, sizeof(line), "Compiling shaders, please hold on: %u remaining",
                          aurora_get_queued_pipeline_count());
            const float lineX = std::max(0.0f, (viewport->Size.x - ImGui::CalcTextSize(line).x) * 0.5f);
            ImGui::SetCursorPos(ImVec2(lineX, startY + titleSize.y * 1.8f));
            ImGui::TextUnformatted(line);
            nextY = ImGui::GetCursorPosY() + 4.0f;
        }
        if (const std::string notice = UnopenedControllerNotice(); !notice.empty()) {
            ImGui::SetWindowFontScale(0.9f);
            const float lineX = std::max(0.0f, (viewport->Size.x - ImGui::CalcTextSize(notice.c_str()).x) * 0.5f);
            ImGui::SetCursorPos(ImVec2(lineX, nextY));
            ImGui::TextColored(ImVec4(1.0f, 0.75f, 0.25f, 1.0f), "%s", notice.c_str());
            nextY = ImGui::GetCursorPosY() + 4.0f;
        }
        constexpr const char* kHint = "Press F10 to open settings";
        ImGui::SetWindowFontScale(0.8f);
        const ImVec2 hintSize = ImGui::CalcTextSize(kHint);
        ImGui::SetCursorPos(ImVec2(std::max(0.0f, (viewport->Size.x - hintSize.x) * 0.5f), nextY));
        ImGui::TextUnformatted(kHint);
    }
    ImGui::End();
    ImGui::PopStyleVar();
    ImGui::PopStyleColor();
}

void UpdateBootShaderState() {
    if (g_bootShadersReady.load(std::memory_order_relaxed)) {
        return;
    }
    const auto now = Clock::now();
    if (g_bootShaderWaitStart == Clock::time_point{}) {
        g_bootShaderWaitStart = now;
    }
    const uint32_t queued = aurora_get_queued_pipeline_count();
    g_bootShaderNotice |= queued > kBootShaderNoticeThreshold;
    if (queued == 0 || now - g_bootShaderWaitStart > kBootShaderWaitLimit) {
        g_bootShadersReady.store(true, std::memory_order_release);
        RuntimeCrash::LogStartupStep(queued == 0 ? "start-up shaders ready" : "start-up shader wait ended at its limit");
    }
}

void DrawExitPrompt() {
    constexpr const char* kTitle = "Exit";
    if (g_exitPromptOpen && !ImGui::IsPopupOpen(kTitle)) ImGui::OpenPopup(kTitle);
    if (!ImGui::BeginPopupModal(kTitle, &g_exitPromptOpen, ImGuiWindowFlags_AlwaysAutoResize)) return;
    ImGui::TextUnformatted("Quit the game?");
    if (ImGui::Button("Exit", ImVec2(120.0f, 0.0f))) ExitForAuroraWindowClose();
    ImGui::SameLine();
    if (ImGui::Button("Cancel", ImVec2(120.0f, 0.0f))) g_exitPromptOpen = false;
    if (!g_exitPromptOpen) ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
}

void DrawRestartPrompt() {
    constexpr const char* kTitle = "Restart required";
    if (g_restartPromptOpen && !ImGui::IsPopupOpen(kTitle)) ImGui::OpenPopup(kTitle);
    if (!ImGui::BeginPopupModal(kTitle, &g_restartPromptOpen, ImGuiWindowFlags_AlwaysAutoResize)) return;
    ImGui::TextUnformatted(g_wiiRemotesEnabled ? "Wii Remotes will be used after you restart the game."
                                               : "Wii Remotes will stop being used after you restart the game.");
    if (ImGui::Button("Exit now", ImVec2(140.0f, 0.0f))) ExitForAuroraWindowClose();
    ImGui::SameLine();
    if (ImGui::Button("Restart later", ImVec2(140.0f, 0.0f))) g_restartPromptOpen = false;
    if (!g_restartPromptOpen) ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
}

void DrawTopBar() {
    if (!g_topBarVisible) {
        return;
    }

    const ImGuiViewport* viewport = ImGui::GetMainViewport();
    ImGui::GetBackgroundDrawList()->AddRectFilled(viewport->Pos,
        ImVec2(viewport->Pos.x + viewport->Size.x, viewport->Pos.y + viewport->Size.y),
        IM_COL32(0, 0, 0, 70));
    constexpr float kHintMargin = 10.0f;
    ImGui::SetNextWindowPos(ImVec2(viewport->Pos.x + viewport->Size.x * 0.5f,
                                 viewport->Pos.y + ImGui::GetFrameHeight() + kHintMargin),
                            ImGuiCond_Always, ImVec2(0.5f, 0.0f));
    ImGui::SetNextWindowBgAlpha(0.55f);
    if (ImGui::Begin("Settings input hint", nullptr,
                     ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize |
                     ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_NoSavedSettings |
                     ImGuiWindowFlags_NoFocusOnAppearing)) {
        for (const char* line : {"Settings open - game controls disabled.",
                                 "Press F10 to return to the game."}) {
            ImGui::SetCursorPosX((ImGui::GetWindowWidth() - ImGui::CalcTextSize(line).x) * 0.5f);
            ImGui::TextUnformatted(line);
        }
    }
    ImGui::End();
    if (!ImGui::BeginMainMenuBar()) return;

    ImGui::TextUnformatted(RuntimeProduct::Active().displayName.data());
    ImGui::Separator();
    // The bar (doc 77): Picture, Frame rate, Players, Controllers, Audio; Testing only with debug_options (or while
    // solo testing is on).
    if (ImGui::BeginMenu("Picture")) {
        DrawPictureSettings();
        ImGui::EndMenu();
    }

    if (ImGui::BeginMenu("Frame rate")) {
        DrawFrameRateSettings();
        ImGui::EndMenu();
    }

    if (ImGui::BeginMenu("Players")) {
        DrawPlayersSettings();
        ImGui::EndMenu();
    }

    ImGui::SetNextWindowSizeConstraints(ImVec2(0.0f, 0.0f), ImVec2(FLT_MAX, viewport->Size.y * 0.75f));
    if (ImGui::BeginMenu("Controllers")) {
        DrawControllerSettings();
        // Nest capture under this menu so opening/closing the modal preserves
        // the settings popup and its current port and scroll position.
        DrawRebindPrompt();
        ImGui::EndMenu();
    }

    const std::string audioLabel = g_audioMuted
        ? "Audio: Muted"
        : "Audio: " + std::to_string(g_audioVolumePercent) + "%";
    // Keep the popup ID stable while the Master slider changes the visible
    // label. Without the ### suffix, ImGui treats every new percentage as a
    // different menu and closes the popup on the first drag update.
    const std::string audioMenuLabel = audioLabel + "###AudioSettingsMenu";
    if (ImGui::BeginMenu(audioMenuLabel.c_str())) {
        DrawAudioSettings();
        DrawRebindPrompt();
        ImGui::EndMenu();
    }

    if (TestingMenuShown() && ImGui::BeginMenu("Testing")) {
        DrawTestingSettings();
        ImGui::EndMenu();
    }

    UpdateNotice::DrawMenuItem();
    if (ImGui::MenuItem("Report problem (F8)")) {
        ProblemReport::RequestAsync("F10 menu");
    }
    if (ImGui::MenuItem("Report on GitHub...")) {
        ProblemReport::RequestAsync("F10 menu, GitHub", true);
    }
    const ImGuiStyle& style = ImGui::GetStyle();
    const float hideWidth = ImGui::CalcTextSize("Hide (F10)").x + style.FramePadding.x * 2.0f;
    const float exitWidth = ImGui::CalcTextSize("X").x + style.FramePadding.x * 2.0f;
    ImGui::SetCursorPosX(std::max(ImGui::GetCursorPosX(),
                                  ImGui::GetWindowWidth() - hideWidth - exitWidth - style.ItemSpacing.x - 8.0f));
    if (ImGui::MenuItem("Hide (F10)")) {
        SetTopBarVisible(false);
    }
    if (ImGui::MenuItem("X")) {
        g_exitPromptOpen = true;
    }
    ImGui::EndMainMenuBar();
}

// Steam's desktop layout maps B to Escape on Valve controllers.
bool ValveControllerConnected() {
    int count = 0;
    SDL_JoystickID* ids = SDL_GetJoysticks(&count);
    bool found = false;
    for (int i = 0; ids != nullptr && i < count && !found; ++i) {
        found = SDL_GetJoystickVendorForID(ids[i]) == 0x28DE && SDL_GetJoystickProductForID(ids[i]) != 0x11FF;
    }
    SDL_free(ids);
    return found;
}

bool IsToggleKey(const SDL_Event& event, SDL_Scancode code) {
    return event.type == SDL_EVENT_KEY_DOWN && !event.key.repeat && event.key.scancode == code;
}

bool IsMouseActivity(const SDL_Event& event) {
    switch (event.type) {
    case SDL_EVENT_MOUSE_MOTION:
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
    case SDL_EVENT_MOUSE_BUTTON_UP:
    case SDL_EVENT_MOUSE_WHEEL:
        return true;
    default:
        return false;
    }
}

// Runs on the thread that pumps SDL events (the same one that calls Draw), so
// the SDL cursor calls are safe here.
void UpdateCursorAutoHide() {
    const bool shouldHide =
        !g_topBarVisible && Clock::now() - g_lastMouseActivity >= kCursorAutoHideDelay;
    if (shouldHide == g_cursorHidden) {
        return;
    }
    g_cursorHidden = shouldHide;
    // ImGui_ImplSDL3_NewFrame calls SDL_ShowCursor every frame unless this flag is set.
    if (shouldHide) {
        ImGui::GetIO().ConfigFlags |= ImGuiConfigFlags_NoMouseCursorChange;
        SDL_HideCursor();
    } else {
        ImGui::GetIO().ConfigFlags &= ~ImGuiConfigFlags_NoMouseCursorChange;
        SDL_ShowCursor();
    }
}

// Alt+Enter toggles the display mode inside aurora without going through the
// F10 combo, so the active mode is compared against the last persisted one
// every frame and written back on change.
void PersistDisplayModeIfChanged() {
    const int active = static_cast<int>(aurora_get_display_mode());
    if (active == g_displayMode) {
        return;
    }
    g_displayMode = active;
    RuntimeConfigFile::SetDisplayMode(std::string(kDisplayModeConfigNames[static_cast<size_t>(active)]));
}

void ApplyInputBlockState() {
    const bool blocked = controller_mapping_wizard::IsActive() || g_rebind.active ||
                         g_exitPromptOpen || g_restartPromptOpen || g_topBarVisible || StartupScreenVisible();
    PADBlockInput(blocked);
    InputBindings::SetInputBlocked(blocked);
}
} // namespace

void InitializeRuntimeSettings() noexcept {
    if (const char* text = EnvSwitches::Get("MKW_FRAME_INTERPOLATION")) {
        g_frameInterpolationMode = FrameInterpolationModeFor(static_cast<uint32_t>(std::strtoul(text, nullptr, 10)));
    }
    PAD_HLE_SetRumbleEnabled(g_rumbleEnabled);
    InputBindings::Reload();
    controller_mapping_wizard::LoadPersistedMappings();
    ApplyConfiguredMappings();
    AudioBackend::Instance().SetMasterVolume(static_cast<float>(g_audioVolumePercent) / 100.0f);
    AudioBackend::Instance().SetMuted(g_audioMuted);
    MusicAttenuation::SetMusicVolume(static_cast<float>(g_musicVolumePercent) / 100.0f);
    MusicAttenuation::SetSoundEffectsVolume(static_cast<float>(g_soundEffectsVolumePercent) / 100.0f);
    MusicAttenuation::SetUiVolume(static_cast<float>(g_uiVolumePercent) / 100.0f);
    MusicAttenuation::SetVoicesVolume(static_cast<float>(g_voicesVolumePercent) / 100.0f);
    MusicAttenuation::SetEnabled(g_attenuateMusicWhenMediaPlays);
    RuntimeGameGraphicsOptions::SetDisabledPostProcessingPaths(g_disabledPostProcessingPaths);
#if defined(__APPLE__)
    aurora_set_metalfx_spatial(g_metalFxSpatialUpscaling);
#endif
    LimitResolutionForFrameRate();
    aurora_set_frame_interpolation_fps(EffectiveInterpolationFps());
    aurora_set_display_mode(static_cast<AuroraDisplayMode>(g_displayMode));
    g_displayMode = static_cast<int>(aurora_get_display_mode());
    aurora_set_disable_copy_filter(g_disableCopyFilter);
    aurora_set_skip_unready_pipelines(g_skipUnreadyPipelines);
    VI_HLE_SetLateTickStart(g_lateTickStart);
    aurora_set_vblank_paced_presents(g_vblankPacedPresents);
    g_strapInputAccepted.store(false, std::memory_order_relaxed);
    g_startupDismissFrame.store(UINT64_MAX, std::memory_order_relaxed);
    g_bootShadersReady.store(false, std::memory_order_relaxed);
    g_bootShaderNotice = false;
    g_bootShaderWaitStart = {};
    g_startupAudioHeld = true;
    AudioBackend::Instance().SetStartupHold(true);
    PADBlockInput(false);
    InputBindings::SetInputBlocked(false);
}

void HandleEvents(const AuroraEvent* events) noexcept {
    if (!events) {
        return;
    }
    for (const AuroraEvent* ev = events; ev->type != AURORA_NONE; ++ev) {
        if (ev->type == AURORA_CONTROLLER_ADDED || ev->type == AURORA_CONTROLLER_REMOVED) {
            g_configuredControllerIndices.fill(std::numeric_limits<int32_t>::min());
        }
        if (ev->type != AURORA_SDL_EVENT) {
            continue;
        }
        controller_mapping_wizard::HandleSdlEvent(ev->sdl);
        if (g_rebind.active && (IsToggleKey(ev->sdl, SDL_SCANCODE_BACKSPACE) ||
                                IsToggleKey(ev->sdl, SDL_SCANCODE_DELETE))) {
            CompleteRebind(g_rebind.kind == RebindKind::Controller ? PAD_NATIVE_BUTTON_DISABLED
                                                                  : static_cast<uint32_t>(PAD_KEY_INVALID));
        }
        if (!g_rebind.active && IsToggleKey(ev->sdl, SDL_SCANCODE_F9)) {
            EightViewRequestEndRace(); // test switch MKW_TEST_END_RACE only
        }
        if (!g_rebind.active && IsToggleKey(ev->sdl, SDL_SCANCODE_F8)) {
            ProblemReport::RequestAsync("F8");
        }
        if (!g_rebind.active && IsToggleKey(ev->sdl, SDL_SCANCODE_F10)) {
            SetTopBarVisible(!g_topBarVisible);
            ApplyInputBlockState();
        }
        if (!g_rebind.active && g_muteHotkey != PAD_KEY_INVALID &&
            IsToggleKey(ev->sdl, static_cast<SDL_Scancode>(g_muteHotkey))) {
            g_audioMuted = !g_audioMuted;
            AudioBackend::Instance().SetMuted(g_audioMuted);
            RuntimeConfigFile::SetAudioMuted(g_audioMuted);
        }
        if (!g_rebind.active && IsToggleKey(ev->sdl, SDL_SCANCODE_ESCAPE)) {
            if (g_restartPromptOpen) {
                g_restartPromptOpen = false;
            } else if (g_exitPromptOpen) {
                g_exitPromptOpen = false;
            } else if (g_topBarVisible) {
                SetTopBarVisible(false);
            } else if (!ValveControllerConnected()) {
                g_exitPromptOpen = true;
            }
            ApplyInputBlockState();
        }
        if (IsMouseActivity(ev->sdl)) {
            g_lastMouseActivity = Clock::now();
        }
    }
}

void ReleaseControllers() noexcept {
    // Aurora drives the LED white on first PADRead and never clears it, and the
    // exit paths terminate the process outright, so do it here.
    bool queued = false;
    for (uint32_t port = 0; port < PAD_MAX_CONTROLLERS; ++port) {
        const s32 index = PADGetIndexForPort(port);
        if (index < 0) continue;
        if (SDL_Gamepad* pad = PADGetSDLGamepadForIndex(static_cast<u32>(index))) {
            SDL_SetGamepadLED(pad, 0, 0, 0);
            queued = true;
        }
    }
    constexpr std::array<uint32_t, PAD_CHANMAX> stopAll{
        PAD_MOTOR_STOP_HARD, PAD_MOTOR_STOP_HARD, PAD_MOTOR_STOP_HARD, PAD_MOTOR_STOP_HARD};
    PADControlAllMotors(stopAll.data());
    PAD_HLE_StopExtraMotors();
    Wiimote::Shutdown();
    // SDL hands LED and rumble reports to its own HIDAPI sender thread rather
    // than writing them here, so without this the process dies before the
    // controller ever receives them.
    if (queued) SDL_Delay(120);
}

// The 8-player TV screen's broadcast graphics (docs/8-player/22-tv-director-ideas.md, idea 5): a
// timing tower down the left of the TV cell, a LIVE bug and a lower third for each new shot. The
// data comes from eight_view_mode.cpp (EightViewGetTvBoard); this only draws.
static ImU32 TvPlayerColour(uint8_t player, float alpha = 1.0f) {
    // Colour A of players 1-8 (docs/8-player/11-player-colours.md).
    static constexpr uint8_t kRgb[8][3] = {{255, 255, 0}, {0, 111, 255}, {255, 0, 0},    {0, 186, 0},
                                           {150, 70, 255}, {150, 90, 40}, {0, 190, 160}, {190, 195, 205}};
    if (player < 1 || player > 8) {
        return IM_COL32(110, 110, 120, static_cast<int>(alpha * 255));
    }
    const uint8_t* c = kRgb[player - 1];
    return IM_COL32(c[0], c[1], c[2], static_cast<int>(alpha * 255));
}

static void DrawTvBoard() {
    EightViewTvBoard board;
    if (StartupScreenVisible() || !EightViewGetTvBoard(board)) {
        return;
    }
    // Where the game picture sits in the window (dynamic_aspect.cpp's viewport policies).
    const ImGuiIO& io = ImGui::GetIO();
    float px = 0.0f, py = 0.0f, pw = io.DisplaySize.x, ph = io.DisplaySize.y;
    if (g_forceAspect && pw > 0.0f && ph > 0.0f) {
        const float aspect = MkwWidescreenInUse() ? 16.0f / 9.0f : 4.0f / 3.0f;
        if (pw / ph > aspect) {
            px = (pw - ph * aspect) * 0.5f;
            pw = ph * aspect;
        } else {
            py = (ph - pw / aspect) * 0.5f;
            ph = pw / aspect;
        }
    }
    const ImVec2 cellMin(px + board.cellX * pw, py + board.cellY * ph);
    const ImVec2 cellMax(cellMin.x + board.cellW * pw, cellMin.y + board.cellH * ph);
    const float cellW = cellMax.x - cellMin.x, cellH = cellMax.y - cellMin.y;
    if (cellW < 40.0f || cellH < 40.0f) {
        return;
    }
    ImDrawList* dl = ImGui::GetBackgroundDrawList();
    ImFont* font = ImGui::GetFont();
    dl->PushClipRect(cellMin, cellMax, true);

    const float margin = std::max(4.0f, cellH * 0.03f);
    const float rowH = std::max(9.0f, std::min(cellH * 0.86f / 13.0f, cellH * 0.058f));
    const float fontSize = rowH * 0.74f;
    const auto text = [&](float x, float y, ImU32 colour, const char* s, float size) {
        dl->AddText(font, size, ImVec2(x, y), colour, s);
    };
    const auto textWidth = [&](const char* s, float size) {
        return font->CalcTextSizeA(size, FLT_MAX, 0.0f, s).x;
    };
    // Wide enough for "12 | P8 BDS  +99.9" without the interval touching the name.
    // The player tag column is as wide as the widest tag shown ("P8", or "P12" once players 10-12 race).
    bool twoDigitTags = false;
    for (uint32_t i = 0; i < board.rows && i < 12; ++i) {
        twoDigitTags = twoDigitTags || board.row[i].player >= 10;
    }
    const float tagW = textWidth(twoDigitTags ? "P12" : "P8", fontSize);
    const float towerW = std::max(rowH * 1.25f + rowH * 0.45f + tagW + rowH * 0.3f +
                                      textWidth("WWW", fontSize) + rowH * 0.6f + textWidth("LEADER", fontSize * 0.88f) +
                                      rowH * 0.3f,
                                  cellW * 0.27f);

    // The tower, unless the game's own result rows show the standings (eight_view_mode.cpp BuildTower).
    if (!board.nativeTower) {
        // Tower header: lap counter.
        float x = cellMin.x + margin, y = cellMin.y + margin;
        char header[32];
        if (board.stage >= 4) {
            std::snprintf(header, sizeof(header), "FINISH");
        } else if (board.stage < 2) {
            std::snprintf(header, sizeof(header), "GRID");
        } else if (board.laps != 0 && board.lap >= board.laps) {
            std::snprintf(header, sizeof(header), "FINAL LAP");
        } else if (board.laps != 0) {
            std::snprintf(header, sizeof(header), "LAP %u/%u", board.lap, board.laps);
        } else {
            std::snprintf(header, sizeof(header), "LAP %u", board.lap);
        }
        dl->AddRectFilled(ImVec2(x, y), ImVec2(x + towerW, y + rowH * 1.15f), IM_COL32(200, 16, 30, 235), rowH * 0.15f,
                          ImDrawFlags_RoundCornersTop);
        text(x + rowH * 0.35f, y + rowH * 0.2f, IM_COL32_WHITE, header, fontSize);
        y += rowH * 1.15f;

        // One row per racer: position, colour stripe, name, interval to the kart ahead.
        for (uint32_t i = 0; i < board.rows && i < 12; ++i) {
            const EightViewTvBoardRow& row = board.row[i];
            const ImVec2 a(x, y), b(x + towerW, y + rowH);
            const ImU32 bg = row.onTv ? IM_COL32(245, 245, 248, 235)
                                      : (i % 2 == 0 ? IM_COL32(14, 16, 24, 200) : IM_COL32(26, 28, 38, 200));
            const ImU32 fg = row.onTv ? IM_COL32(15, 15, 20, 255) : IM_COL32(240, 240, 245, 255);
            const ImU32 dim = row.onTv ? IM_COL32(70, 70, 80, 255) : IM_COL32(150, 150, 165, 255);
            dl->AddRectFilled(a, b, bg);
            char buf[16];
            std::snprintf(buf, sizeof(buf), "%u", row.position);
            const float posW = rowH * 1.25f;
            text(a.x + (posW - textWidth(buf, fontSize)) * 0.5f, a.y + rowH * 0.13f, fg, buf, fontSize);
            dl->AddRectFilled(ImVec2(a.x + posW, a.y + rowH * 0.12f), ImVec2(a.x + posW + rowH * 0.2f, b.y - rowH * 0.12f),
                              TvPlayerColour(row.player));
            float nx = a.x + posW + rowH * 0.45f;
            if (row.player != 0) {
                std::snprintf(buf, sizeof(buf), "P%u", row.player);
                text(nx, a.y + rowH * 0.13f, fg, buf, fontSize);
                nx += tagW + rowH * 0.3f;
                text(nx, a.y + rowH * 0.13f, dim, row.character, fontSize);
            } else {
                text(nx, a.y + rowH * 0.13f, dim, row.character, fontSize);
            }
            if (row.finished && board.stage >= 2) {
                std::snprintf(buf, sizeof(buf), "FIN");
            } else if (i == 0) {
                std::snprintf(buf, sizeof(buf), "%s", board.stage >= 2 ? "LEADER" : "");
            } else if (row.lapsBehind > 0) {
                std::snprintf(buf, sizeof(buf), "+%u LAP%s", row.lapsBehind, row.lapsBehind > 1 ? "S" : "");
            } else if (row.interval >= 0.0f && board.stage >= 2) {
                std::snprintf(buf, sizeof(buf), "+%.1f", row.interval);
            } else {
                buf[0] = '\0';
            }
            const float small = fontSize * 0.88f;
            text(b.x - rowH * 0.3f - textWidth(buf, small), a.y + rowH * 0.18f, dim, buf, small);
            y += rowH;
        }

    }

    // LIVE bug, top right (unless the game's own CtrlRaceLive is shown).
    if (!board.nativeLive) {
        const float size = fontSize * 0.9f;
        const float w = textWidth("LIVE", size) + rowH * 1.1f;
        const ImVec2 a(cellMax.x - margin - w, cellMin.y + margin), b(cellMax.x - margin, cellMin.y + margin + rowH);
        dl->AddRectFilled(a, b, IM_COL32(14, 16, 24, 190), rowH * 0.15f);
        dl->AddCircleFilled(ImVec2(a.x + rowH * 0.45f, a.y + rowH * 0.5f), rowH * 0.2f, IM_COL32(230, 30, 40, 255));
        text(a.x + rowH * 0.8f, a.y + rowH * 0.15f, IM_COL32_WHITE, "LIVE", size);
    }

    // Lower third: slides in at each new shot, stays ~4.5 s, slides out.
    constexpr float kIn = 14.0f, kHold = 270.0f, kOut = 14.0f;
    const float t = static_cast<float>(board.captionSteps);
    if (!board.nativeCaption && board.title[0] != '\0' && t < kIn + kHold + kOut) {
        float show = 1.0f;
        if (t < kIn) {
            show = t / kIn;
        } else if (t > kIn + kHold) {
            show = 1.0f - (t - kIn - kHold) / kOut;
        }
        show = 1.0f - (1.0f - show) * (1.0f - show) * (1.0f - show); // ease out
        const float titleSize = fontSize * 1.3f, subSize = fontSize * 0.95f;
        const float w = std::min(cellW - 2.0f * margin,
                                 std::max(textWidth(board.title, titleSize), textWidth(board.subtitle, subSize)) +
                                     rowH * 1.6f);
        const float h = titleSize + subSize + rowH * 0.7f;
        const float left = cellMin.x + margin - (1.0f - show) * (w + margin);
        const float top = cellMax.y - margin - h;
        dl->AddRectFilled(ImVec2(left, top), ImVec2(left + w, top + h), IM_COL32(14, 16, 24, 215), rowH * 0.12f);
        dl->AddRectFilled(ImVec2(left, top), ImVec2(left + rowH * 0.28f, top + h), TvPlayerColour(board.captionPlayer));
        text(left + rowH * 0.7f, top + rowH * 0.25f, IM_COL32_WHITE, board.title, titleSize);
        text(left + rowH * 0.7f, top + rowH * 0.35f + titleSize, IM_COL32(185, 188, 200, 255), board.subtitle, subSize);
    }
    dl->PopClipRect();
}

void Draw() noexcept {
    // ImGui is only touched on this thread; the render worker replays a frozen copy.
    static bool s_firstFrameLogged = false;
    if (!s_firstFrameLogged) {
        s_firstFrameLogged = true;
        RuntimeCrash::LogStartupStep("first frame");
    }
    ApplyConfiguredMappings();
    UpdateUnopenedControllers();
    PersistDisplayModeIfChanged();
    UpdateCursorAutoHide();
    UpdateBootShaderState();
    if (g_startupAudioHeld && !StartupScreenVisible()) {
        g_startupAudioHeld = false;
        AudioBackend::Instance().SetStartupHold(false);
    }
    PipelinePopInLogTick();
    if (!StartupScreenVisible()) {
        DrawShaderCompilationStatus();
    }
    DrawTvBoard();
    DrawFpsOverlay();
    if (!StartupScreenVisible()) {
        DrawSoloTestingBanner();
    }
    DrawProblemReportNotice();
    UpdateNotice::DrawToast(!StartupScreenVisible());
    DrawTopBar();
    DrawExitPrompt();
    DrawRestartPrompt();
    controller_mapping_wizard::Draw();
    ApplyInputBlockState();
    DrawStartupScreen();
}

// Live video settings (doc 55): MSAA and per-pixel lighting apply during play. The menu only records
// the request; it is applied here, on the game thread between two presented frames, and the game
// waits behind the "Preparing shaders" box until every pipeline it has used is built for the new
// setting, so no model blinks out or draws with an old pipeline afterwards. The frames drawn meanwhile
// carry only the box. MKW_SHADER_WARMUP_WAIT=0 applies the change without waiting (as at start-up).
void ApplyLiveVideoChanges() noexcept {
    const uint32_t msaa = g_liveMsaaRequest.exchange(0, std::memory_order_acq_rel);
    const int ppl = g_livePerPixelLightingRequest.exchange(-1, std::memory_order_acq_rel);
    if (msaa == 0 && ppl < 0) {
        return;
    }
    if (msaa != 0) {
        aurora_set_msaa(msaa);
    }
    if (ppl >= 0) {
        aurora_set_per_pixel_lighting(ppl != 0);
    }
    RT_LOG(RT_TAG_RUNTIME) << "live video change:" << (msaa != 0 ? " msaa " + std::to_string(msaa) + "x" : "")
                           << (ppl >= 0 ? (ppl != 0 ? " per-pixel lighting on" : " per-pixel lighting off") : "")
                           << std::endl;
    if (const char* v = EnvSwitches::Get("MKW_SHADER_WARMUP_WAIT"); v != nullptr && v[0] == '0') {
        return;
    }
    const auto start = Clock::now();
    const bool audioWasHeld = g_startupAudioHeld;
    if (!audioWasHeld) {
        AudioBackend::Instance().SetStartupHold(true);
    }
    // These frames have no game frame to pace against.
    aurora_set_present_schedule(0, 0);
    uint32_t total = 0;
    uint32_t frames = 0;
    // The change and the warm-up it queues take effect at the next frame's begin, so the count is
    // only trusted from the third frame on.
    while (true) {
        const uint32_t left = aurora_get_queued_pipeline_count();
        total = std::max(total, left);
        if (frames >= 3 && left == 0) {
            break;
        }
        if (Clock::now() - start > kBootShaderWaitLimit) {
            RT_LOG(RT_TAG_RUNTIME) << "live video change: warm-up wait gave up with " << left << " left" << std::endl;
            break;
        }
        UpdateAuroraAndProcessEvents();
        if (BeginAuroraFrame()) {
            const ImGuiViewport* viewport = ImGui::GetMainViewport();
            ImGui::SetNextWindowPos(viewport->GetCenter(), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
            ImGui::SetNextWindowSize(ImVec2(420.f, 0.f), ImGuiCond_Always);
            ImGui::Begin("##live_shader_warmup", nullptr,
                         ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                             ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoInputs);
            ImGui::TextUnformatted("Preparing shaders");
            const uint32_t done = total - std::min(total, left);
            char label[64];
            std::snprintf(label, sizeof(label), "%u / %u", done, total);
            ImGui::ProgressBar(total != 0 ? static_cast<float>(done) / static_cast<float>(total) : 0.f,
                               ImVec2(-1.f, 0.f), label);
            ImGui::End();
            EndAuroraFrame();
            ++frames;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(16));
    }
    if (!audioWasHeld) {
        AudioBackend::Instance().SetStartupHold(false);
    }
    const double seconds = std::chrono::duration<double>(Clock::now() - start).count();
    RT_LOG(RT_TAG_RUNTIME) << "live video change: " << total << " pipelines waited for, " << seconds << " s, "
                           << frames << " frames" << std::endl;
}

bool StartupScreenVisible() noexcept {
    return !g_strapInputAccepted.load(std::memory_order_acquire) ||
           !g_bootShadersReady.load(std::memory_order_acquire) ||
           g_presentedFrame < g_startupDismissFrame.load(std::memory_order_relaxed);
}

void NotifyStrapInputAccepted() noexcept {
    bool expected = false;
    if (g_strapInputAccepted.compare_exchange_strong(expected, true, std::memory_order_acq_rel)) {
        g_startupDismissFrame.store(g_presentedFrame + kStrapTransitionCoverFrames,
                                    std::memory_order_release);
    }
}

// MKW_TEST_LIVE_VIDEO=<frame>:<change>,... (testing): makes the menu's live changes at those presented
// frames: msaa1/msaa2/msaa4/msaa8, ppl0/ppl1, ws0/ws1 (4:3 / 16:9). It also turns "Skip draws while
// shaders compile" on, as players have it, and logs the skipped-draw count at each change, so a check
// can see that no draw was dropped after the wait.
void RunLiveVideoTestSchedule() noexcept {
    struct Change {
        uint64_t frame;
        std::string what;
    };
    static const std::vector<Change> s_changes = [] {
        std::vector<Change> changes;
        const char* text = EnvSwitches::Get("MKW_TEST_LIVE_VIDEO");
        for (const char* p = text; p != nullptr && *p != 0;) {
            char* end = nullptr;
            const unsigned long long frame = std::strtoull(p, &end, 10);
            if (end == p || *end != ':') {
                ++p;
                continue;
            }
            const char* what = end + 1;
            const char* stop = what;
            while (*stop != 0 && *stop != ',') {
                ++stop;
            }
            changes.push_back({frame, std::string(what, stop)});
            p = stop;
        }
        if (!changes.empty()) {
            aurora_set_skip_unready_pipelines(true);
        }
        return changes;
    }();
    for (const auto& change : s_changes) {
        if (change.frame != g_presentedFrame) {
            continue;
        }
        RT_LOG(RT_TAG_RUNTIME) << "live video test: frame " << g_presentedFrame << " " << change.what
                               << ", skipped draws so far " << aurora_get_skipped_draw_count() << std::endl;
        if (change.what.rfind("msaa", 0) == 0) {
            g_liveMsaaRequest.store(static_cast<uint32_t>(std::strtoul(change.what.c_str() + 4, nullptr, 10)),
                                    std::memory_order_release);
        } else if (change.what == "ppl0" || change.what == "ppl1") {
            g_livePerPixelLightingRequest.store(change.what[3] == '1' ? 1 : 0, std::memory_order_release);
        } else if (change.what == "ws0" || change.what == "ws1") {
            SetMkwWidescreen(change.what[2] == '1');
        }
    }
    static uint64_t s_lastReport = 0;
    if (!s_changes.empty() && g_presentedFrame >= s_lastReport + 60) {
        s_lastReport = g_presentedFrame;
        RT_LOG(RT_TAG_RUNTIME) << "live video test: frame " << g_presentedFrame << ", skipped draws so far "
                               << aurora_get_skipped_draw_count() << std::endl;
    }
}

void AdvancePresentedFrame() noexcept {
    ++g_presentedFrame;
    RunLiveVideoTestSchedule();
    ApplyLiveVideoChanges();
}
} // namespace settings_overlay

// split_screen_experiment.cpp: the split-screen frame rate controller's interpolation for the
// current race (-1 the user's choice, 0 off, 60 at least 60). Game thread, rare (level changes).
void SetRaceInterpolationOverride(int mode) {
    if (settings_overlay::g_raceInterpolationOverride == mode) {
        return;
    }
    settings_overlay::g_raceInterpolationOverride = mode;
    settings_overlay::ApplyInterpolationFps();
}
