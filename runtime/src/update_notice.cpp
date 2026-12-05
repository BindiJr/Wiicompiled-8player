// The launcher's "newer release available" notice, drawn in the game's own UI (update_notice.h).

#include "update_notice.h"

#include "runtime_config.h"
#include "runtime_log.h"

#include <SDL3/SDL_misc.h>
#include <SDL3/SDL_timer.h>
#include <imgui.h>

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <string>
#include <string_view>
#include <system_error>

namespace UpdateNotice {
namespace {

// The toast: fade in, hold, fade out, about seven seconds in all.
constexpr double kToastFadeIn = 0.3;
constexpr double kToastSeconds = 7.0;
constexpr double kToastFadeOut = 1.0;
// A race ticks RaceScene::OnCalc at 60 Hz; this long without one means menus (or loading).
constexpr uint64_t kNoRaceMs = 2000;
// Remembers the last version the toast was shown for, so each release is announced once.
constexpr const char* kShownFileName = "update-notice-shown.txt";

struct Info {
    std::string version;
    std::string url;
};

// Read once: the environment can't change under a running game.
const Info& Get() {
    static const Info info = [] {
        Info result;
        const char* version = std::getenv("WIICOMPILED_UPDATE_AVAILABLE");
        const char* url = std::getenv("WIICOMPILED_UPDATE_URL");
        // Only what a release tag can look like, so a stray variable can't put arbitrary text on screen.
        const std::string_view text = version != nullptr ? std::string_view(version) : std::string_view();
        if (!text.empty() && text.size() <= 32 && std::all_of(text.begin(), text.end(), [](char c) {
                return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '.' ||
                       c == '-' || c == '+';
            })) {
            result.version = std::string(text);
            if (url != nullptr && std::string_view(url).starts_with("https://github.com/")) {
                result.url = url;
            }
            RT_LOGF("update", "launcher reports a newer release: %s\n", result.version.c_str());
        }
        return result;
    }();
    return info;
}

std::atomic<uint64_t> g_lastRaceTickMs{0};

std::filesystem::path ShownFile() {
    return RuntimeConfigFile::ApplicationDataDirectory() / kShownFileName;
}

bool AlreadyShown(const std::string& version) {
    std::ifstream file(ShownFile());
    std::string shown;
    return file && std::getline(file, shown) && shown == version;
}

void RememberShown(const std::string& version) {
    std::error_code error;
    std::filesystem::create_directories(ShownFile().parent_path(), error);
    std::ofstream file(ShownFile(), std::ios::trunc);
    file << version << '\n';
}

} // namespace

const char* AvailableVersion() {
    return Get().version.empty() ? nullptr : Get().version.c_str();
}

void NoteRaceTick() noexcept {
    g_lastRaceTickMs.store(SDL_GetTicks(), std::memory_order_relaxed);
}

void DrawToast(bool startupDone) {
    // 0: not decided yet, 1: showing (or waiting for a menu), 2: done for this run.
    static int state = 0;
    static uint64_t startedMs = 0;
    if (state == 2 || AvailableVersion() == nullptr) {
        return;
    }
    if (state == 0) {
        if (AlreadyShown(Get().version)) {
            state = 2;
            return;
        }
        state = 1;
    }

    const uint64_t now = SDL_GetTicks();
    const uint64_t lastRace = g_lastRaceTickMs.load(std::memory_order_relaxed);
    const bool inRace = lastRace != 0 && now - lastRace < kNoRaceMs;
    if (startedMs == 0) {
        if (!startupDone || inRace) {
            return; // wait for the title screen or a menu
        }
        startedMs = now;
        RememberShown(Get().version);
    }
    const double t = static_cast<double>(now - startedMs) / 1000.0;
    if (t >= kToastSeconds || inRace) {
        state = 2; // a race starting mid-toast ends it early
        return;
    }
    const float alpha = static_cast<float>(
        std::clamp(std::min(t / kToastFadeIn, (kToastSeconds - t) / kToastFadeOut), 0.0, 1.0));

    const ImGuiIO& io = ImGui::GetIO();
    ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x - 10.0f, io.DisplaySize.y - 10.0f), ImGuiCond_Always,
                            ImVec2(1.0f, 1.0f));
    ImGui::SetNextWindowBgAlpha(0.7f);
    ImGui::PushStyleVar(ImGuiStyleVar_Alpha, alpha);
    constexpr ImGuiWindowFlags kFlags = ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoDecoration |
                                        ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoInputs |
                                        ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoNav |
                                        ImGuiWindowFlags_NoSavedSettings;
    if (ImGui::Begin("Update available", nullptr, kFlags)) {
        ImGui::Text("Update %s available", Get().version.c_str());
        ImGui::TextDisabled("F10 > Update %s", Get().version.c_str());
    }
    ImGui::End();
    ImGui::PopStyleVar();
}

void DrawMenuItem() {
    if (AvailableVersion() == nullptr) {
        return;
    }
    const std::string label = "Update " + Get().version;
    if (ImGui::MenuItem(label.c_str())) {
        if (!Get().url.empty() && !SDL_OpenURL(Get().url.c_str())) {
            RT_LOGF("update", "could not open %s: %s\n", Get().url.c_str(), SDL_GetError());
        }
    }
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("Opens the download page. Download the new setup and run it;\n"
                          "your settings and saves are kept.");
    }
}

} // namespace UpdateNotice
