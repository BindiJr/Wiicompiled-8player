// Bloom (docs/8-player/57-bloom.md). The game's bloom is EGG::DrawPathBloom; DrawImpl runs once per screen
// for each of its passes: 0 builds the glow texture (threshold, ring blurs, combine), 1 releases the screen
// capture, 2 adds the glow to the screen. This hook marks passes 0 and 2 for aurora
// (GX_AURORA_BLOOM_PHASE).
//
// Bloom strength ([video] bloom_strength, percent, 100 = the game's own): pass 2 draws the glow with a screen
// blend (src * (1 - dst) + dst) and the course's tint colour times the composite's intensity (the float at
// +0x2C of the PostEffectBloom at DrawPathBloom +48). Scaling that intensity for the call scales the glow
// exactly; 0 adds nothing. The value is put back after the call, so the course data never changes.
//
// MKW_BLOOM_TRACE=<first>[,<count>] (testing only): logs the bloom objects of pass-0 calls first..first+count
// (counted from boot) and has aurora log their draws and copies.

#include "abi_bridge.h"
#include "env_switches.h"
#include "game_graphics_options.h"
#include "gx_worker.h"
#include "guest_function_imports.h"
#include "memory.h"
#include "../mkw/guest_types.h"
#include "runtime_config.h"
#include "runtime_log.h"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>

extern "C" void AuroraSetBloomPhase(uint32_t phase); // aurora GXAurora.h

namespace {
constexpr uint32_t kPhaseNone = 0xFFu;
constexpr uint32_t kPhaseTraceBit = 0x100u;

struct TraceWindow {
    uint32_t first = 0;
    uint32_t count = 0;
};

const TraceWindow& Trace() {
    static const TraceWindow window = [] {
        TraceWindow w;
        if (const char* v = EnvSwitches::Get("MKW_BLOOM_TRACE")) {
            unsigned first = 0, count = 16;
            if (std::sscanf(v, "%u,%u", &first, &count) >= 1) {
                w.first = first;
                w.count = count;
            }
        }
        return w;
    }();
    return window;
}

void SendPhase(uint32_t phase) {
    if (GxWorker::ShouldDefer()) {
        GxWorker::Submit([phase] { AuroraSetBloomPhase(phase); });
    } else {
        AuroraSetBloomPhase(phase);
    }
}

std::string HexDump(uint32_t addr, uint32_t size) {
    std::string out;
    char buf[16];
    for (uint32_t i = 0; i < size; i += 4) {
        std::snprintf(buf, sizeof(buf), "%s%08X", (i % 32) == 0 ? (i ? "\n    " : "    ") : " ",
                      Memory::Read32(addr + i));
        out += buf;
    }
    return out;
}

void LogObjects(uint32_t self) {
    RT_LOG(RT_TAG_HLE) << "bloom: DrawPathBloom @" << std::hex << self << " flags24 " << Memory::Read16(self + 24)
                       << " flags68 " << Memory::Read16(self + 68) << std::dec << "\n"
                       << HexDump(self, 0x60) << std::endl;
    for (uint32_t off = 28; off <= 48; off += 4) {
        const uint32_t obj = Memory::Read32(self + off);
        if (obj < 0x80000000u || obj >= Memory::kMem2CachedEnd) {
            continue;
        }
        RT_LOG(RT_TAG_HLE) << "bloom: +" << off << " @" << std::hex << obj << " vtbl " << Memory::Read32(obj + 36)
                           << std::dec << "\n"
                           << HexDump(obj, 0xC0) << std::endl;
    }
}
// Bloom strength: [video] bloom_strength, or MKW_BLOOM_STRENGTH=<percent> (testing, captures). Glow Off (F10, bloom
// removed) draws the glow at 0 at once: the game drops its bloom step only when the next scene starts (U3).
uint32_t Strength() {
    static const int env = [] {
        const char* v = EnvSwitches::Get("MKW_BLOOM_STRENGTH");
        return v != nullptr ? std::atoi(v) : -1;
    }();
    if ((RuntimeGameGraphicsOptions::DisabledPostProcessingPaths() & 0x10u) != 0) {
        return 0u;
    }
    return env >= 0 ? static_cast<uint32_t>(env) : RuntimeConfigFile::BloomStrength(100u);
}
} // namespace

