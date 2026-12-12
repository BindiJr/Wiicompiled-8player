// Part of eight_view_menu.cpp: custom menu texts.
// Included once from eight_view_menu.cpp, in order, so it is compiled in that file (one translation
// unit, as before the split on Dec 3, 2026). Not a standalone header: don't include it anywhere else.
// Shared state and helpers are in eight_view_menu.cpp above the includes.

#include "menu_bmg_texts.h"
namespace {
// ---- Custom menu texts ----------------------------------------------------------------------------
// Text the game has no message for ("the fifth player's controller"). Each gets a message id from
// kCustomMessageBase on; the BMG lookups (hooked in eight_view_mode.cpp, which call in here first)
// answer it with the style (font, colour tags) of a game message of the same kind and our text.
constexpr uint32_t kCustomMessageBase = 0x00EF0000;
constexpr uint32_t kCustomIndexTag = 0x80000000; // index: tag | style index << 8 | text number
// Text::PaneHandler::GetBMGInfo (USA 0x805C23F0), the race HUD's text path, takes a negative index as
// "not found" (it then tries the second BMG and hides the text pane). Texts asked for through
// EightViewCustomMessage (the TV caption title) get message ids kPositiveIdFlag higher and a
// positive index tag; the menus' texts keep the tag above.
constexpr uint32_t kPositiveIdFlag = 0x8000;
constexpr uint32_t kPositiveIndexTag = 0x20000000;
constexpr uint32_t kCustomStyleMask = 0x0FFFFF00u; // the style index field of either tag
constexpr uint32_t kCustomSlotBytes = 256;
constexpr uint32_t kCustomSlots = 32;
struct CustomText {
    uint32_t styleMessage = 0;
    std::array<uint16_t, 120> text{}; // UTF-16, 0-terminated
};
std::array<CustomText, kCustomSlots> g_customTexts{};
uint32_t g_customCount = 0;
uint32_t g_customBuffer = 0; // kCustomSlots x 256 bytes in the system heap, UTF-16

// A message id for this text (UTF-16), styled like styleMessage (the same id for the same text).
uint32_t CustomMessage16(uint32_t styleMessage, const std::array<uint16_t, 120>& text) {
    for (uint32_t k = 0; k < g_customCount; ++k) {
        if (g_customTexts[k].styleMessage == styleMessage && g_customTexts[k].text == text) {
            return kCustomMessageBase + k;
        }
    }
    if (g_customCount >= kCustomSlots) {
        return styleMessage;
    }
    g_customTexts[g_customCount] = {styleMessage, text};
    return kCustomMessageBase + g_customCount++;
}

uint32_t CustomMessage(uint32_t styleMessage, const char* text) {
    if (const uint32_t real = MenuBmgTextId(text); real != 0) { // MKW_MENU_LAYOUT_DATA: the same text as a game message
        return real;
    }
    std::array<uint16_t, 120> t{};
    for (uint32_t i = 0; text[i] != 0 && i + 1 < t.size(); ++i) {
        t[i] = static_cast<uint8_t>(text[i]);
    }
    return CustomMessage16(styleMessage, t);
}

const char* Ordinal(uint32_t player) {
    static const char* const kNames[] = {"first", "second", "third", "fourth", "fifth", "sixth",
                                         "seventh", "eighth", "ninth", "tenth", "eleventh", "twelfth"};
    static_assert(std::size(kNames) == kMaxLocals, "one ordinal name per player");
    return player >= 1 && player <= kMaxLocals ? kNames[player - 1] : "next";
}
} // namespace

// For eight_view_mode.cpp (the TV screen's caption title): a message id for text, styled like styleMessage.
// A message id whose text can change (the TV story card's lines): slot (0-3) claims one custom text entry
// the first time and then has its text replaced in place; the BMG lookup reads the text at each SetMessage.
uint32_t EightViewDynamicMessage(uint32_t slot, uint32_t styleMessage, const char* text) {
    static std::array<int32_t, 4> s_entry{-1, -1, -1, -1};
    if (slot >= s_entry.size()) {
        return styleMessage;
    }
    std::array<uint16_t, 120> t{};
    for (uint32_t i = 0; text[i] != 0 && i + 1 < t.size(); ++i) {
        t[i] = static_cast<uint8_t>(text[i]);
    }
    if (s_entry[slot] < 0) {
        if (g_customCount >= kCustomSlots) {
            return styleMessage;
        }
        s_entry[slot] = static_cast<int32_t>(g_customCount);
        g_customTexts[g_customCount++] = {styleMessage, t};
    }
    g_customTexts[static_cast<size_t>(s_entry[slot])] = {styleMessage, t};
    return kCustomMessageBase + static_cast<uint32_t>(s_entry[slot]) + kPositiveIdFlag;
}

uint32_t EightViewCustomMessage(uint32_t styleMessage, const char* text) {
    const uint32_t id = CustomMessage(styleMessage, text);
    return id >= kCustomMessageBase ? id + kPositiveIdFlag : id; // (the style message itself when the slots are full)
}

// Page::InitControlGroup(page, count) (USA 0x805DDB7C): room for players 5-N's boxes on the
// RegisteredPads page.
bool EightViewMenuGrowCharacterGroup(CpuContext* ctx); // below: the character select's name tags
bool EightViewMenuGrowKartGroup(CpuContext* ctx);      // below: the vehicle select's extra boxes
bool EightViewMenuGrowDriftGroup(CpuContext* ctx);     // below: the drift select's
bool EightViewMenuGrowTeamGroup(CpuContext* ctx);      // below: the team select's
bool EightViewMenuGrowCourseGroup(CpuContext* ctx);    // below: the cup / course selects' pictures
extern "C" void Page_InitControlGroup_8060245c(CpuContext* ctx) {
    if (EightViewMenuGrowCharacterGroup(ctx) || EightViewMenuGrowKartGroup(ctx) || EightViewMenuGrowDriftGroup(ctx) ||
        EightViewMenuGrowCourseGroup(ctx) || EightViewMenuGrowTeamGroup(ctx)) {
        MKW_GUEST_NEXT(8060245C)(ctx);
        return;
    }
    if (g_buildingConnect && ctx->gpr[4] == kNativeLocals) {
        ctx->gpr[4] = kNativeLocals + ConnectExtras();
    }
    MKW_GUEST_NEXT(8060245C)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x8060245C, Page_InitControlGroup_8060245c, "Page_InitControlGroup_8060245c");

