#pragma once

#include <filesystem>
#include <string>
#include <string_view>

// Problem reports: one folder (and, on Windows, a .zip of it) on the desktop with everything needed
// to look into a misbehaving or crashed session from another PC: this run's log folder, the last
// few runs' logs and crash files, Config.toml and a short system summary. F8 or F10 > "Report problem
// (F8)" makes one on demand and marks the moment in the log; fatal errors make one automatically.
namespace ProblemReport {

// Writes a "[report]" marker line into the log, then builds the report on a background thread.
// The result shows up in LastStatus(). Does nothing while a report is already being written.
// openIssue: once the report is saved, also open the GitHub bug form (OpenIssuePage).
void RequestAsync(std::string_view reason, bool openIssue = false);

// For fatal paths: writes a report folder with only report.txt, which lists where this run's and the
// previous runs' logs are (no copying or zipping in a crashing process). Never throws.
std::filesystem::path SaveNow(std::string_view reason) noexcept;

// The report this process last saved (folder or zip), empty before the first.
std::filesystem::path LastSaved();

// GitHub reporting: the player's browser opens the repository's "new issue" form, filled in from
// this run's logs (version, GPU, driver, Windows version, the crash lines), and Explorer shows the
// report so it can be dragged into the page. Nothing is sent by the game itself: the player reads
// the form and submits it, or doesn't. The user name is taken out of every path first.
enum class IssueKind { Crash, Bug };
void OpenIssuePage(IssueKind kind, std::string_view summary, const std::filesystem::path& report) noexcept;

// For the fatal-error popup's "Yes": the crash report (saved now if the crash path didn't yet),
// zipped, then OpenIssuePage(Crash).
void ReportCrashOnGitHub(std::string_view category) noexcept;

// Test runs (--headless, or any MKW_TEST_* / MKW_ALLOW_TEST_SWITCHES switch set): reports go to the
// Logs folder instead of the desktop, OpenIssuePage does nothing and the fatal popup asks nothing.
void SetHeadless(bool headless);
bool IsTestRun();

// "Saving problem report...", "Problem report saved: <path>" or a failure; empty before the first.
std::string LastStatus();
// Seconds since LastStatus last changed (for showing it briefly on screen).
double SecondsSinceStatus();

} // namespace ProblemReport
