// Part of eight_view_mode.cpp: TV timing tower rows on the race HUD.
// Included once from eight_view_mode.cpp, in order, so it is compiled in that file (one translation
// unit, as before the split on Dec 3, 2026). Not a standalone header: don't include it anywhere else.
// Shared state and helpers are in eight_view_mode.cpp above the includes.

// ---- TV timing tower: the results screen's rows on the race HUD (docs/8-player/22) ------------
// The game's own standings row, CtrlRaceResult (result/ctrl/ResultVS.brctr in Race.szs: position,
// character face, name, player-coloured highlight), built 12 times on the race HUD page the way
// Pages::GPVSLeaderboardUpdate::OnInit (USA 0x80859D50) builds them on the results page, filled from
// the standings with the game's CtrlRaceResult::Fill / FillName (as its FillRows, USA 0x8085A1C8) and
// drawn shrunk into the TV cell. MKW_EIGHT_VIEW_TV_TOWER=0 leaves it out.
namespace {
constexpr uint32_t kResultRowSize = 408;   // GPVSLeaderboardUpdate::OnInit: new(408)
constexpr uint32_t kResultRowNumber = 372; // u8, 1-based: the row's layout variant (CtrlRaceResult::Load)
constexpr uint32_t kResultRowFlag = 380;   // u8, 0 (as OnInit)
constexpr uint32_t kResultRowTally = 384;  // f32 points count-up (CtrlRaceResult::OnUpdate); 0: none
constexpr uint32_t kResultRowExtra = 404;  // u32, 0 (as OnInit)
constexpr uint32_t kCtrlHidden = 0x80;     // u8, UIControl: not drawn
uint32_t g_towerBase = 0;                  // first control index of the tower in the HUD page, 0 if none
std::array<uint32_t, kTowerRows> g_towerRows{};
std::array<int32_t, kTowerRows> g_towerShown{}; // racer each row was last filled with, -1 none
constexpr uint32_t kLiveSize = 408; // RaceHUD::InitCtrlRaceBase: new(408) for CtrlRaceLive
uint32_t g_liveVtable = 0;          // CtrlRaceLive's vtable when found (LiveVtable), else 0
uint32_t g_towerLive = 0;           // the built CtrlRaceLive control
uint32_t g_replayScreen = 0;        // the result row used as the replay screen
// Replay rings (see "Instant replays" with the TV director): sizes, and the block keying the copies.
constexpr uint32_t kHotSlots = 2;            // players recorded at once
constexpr uint32_t kRingFrames = 70;         // 2.3 s at 30 copies a second
uint32_t g_ringBlock = 0;                    // guest memory for the ring copies, one copy's size per slot
uint32_t g_ringStride = 0;                   // bytes per slot (a copy's GX size: RGBA8 4x4 tiles, 64 bytes each)
uint32_t g_ringSlots = 0;                    // hot players the block holds rings for (kHotSlots, or 1)
constexpr uint32_t kCaptionRows = 2;         // the lower third's rows: the karts in the TV shot
std::array<uint32_t, kCaptionRows> g_captionRows{};
std::array<int32_t, kCaptionRows> g_captionShown{-1, -1}; // racer each was last filled with
uint32_t g_captionTitle = 0;                 // a second CtrlRaceLive: the caption's title text
const char* g_captionTitleText = nullptr;    // the title it shows
const char* const kCaptionTitleKeep = "";    // FillCaption: show the title as it is (set by SetCaptionTitleMessage)

// CtrlRaceLive's vtable has no entry in guest_versions.inc, but it follows CtrlRaceLiveMessage's
// (PAL 0x808D3CC8, USA 0x808D52D8) at +0x54 in both builds read (USA 0x808D532C). Checked before
// use: in PAL and USA alike, CtrlRaceLive's initLayout (vtable +80) sits 0x88 bytes before
// CtrlRaceLiveMessage's (PAL 0x807EFA00 / 0x807EFA88, USA 0x808425DC / 0x80842664).
uint32_t LiveVtable() {
    const uint32_t message = MKW_GADDR(808D3CC8);
    const uint32_t live = message + 0x54;
    const uint32_t messageInit = Memory::Read32(message + 80);
    const uint32_t liveInit = Memory::Read32(live + 80);
    const bool ok = IsGuestPointer(messageInit) && liveInit + 0x88 == messageInit;
    static bool s_logged = false;
    if (!s_logged) {
        s_logged = true;
        RT_LOGF("eight-view", "TV tower: CtrlRaceLive vtable %08X %s (initLayout %08X, message's %08X)%c", live,
                ok ? "found" : "not confirmed, no LIVE graphic", liveInit, messageInit, 10);
    }
    return ok ? live : 0;
}

bool TowerSwitch() {
    static const bool on = [] {
        const char* v = std::getenv("MKW_EIGHT_VIEW_TV_TOWER");
        return v == nullptr || std::strcmp(v, "0") != 0;
    }();
    return on;
}
bool TowerWanted() { return TowerSwitch() && HudForSpectators() && g_tvFirst < g_state.screens; }

// Our own controls make no sound: CtrlRaceResult::Load gives a row the results screen's sounds (0xDF,
// 0xE0, UIControl::SetSoundIds), which its animations play as the row appears; at the race start the
// tower's rows played them off screen (user playtest Dec 2, 2026). The race HUD's controls have -1.
void Mute(uint32_t control) {
    Memory::Write32(control + 144, 0xFFFFFFFFu);
    Memory::Write32(control + 148, 0xFFFFFFFFu);
}

// A results row (CtrlRaceResult) on the HUD page at index, built as GPVSLeaderboardUpdate::OnInit
// builds one; number (1-12) picks its layout variant. 0 if it couldn't be allocated.
uint32_t NewResultRow(CpuContext* ctx, uint32_t page, uint32_t index, uint32_t number) {
    ctx->gpr[3] = kResultRowSize;
    MKW_GUEST_FUNC(80229DCC)(ctx); // operator new
    const uint32_t row = ctx->gpr[3];
    if (!IsGuestPointer(row)) {
        return 0;
    }
    ctx->gpr[3] = row;
    MKW_GUEST_FUNC(8063D798)(ctx); // LayoutUIControl::__ct
    Memory::Write32(row, MKW_GADDR(808D3EE8)); // CtrlRaceResult vtable
    Memory::Write8(row + kResultRowNumber, static_cast<uint8_t>(number));
    Memory::Write8(row + kResultRowFlag, 0);
    Memory::WriteFloat32(row + kResultRowTally, 0.0f);
    Memory::Write32(row + kResultRowExtra, 0);
    ctx->gpr[3] = page;
    ctx->gpr[4] = index;
    ctx->gpr[5] = row;
    ctx->gpr[6] = 0;
    MKW_GUEST_FUNC(8060246C)(ctx); // Page::AddControl
    const uint32_t load = Memory::Read32(Memory::Read32(row) + 60); // CtrlRaceResult::Load
    ctx->gpr[3] = row;
    ctx->gpr[12] = load;
    ctx->ctr = load;
    InvokeIndirectCpu(load, ctx);
    Mute(row);
    Memory::Write8(row + kCtrlHidden, 1); // shown once it has a racer
    // The results screen places its rows at depth +50; the race HUD's controls sit at -150
    // (UIControl position z: current +0x0C, base +0x24, +0x54), inside the HUD camera's depth
    // range. At +50 nothing of the row was drawn.
    for (const uint32_t z : {0x0Cu, 0x24u, 0x54u}) {
        Memory::WriteFloat32(row + z, -150.0f);
    }
    return row;
}

// The game's "LIVE" graphic from Live View (online spectating), built as RaceHUD::InitCtrlRaceBase
// builds it for bit 0x200 of GetEnabledCtrlRaceBases: new(408), LayoutUIControl::__ct, the
// CtrlRaceLive vtable, Page::AddControl, then its initLayout (vtable +80: loads
// game_image/Live.brctr and sets message 1337, "LIVE"). The caption's title is a second one.
uint32_t NewLiveText(CpuContext* ctx, uint32_t page, uint32_t index) {
    ctx->gpr[3] = kLiveSize;
    MKW_GUEST_FUNC(80229DCC)(ctx); // operator new
    const uint32_t live = ctx->gpr[3];
    if (!IsGuestPointer(live)) {
        return 0;
    }
    ctx->gpr[3] = live;
    MKW_GUEST_FUNC(8063D798)(ctx); // LayoutUIControl::__ct
    Memory::Write32(live, g_liveVtable);
    ctx->gpr[3] = page;
    ctx->gpr[4] = index;
    ctx->gpr[5] = live;
    ctx->gpr[6] = 0;
    MKW_GUEST_FUNC(8060246C)(ctx); // Page::AddControl
    const uint32_t init = Memory::Read32(g_liveVtable + 80);
    ctx->gpr[3] = live;
    ctx->gpr[12] = init;
    ctx->ctr = init;
    InvokeIndirectCpu(init, ctx);
    Mute(live);
    return live;
}

void BuildTower(CpuContext* ctx, uint32_t page) {
    g_towerRows = {};
    g_towerSlot.fill(0.0f);
    g_towerFade.fill(0.0f);
    g_towerShown.fill(-1);
    g_captionRows = {};
    g_captionShown = {-1, -1};
    g_captionTitle = 0;
    g_captionTitleText = nullptr;
    const CpuContext saved = *ctx;
    uint32_t index = g_towerBase;
    uint32_t built = 0;
    for (uint32_t i = 0; i < kTowerRows; ++i) {
        const uint32_t row = NewResultRow(ctx, page, index++, i + 1);
        if (row == 0) {
            break;
        }
        g_towerRows[i] = row;
        g_hudControls.push_back({row, "tower", kTowerOwner});
        ++built;
    }
    // The replay screen: one more result row, of which only the character picture is shown, stretched over
    // the TV cell, its texture pointed at a ring slot during a replay (RunReplay).
    g_ringBlock = 0; // the ring memory is allocated per race, once the frame size is known (AllocateRings)
    g_ringStride = 0;
    g_ringSlots = 0;
    g_replayScreen = NewResultRow(ctx, page, index++, 1);
    if (g_replayScreen != 0) {
        g_hudControls.push_back({g_replayScreen, "replayscreen", kTowerOwner});
        Memory::WriteFloat32(g_replayScreen + 124, 1000.0f); // draw order key (ControlGroup::Draw sorts on it)
    }
    // The lower third: two more rows (the karts in the shot) under a title.
    for (uint32_t i = 0; i < kCaptionRows; ++i) {
        g_captionRows[i] = NewResultRow(ctx, page, index++, 1);
        if (g_captionRows[i] != 0) {
            g_hudControls.push_back({g_captionRows[i], i == 0 ? "caption0" : "caption1", kTowerOwner});
        }
    }
    if (g_liveVtable != 0) {
        g_towerLive = NewLiveText(ctx, page, index++);
        if (g_towerLive != 0) {
            g_hudControls.push_back({g_towerLive, "live", kTowerOwner});
        }
        g_captionTitle = NewLiveText(ctx, page, index++);
        if (g_captionTitle != 0) {
            Memory::Write8(g_captionTitle + kCtrlHidden, 1);
            // Its text box holds 10 characters (the layout sizes it for "LIVE"): room for 40, with the
            // game's own nw4r::lyt::TextBox::AllocStringBuffer(textBox, length) (PAL 0x8007C3A0).
            const uint32_t root = Memory::Read32(g_captionTitle + kCtrlRootPane);
            // Its width is set now too: the text is wrapped to the box's width when it is set, so a box
            // widened only at draw time still broke "BIGGEST COMEBACK" after 10 characters. The width is the
            // caption rows' width in the title's own units (the same value the draw-time placement writes).
            if (const uint32_t text = root != 0 ? FindChildPane(root, "menu_text") : 0; text != 0) {
                ctx->gpr[3] = text;
                ctx->gpr[4] = 40;
                MKW_GUEST_FUNC(8007C3A0)(ctx);
                Memory::WriteFloat32(text + 0x4C, kTitleBoxWidth);
            }
            g_hudControls.push_back({g_captionTitle, "title", kTowerOwner});
        }
    }
    *ctx = saved;
    RT_LOGF("eight-view", "TV tower: %u result rows built on the race HUD (controls %u-%u), LIVE %s, caption %s%c", built,
            g_towerBase, index - 1, g_towerLive != 0 ? "built" : "not built",
            g_captionRows[0] != 0 && g_captionTitle != 0 ? "built" : "partly built", 10);
}
} // namespace

