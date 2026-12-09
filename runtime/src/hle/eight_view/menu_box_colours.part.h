// Part of eight_view_menu.cpp: colours of players 5-8's boxes.
// Included once from eight_view_menu.cpp, in order, so it is compiled in that file (one translation
// unit, as before the split on Dec 3, 2026). Not a standalone header: don't include it anywhere else.
// Shared state and helpers are in eight_view_menu.cpp above the includes.

// ---- Colours of players 5-8's boxes ----------------------------------------------------------------
// A box's player colour comes from its "color_change" animation, which has players 1-4's colours
// only (and white for the reconnect window of the extra slot), so players 5-8's boxes are loaded
// with 1-4's and recoloured each time they're drawn (the animation is applied just before, in
// LayoutUIControl::Draw), as the results rows are. Which colours are player colours is learned once
// from the connect screen: those that differ between player 1's and player 2's box. The same map
// recolours the reconnect window (same layout, common_w055_message_connect) when a pad 5-8 holds it.
int32_t EightViewBorrowedSlotPad(); // eight_view_mode.cpp: the pad 5-8 (0-3) in SectionPad slot 4, or -1
namespace {
constexpr uint32_t kCtrlRootPane = 0xBC;   // LayoutUIControl: root nw4r::lyt::Pane
constexpr uint32_t kPaneMaterial = 0x28;   // nw4r::lyt::Pane: Material*
constexpr uint32_t kMatTevColours = 0x10;  // Material: 3 x GXColorS10 (s16 RGBA)
constexpr uint32_t kMatKColours = 0x28;    // 4 x GXColor (u8 RGBA)
constexpr uint32_t kPadControlPlayer = 372;

struct ColourSpot {
    uint32_t pane;   // index in the pane tree
    uint8_t kind;    // 0 material TEV colour (s16), 1 material K colour (u8), 2 vertex colour (u8)
    uint8_t index;
    int rgb[3];      // player 1's colour there
};
std::vector<ColourSpot> g_colourMap;
size_t g_colourMapPanes = 0;

uint32_t SpotAddress(uint32_t pane, uint8_t kind, uint8_t index) {
    if (kind == 2) {
        const uint32_t vtx = EightViewVtxColourOffset(pane);
        return vtx != 0 ? pane + vtx + index * 4u : 0u;
    }
    const uint32_t mat = Memory::Read32(pane + kPaneMaterial);
    if (!IsGuestPointer(mat)) {
        return 0;
    }
    return kind == 0 ? mat + kMatTevColours + index * 8u : mat + kMatKColours + index * 4u;
}

int ReadComponent(uint32_t addr, uint8_t kind, uint32_t k) {
    return kind == 0 ? std::clamp(static_cast<int>(static_cast<int16_t>(Memory::Read16(addr + k * 2))), 0, 255)
                     : static_cast<int>(Memory::Read8(addr + k));
}

void WriteComponent(uint32_t addr, uint8_t kind, uint32_t k, int v) {
    v = std::clamp(v, 0, 255);
    if (kind == 0) {
        Memory::Write16(addr + k * 2, static_cast<uint16_t>(v));
    } else {
        Memory::Write8(addr + k, static_cast<uint8_t>(v));
    }
}

// The player-colour spots, from player 1's and 2's boxes on the connect screen.
void LearnColourMap(uint32_t one, uint32_t two) {
    std::vector<uint32_t> a, b;
    EightViewCollectPanes(Memory::Read32(one + kCtrlRootPane), a);
    EightViewCollectPanes(Memory::Read32(two + kCtrlRootPane), b);
    if (a.empty() || a.size() != b.size()) {
        return;
    }
    g_colourMap.clear();
    for (uint32_t i = 0; i < a.size(); ++i) {
        for (uint8_t kind = 0; kind < 3; ++kind) {
            const uint8_t count = kind == 0 ? 3 : 4;
            for (uint8_t c = 0; c < count; ++c) {
                const uint32_t pa = SpotAddress(a[i], kind, c);
                const uint32_t pb = SpotAddress(b[i], kind, c);
                if (pa == 0 || pb == 0 || pa == pb) {
                    continue;
                }
                ColourSpot spot{i, kind, c, {}};
                bool differs = false;
                for (uint32_t k = 0; k < 3; ++k) {
                    spot.rgb[k] = ReadComponent(pa, kind, k);
                    differs |= spot.rgb[k] != ReadComponent(pb, kind, k);
                }
                if (differs) {
                    g_colourMap.push_back(spot);
                }
            }
        }
    }
    g_colourMapPanes = a.size();
    RT_LOGF("eight-view", "menu: %u player-colour spots in a connect box%c", static_cast<uint32_t>(g_colourMap.size()), 10);
}

// Gives a box (connect box or reconnect window) player 5+slot's colour. ownShade: keep the box's
// own shade of the colour (a connect box, loaded in a player 1-4 colour); else player 1's colour
// is the base (the reconnect window, which is white), scaled by how bright the window has each spot
// now: the game draws a missing pad's window darker and lights it once the pad is back, and writing
// the full colour every draw showed player 5-8's window lit while their pad was still gone (user
// playtest, Dec 5, 2026).
void RecolourBox(uint32_t box, int slot, bool ownShade) {
    std::vector<uint32_t> panes;
    EightViewCollectPanes(Memory::Read32(box + kCtrlRootPane), panes);
    if (panes.size() != g_colourMapPanes) {
        return;
    }
    int16_t colourA[4], colourB[4];
    EightViewSlotColours(kNativeLocals + static_cast<uint32_t>(slot), colourA, colourB);
    const bool dark = std::max({colourA[0], colourA[1], colourA[2]}) < 80;
    constexpr float kOutlineFrom = 0.6f; // spots at least this bright in the box's own shade
    for (const ColourSpot& spot : g_colourMap) {
        const uint32_t addr = SpotAddress(panes[spot.pane], spot.kind, spot.index);
        if (addr == 0) {
            continue;
        }
        float rgb[3];
        float bright = 1.0f;
        if (!ownShade) {
            // The white window's spot now: 255 lit, less while dimmed.
            int now = 0;
            for (uint32_t k = 0; k < 3; ++k) {
                now = std::max(now, ReadComponent(addr, spot.kind, k));
            }
            bright = static_cast<float>(now) / 255.0f;
        }
        for (uint32_t k = 0; k < 3; ++k) {
            rgb[k] = static_cast<float>(ownShade ? ReadComponent(addr, spot.kind, k) : spot.rgb[k]);
        }
        // A dark player colour (12, black) would vanish on the screen's black: the box's bright parts
        // (its rim and glow) are drawn light grey instead, a light outline around a black box.
        const float spotV = std::max({rgb[0], rgb[1], rgb[2]}) / 255.0f;
        EightViewRetint(rgb[0], rgb[1], rgb[2], slot);
        if (dark && spotV >= kOutlineFrom) {
            rgb[0] = rgb[1] = spotV * 215.0f;
            rgb[2] = spotV * 225.0f;
        }
        for (uint32_t k = 0; k < 3; ++k) {
            rgb[k] *= bright;
        }
        for (uint32_t k = 0; k < 3; ++k) {
            WriteComponent(addr, spot.kind, k, static_cast<int>(rgb[k] + 0.5f));
        }
    }
}
} // namespace

