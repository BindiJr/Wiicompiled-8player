// Problem reports (problem_report.h): everything needed to look into a bad session from another PC,
// gathered into one folder on the desktop and zipped. Asked for after an 8-player playtest on a TV
// PC, where the logs were on a machine the developer could not reach (Dec 4, 2026).
#include "problem_report.h"

#include "runtime_config.h"
#include "runtime_log.h"
#include "system_bridge.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <ctime>
#include <fstream>
#include <mutex>
#include <thread>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#include <shlobj.h>
#endif

namespace ProblemReport {
namespace {

// Never destroyed: the report worker is detached and may still run while static destructors run at
// std::exit.
std::mutex& g_statusMutex = *new std::mutex;
std::string& g_status = *new std::string;
std::chrono::steady_clock::time_point g_statusTime{};
std::atomic_bool g_busy{false};

void SetStatus(std::string text) {
    std::lock_guard lock{g_statusMutex};
    g_status = std::move(text);
    g_statusTime = std::chrono::steady_clock::now();
}

std::string Timestamp() {
    const std::time_t now = std::time(nullptr);
    std::tm local{};
#ifdef _WIN32
    localtime_s(&local, &now);
#else
    localtime_r(&now, &local);
#endif
    char buffer[32];
    std::strftime(buffer, sizeof(buffer), "%Y%m%d-%H%M%S", &local);
    return buffer;
}

// The desktop, or the Logs folder when there is none (Linux without XDG desktop, sandboxed runs).
std::filesystem::path ReportRoot() {
#ifdef _WIN32
    PWSTR rawPath = nullptr;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Desktop, 0, nullptr, &rawPath)) && rawPath) {
        std::filesystem::path desktop{rawPath};
        CoTaskMemFree(rawPath);
        std::error_code ec;
        if (std::filesystem::is_directory(desktop, ec)) {
            return desktop;
        }
    }
#else
    if (const char* home = std::getenv("HOME"); home && *home) {
        std::filesystem::path desktop = std::filesystem::path(home) / "Desktop";
        std::error_code ec;
        if (std::filesystem::is_directory(desktop, ec)) {
            return desktop;
        }
    }
#endif
    return RuntimeConfigFile::ApplicationDataDirectory() / "Logs";
}

bool SkipFile(const std::filesystem::path& file) {
    // The guest memory snapshots (mem1.bin, mem1.bin.mem2 at 256 MB, ...) stay in the log folder;
    // the report says where. Anything else that large stays too.
    const auto name = file.filename().string();
    if (name.rfind("mem1.bin", 0) == 0 || name.rfind("mem2.bin", 0) == 0) {
        return true;
    }
    std::error_code ec;
    const auto size = std::filesystem::file_size(file, ec);
    return !ec && size > (64ull << 20);
}

void CopyRunFolder(const std::filesystem::path& from, const std::filesystem::path& to, bool everything) {
    std::error_code ec;
    std::filesystem::create_directories(to, ec);
    for (const auto& entry : std::filesystem::directory_iterator(from, ec)) {
        if (!entry.is_regular_file(ec) || SkipFile(entry.path())) {
            continue;
        }
        const auto name = entry.path().filename().string();
        // Older runs: the transcript and crash files only.
        if (!everything && name != "console.log" && name.rfind("crash", 0) != 0) {
            continue;
        }
        std::filesystem::copy_file(entry.path(), to / name, std::filesystem::copy_options::overwrite_existing, ec);
    }
}

void WriteSummary(const std::filesystem::path& folder, std::string_view reason,
                  const std::filesystem::path& runDirectory) {
    std::ofstream out(folder / "report.txt", std::ios::out | std::ios::trunc);
    out << "WiiCompiled problem report\n";
    out << "reason: " << reason << "\n";
    out << "created: " << Timestamp() << "\n";
    out << "this run's log folder: " << RuntimeConfigFile::PathToUtf8(runDirectory) << "\n";
#ifdef _WIN32
    wchar_t exePath[MAX_PATH]{};
    GetModuleFileNameW(nullptr, exePath, MAX_PATH);
    out << "exe: " << RuntimeConfigFile::PathToUtf8(std::filesystem::path{exePath}) << "\n";
    SYSTEM_INFO info{};
    GetNativeSystemInfo(&info);
    out << "logical CPUs: " << info.dwNumberOfProcessors << "\n";
    MEMORYSTATUSEX memory{.dwLength = sizeof(MEMORYSTATUSEX)};
    if (GlobalMemoryStatusEx(&memory)) {
        out << "RAM: " << (memory.ullTotalPhys >> 20) << " MB, " << (memory.ullAvailPhys >> 20) << " MB free\n";
    }
#endif
    out << "\nFolders: run-0 is this run (every file except the guest memory snapshots), run-1.. are the "
           "previous runs (console.log and crash files). The GPU, controllers and settings are in each "
           "run's console.log; Config.toml is the settings file at the time of the report.\n";
}

