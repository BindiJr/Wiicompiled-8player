# 88. Broadcast camera: from racer selection to readable coverage

**Update, Dec 11, 2026 (Claude, after this review):** three rows of the table below are fixed (commits 8a53246d, 35b20897): the blue shot now has an end, so the director cuts away 2.5 s after the shell; the shell's hit goes to its real target; the lower third's rival follows the director and its gap shows only for neighbouring places. The rest (story and shot identity, framing checks, finish coverage, the camera rigs) is open.

December 11, 2026. Source review on `codex/broadcast-study`, baseline
`068b065d`; compared director and tower files with the local
`eight-player-split-screen` branch during this review: no differences.
No game changes, builds or runtime measurements. Findings below are static
code observations; proposed behavior still needs playtesting.

Follow-up: [89-shell-camera-hooks.md](89-shell-camera-hooks.md) resolves the matrix
builder's vtable slot and both shell state tables, with a runnable static
evidence check. Runtime camera/culling ordering still requires observation.

## Main assessment

The existing director has useful editorial rules: minimum shot lengths,
challenger margins, return cooldowns, human airtime, opening/final-lap phases,
duels, comebacks, inactivity filtering, and anticipation of some item threats.
Keep those. The main limitation is that its output remains a racer index.
Native automatic cameras choose the actual view, without the director checking
whether that view explains the event it selected.

The priority should be **readability and continuity**, not constant camera
movement. An uninterrupted shot of two racers contesting a corner can explain
more than several dramatic cuts after position changes.

## Concrete limitations found in the implementation

Source: `runtime/src/hle/eight_view/tv_director.part.h` unless otherwise noted.

| Finding from code | Improvement to implement |
|---|---|
| `THE PACK` selects the middle racer of a completion-based group. It does not request a wider pose or verify group visibility. | A group shot with explicit member IDs, framing bounds and a visibility/readability check. Start with an elevated oblique view; use top-down selectively where it explains spacing. |
| A fight selects the trailing racer; its rival is metadata. There is no projected-size, on-screen or obstruction test for either kart. | A two-racer rig that keeps both readable. If it cannot, choose another native angle or a safe chase fallback. |
| A pass candidate is constructed from this tick's position swap. If the shot-age gate prevents a cut, that candidate is not retained by the event log for later arbitration. | Keep short-lived event candidates with freshness and outcome state. Prefer showing an approaching fight before the pass; a stale pass should expire, not cause a late misleading cut. |
| `sameFight` avoids a redundant cut on a swap, which is good, but recognizes it by current racer/rival identities. General selection remains racer-based. | Give a continuing contest a stable unordered pair ID; let attacker/defender roles and angle change without treating it as a new story. |
| At maximum shot age, selection explicitly chooses another racer or fallback. | Distinguish time on one angle from time covering one contest. Refresh an angle when useful; stay with an unresolved decisive battle. Retain a hard escape for invalid/stalled subjects. |
| Both current racer and rival receive airtime credit every tick, regardless of whether the rival is visible. | Credit actual readable coverage once projection/visibility information is available. Do not count an off-screen rival as shown. |
| Fight and pack gaps use fixed fractions of a lap. | Combine route-relative separation with closing rate and world-space plausibility. A similar lap fraction does not guarantee a similar shot across tracks. Account for shortcuts, stacked roads and progress discontinuities. |
| Item uses are inferred from inventory-count decreases, with a Lightning-loss exclusion; moments use fixed durations. | Where available, confirm native activation/liveness and actual victim/target. Keep inferred events separate from confirmed outcomes. Item type alone should not determine editorial importance. |
| Blue coverage overrides all other selection; shell disappearance records a hit on the current leader. | Follow the object and actual target, with finite phases and finish-aware priorities. See the companion shell study. |
| The blue shot is assigned must-show tier with `until=0`; `momentLive` treats zero as indefinitely live. | Explicitly end its protected priority when the event ends. Source reasoning indicates ordinary challengers can remain blocked beyond the 150-step aftermath, until another allowed route such as max-shot selection fires. Runtime reproduction pending. |
| Closing-stretch logic largely suppresses cuts; it does not itself ensure the camera is on the finish contest when the closing threshold is crossed. | Explicit finish coverage: acquire the relevant finish battle, hold through the crossing, then move to the next meaningful unfinished battle. Avoid mistaking a quiet existing shot for adequate finish coverage. |

## Presentation must follow the story, not the racer field

`tv_tower.part.h` makes new-caption state conditional on the camera's racer
changing. `g_tvShotRival` is latched there, while the director may change its
current rival without changing racers. This creates a source-level route to
stale opponent metadata. The native solo-caption branch also gives FINAL LAP
precedence over the event title. A shell camera cannot reliably describe itself
through a backing racer index.

