// Stand-in for runtime/include/aurora_events.h in mkw_gx_vtx_shadow_tests. The real header pulls in
// SDL3 (aurora/event.h), which the dependency-free platform test configuration doesn't have; the GX
// sources under test only need what it includes from the runtime.
#pragma once

#include "gx_worker.h"
#include "perf_stats.h"

#include <aurora/aurora.h>
#include <dolphin/gx/GXAurora.h>
