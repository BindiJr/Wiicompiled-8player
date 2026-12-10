// Region address test (docs/8-player/44-technical-audit.md D8, verification idea 12).
//
// The runtime names every guest address by its PAL (RMCP01) identity and converts it to the running
// region through guest_abi/guest_versions.inc (GuestRegion::Map). A wrong range, a hook on an address
// that only exists in one region, or a raw region-specific constant (D8: a USA vtable compared on PAL)
// shows up only when someone runs the game from that region's disc. This test finds those without any
// disc, from what the repository holds:
//
//   projects/mkwii/MAP.txt          PAL function starts
//   projects/mkwii-ntsc-u/MAP.txt   NTSC-U function starts (validated against the RMCE01 binaries)
//   projects/mkwii-ntsc-j/MAP.txt   NTSC-J function starts (validated against the RMCJ01 binaries)
//
// Regions covered: PAL, NTSC-U and NTSC-J (the three GuestRegion::Id values; Korea isn't supported).
//
// Checks, over runtime/src and runtime/include (comments and string literals removed for 1 and 2):
//   1. Every address a hook registers (REGISTER_*(0x...)) or a guest call names (MKW_GUEST_FUNC/NEXT)
//      converts to NTSC-U and NTSC-J, and is a function start in all three maps. A hook that doesn't
//      convert stops the game at start-up in that region (GuestRegion::Translate); one that converts
//      to a non-function address hooks the wrong code there.
//   2. A raw 0x80xxxxxx / 0x81xxxxxx literal whose PAL identity differs in another region is a
//      region-specific constant used as is: it must go through MKW_GADDR / GuestRegion::Translate /
//      GuestRegion::Is, or be listed in kRawAllowed with the reason it is region-independent. The
//      named-address table (runtime/src/hle/mkw/guest_addresses.h) holds PAL identities on purpose; each of
//      its rows must instead convert to NTSC-U and NTSC-J.
//   3. A comment that pairs a PAL and a USA address ("PAL 0x... USA 0x...", "USA 0x... (PAL 0x...)")
//      agrees with the conversion, so the notes people copy from stay right.
//
// Usage: mkw_region_address_tests <repository root>   (ctest passes it)

#include "guest_abi/guest_region.h"

#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <map>
#include <regex>
#include <set>
#include <sstream>
#include <string>
#include <vector>

namespace fs = std::filesystem;
using GuestRegion::Id;

