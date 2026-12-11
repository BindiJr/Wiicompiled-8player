// Draw-replay study (docs/8-player/32-draw-replay-study.md). Measurement only: nothing drawn changes.
//
// Question: at 8 screens the game draws every model once per screen. How much of that is the same GX
// work repeated, differing only in the camera-dependent matrices, so that it could be recorded once
// and replayed per screen with the matrices swapped?
//
// MKW_DRAW_REPLAY_STUDY=1 wraps nw4r::g3d::DrawResMdlDirectly (PAL 0x80069000, USA 0x80068F60, JPN
// 0x80068F20; one call draws one model's opaque or translucent shapes), records everything it sends
// to the GX layer (gx_record.h: gather-pipe commands, display-list calls, native GX setters) and times
// it. Within each frame, a call with the same model and draw arguments (r3 model, r7/r8 opaque and
// translucent byte code, r9 replacement, r10 draw mode; r4-r6 are per-screen matrix arrays) as an
// earlier call is compared with that first one:
//   identical       the same GX stream
//   matrices        differs only in matrix loads (XF 0x000-0x5FF, indexed position/normal/texture
//                   matrix loads): replayable with each screen's matrices
//   matrices+lights also in light registers (XF 0x600-0x67F, indexed light loads): replayable if lights
//                   are transformed per screen too
//   other           something else differs; the first differing command is counted by name
// Every 240 frames with model draws: one summary line, and the most common "other" causes.
// Recording costs time itself, so the times are inflated; the shares are what matter.

#include "abi_bridge.h"
#include "env_switches.h"
#include "guest_function_imports.h"
#include "gx_record.h"
#include "gx_worker.h"
#include "runtime_log.h"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
#include <unordered_map>
#include <vector>

