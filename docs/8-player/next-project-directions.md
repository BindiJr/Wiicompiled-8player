# Next directions: event displays, broadcast cameras, battle rules, online

Research checkpoint, December 11, 2026. Main source snapshot: `46dffba9`; Aurora inspected read-only at `76a4c2ef`. Branch: `codex/next-directions`. No game code changed, builds started, or games run. Claude's ongoing 12-player work is outside this snapshot. This is a proposal, not an addition to the conductor's backlog.

## Recommendation

Build an event-display foundation first: one simulation, selectable pictures on two windows. It serves both the audience broadcast and six players on each TV. Begin by presenting existing pictures; add an independent broadcast camera afterwards. Develop humans-only battle as a smaller separate feature. Treat elimination battle and expanded online participation as separate projects.

| Direction | Existing foundation | Main unknown | Suggested priority |
|---|---|---|---|
| Broadcast controls | Automatic director, events, tower, native camera target switching | Separating director decisions from an existing spare screen | High |
| Two output windows | SDL window-to-surface helper, final GPU presentation pass | Single global output state and presentation scheduling | First technical probe |
| Six players per TV | 12 cameras, ultrawide 6x2 layout | Output crops, assignment, shared UI, resolution | First useful display milestone |
| Independent broadcast at 12 players | Automatic camera and spare-view infrastructure | A thirteenth view, culling and draw cost | After output probe |
| Humans-only battle rules | Battle mode and absent-racer handling | Menu integration and battle setup preserving absent racers | Small feature candidate |
| Elimination battle | Existing balloon damage and battle end paths | Elimination, target filtering, win conditions and results | Separate gameplay milestone |
| More than two locals online | Socket HLE and Retro Rewind build profile | Per-console racer ownership and packet assumptions | Research only until target chosen |

These are relative scope assessments, not completion estimates.

## What the camera actually does today

Read: `runtime/src/hle/eight_view/tv_director.part.h`, `screens.part.h`, `eight_view_race_table.h`, `eight_view_counts.h`; docs 22, 23 and 29.

- `DirectTvCamera` (line 252) already ranks fights, item threats, moments, human airtime and final-lap stories. It has shot commitment, interruption tiers and a cooldown before returning to the racer just left. Replacing this with another rotating camera would lose substantial work.
- `WriteTvRacer` (line 191) changes the camera's followed racer. The native automatic camera chooses the actual course shot. Following a pack's middle racer is not a new aerial camera or a guarantee that every racer fits in frame.
- `RotateTvCamera` (line 856) returns immediately when there is no TV slot. Its director/event updates are consequently coupled to the existence of a spare screen. Twelve humans occupy all twelve supported screens: a broadcast needs either reuse of their rendered views or another view independent of player allocation.
- The race table already distinguishes TV screens from player screens and has separate flags for HUD, Lakitu, audio, local construction and finish waiting. Preserve that separation; a broadcast camera must not become another racer or local controller.
- The auto-camera selector in `screens.part.h:708` distinguishes chase views from TV views. This is a lead for selectable shot modes, not proof that changing modes mid-shot is safe. Trace mover lifetime/reset first.
- Old roadmap sections are historical. Doc 29 and the director source explicitly supersede the video replay buffer proposal in doc 23. A second output does not require replays or a second simulation. Live arbitrary-angle replay remains a separate problem.

### Proposed first broadcast experience

Provide Auto, Hold selected racer, Next/previous racer, Follow leader, and Return to Auto. Add chase versus native course-camera selection after confirming mover transitions. Operator controls should use keyboard or a dedicated assignment without consuming a player's pad inputs.

Separate the output of race observation from its presentation:

1. Read one race snapshot at each simulation step, even without a spare TV cell.
2. Produce a shot request: racer, optional rival, shot mode, reason, minimum hold and interruption priority.
3. Apply that request to a spare TV camera, dedicated camera, or selection of an existing player picture.
4. Draw broadcast graphics for that output rectangle, independently of the player grid.

Keep the current director's behavior as the starting policy. Manual hold wins until the operator releases it. Preserve decision logs so bad cuts can be explained from evidence.

### Camera language worth adding

