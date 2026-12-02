# R7: One pause that stops the whole game Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** P, the gamepad's Back, the date line and a "Paused" mark pause and resume the game in every scene, focus loss pauses until the player resumes, everything in the world holds while paused, and a paused game that nothing changes publishes, uploads and draws nothing.

**Architecture:** `core::Logic` owns the one pause: its frozen ticks already hold the simulation counter and the render clock. A paused tick runs a new `Simulation::Decide` for the presses a pause still takes (`Select`, `WalkTo`) and drops gameplay presses, so no world system checks a pause flag. The world's own pause (`WorldState::paused`) leaves the game, the save and the hash. The logic skips idle paused publishes, the renderer keys each upload on what it is built from, and the app waits for events and draws only on change while paused or unfocused.

**Tech Stack:** C++23, SDL3 (`SDL_WaitEventTimeout`), doctest.

**Status:** approved 2026-12-02 with its calls, subagent-driven.

**Spec:** `docs/superpowers/specs/2026-12-01-pause-design.md` (approved 2026-12-01); parent `docs/superpowers/specs/2026-11-25-review-mediums-design.md`, area R7 (GAP1-CLOCK-DISCIPLINE-PAUSE-01, -02, -03, X-ACCESSIBILITY-04, backlog audit 12).

## History

- The spec's History holds the design's past. Since it was written, R5b and R8 merged into this branch's base:
  - R5b: `Host::Tick`'s portal gate is `(dashing || held) && !world.paused && OnPortal()` (`host.cpp:1096`). `Host::Move` returns `void` and ends the route on held movement even while the world is paused (`:1244-1254`). Host tests cover "a route paused with the cultivator in the portal's step area holds it there" (`host_tests.cpp:3187`), the paused one-tile walk-to (`:3223`) and paused held movement (`:3241`).
  - R8: focus loss runs `App::NoteFocus` (`app.cpp:626`: `Bindings::ReleaseAll`, `DeviceInUse::ReleaseSticks`, `CameraControl::LoseFocus`). The HUD's notice row lies below the date line's row (`AppendNoticeRows`), and the app shows exactly one of `BuildQuitPrompt` and `BuildNotice` per frame. The date line's row is free in scenes without a calendar.
- From the code survey (2026-12-02):
  - `ActionKind`'s byte is what replay files store (`REPLAY_FORMAT = 6`, `src/core/replay.cpp:16`). Removing `Resume` shifts every later kind, so the format rises.
  - The world's clock layout is versioned by `WORLD_VERSION = 9` (`src/game/host.hpp:88`, hashed). `tests/support/saves.hpp` mirrors the clock layout by hand (`SavedClock::paused`).
  - `Logic::RunBurst` publishes at the end of every burst, unconditionally. `Handover::SendView` overwrites without comparing, and `ViewReport` has no `operator==`.
  - Every upload except instances (`Snapshot::sequence`), the glow table, terrain and the map's ribbons runs every frame, unkeyed. No upload counter is exposed.
  - `RenderTick` is in ticks; nothing converts it to seconds. `FogFade::Update` and `DrawClouds` take frame-clock time.
  - `Window::Poll` waits only while hidden. `WindowState` records neither a resize, an expose nor any event.
  - `date_paused` already reads "Paused" (en) and "暂停" (zh).
- Nothing in this plan was tried and rejected before.

## Global Constraints

