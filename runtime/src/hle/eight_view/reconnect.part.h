// Part of eight_view_mode.cpp: reconnect screen icon.
// Included once from eight_view_mode.cpp, in order, so it is compiled in that file (one translation
// unit, as before the split on Dec 3, 2026). Not a standalone header: don't include it anywhere else.
// Shared state and helpers are in eight_view_mode.cpp above the includes.

// ---- The reconnect screen's icon for 8 players ---------------------------------------------------
// The reconnect window (PadControl, the page's +68) shows which controller to reconnect as one
// character of indicator_font.brfnt (message 9502, escape 0x14, text pane "text_set_p"): a bar of 4
// lights, lit for the controller's port 1-4, in one of five colour sets (orange, blue, salmon, lime,
// white). Ports 5-8 have none, so pads 5-8 showed "???".
//
// In an 8-player race the icon is a 4x2 grid instead (4x3 in a 9-12 player game or 12-screen race): players 1-4 on the top row, 5-8 on the bottom,
// the player's cell lit, in the player's HUD colour (GetHudSlotIdColor). The 8 grids are made from the
// font's own pixels when the font is loaded (ResFont::SetResource), in place of its white set (codes
// 0xF128-0xF12F, glyphs 35-42), the colour for a player past 4, which local play never shows: the top
// half of a player-1 bar over the bottom half of another (sharing the middle line), lit cells from
// the 4 player-1 bars, unlit ones from the darkest of them, and the frame recoloured with the
// player's HUD colour, keeping the art's shading. The cyan light keeps its colour.
bool EightViewPicksRoundActive(); // eight_view_picks.cpp: players 5-8's own round (bank 1) is up
namespace {
constexpr uint32_t kFontCellW = 89, kFontCellH = 50, kFontCellsPerSheet = 11, kFontSheetW = 1024;
constexpr uint32_t kFontSheetSize = 0x20000;
// The sources of every player's icon: player 1's (orange) Wii Remote bars, light 1-4 (glyphs 3-6: square lights, the
// default; the user preferred them to the round-light mockup, Dec 10, 2026), or with MKW_LIGHT_ICONS=round its GameCube
// bars (glyphs 7-10: round lights).
bool RoundLightIcons() {
    static const bool s_round = [] {
        const char* v = EnvSwitches::Get("MKW_LIGHT_ICONS");
        return v != nullptr && std::strcmp(v, "round") == 0;
    }();
    return s_round;
}
uint32_t IndicatorPlayer1() { return RoundLightIcons() ? 7u : 3u; }
constexpr uint32_t kIndicatorGrid = 35;   // glyphs 35-42 (codes 0xF128-0xF12F): the grids of players 1-8
constexpr uint16_t kIndicatorGridCode = 0xF128;
// Players 9-12's icons: in four bars our controller rules never show (player N is always on port N), never the icons'
// source bars: player 1's set's lights 2-4 of the other controller type (GameCube, codes 0xF10D-0xF10F; with round icons
// Wii Remote, 0xF109-0xF10B) and player 2's set's GameCube light 1 (0xF114). menu_connect.part.h TwelveGridIcon picks
// them the same way (SectionPad slot 0 or 1 for the call).
uint32_t GridGlyph(uint32_t player) {
    if (player < kEightLocals) {
        return kIndicatorGrid + player;
    }
    const uint32_t k = (player - kEightLocals) % 4;
    return k == 3 ? 15u : (RoundLightIcons() ? 4u : 8u) + k;
}

struct Texel {
    float r, g, b, a;
};
std::vector<std::pair<uint32_t, uint32_t>> g_patchedFonts; // indicator font files given their grids, and their sheets

// Players 1-4's reconnect icon is the bar the game picks from their slot's colour and controller (a
// glyph also used in the menus), so while their reconnect screen is up that glyph holds their grid,
// copied from the grids made above, and is put back afterwards (RestoreSwappedGlyph).
uint32_t TexelAddress(uint32_t sheets, uint32_t glyph, uint32_t x, uint32_t y); // below

struct SwappedGlyph {
    uint32_t sheets = 0;
    uint32_t glyph = 0;
    uint32_t page = 0; // the reconnect window showing it (put back once it closes, EightViewReconnectGlyphTick)
    bool pageSeenActive = false;
    std::vector<uint16_t> saved;
};
SwappedGlyph g_swappedGlyph;

void CopyGlyph(uint32_t sheets, uint32_t from, uint32_t to) {
    for (uint32_t y = 0; y < kFontCellH; ++y) {
        for (uint32_t x = 0; x < kFontCellW; ++x) {
            Memory::Write16(TexelAddress(sheets, to, x, y), Memory::Read16(TexelAddress(sheets, from, x, y)));
        }
    }
}

void RestoreSwappedGlyph() {
    SwappedGlyph& g = g_swappedGlyph;
    if (g.sheets != 0 && g.saved.size() == kFontCellW * kFontCellH) {
        for (uint32_t y = 0; y < kFontCellH; ++y) {
            for (uint32_t x = 0; x < kFontCellW; ++x) {
                Memory::Write16(TexelAddress(g.sheets, g.glyph, x, y), g.saved[y * kFontCellW + x]);
            }
        }
    }
    g = {};
}

void ShowGridOnGlyph(uint32_t sheets, uint32_t glyph, uint32_t player) {
    SwappedGlyph& g = g_swappedGlyph;
    if (g.sheets != sheets || g.glyph != glyph) {
        RestoreSwappedGlyph();
        g.sheets = sheets;
        g.glyph = glyph;
        g.saved.resize(kFontCellW * kFontCellH);
        for (uint32_t y = 0; y < kFontCellH; ++y) {
            for (uint32_t x = 0; x < kFontCellW; ++x) {
                g.saved[y * kFontCellW + x] = Memory::Read16(TexelAddress(sheets, glyph, x, y));
            }
        }
    }
    CopyGlyph(sheets, GridGlyph(player), glyph);
}

uint32_t TexelAddress(uint32_t sheets, uint32_t glyph, uint32_t x, uint32_t y) {
    const uint32_t sheet = sheets + (glyph / kFontCellsPerSheet) * kFontSheetSize;
    const uint32_t px = (glyph % kFontCellsPerSheet) * (kFontCellW + 1) + x; // cells are 1 px apart
    // RGB5A3 in 4x4 tiles, 2 bytes a texel.
    return sheet + ((((y / 4) * (kFontSheetW / 4) + px / 4) * 16) + (y % 4) * 4 + px % 4) * 2;
}

Texel ReadTexel(uint32_t sheets, uint32_t glyph, uint32_t x, uint32_t y) {
    const uint16_t v = Memory::Read16(TexelAddress(sheets, glyph, x, y));
    if (v & 0x8000u) {
        return {((v >> 10) & 31) * 255.0f / 31, ((v >> 5) & 31) * 255.0f / 31, (v & 31) * 255.0f / 31, 255.0f};
    }
    return {((v >> 8) & 15) * 17.0f, ((v >> 4) & 15) * 17.0f, (v & 15) * 17.0f, ((v >> 12) & 7) * 255.0f / 7};
}

void WriteTexel(uint32_t sheets, uint32_t glyph, uint32_t x, uint32_t y, const Texel& t) {
    auto c = [](float v, int bits) {
        return static_cast<uint32_t>(std::clamp(v, 0.0f, 255.0f) * static_cast<float>((1 << bits) - 1) / 255.0f + 0.5f);
    };
    const uint16_t v = t.a >= 224.0f
        ? static_cast<uint16_t>(0x8000u | (c(t.r, 5) << 10) | (c(t.g, 5) << 5) | c(t.b, 5))
        : static_cast<uint16_t>((c(t.a, 3) << 12) | (c(t.r, 4) << 8) | (c(t.g, 4) << 4) | c(t.b, 4));
    Memory::Write16(TexelAddress(sheets, glyph, x, y), v);
}

void MakeIndicatorGrids(CpuContext* /*ctx*/, uint32_t sheets) {
    std::vector<Texel> lit[4];
    std::vector<Texel> unlit(kFontCellW * kFontCellH);
    for (uint32_t l = 0; l < 4; ++l) {
        lit[l].resize(kFontCellW * kFontCellH);
        for (uint32_t y = 0; y < kFontCellH; ++y) {
            for (uint32_t x = 0; x < kFontCellW; ++x) {
                lit[l][y * kFontCellW + x] = ReadTexel(sheets, IndicatorPlayer1() + l, x, y);
            }
        }
    }
    auto lum = [](const Texel& t) { return t.r * 3 + t.g * 6 + t.b; };
    for (size_t i = 0; i < unlit.size(); ++i) {
        unlit[i] = lit[0][i];
        for (uint32_t l = 1; l < 4; ++l) {
            if (lum(lit[l][i]) < lum(unlit[i])) {
                unlit[i] = lit[l][i];
            }
        }
    }
    // Each player's icon (M14, user Dec 10, 2026): the Wii Remote light bar with their controller's light pattern lit
    // (aurora lib/input/pad_cache.cpp kPattern, bit 0 = light 1), the frame in their colour (HudColourA; black: light
    // grey, so it shows on the dark page) and the lit lights glowing in it, halfway to white; unlit lights stay the
    // game's dark grey. Players 1-8 in the white set (codes 0xF128-0xF12F), 9-12 in four spare bars (GridGlyph). A
    // pixel belongs to light k where light k's bar differs from the all-unlit one. (Every source bar is read above,
    // before any glyph is written.)
    constexpr std::array<uint8_t, kMaxLocals> kLightPattern = {0x1, 0x3, 0x7, 0xF, 0x9, 0x5, 0xD, 0x6, 0xA, 0xB, 0xE, 0xC};
    for (uint32_t player = 0; player < kMaxLocals; ++player) {
        const int16_t* colour = HudColourA(player);
        float c[3] = {static_cast<float>(colour[0]), static_cast<float>(colour[1]), static_cast<float>(colour[2])};
        if (std::max({c[0], c[1], c[2]}) < 80.0f) {
            c[0] = c[1] = 175.0f; // (player 12's black: light grey)
            c[2] = 190.0f;
        }
        const float glow[3] = {(c[0] + 255.0f) / 2.0f, (c[1] + 255.0f) / 2.0f, (c[2] + 255.0f) / 2.0f};
        for (uint32_t y = 0; y < kFontCellH; ++y) {
            for (uint32_t x = 0; x < kFontCellW; ++x) {
                const size_t i = y * kFontCellW + x;
                Texel t = unlit[i];
                bool litPixel = false;
                for (uint32_t k = 0; k < 4; ++k) {
                    if (((kLightPattern[player] >> k) & 1u) != 0 && std::abs(lum(lit[k][i]) - lum(unlit[i])) > 120.0f) {
                        t = lit[k][i];
                        litPixel = true;
                    }
                }
                float h, sat, v;
                RgbToHsv(t.r, t.g, t.b, h, sat, v);
                const float bright = std::max({t.r, t.g, t.b}) / 255.0f;
                if (litPixel) {
                    const float g = std::min(1.0f, bright * 1.25f);
                    t.r = glow[0] * g;
                    t.g = glow[1] * g;
                    t.b = glow[2] * g;
                } else if (sat >= 0.25f) { // the frame
                    const float g = std::min(1.0f, bright * 1.15f);
                    t.r = c[0] * g;
                    t.g = c[1] * g;
                    t.b = c[2] * g;
                }
                WriteTexel(sheets, GridGlyph(player), x, y, t);
            }
        }
    }
}
} // namespace