// PadControl::Load(box, dir, control, variant, player, flag, flag, flag) (USA 0x805DCA70): the
// arguments of the game's own boxes, to build players 5-N's the same way.
extern "C" void PadControl_Load_80601350(CpuContext* ctx) {
    if (g_buildingConnect) {
        g_connect.loadSeen = true;
        g_connect.loadDir = ctx->gpr[4];
        g_connect.loadCtrl = ctx->gpr[5];
        g_connect.loadFlag8 = ctx->gpr[8];
        g_connect.loadFlag9 = ctx->gpr[9];
        g_connect.loadFlag10 = ctx->gpr[10];
    }
    MKW_GUEST_NEXT(80601350)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x80601350, PadControl_Load_80601350, "PadControl_Load_80601350");

// Pages::RegisteredPads::OnInit(page) (USA 0x805DE708): players 5-N's boxes, then the 4x2 grid.
extern "C" void RegisteredPads_OnInit_80602fe8(CpuContext* ctx) {
    const uint32_t page = ctx->gpr[3];
    const uint32_t extras = ConnectExtras();
    g_connect = {};
    // Test boot with MKW_TEST_MENU_PLAYERS=2..4: a plain 2-4 player game (none of the 5-8 code runs),
    // to check those still behave as the game's own.
    if (const char* n = EnvSwitches::Get("MKW_TEST_MENU_PLAYERS"); extras == 0 && n != nullptr && std::atoi(n) >= 2 && std::atoi(n) <= kNativeLocals) {
        const mkw::SectionParams params = mkw::SectionMgr::Get().Params();
        if (params.Valid()) {
            params.MenuPlayerCount().Set(static_cast<uint32_t>(std::atoi(n)));
        }
    }
    if (extras > 0 && EnvSwitches::Get("MKW_TEST_MENU_PLAYERS") != nullptr) {
        // Test boot straight into the section (MKW_BOOT_SECTION): the main menu's 4P count.
        const mkw::SectionMgr sectionMgr = mkw::SectionMgr::Get();
        if (sectionMgr.Params().Valid()) {
            sectionMgr.Params().MenuPlayerCount().Set(kNativeLocals);
        }
        // ... and fresh from the title screen, every pad cleared (so the press-A page opens).
        if (sectionMgr.Valid()) {
            const CpuContext saved = *ctx;
            ctx->gpr[3] = sectionMgr.SectionPadAddress();
            MKW_GUEST_NEXT(8061BCC8)(ctx); // SectionPad::ResetAllPads
            *ctx = saved;
        }
    }
    {
        const mkw::ScopedValue<bool> building(g_buildingConnect, extras > 0);
        MKW_GUEST_NEXT(80602FE8)(ctx);
    }
    if (extras == 0) {
        // A 2-4 player game: no boxes to add, but any controller can join, not just the first four
        // (PressOrderJoin moves one off ports 1-4 onto a free port when it presses A).
        const uint32_t count = Memory::Read32(page + 1636);
        if (count >= 2 && count <= kNativeLocals) {
            g_connect.page = page;
            g_connect.portPlayers = count;
        }
        return;
    }
    g_connect.portPlayers = kNativeLocals;
    g_connect.joined = g_extrasRegistered; // still registered from before, as players 1-4 are
    if (!g_connect.loadSeen || Memory::Read32(page + 1636) != kNativeLocals) {
        RT_LOGF("eight-view", "menu: connect screen for %u players not built (count %u)%c", kNativeLocals + extras,
                Memory::Read32(page + 1636), 10);
        return;
    }
    const CpuContext saved = *ctx;
    const uint32_t scratch = (ctx->gpr[1] - 0x200u) & ~0xFu; // the variant name, below the stack
    ctx->gpr[1] = scratch - 0x100u;
    // One more box, built as the game builds its own (in player 1+colour's colour; recoloured at draw). Always as a player
    // 1-4 box: the game's colour index 4+ is its grey reconnect box, and players 9-12's boxes, loaded as 5-8, stayed dim
    // on the join and confirm pages after joining (B32, user playtest Dec 10, 2026).
    auto addBox = [&](uint32_t index, uint32_t colour) -> uint32_t {
        ctx->gpr[3] = kPadControlSize;
        MKW_GUEST_FUNC(80229DCC)(ctx); // operator new
        const uint32_t box = ctx->gpr[3];
        if (!IsGuestPointer(box)) {
            return 0;
        }
        ctx->gpr[3] = box;
        MKW_GUEST_FUNC(806012BC)(ctx); // PadControl::__ct
        ctx->gpr[3] = page;
        ctx->gpr[4] = index;
        ctx->gpr[5] = box;
        ctx->gpr[6] = 0;
        MKW_GUEST_FUNC(8060246C)(ctx); // Page::AddControl
        char variant[16];
        std::snprintf(variant, sizeof(variant), "Pad%uP_Div4", colour + 1);
        for (uint32_t c = 0; c < sizeof(variant); ++c) {
            Memory::Write8(scratch + c, static_cast<uint8_t>(variant[c]));
        }
        ctx->gpr[3] = box;
        ctx->gpr[4] = g_connect.loadDir;
        ctx->gpr[5] = g_connect.loadCtrl;
        ctx->gpr[6] = scratch;
        ctx->gpr[7] = colour; // the box colour of player 1+colour (5-12 are recoloured at draw)
        ctx->gpr[8] = g_connect.loadFlag8;
        ctx->gpr[9] = g_connect.loadFlag9;
        ctx->gpr[10] = g_connect.loadFlag10;
        MKW_GUEST_NEXT(80601350)(ctx); // PadControl::Load
        g_padControlVtable = Memory::Read32(box);
        return box;
    };
    for (uint32_t i = 0; i < extras; ++i) {
        const uint32_t box = addBox(kNativeLocals + i, i % kNativeLocals);
        if (box == 0) {
            break;
        }
        g_connect.box[i] = box;
        g_connect.extras = i + 1;
    }
    *ctx = saved;
    g_connect.page = page;
    PlaceGrid(page);
    RT_LOGF("eight-view", "menu: connect screen with %u boxes%c", kNativeLocals + g_connect.extras, 10);
}
REGISTER_NATIVE_WRAPPER_AS(0x80602FE8, RegisteredPads_OnInit_80602fe8, "RegisteredPads_OnInit_80602fe8");