- One pause, owned by `core::Logic`; no world system checks a pause flag (anti-goal).
- While paused: the simulation counter, the world clock and the render clock hold; `Select` and `WalkTo` go through `Decide`; held movement is ignored; `Cast`, `DebugBurst`, `CycleScene` and `AdvanceCalendar` are dropped with one debug log line per dropped kind and tick; `Save`, `Load`, `ToggleRecording`, `PlayReplay` and `ReloadData` run as today; camera controls never reach the logic.
- Only P, Back, the date line's click or the pause mark's click resume (`TogglePause`). Focus loss and minimising send `Pause`, and nothing resumes on focus regain, except in unattended runs (`--camera-path`, `--quit-after`).
- The world reads the render clock and the UI reads the frame clock: the clouds' bob and drift and the fog's fade move to the render clock, while labels, captions, the glyph cache and the pause mark stay on the frame clock. Notices read wall time.
- No compatibility before 1.0: the save (`WORLD_VERSION` 9 → 10) and replay (`REPLAY_FORMAT` 6 → 7) formats rise, with no migration.
- Accessibility first: pausing by keyboard and gamepad in every scene, resuming by mouse too; the pause changes no difficulty; the pause mark is text under the existing text settings.
- Bugs in `src/` are fixed test-first: each task's failing test is committed with its fix. Tests check ~20 representative samples, never sweeps.
- Hot paths compute only what is shown: a paused frame changes no GPU data nothing visible asked for.
- Code comments say why, never cite the review, spec or plan.
- `reference` pictures stay as they are.
- Gates: a round runs `pixi run project_n test --suite <s> [--test <t>]`; a task ends with `pixi run project_n test` and `pixi run project_n lint --range <task base>..HEAD`; the controller builds `pixi run project_n build --preset linux-gcc --mode release` and `--preset windows-msvc --mode release` in the main checkout after each wave lands; the branch head runs `pixi run project_n check`.

## Review Focus

1. Focus is lost mid-fight and regained with no input. The game stays paused and the dying, cooldown and respawn progress hold; P then resumes from exactly where it stood. Task 2.
2. P is pressed during a scene change, which `Wait()` handles: the toggle is taken, not lost, and two toggles in one tick cancel out. Task 1.
3. A live P during a replay's playback changes nothing. A focus loss during playback is handed back as the live pause when playback stops. Task 1.
4. Two `WalkTo`s while paused: the second replaces the first's route, no world tick passes, and on resume the cultivator walks the second route. Task 2.
5. The window is resized or exposed while paused and idle: a frame is drawn. Idle, nothing is drawn. Task 8.

## Calls made in this plan (not the spec's; check them)

- `Resume` is removed and `ToggleWorldPause` is renamed `TogglePause` in its place, so `REPLAY_FORMAT` rises.
- One string serves both uses: `DatePaused` is renamed `Paused` (`strings.yaml` `paused`), the mark after the date and the mark alone, instead of a second string with the same text.
- The spikes run after the pause and the pacing code exist (Task 9), not as the first task. They need a pause in the arena to measure, and the pacing code takes the caps as dev flags, so the measured values change only constants.
- The caps stay as dev flags (`--paused-cap-hz`, `--unfocused-cap-hz`, `--paused-redraw`), documented in `src/app/module.dox`, so the caps can be measured again later.
- An unattended run sends `TogglePause` back on focus regain only when the drawn snapshot was running when the focus went.

## Waves

