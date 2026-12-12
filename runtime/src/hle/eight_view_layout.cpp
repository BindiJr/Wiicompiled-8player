// 8-player menu layout: one way to lay out players 1-N's parts (model picture, name tag, ...) on a menu
// page, instead of hand-placing each screen. See docs/8-player/18-menu-flow.md section 8.
//
// The game lays out 4 menu players in two rows a side (players 1/2 on top, 3/4 below). For 5-8 the
// same side columns are cut into ceil(N/2) rows, reading left to right, top to bottom (left 1, 3, 5,
// 7; right 2, 4, 6, 8), as Mario Kart 8 Deluxe does. Every part is placed from numbers the game itself
// uses (the 4-player rows are 170 units apart, layout units with y up and the origin in the middle)
// and shrunk with its row, so the same rules serve every page.
//
// Tuning without a rebuild: eight_view_layout.txt in the user data folder (%LOCALAPPDATA%\WiiCompiled12P), read again whenever it
// changes, lines "key value" (# comments): band_top, band_bottom (the space the rows fill), model_scale,
// name_scale, model_gap (a model picture's middle above its name, at the game's own size), name_half.

#include "eight_view_layout.h"
#include "eight_view_counts.h"
#include "runtime_config.h"
#include "env_switches.h"
#include "runtime_log.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <system_error>
#include <thread>

namespace {
EightViewLayoutTuning g_tuning;
std::filesystem::file_time_type g_tuningStamp{};
bool g_tuningRead = false;
bool g_tuningWatched = false;
// Bumped by the watcher thread when the file's time changes; never destroyed (the thread is detached).
std::atomic<uint32_t>& g_tuningChanges = *new std::atomic<uint32_t>{0};
uint32_t g_tuningChangesSeen = 0;

std::filesystem::path TuningPath() {
    return RuntimeConfigFile::ApplicationDataDirectory() / "eight_view_layout.txt";
}

void ReadTuning() {
    const std::filesystem::path path = TuningPath();
    if (path.empty()) {
        return;
    }
    std::error_code error;
    const auto stamp = std::filesystem::last_write_time(path, error);
    if (error || (g_tuningRead && stamp == g_tuningStamp)) {
        return;
    }
    g_tuningRead = true;
    g_tuningStamp = stamp;
    EightViewLayoutTuning t;
    std::ifstream in(path);
    std::string line;
    while (std::getline(in, line)) {
        char key[64] = {};
        float value = 0;
        if (line.empty() || line[0] == '#' || std::sscanf(line.c_str(), "%63s %f", key, &value) != 2) {
            continue;
        }
        if (std::strcmp(key, "band_top") == 0) t.bandTop = value;
        else if (std::strcmp(key, "band_bottom") == 0) t.bandBottom = value;
        else if (std::strcmp(key, "model_scale") == 0) t.modelScale = value;
        else if (std::strcmp(key, "name_scale") == 0) t.nameScale = value;
        else if (std::strcmp(key, "model_gap") == 0) t.modelGap = value;
        else if (std::strcmp(key, "name_half") == 0) t.nameHalf = value;
        else if (std::strcmp(key, "kart_column_step") == 0) t.kartColumnStep = value;
        else if (std::strcmp(key, "kart_row_lift") == 0) t.kartRowLift = value;
        else if (std::strcmp(key, "kart_grid_width") == 0) t.kartGridWidth = value;
        else if (std::strcmp(key, "kart_scale") == 0) t.kartScale = value;
        else if (std::strcmp(key, "card_band_top") == 0) t.cardBandTop = value;
        else if (std::strcmp(key, "card_band_bottom") == 0) t.cardBandBottom = value;
        else if (std::strcmp(key, "card_gutter") == 0) t.cardGutter = value;
        else if (std::strcmp(key, "card_pad") == 0) t.cardPad = value;
        else if (std::strcmp(key, "card_text_min") == 0) t.cardTextMin = value;
        else if (std::strcmp(key, "card_text_tag") == 0) t.cardTextTag = value;
        else if (std::strcmp(key, "card_text_vehicle") == 0) t.cardTextVehicle = value;
        else if (std::strcmp(key, "card_text_drift") == 0) t.cardTextDrift = value;
        else if (std::strcmp(key, "card_edge") == 0) t.cardEdge = value;
        else if (std::strcmp(key, "card_inner") == 0) t.cardInner = value;
        else if (std::strcmp(key, "card_inner_drift") == 0) t.cardInnerDrift = value;
        else if (std::strcmp(key, "card_inner_vehicle") == 0) t.cardInnerVehicle = value;
        else if (std::strcmp(key, "card_picture") == 0) t.cardPicture = value;
        else if (std::strcmp(key, "roster_scale") == 0) t.rosterScale = value;
    }
    g_tuning = t;
    RT_LOGF("eight-view", "layout: tuning read (band %.0f..%.0f, model x%.2f, name x%.2f, gap %.0f)%c", t.bandTop,
            t.bandBottom, t.modelScale, t.nameScale, t.modelGap, 10);
}

// Looks at the tuning file's time about once a second, off the game thread (audit C4: this used to
// be a file system call on the game thread every 60th layout).
void StartTuningWatcher() {
    std::thread([path = TuningPath()] {
        std::filesystem::file_time_type last{};
        bool existed = false;
        for (;;) {
            std::this_thread::sleep_for(std::chrono::seconds(1));
            std::error_code error;
            const auto stamp = std::filesystem::last_write_time(path, error);
            const bool exists = !error;
            if (exists != existed || (exists && stamp != last)) {
                existed = exists;
                last = stamp;
                g_tuningChanges.fetch_add(1, std::memory_order_release);
            }
        }
    }).detach();
}
} // namespace

