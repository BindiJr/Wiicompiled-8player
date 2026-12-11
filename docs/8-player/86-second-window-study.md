# 86. Second-window mirror: implementation study

December 11, 2026. Research only, branch `codex/next-directions`. Read main at `46dffba9`, Aurora at `76a4c2ef`, pending Aurora U2 at `a7c32ea`, and parked HDR at `621b22f` (`hdr-output`). No code changed or executable run.

## Decision

Proceed to a small, optional desktop SDR mirror of the already-rendered game image. Keep one simulation, one world rendering pass and one GPU device. Give the mirror its own window, surface configuration and lifecycle. Do not invoke the entire existing present function twice.

This is technically plausible from the inspected source, not demonstrated in the game. The first success criterion is correct output and independent lifecycle. The second, equally necessary criterion is that the secondary surface does not materially disturb primary presentation. Two displays working visually is not evidence that their pacing is acceptable.

## Conductor coordination

Mason explicitly requested coordination. A message was delivered through Claude's UI to **Mario Kart Wii rendering pipeline** (`local_95fc6cde-1d56-4ab2-bc40-b70443e99ca0`). The conductor approved research in this worktree, reserved doc 86, and said no builds, game runs, merges or pushes for this pass. Implementation returns as a proposal for an assigned brief and owner. Codex's repository-specific branch rule remains `codex/<task>`.

Conductor flags: use the eventual U2/#465 presentation path; D1 draw-replay submission policy is awaiting timing; HDR is parked but overlaps output format; preserve F7/glitch capture and black-present detection. Read doc 40 again before implementation. Keep display mechanisms in Aurora and player/view assignment in game layout code. Do not run games in the conductor's reserved overnight timing window; all later checks use the project slot/remote workflow.

## Source trace

Line numbers in this table refer to inspected current Aurora, not the pending merge.

| Stage | Source | Finding and implication |
|---|---|---|
| End guest rendering | `lib/aurora.cpp:867`, `end_frame_gx` | Drains GX/FIFO, finishes texture work, then chooses the presentation source. |
| Select image | `lib/aurora.cpp:877-886` | Prefers `displayCopyTexture` when produced, falls back to `webgpu::present_source()`. The comment explicitly excludes post-copy EFB draws from the displayed image. Mirror this exact selection. |
| Preserve references | `lib/aurora.cpp:911` | Captures `presentSource` and moves `displayCopy` into the render-worker callback. This establishes lifetime for the existing path; it does not make mutable texture contents an immutable historical frame. |
| Worker execution | `lib/gfx/frame.cpp:1087`, `end_frame` | Queues frame completion, supplies interpolation replay, then retires frame resources after the callback. Attach mirror work within this ordered path initially. |
| Output composition | `lib/aurora.cpp:969-1047` | Selects RmlUI replacement or game image, resamples/upscales, applies video black/brightness, optionally overlays RmlUI, then draws ImGui. A game-image mirror is not automatically a pixel-identical copy of the final desktop window. |
| Submit and display | `lib/aurora.cpp:1069-1159` | Submits commands, records captures/probes, waits for primary deadline, presents, updates pacing/statistics and handles surface failure. Most of these side effects must happen once, not once per window. |
| Interpolation | `lib/aurora.cpp:1166-1210` | Generated pictures and the native picture share presentation machinery. Their number/admission depends on the primary display. Begin with interpolation disabled in the experiment, then verify native-only mirror behavior when interpolation is enabled. |
| Window/surface binding | `lib/dawn/BackendBinding.cpp`, `create_window_surface` | Already accepts an SDL window argument and creates a surface for it. Reuse this mechanism; do not create another renderer/device merely for the mirror. |
| Resize | `lib/webgpu/gpu.cpp:1352`, `resize_swapchain_internal` | Changes the surface AND recreates shared color/depth/normal targets. It is not a safe secondary-window resize API. |
| Event boundary | `lib/window.cpp:341-378` | SDL events queue resize information; GX frame begin applies it, synchronizing with the render worker. Use a similarly explicit lifecycle boundary for the second output. |
| Teardown | `lib/aurora.cpp`, `shutdown`; `lib/webgpu/gpu.cpp:838-865` | Existing shutdown drains rendering before graphics teardown, then destroys SDL windows. Surface retirement includes queue completion/device processing. Secondary destruction must preserve this ordering. |

