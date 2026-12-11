# 89. Blue/red shell camera hooks: verified static seams

**Update, Dec 11, 2026 (Claude, after this study):** the target layout below (pointer +0x280, racer byte +0x18, blue flag +0x2A8) is confirmed at run time on the NTSC-U build and in use (`mkw::item::Object::ShellTarget`, commit 35b20897). The camera seam, the state tables and the launch callback are still static evidence only.

December 11, 2026. Follow-up to `87-blue-shell-camera-study.md` and
`88-broadcast-camera-review.md`. Read-only inspection of the NTSC-U generated
functions and relocated StaticR data in `twelve-ws/BuildWorkspace/generated`.
**Static evidence, not a working runtime camera.** No game launched or built.

## The camera seam is now resolved

The USA `RaceCamera` constructor `80596CD8` writes vtable `808B2108` to
the object's first word. Slot **+0x14 (20 decimal)** contains `802146D0`,
`EGG::LookAtCamera::DoUpdateMatrix`. That resolves the indirect call previously
left open: `RaceCamera::Update` calls its final adjustment helper `80599098`,
then calls the look-at matrix builder through this slot with the same camera
object. This is a concrete pre-matrix pose-install candidate.

| Camera member | Source evidence |
|---|---|
| +0x64, 3 floats | Eye position; `GameCamera::GetPosition` copies these values. |
| +0x70, 3 floats | Look-at target used with the eye in `DoUpdateMatrix`. |
| +0x7C, 3 floats | Up vector used by the look-at calculation. |
| +0x04, 12 floats | Current view matrix; `GameCamera::GetViewMatrix(const)` returns this address. |
| +0x34, 12 floats | Previous matrix; `DoUpdateMatrix` copies the current matrix here before rebuilding. |

**Proposed wrapper:** PAL `80214770`, gated by exact identity of the selected
TV `RaceCamera`, an enabled experiment, live race epoch, valid cached subject
and finite/nondegenerate pose. Install eye/target/up immediately before calling
the native builder once. This function is shared with other cameras and
temporary audio look-at objects: never apply the override merely because the
wrapper was reached. All other objects must pass through unchanged.

Do not restore the eye immediately after matrix construction: distance/culling
consumers could then read a native eye with the custom matrix. Conversely,
leaving a custom pose in place across ticks can feed it back into the native
camera's next update. The prototype needs a deliberate native-pose restore
boundary before the next native camera calculation, plus checks for any native
history consumers of current/previous matrices. Do not overwrite the entire
camera object to solve this. Preserve old/current presentation matrices
coherently across cuts and pauses.

`CameraLink::UpdateAllCameras` is called from `GameScene::calc` (USA `80516F54`);
`ClipInfoMgr::Update` is called from `ScnMgrRace::CalcSelf` (USA `805A6D50`).
Both outer paths contain indirect calls/branches. Their observed tick order,
the camera list's identity correspondence and any later matrix replacements
remain runtime verification gates. The earlier `GetViewMtx` getter is directly
used by audio; it is not the recommended presentation hook.

## Blue shell state machine decoded

Constructor `807A0F6C` installs the state-record table at USA `808CD958`.
Records are 28 bytes: state ID, optional start member function and update member
function. `Update` consumes the queued state, runs its start, and then its
update. Do not call those functions a second time to discover the state.

| State | Update function (USA) | Interpretation supported by MAP |
|---|---|---|
| 0 | 807A28FC | Unnamed; do not label this as flight or inactive without tracing |
| 1 | 807A2944 | Route flying |
| 2 | 807A2B7C | Home in |
| 3 | 807A2CB0 | Dive in |
| 4 | 807A2FB4 | Hover |
| 5 | 807A32FC | Unnamed; retain explicit unknown/phase-5 handling |
| 6 | 807A36A4 | Explosion |

Verified USA layout: current state u16 +0x2C0; queued state s32 +0x2C4
(-1 means no queued transition); state counter u32 +0x2C8. State transitions
may still be queued at the end of an update. Keep current and pending distinct.
The observed hover update queues state 5 after its counter threshold; do not
invent a direct hover-to-explosion transition.

Target getter `807A3C08` checks pointer +0x280 and flag +0x2A8, returning
target byte +0x18 or sentinel 12. Validate the pointer, ID and live race.

**Crucial lifecycle detail:** blue `OnKill` does not simply mean the visible
event is over. It resets current state/counter and queues state 6 (unless
already in 6). Retiring the camera there would discard the explosion. Preserve
the last valid target and follow through the visual end; use `OnFinishKill`
and lifecycle validity for retirement. Neither callback proves a kart was hit.

## Red shells: real targets, separate state layout

Getter `807A0BEC` reads pointer +0x280 and returns its byte +0x18, or 12
when null. Unlike blue, it does **not** check +0x2A8. Do not reuse the blue
accessor unchanged. `SetInitialPosition` clears target +0x280, so an early
launched shell can legitimately have no target yet.