namespace {

// 0 off, 1 record and compare, 2 time only (MKW_DRAW_REPLAY_STUDY=time: no recording, so the times
// aren't inflated; a call is "first" or a repeat by its key alone, and every repeat counts as "other").
int Mode() {
    static const int mode = [] {
        const char* v = EnvSwitches::Get("MKW_DRAW_REPLAY_STUDY");
        const int m = v == nullptr || *v == 0 || std::strcmp(v, "0") == 0 ? 0 : std::strcmp(v, "time") == 0 ? 2 : 1;
        if (m != 0) {
            RT_LOGF("draw-study", "draw-replay study on (measurement only%s)\n", m == 2 ? ", time only" : "");
        }
        return m;
    }();
    return mode;
}
bool Enabled() { return Mode() != 0; }

// One parsed command of a call's GX stream.
struct Cmd {
    uint64_t base = 0;    // what it is: category, opcode/register/address
    uint64_t payload = 0; // hash of its data
    uint8_t mask = 0;     // 0 plain, 1 matrix, 2 light
};

enum Category : uint64_t { kCp = 1, kBp, kXf, kIdx, kDl, kNop, kRaw, kSubmit, kArray };

constexpr uint64_t Mix(uint64_t h, uint64_t v) {
    h ^= v + 0x9E3779B97F4A7C15ull + (h << 6) + (h >> 2);
    return h * 0xff51afd7ed558ccdull;
}

uint64_t Base(Category c, uint64_t detail) { return (static_cast<uint64_t>(c) << 56) | detail; }

void ParseFifo(const std::vector<uint8_t>& b, std::vector<Cmd>& out) {
    size_t i = 0;
    const auto u32 = [&b](size_t at) {
        return (static_cast<uint32_t>(b[at]) << 24) | (static_cast<uint32_t>(b[at + 1]) << 16) |
               (static_cast<uint32_t>(b[at + 2]) << 8) | b[at + 3];
    };
    while (i < b.size()) {
        const uint8_t op = b[i];
        Cmd c;
        if (op == 0x00 || op == 0x48) {
            c.base = Base(kNop, op);
            ++i;
        } else if (op == 0x08 && i + 6 <= b.size()) {
            c.base = Base(kCp, b[i + 1]);
            c.payload = u32(i + 2);
            i += 6;
        } else if (op == 0x61 && i + 5 <= b.size()) {
            const uint32_t v = u32(i + 1);
            c.base = Base(kBp, v >> 24);
            c.payload = v;
            i += 5;
        } else if (op == 0x10 && i + 5 <= b.size()) {
            const uint32_t h = u32(i + 1);
            const uint32_t addr = h & 0xFFFFu;
            const uint32_t n = ((h >> 16) & 0xFFFFu) + 1u;
            if (i + 5 + 4ull * n > b.size()) {
                c.base = Base(kRaw, op);
                c.payload = 0;
                for (size_t k = i; k < b.size(); ++k) c.payload = Mix(c.payload, b[k]);
                out.push_back(c);
                return;
            }
            c.base = Base(kXf, (static_cast<uint64_t>(n) << 16) | addr);
            for (uint32_t k = 0; k < n; ++k) c.payload = Mix(c.payload, u32(i + 5 + 4ull * k));
            // Matrices; lights; channel controls (their light-enable masks follow each screen's lights).
            c.mask = addr < 0x600 ? 1 : addr < 0x680 || (addr >= 0x100E && addr <= 0x1011) ? 2 : 0;
            i += 5 + 4ull * n;
        } else if ((op == 0x20 || op == 0x28 || op == 0x30 || op == 0x38) && i + 5 <= b.size()) {
            c.base = Base(kIdx, op);
            c.payload = u32(i + 1);
            c.mask = op == 0x38 ? 2 : 1;
            i += 5;
        } else if (op == 0x40 && i + 9 <= b.size()) {
            c.base = Base(kDl, 0);
            c.payload = Mix(u32(i + 1), u32(i + 5));
            i += 9;
        } else {
            // A draw or something unknown: the rest is compared as raw bytes.
            c.base = Base(kRaw, op);
            for (size_t k = i; k < b.size(); ++k) c.payload = Mix(c.payload, b[k]);
            out.push_back(c);
            return;
        }
        out.push_back(c);
    }
}

// Which recorded GX calls carry camera-dependent data, by the source line of their recorded lambda
// (study only; update the lines if those files change): transform calls (matrix loads, the indexed
// loads resolved into matrix values) count as matrices; GXLoadLightObjImm (view-space light
// positions) and GXSetFog (ranges from the camera) as per-screen view state.
uint8_t SubmitMask(uint32_t typeIndex) {
    static std::vector<int8_t> cache;
    if (typeIndex >= cache.size()) {
        cache.resize(typeIndex + 1, -1);
    }
    if (cache[typeIndex] < 0) {
        const auto& names = GxRecord::SubmitNames();
        const char* name = typeIndex < names.size() ? names[typeIndex] : "";
        int8_t m = 0;
        if (std::strstr(name, "gx_transform.cpp") != nullptr) {
            m = 1;
        } else if (std::strstr(name, "gx_lighting.cpp:69:") != nullptr || std::strstr(name, "gx_pixel.cpp:71:") != nullptr) {
            m = 2;
        }
        cache[typeIndex] = m;
    }
    return static_cast<uint8_t>(cache[typeIndex]);
}

void Parse(const std::vector<uint32_t>& s, std::vector<Cmd>& out) {
    std::vector<uint8_t> fifo;
    for (size_t i = 0; i + 2 < s.size(); i += 3) {
        const uint32_t kind = s[i];
        if (kind == GxRecord::kFifo) {
            fifo.push_back(static_cast<uint8_t>(s[i + 1]));
            continue;
        }
        if (!fifo.empty()) {
            ParseFifo(fifo, out);
            fifo.clear();
        }
        Cmd c;
        if (kind == GxRecord::kSetArray) {
            // Its own recorded call (the next entry) carries the same arguments: skip that one.
            const uint32_t attr = s[i + 1] >> 24;
            c.base = Base(kArray, attr);
            c.payload = Mix(s[i + 1], s[i + 2]);
            c.mask = attr == 21 || attr == 22 || attr == 23 ? 1 : attr == 24 ? 2 : 0; // POS/NRM/TEX MTX, LIGHT
            out.push_back(c);
            if (i + 5 < s.size() && s[i + 3] == GxRecord::kSubmit) {
                i += 3;
            }
            continue;
        }
        if (kind == GxRecord::kCallDisplayList) {
            c.base = Base(kDl, 1);
            c.payload = Mix(s[i + 1], s[i + 2]);
        } else if (kind == GxRecord::kSubmit) {
            c.base = Base(kSubmit, s[i + 2]);
            c.payload = s[i + 1];
            c.mask = SubmitMask(s[i + 2]);
        } else {
            c.base = Base(kRaw, 0x100 + kind);
            c.payload = Mix(s[i + 1], s[i + 2]);
        }
        out.push_back(c);
    }
    if (!fifo.empty()) {
        ParseFifo(fifo, out);
    }
}

std::string Label(uint64_t base) {
    const auto cat = static_cast<Category>(base >> 56);
    const uint64_t d = base & 0x00FFFFFFFFFFFFFFull;
    char buf[200];
    switch (cat) {
    case kCp: std::snprintf(buf, sizeof(buf), "CP reg 0x%02llX", static_cast<unsigned long long>(d)); break;
    case kBp: std::snprintf(buf, sizeof(buf), "BP reg 0x%02llX", static_cast<unsigned long long>(d)); break;
    case kXf:
        std::snprintf(buf, sizeof(buf), "XF 0x%04llX x%llu", static_cast<unsigned long long>(d & 0xFFFF),
                      static_cast<unsigned long long>(d >> 16));
        break;
    case kIdx: std::snprintf(buf, sizeof(buf), "indexed load 0x%02llX", static_cast<unsigned long long>(d)); break;
    case kDl: std::snprintf(buf, sizeof(buf), "%s", d != 0 ? "GXCallDisplayList" : "FIFO call-list"); break;
    case kNop: std::snprintf(buf, sizeof(buf), "NOP/INVL"); break;
    case kArray: std::snprintf(buf, sizeof(buf), "GXSetArray attr %llu", static_cast<unsigned long long>(d)); break;
    case kSubmit: {
        const auto& names = GxRecord::SubmitNames();
        const char* name = d < names.size() ? names[d] : "?";
        // "... [F = (lambda at path/file.cpp:123:5)]": keep file:line.
        const char* at = std::strstr(name, "lambda at ");
        std::string where = at != nullptr ? std::string(at + 10) : std::string(name);
        const size_t slash = where.find_last_of("/\\");
        if (slash != std::string::npos) where = where.substr(slash + 1);
        if (!where.empty() && where.back() == ']') where.pop_back();
        if (!where.empty() && where.back() == ')') where.pop_back();
        std::snprintf(buf, sizeof(buf), "GX call %s", where.c_str());
        break;
    }
    default: std::snprintf(buf, sizeof(buf), "raw/draw 0x%llX", static_cast<unsigned long long>(d)); break;
    }
    return buf;
}

uint64_t Hash(const std::vector<Cmd>& cmds, int keepMask) {
    // keepMask: payloads of commands with mask <= keepMask count (0: plain only; 2: all).
    uint64_t h = cmds.size();
    for (const Cmd& c : cmds) {
        h = Mix(h, c.base);
        h = Mix(h, c.mask <= keepMask ? c.payload : 0);
    }
    return h;
}

struct Key {
    uint32_t mdl, opa, xlu, repl, mode;
    bool operator==(const Key& o) const {
        return mdl == o.mdl && opa == o.opa && xlu == o.xlu && repl == o.repl && mode == o.mode;
    }
};
struct KeyHash {
    size_t operator()(const Key& k) const {
        return static_cast<size_t>(Mix(Mix(Mix(Mix(k.mdl, k.opa), k.xlu), k.repl), k.mode));
    }
};

struct First {
    std::vector<Cmd> cmds;
    uint64_t full = 0, lights = 0, plain = 0;
};

enum Class { kFirst, kIdentical, kMatrices, kMatricesLights, kCaching, kOther, kClassCount };
const char* const kClassNames[kClassCount] = {"first",           "identical", "matrices",
                                              "matrices+lights/fog", "state caching", "other"};

// True if every plain (unmasked) command of the smaller stream also appears in the larger one: the
// difference is then only state one call sets and the other skips because the model drawn before it
// already set it (g3d skips redundant state), which a replay that starts each screen from known state
// doesn't have to care about. An approximation: order and the skipped values aren't checked.
bool SubsetModuloCaching(const std::vector<Cmd>& a, const std::vector<Cmd>& b) {
    const auto& small = a.size() <= b.size() ? a : b;
    const auto& large = a.size() <= b.size() ? b : a;
    std::unordered_map<uint64_t, uint32_t> have;
    for (const Cmd& c : large) {
        ++have[Mix(c.base, c.mask == 0 ? c.payload : 0)];
    }
    for (const Cmd& c : small) {
        auto it = have.find(Mix(c.base, c.mask == 0 ? c.payload : 0));
        if (it == have.end() || it->second == 0) {
            return false;
        }
        --it->second;
    }
    return true;
}

struct Study {
    std::unordered_map<Key, First, KeyHash> firsts; // this frame
    uint64_t calls[kClassCount] = {};
    double ms[kClassCount] = {};
    std::map<std::string, uint64_t> otherCauses;
    uint32_t frames = 0;
    uint32_t framesWithDraws = 0;
    bool drewThisFrame = false;
    std::vector<uint32_t> stream;
    std::vector<Cmd> cmds;
    int depth = 0;
};

// Sites: model draws (DrawResMdlDirectly), light-texture draws (EGG::LightTexture::Draw), the whole
// light-map pass (EGG::DrawPathLightMap::DrawImpl) and light-texture EFB copies (CopyFromEFB).
constexpr int kSites = 5;
Study g_studies[kSites];
const char* const kSiteNames[kSites] = {"model draws",         "light-texture draws", "light-map passes",
                                        "light-texture copies", "HUD layout updates"};

uint64_t HashMatricesMasked(const std::vector<Cmd>& cmds) {
    uint64_t h = cmds.size();
    for (const Cmd& c : cmds) {
        h = Mix(h, c.base);
        h = Mix(h, c.mask == 1 ? 0 : c.payload);
    }
    return h;
}

void AnalyzeTimeOnly(Study& st, const Key& key, double ms) {
    const bool first = st.firsts.emplace(key, First{}).second;
    const Class cls = first ? kFirst : kOther;
    ++st.calls[cls];
    st.ms[cls] += ms;
    st.drewThisFrame = true;
}

void Analyze(Study& st, const Key& key, double ms) {
    st.cmds.clear();
    Parse(st.stream, st.cmds);
    const uint64_t full = Hash(st.cmds, 2);
    const uint64_t lights = HashMatricesMasked(st.cmds);
    const uint64_t plain = Hash(st.cmds, 0);
    Class cls;
    auto it = st.firsts.find(key);
    if (it == st.firsts.end()) {
        First f;
        f.cmds = st.cmds;
        f.full = full;
        f.lights = lights;
        f.plain = plain;
        st.firsts.emplace(key, std::move(f));
        cls = kFirst;
    } else if (it->second.full == full) {
        cls = kIdentical;
    } else if (it->second.lights == lights) {
        cls = kMatrices;
    } else if (it->second.plain == plain) {
        cls = kMatricesLights;
    } else if (SubsetModuloCaching(it->second.cmds, st.cmds)) {
        cls = kCaching;
    } else {
        cls = kOther;
        const auto& a = it->second.cmds;
        const auto& b = st.cmds;
        const size_t n = std::min(a.size(), b.size());
        std::string cause;
        for (size_t i = 0; i < n; ++i) {
            if (a[i].base != b[i].base) {
                cause = "structure: " + Label(a[i].base) + " vs " + Label(b[i].base);
                break;
            }
            if (a[i].mask == 0 && a[i].payload != b[i].payload) {
                cause = Label(a[i].base);
                break;
            }
        }
        if (cause.empty()) {
            cause = "length " + std::to_string(a.size()) + " vs " + std::to_string(b.size());
        }
        ++st.otherCauses[cause];
    }
    ++st.calls[cls];
    st.ms[cls] += ms;
    st.drewThisFrame = true;
}

} // namespace

