// Part of eight_view_menu.cpp: team select.
// Included once from eight_view_menu.cpp, in order, so it is compiled in that file (one translation
// unit, as before the split on Dec 3, 2026). Not a standalone header: don't include it anywhere else.
// Shared state and helpers are in eight_view_menu.cpp above the includes.

// ---- Part 4b: the team select (MultiTeamSelect, page 131), players 5-8 on the same page --------------
// (docs/8-player/24-battle-mode.md.) Team races (battle, team VS) go from the character select to this
// page (CharacterSelect::OnButtonDriverClick USA 0x80823548) when the players choose teams. Each of
// players 1-4 has a box like the drift select's ("control"/"MultiNULL4S", variant "<n>P", 372 bytes, an
// array at page +1732) with two buttons ("button"/"TeamSelect_4": "ButtonBlue" writes team 0, "ButtonRed"
// team 1; CreateExternalControl USA 0x808569A8 labels them with message 3507 / 3506 and the "flag_set_p"
// picture "flag_blue" / "flag_red"; despite those names, on screen button 0 reads "Red Team" and team 0 is
// red, button 1 "Blue Team" and team 1 blue: seen on the page and on the team confirmation, Dec 3) and a
// DriverModelControl ("PadEasyModel", 392 bytes, an array at
// page +1736). The page's code is for 4 (SectionParams +372 + 4p is the next field for p >= 4), so
// players 5-8 get the same controls built natively with no player of the page's cursor manager, driven
// from pads 5-8 like the drift boxes (menu_extra_players.part.h): any direction switches blue/red, A
// picks, B un-picks. Once players
// 1-4 have all picked, OnButtonClick (USA 0x80856EFC) gives the CPUs teams (AssignCPUTeams, USA
// 0x80857600: racers from the menu count on, balanced against the players' teams) and moves on with
// LoadNextPageWithDelayById (to VSTeamsView, 116); that waits for players 5-8. Their teams go into menu
// racers 4-7 (+0xCC), and AssignCPUTeams runs again with the menu count at 4 + N, so it counts racers
// 4-7 as players and balances only racers 8-11. MKW_EIGHT_VIEW_SHARED_TEAMS=0 leaves the page as the
// game's (players 5-8 then get CPU teams).
void EightViewCpuPicksAfterExtraPicks(uint32_t racedata); // eight_view_cpu_picks.cpp: no CPU with their characters
#include "menu_layout_data.h"
// MKW_MENU_LAYOUT_DATA (doc 92 section 7): players 5-12's team buttons from our own control file when the menu
// archive has it (tools/ui-assets/build_ui_assets.py), with the places that file gives; else the game's TeamSelect_4.
bool TeamButtonsFromLayoutData() {
    return MenuLayoutDataHas("/Scene/UI/MenuMulti.szs", "button/ctrl/TeamSelect_12.brctr");
}
namespace {
constexpr uint32_t kTypeCpuRacer = 1; // ScenarioPlayer::PlayerType: CPU (players 5-8 are CPU entries in the menus)
constexpr uint32_t kTypeNoRacer = 5;  // ... none (CPU: None leaves the racers past the game's players empty)
constexpr uint32_t kTeamPageBoxes = 1732, kTeamPageModels = 1736;
constexpr uint32_t kTeamBlueMessage = 3507, kTeamRedMessage = 3506;

struct TeamPlayer {
    std::array<bool, 2> full{}; // the team already has 6 players (greyed, not pickable): see kTeamMax
    uint32_t box = 0, model = 0;
    std::array<uint32_t, 2> button{}; // 0 team 0 (red), 1 team 1 (blue); see the note at the top
    uint32_t hover = 0; // the team (0, 1) under the cursor
    int32_t shown = -1;
    ExtraSlot slot;     // input and whether picked
    int32_t modelCharacter = -1;
};
struct TeamScreen {
    uint32_t page = 0;
    bool building = false, grown = false;
    uint32_t groupCount = 0;
    uint32_t strings = 0;
    std::array<TeamPlayer, kExtraLocals> player{};
    std::array<Place, kNativeLocals> baseBox{}, baseModel{};
    std::array<uint32_t, kMaxLocals> modelPane{}; // each driver's model_null pane (LayOutTeamPage)
    HeldNext next; // the page's way on, held while players 5-8 pick
};
TeamScreen g_team;

bool SharedTeams() {
    static const bool s_on = EnvSwitches::Get("MKW_EIGHT_VIEW_SHARED_TEAMS") == nullptr ||
                             std::strcmp(EnvSwitches::Get("MKW_EIGHT_VIEW_SHARED_TEAMS"), "0") != 0;
    return s_on;
}

enum TeamString : uint32_t {
    kTsControl = 0, kTsMultiNull = 16, kTsVariant = 32, kTsButton = 40, kTsLayout = 48, kTsBlue = 64, kTsRed = 80,
    kTsText = 96, kTsFlagPane = 104, kTsFlagBlue = 120, kTsFlagRed = 136, kTsModel = 152, kTeamStringsSize = 168
};
uint32_t TeamStrings(CpuContext* ctx) {
    if (g_team.strings != 0) {
        return g_team.strings;
    }
    const CpuContext saved = *ctx;
    ctx->gpr[3] = kTeamStringsSize;
    MKW_GUEST_FUNC(80229DCC)(ctx); // operator new (while the page is built)
    const uint32_t s = ctx->gpr[3];
    *ctx = saved;
    if (!IsGuestPointer(s)) {
        return 0;
    }
    PutString(s + kTsControl, "control");
    PutString(s + kTsMultiNull, "MultiNULL4S");
    PutString(s + kTsButton, "button");
    PutString(s + kTsLayout, TeamButtonsFromLayoutData() ? "TeamSelect_12" : "TeamSelect_4");
    PutString(s + kTsBlue, "ButtonBlue");
    PutString(s + kTsRed, "ButtonRed");
    PutString(s + kTsText, "text");
    PutString(s + kTsFlagPane, "flag_set_p");
    PutString(s + kTsFlagBlue, "flag_blue");
    PutString(s + kTsFlagRed, "flag_red");
    PutString(s + kTsModel, "PadEasyModel");
    g_team.strings = s;
    return s;
}

void BuildTeamControls(CpuContext* ctx, uint32_t page) {
    const uint32_t extras = ExtraPlayers();
    const uint32_t s = TeamStrings(ctx);
    if (extras == 0 || !g_team.grown || s == 0) {
        RT_LOGF("eight-view", "menu: players 5-8's team boxes not built%c", 10);
        return;
    }
    const CpuContext saved = *ctx;
    const uint32_t loader = (ctx->gpr[1] - 0x300u) & ~0xFu;
    ctx->gpr[1] = loader - 0x100u;
    for (uint32_t i = 0; i < extras; ++i) {
        TeamPlayer& tp = g_team.player[i];
        tp.box = NewObject(ctx, kKartBoxSize, MKW_GADDR(8062B828)); // MultiKartBox::__ct (the page's box class)
        if (tp.box == 0) {
            break;
        }
        ctx->gpr[3] = page;
        ctx->gpr[4] = g_team.groupCount + i;
        ctx->gpr[5] = tp.box;
        ctx->gpr[6] = 0;
        MKW_GUEST_FUNC(8060246C)(ctx); // Page::AddControl
        char variant[8];
        std::snprintf(variant, sizeof(variant), "%uP", i + 1);
        PutString(s + kTsVariant, variant);
        Memory::Write32(loader, tp.box);
        ctx->gpr[3] = loader;
        ctx->gpr[4] = s + kTsControl;
        ctx->gpr[5] = s + kTsMultiNull;
        ctx->gpr[6] = s + kTsVariant;
        ctx->gpr[7] = 0;
        MKW_GUEST_FUNC(805C2C60)(ctx); // ControlLoader::Load
        ctx->gpr[3] = loader;
        ctx->gpr[4] = 0xFFFFFFFFu;
        MKW_GUEST_FUNC(805C2C20)(ctx); // ControlLoader::__dt
        ctx->gpr[3] = tp.box;
        ctx->gpr[4] = 2;
        MKW_GUEST_FUNC(8063D268)(ctx); // UIControl::InitControlGroup
        for (uint32_t sub = 0; sub < 2; ++sub) {
            const uint32_t button = NewObject(ctx, kPushButtonSize, MKW_GADDR(805BD3A8)); // PushButton::__ct
            if (button == 0) {
                break;
            }
            ctx->gpr[3] = tp.box;
            ctx->gpr[4] = sub;
            ctx->gpr[5] = button;
            MKW_GUEST_FUNC(8063D278)(ctx); // UIControl::AddControl
            ctx->gpr[3] = button;
            ctx->gpr[4] = s + kTsButton;
            ctx->gpr[5] = s + kTsLayout;
            ctx->gpr[6] = s + (sub == 0 ? kTsBlue : kTsRed);
            ctx->gpr[7] = 0; // no player of the page's cursor manager
            ctx->gpr[8] = 0;
            ctx->gpr[9] = 0;
            MKW_GUEST_FUNC(805BD518)(ctx); // PushButton::Load
            Memory::Write32(button + 576, kNativeLocals * 2 + i * 2 + sub); // (its index, past players 1-4's)
            ctx->gpr[3] = button;
            ctx->gpr[4] = s + kTsText;
            ctx->gpr[5] = sub == 0 ? kTeamBlueMessage : kTeamRedMessage;
            ctx->gpr[6] = 0;
            MKW_GUEST_FUNC(8063DCBC)(ctx); // LayoutUIControl::SetTextBoxMessage, as CreateExternalControl
            ctx->gpr[3] = button;
            ctx->gpr[4] = s + kTsFlagPane;
            ctx->gpr[5] = s + (sub == 0 ? kTsFlagBlue : kTsFlagRed);
            MKW_GUEST_FUNC(8063E0F0)(ctx); // LayoutUIControl::SetPicturePane
            tp.button[sub] = button;
        }
        {
            ctx->gpr[3] = kDriverModelSize;
            MKW_GUEST_FUNC(80229DCC)(ctx); // operator new
            const uint32_t control = ctx->gpr[3];
            if (IsGuestPointer(control)) {
                ctx->gpr[3] = control;
                MKW_GUEST_FUNC(805F3248)(ctx); // DriverModelControl::__ct
                ctx->gpr[3] = page;
                ctx->gpr[4] = g_team.groupCount + extras + i;
                ctx->gpr[5] = control;
                ctx->gpr[6] = 0;
                MKW_GUEST_FUNC(8060246C)(ctx); // Page::AddControl
                ctx->gpr[3] = control;
                ctx->gpr[4] = s + kTsModel;
                ctx->gpr[5] = i % kNativeLocals; // placed as player 1+i%4's (its layout variant), moved by the layout below
                MKW_GUEST_FUNC(805F32DC)(ctx); // DriverModelControl::Load
                // slot i % 4 of its bank (players 5-8: bank 1, 9-12: bank 2)
                Memory::Write8(control + kDriverModelSlot, static_cast<uint8_t>(i % kNativeLocals));
                tp.model = control;
            }
        }
    }
    *ctx = saved;
    const uint32_t boxes = Memory::Read32(page + kTeamPageBoxes);
    const uint32_t models = Memory::Read32(page + kTeamPageModels);
    for (uint32_t p = 0; p < kNativeLocals; ++p) {
        g_team.baseBox[p] = IsGuestPointer(boxes) ? ReadPlace(boxes + p * kKartBoxSize) : Place{};
        g_team.baseModel[p] = IsGuestPointer(models) ? ReadPlace(models + p * kDriverModelSize) : Place{};
    }
    RT_LOGF("eight-view", "menu: team boxes for players 5-%u%c", kNativeLocals + extras, 10);
}

bool AllTeamsPicked() {
    for (uint32_t i = 0; i < ExtraPlayers(); ++i) {
        if (!g_team.player[i].slot.picked) {
            return false;
        }
    }
    return true;
}

// Players 1-8 on the team page. Each driver stays where the character select (the page before) showed
// it: its column and row from EightViewColumnRow with the character select's own columns, placed as
// ApplyEightLayout does (control at wanted middle - scale * model_null's place, the pane read each frame:
// the game moves it). The player's Blue/Red box sits beside it, towards the screen's middle. Before (Dec
// 3 playtest: "characters teleport from one battle menu screen to another") players 1-4's drivers stood
// behind their buttons and 5-8's at the screen's edges, both away from where the character select had them.
// Without the character select's columns (a test jump straight here): the drift page's two columns.
constexpr float kTeamBoxFromModel = 75.0f;  // box place from the driver's middle, inwards (as playtested)
void LayOutTeamPage(CpuContext* ctx, uint32_t page) {
    const EightViewLayoutTuning& t = EightViewLayoutTuningNow();
    const uint32_t players = kNativeLocals + ExtraPlayers();
    const uint32_t rows = (players + 1) / 2;
    const float pitch = (t.bandTop - t.bandBottom) / static_cast<float>(rows);
    constexpr float kFourPlayerPitch = 155.0f;
    const float k = std::min(t.kartScale, pitch / kFourPlayerPitch);
    const uint32_t boxes = Memory::Read32(page + kTeamPageBoxes);
    const uint32_t models = Memory::Read32(page + kTeamPageModels);
    const bool columns = g_layout.ready; // the character select's columns (Part 2)
    for (uint32_t p = 0; p < players && p < kMaxLocals; ++p) {
        const Place& base = g_team.baseBox[p % kNativeLocals];
        if (!base.set) {
            continue;
        }
        const float inwards = p % 2 == 0 ? 1.0f : -1.0f;
        EightViewRow row;
        const bool inRow = columns && EightViewColumnRow(players, p, g_layout.baseTag[0].x, g_layout.baseTag[1].x, row);
        const float nx = inRow ? row.x + inwards * kTeamBoxFromModel : -inwards * t.kartColumnStep;
        const float ny = inRow ? row.modelY : t.bandTop - pitch * (static_cast<float>(p / 2) + 0.5f) + t.kartRowLift - 20.0f;
        const uint32_t box = p < kNativeLocals ? (IsGuestPointer(boxes) ? boxes + p * kKartBoxSize : 0) : g_team.player[p - kNativeLocals].box;
        // The cards (EightViewCardForPage, doc 85): the driver in the character select's picture box at its scale
        // (PlaceCardCharacter), so it doesn't move coming here; the two team buttons beside it at the drift
        // buttons' size.
        EightViewCard card;
        const bool onCard = EightViewCardsOn() && EightViewCardForPage(players, p, MenuLayerHalfWidth(), EightViewCardPage::Teams, card);
        if (IsGuestPointer(box)) {
            if (onCard) {
                SetPos(box, card.textX, card.cy, card.textScale * base.sx, card.textScale * base.sy);
            } else {
                SetPos(box, nx, ny, k * base.sx, k * base.sy);
            }
            if (p >= kNativeLocals && IsGuestPointer(boxes) && !TeamButtonsFromLayoutData()) {
                // Players 5-8's Blue/Red buttons where the game's own box has them (Blue on the right):
                // built alike, they came out the other way round (user, Dec 3: "blue and red are swapped").
                // Each child's own place (+4, +8) from player (p & 3)'s box, child for child (group +104).
                const uint32_t game = Memory::Read32(boxes + (p % kNativeLocals) * kKartBoxSize + 104);
                const uint32_t ours = Memory::Read32(box + 104);
                for (uint32_t sub = 0; sub < 2 && IsGuestPointer(game) && IsGuestPointer(ours); ++sub) {
                    const uint32_t from = Memory::Read32(game + sub * 4), to = Memory::Read32(ours + sub * 4);
                    if (IsGuestPointer(from) && IsGuestPointer(to)) {
                        Memory::WriteFloat32(to + 4, Memory::ReadFloat32(from + 4));
                        Memory::WriteFloat32(to + 8, Memory::ReadFloat32(from + 8));
                    }
                }
            }
            PlaceChildren(box);
        }
        const uint32_t model = p < kNativeLocals ? (IsGuestPointer(models) ? models + p * kDriverModelSize : 0) : g_team.player[p - kNativeLocals].model;
        if (!IsGuestPointer(model)) {
            continue;
        }
        if (onCard) {
            PlaceCardCharacter(ctx, model, g_team.modelPane[p], card, p);
            continue;
        }
        if (inRow) {
            if (g_team.modelPane[p] == 0) {
                g_team.modelPane[p] = ModelNullPane(ctx, model);
            }
            const uint32_t pane = g_team.modelPane[p];
            if (pane != 0) {
                const float mk = row.modelScale;
                SetPos(model, row.x - mk * Memory::ReadFloat32(pane + 44), row.modelY - mk * Memory::ReadFloat32(pane + 48), mk, mk);
                // The place it's drawn at (+76.., UIControl::CalculatePosition, USA 0x8060C130: screen place
                // + its slide-in offset) is only worked out when a control slides in. Players 1-4's drivers
                // don't slide in on the first visit to this page, so they kept 0,0 at scale 1 and showed at
                // the game's own size and 4-player spot (user, Dec 3: "very messed up first time through",
                // fine after B and back, when the page slides them in). Worked out here every update.
                const CpuContext saved = *ctx;
                ctx->gpr[3] = model;
                MKW_GUEST_FUNC(8063D550)(ctx); // UIControl::CalculatePosition
                *ctx = saved;
            }
            continue;
        }
        const Place& m = g_team.baseModel[p % kNativeLocals];
        if (m.set) {
            SetPos(model, nx + k * (m.x - base.x), ny + k * (m.y - base.y), k * m.sx, k * m.sy);
        }
    }
}

// At most 6 racers a team. The team totals after a team race (CtrlRaceResultTeam::InitSelf, USA
// 0x807EC3BC) has 6 rows a team at control +0x174: a 7th racer's entry overwrote the first row control's
// vtable and the page jumped to 0 (docs/8-player/06, "Race-end crash in the boot route"). The game never
// had more than 4 players, and AssignCPUTeams balances only the CPUs; with players 5-8 picking freely, 7
// or 8 players could choose one team (user, Dec 5, 2026). So a player 5-8 can't pick a team that already
// has 6 players (SE_UI_TAB_OK_NONE, the dull "nothing to confirm" sound), and ApplyExtraTeams moves
// players 5-8 off a team that still ends up with more than 6 (players 1-4 pick on the game's page, maybe
// after them).
constexpr uint32_t kTeamMax = 6;
constexpr uint32_t kSoundCant = 14; // SE_UI_TAB_OK_NONE

// Players on `team` now: players 1-4 who have picked (their menu racer's team, written at the pick),
// and players 5-8 who have picked, but player 5+except.
uint32_t PlayersOnTeam(CpuContext* ctx, uint32_t team, int32_t except) {
    const mkw::RaceScenario menu = mkw::Racedata::Get().Menu();
    const uint32_t mask = GamePickedMask(ctx, g_team.page);
    uint32_t count = 0;
    for (uint32_t p = 0; p < kNativeLocals && mask != 0xFFFFFFFFu; ++p) {
        count += (mask & (1u << p)) != 0 && menu.Valid() && menu.Player(p).Team().Get() == team ? 1u : 0u;
    }
    for (uint32_t i = 0; i < ExtraPlayers() && i < kExtraLocals; ++i) {
        count += static_cast<int32_t>(i) != except && g_team.player[i].slot.picked && g_team.player[i].hover == team ? 1u : 0u;
    }
    return count;
}

// Players 5-8's picked teams into menu racers 4-7, then the game's CPU balance over racers 8-11 (the
// menu count raised to 4 + N for the call: AssignCPUTeams reads the 12 menu racers, no 4-entry array).
void ApplyExtraTeams(CpuContext* ctx, uint32_t page) {
    const mkw::RaceScenario menu = mkw::Racedata::Get().Menu();
    const mkw::SectionParams params = mkw::SectionParams::Get();
    if (!menu.Valid() || !params.Valid()) {
        return;
    }
    // Their characters into menu racers 4-7 now, not only after the drift select (WritePicksToMenuScenario):
    // the team confirmation next lists and lights racers by these entries, so it showed CPUs' characters
    // for players 5-8 (user, Dec 3). Then no CPU keeps one of their characters (as after the picks).
    std::array<uint32_t, kExtraLocals> characters{};
    if (EightViewPicksAllDone(ExtraPick::kCharacter, &characters)) {
        for (uint32_t i = 0; i < ExtraPlayers() && i < kExtraLocals; ++i) {
            const mkw::ScenarioPlayer racer = menu.Player(kNativeLocals + i);
            // With CPU: None the racers past the game's 4 players are empty (type 5) until the race is set up, and
            // the team confirmation lists only racers that are there: it showed players 1-4 alone (M18, Dec 11,
            // 2026). So an empty one becomes this player's entry now (a CPU entry, as with CPUs on: the picks and
            // the race setup already treat those as players 5-12's).
            if (racer.PlayerType().Get() == kTypeNoRacer) {
                racer.PlayerType().Set(kTypeCpuRacer);
            }
            if (racer.PlayerType().Get() == kTypeCpuRacer) {
                racer.CharacterId().Set(characters[i]);
            }
        }
        EightViewCpuPicksAfterExtraPicks(mkw::Racedata::Get().Address());
    }
    // No team over 6 players: players 5-8 move off a full one, the last of them first.
    for (uint32_t team = 0; team < 2; ++team) {
        uint32_t players = 0;
        for (uint32_t p = 0; p < kNativeLocals + ExtraPlayers() && p < kMaxLocals; ++p) {
            const uint32_t t = p < kNativeLocals ? menu.Player(p).Team().Get() : g_team.player[p - kNativeLocals].hover;
            players += t == team ? 1u : 0u;
        }
        for (int32_t i = static_cast<int32_t>(ExtraPlayers()) - 1; i >= 0 && players > kTeamMax; --i) {
            TeamPlayer& tp = g_team.player[static_cast<uint32_t>(i)];
            if (tp.hover == team) {
                tp.hover = team ^ 1u;
                EightViewPickSet(ExtraPick::kTeam, static_cast<uint32_t>(i), tp.hover);
                --players;
                RT_LOGF("eight-view", "menu: team %s would have more than %u players; player %d moves to the other%c",
                        team == 0 ? "red" : "blue", kTeamMax, 5 + i, 10);
            }
        }
    }
    char text[32] = {};
    for (uint32_t i = 0; i < ExtraPlayers() && i < kExtraLocals; ++i) {
        menu.Player(kNativeLocals + i).Team().Set(g_team.player[i].hover);
        text[i * 2] = g_team.player[i].hover == 0 ? 'R' : 'B';
        text[i * 2 + 1] = ' ';
    }
    {
        const mkw::ScopedGuestWrite<uint32_t> count(params.MenuPlayerCount(), kNativeLocals + ExtraPlayers());
        const CpuContext saved = *ctx;
        ctx->gpr[3] = page;
        MKW_GUEST_FUNC(8084CE1C)(ctx); // MultiTeamSelect::AssignCPUTeams
        *ctx = saved;
    }
    char all[40] = {};
    for (uint32_t r = 0; r < mkw::kRacerCount; ++r) {
        const uint32_t team = menu.Player(r).Team().Get();
        all[r * 3] = team == 0 ? 'R' : team == 1 ? 'B' : '?';
        all[r * 3 + 1] = all[r * 3 + 2] = ' ';
    }
    RT_LOGF("eight-view", "menu: players 5-%u's teams %s-> racers 1-12: %s%c", kNativeLocals + ExtraPlayers(), text, all, 10);
}

void ShowTeamHover(CpuContext* ctx, uint32_t i) {
    TeamPlayer& tp = g_team.player[i];
    for (uint32_t sub = 0; sub < 2; ++sub) {
        const uint32_t button = tp.button[sub];
        if (!IsGuestPointer(button)) {
            continue;
        }
        const bool on = sub == tp.hover;
        if (on && tp.shown != static_cast<int32_t>(sub)) {
            PlaySelectAnim(ctx, button, 1); // FreeToSelect
        } else if (!on && tp.shown == static_cast<int32_t>(sub)) {
            PlaySelectAnim(ctx, button, 3); // SelectToFree
        }
        if (on) {
            int16_t a[4], b[4];
            EightViewSlotColours(kNativeLocals + i, a, b);
            const int16_t single[4] = {a[0], a[1], a[2], static_cast<int16_t>(Memory::Read16(MKW_GADDR(80895CC0) + 24 + 16 + 6))};
            SetPaneColours(ctx, Memory::Read32(button + kButtonFramePane), a, b);
            SetPaneColours(ctx, Memory::Read32(button + 588), single, single);
        }
        // The other button greyed while picked, as the page does for players 1-4 (+128, which hides it).
        Memory::Write8(button + 128, tp.slot.picked && !on ? 1 : 0);
        // A full team's button (it can't be picked, see kTeamMax) stays in view but dimmed, as an
        // unavailable choice: the button's root pane at 40% (nw4r::lyt::Pane +0xB8 alpha, +0xBB flag 2 so
        // its children take it on). Hiding it (+128) made the choice vanish (user playtest, Dec 5, 2026).
        const uint32_t root = Memory::Read32(button + kCtrlRoot);
        if (IsGuestPointer(root)) {
            const bool dim = !tp.slot.picked && tp.full[sub];
            Memory::Write8(root + 0xB8, dim ? 100 : 255);
            Memory::Write8(root + kPaneFlags, static_cast<uint8_t>(Memory::Read8(root + kPaneFlags) | 2u));
        }
    }
    tp.shown = static_cast<int32_t>(tp.hover);
}

// Player 5+i's model shows their character (from the character select's shared picks).
void SetTeamModel(CpuContext* ctx, uint32_t i, uint32_t character) {
    TeamPlayer& tp = g_team.player[i];
    if (!IsGuestPointer(tp.model) || tp.modelCharacter == static_cast<int32_t>(character)) {
        return;
    }
    tp.modelCharacter = static_cast<int32_t>(character);
    const BankScope bank(i / kNativeLocals); // (players 9-12: bank 2, slot i % 4)
    if (GetBE32(Bank().driver.data() + (i % kNativeLocals) * 12) == character) {
        // Bank 1's slot i already holds this driver (the character select loaded it): asking again
        // (ModelRenderer::RequestCharacterModel) reloaded it, so players 5-8's drivers vanished and popped
        // back on every visit (user, Dec 3). Only the rest of DriverModelControl::RequestModel (USA
        // 0x806365B0): the character at +380 and the picture's place for it (SetModelPositionOnAnim).
        Memory::Write32(tp.model + 380, character);
        const CpuContext saved = *ctx;
        ctx->gpr[3] = tp.model;
        EightViewMenuModelsB(true);
        MKW_GUEST_FUNC(805F3830)(ctx); // DriverModelControl::SetModelPositionOnAnim
        EightViewMenuModelsB(false);
        *ctx = saved;
        return;
    }
    const CpuContext saved = *ctx;
    ctx->gpr[3] = tp.model;
    ctx->gpr[4] = character;
    EightViewMenuModelsB(true); // the request goes to players 5-8's model manager
    MKW_GUEST_FUNC(805F3494)(ctx); // DriverModelControl::RequestModel
    EightViewMenuModelsB(false);
    *ctx = saved;
    Memory::Write8(tp.model + 128, 0); // as the game does after a request
}

// Player 5+i's driver pose: MenuDriverModel::SwitchState(driver, player, state) (USA 0x8084C850), as
// MultiTeamSelect does for players 1-4 (OnActivate 0: standing; OnButtonClick 1: the picked pose;
// OnBackPress back to 0). Players 5-8's drivers kept their character-select "picked" pose on this page
// (user, Dec 3). With bank 1 in: the driver is its slot i, and the kart records it toggles are 5-8's.
void SetExtraDriverState(CpuContext* ctx, uint32_t i, uint32_t state) {
    const BankScope bank(i / kNativeLocals); // (players 9-12: bank 2, slot i % 4)
    const uint32_t slot = i % kNativeLocals;
    const uint32_t driver = GetBE32(Bank().driver.data() + slot * 12 + 8); // (the bank's slot, swapped out)
    if (!IsGuestPointer(driver)) {
        return;
    }
    EightViewMenuModelsB(true);
    if (!Bank().in) {
        return;
    }
    const CpuContext saved = *ctx;
    ctx->gpr[3] = driver;
    ctx->gpr[4] = slot;
    ctx->gpr[5] = state;
    MKW_GUEST_FUNC(8082FB78)(ctx); // MenuDriverModel::SwitchState
    *ctx = saved;
    EightViewMenuModelsB(false);
}

void UpdateTeamPlayers(CpuContext* ctx) {
    for (uint32_t i = 0; i < ExtraPlayers(); ++i) {
        TeamPlayer& tp = g_team.player[i];
        if (tp.button[0] == 0 || tp.button[1] == 0) {
            continue;
        }
        const ExtraStep step = ReadExtraStep(i, tp.slot);
        bool moved = false;
        // A full team (6 players) is greyed and skipped, as the game skips options that can't be had: the
        // cursor leaves it for the other team, and a move doesn't go onto it.
        for (uint32_t team = 0; team < 2; ++team) {
            tp.full[team] = !tp.slot.picked && PlayersOnTeam(ctx, team, static_cast<int32_t>(i)) >= kTeamMax;
        }
        if (!tp.slot.picked && tp.full[tp.hover] && !tp.full[tp.hover ^ 1u]) {
            tp.hover ^= 1u;
        }
        if (step.tick && !tp.slot.picked && !tp.full[tp.hover ^ 1u]) {
            tp.hover ^= 1u;
            ExtraSound(ctx, tp.button[tp.hover], 7, i);
            moved = true;
            ExtraMoved(tp.slot, step);
        }
        const ExtraPress press = ExtraButtons(tp.slot, step, moved);
        if (press.a && !tp.slot.picked && PlayersOnTeam(ctx, tp.hover, static_cast<int32_t>(i)) >= kTeamMax) {
            ExtraSound(ctx, tp.button[tp.hover], kSoundCant, i); // full: pick the other team
            RT_LOGF("eight-view", "menu: player %u can't join team %s: it has %u players%c", 5 + i, tp.hover == 0 ? "red" : "blue",
                    kTeamMax, 10);
        } else if (press.a && !tp.slot.picked) {
            tp.slot.picked = true;
            EightViewPickSet(ExtraPick::kTeam, i, tp.hover);
            SetExtraDriverState(ctx, i, 1);
            PlayGroupAnim(ctx, tp.button[tp.hover], 2, 0);
            PlayGroupAnim(ctx, tp.button[tp.hover], 3, 0);
            ExtraSound(ctx, tp.button[tp.hover], Memory::Read32(tp.button[tp.hover] + 592), i);
            // The character's team voice, as MultiTeamSelect::OnButtonClick plays it for players 1-4 (USA
            // 0x80863FB8(soundMgr, player, team): nothing for a player past 4; else 0x80864038(soundMgr,
            // 3 for team 0 / 2 for team 1, the player's character, player)). Players 5-8's team picks
            // were silent but for the click (user playtest, Dec 5, 2026).
            {
                const int32_t character = EightViewPickLast(ExtraPick::kCharacter, i);
                if (character >= 0 && character < static_cast<int32_t>(kFirstMiiCharacter)) {
                    PlayPickVoice(ctx, static_cast<uint32_t>(character), i % kNativeLocals, tp.hover == 0 ? 3u : 2u);
                    if (PAD_HLE_TestPadsActive()) {
                        RT_LOGF("eight-view", "test: player %u's team voice (character %d, kind %u)%c", 5 + i, character,
                                tp.hover == 0 ? 3u : 2u, 10);
                    }
                }
            }
            RT_LOGF("eight-view", "menu: player %u picks team %s%c", 5 + i, tp.hover == 0 ? "red" : "blue", 10);
        } else if (press.b && tp.slot.picked) {
            tp.slot.picked = false;
            EightViewPickUndo(ExtraPick::kTeam, i);
            ExtraSound(ctx, tp.button[tp.hover], 6, i);
            SetExtraDriverState(ctx, i, 0);
        }
        // (B with nothing picked does nothing, as for players 2-4: MultiTeamSelect::OnBackPress goes
        // back a page only for player 1.)
        ShowTeamHover(ctx, i);
    }
    TestLogGamePicks(ctx, g_team.page, "teams");
    SoloPicks(ctx, g_team.page, false, [](uint32_t i) { return g_team.player[i].slot.picked; });
    UpdateHeldNext(g_team.next, ctx, AllTeamsPicked(), "teams", [&] { ApplyExtraTeams(ctx, g_team.next.page); });
}
} // namespace