namespace {

// Hooks that enter a function past its start on purpose (in every region alike).
const std::set<uint32_t> kMidFunctionHooks = {
    0x801938FCu, // nand_isfs.cpp: NAND_IOS_OpenBody, the body after the IOS open's prologue
};

// Raw literals that are region-specific addresses but are used in a region-independent way.
struct RawAllowed {
    const char* fileSuffix;
    uint32_t value;
    const char* why;
};
const RawAllowed kRawAllowed[] = {
    {"reconnect.part.h", 0x808C5E10u, "USA vtable, compared only when GuestRegion::Current() is NtscU (D8)"},
    {"gx_dl.cpp", 0x80808081u, "a division magic number, not an address"},
    {"detail_culling.part.h", 0x805B8E70u, "template identity of the hook (unused); the call uses MKW_GUEST_NEXT"},
    {"detail_culling.part.h", 0x805B8F40u, "template identity of the hook (unused); the call uses MKW_GUEST_NEXT"},
};

struct Failure {
    std::string where;
    std::string what;
};
std::vector<Failure> g_failures;

void Fail(const std::string& where, const std::string& what) { g_failures.push_back({where, what}); }

std::string Hex(uint32_t v) {
    char text[16];
    std::snprintf(text, sizeof(text), "%08X", v);
    return text;
}

std::set<uint32_t> LoadMap(const fs::path& path) {
    std::ifstream in(path);
    if (!in) {
        Fail(path.string(), "cannot read the function map");
        return {};
    }
    std::set<uint32_t> starts;
    std::string line;
    while (std::getline(in, line)) {
        if (line.empty() || line[0] == '#') {
            continue;
        }
        starts.insert(static_cast<uint32_t>(std::strtoul(line.c_str(), nullptr, 16)));
    }
    return starts;
}

std::string ReadFile(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    std::ostringstream text;
    text << in.rdbuf();
    return text.str();
}

// Comments and string/char literals become spaces (newlines kept), so line numbers still match.
std::string CodeOnly(const std::string& text) {
    std::string out = text;
    enum { Code, Line, Block, Str, Chr } state = Code;
    for (size_t i = 0; i < out.size(); ++i) {
        const char c = text[i];
        const char next = i + 1 < text.size() ? text[i + 1] : '\0';
        switch (state) {
        case Code:
            if (c == '/' && next == '/') {
                state = Line;
                out[i] = ' ';
            } else if (c == '/' && next == '*') {
                state = Block;
                out[i] = ' ';
            } else if (c == '"') {
                state = Str;
            } else if (c == '\'' && !(i > 0 && std::isxdigit(static_cast<unsigned char>(text[i - 1])))) {
                state = Chr; // not a digit separator (1'000)
            }
            break;
        case Line:
            if (c == '\n') {
                state = Code;
            } else {
                out[i] = ' ';
            }
            break;
        case Block:
            if (c == '*' && next == '/') {
                out[i] = out[i + 1] = ' ';
                ++i;
                state = Code;
            } else if (c != '\n') {
                out[i] = ' ';
            }
            break;
        case Str:
        case Chr:
            if (c == '\\') {
                out[i] = ' ';
                if (i + 1 < out.size() && text[i + 1] != '\n') {
                    out[++i] = ' ';
                }
            } else if (c == (state == Str ? '"' : '\'')) {
                state = Code;
            } else if (c != '\n') {
                out[i] = ' ';
            }
            break;
        }
    }
    return out;
}

std::vector<std::string> Lines(const std::string& text) {
    std::vector<std::string> lines;
    std::istringstream in(text);
    std::string line;
    while (std::getline(in, line)) {
        lines.push_back(line);
    }
    return lines;
}

uint32_t ParseHex(const std::string& s) { return static_cast<uint32_t>(std::strtoul(s.c_str(), nullptr, 16)); }

bool EndsWith(const std::string& s, const char* suffix) {
    const std::string tail = suffix;
    return s.size() >= tail.size() && s.compare(s.size() - tail.size(), tail.size(), tail) == 0;
}

struct Maps {
    std::set<uint32_t> pal, ntscU, ntscJ;
};

uint32_t g_codeAddresses = 0, g_rawLiterals = 0, g_commentPairs = 0, g_tableRows = 0;
std::set<std::pair<std::string, uint32_t>> g_rawAllowedSeen;

void CheckCodeAddress(const std::string& where, uint32_t pal, const Maps& maps) {
    ++g_codeAddresses;
    const bool midFunction = kMidFunctionHooks.count(pal) != 0;
    if (!midFunction && maps.pal.count(pal) == 0) {
        Fail(where, Hex(pal) + " is not a PAL function start");
    }
    const std::pair<Id, const std::set<uint32_t>*> regions[] = {{Id::NtscU, &maps.ntscU}, {Id::NtscJ, &maps.ntscJ}};
    for (const auto& [region, starts] : regions) {
        const char* name = region == Id::NtscU ? "NTSC-U" : "NTSC-J";
        const GuestRegion::Mapping m = GuestRegion::Map(pal, region);
        if (!m.found) {
            Fail(where, Hex(pal) + " has no " + name + " address (guest_versions.inc): the game stops at start-up there");
        } else if (!midFunction && starts->count(m.address) == 0) {
            Fail(where, Hex(pal) + " converts to " + name + " " + Hex(m.address) + ", which is not a function start there");
        }
    }
}

bool RegionDependent(uint32_t pal) {
    for (const Id region : {Id::NtscU, Id::NtscJ}) {
        const GuestRegion::Mapping m = GuestRegion::Map(pal, region);
        if (m.found && m.address != pal) {
            return true;
        }
    }
    return false;
}

void CheckFile(const fs::path& path, const std::string& rel, const Maps& maps) {
    const std::string text = ReadFile(path);
    const std::vector<std::string> lines = Lines(text);
    const std::vector<std::string> code = Lines(CodeOnly(text));

    static const std::regex registration(R"(REGISTER_[A-Z_]+\(\s*0x([0-9A-Fa-f]{8}))");
    static const std::regex guestCall(R"(MKW_GUEST_(?:FUNC|NEXT)\(\s*([0-9A-Fa-f]{8})\s*\))");
    static const std::regex raw(R"(0x(8[01][0-9A-Fa-f]{6})(?![0-9A-Fa-f]))");
    static const std::regex wrapped(R"((?:Translate\(|Is<|RowOf\()\s*$)");
    static const std::regex palThenUsa(R"(PAL\s*0x(8[0-9A-Fa-f]{7})\s*[,;]?\s*USA\s*0x(8[0-9A-Fa-f]{7}))");
    static const std::regex usaThenPal(R"(USA\s*0x(8[0-9A-Fa-f]{7})\s*\(PAL\s*0x(8[0-9A-Fa-f]{7})\))");

    for (size_t i = 0; i < code.size(); ++i) {
        const std::string where = rel + ":" + std::to_string(i + 1);
        std::string line = code[i];
        for (const std::regex* re : {&registration, &guestCall}) {
            for (std::sregex_iterator it(line.begin(), line.end(), *re), end; it != end; ++it) {
                CheckCodeAddress(where, ParseHex((*it)[1].str()), maps);
            }
        }
        // The registrations' own literals are checked above; take them out before the raw-literal pass.
        line = std::regex_replace(line, registration, "REGISTER_(");
        for (std::sregex_iterator it(line.begin(), line.end(), raw), end; it != end; ++it) {
            const uint32_t value = ParseHex((*it)[1].str());
            if (!RegionDependent(value)) {
                continue;
            }
            // The named-address table (docs/8-player/40-backlog.md Q5) is where PAL identities live on purpose: code
            // reads them through MKW_ADDR (converted where used), or as a PAL-only value such as
            // deterministic_clock.cpp's hash seeds. Each row must convert to NTSC-U and NTSC-J.
            if (EndsWith(rel, "hle/mkw/guest_addresses.h")) {
                ++g_tableRows;
                for (const Id region : {Id::NtscU, Id::NtscJ}) {
                    if (!GuestRegion::Map(value, region).found) {
                        Fail(where, "named address 0x" + Hex(value) + " has no " +
                                        (region == Id::NtscU ? "NTSC-U" : "NTSC-J") + " counterpart in guest_versions.inc");
                    }
                }
                continue;
            }
            ++g_rawLiterals;
            if (std::regex_search(line.substr(0, static_cast<size_t>(it->position())), wrapped)) {
                continue; // converted where it is used
            }
            bool allowed = false;
            for (const RawAllowed& a : kRawAllowed) {
                if (a.value == value && EndsWith(rel, a.fileSuffix)) {
                    allowed = true;
                    g_rawAllowedSeen.insert({a.fileSuffix, a.value});
                }
            }
            if (!allowed) {
                Fail(where, "raw region-specific address 0x" + Hex(value) +
                                ": use MKW_GADDR / GuestRegion::Translate, or list it in kRawAllowed with the reason");
            }
        }
    }
    for (size_t i = 0; i < lines.size(); ++i) {
        const std::string& line = lines[i];
        const auto check = [&](uint32_t pal, uint32_t usa) {
            ++g_commentPairs;
            const GuestRegion::Mapping m = GuestRegion::Map(pal, Id::NtscU);
            if (m.found && m.address != usa) {
                Fail(rel + ":" + std::to_string(i + 1), "comment pairs PAL 0x" + Hex(pal) + " with USA 0x" + Hex(usa) +
                                                            ", but it converts to USA 0x" + Hex(m.address));
            }
        };
        for (std::sregex_iterator it(line.begin(), line.end(), palThenUsa), end; it != end; ++it) {
            check(ParseHex((*it)[1].str()), ParseHex((*it)[2].str()));
        }
        for (std::sregex_iterator it(line.begin(), line.end(), usaThenPal), end; it != end; ++it) {
            check(ParseHex((*it)[2].str()), ParseHex((*it)[1].str()));
        }
    }
}

} // namespace