void NoteTowerRow(uint32_t row, uint32_t racer); // with CtrlRaceResult_Fill below

// Fills the tower from the standings: row i shows the racer in position i + 1. A row is refilled
// only when its racer changes (Fill restarts the row's highlight animation).
void FillTower(CpuContext* ctx, const int32_t* racerAt, uint32_t count, bool show) {
    if (g_towerBase == 0 || g_towerRows[0] == 0) {
        return;
    }
    const CpuContext saved = *ctx;
    for (uint32_t i = 0; i < kTowerRows; ++i) {
        const uint32_t row = g_towerRows[i];
        if (row == 0) {
            continue;
        }
        const int32_t racer = i < count ? racerAt[i] : -1;
        Memory::Write8(row + kCtrlHidden, show && racer >= 0 ? 0 : 1);
        if (racer >= 0 && racer == g_towerShown[i]) {
            // Keep the row in the players 5-8 recolour list (it can be cleared between fills).
            NoteTowerRow(row, static_cast<uint32_t>(racer));
        }
        if (racer < 0 || racer == g_towerShown[i]) {
            continue;
        }
        g_towerShown[i] = racer;
        ctx->gpr[3] = row;
        ctx->gpr[4] = i + 1;
        ctx->gpr[5] = static_cast<uint32_t>(racer);
        MKW_GUEST_FUNC(807F5FEC)(ctx); // CtrlRaceResult::Fill(row, position, racer)
        ctx->gpr[3] = row;
        ctx->gpr[4] = static_cast<uint32_t>(racer);
        MKW_GUEST_FUNC(807F52F4)(ctx); // CtrlRaceResult::FillName(row, racer)
    }
    *ctx = saved;
}

