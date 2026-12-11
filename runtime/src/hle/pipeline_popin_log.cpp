// Audit T4 (docs/8-player/09-audit.md): diagnostics for the course popping in during the pre-race
// flyover. Logs, tagged with the race stage, how many draws aurora dropped because their pipeline
// was still compiling (F10 "Skip draws while shaders compile") and how many pipelines were queued
// and built. Quiet while nothing compiles. Also keeps menu pictures waiting for compiling draws (below). Called once per presented frame from
// settings_overlay::Draw.
#include "guest_abi/guest_region.h"
#include "memory.h"
#include "runtime_log.h"

#include <aurora/gfx.h>

#include <cstdint>

void PipelinePopInLogTick() noexcept {
    static uint64_t s_frame = 0;
    static uint64_t s_lastLogFrame = 0;
    static uint32_t s_lastSkipped = 0;
    static uint32_t s_lastCreated = 0;
    static int64_t s_lastStage = -2;
    ++s_frame;

    // Raceinfo* (PAL 0x809BD730), stage at +0x28: 0 intro, 1 countdown, 2 race, 4 finished.
    int64_t stage = -1;
    const uint32_t raceinfo = Memory::Read32(MKW_GADDR(809BD730));
    if ((raceinfo >= 0x80000000u && raceinfo < 0x81800000u) || (raceinfo >= 0x90000000u && raceinfo < Memory::kMem2CachedEnd)) {
        stage = Memory::Read32(raceinfo + 0x28);
    }
    // Small EFB copies (the menus' character and vehicle pictures) always wait for compiling
    // pipelines. Until Dec 8, 2026 they skipped compiling draws in menus, so a frame never stalled
    // on a new model. But the 1-player vehicle list's pictures are captured once and kept: a kart
    // whose shader was still compiling stayed a black silhouette until the screen was entered again
    // (backlog B16, docs/8-player/59-geometry-reuse.md addendum). Cost: a hitch the first time a
    // model's shaders are built, on a cold shader cache only.
    static bool s_smallCopiesWaitSet = false;
    if (!s_smallCopiesWaitSet) {
        aurora_set_small_copies_wait_for_pipelines(true);
        s_smallCopiesWaitSet = true;
    }

    const uint32_t skipped = aurora_get_skipped_draw_count();
    const AuroraStats* stats = aurora_get_stats();
    const uint32_t created = stats != nullptr ? stats->createdPipelines : 0;
    const uint32_t queued = aurora_get_queued_pipeline_count();

    if (stage != s_lastStage) {
        RT_LOGF("popin", "race stage %lld at frame %llu (queued %u, skip unready %d)\n",
                static_cast<long long>(stage), static_cast<unsigned long long>(s_frame), queued,
                aurora_get_skip_unready_pipelines() ? 1 : 0);
        s_lastStage = stage;
    }
    if (s_frame - s_lastLogFrame < 30) {
        return;
    }
    const uint32_t skippedDelta = skipped - s_lastSkipped;
    const uint32_t createdDelta = created - s_lastCreated;
    if (queued != 0 || skippedDelta != 0 || createdDelta != 0) {
        RT_LOGF("popin", "frame %llu stage %lld: %u queued, %u built, %u draws skipped (unready)\n",
                static_cast<unsigned long long>(s_frame), static_cast<long long>(stage), queued, createdDelta,
                skippedDelta);
    }
    s_lastLogFrame = s_frame;
    s_lastSkipped = skipped;
    s_lastCreated = created;
}