These are proposed design rules, not a claim of an established MKW broadcast standard:

- Chase view for readable driving and item use; native trackside shots for variety; an elevated trailing shot for a nearby fight or pack.
- Cut between distant racers. Smooth the motion of a continuous shot; do not fly the camera through the course between unrelated subjects just to make every transition smooth.
- Hold through the outcome of an overtake or impending hit. Avoid repeatedly interrupting one incident with another alert.
- Keep identities, position, lap and the reason for the shot legible. Mark estimated gaps as estimates; normalized course progress is not a measured time interval.
- Use route/checkpoint relationship as well as world distance. Nearby karts on an overpass or opposite parts of a folded track may not be fighting.
- For an elevated two-kart shot, fit the relevant pair with bounded distance, height and FOV. Reject obstructed/invalid framing and fall back to chase. Tunnels, caves, bridges and indoor sections rule out a universal overhead camera.
- Protect the finish, then cover remaining human battles. Give the audience an occasional overview without zooming so far out that everyone becomes a dot.

A map/position overview is a useful early alternative to a true overhead 3D view. It still needs output-specific UI composition, but not another world-camera draw.

## Two TVs: a concrete first route

Doc 74 and `screens.part.h:376` already select a 6x2 grid for 11-12 players on sufficiently wide outputs. A 32:9 canvas split into left/right halves gives two 16:9 outputs, each containing a 3x2 grid. This is a particularly good proof of concept because the number of world views remains twelve.

Do not simply enlarge the present 4x3 frame's halves: that produces the wrong arrangement and aspect. Configure the logical canvas to the combined display shape, render the 6x2 layout, and copy the appropriate source rectangle to each output.

Player ordering needs explicit treatment. With conventional row-major numbering, the left half contains P1-P3 and P7-P9, rather than P1-P6. Introduce an output/view assignment map, or expose the actual assignment clearly. Confirm the code's actual ordering before implementing a remap; never change controller ownership to change where its picture appears.

At two 1920x1080 outputs, the proposed combined target is 3840x1080. Six equal cells on each output are 640x540. That doubles pixel area relative to twelve equal cells on one 1920x1080 display, but does not imply equal performance: increased internal resolution adds GPU cost, and the game's EFB scaling limits must be checked. Cropping a low-resolution frame and enlarging it does not create detail.

Shared HUD, minimap, menus, pause and results need deliberate policies. A shared element at the combined image's center could straddle the TV seam. For the first probe, crop the race and mirror full menus when outside the race; a finished feature needs readable per-output shared UI. Decide how audio is routed rather than accidentally duplicating every sound.

### Renderer evidence and boundaries

Aurora's `lib/dawn/BackendBinding.cpp` already provides `create_window_surface(instance, window, label)` for a supplied SDL window. The obstacle is higher-level ownership: `lib/window.cpp` owns `g_window`; `lib/webgpu/gpu.cpp` owns `g_surface` and a surface configuration; `lib/aurora.cpp:916-1148` acquires, copies and presents through that global surface.

Window event handling already filters many operations to the primary window, but secondary-window close, resize, focus, fullscreen and display changes need their own handling. Audit hotkeys too: the Alt+Enter branch currently changes the primary display mode without a primary-window condition.

Proposed output record: window, surface, configuration, pixel size, selected source rectangle, active/minimized state, and presentation policy. Keep one GPU device and queue where both surfaces support it; verify capabilities on each. A second window should not change the game's logical aspect simply because it was resized.

Start with same-adapter desktop outputs. Do not promise cross-GPU behavior or all platforms from a Windows proof. Mixed refresh rates are a key risk: blindly waiting on two FIFO presents can stall gameplay. Keep the primary gameplay cadence authoritative and measure secondary acquisition/presentation stalls. An audience-only output may repeat/drop frames; a second gameplay TV needs equivalent playability and explicit testing on both displays.