## Proposed first experiment

Scope: Windows desktop, one extra resizable window, same selected adapter/device, SDR, whole game image, test switch off by default. Start at a modest size such as 960x540, retaining the source aspect with bars. Use the same image frame, black flag and brightness as the primary output. Do not add camera, crop, game-layout, controller or persistent settings changes yet.

The mirror contains native game HUD because that is part of the game image. Proposed first-probe policy: exclude the F10/ImGui operator overlay; explicitly restrict testing to the normal GX path rather than silently mishandling RmlUI replacement screens. A later full-window mirror would need final compositing, including applicable UI, into an offscreen texture or equivalent composition on both outputs. Do not call this initial game-image mirror an exact desktop-window mirror.

Proposed temporary switch name: `AURORA_MIRROR_WINDOW=1`, subject to conductor assignment. No setting exists yet. Prefer initial creation at startup and close-to-disable for the first implementation; reopening/toggle UI can follow. Disabled must leave the ordinary path unchanged, with no extra surface acquisition or GPU work.

### Proposed ownership and frame sequence

Keep SDL creation, pixel-size queries and window destruction on the SDL main/event thread. Keep mirror GPU encoding and queue submission on the current render worker. A small mirror module owns its surface state; window events submit requests rather than reconfiguring a surface while a worker uses it.

1. Create a hidden secondary window on the SDL thread; record its ID and pixel size.
2. At an agreed safe boundary, create/configure its surface against the existing adapter/device. Query that surface's capabilities. Disable only the mirror if initialization fails. Show it after initialization.
3. The existing frame callback captures the selected game texture and its video state. Preserve the current primary submission/presentation path.
4. After the native primary present attempt, encode a small additional sampling pass into the secondary acquired texture and submit it on the same queue, while the source references remain alive. Keep this before the callback returns and before resource retirement. This avoids placing mirror acquisition before this frame's primary present; it can still delay the next frame and therefore requires measurement.
5. On close, mark the mirror disabled and reject further work for its generation. Retire outstanding acquired/submitted work and release/unconfigure the surface, then acknowledge destruction to the SDL thread. Do not destroy the native window first.

The exact attachment point must be rebased onto U2/D1's final submission scheme. Avoid an independent presentation thread in the first experiment: retaining a texture handle alone does not prevent the next frame/interpolation slot from overwriting its contents. A later asynchronous mirror requires explicitly owned image slots, completion tracking, bounded queueing and a latest-image policy.

### State to isolate

| Mirror state | Why it cannot share the primary singleton |
|---|---|
| Window ID, native handle, pixel dimensions and generation | Event routing and stale close/resize requests must affect only their own output. |
| Surface, capabilities and actual configured format | A second monitor/surface may support different modes or formats. |
| Present mode and visibility/availability | An unavailable mirror must not pause the game or release the primary surface. |
| Output viewport and aspect fitting | Mirror resize changes presentation size, not guest render size or camera aspect. |
| Copy pipeline keyed by target format | `create_copy_pipeline` hardcodes the primary configured format. Reuse only when formats actually agree; otherwise create a matching pipeline. |
| Any resample target/uniform storage | Current resampling owns one global target and one uniform buffer. Two output sizes must not race through them. |
| Telemetry and errors | Mirror presents must not increment primary presented-frame counts, move the vblank tracker, or trigger primary recovery. |

The first probe can sample the selected source directly with a mirror-owned copy pipeline, avoiding both MetalFX and the global resampler. This permits a filtering difference from the primary's area-downsampled image. If matching downsample quality is required later, add per-output resampling resources rather than reuse the global scratch state blindly.