// SectionMgr::ExitSection (menu_connect.part.h EightViewMenuSectionExit): the section's select pages go
// with its heap, and with them every page's state for players 5-8 (what they picked stays in the picks
// store). A page built later at the same address, in another section, starts clean.
void EightViewMenuForgetSelectPages() {
    g_chars = {};
    g_kart = {};
    g_drift = {};
    g_team = {};
}

// ---- The pick sound's note, by the order of picking ------------------------------------------------
// A pick plays SE_UI_BTN_OK (sound 8), a sequence transposed by its local variable 0, and
// Audio::RSARPlayer::PlaySound (USA 0x8070CED8, loc_8070D928) writes it right after the start: the player
// index 0-3 (0 for any other player). So players 1-4's picks rise a semitone each by player number, and
// players 5-8 (played as 1-4) went back down: picks 1-8 in turn sounded up four semitones and down again
// (user, Dec 5, 2026). In a 5-8 player game, on the character, team, vehicle and drift pages, each pick
// instead takes the next note of MenuNotePattern (eight_view_menu.cpp; the join screen uses the same) by
// the order of picking on the page: its step is how many other players have picked there now, so a pick
// taken back with B frees its note for the next one. A 2-4 player game keeps the game's notes.
namespace {
// Players 5-8 picked on the select page `page` (all but `except`), or -1 when it isn't one of them.
int32_t ExtrasPickedOn(uint32_t page, int32_t except) {
    int32_t count = 0;
    for (uint32_t i = 0; i < ExtraPlayers(); ++i) {
        if (static_cast<int32_t>(i) == except) {
            continue;
        }
        if (page == g_chars.page) count += g_chars.cursor[i].slot.picked ? 1 : 0;
        else if (page == g_kart.page) count += g_kart.player[i].slot.picked ? 1 : 0;
        else if (page == g_drift.page) count += g_drift.player[i].slot.picked ? 1 : 0;
        else if (page == g_team.page) count += g_team.player[i].slot.picked ? 1 : 0;
        else return -1;
    }
    return count;
}

// The pick sound just started (for player 1+gamePlayer, or player 5+extra): its note.
void PickSoundNote(CpuContext* ctx, int32_t gamePlayer, int32_t extra) {
    if (!InFiveToEightMenus()) {
        return;
    }
    const uint32_t page = EightViewPads::TopPage();
    if (page == 0 || (page != g_chars.page && page != g_kart.page && page != g_drift.page && page != g_team.page)) {
        return;
    }
    const int32_t extras = ExtrasPickedOn(page, extra);
    const uint32_t mask = GamePickedMask(ctx, page);
    if (extras < 0 || mask == 0xFFFFFFFFu) {
        return;
    }
    uint32_t others = static_cast<uint32_t>(extras);
    for (int32_t p = 0; p < static_cast<int32_t>(kNativeLocals); ++p) {
        others += (p != gamePlayer && (mask & (1u << p)) != 0) ? 1u : 0u;
    }
    const uint32_t step = std::min<uint32_t>(others, 7u);
    const int16_t note = MenuNote(step);
    const uint32_t handle = MKW_GADDR(809C282C); // the menu sound player's SoundHandle
    const uint32_t sound = Memory::Read32(handle);
    if (!IsGuestPointer(sound) || Memory::Read32(sound + 0x90) != kSoundOk) {
        return; // (it didn't start)
    }
    const CpuContext saved = *ctx;
    ctx->gpr[3] = handle;
    ctx->gpr[4] = static_cast<uint32_t>(static_cast<int32_t>(note)); // value
    ctx->gpr[5] = 0;                                                  // variable 0
    MKW_GUEST_FUNC(80717C48)(ctx); // Audio::Manager::WriteSeqVariable
    *ctx = saved;
    if (PAD_HLE_TestPadsActive()) {
        RT_LOGF("eight-view", "test: pick sound for player %d: %u. pick on the page, note %+d (%s)%c",
                gamePlayer >= 0 ? gamePlayer + 1 : extra + 5, step + 1, note, MenuNotePattern().name, 10);
    }
}

} // namespace