uint32_t EightViewCustomMessage(uint32_t styleMessage, const char* text); // eight_view_menu.cpp

// The lower third: the karts in the TV shot (racer -1 for none), ahead first, under a title, shown
// while show is true. Rows are refilled only when their racer or position changes.
void FillCaption(CpuContext* ctx, int32_t racerA, uint32_t posA, int32_t racerB, uint32_t posB, const char* title,
                 bool show) {
    if (g_towerBase == 0 || g_captionRows[0] == 0) {
        return;
    }
    static std::array<uint32_t, kCaptionRows> s_pos{};
    const CpuContext saved = *ctx;
    const int32_t racers[kCaptionRows] = {racerA, racerB};
    const uint32_t positions[kCaptionRows] = {posA, posB};
    for (uint32_t i = 0; i < kCaptionRows; ++i) {
        const uint32_t row = g_captionRows[i];
        if (row == 0) {
            continue;
        }
        const int32_t racer = racers[i];
        Memory::Write8(row + kCtrlHidden, show && racer >= 0 ? 0 : 1);
        if (racer < 0) {
            continue;
        }
        if (racer == g_captionShown[i] && positions[i] == s_pos[i]) {
            NoteTowerRow(row, static_cast<uint32_t>(racer));
            continue;
        }
        g_captionShown[i] = racer;
        s_pos[i] = positions[i];
        ctx->gpr[3] = row;
        ctx->gpr[4] = positions[i];
        ctx->gpr[5] = static_cast<uint32_t>(racer);
        MKW_GUEST_FUNC(807F5FEC)(ctx); // CtrlRaceResult::Fill(row, position, racer)
        ctx->gpr[3] = row;
        ctx->gpr[4] = static_cast<uint32_t>(racer);
        MKW_GUEST_FUNC(807F52F4)(ctx); // CtrlRaceResult::FillName(row, racer)
    }
    if (g_captionTitle != 0) {
        Memory::Write8(g_captionTitle + kCtrlHidden, show && title != nullptr ? 0 : 1);
        if (title != nullptr && title != kCaptionTitleKeep && title != g_captionTitleText) {
            g_captionTitleText = title;
            ctx->gpr[3] = g_captionTitle;
            ctx->gpr[4] = EightViewCustomMessage(1337, title); // in the style of "LIVE"
            ctx->gpr[5] = 0;
            MKW_GUEST_FUNC(8063DDB4)(ctx); // LayoutUIControl::SetMessage
        }
    }
    *ctx = saved;
}

