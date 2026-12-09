// Part of eight_view_mode.cpp: 3D audio listeners and the sound budget.
// Included once from eight_view_mode.cpp, in order, so it is compiled in that file (one translation
// unit, as before the split on Dec 3, 2026). Not a standalone header: don't include it anywhere else.
// Shared state and helpers are in eight_view_mode.cpp above the includes.

// ---- 3D audio listeners for screens 4-7 --------------------------------------------------------
// The race audio puts one nw4r::snd::Sound3DListener at each screen's camera
// (Audio::RaceMgr::UpdatePlayerMatrix, USA 0x807096F4), in a fixed array of four in the sound
// manager (+0x6E4, 88 bytes each, linked into the nw4r Sound3DManager at +0x6BC). The game's 3D
// engine (Audio::Engine3D::UpdateAmbientParam, USA 0x806F296C) walks that list with no bound and
// gives each listener one of a sound's four voice outputs, so the list must never hold more than four.
//
// So four more listeners per bank follow cameras 4-7 (and 8-11 with 12 screens), kept outside the list:
// UpdatePlayerMatrix runs once more per bank with the camera array shifted to the bank's first camera
// and the sound manager pointer aimed at that bank's shadow block, whose listener array is the bank's
// four (RaceMgr's own per-screen arrays are saved and restored around it). The extra listeners are then heard through the mixing hook below
// (Audio_Engine3D_UpdateAmbientParam), which runs the engine once per group of four listeners and
// folds the eight results into left and right.
namespace {
const uint32_t kSoundMgrPtr = MKW_GADDR(809C2898);
const uint32_t kRaceCameraMgrPtr = MKW_GADDR(809C19B8); // +0x18: camera array, one per screen
constexpr uint32_t kSoundListeners = 0x6E4;
constexpr uint32_t kSound3DManager = 0x6BC; // nw4r::snd::Sound3DManager: +0xC count, +0x10 list sentinel
constexpr uint32_t kSoundMgrParam = 0x8BC;  // a float UpdatePlayerMatrix reads from the sound manager
// The "shadow" sound manager the global pointer is aimed at while the second pass runs: a block of
// the manager's full size up to that float, zero-filled, with the extra listeners at +0x6E4 and the
// float copied in. (It used to be a 0x1E0-byte block for the listeners and the float only, with the
// shadow address 0x6E4 bytes before it: any other field the game read through the pointer then came
// from a neighbouring heap block. Now it reads zero from memory of our own; audit A4.)
constexpr uint32_t kShadowSoundMgrSize = kSoundMgrParam + 4;
constexpr uint32_t kListenerSize = 88;
constexpr uint32_t kListenerLink = 80; // ut::Link: +0 next, +4 prev
// Audio::RaceMgr's screen count, listener data and positions: mkw::audio::RaceMgr (mkw/guest_types.h).
constexpr uint32_t kCameraArray = 0x18;

uint32_t g_audioRaceMgr = 0;
std::array<uint32_t, kExtraBanks> g_shadowSoundMgrs{}; // bank b + 1's shadow sound manager
bool g_extraListenersReady = false;
uint32_t g_extraListeners = 0; // how many of the shadow listeners follow a camera (screens 4.., 0 = none)
constexpr uint32_t kExtraListenerSlots = kMaxScreens - kNativeLocals;
std::array<uint32_t, kExtraListenerSlots * 3> g_extraPositions{};  // the shadow listeners' camera positions

// Extra listener i (screen 4 + i): its bank's shadow manager, the bank's slot.
uint32_t ExtraListener(uint32_t i) {
    return g_shadowSoundMgrs[i / kBankSize] + kSoundListeners + (i % kBankSize) * kListenerSize;
}
// A shadow sound manager has the game's 4 listener slots: one bank.
static_assert(kBankSize <= kNativeLocals, "the shadow sound manager has a listener slot per screen of its bank");

// Called right after Audio::RaceMgr::__ct, while the race heap takes allocations normally (not
// from the per-frame update, where the game's heap refuses them).
void AllocateExtraListeners(CpuContext* ctx, uint32_t raceMgr) {
    g_audioRaceMgr = 0;
    g_shadowSoundMgrs = {};
    g_extraListenersReady = false;
    if (!g_state.active || g_state.screens <= kNativeLocals) {
        return;
    }
    for (uint32_t b = 0; b < kExtraBanks && (b + 1) * kBankSize < g_state.screens; ++b) {
        const SavedRegs regs = SaveRegisters(ctx);
        ctx->gpr[3] = kShadowSoundMgrSize;
        MKW_GUEST_FUNC(80229DCC)(ctx); // operator new
        const uint32_t block = ctx->gpr[3];
        RestoreRegisters(ctx, regs);
        if (!IsGuestPointer(block)) {
            RT_LOGF("eight-view", "audio: could not allocate the extra listeners%c", 10);
            g_shadowSoundMgrs = {};
            return;
        }
        for (uint32_t off = 0; off < kShadowSoundMgrSize; off += 4) {
            Memory::Write32(block + off, 0);
        }
        g_shadowSoundMgrs[b] = block;
    }
    g_audioRaceMgr = raceMgr;
}

// Distance squared from a listener to a world position: the listener holds its camera's view matrix.
float ListenerDistanceSq(uint32_t listener, float x, float y, float z) {
    float d = 0.0f;
    for (uint32_t row = 0; row < 3; ++row) {
        const uint32_t m = listener + row * 16;
        const float v = Memory::ReadFloat32(m) * x + Memory::ReadFloat32(m + 4) * y + Memory::ReadFloat32(m + 8) * z +
                        Memory::ReadFloat32(m + 12);
        d += v * v;
    }
    return d;
}
} // namespace

