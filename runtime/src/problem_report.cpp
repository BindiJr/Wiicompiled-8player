// Problem reports (problem_report.h): everything needed to look into a bad session from another PC,
// gathered into one folder on the desktop and zipped. Asked for after an 8-player playtest on a TV
// PC, where the logs were on a machine the developer could not reach (Dec 4, 2026).
#include "problem_report.h"

#include "runtime_config.h"
#include "runtime_log.h"
#include "system_bridge.h"

#include <algorithm>
#include <atomic>
#include <cstdlib>
#include <chrono>
#include <cstdio>
#include <ctime>
#include <fstream>
#include <mutex>
#include <thread>
#include <vector>

#ifndef _WIN32
#include <unistd.h>
extern char** environ;
#endif

#ifdef _WIN32
#include <windows.h>
#include <shlobj.h>
#endif

namespace ProblemReport {
namespace {

std::atomic_bool g_headlessRun{false};

// Test switches still set after EnvSwitches::Apply (which drops them outside --headless unless
// MKW_ALLOW_TEST_SWITCHES=1): any MKW_TEST_* or MKW_ALLOW_TEST_SWITCHES with a value.
bool TestSwitchesSet() {
    static const bool set = [] {
#ifdef _WIN32
        char** env = _environ;
#else
        char** env = environ;
#endif
        for (; env != nullptr && *env != nullptr; ++env) {
            const std::string_view entry(*env);
            const auto equals = entry.find('=');
            if (equals == std::string_view::npos || equals + 1 == entry.size()) {
                continue;
            }
            const std::string_view name = entry.substr(0, equals);
            if (name.rfind("MKW_TEST_", 0) == 0 ||
                (name == "MKW_ALLOW_TEST_SWITCHES" && entry.substr(equals + 1) != "0")) {
                return true;
            }
        }
        return false;
    }();
    return set;
}

// Never destroyed: the report worker is detached and may still run while static destructors run at
// std::exit.
std::mutex& g_statusMutex = *new std::mutex;
std::string& g_status = *new std::string;
std::chrono::steady_clock::time_point g_statusTime{};
std::atomic_bool g_busy{false};
std::filesystem::path& g_lastSaved = *new std::filesystem::path;
// Whether g_lastSaved holds the logs themselves (false: the crash path's report.txt with links only).
bool g_lastSavedFull = false;
std::string& g_lastReason = *new std::string;

constexpr std::string_view kIssueBase = "https://github.com/BindiJr/Wiicompiled-8player/issues/new";
// GitHub refuses (414) much past 8 KB of URL; the form fields stay well under it.
constexpr size_t kMaxFieldBytes = 1800;

void SetStatus(std::string text) {
    std::lock_guard lock{g_statusMutex};
    g_status = std::move(text);
    g_statusTime = std::chrono::steady_clock::now();
}

// Local time to the millisecond: 20261206-142501-123.
std::string Timestamp() {
    const auto now = std::chrono::system_clock::now();
    const std::time_t seconds = std::chrono::system_clock::to_time_t(now);
    const auto millis =
        std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()).count() % 1000;
    std::tm local{};
#ifdef _WIN32
    localtime_s(&local, &seconds);
#else
    localtime_r(&seconds, &local);
#endif
    char buffer[32];
    std::strftime(buffer, sizeof(buffer), "%Y%m%d-%H%M%S", &local);
    char withMillis[48];
    std::snprintf(withMillis, sizeof(withMillis), "%s-%03d", buffer, static_cast<int>(millis));
    return withMillis;
}

// A report folder's name: the time to the millisecond and the process id, so an F8 report and a
// crash report in the same second (or two game instances) never share a folder (audit B5).
std::string FolderName() {
#ifdef _WIN32
    const unsigned long pid = GetCurrentProcessId();
#else
    const unsigned long pid = static_cast<unsigned long>(getpid());
#endif
    return "WiiCompiled-report-" + Timestamp() + "-p" + std::to_string(pid);
}

// The desktop, or the Logs folder when there is none (Linux without XDG desktop, sandboxed runs) or
// in a test run (IsTestRun: automated runs leave nothing on the player's desktop).
std::filesystem::path ReportRoot() {
    if (IsTestRun()) {
        return RuntimeConfigFile::ApplicationDataDirectory() / "Logs";
    }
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

// The three newest other runs, newest first.
std::vector<std::filesystem::path> PreviousRuns(const std::filesystem::path& runDirectory) {
    std::error_code ec;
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
    std::vector<std::filesystem::path> newest;
    for (size_t i = 0; i < runs.size() && i < 3; ++i) {
        newest.push_back(runs[i].path());
    }
    return newest;
}

std::filesystem::path ConfigPath() { return RuntimeConfigFile::ApplicationDataDirectory() / "Config.toml"; }

// copied: the logs are in the folder (run-0.., Config.toml). Otherwise (the crash handler's report)
// it lists where they are instead.
void WriteSummary(const std::filesystem::path& folder, std::string_view reason,
                  const std::filesystem::path& runDirectory, const std::vector<std::filesystem::path>& previous,
                  bool copied) {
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
    if (copied) {
        out << "\nFolders: run-0 is this run (every file except the guest memory snapshots), run-1.. are the "
               "previous runs (console.log and crash files). The GPU, controllers and settings are in each "
               "run's console.log; Config.toml is the settings file at the time of the report.\n";
        return;
    }
    // Written from the crash handler: copying the logs there could take long on a crashing process,
    // so the report points at them instead. Reporting the crash on GitHub copies them in.
    out << "\nThe logs were not copied into this folder (it was written while the game was crashing). They "
           "are here; copy these folders along with this file:\n";
    out << "this run: " << RuntimeConfigFile::PathToUtf8(runDirectory) << "\n";
    for (size_t i = 0; i < previous.size(); ++i) {
        out << "previous run " << (i + 1) << ": " << RuntimeConfigFile::PathToUtf8(previous[i]) << "\n";
    }
    out << "settings: " << RuntimeConfigFile::PathToUtf8(ConfigPath()) << "\n";
}

void RememberSaved(const std::filesystem::path& path, bool full, std::string_view reason) {
    std::lock_guard lock{g_statusMutex};
    g_lastSaved = path;
    g_lastSavedFull = full;
    g_lastReason = reason;
}

// Copies the logs into `folder` and (re)writes its report.txt.
void FillFolder(const std::filesystem::path& folder, std::string_view reason) {
    const std::filesystem::path runDirectory = RuntimeCrash::RunLogDirectory();
    const auto previous = PreviousRuns(runDirectory);
    CopyRunFolder(runDirectory, folder / "run-0", true);
    for (size_t i = 0; i < previous.size(); ++i) {
        CopyRunFolder(previous[i], folder / ("run-" + std::to_string(i + 1)), false);
    }
    std::error_code ec;
    std::filesystem::copy_file(ConfigPath(), folder / "Config.toml", std::filesystem::copy_options::overwrite_existing,
                               ec);
    WriteSummary(folder, reason, runDirectory, previous, true);
}

// copyLogs false: report.txt only, with the paths of the logs (for the crash handler).
std::filesystem::path Build(std::string_view reason, bool copyLogs) {
    const std::filesystem::path folder = ReportRoot() / FolderName();
    std::error_code ec;
    std::filesystem::create_directories(folder, ec);
    if (ec) {
        return {};
    }
    if (copyLogs) {
        FillFolder(folder, reason);
    } else {
        const std::filesystem::path runDirectory = RuntimeCrash::RunLogDirectory();
        WriteSummary(folder, reason, runDirectory, PreviousRuns(runDirectory), false);
    }
    RememberSaved(folder, copyLogs, reason);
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
    if (wait == WAIT_OBJECT_0) {
        GetExitCodeProcess(process.hProcess, &code);
    } else {
        // Timed out (audit B5): stop tar and drop its half-written zip; the folder is still there.
        TerminateProcess(process.hProcess, 1);
        WaitForSingleObject(process.hProcess, 5'000);
        std::error_code ec;
        std::filesystem::remove(folder.parent_path() / (folder.filename().wstring() + L".zip"), ec);
    }
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    return wait == WAIT_OBJECT_0 && code == 0;
}
#endif


// ---- GitHub issue link ----------------------------------------------------------------------

std::string UrlEncode(std::string_view text) {
    static constexpr char kHex[] = "0123456789ABCDEF";
    std::string out;
    out.reserve(text.size() * 3);
    for (const unsigned char c : text) {
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '_' ||
            c == '.' || c == '~') {
            out.push_back(static_cast<char>(c));
        } else {
            out.push_back('%');
            out.push_back(kHex[c >> 4]);
            out.push_back(kHex[c & 15]);
        }
    }
    return out;
}

void ReplaceAllCaseless(std::string& text, std::string_view from, std::string_view to) {
    if (from.empty()) {
        return;
    }
    const auto lower = [](char c) { return (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c; };
    size_t pos = 0;
    while (pos + from.size() <= text.size()) {
        bool match = true;
        for (size_t i = 0; i < from.size() && match; ++i) {
            match = lower(text[pos + i]) == lower(from[i]);
        }
        if (match) {
            text.replace(pos, from.size(), to);
            pos += to.size();
        } else {
            ++pos;
        }
    }
}

// The issue is public: no user name, in any spelling of the profile path.
std::string Redact(std::string text) {
    if (const char* profile = std::getenv("USERPROFILE"); profile && std::string_view(profile).size() > 3) {
        std::string backslash = profile;
        std::string forward = profile;
        std::replace(forward.begin(), forward.end(), '\\', '/');
        ReplaceAllCaseless(text, backslash, "%USERPROFILE%");
        ReplaceAllCaseless(text, forward, "%USERPROFILE%");
    }
    if (const char* home = std::getenv("HOME"); home && std::string_view(home).size() > 3) {
        ReplaceAllCaseless(text, home, "~");
    }
    for (const char* variable : {"USERNAME", "USER"}) {
        if (const char* name = std::getenv(variable); name && std::string_view(name).size() >= 3) {
            ReplaceAllCaseless(text, name, "<user>");
        }
    }
    return text;
}

std::string Truncate(std::string text, size_t limit) {
    if (text.size() > limit) {
        text.resize(limit);
        text += "\n[...cut; the full logs are in the report]";
    }
    return text;
}

std::string Trim(std::string_view text) {
    while (!text.empty() && (text.front() == ' ' || text.front() == '\t')) {
        text.remove_prefix(1);
    }
    while (!text.empty() && (text.back() == ' ' || text.back() == '\r' || text.back() == '\n')) {
        text.remove_suffix(1);
    }
    return std::string(text);
}

struct LogFacts {
    std::string version;
    std::string gpu;
    std::string driver;
    std::string api;
    std::string entry; // the first crash file's "[runtime] entry:" (the guest function that was running)
    std::string crashLines;
};

// Everything comes from this run's own files, so it reads the same after any kind of crash:
// console.log's first line (main.cpp's transcript header) and aurora's "Graphics adapter
// information" block (lib/webgpu/gpu.cpp: "API:", "Device:", "Driver:" lines), and the
// "[runtime] reason/entry/details" lines of the crash_*.txt files.
LogFacts ReadLogFacts(const std::filesystem::path& runDirectory) {
    LogFacts facts;
    std::ifstream log(runDirectory / "console.log", std::ios::binary);
    std::string line;
    for (int count = 0; log && std::getline(log, line) && count < 4000; ++count) {
        const auto take = [&](std::string_view key, std::string& into) {
            const auto pos = line.find(key);
            if (into.empty() && pos != std::string::npos) {
                into = Trim(std::string_view(line).substr(pos + key.size()));
            }
        };
        take("[runtime] WiiCompiled ", facts.version);
        take("  Device: ", facts.gpu);
        take("  Driver: ", facts.driver);
        take("  API: ", facts.api);
        if (!facts.version.empty() && !facts.gpu.empty() && !facts.driver.empty()) {
            break;
        }
    }

    std::error_code ec;
    for (const auto& entry : std::filesystem::directory_iterator(runDirectory, ec)) {
        const auto name = entry.path().filename().string();
        if (name.rfind("crash_", 0) != 0 || entry.path().extension() != ".txt") {
            continue;
        }
        std::ifstream crash(entry.path(), std::ios::binary);
        facts.crashLines += "--- " + name + "\n";
        for (int count = 0; crash && std::getline(crash, line) && count < 200; ++count) {
            for (std::string_view key : {"[runtime] reason:", "[runtime] entry:", "[runtime] details:",
                                         "[runtime] guest jump target:", "[runtime] game:"}) {
                if (line.rfind(key, 0) == 0) {
                    facts.crashLines += Trim(line) + "\n";
                    if (facts.entry.empty() && key == std::string_view("[runtime] entry:")) {
                        facts.entry = Trim(std::string_view(line).substr(key.size()));
                    }
                }
            }
        }
    }
    return facts;
}

std::string WindowsVersion() {
#ifdef _WIN32
    using RtlGetVersionFn = LONG(WINAPI*)(PRTL_OSVERSIONINFOW);
    if (const HMODULE ntdll = GetModuleHandleW(L"ntdll.dll")) {
        const auto get = reinterpret_cast<RtlGetVersionFn>(GetProcAddress(ntdll, "RtlGetVersion"));
        RTL_OSVERSIONINFOW info{.dwOSVersionInfoSize = sizeof(RTL_OSVERSIONINFOW)};
        if (get && get(&info) == 0) {
            const bool eleven = info.dwMajorVersion == 10 && info.dwBuildNumber >= 22000;
            return std::string("Windows ") + (eleven ? "11" : std::to_string(info.dwMajorVersion)) + " (build " +
                   std::to_string(info.dwBuildNumber) + ")";
        }
    }
    return "Windows";
#else
    return "";
#endif
}

std::string BuildIssueUrl(IssueKind kind, std::string_view summary, const std::filesystem::path& report) {
    const LogFacts facts = ReadLogFacts(RuntimeCrash::RunLogDirectory());
    const bool crash = kind == IssueKind::Crash;

    std::string title = crash ? "[Crash] " : "[Bug] ";
    title += summary.substr(0, 80);
    if (crash && !facts.entry.empty()) {
        title += " in " + facts.entry.substr(0, 60);
    }

    // aurora writes "Device: <name> (DiscreteGPU)" and "Driver: D3D12 driver version <n>".
    std::string gpu = facts.gpu;
    if (const auto paren = gpu.rfind(" ("); paren != std::string::npos && gpu.ends_with("GPU)")) {
        gpu.resize(paren);
    }
    if (!facts.driver.empty()) {
        gpu += (gpu.empty() ? "" : ", ") + facts.driver;
    }
    if (!facts.api.empty() && facts.driver.find(facts.api) == std::string::npos) {
        gpu += " (" + facts.api + ")";
    }

    std::string logs = "Filled in by the game. Please drag ";
    logs += report.empty() ? std::string("the WiiCompiled-report zip from your desktop")
                           : report.filename().string() + " (it's on your desktop)";
    logs += " into this box too: the full logs are in it.\n\n";
    if (crash) {
        logs += "crash: " + std::string(summary) + "\n";
        logs += facts.crashLines;
    }

    std::string url(kIssueBase);
    url += "?template=";
    url += crash ? "1-crash-report.yml" : "2-bug-report.yml";
    url += "&title=" + UrlEncode(Redact(title));
    // Builds without build-fingerprint.json say "version unknown": leave the field to the player.
    if (!facts.version.empty() && facts.version.find("unknown") == std::string::npos) {
        url += "&version=" + UrlEncode(Redact(facts.version));
    }
    if (!gpu.empty()) {
        url += "&gpu=" + UrlEncode(Redact(gpu).substr(0, 200));
    }
    if (const std::string os = WindowsVersion(); !os.empty()) {
        url += "&os=" + UrlEncode(os);
    }
    url += "&logs=" + UrlEncode(Truncate(Redact(logs), kMaxFieldBytes));
    return url;
}

#ifdef _WIN32
// A child process does the opening: no COM or shell state in this (maybe crashing) process.
bool RunDetached(std::wstring command) {
    STARTUPINFOW startup{.cb = sizeof(STARTUPINFOW)};
    PROCESS_INFORMATION process{};
    if (!CreateProcessW(nullptr, command.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &startup,
                        &process)) {
        return false;
    }
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    return true;
}
#endif

} // namespace

void SetHeadless(bool headless) { g_headlessRun.store(headless, std::memory_order_relaxed); }

bool IsTestRun() { return g_headlessRun.load(std::memory_order_relaxed) || TestSwitchesSet(); }

void RequestAsync(std::string_view reason, bool openIssue) {
    if (g_busy.exchange(true)) {
        return;
    }
    RT_LOGF("report", "problem report requested (%.*s): this is the moment the player flagged%c",
            static_cast<int>(reason.size()), reason.data(), 10);
    SetStatus("Saving problem report...");
    std::thread([reasonText = std::string(reason), openIssue] {
        // The marker goes through the stdout pipe into console.log; give it a moment to land.
        std::this_thread::sleep_for(std::chrono::milliseconds(500));
        std::string status;
        try {
            const auto folder = Build(reasonText, true);
            if (folder.empty()) {
                status = "Problem report failed: could not create the folder";
            } else {
                std::filesystem::path shown = folder;
#ifdef _WIN32
                if (Zip(folder)) {
                    shown = folder.parent_path() / (folder.filename().string() + ".zip");
                }
#endif
                RememberSaved(shown, true, reasonText);
                status = "Problem report saved: " + RuntimeConfigFile::PathToUtf8(shown);
                RT_LOGF("report", "%s%c", status.c_str(), 10);
                if (openIssue) {
                    OpenIssuePage(IssueKind::Bug, "", shown);
                    status += " - the GitHub form is open in your browser";
                }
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
        return Build(reason, false);
    } catch (...) {
        return {};
    }
}

std::filesystem::path LastSaved() {
    std::lock_guard lock{g_statusMutex};
    return g_lastSaved;
}

void OpenIssuePage(IssueKind kind, std::string_view summary, const std::filesystem::path& report) noexcept {
    try {
        if (IsTestRun()) {
            RT_LOGF("report", "test run: the GitHub issue form is not opened%c", 10);
            return;
        }
        const std::string url = BuildIssueUrl(kind, summary, report);
        RT_LOGF("report", "opening the GitHub issue form: %s%c", url.c_str(), 10);
#ifdef _WIN32
        // The encoded link is plain ASCII with no spaces or quotes.
        RunDetached(L"rundll32.exe url.dll,FileProtocolHandler " + std::wstring(url.begin(), url.end()));
        if (!report.empty()) {
            RunDetached(L"explorer.exe /select,\"" + report.wstring() + L"\"");
        }
#else
        // Same: no quote can be in the encoded link.
        const std::string command = "xdg-open '" + url + "' >/dev/null 2>&1 &";
        [[maybe_unused]] const int result = std::system(command.c_str());
#endif
    } catch (...) {
        // Reporting must never throw into a crash path.
    }
}

void ReportCrashOnGitHub(std::string_view category) noexcept {
    try {
        std::filesystem::path report;
        bool full = false;
        std::string reason;
        {
            std::lock_guard lock{g_statusMutex};
            report = g_lastSaved;
            full = g_lastSavedFull;
            reason = g_lastReason;
        }
        // The player asked for it: copy the logs in now (the crash handler only wrote report.txt).
        if (report.empty()) {
            report = Build(std::string("crash: ") + std::string(category), true);
        } else if (!full) {
            FillFolder(report, reason);
            RememberSaved(report, true, reason);
        }
#ifdef _WIN32
        if (!report.empty() && report.extension() != ".zip" && Zip(report)) {
            report = report.parent_path() / (report.filename().string() + ".zip");
        }
#endif
        OpenIssuePage(IssueKind::Crash, category, report);
    } catch (...) {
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