// The font is the layout's (fnl1 "indicator_font.brfnt", loaded from Font.szs with the layout), and
// its loading functions are reached through generated indirect dispatch, so it can't be patched as it
// loads. It is patched the first time a reconnect screen of an 8-player race is drawn, through the
// text pane's font (TextBox +0xE4 ResFont*, whose +0x10 is the font file); recognised by its glyph
// block: 89 x 50 cells, 4 sheets of 0x20000 in RGB5A3. A font file is patched once.
namespace {
uint32_t PatchIndicatorFont(CpuContext* ctx, uint32_t file) {
    const uint32_t glyphs = file + 0x30; // TGLP
    const uint32_t magic = Memory::Read32(file); // "RFNT", or "RFNU" once ResFont::SetResource has relocated it
    if ((magic != 0x52464E54u && magic != 0x52464E55u) || Memory::Read32(glyphs) != 0x54474C50u ||
        Memory::Read8(glyphs + 8) != kFontCellW || Memory::Read8(glyphs + 9) != kFontCellH ||
        Memory::Read32(glyphs + 12) != kFontSheetSize || Memory::Read16(glyphs + 16) != 4 ||
        Memory::Read16(glyphs + 18) != 5) {
        return 0;
    }
    uint32_t sheets = Memory::Read32(glyphs + 28);
    if (sheets < 0x80000000u) {
        sheets += file; // still a file offset
    }
    if (!IsGuestPointer(sheets)) {
        return 0;
    }
    MakeIndicatorGrids(ctx, sheets);
    RT_LOGF("eight-view", "indicator font: 8-player reconnect icons made at %08X%c", sheets, 10);
    return sheets;
}
} // namespace