// Audio::RaceMgr::UpdatePlayerMatrix(raceMgr).
// The finish voice's conditions for each racer (PlayGoalVoice, USA 0x808608BC: CharacterActor +1791 != 0,
// +1788 == 0, +1786 != 0, +1785 == 0, kart status +0xC without 0x80000 / 0x8000000; the finish timer in
// CharacterActor::Update also needs kart status +0x8 bit 0x1 and +1748 past 120), logged when the racer
// finishes and 150 frames later (racers 5-8 had no finish line; Dec 1, 2026 playtest).
void LogFinishVoices() {
    static std::array<int32_t, kMaxLocals> s_after = FilledArray<int32_t, kMaxLocals>(-1);
    static std::array<bool, kMaxLocals> s_finished{};
    const uint32_t raceinfo = Memory::Read32(MKW_GADDR(809BD730));
    const uint32_t players = IsGuestPointer(raceinfo) ? Memory::Read32(raceinfo + 0xC) : 0;
    const uint32_t voices = Memory::Read32(MKW_GADDR(809C4740));
    const uint32_t kartMgr = Memory::Read32(kKartObjectManager);
    const uint32_t karts = IsGuestPointer(kartMgr) ? Memory::Read32(kartMgr + 0x20) : 0;
    if (!IsGuestPointer(players) || !IsGuestPointer(voices) || !IsGuestPointer(karts)) {
        return;
    }
    for (uint32_t r = 0; r < kMaxLocals; ++r) {
        const uint32_t info = Memory::Read32(players + r * 4);
        const bool finished = IsGuestPointer(info) && (Memory::Read32(info + 0x38) & 0x2u) != 0;
        if (!finished) {
            s_finished[r] = false;
            s_after[r] = -1;
            continue;
        }
        bool log = false;
        if (!s_finished[r]) {
            s_finished[r] = true;
            s_after[r] = 150;
            log = true;
        } else if (s_after[r] > 0 && --s_after[r] == 0) {
            log = true;
        }
        if (!log) {
            continue;
        }
        const uint32_t actor = Memory::Read32(voices + 16364 + r * 4);
        const uint32_t kart = Memory::Read32(karts + r * 4);
        const uint32_t pointers = IsGuestPointer(kart) ? Memory::Read32(kart) : 0;
        const uint32_t status = IsGuestPointer(pointers) ? Memory::Read32(pointers + 4) : 0;
        if (!IsGuestPointer(actor) || !IsGuestPointer(status)) {
            continue;
        }
        RT_LOGF("eight-view",
                "finish voice: racer %u %s: place %u; lines %08X %08X %08X; actor +1785 %u +1786 %u +1788 %u +1791 %u +1773 %d +1748 %u; "
                "kart +0x8 %08X +0xC %08X +0x14 %08X%c",
                r + 1, s_after[r] == 0 ? "later" : "finished", Memory::Read8(info + 0x20), Memory::Read32(actor + 320),
                Memory::Read32(actor + 324), Memory::Read32(actor + 328), Memory::Read8(actor + 1785),
                Memory::Read8(actor + 1786), Memory::Read8(actor + 1788), Memory::Read8(actor + 1791),
                static_cast<int8_t>(Memory::Read8(actor + 1773)), Memory::Read32(actor + 1748),
                Memory::Read32(status + 0x8), Memory::Read32(status + 0xC), Memory::Read32(status + 0x14), 10);
    }
}

