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
void RequestAsync(std::string_view reason);

// Builds the report now, without zipping (for fatal paths: no child process). Never throws.
std::filesystem::path SaveNow(std::string_view reason) noexcept;

// "Saving problem report...", "Problem report saved: <path>" or a failure; empty before the first.
std::string LastStatus();
// Seconds since LastStatus last changed (for showing it briefly on screen).
double SecondsSinceStatus();

} // namespace ProblemReport