// Audio::RSARPlayer::PlaySound (audio_2d.part.h's hook, after the game's, which has just written the
// sound's variable 0): a player 1-4's pick sound gets its note by the order of picking.
void EightViewMenuSoundPlayed(CpuContext* ctx, uint32_t soundId, int32_t player) {
    if (PAD_HLE_TestPadsActive() && EnvSwitches::Get("MKW_TEST_SOUNDLOG") != nullptr) {
        RT_LOGF("eight-view", "test: menu sound %u for player %d%c", soundId, player, 10);
    }
    if (g_extraSoundPlaying || player < 0 || player >= static_cast<int32_t>(kNativeLocals) || ExtraPlayers() == 0) {
        return;
    }
    if (soundId == kSoundOk) {
        PickSoundNote(ctx, player, -1);
    } else if (soundId == 32 && g_connect.page != 0 && g_connect.joinNotes < kNativeLocals + ExtraPlayers()) {
        // A player 1-4 joining on the connect screen. (Once everyone is in, the same sound is a
        // reconnect: the game's own note.)
        JoinSoundNote(ctx, static_cast<uint32_t>(player));
    }
}

uint32_t TeamExtraModelBank(uint32_t control) {
    for (uint32_t i = 0; i < g_team.player.size(); ++i) {
        if (g_team.player[i].model != 0 && g_team.player[i].model == control) {
            return i / kNativeLocals;
        }
    }
    return 0;
}
bool IsTeamExtraModel(uint32_t control) {
    for (const TeamPlayer& tp : g_team.player) {
        if (tp.model != 0 && tp.model == control) {
            return true;
        }
    }
    return false;
}