extern "C" void Audio_RaceMgr_UpdatePlayerMatrix_80711198(CpuContext* ctx) {
    const uint32_t raceMgr = ctx->gpr[3];
    const SavedRegs before = SaveRegisters(ctx);
    MKW_GUEST_NEXT(80711198)(ctx);
    if (g_state.active) {
        LogFinishVoices();
    }
    g_extraListeners = 0;
    if (!g_state.active || g_state.screens <= kNativeLocals) {
        return;
    }
    const uint32_t soundMgr = Memory::Read32(kSoundMgrPtr);
    const uint32_t cameraMgr = Memory::Read32(kRaceCameraMgrPtr);
    const uint32_t cameras = IsGuestPointer(cameraMgr) ? Memory::Read32(cameraMgr + kCameraArray) : 0;
    const uint32_t extra = std::min(g_state.screens - kNativeLocals, kExtraListenerSlots);
    if (!IsGuestPointer(soundMgr) || !IsGuestPointer(cameras)) {
        return;
    }
    for (uint32_t i = 0; i < extra; ++i) {
        if (!IsGuestPointer(Memory::Read32(cameras + (kNativeLocals + i) * 4))) {
            static bool s_warned = false;
            if (!s_warned) {
                s_warned = true;
                RT_LOGF("eight-view", "audio: no camera for screen %u; screens 5-%u get no listener%c", kNativeLocals + i + 1,
                        g_state.screens, 10);
            }
            return;
        }
    }
    const SavedRegs after = SaveRegisters(ctx);
    if (raceMgr != g_audioRaceMgr || g_shadowSoundMgrs[0] == 0 ||
        g_shadowSoundMgrs[(extra - 1) / kBankSize] == 0) {
        return;
    }
    if (!g_extraListenersReady) { // copies of listeners 0-3 (their settings), not linked into any list
        for (uint32_t i = 0; i < extra; ++i) {
            for (uint32_t off = 0; off < kListenerSize; off += 4) {
                Memory::Write32(ExtraListener(i) + off,
                                Memory::Read32(soundMgr + kSoundListeners + (i % kNativeLocals) * kListenerSize + off));
            }
            Memory::Write32(ExtraListener(i) + kListenerLink, 0);
            Memory::Write32(ExtraListener(i) + kListenerLink + 4, 0);
        }
        g_extraListenersReady = true;
        RT_LOGF("eight-view", "audio: %u extra 3D listeners for screens 4-%u%c", extra, kNativeLocals - 1 + extra, 10);
    }

    // One more pass per bank over its cameras into its shadow listeners; RaceMgr's per-screen data is put back.
    const mkw::audio::RaceMgr mgr(raceMgr);
    for (uint32_t first = 0; first < extra; first += kBankSize) {
    const uint32_t shadow = g_shadowSoundMgrs[first / kBankSize];
    const uint32_t inBank = std::min(extra - first, kBankSize);
    Memory::Write32(shadow + kSoundMgrParam, Memory::Read32(soundMgr + kSoundMgrParam));
    std::array<uint32_t, (mkw::audio::RaceMgr::kScreenDataEnd - mkw::audio::RaceMgr::kScreenDataBegin) / 4> saved{};
    for (uint32_t i = 0; i < saved.size(); ++i) {
        saved[i] = mgr.ScreenDataWord(i).Get();
    }
    {
        // Put back at the end of this block, also if the call throws (audit A4/A5): the per-screen data
        // last, after the three pointers and the count.
        struct RestoreScreenData {
            const mkw::audio::RaceMgr& mgr;
            const decltype(saved)& words;
            ~RestoreScreenData() {
                try {
                    for (uint32_t i = 0; i < words.size(); ++i) {
                        mgr.ScreenDataWord(i).Set(words[i]);
                    }
                } catch (...) {
                }
            }
        } restoreScreenData{mgr, saved};
        const mkw::ScopedGuestWrite<uint8_t> count(mgr.ScreenCount(), static_cast<uint8_t>(inBank));
        const mkw::ScopedGuestWrite<uint32_t> cameraArray(mkw::GuestRef<uint32_t>(cameraMgr + kCameraArray),
                                                          cameras + (kNativeLocals + first) * 4);
        const mkw::ScopedGuestWrite<uint32_t> soundMgrPtr(mkw::GuestRef<uint32_t>(kSoundMgrPtr), shadow);
        RestoreRegisters(ctx, before);
        MKW_GUEST_NEXT(80711198)(ctx);
        for (uint32_t i = 0; i < inBank * 3; ++i) { // the spectator cameras' positions, for the pan
            g_extraPositions[first * 3 + i] = mgr.PositionWord(i).Get();
        }
    }
    }
    RestoreRegisters(ctx, after);
    g_extraListeners = extra;
}
REGISTER_NATIVE_WRAPPER_AS(0x80711198, Audio_RaceMgr_UpdatePlayerMatrix_80711198,
                           "Audio_RaceMgr_UpdatePlayerMatrix_80711198");