// Light maps (night readability, doc 57): EGG::LightTexture::CopyFromEFB is marked for aurora with bloom
// phase 0x10, so aurora knows which copies are light maps (the textures karts and drivers are lit with).
// Called by the CopyFromEFB wrapper (draw_replay_study.cpp holds the hook).
extern "C" void aurora_set_lightmap_mode(int mode);     // aurora bloom.cpp
extern "C" void aurora_set_lightmap_pixel(bool enabled); // aurora bloom.cpp
extern "C" void aurora_set_bloom_racer_mask(bool enabled); // aurora bloom.cpp

// Racer light ([video] racer_light, night readability): bit 0 = soft (the light maps' highlights rolled off,
// aurora light-map mode 5), bit 1 = crisp (light-map lookups per pixel), bit 2 = bloom leaves racers out
// (racer mask). 0 = the game's own look; the default is 5 (mask + soft, user's pick Dec 10, 2026). The settings
// menu calls this when the choice changes. At start the soft and mask parts are set before the first frame
// (plain flags, so the scene's render targets have the mask from the start and no race rebuilds its
// pipelines for it); crisp, which asks aurora to rebuild pipelines, waits for the first light map.
void GxApplyRacerLight(uint32_t style) {
    aurora_set_lightmap_mode((style & 1u) != 0 ? 5 : 0);
    aurora_set_lightmap_pixel((style & 2u) != 0);
    aurora_set_bloom_racer_mask((style & 4u) != 0);
}

extern "C" void aurora_set_racer_key_light(float gain, float saturation, float cap, float cool); // aurora bloom.cpp

// Night racer lighting ([video] night_racer_lighting, G7): the light on the drivers at night. On night courses the
// course's light set lights every driver's light map with a strong warm key light (Moonview: 1.0/1.0/0.59): the
// orange glow on caps and heads, which bloom then spreads.
//   0 Original: the game's look (no racer light, key light as the course has it).
//   1 Balanced: the key light capped at a daylight level and made a neutral moonlit white.
//   2 Subtle: the key light dimmer still and nearly grey, the soft racer light on top.
// Keeping racers out of the bloom (the racer mask) was part of Balanced and Subtle; since U3 it is its own setting in
// the Glow group ([video] bloom_racer_mask, GxApplyBloomRacerMask), so the presets no longer touch it.
struct NightPreset {
    uint32_t racerLight; // racer_light bits: 1 soft, 2 crisp (bit 4, the mask, is bloom_racer_mask now)
    float keyGain, keySaturation, keyCap, keyCool;
};
constexpr NightPreset kNightPresets[3] = {
    {0u, 1.f, 1.f, 0.f, 0.f},
    {0u, 1.f, 0.f, 0.55f, 1.f},
    {1u, 0.6f, 0.2f, 0.45f, 1.f},
};
namespace {
void ApplyNightPreset(uint32_t preset) {
    const NightPreset& p = kNightPresets[preset > 2u ? 1u : preset];
    aurora_set_lightmap_mode((p.racerLight & 1u) != 0 ? 5 : 0);
    aurora_set_lightmap_pixel((p.racerLight & 2u) != 0);
    aurora_set_racer_key_light(p.keyGain, p.keySaturation, p.keyCap, p.keyCool);
}

// The courses the game sets at night (course ids as in Racedata settings +0): Wario's Gold Mine, Moonview Highway,
// Rainbow Road, GCN Waluigi Stadium, N64 DK's Jungle Parkway, SNES Ghost Valley 2, N64 Skyscraper, DS Twilight House.
// The night presets act only there: a day course's key light is the sun (DK Summit's lit the racers grey-cyan).
bool IsNightCourse(uint32_t course) {
    switch (course) {
    case 0x07: case 0x0A: case 0x0D: case 0x12: case 0x15: case 0x18: case 0x27: case 0x29: return true;
    default: return false;
    }
}

uint32_t g_wantedNightPreset = UINT32_MAX; // the setting (UINT32_MAX: not read yet)
uint32_t g_appliedNightPreset = UINT32_MAX;

// The preset in effect: the setting on a night course, Original anywhere else. Applied when it changes.
void ApplyEffectiveNightPreset() {
    if (g_wantedNightPreset == UINT32_MAX) {
        g_wantedNightPreset = RuntimeConfigFile::NightRacerLighting(1u);
    }
    const mkw::Racedata racedata = mkw::Racedata::Get();
    const uint32_t course = racedata.Address() != 0 ? racedata.Race().Settings().CourseId().Get() : 0xFFu;
    const uint32_t effective = IsNightCourse(course) ? g_wantedNightPreset : 0u;
    if (effective != g_appliedNightPreset) {
        g_appliedNightPreset = effective;
        ApplyNightPreset(effective);
    }
}
} // namespace