// Page::InitControlGroup for the team select being built: room for players 5-8's boxes and models.
bool EightViewMenuGrowTeamGroup(CpuContext* ctx) {
    if (!g_team.building || g_team.grown) {
        return false;
    }
    g_team.grown = true;
    g_team.groupCount = ctx->gpr[4];
    ctx->gpr[4] += 2u * ExtraPlayers();
    return true;
}

// Menu::LoadNextPageWithDelayById from the team select (after players 1-4 have all picked and the game
// has given the CPUs their teams): held while players 5-8 are still picking. Returns whether it was held.
bool EightViewMenuHoldTeamNext(CpuContext* ctx) {
    const uint32_t page = ctx->gpr[3];
    if (ExtraPlayers() == 0 || page != g_team.page || !IsPage(page, mkw::page::kMultiTeamSelect)) {
        return false;
    }
    if (AllTeamsPicked()) {
        ApplyExtraTeams(ctx, page); // players 5-8 were done first: their teams in, then on at once
        return false;
    }
    HoldNext(g_team.next, ctx, HeldKind::kWithDelay);
    RT_LOGF("eight-view", "menu: players 1-4 have picked their teams; waiting for players 5-%u%c", kNativeLocals + ExtraPlayers(), 10);
    return true;
}

// Pages::MultiTeamSelect::OnInit(page) (USA 0x80856318).
extern "C" void MultiTeamSelect_OnInit_8084bb34(CpuContext* ctx) {
    const uint32_t page = ctx->gpr[3];
    g_team = {};
    g_team.building = SharedTeams() && InFiveToEightMenus() && !EightViewPicksRoundActive();
    MKW_GUEST_NEXT(8084BB34)(ctx);
    const bool build = g_team.building;
    g_team.building = false;
    if (build) {
        g_team.page = page;
        BuildTeamControls(ctx, page);
    }
}
REGISTER_NATIVE_WRAPPER_AS(0x8084BB34, MultiTeamSelect_OnInit_8084bb34, "MultiTeamSelect_OnInit_8084bb34");