namespace {
// Listener list surgery shared by the mixing and priority hooks. The nw4r Sound3DManager's listener
// list (+0xC count, +0x10 sentinel; a listener's node at +0x50) normally holds the four screen
// listeners. For one engine call it can be pointed at four other listeners, then put back.
struct ListSnapshot {
    uint32_t manager = 0;
    std::array<uint32_t, kMaxScreens> nodes{};
    std::array<std::pair<uint32_t, uint32_t>, kMaxScreens + 1> links{};
    uint32_t count = 0;
};

uint32_t ListenerAt(uint32_t soundMgr, uint32_t index) {
    return index < kNativeLocals ? soundMgr + kSoundListeners + index * kListenerSize : ExtraListener(index - kNativeLocals);
}

ListSnapshot RelinkListeners(uint32_t manager, uint32_t soundMgr, const uint32_t* chosen, uint32_t chosenCount) {
    ListSnapshot snap;
    snap.manager = manager;
    snap.count = kNativeLocals + g_extraListeners;
    const uint32_t sentinel = manager + 0x10;
    for (uint32_t i = 0; i < snap.count; ++i) {
        snap.nodes[i] = ListenerAt(soundMgr, i) + kListenerLink;
        snap.links[i] = {Memory::Read32(snap.nodes[i]), Memory::Read32(snap.nodes[i] + 4)};
    }
    snap.links[kMaxScreens] = {Memory::Read32(sentinel), Memory::Read32(sentinel + 4)};
    uint32_t prev = sentinel;
    for (uint32_t c = 0; c < chosenCount; ++c) {
        const uint32_t index = chosen[c];
        const uint32_t node = ListenerAt(soundMgr, index) + kListenerLink;
        Memory::Write32(prev, node);
        Memory::Write32(node + 4, prev);
        prev = node;
    }
    Memory::Write32(prev, sentinel);
    Memory::Write32(sentinel + 4, prev);
    return snap;
}

void RestoreListeners(const ListSnapshot& snap) {
    for (uint32_t i = 0; i < snap.count; ++i) {
        Memory::Write32(snap.nodes[i], snap.links[i].first);
        Memory::Write32(snap.nodes[i] + 4, snap.links[i].second);
    }
    Memory::Write32(snap.manager + 0x10, snap.links[kMaxScreens].first);
    Memory::Write32(snap.manager + 0x14, snap.links[kMaxScreens].second);
}

// Puts the listener list back when the scope ends, also if the engine call throws: a list left
// pointing at the extra listeners would carry into every later frame (audit A5).
class ListenerRelinkScope {
public:
    explicit ListenerRelinkScope(const ListSnapshot& snap) : snap_(snap) {}
    ~ListenerRelinkScope() { Restore(); }
    ListenerRelinkScope(const ListenerRelinkScope&) = delete;
    ListenerRelinkScope& operator=(const ListenerRelinkScope&) = delete;
    void Restore() noexcept {
        if (armed_) {
            armed_ = false;
            try {
                RestoreListeners(snap_);
            } catch (...) {
            }
        }
    }

private:
    ListSnapshot snap_;
    bool armed_ = true;
};

// Whether the 8-listener mixing applies to this call: 8 screens, extra listeners up. Listeners 0-3
// follow screens 0-3 whoever is on them (with 3 local players, screen 3 is a spectator's), so the
// fold works by screen, not by who is human.
bool FullListenerSet(uint32_t manager, uint32_t soundMgr) {
    // (12 screens: screens 9-12 have no listener yet, so the set is full at 4 extra.)
    return g_state.active && g_state.screens > kNativeLocals &&
           g_extraListeners == std::min(g_state.screens - kNativeLocals, kExtraListenerSlots) &&
           IsGuestPointer(soundMgr) && manager == soundMgr + kSound3DManager &&
           IsGuestPointer(g_audioRaceMgr) && Memory::Read32(manager + 0xC) == kNativeLocals;
}

// Stereo placement: screens in the left two columns of the 4x2 grid are heard on the left, the right
// two on the right, hard left and right, as the game itself pans split-screen voice outputs.
float StereoSplit() {
    return 1.0f;
}

constexpr uint32_t kAmbientVoiceOuts = 0x1C; // SoundAmbientParam: 4 voice outputs of 24 bytes
constexpr uint32_t kVoiceOutSize = 24;       // +0 volume, +4 pitch, +8 pan, ...
constexpr uint32_t kAmbientSize = kAmbientVoiceOuts + 4 * kVoiceOutSize;

// MKW_EIGHT_VIEW_AUDIOLOG=1 (developer aid): every 2000 sound updates, how many were heard by a
// spectator screen's listener, and how many only by one (silent with the game's four listeners).
uint32_t g_audioCalls = 0;
uint32_t g_audioSpectatorHeard = 0;
uint32_t g_audioSpectatorOnly = 0;
} // namespace

