// Audit T4 (docs/8-player/09-audit.md): diagnostics for the course popping in during the pre-race
// flyover. Logs, tagged with the race stage, how many draws aurora dropped because their pipeline
// was still compiling (F10 "Skip draws while shaders compile") and how many pipelines were queued
// and built. Quiet while nothing compiles. Also lets menu pictures skip compiling draws (below). Called once per presented frame from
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
    if ((raceinfo >= 0x80000000u && raceinfo < 0x81800000u) || (raceinfo >= 0x90000000u && raceinfo < 0x94000000u)) {
        stage = Memory::Read32(raceinfo + 0x28);
    }
    // Menus (no race): small every-frame copies, the menus' character and vehicle pictures, skip
    // draws whose pipeline is still compiling instead of stalling the frame, as the main view does
    // with F10 "Skip draws while shaders compile" on. A new model can be missing for a few frames
    // the first time it shows. Races keep the wait (aurora GXFrameBuffer.cpp).
    static int s_smallCopiesWait = -1;
    const int smallCopiesWait = stage == -1 && aurora_get_skip_unready_pipelines() ? 0 : 1;
    if (smallCopiesWait != s_smallCopiesWait) {
        aurora_set_small_copies_wait_for_pipelines(smallCopiesWait != 0);
        s_smallCopiesWait = smallCopiesWait;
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