std::filesystem::path Build(std::string_view reason) {
    const std::filesystem::path runDirectory = RuntimeCrash::RunLogDirectory();
    const std::filesystem::path folder = ReportRoot() / ("WiiCompiled-report-" + Timestamp());
    std::error_code ec;
    std::filesystem::create_directories(folder, ec);
    if (ec) {
        return {};
    }
    CopyRunFolder(runDirectory, folder / "run-0", true);

    // The three newest other runs, newest first.
    std::vector<std::filesystem::directory_entry> runs;
    for (const auto& entry : std::filesystem::directory_iterator(runDirectory.parent_path(), ec)) {
        if (entry.is_directory(ec) && entry.path() != runDirectory) {
            runs.push_back(entry);
        }
    }
    std::sort(runs.begin(), runs.end(), [](const auto& a, const auto& b) {
        std::error_code e1, e2;
        return a.last_write_time(e1) > b.last_write_time(e2);
    });
    for (size_t i = 0; i < runs.size() && i < 3; ++i) {
        CopyRunFolder(runs[i].path(), folder / ("run-" + std::to_string(i + 1)), false);
    }

    const auto config = RuntimeConfigFile::ApplicationDataDirectory() / "Config.toml";
    std::filesystem::copy_file(config, folder / "Config.toml", std::filesystem::copy_options::overwrite_existing, ec);
    WriteSummary(folder, reason, runDirectory);
    return folder;
}

#ifdef _WIN32
// Windows 10/11 ship bsdtar as tar.exe, which writes zip files (-a picks the format from the name).
bool Zip(const std::filesystem::path& folder) {
    std::wstring command = L"tar.exe -a -c -f \"" + folder.filename().wstring() + L".zip\" \"" +
                           folder.filename().wstring() + L"\"";
    STARTUPINFOW startup{.cb = sizeof(STARTUPINFOW)};
    PROCESS_INFORMATION process{};
    const std::wstring workDir = folder.parent_path().wstring();
    if (!CreateProcessW(nullptr, command.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr,
                        workDir.c_str(), &startup, &process)) {
        return false;
    }
    const DWORD wait = WaitForSingleObject(process.hProcess, 60'000);
    DWORD code = 1;
    GetExitCodeProcess(process.hProcess, &code);
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    return wait == WAIT_OBJECT_0 && code == 0;
}
#endif

} // namespace

void RequestAsync(std::string_view reason) {
    if (g_busy.exchange(true)) {
        return;
    }
    RT_LOGF("report", "problem report requested (%.*s): this is the moment the player flagged%c",
            static_cast<int>(reason.size()), reason.data(), 10);
    SetStatus("Saving problem report...");
    std::thread([reasonText = std::string(reason)] {
        // The marker goes through the stdout pipe into console.log; give it a moment to land.
        std::this_thread::sleep_for(std::chrono::milliseconds(500));
        std::string status;
        try {
            const auto folder = Build(reasonText);
            if (folder.empty()) {
                status = "Problem report failed: could not create the folder";
            } else {
                std::filesystem::path shown = folder;
#ifdef _WIN32
                if (Zip(folder)) {
                    shown = folder.parent_path() / (folder.filename().string() + ".zip");
                }
#endif
                status = "Problem report saved: " + RuntimeConfigFile::PathToUtf8(shown);
                RT_LOGF("report", "%s%c", status.c_str(), 10);
            }
        } catch (...) {
            status = "Problem report failed";
        }
        SetStatus(std::move(status));
        g_busy.store(false);
    }).detach();
}

std::filesystem::path SaveNow(std::string_view reason) noexcept {
    try {
        return Build(reason);
    } catch (...) {
        return {};
    }
}

std::string LastStatus() {
    std::lock_guard lock{g_statusMutex};
    return g_status;
}

double SecondsSinceStatus() {
    std::lock_guard lock{g_statusMutex};
    return std::chrono::duration<double>(std::chrono::steady_clock::now() - g_statusTime).count();
}

} // namespace ProblemReport