// Audio::Engine3D::UpdateAmbientParam(engine, sound3DManager, actorParam (+0: position), soundId,
// updateFlags, ambientParam). The engine gives each listener in the list one voice output, and the
// race's split-screen setup hard-pans voice output k to its screen's side; outputs on one side add up.
//
// With 8 screens the engine runs twice: once for listeners 0-3 (screens 0-3), once with the list
// pointed at the extra listeners and RaceMgr's per-slot positions (read for the pan and Doppler)
// swapped for the spectator cameras' (screens 4-7). The 8 results are folded into two outputs, left
// and right: each screen adds to both by its column's pan (outer columns one side only, 4x2's inner
// columns 60% to the far side, 3x2's middle column both), volumes summed and capped at 1, pitch and
// the other fields from the loudest. The other two outputs are silenced. Every listener is heard and the
// engine never sees more than four.
extern "C" void Audio_Engine3D_UpdateAmbientParam_806f6df4(CpuContext* ctx) {
    const uint32_t manager = ctx->gpr[4];
    const uint32_t ambient = ctx->gpr[8];
    const uint32_t soundMgr = Memory::Read32(kSoundMgrPtr);
    if (!FullListenerSet(manager, soundMgr) || !IsGuestPointer(ambient)) {
        MKW_GUEST_NEXT(806F6DF4)(ctx);
        return;
    }
    const SavedRegs before = SaveRegisters(ctx);
    using Pass = std::array<uint32_t, kAmbientSize / 4>;
    std::array<Pass, kBanks> passes{}; // bank 0: screens 0-3; bank b: screens 4b..4b+3
    Pass input{};
    for (uint32_t w = 0; w < input.size(); ++w) {
        input[w] = Memory::Read32(ambient + w * 4);
    }

    MKW_GUEST_NEXT(806F6DF4)(ctx); // screens 0-3
    const SavedRegs after = SaveRegisters(ctx);
    for (uint32_t w = 0; w < input.size(); ++w) {
        passes[0][w] = Memory::Read32(ambient + w * 4);
        Memory::Write32(ambient + w * 4, input[w]); // the engine may read what it is given
    }

    // One more run per bank of extra listeners: screens 4-7, then 8-11.
    const mkw::audio::RaceMgr mgr(g_audioRaceMgr);
    for (uint32_t first = 0; first < g_extraListeners; first += kBankSize) {
        const uint32_t inBank = std::min(g_extraListeners - first, kBankSize);
        std::array<uint32_t, kBankSize> ids{};
        for (uint32_t i = 0; i < inBank; ++i) {
            ids[i] = kNativeLocals + first + i;
        }
        ListenerRelinkScope relinked(RelinkListeners(manager, soundMgr, ids.data(), inBank));
        std::array<uint32_t, mkw::audio::RaceMgr::kPositionWords> positions{};
        for (uint32_t w = 0; w < positions.size(); ++w) {
            positions[w] = mgr.PositionWord(w).Get();
            mgr.PositionWord(w).Set(g_extraPositions[first * 3 + w]);
        }
        RestoreRegisters(ctx, before);
        MKW_GUEST_NEXT(806F6DF4)(ctx); // this bank's screens
        for (uint32_t w = 0; w < positions.size(); ++w) {
            mgr.PositionWord(w).Set(positions[w]);
        }
        relinked.Restore();
        Pass& pass = passes[1 + first / kBankSize];
        for (uint32_t w = 0; w < pass.size(); ++w) {
            pass[w] = Memory::Read32(ambient + w * 4);
            Memory::Write32(ambient + w * 4, input[w]);
        }
    }
    RestoreRegisters(ctx, after);

    // Fold the 8 voice outputs into left and right.
    const auto outWord = [&](const Pass& pass, uint32_t slot, uint32_t field) {
        return pass[(kAmbientVoiceOuts + slot * kVoiceOutSize) / 4 + field];
    };
    const auto asFloat = [](uint32_t bits) {
        float f;
        std::memcpy(&f, &bits, 4);
        return f;
    };
    float sum[2] = {0.0f, 0.0f};
    float loudest[2] = {-1.0f, -1.0f};
    int loudestScreen[2] = {-1, -1};
    std::array<float, kBanks> bankMax{}; // the loudest voice output of each bank's run
    for (uint32_t screen = 0; screen < g_state.screens && screen < kNativeLocals + g_extraListeners; ++screen) {
        const Pass& pass = passes[BankOf(screen)];
        const float volume = std::max(0.0f, asFloat(outWord(pass, BankSlot(screen), 0)));
        // By grid column, as the screen's own 2D sounds are panned (ColumnPan: 4x2 -1, -0.4, +0.4, +1;
        // 3x2 -1, 0, +1), as a balance: the near side at full volume, the far side at 1 - |pan|. So
        // the outer columns are heard on their side only, 4x2's inner columns mostly on theirs, and
        // 3x2's middle column on both.
        const float pan = ColumnPan(screen);
        const float gain[2] = {std::min(1.0f, 1.0f - pan), std::min(1.0f, 1.0f + pan)};
        for (uint32_t side = 0; side < 2; ++side) {
            if (gain[side] <= 0.0f) {
                continue; // an outer column on the other side
            }
            const float v = volume * gain[side];
            sum[side] += v;
            if (v > loudest[side]) {
                loudest[side] = v;
                loudestScreen[side] = static_cast<int>(screen);
            }
        }
        bankMax[BankOf(screen)] = std::max(bankMax[BankOf(screen)], volume);
    }
    // The fields before the voice outputs (overall volume, pitch, ...) from the loudest pass (the first on a tie).
    const uint32_t loudestBank = static_cast<uint32_t>(std::max_element(bankMax.begin(), bankMax.end()) - bankMax.begin());
    const Pass& header = passes[loudestBank];
    for (uint32_t w = 0; w < kAmbientVoiceOuts / 4; ++w) {
        Memory::Write32(ambient + w * 4, header[w]);
    }
    const float split = StereoSplit();
    for (uint32_t slot = 0; slot < 4; ++slot) {
        const uint32_t side = slot & 1u; // slots 0, 2 left; 1, 3 right
        const int screen = loudestScreen[side];
        const Pass& pass = screen < 0 ? passes[0] : passes[BankOf(static_cast<uint32_t>(screen))];
        const uint32_t from = static_cast<uint32_t>(screen) % kNativeLocals;
        const uint32_t base = ambient + kAmbientVoiceOuts + slot * kVoiceOutSize;
        for (uint32_t field = 0; field < kVoiceOutSize / 4; ++field) {
            Memory::Write32(base + field * 4, outWord(pass, from, field));
        }
        Memory::WriteFloat32(base + 0, slot < 2 ? std::min(1.0f, sum[side]) : 0.0f);
        Memory::WriteFloat32(base + 8, (side == 0 ? -1.0f : 1.0f) * split);
    }

    static const bool s_log = EnvSwitches::Get("MKW_EIGHT_VIEW_AUDIOLOG") != nullptr;
    if (s_log) {
        const float maxB = *std::max_element(bankMax.begin() + 1, bankMax.end());
        if (maxB > 0.001f) {
            ++g_audioSpectatorHeard;
            if (bankMax[0] <= 0.001f) {
                ++g_audioSpectatorOnly;
            }
        }
        if (++g_audioCalls % 2000 == 0) {
            RT_LOGF("eight-view", "audio: of the last 2000 sound updates %u reached a spectator listener, %u only one%c",
                    g_audioSpectatorHeard, g_audioSpectatorOnly, 10);
            g_audioSpectatorHeard = 0;
            g_audioSpectatorOnly = 0;
        }
    }
}
REGISTER_NATIVE_WRAPPER_AS(0x806F6DF4, Audio_Engine3D_UpdateAmbientParam_806f6df4,
                           "Audio_Engine3D_UpdateAmbientParam_806f6df4");