// Press order, as in the game: whichever controller presses A next is the next player, 1 to N.
// The game's own joining (Pages::RegisterPad) gives players 1-4 the first presses on its 4 controller
// ports (SectionPad slots 0-3 take the channel that pressed). So a controller off those ports that
// presses A while players 1-4 aren't all in is moved onto a port whose controller hasn't joined
// (aurora's PADSetPortForIndex, as F10 does; the controller there loses the port), and the game
// takes it as the next player; once 1-4 are in, the next presses become players 5, 6, ... (their
// pad picked as in F10). Both are remembered, so F10 shows the same assignment afterwards.
// A 2-4 player game gets the same press order for its players (g_connect.portPlayers = the count):
// with more than four controllers connected, any of them can join, not just the first four.
namespace {

// Which of ports 1-4 have joined (a SectionPad slot 0-3 holds their channel), and how many slots.
uint32_t JoinedPorts(uint32_t& slotsFilled) {
    uint32_t ports = 0;
    slotsFilled = 0;
    const mkw::SectionMgr mgr = mkw::SectionMgr::Get();
    if (!mgr.Valid()) {
        return 0;
    }
    for (uint32_t slot = 0; slot < kNativeLocals; ++slot) {
        const uint32_t id = mgr.PadSlotId(slot).Get();
        if (id == 0) {
            continue;
        }
        ++slotsFilled;
        const uint32_t channel = ((id >> 8) & 0xFu) - 1u;
        if (channel < kNativeLocals) {
            ports |= 1u << channel;
        }
    }
    return ports;
}

// The controller rules (docs/8-player/39-controller-rules.md): a controller's port is its player
// number (ports 1-4, slots 5-8), its lights show it, and the game's players 1-4 are the controllers on
// ports 1-4 (SectionPad slot N-1 takes channel N-1). So a press that makes a controller player N first
// puts it on port N, in the pad read, before the game sees the press: ports p and N trade controllers
// (PAD_HLE_TradePorts) and this read's statuses with them, so the game takes the press on port N.
//   title screen: the first A / Start becomes player 1 (user, Dec 6, 2026: the controller showing light 2
//     pressed A and played as player 1 while the one showing light 1 played as player 2);
//   join screen: the next A becomes the next player 1-4 (players 5-8: PressOrderJoin);
//   a joined player whose controller is gone: a controller that isn't a player pressing A takes over.
// (A controller on none of the 8 ports: EightViewMenuTitlePress and PressOrderJoin move it.)
std::array<bool, PAD_MAX_CONTROLLERS> g_routeA{};
bool g_titleUp = false;      // the title page is on top (EightViewMenuTitlePress)
uint32_t g_titleIgnore = 0;  // pad reads to leave alone as the title comes up (A already down then)
bool g_titleTaken = false;   // player 1 has pressed on this title screen: no more trades till it's left

// Whether the controller on port p (0-7) is a joined player (joined: ports 1-4 in SectionPad).
// Callers pass every pad port (up to PAD_MAX_CONTROLLERS); ports past kMaxLocals would index past the
// extra-player tables below.
static_assert(PAD_MAX_CONTROLLERS <= kMaxLocals, "PortIsPlayer indexes per-player tables by pad port");
bool PortIsPlayer(uint32_t p, uint32_t joined) {
    return p < kNativeLocals ? (joined & (1u << p)) != 0 : g_extrasRegistered[p - kNativeLocals] || g_connect.claimed[p - kNativeLocals];
}

void TradeInRead(PADStatus* statuses, std::array<bool, PAD_MAX_CONTROLLERS>& a, uint32_t p, uint32_t to) {
    PAD_HLE_TradePorts(p, to);
    std::swap(statuses[p], statuses[to]);
    std::swap(a[p], a[to]);
}
} // namespace

void EightViewRouteRead(PADStatus* statuses) {
    uint32_t filled = 0;
    const uint32_t joined = JoinedPorts(filled);
    // Nobody is player 1 yet (no joined player, not the connect page): the start-up screens before the
    // title page (the strap screen, held while shaders warm up, and the opening) take a press from ports
    // 1-4 only, and the first one there becomes player 1 (user, Dec 6, 2026: the 8BitDo and Xbox pads,
    // on ports 5-8, couldn't start the game). So there too the first press goes to port 1.
    const bool startUp = g_titleUp || (filled == 0 && g_connect.routeReads == 0);
    std::array<bool, PAD_MAX_CONTROLLERS> a{};
    std::array<bool, PAD_MAX_CONTROLLERS> pressed{};
    for (uint32_t p = 0; p < PAD_MAX_CONTROLLERS; ++p) {
        const uint16_t keys = startUp ? (PAD_BUTTON_A | PAD_BUTTON_START) : PAD_BUTTON_A;
        a[p] = statuses[p].err == PAD_ERR_NONE && (statuses[p].button & keys) != 0;
        pressed[p] = a[p] && !g_routeA[p];
    }
    if (PAD_HLE_SoloTesting()) {
        g_routeA = a;
        return;
    }
    // Title screen (and the start-up screens before it): the first press becomes player 1.
    if (startUp) {
        if (g_titleIgnore > 0) {
            --g_titleIgnore;
        } else if (pressed[0]) {
            g_titleTaken = true;
        } else if (!g_titleTaken) {
            for (uint32_t p = 1; p < PAD_MAX_CONTROLLERS; ++p) {
                if (pressed[p] && !a[0]) {
                    TradeInRead(statuses, a, p, 0);
                    g_titleTaken = true;
                    RT_LOGF("eight-view", "menu: port %u's controller pressed on the title screen; it is player 1%c", p + 1, 10);
                    break;
                }
            }
        }
        g_routeA = a;
        return;
    }
    // A joined player whose controller is gone: a controller that isn't a player takes over with A.
    if (filled > 0) {
        for (uint32_t j = 0; j < PAD_MAX_CONTROLLERS; ++j) {
            if (!PortIsPlayer(j, joined) || statuses[j].err != PAD_ERR_NO_CONTROLLER) {
                continue;
            }
            for (uint32_t p = 0; p < PAD_MAX_CONTROLLERS; ++p) {
                if (p != j && pressed[p] && !PortIsPlayer(p, joined)) {
                    TradeInRead(statuses, a, p, j);
                    pressed[p] = false;
                    RT_LOGF("eight-view", "pads: port %u's controller pressed A; it takes over player %u%c", p + 1, j + 1, 10);
                    break;
                }
            }
        }
    }
    // Join screen: the next press becomes the next player 1-4.
    const bool joining = g_connect.routeReads > 0 && g_connect.portPlayers > 0;
    if (g_connect.routeReads > 0) {
        --g_connect.routeReads;
    }
    const uint32_t target = filled;
    if (joining && filled < g_connect.portPlayers && target < kNativeLocals && (joined & (1u << target)) == 0 &&
        g_connect.portHeld[target] == 0 && !a[target]) {
        for (uint32_t p = 0; p < PAD_MAX_CONTROLLERS; ++p) {
            if (p == target || !pressed[p] || PortIsPlayer(p, joined)) {
                continue;
            }
            TradeInRead(statuses, a, p, target);
            g_connect.portHeld[target] = 30;
            RT_LOGF("eight-view", "menu: port %u's controller pressed A; it joins on port %u as player %u%c", p + 1,
                    target + 1, filled + 1, 10);
            break;
        }
    }
    g_routeA = a;
}