// The reconnect screen of an 8-player race: the page sets its icon through PadControl::SetPadID ->
// UpdateFromParams -> LayoutUIControl::SetMessage(window, 9502), when it opens and when the pad is
// back. The game draws the icon itself from the slot (see EightViewPads::ControllerId), so all this does is
// make the grids in the window's font the first time (LayoutUIControl_SetMessage below). (The window
// keeps its message and formats it at each draw, and string arguments are drawn in the main font, so
// the icon can't be swapped as text.) Pages::RecognizePad holds the SectionPad slot it asks for
// (+1200) and that slot's controller id (+1208), and its window (PadControl, at +68) the id too
// (+376): slots 0-3 are players 1-4, the borrowed slot 4 is the pad 5-8 holding it. For players 1-4
// the bar the game picks gets their grid while the screen is up (ShowGridOnGlyph); it is put back
// when another is needed and at the end of the race, as the menus use the same bars.
namespace {
// In the menus of a 5-8 player game the same: a player 1-4 whose controller goes away, or a pad 5-8
// holding slot 4 (eight_view_picks.cpp, EightViewMenuLockPad), gets their grid, as on the connect
// screen's boxes.
bool ReconnectGridsWanted() {
    return true; // (M14: every player's reconnect window shows their light-pattern icon, 1-4 players too)
}
} // namespace
void EightViewSetTwelveGridIcon(CpuContext* ctx, uint32_t control, uint32_t player); // eight_view_menu.cpp
namespace {
void SetReconnectIcon(CpuContext* ctx, uint32_t page) {
    if (!ReconnectGridsWanted() || !IsGuestPointer(page)) {
        return;
    }
    const uint32_t control = page + 68;
    const uint32_t slot = Memory::Read32(page + 1200);
    const uint32_t id = Memory::Read32(page + 1208);
    if (slot > kBorrowedSlot || id == 0 || Memory::Read32(control + 376) != id) {
        return;
    }
    uint32_t player = slot;
    if (slot < kBorrowedSlot && !g_state.active && EightViewPicksRoundActive()) {
        player = 4u + slot; // players 5-8's own round: slots 0-3 are their pads
    } else if (slot == kBorrowedSlot) {
        const int32_t holder = EightViewBorrowedSlotPad(); // the race's, else the menus'
        if (holder < 0) {
            return;
        }
        player = 4u + static_cast<uint32_t>(holder);
    }
    // The grids are made in the window's font the first time (its text pane "text_set_p").
    std::vector<uint32_t> panes;
    CollectPanes(Memory::Read32(control + kCtrlRootPane), 0, panes);
    for (uint32_t pane : panes) {
        if (ReadGuestString(pane + kPaneName, 16) != "text_set_p") {
            continue;
        }
        const uint32_t font = Memory::Read32(pane + 0xE4); // TextBox: const ut::Font*
        const uint32_t file = IsGuestPointer(font) ? Memory::Read32(font + 0x10) : 0;
        if (!IsGuestPointer(file)) {
            return;
        }
        uint32_t sheets = 0;
        for (const auto& f : g_patchedFonts) {
            if (f.first == file) {
                sheets = f.second;
            }
        }
        if (sheets == 0) {
            sheets = PatchIndicatorFont(ctx, file);
            if (sheets == 0) {
                return; // not the font expected: keep the game's icon
            }
            g_patchedFonts.emplace_back(file, sheets);
        }
        if (slot == kBorrowedSlot && player >= kEightLocals) {
            // A pad 9-12: no id of theirs has a bar; their grid is set as on the connect boxes (menu_connect.part.h).
            EightViewSetTwelveGridIcon(ctx, control, player);
        }
        if (slot < kBorrowedSlot) {
            // The glyph the game picks (message 9502, escape 0x14): colour set 0xF108 + 8 * slot, bar
            // 0-3 for a Wii Remote on channel 0-3 (id & 0xFF0 = 0x110..0x410), 4-7 for a GameCube
            // controller (0x120..0x420); the font's code table maps 0xF108 + n to glyph 3 + n.
            const uint32_t type = id & 0xF0u;
            const uint32_t channel = ((id >> 8) & 0xFu) - 1u;
            if ((type != 0x10u && type != 0x20u) || channel > 3) {
                return;
            }
            const uint32_t bar = (type == 0x20u ? 4u : 0u) + channel;
            ShowGridOnGlyph(sheets, 3u + 8u * slot + bar, player);
            if (g_swappedGlyph.page != page) {
                g_swappedGlyph.page = page;
                g_swappedGlyph.pageSeenActive = false;
            }
        }
        break;
    }
    static bool s_logged = false;
    if (!s_logged) {
        s_logged = true;
        RT_LOGF("eight-view", "reconnect screen: player %u's grid icon%c", player + 1, 10);
    }
}

} // namespace