// nw4r::snd::Sound3DManager::detail_GetAmbientPriority(manager, actorParam (+0: position), soundId).
// When voices run short, a sound's priority drops with its distance to the nearest listener. Answer
// it for the nearest four listeners out of all eight, so sounds near a spectator screen keep theirs.
extern "C" void Sound3DManager_GetAmbientPriority_8009da00(CpuContext* ctx) {
    const uint32_t manager = ctx->gpr[3];
    const uint32_t actor = ctx->gpr[4];
    const uint32_t soundMgr = Memory::Read32(kSoundMgrPtr);
    if (!FullListenerSet(manager, soundMgr) || !IsGuestPointer(actor)) {
        MKW_GUEST_NEXT(8009DA00)(ctx);
        return;
    }
    const float x = Memory::ReadFloat32(actor);
    const float y = Memory::ReadFloat32(actor + 4);
    const float z = Memory::ReadFloat32(actor + 8);
    const uint32_t listeners = kNativeLocals + g_extraListeners; // 8, or 6 in the 3x2 layout
    std::array<uint32_t, kMaxScreens> order{};
    for (uint32_t i = 0; i < kMaxScreens; ++i) {
        order[i] = i;
    }
    std::array<float, kMaxScreens> distance{};
    for (uint32_t i = 0; i < listeners; ++i) {
        distance[i] = ListenerDistanceSq(ListenerAt(soundMgr, i), x, y, z);
    }
    std::partial_sort(order.begin(), order.begin() + kNativeLocals, order.begin() + listeners,
                      [&](uint32_t a, uint32_t b) { return distance[a] < distance[b]; });
    if (std::all_of(order.begin(), order.begin() + kNativeLocals, [](uint32_t i) { return i < kNativeLocals; })) {
        MKW_GUEST_NEXT(8009DA00)(ctx);
        return;
    }
    ListenerRelinkScope relinked(RelinkListeners(manager, soundMgr, order.data(), kNativeLocals));
    MKW_GUEST_NEXT(8009DA00)(ctx);
    relinked.Restore();
}
REGISTER_NATIVE_WRAPPER_AS(0x8009DA00, Sound3DManager_GetAmbientPriority_8009da00,
                           "Sound3DManager_GetAmbientPriority_8009da00");