`resample_present_source` writes one global uniform buffer with `Queue.WriteBuffer`. Calling it twice for different sizes before submitting the encoded work creates a hazard: both passes can observe the latest contents. Distinct buffers/ranges with correct write/submit ordering are required. This is an identified integration risk, not a reproduced defect in today's one-output path.

## Pacing: the main acceptance gate

Pending U2's `lib/aurora.cpp` contains an opt-in FIFO/interpolation vblank grid, slot selection/drop logic, a last-shown-vblank tracker, and a fallback native image when a group has shown nothing. The current branch's presentation line numbers are not a reliable implementation patch location after that merge.

The mirror must not call primary `report_native_ready`, `report_display_present_wait`, `note_vblank_present`, `note_present_for_stats`, `gfx::after_present`, or primary `record_present` merely because it presented a second image. Preserve the primary's capture/probe and frame-completion semantics. Give mirror telemetry a distinct output ID and content-frame ID.

Query support for Immediate/Mailbox and measure both where supported. Do not assume either mode makes acquisition or presentation nonblocking. Do not silently use a second blocking FIFO surface as an allegedly free fallback. For the first probe, decline unsupported configurations with a log message rather than compromising primary pacing unnoticed. No busy waiting for a drawable.

A timeout/lost/outdated mirror surface should skip that mirror update and schedule its own recovery. It must never call global `window::set_surface_ready(false)` (which sets a game pause reason), `webgpu::release_surface()` (primary), or the primary refresh event. Dropping a mirror update is preferable to building an unbounded backlog, but a blocking API call cannot be retroactively cancelled by a frame budget. Measure actual blocking before claiming isolation.

Log primary and secondary acquire duration, present duration, content ID, result/status and secondary resize/close events. Compare primary frame-time distribution and long stalls against mirror-off, not just average FPS. For two gameplay TVs later, require visible latency checks on both; an audience mirror that occasionally skips updates is a different promise.

## Window and GPU lifecycle pitfalls

- `SurfaceLock` only takes an Android activity lock; it is a no-op on Windows. It does not solve desktop resize/present concurrency. Use explicit worker ordering and acknowledgements.
- `targets_primary_window` treats events without a window as primary, appropriate for shared events; distinguish actual window-specific events by ID. Gamepad discovery remains global.
- The Alt+Enter branch currently changes the primary display without a primary-window guard. Secondary key events must not inadvertently fullscreen the player window.
- Primary focus loss currently clears input state; optional pause-on-focus-loss uses the primary window. Define whether focusing the mirror counts as staying within the application. Do not enable background input globally as a workaround. For the first passive mirror, evaluate a supported nonfocusable-window flag or a narrow application-window focus policy.
- Use pixel dimensions, not logical desktop coordinates, for surface configuration. Coalesce resize events; skip zero-sized/minimized outputs and configure once a valid size returns.
- Surface generation numbers prevent a queued resize for a closed window from configuring a reopened one. Closing the mirror must not issue application exit; closing the primary retains normal shutdown.
- Keep the secondary GPU resources before device destruction and SDL windows before SDL shutdown. Review the existing surface-retirement mechanism when deciding how to acknowledge native-window destruction; CPU worker drain alone is not GPU completion.

## HDR and backend boundary

The parked HDR branch keeps scene/UI in SDR and changes the output to an scRGB surface with a dedicated conversion step. It also uses global `g_active`, status, scene/UI targets and a display query that selects the primary window. Therefore HDR output is not automatically transferable to a second surface. First probe: SDR only and explicitly unsupported when its source/output color contract is unknown. Later support needs per-output display metadata, format and conversion policy.

Dawn and SDL already support the required building blocks; the remaining work is integrating them with Aurora's lifecycle. Do not advertise all-backend support from one D3D12 run. Test the backend actually selected, then expand to Vulkan/other desktop targets. Mobile output support and cross-adapter sharing are out of scope.