// For eight_view_menu.cpp (the connect screen's boxes show the same grids): makes the grids in the
// indicator font of a PadControl's "text_set_p" pane, as for the reconnect window. Returns the
// first grid's character code (players 1-8: + 0-7), or 0 when the font isn't the one expected.
uint16_t EightViewIndicatorGrids(CpuContext* ctx, uint32_t control) {
    std::vector<uint32_t> panes;
    CollectPanes(Memory::Read32(control + kCtrlRootPane), 0, panes);
    for (uint32_t pane : panes) {
        if (ReadGuestString(pane + kPaneName, 16) != "text_set_p") {
            continue;
        }
        const uint32_t font = Memory::Read32(pane + 0xE4); // TextBox: const ut::Font*
        const uint32_t file = IsGuestPointer(font) ? Memory::Read32(font + 0x10) : 0;
        if (!IsGuestPointer(file)) {
            return 0;
        }
        for (const auto& f : g_patchedFonts) {
            if (f.first == file) {
                return kIndicatorGridCode;
            }
        }
        const uint32_t sheets = PatchIndicatorFont(ctx, file);
        if (sheets == 0) {
            return 0;
        }
        g_patchedFonts.emplace_back(file, sheets);
        return kIndicatorGridCode;
    }
    return 0;
}