// ---- Sound budget for screens 4-7 ----------------------------------------------------------------
// Audio::RaceMgr::SortAndToggleActors (USA 0x8070B0B4) ranks the race's sound actors by distance
// and mutes those past each kind's budget (LinkedRaceActor::Toggle, USA 0x806FBFCC, sets the actor's
// +29). An actor's distance is the shortest (x + y + z) distance from its position (vtable +20) to the
// listener positions at RaceMgr +0x144, for the screen count at +0x4C: screens 0-3 only. So a sound
// heard only on screens 4-7 ranked as far away and was muted: player 5's own voice (CharacterActor
// +148 +29 = +177 was 1, so the trick voice, USA 0x808621F8, gave up; user playtest Nov 30, 2026) and
// likely its drift sound.
//
// While it runs, each position getter's caller gets the true shortest distance: the getter hook
// finds the nearest of all the listeners (screens 4-7's from g_extraPositions) and writes it into
// every slot the sort reads, so the sort's own "least of the slots" is that distance. The slots are
// put back when the sort returns.
namespace {
uint32_t g_budgetRaceMgr = 0; // set while SortAndToggleActors runs
std::array<uint32_t, 12> g_budgetSlots{};
uint32_t g_budgetCount = 0;


float SlotFloat(const uint32_t* slots, uint32_t i) {
    float f;
    std::memcpy(&f, &slots[i], sizeof(f));
    return f;
}

void AfterActorPosition(CpuContext* ctx) {
    const uint32_t pos = ctx->gpr[3];
    if (g_budgetRaceMgr == 0 || g_extraListeners == 0 || !IsGuestPointer(pos)) {
        return;
    }
    const float x = Memory::ReadFloat32(pos), y = Memory::ReadFloat32(pos + 4), z = Memory::ReadFloat32(pos + 8);
    auto distance = [&](const uint32_t* slots, uint32_t i) {
        return std::fabs(SlotFloat(slots, i * 3) - x) + std::fabs(SlotFloat(slots, i * 3 + 1) - y) +
               std::fabs(SlotFloat(slots, i * 3 + 2) - z);
    };
    const uint32_t* bestSet = g_budgetSlots.data();
    uint32_t best = 0;
    float bestDistance = distance(g_budgetSlots.data(), 0);
    for (uint32_t i = 1; i < g_budgetCount; ++i) {
        if (const float d = distance(g_budgetSlots.data(), i); d < bestDistance) {
            bestDistance = d;
            best = i;
        }
    }
    for (uint32_t i = 0; i < g_extraListeners; ++i) {
        if (const float d = distance(g_extraPositions.data(), i); d < bestDistance) {
            bestDistance = d;
            bestSet = g_extraPositions.data();
            best = i;
        }
    }
    const mkw::audio::RaceMgr raceMgr(g_budgetRaceMgr);
    for (uint32_t i = 0; i < g_budgetCount; ++i) {
        for (uint32_t c = 0; c < 3; ++c) {
            raceMgr.PositionWord(i * 3 + c).Set(bestSet[best * 3 + c]);
        }
    }
}

// The budget's sizes. After ranking, the sort keeps the first N actors of each kind and mutes the
// rest, N read from a table of bytes indexed by the screen count (RaceMgr +0x4C), one row per kind
// (USA 0x8089D488; the sort loads it with `lis r31` / `addi r31` near its start). For 4 screens:
//   +68  karts (KartActor, kind 5/6)         5 = each player's kart + 1
//   +76  voices (CharacterActor, kind 4)     6 = each player's voice + 2
//   +84 / +92 / +100 (other kinds)           6 / 4 / 2, shared, not one per player
// With 8 screens, 8 karts and 8 voices sit next to a camera, more than the 5 and 6 places: which
// ones lose changes each ranking, so players' voices (tricks, drifts, hits) and karts' sounds came
// and went (trick log, Dec 1, 2026 playtest: racer 6's voice muted at each of its 3 tricks,
// racers 1-8's voices muted and back 11-35 times each). While the sort runs on 8 screens, the
// 4-screen bytes of the two per-player rows hold the same rule for 8 players (+4 each: 9 and 10).
constexpr uint8_t kBudgetKart4 = 5;  // the game's byte for 4 screens
constexpr uint8_t kBudgetVoice4 = 6; // the game's byte for 4 screens
constexpr uint8_t kBudgetExtraPlayers = static_cast<uint8_t>(kExtraListenerSlots); // screens 5-12
constexpr uint32_t kBudgetListSlots = 12; // each kind's ranking list on the sort's stack


// The table's address, decoded once from the sort's own instructions; 0 if they don't match.
uint32_t BudgetTable() {
    static const uint32_t table = [] {
        const uint32_t sort = GuestRegion::Translate(0x80712B58u);
        for (uint32_t i = 0; i < 16; ++i) {
            const uint32_t lis = Memory::Read32(sort + i * 4);
            if ((lis & 0xFFFF0000u) != 0x3FE00000u) { // lis r31, hi
                continue;
            }
            for (uint32_t j = i + 1; j < i + 6; ++j) {
                const uint32_t addi = Memory::Read32(sort + j * 4);
                if ((addi & 0xFFFF0000u) == 0x3BFF0000u) { // addi r31, r31, lo
                    const uint32_t t = (lis << 16) + static_cast<uint32_t>(static_cast<int16_t>(addi & 0xFFFFu));
                    const mkw::audio::BudgetTable sizes(t);
                    if (sizes.Valid() && sizes.KartSize(kNativeLocals).Get() == kBudgetKart4 &&
                        sizes.VoiceSize(kNativeLocals).Get() == kBudgetVoice4) {
                        RT_LOGF("eight-view", "audio: sound budget sizes at %08X%c", t, 10);
                        return t;
                    }
                    break;
                }
            }
        }
        RT_LOGF("eight-view", "audio: sound budget sizes not found; 8-player sizes off%c", 10);
        return 0u;
    }();
    return table;
}
} // namespace