namespace {
void PressOrderJoin() {
    uint32_t filled = 0;
    const uint32_t joinedPorts = JoinedPorts(filled);
    for (uint32_t p = 0; p < kNativeLocals; ++p) {
        if ((joinedPorts & (1u << p)) != 0) {
            g_connect.portHeld[p] = 0;
        } else if (g_connect.portHeld[p] > 0) {
            --g_connect.portHeld[p];
        }
    }
    // Solo testing (input/pad.cpp): once player 1 is in, ports 2-4's stand-in pads press A one after
    // another, then players 5-N join without a controller (their slots read as connected).
    if (PAD_HLE_SoloTesting() && filled >= 1) {
        static uint32_t s_wait = 0;
        if (s_wait > 0) {
            --s_wait;
        } else if (filled < g_connect.portPlayers) {
            for (uint32_t p = 1; p < kNativeLocals; ++p) {
                if ((joinedPorts & (1u << p)) == 0) {
                    PAD_HLE_SoloPress(p, PAD_BUTTON_A, 6);
                    s_wait = 40;
                    RT_LOGF("eight-view", "menu: solo testing: port %u's stand-in presses A%c", p + 1, 10);
                    break;
                }
            }
        } else {
            for (uint32_t i = 0; i < g_connect.extras; ++i) {
                if (!g_connect.joined[i] && !g_connect.claimed[i]) {
                    g_connect.claimed[i] = true;
                    s_wait = 20;
                    RT_LOGF("eight-view", "menu: solo testing: player %u joins%c", 5 + i, 10);
                    break;
                }
            }
        }
    }
    // A presses as EightViewPads tracks them (by controller, so a hot-plug's reshuffle isn't a press).
    const uint32_t count = PAD_HLE_TestPadsActive() ? 8u : PADCount();
    for (uint32_t c = 0; c < count; ++c) {
        if (!EightViewPads::PressedA(c)) {
            continue;
        }
        int32_t port = -1;
        for (uint32_t p = 0; p < kNativeLocals; ++p) {
            if (PortPadIndex(p) == static_cast<int32_t>(c)) {
                port = static_cast<int32_t>(p);
            }
        }
        bool isExtra = false;
        for (uint32_t i = 0; i < g_connect.extras; ++i) {
            isExtra |= (g_connect.joined[i] || g_connect.claimed[i]) && PAD_HLE_GetExtraPadIndex(i) == static_cast<int32_t>(c);
        }
        if (isExtra || (port >= 0 && (joinedPorts & (1u << port)) != 0)) {
            continue; // already a player
        }
        if (filled < g_connect.portPlayers) {
            if (port >= 0) {
                continue; // on a port: the game takes it as the next player itself
            }
            // Off ports 1-4 (on a slot 5-8 EightViewRouteRead hasn't moved yet, or on none): onto the
            // joining player's own port N, a swap (never one another controller was just moved to and is
            // still being taken by the game: portHeld).
            int32_t free = -1;
            if (filled < kNativeLocals && (joinedPorts & (1u << filled)) == 0 && g_connect.portHeld[filled] == 0) {
                free = static_cast<int32_t>(filled);
            }
            if (free >= 0) {
                g_connect.portHeld[static_cast<uint32_t>(free)] = 30; // half a second
                PADSetPortForIndex(c, static_cast<uint32_t>(free));
                // Its press came before it was on the port: on the new port A reads up once, then down
                // for four reads, so the game (which takes a new press) sees this one, even a tap.
                PAD_HLE_MaskAButton(static_cast<uint32_t>(free), 5);
                RT_LOGF("eight-view", "menu: controller %u pressed A; on port %d to join as player %u%c", c + 1, free + 1,
                        filled + 1, 10);
            }
            continue;
        }
        // Players 1-4 are in: the next player 5-8.
        for (uint32_t i = 0; i < g_connect.extras; ++i) {
            if (g_connect.joined[i] || g_connect.claimed[i]) {
                continue;
            }
            PAD_HLE_SetExtraPadChoice(i, static_cast<int32_t>(c)); // a swap onto slot 5+i
            g_connect.claimed[i] = true;
            RT_LOGF("eight-view", "menu: controller %u pressed A; it is player %u%c", c + 1, 5 + i, 10);
            break;
        }
    }
}
} // namespace

// The title screen: any controller can press A to start, not just one on ports 1-4 (with more than
// four controllers connected, or a controller aurora left off the ports, the title never saw its
// press). As on the connect screen, a controller off the ports that presses A while the title page
// (id 0x57, Pages::Title) is on top is moved onto a port, an empty one first, else port 1, and its
// press is replayed there (PAD_HLE_MaskAButton), so the game takes it as the controller that
// started. Called after each SectionPad::Update (boot_race.cpp, through eight_view_picks.cpp).
namespace {
// Logs the game's players 1-4 and their ports when they change: the rules want player N on port N
// (checked by Launcher/Test-ControllerRules.ps1; "OFF RULE" marks a player on another port).
void LogPlayerPorts() {
    static std::array<uint32_t, kNativeLocals> s_ids{};
    const mkw::SectionMgr mgr = mkw::SectionMgr::Get();
    if (!mgr.Valid()) {
        return;
    }
    std::array<uint32_t, kNativeLocals> ids{};
    for (uint32_t slot = 0; slot < kNativeLocals; ++slot) {
        ids[slot] = mgr.PadSlotId(slot).Get();
    }
    if (ids == s_ids) {
        return;
    }
    s_ids = ids;
    for (uint32_t slot = 0; slot < kNativeLocals; ++slot) {
        if (ids[slot] == 0) {
            continue;
        }
        const uint32_t port = (ids[slot] >> 8) & 0xFu; // channel + 1
        RT_LOGF("pads", "player %u is on port %u%s%c", slot + 1, port, port == slot + 1 ? "" : " (OFF RULE)", 10);
    }
}
} // namespace