void EightViewMenuAfterPadIcon(CpuContext* ctx, uint32_t control); // eight_view_menu.cpp
void NoteMultiplayerMessage(uint32_t control, uint32_t message); // main menu code below
// LayoutUIControl::SetMessage(control, message, info): the reconnect window's icon is message 9502;
// in an 8-player race the grid replaces it right after (SetReconnectIcon). Needs the build shards
// generated with this hook (LocalBuild.ps1), as the function is also reached by indirect dispatch.
extern "C" void LayoutUIControl_SetMessage_8063ddb4(CpuContext* ctx) {
    const uint32_t control = ctx->gpr[3];
    const uint32_t message = ctx->gpr[4];
    NoteMultiplayerMessage(control, message);
    MKW_GUEST_NEXT(8063DDB4)(ctx);
    if (message == 9502 && IsGuestPointer(control)) {
        SetReconnectIcon(ctx, control - 68); // (8-player races and menus only)
    }
    if (message == 9502) {
        EightViewMenuAfterPadIcon(ctx, control); // eight_view_menu.cpp: the connect screen's grids
    }
}
REGISTER_NATIVE_WRAPPER_AS(0x8063DDB4, LayoutUIControl_SetMessage_8063ddb4, "LayoutUIControl_SetMessage_8063ddb4");

extern "C" void PAD_HLE_StopExtraMotors(); // pad.cpp

// SectionMgr::ExitSection (eight_view_picks.cpp), before the section's heap goes: a player 1-4's bar
// given their grid by a reconnect screen goes back, in a menu or a race. (The race's used to wait for
// ClearExtraPads, run from Deactivate, which may come after the font's heap is freed: 89 x 50 texels
// written into freed memory, docs/8-player/44-technical-audit.md A6.) The patched-font list is
// forgotten too: a font loaded at a reused address must be patched again, not assumed patched.
// Each input update (race_input.part.h): a player's bar given a grid by a reconnect window goes back
// once the window has been up (page state 4) and is idle again (state 0-1, waiting for a pad to go),
// as the glyph is also the menus' and the next reconnect window may be for someone else.
void EightViewReconnectGlyphTick() {
    SwappedGlyph& g = g_swappedGlyph;
    if (g.page == 0) {
        return;
    }
    const uint32_t state = IsGuestPointer(g.page) ? Memory::Read32(g.page + 8) : 0; // Page +8: state
    if (state == 4) {
        g.pageSeenActive = true;
    } else if (g.pageSeenActive && state <= 1) {
        RestoreSwappedGlyph();
    }
}

void EightViewRestoreReconnectGlyph() {
    RestoreSwappedGlyph();
    g_patchedFonts.clear();
}