// The tower as a broadcast shows it: compact (positions 1-3, then the karts in the TV shot) most of
// the time; the full order on the grid, in the first 10 s, for 6 s each time the leader starts a lap, and
// after the finish (full). At most the opacity below: a little see-through, quieter than the caption
// (user playtest Dec 2, 2026: twelve solid rows were distracting). MKW_EIGHT_VIEW_TV_TOWER_FULL=1 keeps
// every row.
void LayoutTower(const int32_t* racerAt, uint32_t count, bool show, bool full, int32_t shotA, int32_t shotB) {
    if (g_towerBase == 0 || g_towerRows[0] == 0) {
        return;
    }
    static const bool s_alwaysFull = [] {
        const char* v = std::getenv("MKW_EIGHT_VIEW_TV_TOWER_FULL");
        return v != nullptr && std::strcmp(v, "0") != 0;
    }();
    static const float s_opacity = [] {
        const char* v = std::getenv("MKW_EIGHT_VIEW_TV_TOWER_OPACITY");
        return v != nullptr && *v != 0 ? static_cast<float>(std::atof(v)) : 0.82f;
    }();
    // Rows always sit in one seamless stack: each shown row snaps to the next slot, a row that leaves
    // goes at once, and only a row that arrives fades in. (Gliding rows and a gap left them misaligned
    // and unevenly spaced mid-change, and a row fading out overlapped the one fading in; user playtest
    // Dec 2, 2026.)
    constexpr float kFadeInStep = 1.0f / 6.0f;
    full = full || s_alwaysFull;
    float slot = 0.0f;
    for (uint32_t i = 0; i < kTowerRows; ++i) {
        const int32_t racer = i < count ? racerAt[i] : -1;
        const bool want = show && racer >= 0 && (full || i < 3 || racer == shotA || racer == shotB);
        float& fade = g_towerFade[i];
        if (!want) {
            fade = 0.0f;
            Memory::Write8(g_towerRows[i] + kCtrlHidden, 1);
            continue;
        }
        g_towerSlot[i] = slot;
        slot += 1.0f;
        fade = std::min(s_opacity, fade + kFadeInStep);
    }
}