Constructor `8079F510` installs table `808CD798`. Its current state is u16
**+0x2B4**, pending state s32 **+0x2B8**, and counter u32 **+0x2BC**.
The seven update entries are `8079FEE0`, `8079FEE0`, `807A00D0`, `807A01D0`,
`807A037C`, `807A0590`, `807A06D4`. Their MAP names are unnamed, so this study
does not assign speculative labels such as "orbiting" to those numbers.

There is a better launch candidate than movement: `Item::ObjThrowable::OnFinishThrow`
(USA `807A7EB0`) calls `Item::ObjHolder::OnFinishThrow` (USA `8078DBB0`).
At the holder callback, incoming r3 is the holder and r4 is the object. The
function moves that object into the prefix counted by holder +0x18, incrementing
that count unless it is already in the prefix; its search uses the active
count at +0x14. Capture arguments before native execution because it overwrites
r4. Filter by the red holder identity and compare membership before/after.

This is a concrete launch-observation candidate for avoiding orbiting triple
shells. **Still test** held single reds, all three orbiting reds, each released
red, backward throws and shells spawned through other paths. A native callback
name and one traced caller do not prove all those lifecycle cases.

## Current red-director weaknesses to address

`tv_director.part.h` scans the whole pool, treats position change as liveness,
and picks the nearest racing kart. It requires ten consecutive closing steps,
500 units of approach and estimated arrival within 60 steps. Those checks were
added for real playtest problems, but remain geometric guesses.

- Replace nearest-kart victim inference with a validated native target. No
  target means unknown, not "pick someone nearby". Backward shots can be
  interesting without a homing target, but need a separate collision-threat
  analysis, not false targeting metadata.
- Maintain lifetime/generation and observed launch state. A stationary frame
  should not rearm a previously covered shell; moving held shells should not
  count as newly launched. Track all active reds independently with a bound.
- `track->fired=true` currently happens before the event is accepted into
  `g_tvItem`. If a stronger event is live, this shell's opportunity is consumed.
  Split detected, pending, accepted and covered states; expire events when no
  longer relevant rather than retrying indefinitely or losing them immediately.
- Approach ETA uses one tick's distance reduction. Retain a short stable
  estimate against the actual target; invalid target, increasing separation,
  destruction or route discontinuity should invalidate the threat estimate.
- Do not promote every red shell to blue-shell priority. Prefer a view showing
  the target, incoming shell and defense during a consequential battle. Use a
  projectile-follow angle selectively; flight through empty track need not
  interrupt a better contest. Destruction by scenery is not a successful hit.

## Candidate registrations (PAL values used by this repository)

| Purpose | PAL | USA | Japan |
|---|---|---|---|
| Matrix construction | 80214770 | 802146D0 | 80214690 |
| Race camera update / restore boundary | 805A21D0 | 80597198 | 805A1B50 |
| Blue initial position | 807AC634 | 807A198C | 807ABCA0 |
| Blue update sample | 807AD118 | 807A2470 | 807AC784 |
| Blue kill / explosion transition | 807AE414 | 807A376C | 807ADA80 |
| Blue finished kill | 807AE574 | 807A38CC | 807ADBE0 |
| Red initial position | 807AA688 | 8079F9E0 | 807A9CF4 |
| Red update sample | 807AA87C | 8079FBD4 | 807A9EE8 |
| Red kill | 807AB788 | 807A0AE0 | 807AADF4 |
| Red finished kill | 807AB810 | 807A0B68 | 807AAE7C |
| Holder finished throw | 80796BBC | 8078DBB0 | 80796228 |

Addresses match all three MAPs and the PAL-to-region ranges. Object layouts
and static tables were checked only against the USA data; this is not a
cross-region runtime certification. Observe update/launch/retirement first;
do not register every phase callback when a post-update state snapshot suffices.

## Repeatable check and next executable milestone

Run from the repository:

```powershell
./docs/8-player/research/Check-ShellCameraHooks.ps1 -GeneratedDir D:/mariokart_8_player/twelve-ws/BuildWorkspace/generated
```

Passed: three camera vtable entries, fourteen blue/red state update records,
and fourteen named symbols against all three region MAPs and address ranges.
StaticR SHA256: `BE00E6B2F656D5EBD62050DAA162523C9F7ABCD02FD51A12B6C1A044F10E0F69`.
This checker reads local game-derived data but neither copies it into the
repository nor modifies the workspace/build. It is not a simulation test.

The next runtime milestone is a scoped, off-by-default observation patch:
bounded per-tick records of shell lifetime, launch, current/pending phase,
target and position, correlated with the exact TV matrix build and culling
pass. Verify three-player/native and expanded TV paths. Then install the
blue-shell rig at the resolved matrix seam and compare human-camera traces,
listener matrices and simulation state. Red coverage can consume the same
subject tracker after launch classification is validated. Conductor ownership
is still needed for shared runtime edits; this branch adds research/checks only.