// Players 5-8 start the team page over, as the game does players 1-4 in OnActivate and OnResume.
void RestartExtraTeamPicks(CpuContext* ctx, uint32_t page) {
    g_team.next = {};
    EightViewPicksNewPass(ExtraPick::kTeam); // everyone picks again, as players 1-4 do
    std::array<uint32_t, kExtraLocals> characters{};
    const bool haveCharacters = EightViewPicksAllDone(ExtraPick::kCharacter, &characters);
    for (uint32_t i = 0; i < ExtraPlayers(); ++i) {
        TeamPlayer& tp = g_team.player[i];
        // Their last team (as the game starts players 1-4 on theirs, its SectionParams +372); before their
        // first pick, the button the game starts player 1 on, so everyone starts alike (user, Dec 3: they
        // started on the other team from everyone else; it was alternating).
        const int32_t last = EightViewPickLast(ExtraPick::kTeam, i);
        if (last >= 0) {
            tp.hover = static_cast<uint32_t>(last) & 1u;
        } else {
            const mkw::SectionParams params = mkw::SectionParams::Get();
            tp.hover = params.Valid() && params.Team(0).Get() != 0 ? 1u : 0u; // as player 1's start
        }
        tp.shown = -1;
        ResetExtraSlot(tp.slot);
        for (uint32_t sub = 0; sub < 2; ++sub) {
            if (IsGuestPointer(tp.button[sub])) {
                PlaySelectAnim(ctx, tp.button[sub], 0); // Free
                Memory::Write8(tp.button[sub] + 128, 0);
            }
        }
        if (haveCharacters) {
            SetTeamModel(ctx, i, characters[i]);
        }
        SetExtraDriverState(ctx, i, 0); // standing, as the game's OnActivate for players 1-4
    }
    LayOutTeamPage(ctx, page);
}