Dependencies inspected: SDL default 3.4.10; Dawn package `v20260807.225922`, source ref `1155e0ed531126f33a1279afa029349651ca1c93`. Verify the implementation build's actual resolved versions before relying on flags or surface statuses.

## Reviewable implementation brief

1. **Goal:** an optional second desktop window shows the same native game frame and closes independently without changing simulation or primary render dimensions.
2. **Proposed owned files:** Aurora `lib/window.cpp/.hpp`, a new mirror module, a narrow `lib/aurora.cpp` integration point, its CMake source registration, and only the GPU helper declarations/implementation needed for output-format-specific copy. No game menu/layout files or pacing-policy rewrites. Conductor must assign shared files before coding.
3. **Done means:** build succeeds; disabled M8 baseline passes; enabled mirror passes lifecycle and image checks below; conductor reviews primary pacing evidence before enabling broader use. No default change.
4. **Out of scope:** 6+6 crops, thirteenth camera, HDR, RmlUI replacement mirroring, second simulation, independent presenter thread, persistent UI and online work.
5. **Handoff:** separate assigned implementation branch; report exact base, source changes, image/pacing evidence, and untested hardware cases. This research branch contains documents only.

| Check | Required observation |
|---|---|
| Disabled baseline | Same primary output and behavior; no mirror GPU work. |
| One-display smoke | Two windows show matching game content/frame IDs; native HUD, video fade/black transitions and bars correct. |
| Resize/DPI | Mirror resize/move does not recreate primary EFB/depth targets or change player aspect. |
| Close/minimize/restore | Secondary alone stops/resumes; no primary exit, pause or stale surface access. |
| Focus and hotkeys | Player controls remain correctly assigned; secondary input does not trigger primary fullscreen/UI actions. |
| Race/menu/results | Normal GX screens remain correct; unsupported composition modes are explicit. |
| F7 and black detector | Existing primary captures and diagnostics remain valid and frame counts are not doubled. |
| Equal/mixed refresh | Primary acquire/present timing and stalls compared to baseline; mirror latency recorded. |
| Interpolation and native rate changes | Later staged check after native-only proof; no incorrect content timestamp or vblank feedback. |
| Failure/shutdown | Mirror surface failure contained; primary/device loss and program exit follow orderly cleanup. |

Use existing test slots and isolated test copies. Measurements need the timing slot; no timing claim from concurrent builds. Do not write a new broad game harness for the first probe. Small targeted lifecycle tests may be justified once the interface exists.

## External primary references

- [SDL_CreateWindow](https://wiki.libsdl.org/SDL3/SDL_CreateWindow): pixel versus window-coordinate size and main-thread window creation.
- [SDL_DestroyWindow](https://wiki.libsdl.org/SDL3/SDL_DestroyWindow): main-thread destruction and event-loop implications.
- [Dawn ManualSurfaceTest](https://dawn.googlesource.com/dawn.git/+/0c898d17689bc86a3c3197c284c42a60c0040e25/src/dawn/samples/ManualSurfaceTest.cpp): upstream multi-window testing examples, including mixed present modes. This supports feasibility, not Aurora performance claims.
- [Dawn SurfaceTests](https://dawn.googlesource.com/dawn/+/refs/heads/chromium/7746/src/dawn/tests/end2end/SurfaceTests.cpp): capability checks and surface configuration/lifecycle test cases. Backend-specific caveats in upstream tests reinforce the need for local validation; this is not the pinned project revision.

## Result

Research supports a bounded SDR mirror experiment. Biggest identified traps: selecting EFB instead of the actual display copy, secondary resize rebuilding primary targets, shared resample uniforms, primary pacing feedback being updated twice, and teardown assuming a Windows surface mutex that does not exist. Implementation should start on the conductor-selected post-U2/D1 base. No feasibility, timing or hardware test has yet been run.
