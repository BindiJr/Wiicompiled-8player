// Level of detail and distance hiding study (docs/8-player/34-lod-and-distance.md). Developer
// switches only: with none of MKW_LOD_STUDY, MKW_LOD_KART_FAR=hide or MKW_LOD_SCALE set, nothing here
// changes anything. The fix that is on by default (far low-detail karts kept, so drivers don't float)
// is in eight_view/detail_culling.part.h, whose ScnMgr::UpdateScnRoot hook calls LodStudyAfterScnRoot.
//
// How the game decides what to draw at a distance (USA addresses; PAL in the hooks below):
//   - ClipInfoMgr::UpdateScreenInfo (USA 0x80782C4C) builds each screen's frustum. Its +88 is a
//     distance scale, (c * min(fovy, limit))^2: it depends on the camera's field of view only, not
//     on the screen size, the screen count or the output resolution.
//   - ClipInfoMgr::Update (USA 0x80783344) stores for every ClipInfo and screen slot the squared
//     camera distance times that scale (ClipInfo +0x0C + 4 * slot), and marks it culled (flags
//     +0x20 + slot, bit 0) when that is beyond the ClipInfo's own limit (+0x08, a squared distance
//     given to ClipInfo::Init) or outside the frustum.
//   - The ModelDirector screen check (USA 0x80558F74) switches models flagged 0x20/0x100/0x200 by
//     the same value against a threshold ([md + 0x48] + 0), writing a "don't draw on screen" bit
//     ([md + 0x48] + 4, 1 << screen): 0x20 alone hides the model beyond the threshold, 0x100 is the
//     near model of a pair, 0x200 the far one.
//
// MKW_LOD_STUDY=1 (measurement only): every 600th call of ScnMgr::UpdateScnRoot per scene manager
// (the first 8 times), writes every ModelDirector in its list with its flags, threshold, mask, model
// name and ClipInfo to lod-study.csv in MKW_LOD_STUDY_DIR (default: the working directory), and the
// distance scale of each screen. MKW_LOD_STUDY=trace logs instead, every 600 frames, how many
// racer-screen-frames had a driver drawn and none of its kart (the "floating driver"), per screen.
//
// Found with it: a human racer's low-detail kart (flags 0x2200, seen on every screen but its owner's)
// is hidden beyond 8000, while the driver's low-detail model (0x200) has no limit. The default fix
// keeps that kart (detail_culling.part.h); MKW_LOD_KART_FAR=hide (below) hides the driver with it.
//
// MKW_LOD_SCALE=k (prototype, off by default; changes what is drawn): divides every screen's
// distance scale by k^2, so every distance decision above (detail switches, distance hiding, the
// driver's own "far" test) happens k times farther away. k = 1 is the game as it is.
// MKW_LOD_SCALE_CULL=0 with it: keep the distance hiding (ClipInfo limits) where the game has it
// and move only the detail switches (the far distance given to ClipInfo::Init is divided by k).

#include "abi_bridge.h"
#include "env_switches.h"
#include "guest_function_imports.h"
#include "memory.h"
#include "mkw/guest_types.h"
#include "runtime_log.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <map>
#include <string>
#include <unordered_map>
#include <vector>

using mkw::IsGuestPointer;

uint32_t EightViewScreenCount(); // eight_view_mode.cpp: 6 or 8 in a 6/8-screen race, else 0