namespace {
// A joined player whose controller is gone, and a controller with no number at all (all 8 were taken
// when it came on; user, Dec 6, 2026: a 9th pad, an Xbox pad turned on while player 6's was still
// being reported gone, could not take player 6's place): its A press puts it on that player's port,
// as a numbered spare's does in EightViewRouteRead. Players 1-4 get the press replayed on the port
// (PAD_HLE_MaskAButton) so the game's reconnect window takes it.
void SpareWithoutNumberTakesOver() {
    if (PAD_HLE_TestPadsActive() || PAD_HLE_SoloTesting()) {
        return;
    }
    uint32_t filled = 0;
    const uint32_t joined = JoinedPorts(filled);
    if (filled == 0) {
        return;
    }
    for (uint32_t j = 0; j < PAD_MAX_CONTROLLERS; ++j) {
        if (!PortIsPlayer(j, joined) || PortPadIndex(j) >= 0) {
            continue;
        }
        for (uint32_t c = 0; c < PADCount(); ++c) {
            if (!EightViewPads::PressedA(c)) {
                continue;
            }
            bool onPort = false;
            for (uint32_t p = 0; p < PAD_MAX_CONTROLLERS; ++p) {
                onPort |= PortPadIndex(p) == static_cast<int32_t>(c);
            }
            if (onPort) {
                continue; // (numbered spares: EightViewRouteRead)
            }
            PADSetPortForIndex(c, j);
            if (j < kNativeLocals) {
                PAD_HLE_MaskAButton(j, 5);
            }
            RT_LOGF("eight-view", "pads: controller %u (no number) pressed A; it takes over player %u%c", c + 1, j + 1, 10);
            return;
        }
    }
}
} // namespace

void EightViewMenuTitlePress() {
    constexpr uint32_t kPageIdTitle = 0x57;
    LogPlayerPorts();
    SpareWithoutNumberTakesOver();
    static bool s_onTitle = false;
    static uint32_t s_wait = 0; // updates left for the game to take a moved controller's press
    const uint32_t top = mkw::SectionMgr::Get().Section().TopPage();
    const bool onTitle = IsGuestPointer(top) && Memory::Read32(top + 4) == kPageIdTitle;
    const bool entered = onTitle && !s_onTitle;
    s_onTitle = onTitle;
    g_titleUp = onTitle; // EightViewRouteRead: a press on the title screen goes to port 1
    if (entered) {
        g_titleIgnore = 2;
        g_titleTaken = false;
    }
    if (PAD_HLE_TestPadsActive()) {
        return;
    }
    if (!onTitle) {
        s_wait = 0;
        return;
    }
    if (s_wait > 0) {
        --s_wait;
    }
    for (uint32_t c = 0; c < PADCount(); ++c) {
        // (A already down as the title came up: not a press)
        const bool pressed = EightViewPads::PressedA(c) && !entered;
        if (!pressed || s_wait > 0 || g_titleTaken) {
            continue;
        }
        bool onPort = false;
        for (uint32_t p = 0; p < kNativeLocals; ++p) {
            onPort |= PortPadIndex(p) == static_cast<int32_t>(c);
        }
        for (uint32_t p = kNativeLocals; p < PAD_MAX_CONTROLLERS; ++p) {
            onPort |= PortPadIndex(p) == static_cast<int32_t>(c);
        }
        if (onPort) {
            continue; // EightViewRouteRead moved it to port 1 already
        }
        const uint32_t port = 0; // player 1 (a swap: port 1's controller goes to the lowest free port)
        PADSetPortForIndex(c, port);
        PAD_HLE_MaskAButton(port, 5);
        g_titleTaken = true;
        s_wait = 30;
        RT_LOGF("eight-view", "menu: controller %u pressed A on the title screen; on port %u to start%c", c + 1, port + 1, 10);
    }
}

// Pages::RegisteredPads::AfterControlUpdate(page) (USA 0x805DE978): players 5-N's boxes show their
// pad (a GameCube controller while one is there) and light up when it presses A.
void TestJumpFromConfirmPads(CpuContext* ctx); // below
void ConfirmPadsBackToJoin();                    // below
void TestJumpFromCharacterSelect(CpuContext* ctx, uint32_t page); // below
// The join sound's note in a 5-8 player game: the game writes the sound's variable 0 = the player
// index (0-3, a semitone each, player 5-8 then +1..+4 from here before); every join instead takes the
// next note of MenuNotePattern (eight_view_menu.cpp) by the order of joining on this page, as the select
// pages' pick sound does (menu_team_select.part.h). The sound transposes itself by VAR0 - 3, so VAR0 =
// the pattern's step keeps player 1's own note first.
namespace {
void JoinSoundNote(CpuContext* ctx, uint32_t player) {
    const uint32_t handle = MKW_GADDR(809C282C); // the menu sound player's SoundHandle
    const uint32_t sound = Memory::Read32(handle);
    if (!IsGuestPointer(sound) || Memory::Read32(sound + 0x90) != 32) {
        return; // (it didn't start)
    }
    const uint32_t step = g_connect.joinNotes++;
    const CpuContext saved = *ctx;
    ctx->gpr[3] = handle;
    ctx->gpr[4] = static_cast<uint32_t>(static_cast<int32_t>(MenuNote(step))); // value
    ctx->gpr[5] = 0;                                                          // variable 0
    MKW_GUEST_FUNC(80717C48)(ctx); // Audio::Manager::WriteSeqVariable
    *ctx = saved;
    RT_LOGF("eight-view", "menu: player %u joins %u. on the page: note %+d (%s)%c", player + 1, step + 1, MenuNote(step),
            MenuNotePattern().name, 10);
}
} // namespace

void FrameCaptureNamed(const char* name); // frame_capture.cpp
namespace {
// MKW_MENU_BOOT=connect with MKW_CAPTURE_DIR (B32's check, case MBCONFIRM): the join page once all but two have joined,
// then the confirm page a second after it is up.
void ConnectPageCaptures() {
    static const bool s_on = [] {
        const char* boot = EnvSwitches::Get("MKW_MENU_BOOT");
        const char* dir = EnvSwitches::Get("MKW_CAPTURE_DIR");
        return boot != nullptr && std::strcmp(boot, "connect") == 0 && dir != nullptr && *dir != 0;
    }();
    static uint32_t s_step = 0, s_frames = 0;
    if (!s_on || s_step >= 3) {
        return;
    }
    if (s_step == 0 && g_connect.extras < 2) {
        s_step = 1; // (2-4 players: the confirm page only)
    }
    uint32_t joined = 0;
    for (uint32_t i = 0; i < g_connect.extras; ++i) {
        joined += g_connect.joined[i] ? 1u : 0u;
    }
    if (s_step == 0 && joined + 2 >= g_connect.extras) {
        if (++s_frames == 20) {
            FrameCaptureNamed("connect-join");
            s_step = 1;
            s_frames = 0;
        }
        return;
    }
    const uint32_t confirm = mkw::SectionMgr::Get().Section().Page(mkw::page::kConfirmPads);
    if (s_step >= 1 && IsGuestPointer(confirm) && Memory::Read32(confirm + kPageState) == 4 && ++s_frames == 60) {
        FrameCaptureNamed("connect-confirm");
        s_step = 2;
    } else if (s_step == 2 && s_frames >= 90) {
        RT_LOGF("eight-view", "menu: confirm page captured (%u of %u extra players joined)%c", joined, g_connect.extras, 10);
        s_step = 3;
    }
}
} // namespace

