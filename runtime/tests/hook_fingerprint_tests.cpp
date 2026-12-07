// Host test for the mod-support groundwork (docs/8-player/51-mod-support.md): hook fingerprints and the
// data-mod folder survey. No game files needed.
#include "hook_fingerprints.h"
#include "mods_dir.h"

#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace {

int g_failures = 0;

void Check(bool ok, const std::string& what) {
    if (!ok) {
        std::printf("  FAIL: %s\n", what.c_str());
        ++g_failures;
    }
}

using HookFingerprints::Row;

// A fake guest: PAL addresses map to themselves, bytes come from a map of address -> buffer.
struct FakeGuest {
    std::map<uint32_t, std::vector<uint8_t>> code;

    HookFingerprints::MapAddressFn Map() const {
        return [](uint32_t pal, uint32_t& address) {
            address = pal;
            return pal != 0xDEAD0000u;  // one address "outside the region map"
        };
    }
    HookFingerprints::ReadFn Read() const {
        return [this](uint32_t address, uint32_t size) -> const uint8_t* {
            const auto it = code.find(address);
            return it != code.end() && it->second.size() >= size ? it->second.data() : nullptr;
        };
    }
};

void Fnv1aMatchesKnownValues() {
    using HookFingerprints::Fnv1a64;
    Check(Fnv1a64(nullptr, 0) == 0xCBF29CE484222325ull, "FNV-1a 64 of nothing is the offset basis");
    const uint8_t a[] = {'a'};
    Check(Fnv1a64(a, 1) == 0xAF63DC4C8601EC8Cull, "FNV-1a 64 of \"a\"");
}

void StockBytesAllMatch() {
    FakeGuest guest;
    guest.code[0x80001000] = {0x94, 0x21, 0xFF, 0xF0, 0x4E, 0x80, 0x00, 0x20};  // stwu r1,-16(r1); blr
    guest.code[0x80002000] = {0x38, 0x60, 0x00, 0x01, 0x4E, 0x80, 0x00, 0x20};  // li r3,1; blr
    const Row rows[] = {
        {0x80001000, 8, HookFingerprints::Fnv1a64(guest.code[0x80001000].data(), 8), true, true, "Hooked8P"},
        {0x80002000, 8, HookFingerprints::Fnv1a64(guest.code[0x80002000].data(), 8), false, false, "HookedOs"},
    };
    const auto mismatches = HookFingerprints::Compare(rows, 2, guest.Map(), guest.Read());
    Check(mismatches.empty(), "stock bytes: every hook matches");
}

void ChangedConstantIsReportedAsConflict() {
    FakeGuest guest;
    guest.code[0x80002000] = {0x38, 0x60, 0x00, 0x01, 0x4E, 0x80, 0x00, 0x20};
    const Row rows[] = {
        {0x80002000, 8, HookFingerprints::Fnv1a64(guest.code[0x80002000].data(), 8), true, false, "RaceThing"},
    };
    guest.code[0x80002000][3] = 0x02;  // a mod changes li r3,1 to li r3,2
    const auto mismatches = HookFingerprints::Compare(rows, 1, guest.Map(), guest.Read());
    Check(mismatches.size() == 1 && !mismatches[0].unreadable, "a changed byte is one conflict");
    if (mismatches.size() == 1) {
        const std::string line = HookFingerprints::Describe(mismatches[0]);
        Check(line.find("CONFLICT") != std::string::npos, "the line says CONFLICT");
        Check(line.find("0x80002000") != std::string::npos, "the line names the address");
        Check(line.find("RaceThing") != std::string::npos, "the line names the hook");
        Check(line.find("8-player hook") != std::string::npos, "the line says it is an 8-player hook");
        Check(line.find("lost") != std::string::npos, "a replaced function says the mod's change is lost");
    }
}

void UnmappedOrUnreadableIsNotAConflict() {
    FakeGuest guest;
    const Row rows[] = {
        {0xDEAD0000u, 8, 0, true, false, "NotInRegion"},
        {0x80003000u, 8, 0, false, false, "NoBytes"},
    };
    const auto mismatches = HookFingerprints::Compare(rows, 2, guest.Map(), guest.Read());
    Check(mismatches.size() == 2 && mismatches[0].unreadable && mismatches[1].unreadable,
          "unmapped and unreadable rows are reported as unreadable, not as conflicts");
}