// Pages::MultiTeamSelect::OnActivate(page) (USA 0x80856C28).
extern "C" void MultiTeamSelect_OnActivate_8084c444(CpuContext* ctx) {
    const uint32_t page = ctx->gpr[3];
    MKW_GUEST_NEXT(8084C444)(ctx);
    if (page != g_team.page || page == 0 || EightViewPicksRoundActive()) {
        return;
    }
    RestartExtraTeamPicks(ctx, page);
}
REGISTER_NATIVE_WRAPPER_AS(0x8084C444, MultiTeamSelect_OnActivate_8084c444, "MultiTeamSelect_OnActivate_8084c444");

// Pages::MultiTeamSelect::OnResume(page) (USA 0x80857514): for the 4 menu players it resets the cursors,
// sets the team back to none, stands the models up and clears the buttons' +128, so players 1-4 pick
// again; players 5-8 kept their pick, team and pose (audit's second pass, Dec 5, 2026). They start over
// here too.
extern "C" void MultiTeamSelect_OnResume_8084cd30(CpuContext* ctx) {
    const uint32_t page = ctx->gpr[3];
    MKW_GUEST_NEXT(8084CD30)(ctx);
    if (page != g_team.page || page == 0 || EightViewPicksRoundActive()) {
        return;
    }
    RT_LOGF("eight-view", "menu: team page resumed; players 5-%u pick their team again%c", kNativeLocals + ExtraPlayers(), 10);
    RestartExtraTeamPicks(ctx, page);
}
REGISTER_NATIVE_WRAPPER_AS(0x8084CD30, MultiTeamSelect_OnResume_8084cd30, "MultiTeamSelect_OnResume_8084cd30");