void DrawReplayEndFrame(); // draw_replay.cpp

// vi.cpp, before each frame ends.
void DrawReplayStudyEndFrame() {
    DrawReplayEndFrame();
    if (!Enabled()) {
        return;
    }
    for (int site = 0; site < kSites; ++site) {
    Study& st = g_studies[site];
    st.firsts.clear();
    if (!st.drewThisFrame) {
        continue;
    }
    st.drewThisFrame = false;
    if (++st.framesWithDraws < 240) {
        continue;
    }
    const double f = st.framesWithDraws;
    double totalMs = 0;
    uint64_t totalCalls = 0;
    for (int c = 0; c < kClassCount; ++c) {
        totalMs += st.ms[c];
        totalCalls += st.calls[c];
    }
    char line[640];
    int len = std::snprintf(line, sizeof(line), "per frame: %.0f %s, %.2f ms%s", totalCalls / f, kSiteNames[site], totalMs / f,
                            Mode() == 2 ? " (time only: 'other' = every repeat)" : " (recording inflates this)");
    for (int c = 0; c < kClassCount; ++c) {
        len += std::snprintf(line + len, sizeof(line) - len, " | %s %.0f calls %.2f ms (%.0f%%)", kClassNames[c],
                             st.calls[c] / f, st.ms[c] / f, totalMs > 0 ? 100.0 * st.ms[c] / totalMs : 0.0);
    }
    RT_LOGF("draw-study", "%s\n", line);
    std::vector<std::pair<uint64_t, std::string>> causes;
    for (const auto& [k, v] : st.otherCauses) causes.emplace_back(v, k);
    std::sort(causes.rbegin(), causes.rend());
    for (size_t i = 0; i < causes.size() && i < 8; ++i) {
        RT_LOGF("draw-study", "  other: %.1f per frame  %s\n", causes[i].first / f, causes[i].second.c_str());
    }
    st = Study{};
    }
}

