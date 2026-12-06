#pragma once

// The runtime's MKW_* environment switches: one table of every switch and its tier, read once at start-up
// (docs/8-player/47-env-switches.md). EnvSwitches::Apply logs each one that is set and keeps test switches
// out of play: in a windowed run they are removed from the environment unless MKW_ALLOW_TEST_SWITCHES=1,
// so a test switch left in a shell can't change the race on an event night (audit D6). Headless runs
// (--headless) are tests by definition and keep them.

#include <string>
#include <vector>

namespace EnvSwitches {

enum class Tier {
    Setting,    // overrides a saved F10 setting for a run
    Kill,       // turns off a default-on fix or optimisation (=0)
    OptIn,      // turns on an experimental path
    Test,       // changes the race for a test: kept only with MKW_ALLOW_TEST_SWITCHES=1 or --headless
    Diagnostic, // logging, traces, profiling, checks
};

// Once, at the start of RuntimeMain, before anything reads a switch.
void Apply(bool headless);

// The kill, opt-in and test switches in effect, as "NAME=value", for the on-screen warning line (empty in a
// --headless run, which has no window).
const std::vector<std::string>& InEffect();

} // namespace EnvSwitches