// The committed tables: sorted, unique, sane sizes. An empty table is allowed (region not generated yet).
#define MKW_HOOK_FP(pal, size, hash, eightPlayer, wrapper, name) \
    {0x##pal##u, size##u, 0x##hash##ull, eightPlayer != 0, wrapper != 0, name},
const Row kPalRows[] = {
#include "hook_fingerprints_pal.inc"
    {0, 0, 0, false, false, nullptr}};
const Row kNtscURows[] = {
#include "hook_fingerprints_ntsc_u.inc"
    {0, 0, 0, false, false, nullptr}};
const Row kNtscJRows[] = {
#include "hook_fingerprints_ntsc_j.inc"
    {0, 0, 0, false, false, nullptr}};
#undef MKW_HOOK_FP

void CheckTable(const char* region, const Row* rows, size_t countWithTerminator) {
    const size_t count = countWithTerminator - 1;
    size_t eightPlayer = 0;
    for (size_t i = 0; i < count; ++i) {
        eightPlayer += rows[i].eightPlayer ? 1 : 0;
        Check(rows[i].size > 0 && rows[i].size <= 0x10000, std::string(region) + " row has a sane size");
        Check(rows[i].name != nullptr && rows[i].name[0] != '\0', std::string(region) + " row has a name");
        if (i > 0) {
            Check(rows[i - 1].palAddress < rows[i].palAddress, std::string(region) + " table is sorted and unique");
        }
    }
    std::printf("  %s hook fingerprint table: %zu row(s), %zu 8-player\n", region, count, eightPlayer);
}

void CommittedTablesAreWellFormed() {
    CheckTable("PAL", kPalRows, std::size(kPalRows));
    CheckTable("NTSC-U", kNtscURows, std::size(kNtscURows));
    CheckTable("NTSC-J", kNtscJRows, std::size(kNtscJRows));
}

void WriteFile(const std::filesystem::path& path, const char* text) {
    std::filesystem::create_directories(path.parent_path());
    std::ofstream(path, std::ios::binary) << text;
}

void ModsFolderSurvey() {
    namespace fs = std::filesystem;
    const fs::path dir = fs::temp_directory_path() / "mkw_mods_dir_test";
    std::error_code ec;
    fs::remove_all(dir, ec);
    WriteFile(dir / "20-later" / "Race" / "Course" / "castle_course.szs", "b");
    WriteFile(dir / "10-first" / "Race" / "Course" / "castle_course.szs", "a");
    WriteFile(dir / "10-first" / "Scene" / "UI" / "NewThing.szs", "n");
    WriteFile(dir / "30-pack" / "riivolution" / "pack.xml", "<wiidisc/>");
    WriteFile(dir / ".hidden" / "x.szs", "h");
    WriteFile(dir / "loose_file.szs", "l");

    const auto roots = ModsDir::ListModFolders(dir);
    Check(roots.size() == 3, "three mod folders (hidden folder and loose file skipped)");
    if (roots.size() == 3) {
        Check(roots[0].filename() == "10-first" && roots[1].filename() == "20-later" &&
                  roots[2].filename() == "30-pack",
              "mod folders are in name order");
    }

    const std::set<std::string> disc = {"/Race/Course/castle_course.szs"};
    const auto report = ModsDir::Survey(roots, [&](const std::string& p) { return disc.count(p) != 0; });
    Check(report.mods.size() == 3, "one survey entry per mod");
    if (report.mods.size() == 3) {
        Check(report.mods[0].replaced == std::vector<std::string>{"/Race/Course/castle_course.szs"},
              "10-first replaces the course");
        Check(report.mods[0].added == std::vector<std::string>{"/Scene/UI/NewThing.szs"}, "10-first adds a file");
        Check(report.mods[2].replaced.empty() && report.mods[2].added.empty(),
              "a Riivolution pack is left to its XML");
    }
    Check(report.clashes.size() == 1 && report.clashes[0].first == "/Race/Course/castle_course.szs" &&
              report.clashes[0].second.filename() == "20-later",
          "two mods with the same file: the clash is reported and the later name wins");

    Check(ModsDir::ListModFolders(dir / "missing").empty(), "a missing folder gives no mods");
    fs::remove_all(dir, ec);
}

} // namespace

int main() {
    Fnv1aMatchesKnownValues();
    StockBytesAllMatch();
    ChangedConstantIsReportedAsConflict();
    UnmappedOrUnreadableIsNotAConflict();
    CommittedTablesAreWellFormed();
    ModsFolderSurvey();
    if (g_failures != 0) {
        std::printf("hook_fingerprint_tests: %d failure(s)\n", g_failures);
        return 1;
    }
    std::printf("hook_fingerprint_tests: all passed\n");
    return 0;
}