namespace {
// Runs the original under the study: time only, or recorded and compared.
template <typename Original>
void Studied(Study& st, const Key& key, CpuContext* ctx, Original original) {
    if (Mode() == 2) {
        const auto start = std::chrono::steady_clock::now();
        original(ctx);
        AnalyzeTimeOnly(st, key, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count());
        return;
    }
    st.stream.clear();
    const auto start = std::chrono::steady_clock::now();
    {
        ++st.depth;
        GxRecord::Scope scope(GxRecord::Mode::Record, st.stream);
        original(ctx);
        --st.depth;
    }
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
    Analyze(st, key, ms);
}
} // namespace

// Called by the DrawResMdlDirectly wrapper (PAL 0x80069000), which draw_replay.cpp owns: returns
// false when the study is off (the caller then goes on), true when the study ran the draw.
bool DrawReplayStudyModel(CpuContext* ctx, void (*original)(CpuContext*)) {
    Study& st = g_studies[0];
    if (!Enabled() || GxWorker::OnWorker() || st.depth != 0) {
        return false;
    }
    const Key key{ctx->gpr[3], ctx->gpr[7], ctx->gpr[8], ctx->gpr[9], ctx->gpr[10]};
    Studied(st, key, ctx, original);
    return true;
}

// EGG::LightTexture::Draw (PAL 0x8022DCE8, USA 0x8022D964): draws one light texture into the EFB,
// apparently once per screen. Keyed by the LightTexture (r3) and its argument (r4).
void GxBloomMarkLightTextureDraw(bool inside); // gx_bloom.cpp (G7 racer key light)
extern "C" void LightTexture_Draw_8022dce8(CpuContext* ctx) {
    GxBloomMarkLightTextureDraw(true);
    Study& st = g_studies[1];
    if (!Enabled() || GxWorker::OnWorker() || st.depth != 0) {
        MKW_GUEST_NEXT(8022DCE8)(ctx);
    } else {
        const Key key{ctx->gpr[3], ctx->gpr[4], 0, 0, 0};
        Studied(st, key, ctx, [](CpuContext* c) { MKW_GUEST_NEXT(8022DCE8)(c); });
    }
    GxBloomMarkLightTextureDraw(false);
}
REGISTER_NATIVE_WRAPPER_AS(0x8022DCE8, LightTexture_Draw_8022dce8, "LightTexture_Draw_8022dce8");