int32_t ConnectBoxPlayerOf(uint32_t control); // below
void PointSlot4AtGridFor(int32_t player);        // below
void EightViewMenuBeforeLayoutDraw(uint32_t control) {
    if (!IsGuestPointer(control)) {
        return;
    }

    if (g_connect.extras != 0 && IsGuestPointer(g_connect.page)) {
        for (uint32_t i = 0; i < g_connect.extras; ++i) {
            if (g_connect.box[i] == control) {
                if (g_colourMap.empty()) {
                    const uint32_t one = g_connect.page + kRegisteredBoxes;
                    LearnColourMap(one, one + kPadControlSize);
                }
                RecolourBox(control, static_cast<int>(i), true);
                return;
            }
        }
        for (uint32_t i = 0; i < g_connect.spares; ++i) {
            if (g_connect.spare[i] == control) { // players 9-12: colour slots 8-11
                if (g_colourMap.empty()) {
                    const uint32_t one = g_connect.page + kRegisteredBoxes;
                    LearnColourMap(one, one + kPadControlSize);
                }
                RecolourBox(control, static_cast<int>(kExtraLocals + i), true);
                return;
            }
        }
    }
    // The reconnect window of SectionPad slot 4 (a PadControl with player index 4): only a pad 5-8
    // borrowing the slot brings it up. It keeps that player's colour until it is gone: the slot goes
    // back when the pad has been back a moment, while the window may still be up (waiting for A, or
    // closing), and it turned player 1's yellow then (user playtest, Dec 5, 2026).
    static int32_t s_lastPad = -1;
    if (g_padControlVtable != 0 && !g_colourMap.empty() && Memory::Read32(control) == g_padControlVtable &&
        Memory::Read32(control + kPadControlPlayer) == EightViewPads::kBorrowedSlot) {
        const int32_t holder = EightViewBorrowedSlotPad();
        if (holder >= 0 && holder < static_cast<int32_t>(kExtraLocals)) {
            s_lastPad = holder;
        }
        if (s_lastPad >= 0) {
            RecolourBox(control, s_lastPad, false);
        }
    }
}