void GxApplyNightRacerLighting(uint32_t preset) {
    g_wantedNightPreset = preset;
    g_appliedNightPreset = UINT32_MAX;
    ApplyEffectiveNightPreset();
}

// Glow: keep racers out of it ([video] bloom_racer_mask, U3). The settings menu calls this when it changes.
void GxApplyBloomRacerMask(bool enabled) {
    aurora_set_bloom_racer_mask(enabled);
}

namespace {
// At start, before the first frame: the soft and mask parts (plain flags, so the scene's render targets have
// the mask from the start and no race rebuilds its pipelines for it). The key light (it marks aurora's uniforms
// dirty) and crisp (it asks aurora to rebuild pipelines) wait for the first light map.
const bool s_racerLightAtStart = [] {
    const NightPreset& p = kNightPresets[std::min(RuntimeConfigFile::NightRacerLighting(1u), 2u)];
    aurora_set_lightmap_mode((p.racerLight & 1u) != 0 ? 5 : 0);
    aurora_set_bloom_racer_mask(RuntimeConfigFile::BloomRacerMask());
    return true;
}();
} // namespace

// G7: EGG::LightTexture::Draw (the light map being drawn from the course's lights) is marked with bloom phase 0x11,
// so aurora can adjust the light set's key light there (racer key light). Called by the LightTexture::Draw wrapper.
// Each light map: the night preset for this course (a cheap check; applied only when it changes).
void ApplyNightRacerLightingOnce() {
    ApplyEffectiveNightPreset();
}

void GxBloomMarkLightTextureDraw(bool inside) {
    ApplyNightRacerLightingOnce();
    constexpr uint32_t kPhaseLightTextureDraw = 0x11u;
    SendPhase(inside ? kPhaseLightTextureDraw : kPhaseNone);
}

void GxBloomMarkLightmapCopy(bool inside) {
    ApplyNightRacerLightingOnce();
    constexpr uint32_t kPhaseLightmapCopy = 0x10u;
    SendPhase(inside ? kPhaseLightmapCopy : kPhaseNone);
}

extern "C" void EGG_DrawPathBloom_DrawImpl_8021ccc0(CpuContext* ctx) {
    const uint32_t self = ctx->gpr[3];
    const uint32_t pass = ctx->gpr[4] & 0xFFFFu;
    if (pass != 0 && pass != 2) {
        MKW_GUEST_NEXT(8021CCC0)(ctx);
        return;
    }
    uint32_t phase = pass;
    // Testing only: the traced pass-0 calls, and the pass-2 calls of the same screens after them.
    static uint32_t calls = 0;
    static uint32_t tracedPass2 = 0;
    if (pass == 0) {
        const auto& trace = Trace();
        const uint32_t n = calls++;
        if (trace.count != 0 && n >= trace.first && n < trace.first + trace.count) {
            phase |= kPhaseTraceBit;
            ++tracedPass2;
            LogObjects(self);
        }
    } else if (tracedPass2 != 0) {
        --tracedPass2;
        phase |= kPhaseTraceBit;
    }
    SendPhase(phase);
    const uint32_t strength = Strength();
    const uint32_t composite = pass == 2 && strength < 100u ? Memory::Read32(self + 48u) : 0u;
    if (composite >= 0x80000000u && composite < Memory::kMem2CachedEnd) {
        const uint32_t intensityAddr = composite + 0x2Cu;
        const float intensity = Memory::ReadFloat32(intensityAddr);
        Memory::WriteFloat32(intensityAddr, intensity * static_cast<float>(strength) / 100.f);
        MKW_GUEST_NEXT(8021CCC0)(ctx);
        Memory::WriteFloat32(intensityAddr, intensity);
    } else {
        MKW_GUEST_NEXT(8021CCC0)(ctx);
    }
    SendPhase(kPhaseNone);
}
REGISTER_NATIVE_WRAPPER_AS(0x8021CCC0, EGG_DrawPathBloom_DrawImpl_8021ccc0, "EGG_DrawPathBloom_DrawImpl_8021ccc0");