// EGG::DrawPathLightMap::DrawImpl (PAL 0x802218EC, USA 0x8022184C): the light-map pass. Keyed by the
// draw path (r3); r4 is not used as a key in case it is per screen.
extern "C" void DrawPathLightMap_DrawImpl_802218ec(CpuContext* ctx) {
    Study& st = g_studies[2];
    if (!Enabled() || GxWorker::OnWorker() || st.depth != 0) {
        MKW_GUEST_NEXT(802218EC)(ctx);
        return;
    }
    const Key key{ctx->gpr[3], 0, 0, 0, 0};
    Studied(st, key, ctx, [](CpuContext* c) { MKW_GUEST_NEXT(802218EC)(c); });
}
REGISTER_NATIVE_WRAPPER_AS(0x802218EC, DrawPathLightMap_DrawImpl_802218ec, "DrawPathLightMap_DrawImpl_802218ec");

// EGG::LightTexture::CopyFromEFB (PAL 0x8022E410, USA 0x8022E08C). Keyed by the LightTexture (r3).
// The copy is also marked for aurora as a light map (gx_bloom.cpp, night readability).
void GxBloomMarkLightmapCopy(bool inside);
extern "C" void LightTexture_CopyFromEFB_8022e410(CpuContext* ctx) {
    GxBloomMarkLightmapCopy(true);
    Study& st = g_studies[3];
    if (!Enabled() || GxWorker::OnWorker() || st.depth != 0) {
        MKW_GUEST_NEXT(8022E410)(ctx);
    } else {
        const Key key{ctx->gpr[3], 0, 0, 0, 0};
        Studied(st, key, ctx, [](CpuContext* c) { MKW_GUEST_NEXT(8022E410)(c); });
    }
    GxBloomMarkLightmapCopy(false);
}
REGISTER_NATIVE_WRAPPER_AS(0x8022E410, LightTexture_CopyFromEFB_8022e410, "LightTexture_CopyFromEFB_8022e410");

// MainLayout::Update (PAL 0x805E91BC, USA 0x805D2AD0): a HUD layout's update runs inside its control's
// draw. Keyed by the layout (r3): a repeat means the same layout was updated again in the same frame.
// (MainLayout::Draw is already wrapped by the 8-view wipe code, so it isn't a site here.)
extern "C" void MainLayout_Update_805e91bc(CpuContext* ctx) {
    Study& st = g_studies[4];
    if (!Enabled() || GxWorker::OnWorker() || st.depth != 0) {
        MKW_GUEST_NEXT(805E91BC)(ctx);
        return;
    }
    const Key key{ctx->gpr[3], 0, 0, 0, 0};
    Studied(st, key, ctx, [](CpuContext* c) { MKW_GUEST_NEXT(805E91BC)(c); });
}
REGISTER_NATIVE_WRAPPER_AS(0x805E91BC, MainLayout_Update_805e91bc, "MainLayout_Update_805e91bc");