extern "C" void RegisteredPads_AfterControlUpdate_80603258(CpuContext* ctx) {
    const uint32_t page = ctx->gpr[3];
    MKW_GUEST_NEXT(80603258)(ctx);
    ConnectPageCaptures();
    TestJumpFromConfirmPads(ctx);
    ConfirmPadsBackToJoin();
    if (page != g_connect.page || g_connect.portPlayers == 0) {
        return;
    }
    g_connect.routeReads = 2; // EightViewRouteRead joins in the next pad reads
    PressOrderJoin();
    if (g_connect.extras == 0) {
        return; // a 2-4 player game: nothing more
    }
    const CpuContext saved = *ctx;
    for (uint32_t i = 0; i < g_connect.extras; ++i) {
        PADStatus status{};
        PAD_HLE_ExtraStatus(i, &status);
        const bool there = EightViewPads::Present(i); // the one "pad present" rule (eight_view_pads.h)
        const bool a = there && (status.button & PAD_BUTTON_A) != 0;
        const uint32_t box = g_connect.box[i];
        // A joined player whose pad goes away keeps their place: the game's reconnect window waits for
        // the pad, as for players 1-4 (eight_view_picks.cpp, MenuLockAfterInputUpdate). Before, they
        // had to join again, and the next controller to press A took their place.
        const bool joining = g_connect.claimed[i] && !g_connect.joined[i];
        if (joining) {
            g_connect.joined[i] = true;
            g_extrasRegistered[i] = true;
            g_connect.claimed[i] = false;
        }
        // As for players 1-4, a box stays empty until its player has pressed A: only then does it
        // show the controller (and its grid icon).
        const uint32_t shown = g_connect.joined[i] ? EightViewPads::ControllerId(i) : 0u;
        if (there != g_connect.there[i] || Memory::Read32(box + 376) != shown) {
            g_connect.there[i] = there;
            ctx->gpr[3] = box;
            ctx->gpr[4] = shown;
            MKW_GUEST_FUNC(80601564)(ctx); // PadControl::SetPadID
        }
        if (joining) {
            ctx->gpr[3] = box;
            MKW_GUEST_FUNC(8060156C)(ctx); // PadControl::RegisterPad
            // The join sound (SE_UI_CTRL_ON, a sequence transposed by its variable 0). Player -1 (no Wii
            // Remote speaker; the game's table has 4), then the note by the order of joining, as for
            // players 1-4 (JoinSoundNote, menu_team_select.part.h; scratchpad study_join_sound.md).
            ctx->gpr[3] = page;
            ctx->gpr[4] = 32;
            ctx->gpr[5] = 0xFFFFFFFFu;
            MKW_GUEST_FUNC(80602CF8)(ctx); // Page::PlaySound
            if (ctx->gpr[3] == 1) {
                JoinSoundNote(ctx, kNativeLocals + i);
            }
            RT_LOGF("eight-view", "menu: player %u joined (pad %u)%c", 5 + i, 5 + i, 10);
        }
        g_connect.aHeld[i] = a;
    }
    *ctx = saved;
}
REGISTER_NATIVE_WRAPPER_AS(0x80603258, RegisteredPads_AfterControlUpdate_80603258,
                           "RegisteredPads_AfterControlUpdate_80603258");

// Pages::RegisterPad::OnActivate(page) (USA 0x805DF2B0): players 5-N's joining starts over. (The game
// keeps players 1-4's controller ids here; only the title screen and ConfirmPads' Reset clear them.)
namespace {
bool g_testJumped = false; // MKW_TEST_JUMP_PAGE went on without players 5-8 joining
uint32_t g_testJumpPage = 0; // ... to this page, once the connect page is up
bool g_testJumpFromRegister = false;
} // namespace
// The test jump from ConfirmPads (page 100) too: with controllers plugged in, the game fills players
// 1-4's slots itself and goes on to ConfirmPads, past RegisterPad.
void TestJumpFromConfirmPads(CpuContext* ctx) {
    // ConfirmPads (page 100) up: "press OK" the way its OK button does (Page::EndState: next state 0,
    // no delay), and the game goes on to the character select by itself; MKW_TEST_JUMP_PAGE=129 then
    // goes on from there (CharacterSelect_AfterControlUpdate).
    (void)ctx;
    if (g_testJumpPage == 0 || PAD_HLE_TestPadsActive()) { // (MKW_TEST_PADS presses OK itself)
        return;
    }
    const uint32_t confirm = mkw::SectionMgr::Get().Section().Page(mkw::page::kConfirmPads);
    if (!IsGuestPointer(confirm) || Memory::Read32(confirm + kPageState) != 4 || Memory::Read8(confirm + 12) != 0) {
        return;
    }
    Memory::Write32(confirm + 16, 0);
    Memory::WriteFloat32(confirm + 24, 0.0f);
    Memory::Write8(confirm + 12, 1);
    RT_LOGF("eight-view", "test: OK on the confirm page%c", 10);
    if (g_testJumpPage == 107) {
        g_testJumpPage = 0;
    }
}