namespace {

int StudyMode() {
    static const int mode = [] {
        const char* v = EnvSwitches::Get("MKW_LOD_STUDY");
        if (v == nullptr || *v == 0 || std::strcmp(v, "0") == 0) {
            return 0;
        }
        const int m = std::strcmp(v, "trace") == 0 ? 2 : 1;
        RT_LOGF("lod-study", "LOD study on (%s, measurement only)\n", m == 2 ? "trace" : "dump");
        return m;
    }();
    return mode;
}

float LodScale() {
    static const float scale = [] {
        const char* v = EnvSwitches::Get("MKW_LOD_SCALE");
        float k = v != nullptr ? static_cast<float>(std::atof(v)) : 1.0f;
        if (!(k > 0.0f) || k > 64.0f) {
            k = 1.0f;
        }
        if (k != 1.0f) {
            RT_LOGF("lod-study", "LOD scale %.2f: detail switches and distance hiding %.2fx farther\n", k, k);
        }
        return k;
    }();
    return scale;
}

bool ScaleCull() {
    static const bool on = [] {
        const char* v = EnvSwitches::Get("MKW_LOD_SCALE_CULL");
        return !(v != nullptr && std::strcmp(v, "0") == 0);
    }();
    return on;
}

FILE* Csv() {
    static FILE* file = [] {
        const char* dir = EnvSwitches::Get("MKW_LOD_STUDY_DIR");
        std::filesystem::path path = dir != nullptr && *dir ? std::filesystem::path(dir) : std::filesystem::path(".");
        std::error_code ec;
        std::filesystem::create_directories(path, ec);
        path /= "lod-study.csv";
        FILE* f = std::fopen(path.string().c_str(), "w");
        if (f != nullptr) {
            std::fprintf(f, "dump,scnmgr,md,name,flags,threshold,mask,clip,pos,radius,far2,d0,d1,d2,d3,cf0,cf1,cf2,cf3\n");
            RT_LOGF("lod-study", "writing %s\n", path.string().c_str());
        }
        return f;
    }();
    return file;
}

// Distance scale per frustum entry (address -> +88 as the game made it, and the camera's fovy).
struct ScreenInfo {
    float scale = 0;
    float fovy = 0;
};
std::map<uint32_t, ScreenInfo> g_screens;

// An MDL0's name, if `p` points at one.
std::string Mdl0Name(uint32_t p) {
    if (!IsGuestPointer(p) || Memory::Read32(p) != 0x4D444C30u) { // 'MDL0'
        return {};
    }
    const uint32_t version = Memory::Read32(p + 8);
    const uint32_t sections = version >= 11 ? 14 : 11;
    const uint32_t nameOffset = Memory::Read32(p + 0x10 + sections * 4);
    const uint32_t name = p + nameOffset;
    if (!IsGuestPointer(name) || nameOffset == 0 || nameOffset > 0x1000000) {
        return {};
    }
    std::string s;
    for (uint32_t i = 0; i < 48; ++i) {
        const uint8_t c = Memory::Read8(name + i);
        if (c == 0) {
            break;
        }
        if (c < 0x20 || c > 0x7E) {
            return {};
        }
        s.push_back(static_cast<char>(c));
    }
    return s;
}

// The model name of a ModelDirector: its scene object (+28), then a ResMdl pointer somewhere in it.
std::unordered_map<uint32_t, std::string> g_names;
std::string ModelName(uint32_t md) {
    const auto it = g_names.find(md);
    if (it != g_names.end()) {
        return it->second;
    }
    // Two levels of pointers from the ModelDirector, looking for one to an MDL0 (the scene object's
    // ResMdl, or the ResMdl kept by the director itself).
    std::string name;
    for (uint32_t a = 0; a < 0x60 && name.empty(); a += 4) {
        const uint32_t p = Memory::Read32(md + a);
        if (!IsGuestPointer(p)) {
            continue;
        }
        name = Mdl0Name(p);
        for (uint32_t off = 0; off < 0x200 && name.empty(); off += 4) {
            const uint32_t q = Memory::Read32(p + off);
            name = Mdl0Name(q);
            if (name.empty() && IsGuestPointer(q)) {
                name = Mdl0Name(Memory::Read32(q)); // a ResMdl held by value (a pointer to the data)
            }
        }
        if (!name.empty()) {
            char where[24];
            std::snprintf(where, sizeof(where), "@%X", a);
            name += where;
        }
    }
    if (name.empty()) {
        name = "?";
    }
    g_names.emplace(md, name);
    return name;
}

template <typename F>
void ForEachModel(uint32_t scnMgr, F&& f) {
    const uint32_t list = scnMgr + 88;
    const uint32_t offset = Memory::Read16(list + 10);
    uint32_t node = Memory::Read32(list);
    for (uint32_t k = 0; IsGuestPointer(node) && k < 4096; ++k) {
        f(node);
        node = Memory::Read32(node + offset + 4);
    }
}

void Dump(uint32_t scnMgr, uint32_t dump) {
    FILE* f = Csv();
    if (f == nullptr) {
        return;
    }
    for (const auto& [addr, info] : g_screens) {
        std::fprintf(f, "# dump %u screen info %08X scale %.6g fovy %.3f\n", dump, addr, info.scale, info.fovy);
    }
    ForEachModel(scnMgr, [&](uint32_t md) {
        const uint32_t flags = Memory::Read32(md + 4);
        const uint32_t clip = Memory::Read32(md + 0x44);
        const uint32_t holder = Memory::Read32(md + 0x48);
        float threshold = 0;
        uint32_t mask = 0;
        if (IsGuestPointer(holder)) {
            threshold = Memory::ReadFloat32(holder);
            mask = Memory::Read16(holder + 4);
        }
        std::fprintf(f, "%u,%08X,%08X,%s,%08X,%.6g,%04X", dump, scnMgr, md, ModelName(md).c_str(), flags, threshold, mask);
        if (IsGuestPointer(clip)) {
            std::fprintf(f, ",%08X,%08X,%.6g,%.6g,%.6g,%.6g,%.6g,%.6g,%u,%u,%u,%u\n", clip, Memory::Read32(clip),
                         Memory::ReadFloat32(clip + 4), Memory::ReadFloat32(clip + 8), Memory::ReadFloat32(clip + 12),
                         Memory::ReadFloat32(clip + 16), Memory::ReadFloat32(clip + 20), Memory::ReadFloat32(clip + 24),
                         Memory::Read8(clip + 32), Memory::Read8(clip + 33), Memory::Read8(clip + 34), Memory::Read8(clip + 35));
        } else {
            std::fprintf(f, ",0,0,0,0,0,0,0,0,0,0,0,0\n");
        }
    });
    std::fflush(f);
}

// A racer's models, found through their shared ClipInfo: the kart parts (full body and tyres flagged
// 0x2100, the low-detail kart 0x2200: a human's kart, with the owner logic 0x2000; single-model karts
// 0x20) and the driver (0x100/0x200 pair without 0x2000, or one model without switching).
struct Racer {
    std::vector<uint32_t> kart;   // ModelDirectors that draw the kart
    std::vector<uint32_t> driver; // ModelDirectors that draw the driver
    uint32_t clip = 0;
};

// Racers (groups of a ClipInfo with a driver model). Names come from the MDL0s: kart "body", "tire_*",
// kart LOD "model_lod" (flag 0x20 or 0x2200); driver "model", "model_lod" (0x100/0x200), "model_cpu".
std::vector<Racer> FindRacers(uint32_t scnMgr) {
    std::map<uint32_t, Racer> byClip;
    ForEachModel(scnMgr, [&](uint32_t md) {
        const uint32_t clip = Memory::Read32(md + 0x44);
        if (!IsGuestPointer(clip)) {
            return;
        }
        const uint32_t flags = Memory::Read32(md + 4);
        std::string name = ModelName(md);
        name = name.substr(0, name.find('@'));
        Racer& r = byClip[clip];
        r.clip = clip;
        const bool ownerLogic = (flags & 0x2000u) != 0;
        if (name == "body" || name.rfind("tire", 0) == 0 || (name == "model_lod" && (ownerLogic || (flags & 0x300u) == 0))) {
            r.kart.push_back(md);
        } else if (name == "model" || name == "model_cpu" || name == "model_lod") {
            r.driver.push_back(md);
        }
    });
    std::vector<Racer> out;
    for (auto& [clip, r] : byClip) {
        if (!r.kart.empty() && !r.driver.empty()) {
            out.push_back(std::move(r));
        }
    }
    return out;
}

// Drawn on a screen as far as distance goes: not culled (screens 0-3 only; 4-7's culling is kept by
// the 8-view code) and its "don't draw" bit clear. A model without switching flags is drawn unless
// switched off (0x04000000 clear).
bool DrawnOn(uint32_t md, uint32_t clip, uint32_t screen) {
    const uint32_t flags = Memory::Read32(md + 4);
    if ((flags & 0x04000000u) == 0) {
        return false; // switched off (e.g. a hidden driver; 8-view's hidden spectator stand-ins)
    }
    if (screen < 4 && (Memory::Read8(clip + 32 + screen) & 1) != 0) {
        return false;
    }
    const uint32_t holder = Memory::Read32(md + 0x48);
    if ((flags & 0x320u) == 0 || !IsGuestPointer(holder)) {
        return true;
    }
    return (Memory::Read16(holder + 4) & (1u << screen)) == 0;
}

// Screens to check: 6 or 8 while 8-view is on (however the race was started), else the game's own
// count (at most 4).
uint32_t ScreenCount() {
    const uint32_t eight = EightViewScreenCount();
    if (eight != 0) {
        return std::min(eight, 8u);
    }
    return std::clamp(mkw::GlobalScreenCount().Get(), 1u, 4u);
}

struct TraceCounts {
    uint64_t frames = 0;
    uint64_t floating = 0;      // racer-screen-frames: driver drawn, no kart part drawn
    uint64_t kartDrawn = 0;     // racer-screen-frames with a kart part drawn
    std::array<uint64_t, 8> perScreen{};
};
TraceCounts g_trace;

void Trace(uint32_t scnMgr) {
    const std::vector<Racer> racers = FindRacers(scnMgr);
    if (racers.empty()) {
        return;
    }
    ++g_trace.frames;
    for (const Racer& r : racers) {
        for (uint32_t s = 0; s < ScreenCount(); ++s) {
            bool kart = false, driver = false;
            for (const uint32_t md : r.kart) {
                kart |= DrawnOn(md, r.clip, s);
            }
            for (const uint32_t md : r.driver) {
                driver |= DrawnOn(md, r.clip, s);
            }
            g_trace.kartDrawn += kart ? 1 : 0;
            if (driver && !kart) {
                ++g_trace.floating;
                ++g_trace.perScreen[s];
            }
        }
    }
    if (g_trace.frames % 600 == 0) {
        const auto& p = g_trace.perScreen;
        RT_LOGF("lod-study", "after %llu frames (%zu racers): driver without kart %llu racer-screen-frames "
                "(per screen %llu %llu %llu %llu %llu %llu %llu %llu), kart drawn %llu\n",
                static_cast<unsigned long long>(g_trace.frames), racers.size(),
                static_cast<unsigned long long>(g_trace.floating), (unsigned long long)p[0], (unsigned long long)p[1],
                (unsigned long long)p[2], (unsigned long long)p[3], (unsigned long long)p[4], (unsigned long long)p[5],
                (unsigned long long)p[6], (unsigned long long)p[7], static_cast<unsigned long long>(g_trace.kartDrawn));
    }
}

// MKW_LOD_KART_FAR=hide (study switch, off by default; changes what is drawn): the driver is hidden on a
// screen where none of its kart is drawn, so both go together at 8000. The default, "keep" (far
// low-detail karts stay), is in eight_view/detail_culling.part.h.
bool HideMode() {
    static const bool on = [] {
        const char* v = EnvSwitches::Get("MKW_LOD_KART_FAR");
        const bool hide = v != nullptr && std::strcmp(v, "hide") == 0;
        if (hide) {
            RT_LOGF("lod-study", "far karts: driver hidden with its kart%c", 10);
        }
        return hide;
    }();
    return on;
}

void HideDriversWithKarts(uint32_t scnMgr) {
    for (const Racer& r : FindRacers(scnMgr)) {
        for (uint32_t s = 0; s < ScreenCount(); ++s) {
            bool kart = false;
            for (const uint32_t md : r.kart) {
                kart |= DrawnOn(md, r.clip, s);
            }
            if (kart) {
                continue;
            }
            for (const uint32_t md : r.driver) {
                const uint32_t flags = Memory::Read32(md + 4);
                const uint32_t holder = Memory::Read32(md + 0x48);
                if ((flags & 0x320u) != 0 && IsGuestPointer(holder)) {
                    Memory::Write16(holder + 4, static_cast<uint16_t>(Memory::Read16(holder + 4) | (1u << s)));
                }
            }
        }
    }
}

std::unordered_map<uint32_t, uint32_t> g_calls; // per scene manager
uint32_t g_dumps = 0;

} // namespace