// The tuning: read on first use, then again whenever the watcher sees its file change.
const EightViewLayoutTuning& EightViewLayoutTuningNow() {
    if (!g_tuningWatched) {
        g_tuningWatched = true;
        ReadTuning();
        if (!TuningPath().empty()) {
            StartTuningWatcher();
        }
    } else if (const uint32_t changes = g_tuningChanges.load(std::memory_order_acquire);
               changes != g_tuningChangesSeen) {
        g_tuningChangesSeen = changes;
        ReadTuning();
    }
    return g_tuning;
}

// Player p's (0-based) row of `players`, in the column whose 4-player x is `columnX` (player p's own
// side: left for even p). False when p isn't playing.
bool EightViewColumnRow(uint32_t players, uint32_t p, float leftX, float rightX, EightViewRow& out) {
    if (p >= players || players > kMaxLocals) {
        return false;
    }
    const EightViewLayoutTuning& t = EightViewLayoutTuningNow();
    const uint32_t rows = (players + 1) / 2;
    const uint32_t row = p / 2;
    const float pitch = (t.bandTop - t.bandBottom) / static_cast<float>(rows);
    constexpr float kFourPlayerPitch = 170.0f; // the game's 4-player rows (names at 30 and -140)
    out.shrink = pitch / kFourPlayerPitch;
    out.x = (p % 2 == 0) ? leftX : rightX;
    const float rowBottom = t.bandTop - pitch * static_cast<float>(row + 1);
    out.nameY = rowBottom + t.nameHalf * t.nameScale;
    out.modelScale = out.shrink * t.modelScale;
    if (out.modelScale > 1.0f) {
        out.modelScale = 1.0f;
    }
    out.modelY = out.nameY + t.modelGap * out.modelScale;
    return true;
}

bool EightViewCardsOn() {
    static const bool on = [] {
        const char* v = EnvSwitches::Get("MKW_PICK_CARDS");
        return v == nullptr || std::strcmp(v, "0") != 0;
    }();
    return on;
}

namespace {
bool CardCell(uint32_t players, uint32_t p, float halfWidth, float textMin, EightViewCard& out);
}
bool EightViewCardFor(uint32_t players, uint32_t p, float halfWidth, EightViewCard& out) {
    return CardCell(players, p, halfWidth, EightViewLayoutTuningNow().cardTextMin, out);
}
namespace {
bool CardCell(uint32_t players, uint32_t p, float halfWidth, float textMin, EightViewCard& out) {
    if (p >= players || players > kMaxLocals) {
        return false;
    }
    const EightViewLayoutTuning& t = EightViewLayoutTuningNow();
    const uint32_t rows = (players + 1) / 2;
    const float pitch = (t.cardBandTop - t.cardBandBottom) / static_cast<float>(rows);
    out.left = p % 2 == 0;
    out.h = std::max(0.0f, pitch - t.cardGutter); // cells of the grid less a fixed gutter: never touching
    out.cy = t.cardBandTop - pitch * (static_cast<float>(p / 2) + 0.5f);
    const float outer = halfWidth - t.cardEdge, inner = t.cardInner; // (the edge: a safe-area margin)
    const float width = outer - inner;
    const float dir = out.left ? -1.0f : 1.0f; // the outer side
    constexpr float kGap = 3.0f;
    // The picture takes its share, but leaves the text its least width.
    out.pictureW = std::max(0.0f, std::min(t.cardPicture * width, width - textMin - 2.0f * kGap));
    out.pictureX = dir * (outer - out.pictureW / 2.0f);
    out.innerW = std::max(0.0f, out.pictureW - 2.0f * t.cardPad);
    out.innerH = std::max(0.0f, out.h - 2.0f * t.cardPad);
    out.textW = width - out.pictureW - 2.0f * kGap;
    out.textX = dir * (inner + kGap + out.textW / 2.0f);
    return true;
}
} // namespace