// MKW_TEST_JUMP_PAGE past the character select (e.g. 129): from it, once it's up.
void TestJumpFromCharacterSelect(CpuContext* ctx, uint32_t page) {
    static uint32_t s_frames = 0;
    if (g_testJumpPage == 0 || g_testJumpPage == 107 || ++s_frames < 30) {
        return;
    }
    const CpuContext saved = *ctx;
    ctx->gpr[3] = page;
    ctx->gpr[4] = g_testJumpPage;
    ctx->fpr[1].d = 0.0;
    MKW_GUEST_NEXT(8083761C)(ctx); // Menu::LoadNextPageWithDelayById
    *ctx = saved;
    RT_LOGF("eight-view", "test: on from the character select to page %u%c", g_testJumpPage, 10);
    g_testJumpPage = 0;
}
extern "C" void RegisterPad_OnActivate_80603b90(CpuContext* ctx) {
    const uint32_t page = ctx->gpr[3];
    g_connect.prompted = 0xFFFFFFFFu;
    MKW_GUEST_NEXT(80603B90)(ctx);
    // Test switch MKW_TEST_JUMP_PAGE=<page id> (with MKW_TEST_MENU_PLAYERS and MKW_BOOT_SECTION):
    // straight on to that page of the section, to look at it without controllers.
    static const uint32_t s_jump = [] {
        const char* v = EnvSwitches::Get("MKW_TEST_JUMP_PAGE");
        return v != nullptr ? static_cast<uint32_t>(std::strtoul(v, nullptr, 10)) : 0u;
    }();
    static bool s_jumped = false;
    if (s_jump != 0 && !s_jumped) {
        s_jumped = true;
        const uint32_t target = mkw::SectionMgr::Get().Section().Page(s_jump);
        if (IsGuestPointer(target)) {
            g_testJumpPage = s_jump; // once the page is up (RegisterPad_AfterControlUpdate)
            g_testJumped = true;     // (the wait for players 5-8 to press A would hold it)
        } else {
            RT_LOGF("eight-view", "test: page %u is not in this section%c", s_jump, 10);
        }
    }
}
REGISTER_NATIVE_WRAPPER_AS(0x80603B90, RegisterPad_OnActivate_80603b90, "RegisterPad_OnActivate_80603b90");

// SectionPad::ResetAllPads(sectionPad) (USA 0x805EBC8C): every controller id cleared (the title screen,
// ConfirmPads' Reset): players 5-8 have to join again too.
extern "C" void SectionPad_ResetAllPads_8061bcc8(CpuContext* ctx) {
    EightViewPicksReset("every pad reset"); // their picks too, as the players may be other people now
    g_extrasRegistered = {};
    g_connect.joined = {};
    g_connect.claimed = {};
    if (!PAD_HLE_TestPadsActive()) {
        PADForgetLeftControllers(); // a gone controller's number isn't kept for it any more (controller rules)
    }
    MKW_GUEST_NEXT(8061BCC8)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x8061BCC8, SectionPad_ResetAllPads_8061bcc8, "SectionPad_ResetAllPads_8061bcc8");

// Pages::RegisterPad::OnInit(page) (USA 0x805DF0C4): remembers the connect page of a 5-8 player game.
// (The Wii Remote pairing panel stays: the 8 boxes fit on the left.)
namespace {
constexpr uint32_t kPaneFlags = 0xBB; // nw4r::lyt::Pane: bit 0 visible
uint32_t g_registerPadPage = 0;
} // namespace

extern "C" void RegisterPad_OnInit_806039a4(CpuContext* ctx) {
    const uint32_t page = ctx->gpr[3];
    MKW_GUEST_NEXT(806039A4)(ctx);
    g_registerPadPage = ExtraPlayers() > 0 ? page : 0;
}
REGISTER_NATIVE_WRAPPER_AS(0x806039A4, RegisterPad_OnInit_806039a4, "RegisterPad_OnInit_806039a4");

// For eight_view_picks.cpp's menu reconnect screen: whether player 5+i has joined (and so is waited
// for when their pad goes away).
bool EightViewMenuExtraJoined(uint32_t i) {
    return i < kExtraLocals && g_extrasRegistered[i];
}

// Coming back to the connect screen (from the player-count page) with players 1-4's controllers still
// registered, the game skips the join screen and shows ConfirmPads ("Continue / Revise") at once, even
// with a player 5-N not joined: OK then waited without a word, which looked stuck (user playtest, Dec 5
// 2026). So while a player 5-N is missing, ConfirmPads goes on to the join screen (page 98, RegisterPad)
// as its Revise button does, but keeping every controller already in (Revise clears them all in
// ConfirmPads::OnDeactivate when the next page is 98). The join screen then asks for the missing
// player ("Press the A Button on the eighth player's controller") and comes back here once all are in.
namespace {
constexpr uint32_t kConfirmPadsNextPage = 3264; // Pages::ConfirmPads: the page it goes on to
constexpr uint32_t kRegisterPadPage = 98;
bool g_confirmKeepsPads = false; // the next ConfirmPads::OnDeactivate keeps the controllers
} // namespace
void ConfirmPadsBackToJoin() {
    if (g_connect.extras == 0 || PAD_HLE_TestPadsActive()) {
        return;
    }
    bool all = true;
    for (uint32_t i = 0; i < g_connect.extras; ++i) {
        all &= g_connect.joined[i];
    }
    if (all) {
        return;
    }
    const uint32_t confirm = mkw::SectionMgr::Get().Section().Page(mkw::page::kConfirmPads);
    if (!IsGuestPointer(confirm) || Memory::Read32(confirm + kPageState) != 4 || Memory::Read8(confirm + kPageEndRequested) != 0) {
        return;
    }
    Memory::Write32(confirm + kPageNextState, 1); // as Revise: Page::EndState(1, no delay)
    Memory::WriteFloat32(confirm + kPageEndDelay, 0.0f);
    Memory::Write8(confirm + kPageEndRequested, 1);
    Memory::Write32(confirm + kConfirmPadsNextPage, kRegisterPadPage);
    g_confirmKeepsPads = true;
    uint32_t waiting = 0;
    while (waiting < g_connect.extras && g_connect.joined[waiting]) {
        ++waiting;
    }
    RT_LOGF("eight-view", "menu: player %u hasn't joined; back to the join screen (controllers kept)%c", 5 + waiting, 10);
}

// Pages::RegisteredPads::OnActivate (USA 0x805DE7FC) picks the next page itself: ConfirmPads (100)
// when players 1-4's slots all hold a controller, else the join screen (98), through Page::AddPageLayer
// (vtable +36). With a player 5-N missing it now picks the join screen straight away, so ConfirmPads
// doesn't flash up first (user playtest of build #14, Dec 5 2026). ConfirmPadsBackToJoin above stays for
// any other way onto ConfirmPads.
namespace {
bool g_registeredPadsActivating = false;
bool ExtrasMissing() {
    for (uint32_t i = 0; i < g_connect.extras; ++i) {
        if (!g_connect.joined[i]) {
            return true;
        }
    }
    return false;
}
} // namespace
extern "C" void RegisteredPads_OnActivate_806030dc(CpuContext* ctx) {
    g_registeredPadsActivating = ctx->gpr[3] == g_connect.page && g_connect.extras > 0 && !PAD_HLE_TestPadsActive();
    MKW_GUEST_NEXT(806030DC)(ctx);
    g_registeredPadsActivating = false;
}
REGISTER_NATIVE_WRAPPER_AS(0x806030DC, RegisteredPads_OnActivate_806030dc, "RegisteredPads_OnActivate_806030dc");