void ClearExtraPads() {
    // Their holders aren't updated any more, so their rumble can't stop itself (19-rumble.md).
    PAD_HLE_StopExtraMotors();
    ReturnBorrowedSlot();
    RestoreSwappedGlyph();
    g_extraPads = {};
    g_extraPausePending = 0;
    g_extraPausePad = -1;
    g_extraStartHeld = {};
}

// Racers 5-8 (pads mode) are local players from the start of the race build, with their screens 4-7
// and hudPlayerIds[4..7] set right after Racedata::InitRace (docs/8-player/16-build-as-local-plan.md).
// The local count (+38) stays as InitRace computed it (4). Everything the game decides at build from
// "local" and "screen" is then its own decision; what that overran or got wrong for racers 5-8 is listed
// in docs/8-player/20-local-parity.md. (Until Dec 3, 2026 MKW_EXP_LOCAL_AT_BUILD=0 built them as CPUs
// instead; that path is gone.)
namespace {
void MakeSpectatorsLocalAtBuild() {
    if (!g_state.active || !PadsForSpectators()) {
        return;
    }
    const uint32_t scenario = RaceScenario();
    if (scenario == 0) {
        return;
    }
    AssignSpectatorScreens();
    // The racers to make local: the race table's pad players (kEvLocalAtBuild), one per pad slot.
    const RaceTable& table = RaceTableLive();
    for (uint32_t sc = table.nativeScreens; sc < table.screens; ++sc) {
        const EightViewScreenInfo& e = table.screen[sc];
        if (e.racer < 0 || (e.flags & kEvLocalAtBuild) == 0) {
            continue;
        }
        const uint8_t racer = static_cast<uint8_t>(e.racer);
        const mkw::GuestRef<uint32_t> type = mkw::RaceScenario(scenario).Player(racer).PlayerType();
        if (g_madeLocalCount < g_madeLocal.size()) {
            g_madeLocal[g_madeLocalCount++] = {racer, type.Get()};
        }
        type.Set(mkw::ScenarioPlayer::kTypeLocal);
    }
    RT_LOGF("eight-view", "local at build: racers on screens %u-%u are local players from the start (local count %u)%c",
            g_state.nativeScreens, g_state.nativeScreens + g_state.spectatedCount - 1,
            mkw::RaceScenario(scenario).LocalCount().Get(), 10);
}
} // namespace

// The AI's view of racers 5-8, local players from the build. The AI keeps state for at most 4 local
// players (racedata +38, which stays 4): its race sub-object [AI::Manager +132] has a 12-slot CPU
// table at +232 (count +376) and a 4-slot local table at +328 (count +380), 8-byte entries, filled by
// USA 0x807315EC (from AI::Manager::AddKartAIController) according to KartAIController::IsCPU. As
// local players, racers 5-8 went into the local table; the 5th entry landed on the helper pointer at
// +360, and AI::Manager::Init then called slot +24 of a CPUDrivingRace object through it (pc 0,
// lr 0x80731C70, menu route). Init also sizes its CPU work from (racer count - racedata +38).
// So in the AI's tables they stay CPU racers, as they always were (IsRealLocal false, and filed in the
// CPU table by the hook below). That fits both tables and Init's count. Their kart is still driven by their pad (the kart and input are local);
// their AI controller drives it only after the finish (RaceinfoPlayer_EndRace gives it the AI holder).
// Which racers: the race table's local-at-build racers (pads 5-8), while still local. Their
// screen field (+0x5) can't be used: it reads -1 again by the time the AI tables are filled.
namespace {
bool AiSeesAsCpu(uint32_t controller) {
    if (!IsGuestPointer(controller)) {
        return false;
    }
    const mkw::KartParams params = mkw::KartProxy(controller).Pointers().Params();
    const uint32_t scenario = RaceScenario();
    if (!params.Valid() || scenario == 0) {
        return false;
    }
    const uint8_t racer = params.PlayerIndex().Get();
    if (racer >= kPlayerCount || !mkw::RaceScenario(scenario).Player(racer).IsLocal()) {
        return false;
    }
    return RaceTableLive().RacerHas(racer, kEvLocalAtBuild);
}
} // namespace