// Sets the caption title to a message id directly (the story card's changing lines).
void SetCaptionTitleMessage(CpuContext* ctx, uint32_t message) {
    if (g_captionTitle == 0) {
        return;
    }
    const CpuContext saved = *ctx;
    ctx->gpr[3] = g_captionTitle;
    ctx->gpr[4] = message;
    ctx->gpr[5] = 0;
    MKW_GUEST_FUNC(8063DDB4)(ctx); // LayoutUIControl::SetMessage
    *ctx = saved;
    g_captionTitleText = kCaptionTitleKeep;
}

bool EightViewNativeCaption() { return g_towerBase != 0 && g_captionRows[0] != 0 && g_captionTitle != 0; }
bool EightViewNativeTower() { return g_towerBase != 0 && g_towerRows[0] != 0; }
bool EightViewNativeLive() { return g_towerBase != 0 && g_towerLive != 0; }
namespace {
uint32_t TowerRow(uint32_t i) { return EightViewNativeTower() && i < kTowerRows ? g_towerRows[i] : 0; }
uint32_t TowerReplayScreen() { return g_towerBase != 0 ? g_replayScreen : 0; }
uint32_t TowerCaptionRow(uint32_t i) { return g_towerBase != 0 && i < kCaptionRows ? g_captionRows[i] : 0; }
} // namespace

