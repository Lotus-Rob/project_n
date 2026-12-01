# R7: one pause that stops the whole game

Date: 2026-12-01 · Status: **approved by the user 2026-12-01** · Parent: `2026-11-25-review-mediums-design.md` (area R7,
Order step 6) · Needs R6 merged (`core/logic.cpp`, the snapshot's `sequence`) and rebases on R5b (both touch the tick)

## In short

P, the gamepad's Back and the date line's click pause the game in every scene, combat included, and so does losing the
window's focus; only P, Back or the date line resume it. The pause is the logic's frozen tick, which already stops the
simulation tick and holds the render clock, so everything in the world stops at once, systems added later included.
While paused, gameplay presses are dropped; the camera, hover, selecting and the world map's walk-to still work. Every
world animation reads the render clock; only the HUD, menus, labels and notices read the frame clock. A paused game
publishes, uploads and draws only when something it shows changed.

## Intent

The user wants every medium finding of the 2026-11-25 review acted on; R7 closes three of them and backlog audit item 12:

- GAP1-CLOCK-DISCIPLINE-PAUSE-01: the world's P pause flips `WorldState::paused`, which only the world clock and the
  player's walk check (`Host::Tick`, `Host::Move`); orbits, spins, combat, respawns, cooldowns, `DecideActive`,
  `Running().Tick` and every render-clock animation run on. The 5b2 spec already said the pause stops the whole world; R4a
  recorded "walkers orbit while paused" as an interim exception, so the per-system check has failed once already.
- GAP1-CLOCK-DISCIPLINE-PAUSE-02: a visible, unfocused window (which pauses the game) loops unthrottled on mailbox,
  redrawing and re-uploading a picture that doesn't change.
- X-ACCESSIBILITY-04: P is ignored outside world-map scenes, so combat can't be paused. Settings never change difficulty
  (the user's rule), which makes the pause the player's main fairness tool: fatigue, pain, interruptions, caregivers,
  time to read.
- Backlog audit 12 (as corrected by GAP1-CLOCK-DISCIPLINE-PAUSE-03): paused frames still animate and re-upload.

Binding: nothing in the game world animates while paused, only UI (the user, 2026-11-22). Accessibility first: every
option by mouse, keyboard and gamepad.

## History

- Two pauses today. The window's: `App::HandleInput` sends `Pause`/`Resume` on `platform::PausesGame` changes; the logic
  sets `m_paused`, so `RunTick` runs frozen ticks (`m_advanced` false: no `Simulation::Tick`, the simulation counter
  holds, alpha 1, the render clock holds; 0002 §7.4). The world's: `ToggleWorldPause` (P, Back, the date line) flips the
  saved, hashed `WorldState::paused` in world-map scenes only.
- Frozen ticks call nothing in the simulation, so their presses do nothing today (`Simulation::Tick`'s contract). The
  tick counters already allow a frozen tick that changes the state (`TickCounters::Count(frozen, changesState)`: "a UI
  decision"), but only the calendar step uses it.
- Labels and the fog's fade read the frame clock (`App::m_frameClock`), which runs while paused; the clouds' bob reads
  `View::frameClock`; seals, flashes, volleys, numbers and HUD cooldowns read the render clock. Notices read wall time.
- `Window::Poll` waits only while hidden. Uploads that run every frame regardless (`Renderer::Impl::Upload`): text
  meshes, route (target cursor included), clouds, overlay, ribbons, seals; instances re-upload whenever `wallTick`
  changes, which it does every frozen tick.
- R6 (PR #66) adds `Snapshot::sequence`, counting publishes, and keys uploads on it.
- Decided (the user, 2026-12-01): a paused fight is a full stop; focus loss stays paused until the player resumes; the
  pause is the logic's frozen tick; a middle-mouse radial wheel (later) is the mouse-only way to pause.
- Rejected here (the user, 2026-12-01): a presentation clock held under P beside a running simulation (two pauses again;
  every new system must remember the check); a tactical pause (queued casts), "look and aim" while paused, and resuming on
  focus regain.
- No library does this: the pause is the logic's own frozen tick and SDL's event wait (`SDL_WaitEventTimeout`), both
  already used.

## Goals

1. One pause, owned by `core::Logic`: P, Back and the date line toggle it; focus loss and minimising set it; nothing
   resumes it but the toggle. It works in every scene.
2. While paused the simulation counter, the world clock and the render clock all hold: nothing in the world moves, in
   state or on screen.
3. While paused, selecting, the world map's walk-to and every camera control still work; gameplay presses are dropped.
4. A paused game that nothing changes costs nearly nothing: no publish, no upload, no draw.
5. Combat shows that it is paused; keyboard and gamepad pause it, and a click resumes it (pausing by mouse alone waits
   for the middle-mouse radial wheel, below).

## Non-goals

- The pause menu and Escape/Start: chunk 10. This pause is what that menu will use.
- A resume countdown, a tactical pause, aiming while paused.
- Throttling a running (unpaused) game: frame pacing stays as it is.

## Anti-goals (a failure even if it works)

- Any world system that has to check a pause flag itself.
- A paused frame that changes GPU data nothing visible asked for.
- Stand-in UI that chunk 10 throws away: the pause mark is one HUD line, like the date line.

## Approaches

1. **The pause is the logic's frozen tick (picked by the user, 2026-12-01).** One flag in `core::Logic`; frozen ticks
   gain a narrow "decide" step for the presses a pause still takes. Everything keyed on the simulation tick stops for
   free, now and later. Cost: the world pause leaves the save; the toggle becomes logic input.
2. A presentation clock that holds under P, with the simulation running and each world-map system checking the pause.
   Smaller change to the logic, but two pauses remain and each new system must remember the check: today's bug.
3. Skip the host's tick while the counters run: the render clock would still move, so it needs approach 2's clock too.

## Design

### The pause in the logic

- `ActionKind::ToggleWorldPause` becomes `TogglePause`, handled by `Logic`, never by the simulation. `Pause` stays (focus
  loss, minimising: sets the pause, idempotent). `Resume` goes: nothing but the toggle resumes.
- `Logic::m_paused` stays the one flag (hashed, recorded as input like today's `Pause`). `m_windowPaused` becomes the
  live pause: what live input last made it, so a replay that stops hands back the pause the player set. The toggle is
  taken in `Wait()` too, like `Pause` today, so a press during a scene change isn't lost.
- `App::HandleInput` sends `Pause` when `PausesGame` turns true and nothing when it turns false; the app keeps its own
  focus flag for the camera's `LoseFocus`, the drag's end and the latency probe, as today.
- Frozen ticks while paused run `Simulation::Decide(counters, actions)` (new; a no-op by default) with the tick's
  actions, before counting the tick: it returns whether it changed the state, and the tick counts as
  `Count(true, changed)`, so the state counter (random numbers) moves only for a decision that changed something.
  `Decide` takes only the paused presses below; it never moves anything.
- While paused: `AdvanceCalendar` (a debug key) is dropped, so no month passes; `MonthDue()` can't turn true, as the
  world clock holds. The calendar step's own frozen ticks are unchanged.
- While a replay plays, its recorded pauses rule, as today: live presses, the toggle included, are dropped like other
  live input, and a focus loss only sets the live pause handed back when playback stops (my call: replays are a debug
  tool; holding playback would be a second, unhashed pause).
- Runs no player watches (`--camera-path`, `--quit-after`, which `measure`, `profile` and look-at-the-game's captures
  use) keep today's focus behaviour: focus regain resumes, sending the toggle back only for a pause focus loss made (my
  call: nobody is there to press P; `measure` still rejects a run that paused).
- The pause survives a scene change (a dev scene's portal can't be reached while paused; `CycleScene` is a dropped
  press) and a load (as today, a load keeps the game's pause).

### What a paused tick takes

| Press | Paused | Why |
|---|---|---|
| `TogglePause`, `Pause` | taken by the logic | the pause itself |
| `Select` | `Decide` | reading the screen and the selection are UI |
| `WalkTo` | `Decide`: the route is planned from the held world clock; the walk starts on resume; it lets go of the selection as today | the spec's "map actions go through"; planning isn't playing |
| held movement | ignored: no route is ended, nothing walks | full stop (the user); a route is ended by walking to the tile the cultivator stands on, as today |
| `Cast`, `DebugBurst`, `CycleScene`, `AdvanceCalendar` | dropped, one debug log line per dropped kind and tick | gameplay and debug presses: full stop |
| `Save`, `Load`, `ToggleRecording`, `PlayReplay`, `ReloadData` | as today (they run before the tick) | not the world's |
| camera (pan, drag, zoom, snap back, edge pan) | main thread, unchanged | never reached the logic |

### The game's side

- `WorldState::paused` goes: out of the save, the hash and `Host`. `Host::ToggleWorldPause` goes; `Host::Tick`'s
  `clockRuns` and `Host::Move` lose their pause checks (a paused tick never calls them). The save's layout version rises
  (saves may break before 1.0).
- `Host::Decide` applies `Select` and `WalkTo` through the existing `Select` and `WalkTo`, which already work from a held
  world clock.
- `core::CalendarView::paused` goes; `Snapshot` gains `paused` (set by `Logic` each publish), which the HUD and the app's
  pacing read.

### Clocks: which animation reads which

One rule: **the world reads the render clock; UI reads the frame clock.** The render clock holds whenever the simulation
is frozen (paused, a calendar step's transition, loading).

| Clock | Holds while paused | Read by |
|---|---|---|
| Render clock (`core::RenderTick`; seconds = render tick / `TICKS_PER_SECOND`) | yes | seals, flashes, glows, volleys, swords, damage numbers, HUD cooldown bars, walk frames, **clouds' bob and drift, the fog's fade** (moved here) |
| Frame clock (`View::frameClock`) | no | labels' and captions' fades, the glyph cache's ageing, the pause mark |
| Wall time | no | notices |

- `DrawClouds` takes render-clock seconds instead of `View::frameClock`. `FogFade::Update` takes the render-clock
  seconds that passed since the last frame (zero while frozen), so a fade under way stops with the world and finishes on
  resume. The fog's explored state can't change while paused anyway.
- A new animation picks its clock by this table; `View::frameClock`'s and `RenderTick`'s docs say so.

### Paused frames cost nearly nothing

- **The logic publishes only on change.** A burst whose ticks were all paused publishes only when: a tick's `Decide`
  changed the state, a new `ViewReport` arrived (the camera moved: culling changes), the debug sight or animations
  changed, the notice changed, the scene change moved on, the data reloaded, or the pause itself changed. Otherwise the
  handover's last snapshot stays; `Display` keeps drawing the snapshot it holds, so nothing else changes. The host's
  `Publish` (culling, journeys, fog) is the cost saved.
- **The renderer uploads only what changed.** Each per-frame upload is keyed on what it is built from: instances on
  `Snapshot::sequence` (R6); seals, flashes, overlay, ribbons and volleys on the sequence plus the render clock's value;
  route and target cursor on the sequence plus the cursor's tile; clouds on the render clock plus the camera; text meshes
  and the HUD on their own lines plus the camera and the frame clock while a fade runs. A frame whose keys all match
  copies nothing.
- **The app draws only on change.** While `Snapshot::paused` is true or the window is unfocused, the frame loop waits
  for events (`Window::Poll` gains a timeout, `SDL_WaitEventTimeout`) instead of polling, and draws a frame only when an
  input event arrived, the camera is moving, a new snapshot was adopted, a UI fade or notice is under way, or the window
  was resized or exposed, or a scene load is under way (scenes load inside drawn frames). It waits at most one paused
  cap period, so it notices a new snapshot. View reports compare their contents, so a redraw sends no new publish. While something changes it draws at most at the paused cap (spike S1), and unfocused at the
  unfocused cap. Hidden windows keep today's wait.
- Running (not paused, focused) frames are unchanged.

### The pause mark (accessibility)

- On the world map the date line keeps its paused mark and its click.
- In scenes without a date line, the HUD shows one line in the date line's place: "Paused" while paused. It is
  clickable like the date line, so a click resumes. While running it shows nothing.
- Pausing a running fight by mouse alone comes later, with a radial wheel held on the middle mouse button that opens
  the UIs and settings and pauses (the user, 2026-12-01; in the project's backlog). Until then the mouse resumes a paused
  fight but can't pause one; keyboard and gamepad pause everywhere.
- Strings: `Paused` joins `core/strings.hpp` and the string table, beside `DatePaused`.
- `Bindings`' `Control::PauseWorld` becomes `Control::Pause`; its doc says it pauses the game in every scene.

### Measurement runs

`measure` and `profile` treat a pause as an invalid run today (the app warns when the window pauses during the camera
path). The warning also fires when the drawn snapshot turns paused.

## Spikes

- **S1: paused and unfocused frame caps.** Question: the caps for redraws while paused (focused) and unfocused. Measured:
  on the dev PC (165 Hz and 60 Hz monitors), a releasedbg run paused on the world map and in the arena, idle for 30 s,
  then dragging the camera for 10 s, at caps of the display rate, 60, 30 and 10 Hz; the process's CPU (`pidstat -p <pid>
  1`) and Tracy's frame and GPU zones (`pixi run project_n profile --seconds 40`). Rule: the paused cap is the lowest of
  those at which a camera drag shows no judder by eye next to the running game's drag; the unfocused cap is 10 Hz unless
  something drawn while unfocused then visibly stutters. Idle paused must draw no frames and use under 2% of one core
  either way. When: the plan's first task, before the pacing code.
- **S2: skipping draws keeps the picture.** Question: does a window that presents nothing for seconds keep its picture
  through covering, alt-tab, a resize and a monitor move, on Linux (Wayland and X11) and Windows? Measured: the same run,
  paused and idle, with those actions done by hand; screenshots (look-at-the-game). Rule: where the picture is lost, that
  platform redraws at the cap instead of skipping (drawing the held snapshot again); expose and resize events always
  draw. macOS, which the dev PC can't test, redraws at the cap. When: with S1.

## Ownership, files and lifetimes

- `core/frame.hpp`: `ActionKind` (`TogglePause` replaces `ToggleWorldPause`, `Resume` goes), `Snapshot::paused`,
  `CalendarView` without `paused`.
- `core/logic.{hpp,cpp}`: the pause, `Decide` on paused ticks, publish-on-change. `Simulation::Decide` declared in
  `logic.hpp`.
- `game/host.{hpp,cpp}`, `game/world_state.hpp`: `Decide`; the world pause, its save field and its checks removed.
- `app/app.{hpp,cpp}`, `app/hud.{hpp,cpp}`, `app/bindings.{hpp,cpp}`, `app/fog_fade.{hpp,cpp}`, `app/view.{hpp,cpp}`:
  focus sends only `Pause`; draw-on-change pacing; the pause mark; the render-clock seconds for clouds and fog.
- `platform/window.{hpp,cpp}`: `Poll` with a timeout.
- `gfx/renderer.cpp`, `gfx/cloud_draw.{hpp,cpp}`, `gfx/internal/...` uploads: keyed uploads; clouds on render seconds.
- `core/strings.hpp` and the string table: `Paused`.
- The arena (the demo scene) shows the pause; its header's list says so.

## Accessibility

Pausing works in every scene by P and the gamepad's Back, and by a click on the map's date line; a click on the pause
mark or date line resumes; pausing a fight by mouse alone waits for the radial wheel; focus loss never
resumes into a fight; the pause changes no difficulty; the pause mark is text, sized and outlined by the existing text
settings.

## Testing

Test-first for the bugs (each test fails today):

- A paused world map with an orbiter, a spinner and a seal, stepped 20 ticks: bodies, spins, seals' render tick, the
  world clock and the simulation counter all unchanged (GAP1-...-PAUSE-01).
- The arena paused by `TogglePause`: no strike, no respawn, no cooldown or dying progress over 20 ticks; resumed, it
  goes on from where it stood (X-ACCESSIBILITY-04).
- `Pause` then focus regain (no input): still paused; `TogglePause` resumes.
- Paused: `WalkTo` sets a route and the cultivator doesn't move until resume; `Select` selects; `Cast` and held movement
  change nothing; `AdvanceCalendar` passes no month; the state counter moves only for a changing decision.
- A replay recorded across a pause, a walk-to while paused and a resume plays back to the same hash.
- The save holds no pause; a load keeps the current one.
- The logic doesn't publish an idle paused burst, and does after a view report or a decision.
- A paused, unchanged frame uploads nothing (the renderer's upload counters); clouds and fog hold under the pause.
- The app's draw decision (a small pure function of the inputs above) draws on an event, a camera move, a new snapshot,
  a running fade, a resize; and not otherwise.
- The `reference` pictures stay as they are.

## Calls made here (not the user's; check them)

- `Resume` goes rather than staying for replays: saves and replays may break before 1.0.
- The pause leaves the save; a load keeps the current pause.
- Held movement doesn't end a route while paused (today it does under P): full stop means no gameplay input acts.
- `AdvanceCalendar` (debug) is dropped while paused.
- Clouds' bob and the fog's fade move to the render clock (they are world, not UI).
- Replay playback can't be paused by the viewer; the unfocused cap applies only while `Snapshot::paused`, never to a
  running replay.
- Unattended runs (`--camera-path`, `--quit-after`) resume on focus regain.
- The logic skips idle paused publishes rather than publishing a "same content" flag.

## Left to the builder

Test names and the task split; the exact keys of each upload; the pause mark's place and look within the HUD's existing
style; the caps' values from S1.