Publish a small immutable coverage snapshot containing story ID, shot ID,
subject kind, participant IDs, phase, title, confidence and timestamps.
The camera and caption should consume the same decision. Refresh opponent
metadata without replaying the title animation every tick; animate a genuinely
new story even when its primary racer remains unchanged.

The tower's interval is currently completion gap divided by the trailing
racer's smoothed completion speed. This is an estimate, not a measured elapsed
gap at a shared track location. Moreover, the rival subtitle uses an adjacent
standings interval even if the latched rival is no longer adjacent. Use actual
pair identity for a pair gap; show estimated gaps as estimates or suppress
unreliable values. A later measured timing system could record passage through
common route checkpoints, with branch/lap validity and stale-data handling.

Broadcast graphics are optional/off by default in this source. Improving the
camera should work with them off. When enabled, captions should explain the
picture accurately rather than cover for a picture that missed the action.

## Camera integration: what is established

See `87-blue-shell-camera-study.md` for object position and target evidence.
Additional native tracing found that the direct `GetViewMtx` caller is
`Audio::RaceMgr::UpdatePlayerMatrix` (USA `807096F4`). Do not treat that getter
as a proven renderer hook. `RaceCamera::Update` (USA `80597198`) calls helper
`80599098`, which modifies camera vectors, then invokes a virtual function
through vtable +20. Resolve that function and the camera-list/frustum update
order before installing a custom pose.

`detail_culling.part.h::ClipInfoMgr_Update_80787774` runs visibility/distance
passes using `mkw::CameraList`, with extra banks for screens beyond the native
four. It stores per-screen distances and visibility. Those consumers must see
the same pose as the drawn image. The three-player spare cell follows the
native-four path; an experiment limited to extra banks would miss that case.

The safe design target is one cached pose per simulation tick and TV camera,
shared by its view and visibility consumers. Observation must establish where
that is possible. Repeated matrix/audio calls must not advance the rig's spring
or subject tracker multiple times. Keep original human cameras and listener
behavior stable; verify race determinism because camera-distance decisions
can affect animation/item behavior (doc 65).

## A small camera vocabulary [proposal]

| Rig | Purpose | End/fallback condition |
|---|---|---|
| Native chase/automatic | Reliable solo coverage and fallback | Native rules; invalid subject selects another safe racer |
| Two-racer chase or elevated oblique | Understand spacing, attack and pass | Contest separates or either subject cannot be framed safely |
| Blue-shell follow into approach view | See the threat travel and the target react | Confirmed end/loss, timeout, finish override or obstructed rig |
| Pack overview | Establish where several racers are relative to each other | Group disperses or a more specific event develops |
| Validated trackside shot, later | Show speed and side-by-side crossing from a fixed location | Racers leave its useful coverage region |

Trackside positions should be authored or validated per course; arbitrary
world offsets are not automatically good camera locations. Do not begin with
a large procedural camera-placement system. First prove object-following and
two-racer composition with a stable horizon, bounded motion and fallback.

Use a clean cut between geographically distant stories. Blend or ease only
within a compatible local view where the transition remains readable and
clear of geometry. More smoothing is not always better: excessive lag loses
a fast projectile, and a long blend between racers can fly through the track.

## Implementation order and acceptance

1. **Separate event, story and shot identity.** Correct finite blue priority,
   short event retention and caption/rival refresh. Small deterministic
   arbitration tests should cover expiry, a blocked-but-fresh pass, a finish
   during a shell event, and a rival change with the same primary racer.
2. **Trace and instrument the pose path.** Log tick, exact camera identity,
   update stage, frustum/view stage, subject and fallback. Resolve vtable +20;
   establish native and expanded paths. No pose mutation until the consumers
   are understood.
3. **Build the blue-shell spare-cell experiment.** Real object tracking,
   phase-aware approach and aftermath; off by default. Run SimDiff, human-camera
   comparisons and the shell cases in the companion study.
4. **Use the same pose interface for two-racer coverage.** Judge whether both
   racers stay readable before, during and after a pass. Then add pack framing.
5. **Tune using recorded races.** Review cuts per minute, premature exits from
   contests, stale captions, subject visibility and fallback frequency. These
   metrics explain failures; they do not replace watching the output.

A successful short demonstration should show a fight developing, retain both
racers through the pass, hold long enough to establish the result, and then
move to another worthwhile story. Separately, a shell should be visibly
followed through flight and arrival without changing the players' race.
Neither a larger label nor more camera motion is sufficient evidence of that.