int main(int argc, char** argv) {
    if (argc < 2) {
        std::fprintf(stderr, "usage: %s <repository root>\n", argv[0]);
        return 2;
    }
    const fs::path root = argv[1];
    Maps maps;
    maps.pal = LoadMap(root / "projects/mkwii/MAP.txt");
    maps.ntscU = LoadMap(root / "projects/mkwii-ntsc-u/MAP.txt");
    maps.ntscJ = LoadMap(root / "projects/mkwii-ntsc-j/MAP.txt");

    uint32_t files = 0;
    for (const char* dir : {"runtime/src", "runtime/include"}) {
        for (const auto& entry : fs::recursive_directory_iterator(root / dir)) {
            const fs::path& p = entry.path();
            const std::string ext = p.extension().string();
            if (!entry.is_regular_file() || (ext != ".cpp" && ext != ".h" && ext != ".hpp" && ext != ".inc") ||
                p.filename() == "guest_versions.inc") {
                continue;
            }
            std::string rel = fs::relative(p, root).generic_string();
            CheckFile(p, rel, maps);
            ++files;
        }
    }
    for (const RawAllowed& a : kRawAllowed) {
        if (g_rawAllowedSeen.count({a.fileSuffix, a.value}) == 0) {
            Fail(std::string("kRawAllowed ") + a.fileSuffix, "0x" + Hex(a.value) + " no longer appears: remove the entry");
        }
    }

    std::printf("region address test: %u files; %u hook/call addresses checked against PAL, NTSC-U and NTSC-J "
                "(%zu / %zu / %zu function starts); %u region-specific raw literals; %u named-address table rows; "
                "%u PAL/USA comment pairs\n",
                files, g_codeAddresses, maps.pal.size(), maps.ntscU.size(), maps.ntscJ.size(), g_rawLiterals,
                g_tableRows, g_commentPairs);
    for (const Failure& f : g_failures) {
        std::printf("FAIL %s: %s\n", f.where.c_str(), f.what.c_str());
    }
    if (files == 0 || g_codeAddresses == 0) {
        std::printf("FAIL: nothing was checked (wrong repository root?)\n");
        return 1;
    }
    std::printf("%s\n", g_failures.empty() ? "PASS" : "FAILED");
    return g_failures.empty() ? 0 : 1;
}