// Pages::MultiTeamSelect::AfterControlUpdate(page) (USA 0x80856EF8).
extern "C" void MultiTeamSelect_AfterControlUpdate_8084c714(CpuContext* ctx) {
    const uint32_t page = ctx->gpr[3];
    MKW_GUEST_NEXT(8084C714)(ctx);
    if (page == g_team.page && page != 0 && !EightViewPicksRoundActive()) {
        LayOutTeamPage(ctx, page);
        UpdateTeamPlayers(ctx);
    }
    SoloPicksNoExtras(ctx, page, false);
}
REGISTER_NATIVE_WRAPPER_AS(0x8084C714, MultiTeamSelect_AfterControlUpdate_8084c714,
                           "MultiTeamSelect_AfterControlUpdate_8084c714");

// CtrlMenuTeamConfirmTeam::InitSelf(control) (USA 0x807E06B0), the team confirmation (VSTeamsView, page
// 116; "Check Teams"): each team's rows light up (anim groups 1 and 2 at frame 1) for racers below the
// menu player count (SectionParams +292), so only players 1-4's (user playtest Dec 3, 2026: "only 4 of
// the 6 characters are highlighted"). With players 5-8 on the shared pages the count is 4 + N while the
// rows are made: racers 4-7 are players 5-8 (eight_view_picks.cpp writes their picks there).
extern "C" void CtrlMenuTeamConfirmTeam_InitSelf_807e9f5c(CpuContext* ctx) {
    const mkw::SectionParams params = mkw::SectionParams::Get();
    if (ExtraPlayers() == 0 || !SharedTeams() || !InFiveToEightMenus() || EightViewPicksRoundActive() || !params.Valid()) {
        MKW_GUEST_NEXT(807E9F5C)(ctx);
        return;
    }
    const mkw::ScopedGuestWrite<uint32_t> count(params.MenuPlayerCount(), kNativeLocals + ExtraPlayers());
    MKW_GUEST_NEXT(807E9F5C)(ctx);
    static bool s_logged = false;
    if (!s_logged) {
        s_logged = true;
        RT_LOGF("eight-view", "menu: team confirmation rows lit for players 1-%u%c", kNativeLocals + ExtraPlayers(), 10);
    }
}
REGISTER_NATIVE_WRAPPER_AS(0x807E9F5C, CtrlMenuTeamConfirmTeam_InitSelf_807e9f5c, "CtrlMenuTeamConfirmTeam_InitSelf_807e9f5c");