// Pages::RaceHUD::GetCtrlRaceBaseCount / InitCtrlRaceBase: size and build the HUD for 8 slots.
// RaceHUD::OnInit sizes the page's control group with this count, so the tower's rows get room.
extern "C" void RaceHUD_GetCtrlRaceBaseCount_80857b08(CpuContext* ctx) {
    WithHudLocalsRaised(false, [&] { MKW_GUEST_NEXT(80857B08)(ctx); });
    g_towerBase = 0;
    g_towerRows = {};
    g_towerLive = 0;
    g_liveVtable = 0;
    if (TowerWanted()) {
        g_towerBase = ctx->gpr[3];
        g_liveVtable = LiveVtable();
        ctx->gpr[3] += kTowerRows + kCaptionRows + 1 + (g_liveVtable != 0 ? 2u : 0u); // + the replay screen, LIVE, the title
    }
}
REGISTER_NATIVE_WRAPPER_AS(0x80857B08, RaceHUD_GetCtrlRaceBaseCount_80857b08, "RaceHUD_GetCtrlRaceBaseCount_80857b08");

extern "C" void RaceHUD_InitCtrlRaceBase_80857cc0(CpuContext* ctx) {
    const uint32_t page = ctx->gpr[3];
    WithHudLocalsRaised(true, [&] { MKW_GUEST_NEXT(80857CC0)(ctx); });
    if (g_towerBase != 0) {
        BuildTower(ctx, page);
    }
    g_hudPage = g_hudControls.empty() ? 0 : page;
}
REGISTER_NATIVE_WRAPPER_AS(0x80857CC0, RaceHUD_InitCtrlRaceBase_80857cc0, "RaceHUD_InitCtrlRaceBase_80857cc0");

// Page::AddControl(page, index, control, ...): remember the HUD controls as they are built. Each
// per-player group is added in slot order (rank, lap, item window, countdown x2); a control
// belongs to the slot of the last per-player variant name formatted before it (see snprintf).
extern "C" void Page_AddControl_8060246c(CpuContext* ctx) {
    if (g_hudBuild && ctx->gpr[5] != 0) {
        g_hudControls.push_back({ctx->gpr[5], {}, -1});
    }
    MKW_GUEST_NEXT(8060246C)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x8060246C, Page_AddControl_8060246c, "Page_AddControl_8060246c");

// snprintf(buf, size, fmt, ...) while the HUD is built. "CtrlRace<Name>_%d_%d" (count, slot)
// names a per-player control's layout variant: slots 4-7 have none of their own, so they get a
// human slot's, and the real player count. Also records names and owning slots.
extern "C" void snprintf_80011938(CpuContext* ctx) {
    if (!g_hudBuild) {
        MKW_GUEST_NEXT(80011938)(ctx);
        return;
    }
    const std::string fmt = ReadGuestString(ctx->gpr[5]);
    const bool slotFormat = IsSlotFormat(fmt);
    int32_t slot = -1;
    // Any count formatted into a variant name ("map_%d", "CtrlRace<Name>_%d_%d", ...) is the
    // raised one; variants only exist for the real player count.
    if (fmt.find("%d") != std::string::npos && ctx->gpr[6] == HudSlots()) {
        ctx->gpr[6] = g_hudBuildLocals;
    }
    if (slotFormat) {
        slot = static_cast<int32_t>(ctx->gpr[7]);
        if (ctx->gpr[7] >= g_state.nativeScreens && ctx->gpr[7] < g_state.screens) {
            ctx->gpr[7] = QuadrantOf(ctx->gpr[7]);
        }
    }
    const uint32_t buffer = ctx->gpr[3];
    MKW_GUEST_NEXT(80011938)(ctx);
    // A "CtrlRace..." variant names a per-player control; the countdown files that follow each
    // group ("count_<n>.brctr") belong to the same slot; any other name is a shared control.
    const std::string name = ReadGuestString(buffer);
    if (IsPerPlayerFormat(fmt)) {
        g_hudBuildSlot = slot;
    }
    if (!g_hudControls.empty() && g_hudControls.back().name.empty()) {
        HudControl& c = g_hudControls.back();
        c.name = name;
        if (IsPerPlayerFormat(fmt)) {
            c.owner = slot;
        } else if (name.rfind("count", 0) == 0) {
            c.owner = g_hudBuildSlot;
        } else {
            c.owner = -1;
        }
    }
}
REGISTER_NATIVE_WRAPPER_AS(0x80011938, snprintf_80011938, "snprintf_80011938");
