#pragma once

// MKW_PERF_SAMPLE=<Hz>: a sampling profiler for the game thread and the GX worker (Windows only).
// A background thread suspends each registered thread about <Hz> times a second (1 means 1000),
// walks its stack with the x64 unwind tables, and counts every function on it. Every
// MKW_PERF_SAMPLE_WINDOW seconds (default 30), after MKW_PERF_SAMPLE_DELAY seconds (default 40,
// to skip boot), it logs the window's report and starts a new one:
//   - where the thread was (game code, waiting in the OS, other modules);
//   - the top functions by inclusive share (on the stack), named from the function registry: guest
//     functions by their translated name, runtime hooks by their registration name;
//   - the top functions by self share, counted against the innermost named frame.
// MKW_PERF_SAMPLE_TOP sets how many rows each list shows (default 40).
namespace PerfSampler {

// Adds the calling thread to the sampled set under this name (once per thread; cheap after that).
void NoteCurrentThread(const char* name) noexcept;

} // namespace PerfSampler