extern "C" void Audio_RaceMgr_SortAndToggleActors_80712b58(CpuContext* ctx) {
    const uint32_t raceMgr = ctx->gpr[3];
    if (!g_state.active || g_extraListeners == 0 || raceMgr != g_audioRaceMgr) {
        MKW_GUEST_NEXT(80712B58)(ctx);
        return;
    }
    const mkw::audio::RaceMgr mgr(raceMgr);
    g_budgetCount = std::min<uint32_t>(mgr.ScreenCount().Get(), mkw::audio::RaceMgr::kListenerSlots);
    for (uint32_t i = 0; i < mkw::audio::RaceMgr::kPositionWords; ++i) {
        g_budgetSlots[i] = mgr.PositionWord(i).Get();
    }
    // The two per-player sizes for this screen count, one more place for each screen 5-8 player.
    const uint32_t table = g_budgetCount == kNativeLocals ? BudgetTable() : 0;
    const mkw::audio::BudgetTable sizes(table);
    const auto kartByte = sizes.KartSize(g_budgetCount);
    const auto voiceByte = sizes.VoiceSize(g_budgetCount);
    const uint8_t kartSize = table ? kartByte.Get() : 0;
    const uint8_t voiceSize = table ? voiceByte.Get() : 0;
    {
        // The DOL's table bytes and the ranking's RaceMgr, put back when the sort ends, also if it throws:
        // a table left raised would carry into every later race (audit A5).
        const mkw::ScopedValue<uint32_t> ranking(g_budgetRaceMgr, g_budgetCount > 0 ? raceMgr : 0);
        std::optional<mkw::ScopedGuestWrite<uint8_t>> kartRaised;
        std::optional<mkw::ScopedGuestWrite<uint8_t>> voiceRaised;
        if (table != 0) {
            const uint32_t extra = std::min<uint32_t>(g_extraListeners, kBudgetExtraPlayers);
            kartRaised.emplace(kartByte, static_cast<uint8_t>(std::min<uint32_t>(kartSize + extra, kBudgetListSlots)));
            voiceRaised.emplace(voiceByte, static_cast<uint8_t>(std::min<uint32_t>(voiceSize + extra, kBudgetListSlots)));
        }
        MKW_GUEST_NEXT(80712B58)(ctx);
    }
    for (uint32_t i = 0; i < mkw::audio::RaceMgr::kPositionWords; ++i) {
        mgr.PositionWord(i).Set(g_budgetSlots[i]);
    }
    static bool s_logged = false;
    if (!s_logged) {
        s_logged = true;
        const uint32_t extra = std::min<uint32_t>(g_extraListeners, kBudgetExtraPlayers);
        if (table != 0) {
            RT_LOGF("eight-view", "audio: sound budget ranks by the nearest of %u listeners; keeps %u karts and %u voices%c",
                    g_budgetCount + g_extraListeners, std::min<uint32_t>(kartSize + extra, kBudgetListSlots),
                    std::min<uint32_t>(voiceSize + extra, kBudgetListSlots), 10);
        } else {
            RT_LOGF("eight-view", "audio: sound budget ranks by the nearest of %u listeners; the game's 4-screen sizes%c",
                    g_budgetCount + g_extraListeners, 10);
        }
    }
}
REGISTER_NATIVE_WRAPPER_AS(0x80712B58, Audio_RaceMgr_SortAndToggleActors_80712b58,
                           "Audio_RaceMgr_SortAndToggleActors_80712b58");

// The sort's position getters (vtable +20 of the actors it ranks).
extern "C" void Audio_RaceActor_GetPosition_80702668(CpuContext* ctx) {
    MKW_GUEST_NEXT(80702668)(ctx);
    AfterActorPosition(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x80702668, Audio_RaceActor_GetPosition_80702668, "Audio_RaceActor_GetPosition_80702668");
extern "C" void Audio_RaceActor_GetPosition_80701760(CpuContext* ctx) {
    MKW_GUEST_NEXT(80701760)(ctx);
    AfterActorPosition(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x80701760, Audio_RaceActor_GetPosition_80701760, "Audio_RaceActor_GetPosition_80701760");
extern "C" void Audio_LinkedRaceActor_GetKartPosition_807029cc(CpuContext* ctx) {
    MKW_GUEST_NEXT(807029CC)(ctx);
    AfterActorPosition(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x807029CC, Audio_LinkedRaceActor_GetKartPosition_807029cc,
                           "Audio_LinkedRaceActor_GetKartPosition_807029cc");
extern "C" void Audio_LinkedRaceActor_GetObjectPosition_807029d4(CpuContext* ctx) {
    MKW_GUEST_NEXT(807029D4)(ctx);
    AfterActorPosition(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x807029D4, Audio_LinkedRaceActor_GetObjectPosition_807029d4,
                           "Audio_LinkedRaceActor_GetObjectPosition_807029d4");
extern "C" void Audio_GessoActor_GetPosition_80705394(CpuContext* ctx) {
    MKW_GUEST_NEXT(80705394)(ctx);
    AfterActorPosition(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x80705394, Audio_GessoActor_GetPosition_80705394, "Audio_GessoActor_GetPosition_80705394");
extern "C" void Audio_ItemActor_GetPosition_807056f4(CpuContext* ctx) {
    MKW_GUEST_NEXT(807056F4)(ctx);
    AfterActorPosition(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x807056F4, Audio_ItemActor_GetPosition_807056f4, "Audio_ItemActor_GetPosition_807056f4");