// DriverModelControl::SetPositionAnim(control, ...) (USA 0x80636900): a page's slide in or out. With its
// +384 flag clear the driver picture slides with the page (UIControl::SetPositionAnim); the game sets it
// for players 1-4's drivers when the next page shows the same drivers, so they hold still between the
// character select and the team select. Players 5-8's drivers (our controls) had it clear, slid out with
// the page and popped back on the next (user, Dec 3: "the 2 we added almost disappear and then reappear").
// Now each takes player 1's flag on the same page (the game sets players 1-4's first: their controls come
// first in the page's group).
extern "C" void DriverModelControl_SetPositionAnim_805f37e4(CpuContext* ctx) {
    const uint32_t control = ctx->gpr[3];
    uint32_t first = 0;
    if (ExtraPlayers() > 0) {
        for (uint32_t i = 0; i < kExtraLocals && first == 0; ++i) {
            if (control != 0 && control == g_names.model[i]) {
                first = g_layout.page != 0 ? ModelControl(g_layout.page, 0) : 0;
            } else if (control != 0 && control == g_team.player[i].model && g_team.page != 0) {
                const uint32_t models = Memory::Read32(g_team.page + kTeamPageModels);
                first = IsGuestPointer(models) ? models : 0;
            }
        }
    }
    if (IsGuestPointer(first)) {
        Memory::Write8(control + 384, Memory::Read8(first + 384));
    }
    MKW_GUEST_NEXT(805F37E4)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x805F37E4, DriverModelControl_SetPositionAnim_805f37e4, "DriverModelControl_SetPositionAnim_805f37e4");