// Page::AddPageLayer(page, pageId, animation) (USA 0x805DDCD0).
extern "C" void Page_AddPageLayer_806025b0(CpuContext* ctx) {
    if (g_registeredPadsActivating && ctx->gpr[4] == mkw::page::kConfirmPads && ExtrasMissing()) {
        ctx->gpr[4] = kRegisterPadPage;
        RT_LOGF("eight-view", "menu: a player 5-%u hasn't joined; the join screen instead of Continue/Revise%c",
                kNativeLocals + g_connect.extras, 10);
    }
    MKW_GUEST_NEXT(806025B0)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x806025B0, Page_AddPageLayer_806025b0, "Page_AddPageLayer_806025b0");

// Pages::ConfirmPads::OnDeactivate (USA 0x805E0904): clears every controller when going on to the join
// screen (Revise); not when ConfirmPadsBackToJoin sent it there.
extern "C" void ConfirmPads_OnDeactivate_806051e4(CpuContext* ctx) {
    if (g_confirmKeepsPads) {
        g_confirmKeepsPads = false;
        return;
    }
    MKW_GUEST_NEXT(806051E4)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x806051E4, ConfirmPads_OnDeactivate_806051e4, "ConfirmPads_OnDeactivate_806051e4");

// Pages::ConfirmPads' OK button handler (USA 0x805E0980; names.tsv has OK and Reset swapped, checked
// against the page's handler table: 0x805E0924 is Reset, which clears every pad and asks again). The
// game goes straight to OK / Reset when players 1-4's controllers are still registered from before
// (vanilla keeps them until the title screen). Players 5-N join there too, by pressing A, and OK waits.
extern "C" void ConfirmPads_OnOkButtonClick_80605260(CpuContext* ctx) {
    bool all = true;
    for (uint32_t i = 0; i < g_connect.extras; ++i) {
        all &= g_connect.joined[i];
    }
    if (!all && IsGuestPointer(g_connect.page)) {
        RT_LOGF("eight-view", "menu: OK waits for players 5-%u to press A%c", kNativeLocals + g_connect.extras, 10);
        return;
    }
    MKW_GUEST_NEXT(80605260)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x80605260, ConfirmPads_OnOkButtonClick_80605260, "ConfirmPads_OnOkButtonClick_80605260");

// Pages::RegisterPad::AfterControlUpdate(page) (USA 0x805DF2C4): it moves on (Page::EndState with
// next state 0) once players 1-4's slots are filled; with players 5-N not all in yet, that is held
// back until they are.
extern "C" void RegisterPad_AfterControlUpdate_80603ba4(CpuContext* ctx) {
    const uint32_t page = ctx->gpr[3];
    const uint8_t requested = Memory::Read8(page + kPageEndRequested);
    const uint32_t next = Memory::Read32(page + kPageNextState);
    const uint32_t delay = Memory::Read32(page + kPageEndDelay);
    MKW_GUEST_NEXT(80603BA4)(ctx);
    if (g_testJumpPage == 107 && !PAD_HLE_TestPadsActive() && !g_testJumpFromRegister &&
        Memory::Read32(page + kPageState) == 4) {
        const CpuContext saved = *ctx;
        ctx->gpr[3] = page;
        ctx->gpr[4] = g_testJumpPage;
        ctx->fpr[1].d = 0.0;
        MKW_GUEST_NEXT(8083761C)(ctx); // Menu::LoadNextPageWithDelayById
        *ctx = saved;
        RT_LOGF("eight-view", "test: jumped to page %u%c", g_testJumpPage, 10);
        g_testJumpFromRegister = true; // (once; ConfirmPads may still come, see TestJumpFromConfirmPads)
        return;
    }
    if (g_testJumped || g_connect.extras == 0 || !IsGuestPointer(g_connect.page) || Memory::Read32(page + kPageState) != 4) {
        return;
    }
    bool all = true;
    for (uint32_t i = 0; i < g_connect.extras; ++i) {
        all &= g_connect.joined[i];
    }
    if (!all && requested == 0 && Memory::Read8(page + kPageEndRequested) != 0 &&
        Memory::Read32(page + kPageNextState) == 0) {
        Memory::Write8(page + kPageEndRequested, requested);
        Memory::Write32(page + kPageNextState, next);
        Memory::Write32(page + kPageEndDelay, delay);
        // The instruction line, as the game's for players 2-4 (message 2502 + player): "Press the A
        // Button on the fifth player's controller."
        uint32_t waiting = 0;
        while (waiting < g_connect.extras && g_connect.joined[waiting]) {
            ++waiting;
        }
        // Set when it changes (the game clears the line when player 4 joins, before this runs).
        if (waiting != g_connect.prompted) {
            g_connect.prompted = waiting;
            char line[96];
            std::snprintf(line, sizeof(line), "Press the A Button on the %s player's controller.", Ordinal(5 + waiting));
            const CpuContext saved = *ctx;
            const uint32_t control = page + kRegisterPadInstruction;
            // A positive index (EightViewCustomMessage), as the drift buttons (round 8): the instruction text
            // pane takes the negative custom index as "not found" and stayed blank.
            const uint32_t message = EightViewCustomMessage(kInstructionStyleMessage, line);
            ctx->gpr[3] = control;
            ctx->gpr[4] = message;
            ctx->gpr[5] = 0;
            MKW_GUEST_FUNC(807E9A38)(ctx); // CtrlMenuInstructionText::SetMessage, as the game's own
            *ctx = saved;
            RT_LOGF("eight-view", "menu: instruction line for player %u (message %08X)%c", 5 + waiting, message, 10);
        }
        static bool s_logged = false;
        if (!s_logged) {
            s_logged = true;
            RT_LOGF("eight-view", "menu: players 1-4 are in; waiting for players 5-%u%c", kNativeLocals + g_connect.extras, 10);
        }
    }
}
REGISTER_NATIVE_WRAPPER_AS(0x80603BA4, RegisterPad_AfterControlUpdate_80603ba4, "RegisterPad_AfterControlUpdate_80603ba4");