SDL primary references: [window creation](https://wiki.libsdl.org/SDL3/SDL_CreateWindow), [window IDs](https://wiki.libsdl.org/SDL3/SDL_GetWindowID). Use the checked-in SDL/Dawn versions when implementing, not browser WebGPU examples as if they were native Dawn APIs.

### Probe and acceptance gates

1. Mirror the existing final texture into a second window, disabled by default. No extra game-camera draw. Verify resize, minimize, closing only the secondary, monitor unplug/recovery and application exit.
2. Select an existing player/TV source rectangle. Verify orientation, crop boundaries, aspect and no stale texture use. This proves output routing; it is not a full-resolution independent camera.
3. Use the combined 6x2 canvas for two 3x2 outputs. Verify twelve unique player assignments, menus, HUD, finish/results and controller input while either window has focus.
4. Measure frame times and visible latency on both displays with equal and mixed refresh rates. Follow the repository timing slot rules; do not run measurements alongside Claude's builds/tests.
5. Add manual broadcast selection and run the director independently of spare-cell allocation.
6. Only then investigate the extra camera and its per-view state, culling, effects and render budget.

The current `kMaxScreens = 12` is a view ceiling, not a reason to raise `kMaxLocals` or the racer count. `kBanks` assumes whole groups of four. A thirteenth camera cannot be obtained safely by changing one constant; compare a dedicated observer pass against additional bank capacity after tracing all per-view resources.

## Battle rules

Humans-only is the best first option. `eight_view_picks.cpp:781` already has `FillEmptyPlayerRacers`, which accepts both VS and battle and fills missing selected-human entries while leaving racers past them absent. It does not create a battle rules page or prove that all battle setup paths preserve absent entries.

Trace battle menu setup, racer counting, team balancing and KMG parameter selection. Add a battle-specific rules page using the existing VS control style and reusable controls where practical. Do not route into an entire VS page that may write unrelated race settings. First setting: CPUs on/off. Verify supported player counts, unequal teams, one-human edge cases, results and next battle. Current source still explicitly describes Coin Runners/other battle resources limited to eight screens; rebase against Claude's completed work before promising 12-player battle.

Elimination is a new ruleset, not merely disabling balloon replenishment. Define starting balloons, damage and falling penalties, whether stealing can replenish, behavior at zero, invulnerability, item targeting, collision, spectator controls, victory, simultaneous elimination and timeout/ties. Decide teams versus free-for-all independently. First implementation should preserve existing teams and award victory to the last surviving team; free-for-all requires further HUD/results/team audits. This is a proposed first milestone, not an assumption about the user's final preference.

Doc 24 supplies investigation leads: `GMDataBalloonBattle` collision handlers, `CanRaceEnd`, `GMDataBattle::Init`, the battle team flag and results controls. Those original guest functions were not retraced for this research pass. Keep eliminated racers allocated; do not delete objects during the race. Suppressing their participation safely needs verification across items, collisions, scoring and end-of-battle behavior. Existing timed battle remains unchanged as another selectable mode.

## Expanded local players online

The README already documents a Retro Rewind static profile. Therefore "port Retro Rewind first" is not an established prerequisite. Compatibility between that profile and this fork's latest local-player changes still needs verification.

This pass inspected the presence of socket HLE, not the original racing protocol. Socket connectivity alone does not establish support for more local participants. Investigate console IDs versus racer IDs, room seat allocation, per-console local-count fields, selection packets, per-racer update packets, results, disconnect handling and mode compatibility. Do not assume changing the menu limit or a count field is sufficient.

Choose a target before implementation: private compatible-client LAN rooms, a particular Retro Rewind backend, or compatibility with existing clients. These are different projects. Begin with two machines and a known-working one-local-per-machine baseline; establish two locals; then attempt three plus one in an explicitly private test environment. Capture seat mappings and packet sizes, not just whether race loading succeeds. No server changes or live public-room tests are part of this proposal.

For Lanarchy, two TVs on one simulation delivers the immediate twelve-person benefit without introducing synchronization and room-protocol work. That is why it ranks first here.

## Handoff

Built: this research note only. Checked: source paths/symbols, snapshot identifiers, document diff. Not tested: a second window, custom camera, new battle rules, network participation, performance or hardware behavior. No merge or push. Recommended next brief: optional secondary-window mirror of the existing frame, confined to a separately assigned Aurora branch, followed by source-rectangle routing.
