// Menu layout data: is one of our control files in the menu archive the game will read? (menu_layout_data.h)
//
// The game finds a control by directory, file and variant inside the section's archive (PushButton::Load(button,
// "button", "TeamSelect_4", "ButtonRed")), so asking for a name that isn't there would fail inside the game.
// This reads the archive file the DVD layer would hand the game (after MKW_MODS_DIR overlays), unpacks it (Yaz0)
// and looks the entry up in its U8 table, so the menus ask for our files only when they are there.

#include "menu_layout_data.h"
#include "menu_bmg_texts.h"

#include "env_switches.h"
#include "runtime_log.h"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <iterator>
#include <map>
#include <string>
#include <utility>
#include <vector>

extern "C" const char* DVDResolveHostPathForTest(const char* dvdPath); // hle/storage/dvd.cpp

namespace {

bool SwitchOn() {
    static const bool s_on = [] {
        const char* v = EnvSwitches::Get("MKW_MENU_LAYOUT_DATA");
        return v != nullptr && *v != 0 && std::strcmp(v, "0") != 0;
    }();
    return s_on;
}

uint32_t Be32(const std::vector<uint8_t>& b, size_t at) {
    return at + 4 <= b.size() ? (uint32_t(b[at]) << 24 | uint32_t(b[at + 1]) << 16 | uint32_t(b[at + 2]) << 8 | b[at + 3]) : 0;
}

// Unpacks the first `limit` bytes (all of it by default): enough for a U8 archive's file list.
std::vector<uint8_t> Yaz0Decode(const std::vector<uint8_t>& src, uint32_t limit = 0xFFFFFFFFu) {
    if (src.size() < 16 || std::memcmp(src.data(), "Yaz0", 4) != 0) {
        return src;
    }
    const uint32_t size = std::min(Be32(src, 4), limit);
    std::vector<uint8_t> out;
    out.reserve(size);
    size_t i = 16;
    while (out.size() < size && i < src.size()) {
        const uint8_t code = src[i++];
        for (int bit = 0; bit < 8 && out.size() < size; ++bit) {
            if (code & (0x80 >> bit)) {
                if (i >= src.size()) return {};
                out.push_back(src[i++]);
                continue;
            }
            if (i + 1 >= src.size()) return {};
            const uint8_t b1 = src[i], b2 = src[i + 1];
            i += 2;
            const size_t dist = ((b1 & 0xFu) << 8 | b2) + 1;
            size_t n = b1 >> 4;
            if (n == 0) {
                if (i >= src.size()) return {};
                n = src[i++] + 0x12u;
            } else {
                n += 2;
            }
            if (dist > out.size()) return {};
            for (size_t k = 0; k < n; ++k) {
                out.push_back(out[out.size() - dist]);
            }
        }
    }
    return out;
}

// The U8 table's entry for "a/b/c.brctr" (the archive's leading "." directory, if any, is skipped).
bool U8Has(const std::vector<uint8_t>& u8, const std::string& path) {
    if (Be32(u8, 0) != 0x55AA382Du) {
        return false;
    }
    const uint32_t root = Be32(u8, 4);
    const uint32_t count = Be32(u8, root + 8);
    const size_t names = root + size_t(count) * 12;
    if (count == 0 || names > u8.size()) {
        return false;
    }
    auto name = [&](uint32_t k) {
        const size_t at = names + (Be32(u8, root + k * 12) & 0xFFFFFFu);
        std::string s;
        for (size_t c = at; c < u8.size() && u8[c] != 0; ++c) s.push_back(static_cast<char>(u8[c]));
        return s;
    };
    std::vector<std::string> parts;
    for (size_t a = 0; a <= path.size();) {
        const size_t b = path.find('/', a);
        parts.push_back(path.substr(a, b == std::string::npos ? std::string::npos : b - a));
        if (b == std::string::npos) break;
        a = b + 1;
    }
    // Walk down: in directory [first, end), look for the next part among its direct children.
    uint32_t first = 1, end = count;
    if (first < end && (Be32(u8, root + 12) >> 24) == 1 && name(1) == ".") {
        end = Be32(u8, root + 12 + 8);
        first = 2;
    }
    for (size_t p = 0; p < parts.size(); ++p) {
        bool found = false;
        for (uint32_t k = first; k < end;) {
            const bool dir = (Be32(u8, root + k * 12) >> 24) == 1;
            const uint32_t next = dir ? Be32(u8, root + k * 12 + 8) : k + 1;
            if (name(k) == parts[p]) {
                if (p + 1 == parts.size()) {
                    return !dir;
                }
                if (!dir) return false;
                first = k + 1;
                end = next;
                found = true;
                break;
            }
            if (next <= k) return false;
            k = next;
        }
        if (!found) return false;
    }
    return false;
}

} // namespace

bool MenuLayoutDataHas(const char* archive, const char* entry) {
    if (!SwitchOn() || archive == nullptr || entry == nullptr) {
        return false;
    }
    static std::map<std::pair<std::string, std::string>, bool> s_known;
    const auto key = std::make_pair(std::string(archive), std::string(entry));
    if (const auto it = s_known.find(key); it != s_known.end()) {
        return it->second;
    }
    const auto started = std::chrono::steady_clock::now();
    bool has = false;
    const char* host = DVDResolveHostPathForTest(archive);
    if (host != nullptr) {
        std::ifstream f(host, std::ios::binary);
        const std::vector<uint8_t> raw((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
        // The U8 file list (header, nodes, names) is at the start: unpack the header, then only up to the list's end.
        const std::vector<uint8_t> head = Yaz0Decode(raw, 0x20);
        const uint32_t listEnd = Be32(head, 4) + Be32(head, 8);
        has = U8Has(Yaz0Decode(raw, listEnd), entry);
    }
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count();
    RT_LOGF("eight-view", "menu layout data: %s %s in %s (%s, %.1f ms)%c", entry, has ? "found" : "not found, the game's own is used",
            archive, host != nullptr ? host : "no file", ms, 10);
    s_known[key] = has;
    return has;
}

// Our texts as messages (menu_bmg_texts.h): on when every text archive the menus read has the marker.
bool MenuBmgTextsOn() {
    static const bool s_on = MenuLayoutDataHas("/Scene/UI/Title_U.szs", kMenuBmgMarker) &&
                             MenuLayoutDataHas("/Scene/UI/MenuMulti_U.szs", kMenuBmgMarker) &&
                             MenuLayoutDataHas("/Scene/UI/MenuSingle_U.szs", kMenuBmgMarker);
    return s_on;
}

uint32_t MenuBmgTextId(const char* text) {
    if (text == nullptr || !MenuBmgTextsOn()) {
        return 0;
    }
    for (const MenuBmgText& t : kMenuBmgTexts) {
        if (std::strcmp(t.text, text) == 0) {
            return t.id;
        }
    }
    return 0;
}

uint32_t MenuBmgButtonId(uint32_t count) {
    return count >= 5 && count <= 14 && MenuBmgTextsOn() ? kMenuBmgButtonBase + count : 0;
}

uint32_t MenuBmgInstructionId(uint32_t count) {
    return count >= 5 && count <= 14 && MenuBmgTextsOn() ? kMenuBmgInstructionBase + count : 0;
}
