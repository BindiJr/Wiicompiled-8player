# 87. Following the blue shell itself

**Update, Dec 11, 2026 (Claude, after this study):** the director now reads the shell's own target (`mkw::item::Object::ShellTarget`, commit 35b20897): the aftermath and the hit event go to that racer, not the leader. Confirmed in two 100 s runs with `MKW_EXP_GIVE=7,1`: the target equals the leader at launch, and the leader often changes before the shell lands. The object-following camera below is still not built.

Research, December 11, 2026. Branch `codex/broadcast-study`, source baseline
`068b065d`. No runtime changes, build, or playtest. **[code]** means inspected
source; **[proposal]** means a design to test; **[open]** means not established.

Follow-up: [89-shell-camera-hooks.md](89-shell-camera-hooks.md) resolves the camera
vtable call and blue state table, adds red-shell target/lifecycle evidence,
and provides a repeatable static checker. Its newer findings supersede the
corresponding open tracing questions below; runtime verification remains open.

## Goal and finding

Follow the live blue shell through the field, then show its approach to the
actual target and the outcome. Mason clarified that the current behavior is
not an immediate cut to first place: the nearest-kart hopping described below
fits what he sees. The desired replacement is an object-following shot.

**[code] The subject data exists.** The director already reads the shell's live
position. The original game also has a getter for its actual target. The
missing piece is a camera rig whose subject can be an object rather than only
a racer. **[open]** The safe point to apply that rig, consistent with culling
and race determinism, still needs tracing and an instrumented run.

## What the current system actually does

Source: `runtime/src/hle/eight_view/tv_director.part.h` and
`runtime/src/hle/mkw/guest_types.h`.

| Current behavior [code] | Consequence |
|---|---|
| Holder 5 with `OutCount()>0` starts coverage; `Get(0)` supplies the shell. | Existing implementation assumes one pooled blue shell, documented as checked in the original work. This study has not demonstrated a slot-selection bug. |
| `PositionAddress()` uses the object's ClipInfo position pointer, falling back to object +0x44. | A moving object position is already available without simulating the shell ourselves. |
| Every 45 race steps, `NearestRacingKart` chooses a kart using world-space distance. | At 60 steps/sec this is a potential cut every 0.75 seconds. It is not a shell-mounted camera. Distance alone also does not encode which road segment a racer is on. |
| `TvShot` describes racers, scores and story text; `WriteTvRacer` changes camera racer +0x9C. | A new subject/rig representation is needed; changing the cut interval cannot produce the requested shot. |
| Shell coverage overrides normal director selection. | It needs explicit interruption rules, including the finish, rather than unconditional priority for an entire flight. |
| Loss of the active shell records `kTvBlueShellHit` against current first place and follows first for 150 steps. | Disappearance does not establish a hit, victim or dodge. The current leader may differ from the attacked racer. |

## Native evidence and limits

Inspected the NTSC-U translated function bundle at
`twelve-ws/BuildWorkspace/generated/base_translation_sources.bin`, identified
by that workspace's `RuntimeConfig.h`; names below come from
`projects/mkwii-ntsc-u/MAP.txt`. Addresses below are **USA**, not ready-to-use
PAL hook registrations. Generated function bodies were extracted only to
scratch space, not added to the repository.

| Function | Evidence / use |
|---|---|
| `807A3C08`, blue shell `GetTargetedPlayerId` | **[code]** Reads pointer at shell +0x280 and flag byte +0x2A8. If both are nonzero, returns byte at target +0x18; otherwise returns 12. Treat 12 as invalid, never as player 12's zero-based index. Validate pointers and racer range in any host accessor. |
| `807A2944`, `807A2B7C`, `807A2CB0`, `807A2FB4`, `807A36A4` | **[code]** Named route-flight, home-in, dive-in, hover and explosion updates. These offer places to observe the native phases. **[open]** Numeric state enum, dispatch order, and which phases run on every path are not yet established; do not guess a phase offset or call these updates an extra time. |
| `80597198`, `RaceCamera::Update` | **[code]** Writes camera vectors and calls additional native processing. A post-update vector patch is not yet proven to refresh every derived value. |
| `8059BC20`, `RaceCamera::GetViewMtx` | **[code]** Reads vector triples at +0x64, +0x70 and +0x7C; computes the first triple plus a supplied factor times the difference to the second; builds a temporary look-at object and invokes `802146D0`, `EGG::LookAtCamera::DoUpdateMatrix`. This is a concrete view-construction seam, not proof that overriding only its output updates culling too. |
| `80599098`, unnamed native helper | **[code]** Called during camera update; reads +0x64/+0x70, rewrites +0x7C and +0x70 and performs vector operations. An earlier pose patch could be modified here. Its return precedes a virtual call through vtable +20 in `RaceCamera::Update`. **[open]** Resolve that virtual call and subsequent consumers before selecting the installation stage. |