// KartAIController::IsRealLocal (PAL 0x80726290, USA 0x80721E60). Callers: AI::Manager::
// AddKartAIController, AiHolder_getBestPreviousScore and three AI routines (USA 0x8073DE08,
// 0x8073DEEC, 0x8073ED1C). Reached through indirect dispatch: needs LocalBuild.ps1.
extern "C" void KartAIController_IsRealLocal_80726290(CpuContext* ctx) {
    const uint32_t controller = ctx->gpr[3];
    MKW_GUEST_NEXT(80726290)(ctx);
    if (ctx->gpr[3] != 0 && AiSeesAsCpu(controller)) {
        ctx->gpr[3] = 0;
    }
}
REGISTER_NATIVE_WRAPPER_AS(0x80726290, KartAIController_IsRealLocal_80726290, "KartAIController_IsRealLocal_80726290");

// The AI race sub-object's table fill (PAL 0x807414B8, USA 0x807315EC; called by AI::Manager::
// AddKartAIController for every kart). It files the controller by KartAIController::IsCPU, which reads
// the race scenario type. For racers 5-8 it runs with their type set to CPU and put straight back, so
// they go into the CPU table. Only this call sees the swap: IsCPU itself isn't changed, because
// IsCPU = true elsewhere (AI::Player pre-race, boot_race.cpp's CPU-driving test modes, which hook
// IsCPU) means "the AI drives this kart", and racers 5-8 are pad-driven. Needs LocalBuild.ps1.
extern "C" void AI_RaceTables_Add_807414B8(CpuContext* ctx) {
    const uint32_t controller = ctx->gpr[4];
    if (!AiSeesAsCpu(controller)) {
        MKW_GUEST_NEXT(807414B8)(ctx);
        return;
    }
    // IsCPU (USA 0x80721E1C) reads the race scenario's type live (racedata +0x38 + racer * 0xF0),
    // not the kart status, so the swap is what it sees.
    const uint32_t tables = ctx->gpr[3];
    // AiSeesAsCpu checked the chain and that the type is local, so the restore puts local back.
    const uint8_t racer = mkw::KartProxy(controller).Pointers().Params().PlayerIndex().Get();
    const uint32_t cpuBefore = Memory::Read32(tables + 376);
    {
        const mkw::ScopedGuestWrite<uint32_t> cpu(Scenario().Player(racer).PlayerType(),
                                                  mkw::ScenarioPlayer::kTypeCpu);
        MKW_GUEST_NEXT(807414B8)(ctx);
    }
    RT_LOGF("eight-view", "AI tables: racer %u filed in the %s table (cpu %u, local %u)%c", racer + 1u,
            Memory::Read32(tables + 376) > cpuBefore ? "CPU" : "LOCAL", Memory::Read32(tables + 376),
            Memory::Read32(tables + 380), 10);
}
REGISTER_NATIVE_WRAPPER_AS(0x807414B8, AI_RaceTables_Add_807414B8, "AI_RaceTables_Add_807414B8");

// AI::Manager::Init (PAL 0x80739328): one line per race start with the AI race
// sub-object's table counts and the helper at +360 (USA vtable 0x808C5E10 when intact), to check the
// IsCPU fix above on the menu route. Logs only; needs LocalBuild.ps1. The intact/OVERWRITTEN verdict is
// given on the USA game only: the vtable's address in the other regions isn't in the region tables, so
// there the line just shows the value (it said OVERWRITTEN on every PAL run; audit D8).
extern "C" void AI_Manager_Init_80739328(CpuContext* ctx) {
    const uint32_t manager = ctx->gpr[3];
    if (g_state.active && IsGuestPointer(manager)) {
        const uint32_t race = Memory::Read32(manager + 132);
        if (IsGuestPointer(race)) {
            const uint32_t helper = Memory::Read32(race + 360);
            const uint32_t vtable = IsGuestPointer(helper) ? Memory::Read32(helper) : 0;
            constexpr uint32_t kHelperVtableUsa = 0x808C5E10u;
            const bool usa = GuestRegion::Current() == GuestRegion::Id::NtscU;
            RT_LOGF("eight-view", "AI init: cpu table %u, local table %u, helper +360 vtable %08X (%s)%c",
                    Memory::Read32(race + 376), Memory::Read32(race + 380), vtable,
                    !usa ? "not checked outside the USA game" : vtable == kHelperVtableUsa ? "intact" : "OVERWRITTEN",
                    10);
        }
    }
    MKW_GUEST_NEXT(80739328)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x80739328, AI_Manager_Init_80739328, "AI_Manager_Init_80739328");