void EightViewCardReachIn(EightViewCard& c, float inner) {
    constexpr float kGap = 3.0f;
    const float dir = c.left ? -1.0f : 1.0f; // the outer side
    const float outerEnd = c.textX * dir + c.textW / 2.0f; // (the text area's end by the picture)
    const float innerEnd = std::min(inner + kGap, outerEnd);
    c.textW = outerEnd - innerEnd;
    c.textX = dir * (innerEnd + c.textW / 2.0f);
}
namespace {
// One page's card before the labels: the picture box fitted, the text room reaching in as far as the page allows.
bool PageCard(uint32_t players, uint32_t p, float halfWidth, EightViewCardPage page, EightViewCard& c, float tagScale = 1.0f) {
    const EightViewLayoutTuning& t = EightViewLayoutTuningNow();
    if (page == EightViewCardPage::Characters || page == EightViewCardPage::Teams) {
        if (!CardCell(players, p, halfWidth, kCardTagW * t.cardTextTag * tagScale, c)) { // (the picture gives way to the tag)
            return false;
        }
        c.figureScale = EightViewCardFitFigure(c, kCardCharacterW, kCardCharacterH);
        if (page == EightViewCardPage::Teams) {
            EightViewCardReachIn(c, t.cardInnerDrift);
        }
    } else {
        if (!CardCell(players, p, halfWidth, 0.0f, c)) {
            return false;
        }
        c.figureScale = EightViewCardFitFigure(c, kCardKartW, kCardKartH);
        EightViewCardReachIn(c, page == EightViewCardPage::Vehicles ? t.cardInnerVehicle
                                : page == EightViewCardPage::Drift  ? t.cardInnerDrift
                                                                    : t.cardInner);
    }
    c.areaX = c.textX;
    c.areaW = c.textW;
    return true;
}
} // namespace

bool EightViewCardForPage(uint32_t players, uint32_t p, float halfWidth, EightViewCardPage page, EightViewCard& out) {
    const EightViewLayoutTuning& t = EightViewLayoutTuningNow();
    EightViewCard cv, cd;
    if (!PageCard(players, p, halfWidth, EightViewCardPage::Vehicles, cv) || !PageCard(players, p, halfWidth, EightViewCardPage::Drift, cd)) {
        return false;
    }
    // The labels' widths at the game's scale (the gaps don't scale), and the one factor at which all three fit. The
    // vehicle name and the drift buttons first; the character select's picture then gives way to the name tag at
    // that size (no more), and the tag's own fit is the last word.
    const float vehicleW = kCardVehicleNameW + 2.0f * kCardArrowW * kCardVehicleNameH / kCardArrowH;
    const float driftW = 2.0f * kCardDriftButtonW;
    const float tag = std::max(0.01f, t.cardTextTag), vehicle = std::max(0.01f, t.cardTextVehicle), drift = std::max(0.01f, t.cardTextDrift);
    float shared = std::min({1.0f,
        (cv.areaW - 2.0f * kCardVehicleGap) / (vehicleW * vehicle), cv.innerH / (kCardVehicleNameH * vehicle),
        (cd.areaW - kCardDriftGap) / (driftW * drift), cd.innerH / (kCardDriftButtonH * drift)});
    EightViewCard cc;
    if (!PageCard(players, p, halfWidth, EightViewCardPage::Characters, cc, shared)) {
        return false;
    }
    shared = std::max(0.05f, std::min({shared, cc.areaW / (kCardTagW * tag), cc.h / (kCardTagH * tag)}));
    if (!PageCard(players, p, halfWidth, page, out, shared)) {
        return false;
    }
    out.textShared = shared;
    float group = 0.0f;
    switch (page) {
    case EightViewCardPage::Characters: out.textScale = tag * shared; group = kCardTagW * out.textScale; break;
    case EightViewCardPage::Vehicles: out.textScale = vehicle * shared; group = vehicleW * out.textScale + 2.0f * kCardVehicleGap; break;
    case EightViewCardPage::Drift: out.textScale = drift * shared; group = driftW * out.textScale + kCardDriftGap; break;
    case EightViewCardPage::Teams:
        out.textScale = std::min(out.innerH / kCardTeamButtonsH, out.areaW / kCardTeamButtonsW);
        group = kCardTeamButtonsW * out.textScale;
        break;
    case EightViewCardPage::Courses: return true;
    }
    // The label group begins right beside the picture, on every page.
    const float dir = out.left ? -1.0f : 1.0f;
    const float pictureEnd = out.areaX * dir + out.areaW / 2.0f;
    out.textW = group;
    out.textX = dir * (pictureEnd - group / 2.0f);
    return true;
}

float EightViewFitScale(const EightViewCard& c, float w, float h) {
    return std::min(c.innerW / w, c.innerH / h);
}

float EightViewCardFitFigure(EightViewCard& c, float w, float h) {
    const float k = EightViewFitScale(c, w, h);
    const float spare = c.innerW - k * w;
    if (spare > 0.0f) {
        const float dir = c.left ? -1.0f : 1.0f; // the outer side
        const float outer = c.pictureX * dir + c.pictureW / 2.0f;
        c.pictureW -= spare;
        c.innerW -= spare;
        c.pictureX = dir * (outer - c.pictureW / 2.0f);
        c.textW += spare;
        c.textX += dir * spare / 2.0f;
    }
    return k;
}