Follow-up trace: the direct caller of `GetViewMtx` found in the translated
bundle is `807096F4`, **`Audio::RaceMgr::UpdatePlayerMatrix`**. Consequently,
`GetViewMtx` is not established as the rendering hook; changing only it could
change audio matrices without producing the requested picture. The search
does not resolve indirect calls. Keep the audio listener behavior an explicit
test requirement rather than assuming every camera-matrix consumer is visual.

`EightViewRaceTick` runs after `RaceScene::OnCalc` and calls the director.
**[open]** Reusing that late callback for camera pose changes could disagree
with already-calculated frusta or visibility. Record ordering first.

## First playable experiment [proposal]

Use one existing spare TV slot. Keep the second-window work separate: copying
the rendered frame cannot create a new viewpoint, and a full 12-human layout
has no spare TV slot for this experiment.

1. **Acquire the shell.** Read a validated position once per simulation step.
   Track spawn/lifetime identity, not a raw pointer alone: pooled memory can
   be reused. Clear on scene change, race restart, loss of liveness or invalid
   position. Get the native target when valid; do not substitute first place.
2. **Follow its flight.** Keep the shell visible ahead of the camera, with a
   trailing elevated offset. Derive heading from position history, not the
   spinning model orientation. Smooth direction and camera motion with bounded
   lag. Retain the last stable heading at near-zero speed. Cut or reinitialize
   on discontinuities rather than sweeping across the map.
3. **Show the attack.** On validated native attack phases, widen toward a
   two-subject composition containing shell and actual target. Do not smoothly
   pan to a distant target merely because a target ID became available. Keep
   the shell as the subject until approach makes a shared frame useful.
4. **Hold the outcome.** Preserve the last valid target through disappearance
   and briefly show that racer. Label this an outcome/aftermath, not a hit,
   unless collision or damage evidence establishes the hit. A dodge is part
   of the shot, not a reason to snap to a new leader.
5. **Return deliberately.** Release the shot on a bounded timeout, invalid
   subject, scene change or a higher-priority finish. Cut back to the director
   when subjects are geographically distant; blending every transition would
   make the camera fly through scenery.

The rig needs an obstruction policy. Until a usable native camera collision
path is verified, tunnel/wall failure should fall back to a native racer view;
do not ship an unrestricted offset camera as a finished solution. Keep native
FOV initially; wider FOV is a later framing control, not a substitute for
correct placement.

Represent this separately from story scoring: a shot chooses the subject and
phase; a rig produces a pose. A minimal subject can be `Racer` or `BlueShell`,
with shell lifetime, optional target racer and last valid samples. This also
leaves room for future two-kart battle shots without forcing every event into
`WriteTvRacer`.

## Concrete next implementation brief [proposal]

Start with an off-by-default observation switch and bounded per-step log:
race epoch/tick, TV slot, shell identity/liveness, position, validated target,
native phase callback, camera update/view-build/culling sequence, and the
chosen fallback reason. It must observe native calls without invoking shell
updates or target acquisition itself.

Trace `80599098`, the callers of `GetViewMtx`, and TV culling consumers. Then
choose a single pose-install stage that both visibility and rendering consume.
Restrict installation by exact TV camera identity, not simply screen >= 4:
the three-player fourth-screen case must work too. Map all hook addresses
through the existing region machinery; the inspected USA offsets alone are
not a cross-region verification.

Likely scope for a conductor brief: director subject selection, a small new
camera-rig module, narrow typed guest accessors, and the necessary camera hook.
No shared runtime file edits are part of this research branch.

## Verification required before calling it working

Camera changes are not automatically simulation-neutral. Doc 65 and
`detail_culling.part.h` show camera-distance decisions affecting driver
animation, with item placement and randomness connections. Existing parity
hooks reduce some coupling but do not prove this new camera safe.

| Check | Pass criterion |
|---|---|
| Same input replay, switch off/on | Race determinism check passes; inspect item/race-state coverage of the existing harness before claiming complete equivalence. |
| Per-player camera trace | All human camera poses and racer assignments match baseline; only the designated TV camera changes. |
| Shell position and target trace | The rig uses live shell coordinates and the native target, not nearest-kart or leaderboard substitution. |
| Normal hit, dodge, target/leader changes, disappearance | Coverage retains subject continuity; no invented hit or wrong-leader aftermath. |
| Tunnel, sharp turn, elevation, occlusion | Shell remains readable or the documented fallback activates; no long camera traversal through walls. |
| Restart, pause, reused shell object | No stale subject, NaN pose, giant velocity estimate or camera state carried into the next race. |
| Three-player spare cell and an expanded spare-cell layout | Correct TV identity and consistent rendering/culling in both paths. |
| Shell near finish | Finish coverage is not indefinitely suppressed. |

Use the project's test-slot rules and an isolated test build when the
conductor assigns implementation scope. No timings or visual-success claims
can be made from this source inspection.

## Handoff

The shell-following request is supported by existing object data and a native
target getter. The immediate engineering task is to verify camera update and
culling order, then build the narrow spare-slot prototype above. This is
substantively different from tuning the current nearest-kart switching.
