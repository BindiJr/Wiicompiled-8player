// See mods_dir.h.
#include "mods_dir.h"

#include "env_switches.h"
#include "runtime_config.h"
#include "runtime_log.h"

#include <algorithm>
#include <map>
#include <system_error>

namespace ModsDir {
namespace {

std::string Utf8(const std::filesystem::path& path) {
    const std::u8string text = path.u8string();
    return std::string(text.begin(), text.end());
}

bool IsRiivolutionPack(const std::filesystem::path& root) {
    std::error_code ec;
    return std::filesystem::is_directory(root / "riivolution", ec) || std::filesystem::is_directory(root / "xml", ec);
}

} // namespace

std::vector<std::filesystem::path> ListModFolders(const std::filesystem::path& dir) {
    std::vector<std::filesystem::path> out;
    std::error_code ec;
    if (dir.empty() || !std::filesystem::is_directory(dir, ec)) {
        return out;
    }
    for (std::filesystem::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code typeEc;
        if (!it->is_directory(typeEc)) {
            continue;
        }
        const std::string name = Utf8(it->path().filename());
        if (name.empty() || name[0] == '.') {
            continue;
        }
        out.push_back(it->path());
    }
    std::sort(out.begin(), out.end(),
              [](const std::filesystem::path& a, const std::filesystem::path& b) { return a.filename() < b.filename(); });
    return out;
}

const std::vector<std::filesystem::path>& Roots() {
    static const std::vector<std::filesystem::path> roots = [] {
        const char* value = EnvSwitches::Get("MKW_MODS_DIR");
        if (value == nullptr || value[0] == '\0') {
            return std::vector<std::filesystem::path>{};
        }
        const std::filesystem::path dir = RuntimeConfigFile::PathFromUtf8(value);
        std::vector<std::filesystem::path> found = ListModFolders(dir);
        std::error_code ec;
        if (!std::filesystem::is_directory(dir, ec)) {
            RT_LOGF(RT_TAG_MOD, "mods: MKW_MODS_DIR=%s is not a folder; no data mods loaded\n", value);
        } else {
            RT_LOGF(RT_TAG_MOD, "mods: %zu mod folder(s) in %s\n", found.size(), value);
            for (const auto& root : found) {
                RT_LOGF(RT_TAG_MOD, "mods:   %s\n", Utf8(root.filename()).c_str());
            }
        }
        return found;
    }();
    return roots;
}

Report Survey(const std::vector<std::filesystem::path>& roots,
              const std::function<bool(const std::string& discPath)>& onDisc) {
    Report report;
    std::map<std::string, std::vector<std::filesystem::path>> providers;
    for (const auto& root : roots) {
        ModFiles mod;
        mod.root = root;
        if (!IsRiivolutionPack(root)) {
            std::error_code ec;
            for (std::filesystem::recursive_directory_iterator it(root, ec), end; !ec && it != end; it.increment(ec)) {
                std::error_code typeEc;
                if (!it->is_regular_file(typeEc)) {
                    continue;
                }
                std::string discPath = "/" + Utf8(it->path().lexically_relative(root).generic_u8string());
                (onDisc(discPath) ? mod.replaced : mod.added).push_back(discPath);
                providers[discPath].push_back(root);
            }
            std::sort(mod.replaced.begin(), mod.replaced.end());
            std::sort(mod.added.begin(), mod.added.end());
        }
        report.mods.push_back(std::move(mod));
    }
    for (const auto& [path, by] : providers) {
        if (by.size() > 1) {
            report.clashes.emplace_back(path, by.back());
        }
    }
    return report;
}

void LogReport(const Report& report) {
    constexpr size_t kListed = 8;
    for (const ModFiles& mod : report.mods) {
        const std::string name = Utf8(mod.root.filename());
        if (IsRiivolutionPack(mod.root)) {
            RT_LOGF(RT_TAG_MOD, "mods: %s is a Riivolution pack; its XML decides which files it replaces\n",
                    name.c_str());
            continue;
        }
        RT_LOGF(RT_TAG_MOD, "mods: %s replaces %zu disc file(s), adds %zu\n", name.c_str(), mod.replaced.size(),
                mod.added.size());
        for (size_t i = 0; i < mod.replaced.size() && i < kListed; ++i) {
            RT_LOGF(RT_TAG_MOD, "mods:   replaced %s\n", mod.replaced[i].c_str());
        }
        for (size_t i = 0; i < mod.added.size() && i < kListed; ++i) {
            RT_LOGF(RT_TAG_MOD, "mods:   added %s\n", mod.added[i].c_str());
        }
    }
    for (const auto& [path, winner] : report.clashes) {
        RT_LOGF(RT_TAG_MOD, "mods: more than one mod provides %s; %s wins (last in name order)\n", path.c_str(),
                Utf8(winner.filename()).c_str());
    }
}

} // namespace ModsDir