// ClipInfoMgr::UpdateScreenInfo(frustum r3, camera r4) (USA 0x80782C4C, PAL 0x8078707C).
extern "C" void ClipInfoMgr_UpdateScreenInfo_8078707c(CpuContext* ctx) {
    const uint32_t frustum = ctx->gpr[3];
    const uint32_t camera = ctx->gpr[4];
    MKW_GUEST_NEXT(8078707C)(ctx);
    if (StudyMode() != 0 && IsGuestPointer(frustum) && IsGuestPointer(camera)) {
        g_screens[frustum] = {Memory::ReadFloat32(frustum + 88), Memory::ReadFloat32(camera + 16)};
    }
    const float k = LodScale();
    if (k != 1.0f && IsGuestPointer(frustum)) {
        Memory::WriteFloat32(frustum + 88, Memory::ReadFloat32(frustum + 88) / (k * k));
    }
}
REGISTER_NATIVE_WRAPPER_AS(0x8078707C, ClipInfoMgr_UpdateScreenInfo_8078707c, "ClipInfoMgr_UpdateScreenInfo_8078707c");

// ClipInfo::Init(clip r3, pos r4, radius f1, ?, far distance f3, ...) (USA 0x807837F4, PAL 0x80787C24):
// with MKW_LOD_SCALE and MKW_LOD_SCALE_CULL=0 the far limit moves out with the scale, so distance
// hiding stays where the game had it.
extern "C" void ClipInfo_Init_80787c24(CpuContext* ctx) {
    const float k = LodScale();
    if (k != 1.0f && !ScaleCull()) {
        ctx->fpr[3].d = ctx->fpr[3].d / k;
    }
    MKW_GUEST_NEXT(80787C24)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x80787C24, ClipInfo_Init_80787c24, "ClipInfo_Init_80787c24");

// After ScnMgr::UpdateScnRoot (USA 0x8055E508), which runs the screen checks; called from its hook in
// eight_view/detail_culling.part.h.
void LodStudyAfterScnRoot(uint32_t scnMgr) {
    if (!IsGuestPointer(scnMgr)) {
        return;
    }
    if (HideMode()) {
        HideDriversWithKarts(scnMgr);
    }
    const int mode = StudyMode();
    if (mode == 0) {
        return;
    }
    if (mode == 2) {
        Trace(scnMgr);
        return;
    }
    const uint32_t n = ++g_calls[scnMgr];
    if (n % 600 == 0 && n / 600 <= 8) {
        Dump(scnMgr, ++g_dumps);
    }
}