// Racers 5-8 were made local players for the race (MakeSpectatorsLocalAtBuild); the race scenario
// keeps that until the next Racedata::InitRace copies the menu scenario over it, so anything that
// reads it after the race (results, standings) would see local players without a screen. Put the
// CPU type back.
void RestoreRacerTypes() {
    const uint32_t scenario = RaceScenario();
    for (uint32_t i = 0; scenario != 0 && i < g_madeLocalCount; ++i) {
        mkw::RaceScenario(scenario).Player(g_madeLocal[i].first).PlayerType().Set(g_madeLocal[i].second);
    }
    g_madeLocalCount = 0;
}

// Pause from pads 5-8. Pages::RaceHUD pauses through an input action on pads 1-4 only
// (InitActions), calling RaceHUD::OnPause(page, player) (USA 0x80834F2C), which checks the race can
// be paused and opens the pause page; `player` is stored in the pause page (+68) as the one who
// paused. A Start press on pad 5-8 calls it here, in the HUD's own update
// (RaceHUD::BeforeControlUpdate, USA 0x8083525C), as menu player 5: the pad holds SectionPad slot 4
// while the menu is up (EightViewAfterSectionPadUpdate) and the menu takes 5 players
// (RaceMenu_OnActivate). While a pad is waiting to be reconnected (it holds slot 4), it pauses as
// player 1 instead, and the menu is worked from pads 1-4.
extern "C" void RaceHUD_BeforeControlUpdate_80856cec(CpuContext* ctx) {
    const uint32_t page = ctx->gpr[3];
    MKW_GUEST_NEXT(80856CEC)(ctx);
    if (g_extraPausePending <= 0) {
        return;
    }
    g_extraPausePending = 0;
    if (!g_state.active || g_hudPage == 0 || page != g_hudPage) {
        return;
    }
    const bool slotFree = !RaceSlotPadDisconnected() &&
                          EightViewPads::SlotOwner() != EightViewPads::SlotUser::Menu;
    const bool asPlayer5 = slotFree && g_extraPausePad >= 0;
    if (asPlayer5) { // before OnPause: the pause page may activate (RaceMenu_OnActivate) within it
        g_pauseSlotPad = g_extraPausePad;
        g_pauseMenuSeen = false;
        g_pauseWait = 0;
    }
    const CpuContext saved = *ctx;
    ctx->gpr[3] = page;
    ctx->gpr[4] = asPlayer5 ? kBorrowedSlot : 0u;
    MKW_GUEST_FUNC(808569BC)(ctx); // RaceHUD::OnPause
    *ctx = saved;
    RT_LOGF("eight-view", "pads: Start on pad %d paused the race (menu player %u)%c", g_extraPausePad + 5,
            asPlayer5 ? 5u : 1u, 10);
    g_extraPausePad = -1;
}
REGISTER_NATIVE_WRAPPER_AS(0x80856CEC, RaceHUD_BeforeControlUpdate_80856cec, "RaceHUD_BeforeControlUpdate_80856cec");

// Pages::RaceMenu::OnActivate(page): sets the menu's players from the race's local player count
// (Racedata +38): mask (1 << count) - 1 into its ControlsManipulatorManager (+284), and the cursor of
// the player who paused (+68). A pause from pads 5-8 is player 5 (index 4), so the count reads 5 for
// the call; the menu then takes players 1-5. Needs the build shards generated with this hook
// (LocalBuild.ps1): the function is reached through indirect dispatch.
extern "C" void RaceMenu_OnActivate_80859a2c(CpuContext* ctx) {
    const uint32_t page = ctx->gpr[3];
    // Racedata +38 is the race scenario's local count (Racedata +0x20, +0x6).
    const mkw::RaceScenario scenario = Scenario();
    const bool player5 = g_state.active && g_pauseSlotPad >= 0 && IsGuestPointer(page) &&
        Memory::Read32(page + 68) == kBorrowedSlot && scenario.Valid();
    const uint8_t count = player5 ? scenario.LocalCount().Get() : 0;
    if (player5 && count < 5) {
        const mkw::ScopedGuestWrite<uint8_t> five(scenario.LocalCount(), 5);
        MKW_GUEST_NEXT(80859A2C)(ctx);
    } else {
        MKW_GUEST_NEXT(80859A2C)(ctx);
    }
    if (player5) {
        const uint32_t manager = page + 284; // ControlsManipulatorManager: +4 / +8 the players
        RT_LOGF("eight-view", "pads: pause menu for menu player 5 (players %02X)%c", Memory::Read32(manager + 4), 10);
    }
}
REGISTER_NATIVE_WRAPPER_AS(0x80859A2C, RaceMenu_OnActivate_80859a2c, "RaceMenu_OnActivate_80859a2c");
