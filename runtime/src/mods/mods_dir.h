#pragma once

// The data-mod folder (docs/8-player/51-mod-support.md section 4).
//
// MKW_MODS_DIR=<folder> (off by default). Every immediate subfolder is one mod, applied in name order, so a
// later name wins on the same file. A subfolder shaped like the disc's files/ tree replaces disc files of the
// same path; one with Riivolution XML is read as a Riivolution pack (riivolution.cpp does both).

#include <cstddef>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace ModsDir {

// The mod subfolders of `dir`, sorted by name. Hidden folders (leading '.') are skipped. Empty when `dir` is
// not a folder.
std::vector<std::filesystem::path> ListModFolders(const std::filesystem::path& dir);

// ListModFolders(MKW_MODS_DIR), read once; empty when the switch is unset or empty. Logs the folder and the
// mods found the first time.
const std::vector<std::filesystem::path>& Roots();

struct ModFiles {
    std::filesystem::path root;
    std::vector<std::string> replaced;  // disc paths ("/Race/Course/x.szs") this mod replaces
    std::vector<std::string> added;     // paths not on the disc
};

struct Report {
    std::vector<ModFiles> mods;
    // Disc paths two or more mods provide, with the mod that wins (the last in name order).
    std::vector<std::pair<std::string, std::filesystem::path>> clashes;
};

// What each disc-shaped mod folder provides. `onDisc` says whether a disc path exists on the clean disc.
// Riivolution packs (a riivolution/ or xml/ folder at the root) are listed with no files: their XML decides.
Report Survey(const std::vector<std::filesystem::path>& roots,
              const std::function<bool(const std::string& discPath)>& onDisc);

// Logs a Report: one line per mod with counts and up to the first 8 paths, and one line per clash.
void LogReport(const Report& report);

} // namespace ModsDir
