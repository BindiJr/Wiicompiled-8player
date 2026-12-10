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
#include "gx_worker.h"
#include "guest_function_imports.h"
#include "memory.h"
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
        if (obj < 0x80000000u || obj >= 0x94000000u) {
            continue;
        }
        RT_LOG(RT_TAG_HLE) << "bloom: +" << off << " @" << std::hex << obj << " vtbl " << Memory::Read32(obj + 36)
                           << std::dec << "\n"
                           << HexDump(obj, 0xC0) << std::endl;
    }
}
// Bloom strength: [video] bloom_strength, or MKW_BLOOM_STRENGTH=<percent> (testing, captures).
uint32_t Strength() {
    static const int env = [] {
        const char* v = EnvSwitches::Get("MKW_BLOOM_STRENGTH");
        return v != nullptr ? std::atoi(v) : -1;
    }();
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
constexpr uint32_t kDefaultRacerLight = 5u;
void GxApplyRacerLight(uint32_t style) {
    aurora_set_lightmap_mode((style & 1u) != 0 ? 5 : 0);
    aurora_set_lightmap_pixel((style & 2u) != 0);
    aurora_set_bloom_racer_mask((style & 4u) != 0);
}

namespace {
const bool s_racerLightAtStart = [] {
    const uint32_t style = RuntimeConfigFile::RacerLight(kDefaultRacerLight);
    aurora_set_lightmap_mode((style & 1u) != 0 ? 5 : 0);
    aurora_set_bloom_racer_mask((style & 4u) != 0);
    return true;
}();
} // namespace

// G7: EGG::LightTexture::Draw (the light map being drawn from the course's lights) is marked with bloom phase 0x11,
// so aurora can adjust the light set's key light there (racer key light). Called by the LightTexture::Draw wrapper.
void GxBloomMarkLightTextureDraw(bool inside) {
    constexpr uint32_t kPhaseLightTextureDraw = 0x11u;
    SendPhase(inside ? kPhaseLightTextureDraw : kPhaseNone);
}

void GxBloomMarkLightmapCopy(bool inside) {
    static const bool applied = [] {
        GxApplyRacerLight(RuntimeConfigFile::RacerLight(kDefaultRacerLight));
        return true;
    }();
    (void)applied;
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
    if (composite >= 0x80000000u && composite < 0x94000000u) {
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