| Wave | Tasks | Needs |
|---|---|---|
| 1 | 1, 5 | main. 1 edits `app.cpp`'s `HandleInput` and `hud.cpp`'s `DateLineClick`; 5 edits `app.cpp`'s fog update in the draw lambda. The second to pass review rebases. |
| 2 | 2, 4, 6 | Task 1 (`Simulation::Decide`, `TogglePause`, `Snapshot::paused`) for 2 and 4; Task 5 (`cloud_draw`, `renderer_world_map.cpp`) for 6. Task 2 is game-only, 4 is `logic.*` only and 6 is `gfx` only. |
| 3 | 3 | Task 2 (`host.*`) |
| 4 | 7 | Task 3 (`Hud::BuildDate`'s signature) |
| 5 | 8 | Tasks 4 and 6 (an idle paused frame copies nothing) and Task 7 (`app.cpp`) |
| 6 | 9 | Task 8. The spikes run alone, with the user: they take the display |
| 7 | 10 | every task (docs) |

---

### Task 1: the logic owns the pause

implementer: opus · review: full

**Files:**
- Modify: `src/core/frame.hpp` (`ActionKind`, `Snapshot`), `src/core/logic.hpp`, `src/core/logic.cpp`, `src/core/replay.cpp:16`
- Modify (callers): `src/game/host.cpp:1160` (`TakeActions`), `src/app/app.cpp:47-58,637-650`, `src/app/hud.cpp:97`, `tests/unit/game/replay_tests.cpp`
- Test: `tests/unit/core/logic_tests.cpp`, `tests/unit/core/replay_tests.cpp`, `tests/unit/app/hud_tests.cpp:764`

**Interfaces:**
- Produces:
  - `ActionKind::TogglePause`, in `ToggleWorldPause`'s place, documented "Pause the game, or resume it, in any scene: taken by the logic, never by the simulation". `ActionKind::Resume` is gone, and `Pause` is documented "Pause the game (the window lost the focus or was minimised); nothing if paused already".
  - `bool Snapshot::paused`, documented "Whether the game is paused: set by the logic on every publish; never saved, recorded or hashed".
  - `virtual bool Simulation::Decide(const TickCounters& counters, std::span<const Action> actions) { return false; }`, documented "Applies, on a paused tick, the presses a pause still takes (`Select`, `WalkTo`) and moves nothing; returns whether it changed the state".
  - `REPLAY_FORMAT = 7`.

- [ ] **Step 1: Write the failing tests** in `logic_tests.cpp` with the `Rig`/`Recorder` helpers. `Recorder` gains a `Decide` override recording `Call::Decide` and the actions' kinds, and returning a settable `bool decideChanges`.
  - `"TogglePause pauses and a second resumes, in any scene"`: a burst with `TogglePause` gives `snapshot.paused`, and the simulation counter and `RenderTick` held over 20 ticks; a second `TogglePause` resumes.
  - `"focus regain doesn't resume: only the toggle does"`: `Pause` then 20 ticks with no input stay paused; `Pause` twice stays paused; `TogglePause` resumes.
  - `"a paused tick decides Select and WalkTo and drops the rest"`: `Select`, `WalkTo`, `Cast`, `DebugBurst`, `CycleScene` and `AdvanceCalendar` in one paused tick. `Decide` sees exactly `{Select, WalkTo}`, `Tick` isn't called, and no month is requested (`snapshot.transition` false on the next bursts).
  - `"the state counter moves on a paused tick only for a decision that changed something"`: `decideChanges` false holds `Counters().state` and true raises it by 1; the simulation counter holds either way.
  - `"a toggle sent during a scene change is taken"`: the case at `:725`, rewritten with `TogglePause`, and two toggles in one `Wait()` leave the pause as it was.
  - `"a live toggle during playback changes nothing, and a focus loss is handed back when playback stops"`: during playback a live `TogglePause` leaves `snapshot.paused` as recorded; a live `Pause` during playback, then playback stopping by itself, leaves the game paused.
  - `"the simulation never sees a pause"`: `Recorder`'s recorded actions hold no `Pause` or `TogglePause` after a resume.
  - Rewrite every `Resume` use (`:287`, `:309`, `:320`, `:1095`, `:1282`) as `TogglePause`, and keep each case's intent.
- [ ] **Step 2: Run** `pixi run project_n test --suite core_tests --test "*pause*"`. Expected: FAIL to compile (`TogglePause`, `Snapshot::paused` and `Decide` are unknown).
- [ ] **Step 3: Implement.**
  - `TakeInput`: live `Pause` sets `m_windowPaused = true`, and live `TogglePause` flips it, both before the replay's override. The input that rules (live or played) sets `m_paused` the same way, the last action in tick order winning. `AdvanceCalendar` requests a month only when `!m_paused`.
  - `Wait()`: handles `TogglePause` beside `Pause`, the same way (`m_heldPausing` holds the resulting kind).
  - `RunTick` at `:130-131`: while `m_paused`, call `m_simulation->Decide(m_counters, decided)` with the tick's `Select` and `WalkTo` actions, then `m_counters.Count(true, changed)`. Log each dropped gameplay kind once at debug ("dropped while paused: {kind}").
  - `RunBurst`: sets `snapshot.paused = m_paused`.
  - Rewrite the docs of `RunBurst`, `m_windowPaused` ("the live pause: what live input last made it") and `m_heldPausing`.
  - `StopPlaying` keeps `m_paused = m_windowPaused`.
- [ ] **Step 4: Callers.**
  - The logic never passes `Pause` or `TogglePause` to `Simulation::Tick`: it strips them from the tick's actions.
  - `host.cpp:1160`: `TakeActions`' `ToggleWorldPause` case becomes `TogglePause`, still calling `Host::ToggleWorldPause`. It stays until Task 3, so the host tests that tick `Host` directly (`TickWith`) still pause the world. Through the logic it is never reached.
  - `app.cpp:56`: `Control::PauseWorld` maps to `TogglePause`, `.asked = "the pause asked for by a key or button"`.
  - `app.cpp:637-644`: send `Pause` when `PausesGame` turns true and nothing when it turns false. The exception is an unattended run (`m_options.cameraPath` or `quitAfterNs`): there, on the regain, send `TogglePause` if `m_display.Drawn()` was not paused at the loss (keep a `bool m_pausedByFocus`).
  - `hud.cpp:97`: `DateLineClick` returns `TogglePause`. Update `hud_tests.cpp:764`'s kind.
  - `replay_tests.cpp` (core): replace `Resume` with `TogglePause`; the byte checks at `:180`/`:246` keep `Pause` (still 0).
  - `tests/unit/game/replay_tests.cpp` `:172`, `:332`, `:574`: pause through the logic, and assert `snapshot.paused` where they asserted `WorldPaused()`.
- [ ] **Step 5: Run** `pixi run project_n test`. Expected: PASS.
- [ ] **Step 6: Commit** `fix(core): pause the whole game from the logic, in every scene`.

### Task 2: a paused tick decides the map's presses

implementer: opus · review: full

**Files:**
- Modify: `src/game/host.hpp`, `src/game/host.cpp` (`Decide`)
- Create: `tests/unit/game/pause_tests.cpp` (Logic + Host, built as `tests/unit/game/replay_tests.cpp` builds its rig; register it where the game suite lists its files)
- Test: `tests/unit/game/pause_tests.cpp`

**Interfaces:**
- Consumes: Task 1's `Simulation::Decide`, `ActionKind::TogglePause` and `Snapshot::paused`.
- Produces: `bool Host::Decide(const core::TickCounters& counters, std::span<const core::Action> actions) override`. It applies `Select` through `Host::Select` and `WalkTo` through `Host::WalkTo(point, counters.simulation)`, and returns true when the selection or the route changed.

- [ ] **Step 1: Write the failing tests** (each pauses by `TogglePause` through the logic):
  - `"a paused world map holds its orbits, spins, seals and clocks"`: the world scene with an orbiter, a spinner and a seal, stepped 20 ticks paused. Bodies, spin angles, the seals' render tick, the world clock and the simulation counter are unchanged (GAP1-CLOCK-DISCIPLINE-PAUSE-01).
  - `"a paused fight holds strikes, respawns, cooldowns and dying, and goes on where it stood"`: the arena after a cast, with an NPC dying and a respawn due, paused 20 ticks. No `Strike` event, health, cooldowns and dying progress unchanged; resumed, the next 5 ticks match an unpaused run's ticks 1-5 from the same point (X-ACCESSIBILITY-04).
  - `"a walk-to while paused plans a route and walks it on resume"`: `WalkTo` while paused sets `snapshot.route` and the cultivator's position holds for 20 ticks. A second `WalkTo` replaces the route. On resume the cultivator moves along the second route.
  - `"held movement and casts while paused change nothing"`: the state hash before equals the hash after 20 ticks of held movement plus a `Cast`.
  - `"a replay across a pause, a paused walk-to and a resume plays back to the same hashes"`.
- [ ] **Step 2: Run** `pixi run project_n test --suite game_tests --test "*paus*"`. Expected: the walk-to and replay cases FAIL (no `Decide`). The hold cases may pass already through Task 1; state that in the report.
- [ ] **Step 3: Implement `Host::Decide`.** It ignores every other kind, which the logic never sends.
- [ ] **Step 4: Run** `pixi run project_n test`. Expected: PASS.
- [ ] **Step 5: Commit** `fix(game): plan walks and select while the game is paused`.

### Task 3: the world's own pause goes

implementer: opus · review: full

**Files:**
- Modify: `src/game/world_state.hpp:58-59`, `src/game/host.hpp` (`WORLD_VERSION` 10 with its changelog line, `ToggleWorldPause`, `WorldPaused`, the Tick docs), `src/game/host.cpp` (`WriteClock`, `Clock`, `ReadClock`, `SetClock`, `CopyOf`, `WorldFits`, `Tick`'s `clockRuns` and portal gate, `Move`'s pause branch, `Publish`'s calendar)
- Modify: `src/core/frame.hpp` (`CalendarView::paused` goes), `src/app/hud.hpp`/`hud.cpp` (`BuildDate` takes `bool paused`), `src/app/app.cpp` (passes `drawn.paused`)
- Modify: `tests/support/saves.hpp` (`SavedClock` without `paused`), `tests/unit/game/host_tests.cpp`, `tests/unit/game/save_tests.cpp`, `tests/unit/game/replay_tests.cpp`, `tests/unit/app/hud_tests.cpp`, `tests/reference/reference_tests.cpp:1347`

**Interfaces:**
- Consumes: Task 2's `Host::Decide`.
- Produces: `void Hud::BuildDate(const std::optional<core::CalendarView>& calendar, bool paused, u32 width, const TextWidth& textWidth, std::vector<gfx::HudLine>& lines)`.

- [ ] **Step 1: Write the failing test** in `save_tests.cpp`: `"a save holds no pause, and a load keeps the game's"`. Pause the game through the logic, save, resume, load: the game is running. Pause, load a save written while running: the game stays paused. It fails because the clock still writes `paused`, which the replaced `"the clock and the pause are saved and loaded"` (`:1141`) asserted.
- [ ] **Step 2: Run** `pixi run project_n test --suite game_tests --test "*pause*"`. Expected: FAIL.
- [ ] **Step 3: Remove the world's pause** from the state, the clock layout, the hash, `WorldFits` (a save can no longer be paused off the map: drop `Refused::OffMap`'s pause clause, keep the place clause), `Tick` (`clockRuns` loses `!world.paused`; the portal gate is `(dashing || held) && OnPortal()`) and `Move` (no pause branch). `WORLD_VERSION` becomes 10, with "10: the clock holds no pause".
- [ ] **Step 4: Rewrite the tests that paused the world.**
  - Rewrite them through the logic, with Task 2's rig or `Host::Decide` in place of a tick: `host_tests.cpp` `:1441`, `:1469`, `:1550`, `:1574`, `:1911`, `:2198`, `:3187`, `:3223`, `:3241`, `:3306`, `:3334`, `:3367`, `:3405`, `:4043`; `replay_tests.cpp` `:332`, `:574`; `save_tests.cpp` `:1204`, `:1243`. Each keeps its intent.
  - `:3334` "held movement cancels a route while the world is paused too" inverts by the spec's call: held movement while paused ends no route. Rename it to say so.
  - `:1469` keeps "the pause holds through other scenes" through the logic.
- [ ] **Step 5: Run** `pixi run project_n test`, then `pixi run project_n reference`. Expected: PASS, and the pictures unchanged (the HUD picture's date line still reads "Paused": `PAUSED_MARCH_TWELFTH` passes `paused` to `BuildDate`).
- [ ] **Step 6: Commit** `fix(game): drop the world's own pause; the game's pause holds it`.

### Task 4: the logic publishes a paused burst only on change

implementer: sonnet · review: full

**Files:**
- Modify: `src/core/frame.hpp` (`ViewReport`: `friend bool operator==(const ViewReport&, const ViewReport&) = default;`, comparing `animations` by pointer), `src/core/logic.hpp`, `src/core/logic.cpp` (`RunBurst`)
- Test: `tests/unit/core/logic_tests.cpp`

**Interfaces:**
- Consumes: Task 1's pause and `Decide`.
- Produces: `RunBurst`'s doc says a burst whose ticks were all paused publishes only when a tick's `Decide` changed the state, the view report differs from the last one published with (area, change, debug sight, animations), the notice changed, the scene change moved on, the data reloaded, or the pause itself changed. Otherwise the handover keeps its last snapshot and `RunBurst` still returns as today.

- [ ] **Step 1: Write the failing tests:**
  - `"an idle paused burst doesn't publish"`: paused, then 3 bursts with no input and the same view. `Snapshot::sequence` and `Recorder`'s `Call::Publish` count stay.
  - `"a paused burst publishes after a decision, a new view, a notice or the pause changing"`: one sample each, and each raises `sequence` by 1.
  - `"a running burst publishes every time"`: unchanged behaviour, pinned.
- [ ] **Step 2: Run** `pixi run project_n test --suite core_tests --test "*publish*"`. Expected: FAIL.
- [ ] **Step 3: Implement.** Track the burst's `changed` from the `Decide` results, plus the reasons above, keeping `m_lastView` (`std::optional<ViewReport>`) and the last published notice, change and pause.
- [ ] **Step 4: Run** `pixi run project_n test`. Expected: PASS.
- [ ] **Step 5: Commit** `perf(core): publish a paused burst only when something changed`.

### Task 5: the world's clouds and fog read the render clock

implementer: sonnet · review: full

**Files:**
- Modify: `src/core/tick_clock.hpp` (new `RenderSeconds`), `src/gfx/cloud_draw.hpp:70-71`/`.cpp:395-408`, `src/gfx/internal/renderer_world_map.cpp:148`, `src/app/app.cpp:1036-1040` (the fog's delta), `src/app/fog_fade.hpp:25` (doc), `src/gfx/camera.hpp:53-57` (`View::frameClock`'s doc: what reads it)
- Test: `tests/unit/core/tick_clock_tests.cpp`, `tests/unit/gfx/cloud_draw_tests.cpp`, `tests/unit/app/fog_fade_tests.cpp`

**Interfaces:**
- Produces:
  - `[[nodiscard]] constexpr f64 core::RenderSeconds(u64 simulationTick, f64 alpha)`, which is `RenderTick(simulationTick, alpha) / TICKS_PER_SECOND`. Its doc and `RenderTick`'s carry the rule: "The world's animations read it; the UI reads the frame clock".
  - `DrawClouds`' `seconds` is the render clock's seconds.
  - App passes `FogFade::Update` the render seconds passed since the last drawn frame (`m_renderSeconds`, kept like `m_frameSeconds`), which is 0 while frozen.

- [ ] **Step 1: Write the failing tests:**
  - `"render seconds hold while frozen and run a second per TICKS_PER_SECOND ticks"`: three samples.
  - `"clouds hold their bob while the render clock holds"`: the same render seconds drawn twice give identical instances.
  - `"a fog fade under way stops on a zero step and finishes after"`: `Update` with 0 changes no value; the remaining steps finish it.
  - The cloud test fails until `DrawClouds` is fed render seconds by the renderer; pin that in `renderer_world_map.cpp` and say in the report which test shows it.
- [ ] **Step 2: Run** the affected suites. Expected: `RenderSeconds` fails to compile.
- [ ] **Step 3: Implement.**
- [ ] **Step 4: Run** `pixi run project_n test` and `pixi run project_n reference`. Expected: PASS, the pictures unchanged (captures hold a fixed tick).
- [ ] **Step 5: Commit** `fix(gfx): move the clouds and the fog's fade to the render clock`.

### Task 6: the renderer uploads only what changed

implementer: opus · review: full

**Files:**
- Modify: `src/gfx/renderer.hpp` (test hook), `src/gfx/renderer.cpp:144-250` (`Upload`), `src/gfx/internal/renderer_impl.hpp`, `src/gfx/internal/renderer_world_map.cpp` (`UploadRoute`, `UploadClouds`)
- Test: `tests/reference/reference_tests.cpp`

**Interfaces:**
- Consumes: Task 5's `RenderSeconds`.
- Produces: `[[nodiscard]] u32 Renderer::LastUploads() const`, documented "How many buffers the last drawn frame copied to the GPU: for tests". Each upload gets a `HeldUpload<Key>`:
  - seals, overlay and ribbons (flashes, volleys, health and HUD bars): `{sequence, render tick}`;
  - route and target cursor: `{sequence, target tile}`;
  - clouds: `{render seconds, camera rect, zoom}`;
  - text meshes and HUD: `{sequence, camera, HUD lines' hash, frame clock while a label or caption fades}`.
  The exact key members are the builder's choice, within the spec's list.

- [ ] **Step 1: Write the failing tests** in `reference_tests.cpp`, Linux, software Vulkan:
  - `"a paused, unchanged frame uploads nothing"`: draw a world-map snapshot twice, then an arena snapshot with seals, volleys and texts twice; the second draw of each has `LastUploads() == 0`.
  - `"a new snapshot uploads again"`: the next `sequence` gives `LastUploads() > 0`.
- [ ] **Step 2: Run** `pixi run project_n reference`. Expected: FAIL (the hook doesn't exist, then the counts are non-zero).
- [ ] **Step 3: Implement** the keys and the counter.
- [ ] **Step 4: Run** `pixi run project_n reference` and `pixi run project_n test`. Expected: PASS, with every picture unchanged, the cancelled-capture case (`:1301`) included.
- [ ] **Step 5: Commit** `perf(gfx): upload only the parts of a frame that changed`.

### Task 7: the pause mark in every scene

implementer: sonnet · review: full

**Files:**
- Modify: `src/core/strings.hpp:87` (`DatePaused` → `Paused`, "The pause mark: after the date on the world map, alone in other scenes"), `assets/data/strings.yaml:186` (`date_paused` → `paused`), `src/app/hud.hpp`/`hud.cpp` (`BuildPauseMark`, `PauseMarkArea`), `src/app/bindings.hpp:34`/`bindings.cpp:106-107` (`Control::PauseWorld` → `Control::Pause`, "Pause or resume the game in every scene: P and the gamepad's Back"), `src/app/app.cpp` (build and hit-test the mark), `src/game/scenes/arena.hpp` (a bullet: "P, the gamepad's Back and a click on the pause mark pausing and resuming everything;")
- Modify: `tests/fuzz/corpus/yaml/strings` (refresh from the shipped file), `tests/unit/app/bindings_tests.cpp:320-328`, `tests/unit/app/control_names_tests.cpp:63`
- Test: `tests/unit/app/hud_tests.cpp`

**Interfaces:**
- Consumes: Task 3's `BuildDate(calendar, paused, ...)`.
- Produces: `void Hud::BuildPauseMark(bool paused, u32 width, const TextWidth& textWidth, std::vector<gfx::HudLine>& lines)` and `[[nodiscard]] std::optional<core::Rect> Hud::PauseMarkArea() const`. The mark is "Paused", right-aligned in the date line's place, laid out and inked as the date line. It is shown only while paused in a scene without a calendar, and its area is empty otherwise. `DateLineClick` is renamed `PauseClick` and takes the mark's area or the date line's.

- [ ] **Step 1: Write the failing tests:**
  - `"a scene without a date line shows Paused while paused, and nothing while running"`.
  - `"a click on the pause mark resumes and does nothing else"`, as the date line's case.
  - `"the pause mark sits where the date line does and never on the notice's row"`.
  - `"P and the gamepad's Back pause in every scene"`: the renamed bindings case.
- [ ] **Step 2: Run** `pixi run project_n test --suite app_tests --test "*pause*"`. Expected: FAIL.
- [ ] **Step 3: Implement.** App calls `BuildPauseMark(drawn.paused && !drawn.calendar, ...)` beside `BuildDate`, and hit-tests whichever area is shown.
- [ ] **Step 4: Run** `pixi run project_n test` and `pixi run project_n reference`. Expected: PASS, the pictures unchanged.
- [ ] **Step 5: Commit** `feat(app): show and click a pause mark in every scene`.

### Task 8: a paused or unfocused game draws only on change

implementer: opus · review: full

**Files:**
- Modify: `src/platform/window.hpp:48,250`/`window.cpp:327-340` (`Poll(u64 waitNs, ...)` waits up to `waitNs` when the caller asks, as well as while hidden; `WindowState::redraw`, true when this poll saw a resize, an expose, a show or a display change; `WindowState::events`, the number of events this poll took)
- Create: `src/app/frame_pacing.hpp`, `src/app/frame_pacing.cpp` (pure)
- Modify: `src/app/app.hpp`/`app.cpp` (`Loop`, `Present`, the measurement warning), `src/core/frame.hpp` (`PresentFrame` takes `bool draw`), `src/app/main.cpp` and `src/app/module.dox` (the three dev flags)
- Test: `tests/unit/app/frame_pacing_tests.cpp`, `tests/unit/platform/window_tests.cpp`

**Interfaces:**
- Consumes: Task 4's quiet paused bursts, Task 6's keyed uploads and Task 7's `app.cpp`.
- Produces:
  - `struct app::PacingInputs { bool paused; bool focused; bool visible; bool inputArrived; bool cameraMoving; bool newSnapshot; bool fading; bool redraw; bool loading; u64 nowNs; u64 lastDrawNs; }` and `[[nodiscard]] bool app::DrawDue(const PacingInputs& in, const Caps& caps)`, with `struct app::Caps { u64 pausedNs; u64 unfocusedNs; bool redrawHeld; }`.
  - `[[nodiscard]] u64 app::WaitFor(const PacingInputs& in, const Caps& caps)`: how long `Poll` may wait, 0 while running and focused.
  - The placeholder caps are a paused cap of 60 Hz, an unfocused cap of 10 Hz and `redrawHeld` false, until Task 9.

- [ ] **Step 1: Write the failing tests** in `frame_pacing_tests.cpp`. Paused and idle draws nothing. A draw is due for each of: an input event, a camera move, a new snapshot, a running fade, a resize or expose, a scene load. Draws come at most once per cap period. Running and focused always draw. Unfocused uses the unfocused cap. With `redrawHeld`, the held snapshot is redrawn once per cap period. `WaitFor` is never longer than the cap.
  - `window_tests.cpp`: `"a resize or expose asks for a redraw"`, with pushed SDL events (as the file's minimise case does).
- [ ] **Step 2: Run** `pixi run project_n test --suite app_tests --test "*draw*"`. Expected: FAIL to compile.
- [ ] **Step 3: Implement.**
  - `Loop` polls with `WaitFor`'s timeout and calls `Present` with `DrawDue`.
  - `PresentFrame` always adopts snapshots and plays due events, and acquires and draws only when `draw`.
  - The flags `--paused-cap-hz N`, `--unfocused-cap-hz N` and `--paused-redraw` set `Caps`.
  - The camera-path warning also fires when the drawn snapshot turns paused.
- [ ] **Step 4: Run** `pixi run project_n test`, then `./dev run -- --world`: pause and check by eye that a drag and a hover redraw and an idle pause draws nothing (the app's debug log counts drawn frames per second while paused). Expected: PASS.
- [ ] **Step 5: Commit** `fix(app): draw a paused or unfocused game only when something changed`.

### Task 9: spikes S1 and S2, the caps (controller, with the user)

implementer: none (the controller runs it with the user) · review: light

**Files:**
- Modify: `src/app/frame_pacing.hpp` (the measured caps), the spec's Outcome (Task 10 records the numbers)

- [ ] **Step 1: S1.** On the dev PC, run releasedbg (`pixi run project_n profile --seconds 40 -- --world --paused-cap-hz <cap>`, then the arena) at caps of the display rate, 60, 30 and 10 Hz. For each cap: 30 s paused and idle, then 10 s dragging the camera. Record the process's CPU (`pidstat -p <pid> 1`) and Tracy's frame and GPU zones. Rule: the paused cap is the lowest cap at which the user sees no judder in a drag beside the running game's drag. The unfocused cap is 10 Hz unless something drawn while unfocused visibly stutters. Idle paused must draw no frames and use under 2% of one core either way.
- [ ] **Step 2: S2.** Paused and idle, cover the window, alt-tab, resize it and move it across monitors, on Linux (Wayland, then X11 via `SDL_VIDEO_DRIVER=x11`) and Windows. Take screenshots with look-at-the-game. Rule: on any platform where the picture is lost, `redrawHeld` is true there (a compile-time per-platform default); macOS, which the dev PC can't test, is true.
- [ ] **Step 3: Show the user the numbers**, then commit the caps: `perf(app): set the paused and unfocused frame caps from measurement`.

### Task 10: docs

implementer: sonnet · review: light

**Files:**
- Modify: `docs/superpowers/specs/2026-12-01-pause-design.md` (Status: implemented; an Outcome section: what was built, S1/S2's numbers and decisions, this plan's calls), `docs/superpowers/specs/2026-11-25-review-mediums-design.md` (Order step 6 done; the findings' rows R7 → fixed; audit 12's row), `src/app/module.dox` (P pauses everywhere; the flags), `src/core/module.dox` if it describes the pause

- [ ] **Step 1: Write them** from the ledger and the commits. Cite commits by subject.
- [ ] **Step 2: Run** `pixi run project_n doctor --docs` and `pixi run project_n lint --range <task base>..HEAD`. Expected: PASS.
- [ ] **Step 3: Commit** `docs(design): record R7's outcome`.
