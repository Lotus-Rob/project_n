# Acting on the full codebase review: every medium finding, area by area

Status: **approved by the user 2026-11-25** (approach 1, with shared-routes going on beside it; the calls below approved as written; this spec reaches main with R1's pull request). Each area below
gets its own plan (and, where marked, its own short spec) and its own pull request.

## Intent

The full codebase review of 2026-11-25 (`docs/reviews/2026-11-25-full-codebase-review/`) is finished: 1,157 standing
findings, none critical or high, 107 medium. The user wants every medium finding acted on, area by area (2026-11-25),
in the order the review recommends (its README §9: silent failure, Windows and concrete bugs before building more; then
the game-design brainstorm, the generator spec and the chunk 6-11 re-brainstorm). The shared-routes branch, stage 1
half built, carries on beside this work (the user, 2026-11-25: "1 and shared routes").

The 107 findings are about 45 distinct issues (README §4 merges the duplicates). About 60 are code, test or doc
defects with a known fix. The rest are design gaps: the review asks for a decision, a spec or a brainstorm, not a patch.
This spec sorts all 107 into areas, says for each area what "fixed" means, and sets the order.

## History

- The order recorded before the review (the user, 2026-11-13, restated 2026-11-21/22): phase 6, sweep-up, full project
  review, phase 7. The review ran early, before phase 6 finished; the user's words on 2026-11-21: "I want to ensure there
  is also a entire codebase review".
- The game-design brainstorm was placed after chunk 5 and before chunk 6 (the user, 2026-11-16; memory
  `game-design-gaps.md`). Chunk 5 kept growing (GD-ROADMAP-SCOPE-01).
- Already decided and binding here: pause freezes in-game animation (the user, 2026-11-22; memory
  `pause-freezes-game-animation.md`); gamepad gameplay bindings wait for their own piece of work, and casts aiming at
  the mouse need "a small design (followed creature, target, or aim stick)", not a one-line fallback (backlog audit
  item 4); 0002 §7.4 determinism within one binary; saves may break freely before 1.0; fix every finding, Minor
  included; accessibility first; settings never change difficulty.
- In the backlog already (`sweep-up-backlog.md`): audit item 1 (quad-index uploads, GFX-FEATURES-01), audit item 12
  (paused frames still animate), unlogged save refusals (GAP1-LOGGING-AND-COMMENT-RULE-CONFORMANCE-01), the data-driven
  sweep (GD-COMBAT-SYSTEMS-02, GD-TOI-COVERAGE-06, -08), localisation, the D3D12/Metal spikes (GD-ROADMAP-SCOPE-05).
  The backlog misses crash handling, save durability, Windows paths and procedural scaling (GAP1-SWEEP-UP-BACKLOG-VS-CODE-01, -02).
- shared-routes (spec `2026-11-24-shared-routes-design.md`, stage 1 plan `2026-11-25-shared-routes-stage1.md`): stage 1
  adds new `core` files (route graph, segments, route search, place table) and edits `core/paths.*`, `core/journey.*`,
  `src/AGENTS.md` and `tests/AGENTS.md`; stage 2 (journeys as plans, the month step, saves) touches `game/travel.*` and
  `game/host.*`. It replaces the whole-map distance maps (CORE-WORLD-01's cluster).
- Nothing in REFUTED-01.md touches a medium finding.

## Goals

1. Every one of the 107 medium findings, and the 15 low ones the review lists as "before building more" (README §9
   items 3-4; added by the user, 2026-11-25), ends in one of four closings, recorded against its ID in the table at the end:
   - **fixed**: code changed, with a test that fails without the change (bugs in `src/` test-first, the repo rule);
   - **amended**: the doc or spec corrected;
   - **decided**: a spec or brainstorm records a decision on it, naming the ID;
   - **ruled**: the user's written ruling with its reason.
2. A branch that fixes a canonical medium also fixes the low and info findings the README §4 cluster merges into it
   (they are the same issue in the same code).
3. Small areas share this spec as their design and go straight to a plan; areas marked **own spec** get a short
   brainstorm and spec first. That keeps the ceremony in proportion (GD-ROADMAP-SCOPE-15).
4. Areas that share no files run in parallel with each other and with shared-routes (separate worktrees and sessions).

## Non-goals

- The other low and info findings outside a medium's cluster: no area closes them; the low and info pass (step 10 of
  the Order, added by the user 2026-11-26) rules or fixes each.
- The README §7a rulings that touch no medium finding (affliction refresh, speed as difficulty, `-Wpadded` report, …):
  they stand as recorded; a low or info finding one of them answers closes in step 10 as "ruled", citing it.
- Crash dumps (minidumps, crashpad, sentry-native): before external playtests, not now (GD-ROADMAP-SCOPE-08 says the same).
- Autosave: it is a game-design question; the game-design brainstorm (D1) decides it.

## Anti-goals

- A fix branch that redesigns: when a fix turns out to need a design decision, it stops and that decision comes to the user.
- Stand-in UI built only to close a finding and thrown away by chunk 8 or 10 (SPECS-ROADMAP-11).
- Breaking shared-routes' plan: its files are listed above; areas touching them wait for the stage that does.

## Approaches

1. **One roadmap spec, one branch per area (picked by the user).** Small pull requests that fit the gates, parallel where
   files don't overlap, each area's findings closed as it merges.
2. One plan with every code fix as a task on one branch: one enormous final review and `check`, nothing on main until
   all of it is done.
3. Leave the findings in the backlog and fix each when a chunk touches its code: cheapest now, but against the review's
   "fix silent failures and Windows before building more", and the backlog is where these classes were already lost.

## The areas

Each area names its findings (canonical ID first, then the duplicates it closes), the fix, the files, the review level
for its plan's tasks, and whether it needs its own spec. "Test" means a test that fails before the fix.

### Fix areas

**R1. Agent docs to one line per rule** (light review; plan only). X-ARCHITECTURE-08, DESIGN-DOCS-02, GD-ROADMAP-SCOPE-07.
`src/AGENTS.md` is 45 KB in 49 lines, `tools/` 21 KB, `tests/` 19 KB, and every task under `src/` loads the first. Cut each
to one short line per rule with pointers; move the narrative into Doxygen on the classes it describes or into the specs'
Outcomes (nothing is deleted without a home). Make the size rule checkable: `doctor --docs` fails an AGENTS.md over a byte
budget or with a line over a length budget (budgets set by the plan from what the cut files need; the root rule "about 100
lines" becomes a byte budget in 0001 §10.1). First, because every later session pays for the current size.
**Implemented** (Outcome: R1, below).

**R2. Windows paths** (full; plan only). X-UNTRUSTED-INPUT-01, X-CPP-SAFETY-02, X-TEXT-L10N-02, X-UNTRUSTED-INPUT-02,
X-CPP-SAFETY-01. One helper returning a path's UTF-8 bytes (from `u8string()`), used for every log or error argument and
every path handed to SDL or SDL_ttf (`gfx/image.cpp` already converts; share one helper). `lint` rejects `.string()` on a
path in `src/`. A UTF-8 `activeCodePage` manifest for windows-msvc builds (a build change: `check --container`). Test: save,
settings and font loading under a folder named with non-ASCII characters (runs under Wine for windows-msvc).
**Implemented** (Outcome: R2, below).

**R3. Fail loudly** (full; plan only). X-RESILIENCE-02 (+ DESIGN-DOCS-06), X-RESILIENCE-01 (+ CORE-INFRA-01),
X-RESILIENCE-04 (+ APP-MAIN-01, GD-ROADMAP-SCOPE-08's silent exit), X-RESILIENCE-03, GAP1-LOGGING-AND-COMMENT-RULE-CONFORMANCE-02.
- Job chunks and background jobs catch every exception; a chunk's is rethrown on the joining thread (so the logic thread's
  handler sees it), a background job's is logged CRITICAL and reported to its caller. Removes the use-after-free on the
  forking thread.
- The log backend starts with Quill's signal handler; `std::set_terminate` logs the active exception and flushes.
- Runtime fatal paths (logic-thread failure, scene load failure) show the start-up error dialog naming the log folder; the
  logic failure is checked before a simultaneous quit, so its exit status is never masked.
- Device loss: after a run of consecutive failed frames, the same dialog and a clean exit.
- APP-MAIN-02 (low): the debug-build data race on `m_options` at logic start.
- A start-up banner: version and commit, preset and mode, OS, CPU count, GPU name.
- 0002 §12 then says what is true.
**Implemented** (Outcome: R3, below).

**R4. Saves you can trust** (full; plan only). X-DETERMINISM-01 (+ DESIGN-DOCS-04, GD-WORLD-SIM-02), X-RESILIENCE-05
(+ DESIGN-DOCS-05), X-RESILIENCE-06, GAP1-LOGGING-AND-COMMENT-RULE-CONFORMANCE-01, CORE-PERSIST-01, TESTS-GAME-03, TESTS-GAME-04.
- Base identity (decision 1): the save stores the hash of the base world as generated (`WorldHash` of the base, and
  of the scratch base), the load compares it after regenerating and refuses a mismatch naming both values.
  `GENERATOR_VERSION` stays as a fast pre-check.
- Durability: write, flush, sync the file, close and check, rename, sync the folder (POSIX); keep the previous save as a
  backup the load falls back to when the main one is refused as damaged.
- Refusal reasons: `Host::Load` returns why it refused (one reason per check), logs it once at WARNING, and the refusal
  tests assert the reason, not only a failed load (closes TESTS-GAME-03's "passes for the wrong reason").
- The player is told: the save job's result and a load's refusal reason come back to the main thread through the
  handover and show as a short HUD line ("Saved", "Couldn't save: …", "Couldn't load: …"), from `strings.yaml`.
- Tests: the checksum-mismatch path; the committed fuzz seeds are read from `tests/fuzz/corpus/` and loaded.
- Identity of layouts and builds (low): an automatic fingerprint of the component layouts in the save (CORE-PERSIST-03);
  a replay carries a build ID and another build's replay is refused, not reported as diverged (X-DETERMINISM-02).
- Amplification (low): counts are bounded by the bytes left before anything is resized or rebuilt, so a small damaged
  save can't ask for gigabytes (X-UNTRUSTED-INPUT-03, -04, CORE-PERSIST-04).
- Before shared-routes stage 2, which changes the save layout of journeys.
**Implemented** (Outcome: R4, below).

**R5. Game and data bugs** (full; plan only; one task per bug, test-first). GAME-COMBAT-01: a lance cast on the portal tick
ends its use (`EndUses` emits UseEnded for pending strikes and clears them). GAME-HOST-A-01: held movement is clamped to the
map's area on world-map scenes, and a load refuses an off-map place. GD-TOI-COVERAGE-07: `abilities.yaml` refuses
`healing` on an ability that targets enemies and an affliction key that doesn't match the element. DATA-COMBAT-01: one shared
ranged f32 reader in `data/internal` used by abilities, effects and seals. After R4 (both edit `host.cpp`).
**Implemented** (Outcome: R5, below).

**R5b. Low game bugs the review puts first** (full; plan only; one task per bug, test-first). CORE-SIM-01: a month due on a
scene-change tick no longer carries its calendar step across the change. GAME-HOST-B-01: a held route ends with the player
it belongs to. GAME-HOST-A-02: a walk-to route doesn't send the player through the portal's area. GAME-SCENES-02: arena
NPCs keep off the showcase seals (memory: showcases never overlap). GAME-TRAVEL-NPCS-05: `CellAt`'s float-to-integer
conversion is checked. X-CPP-SAFETY-03: a leg's arrive ticks can't wrap u32 (a leg that would is not made). After R5.
**Implemented** (Outcome: R5b, below).

**R6. Rendering bugs** (full; plan only). GAP1-SCENE-TRANSITION-FLOW-01: `core::Logic` stamps every snapshot with a publish
sequence number (never saved, recorded or hashed) and the renderer keys its uploaded snapshot on it, not on
`(epoch, wallTick)`. GFX-FEATURES-01: one shared quad-index-buffer type with recorded and held states, used by meshes,
ribbons and seals, forwarded from `Impl::Submitted`. GFX-COMBAT-DRAW-01: the reduce-motion scale no longer stretches a
seal's appear and fade; a seal's peak opacity under reduced motion is never below its peak at full motion. Low ones the review puts first:
GFX-TEXT-01 (a NUL in a string hangs start-up) and X-UNTRUSTED-INPUT-05 (manifest page geometry checked before any
transfer size is computed: a latent heap overflow). Parallel with R5.
**Implemented** (Outcome: R6, below).

**R7. Pause** (full; **own spec**). GAP1-CLOCK-DISCIPLINE-PAUSE-01, X-ACCESSIBILITY-04, GAP1-CLOCK-DISCIPLINE-PAUSE-02;
it also closes backlog audit item 12. The world's pause stops the simulation tick (orbits, spins, combat, respawns),
not only the world clock, and works in every scene, combat included; UI and map actions still go through, as frozen ticks
already take UI decisions. Paused or unfocused, frames are throttled. The spec settles which clock each animation reads.
After R6 (both touch `core/logic.cpp`).
**Implemented** (Outcome: the pause design, 2026-12-01-pause-design.md).

**R8. Input and settings** (full; plan only). X-ACCESSIBILITY-01: bindings release every held input and zero the sticks
on pad removal and on focus loss. X-ACCESSIBILITY-05 (+ DATA-YAML-CORE-01): `SaveSettings` writes every field, with a
round trip over all of them; `Settings` gains the accessibility fields the hooks already read (text scale, reduce motion,
reduce flashing, stick dead zones). X-ACCESSIBILITY-03: Escape no longer quits at once (a second press within a few seconds
confirms, shown on the HUD); the gamepad's Start does the same; platform gains the Start, East, West and trigger buttons.
DATA-YAML-CORE-08 (low): settings are written to a temporary file and renamed, never
rewritten in place. X-TEXT-L10N-03: the HUD names each control from its binding and the device last used, through one translatable template.
**Implemented** (Outcome: R8, below).

**R9. HiDPI** (full; plan only). PLATFORM-01. The window asks for high pixel density; `WindowState` carries pixel size and
content scale beside the window size, updated on pixel-size and display-scale events; mouse input stays in window units;
the swapchain and text use pixels. After R8 (both edit `platform/window.cpp` and `app`).

**R10. Keyboard and gamepad play** (full; **own spec**). X-ACCESSIBILITY-02 (+ APP-INPUT-UI-01, GD-COMBAT-SYSTEMS-08),
GAP2-COORDINATE-SPACES-AND-PICKING-01, -02, GD-COMBAT-SYSTEMS-07. The aim model (followed creature, target cycling or aim
stick), casting from keys and pad buttons, selecting with the target cursor, the camera following that cursor, and (decision
3) a short cast buffer and an optional hold-to-repeat. After R8.

**R11. Tests and tooling** (light for tests, full for the build flags; plan only). TESTS-CORE-01 (decision 2): pinned bit
patterns for `core::math`, about 20 inputs per function. TESTS-GAME-01: replay sessions default to small data.
TESTS-GAME-02: shared test helpers move into `tests/support/`, variants named. X-TEXT-L10N-01: every codepoint of
`strings.yaml` and `names.yaml` is in the font. GAP2-REPO-CONFIG-FILES-01: `-fsanitize=float-cast-overflow` in the clang
sanitizer builds (`.clang-tidy` untouched: it is the user's). GAP1-THIRD-PARTY-LIBRARY-USAGE-01: Tracy without forced
callstacks or fibers, then a new `measure` baseline (run alone: it takes the display). Also, found during
shared-routes and added by the user (2026-11-25): `project_n test --test <name>` whose name matches no doctest case
runs nothing and reports success (seen with `--test route_graph_tests`); it fails instead, naming the cases it could
have meant (test: `selftest`, beside `test_a_test_file_of_another_suite_is_refused`). Any time; touches no game code.
**Implemented** (Outcome: R11, below).

**R12. Design and roadmap docs** (light; plan only). DESIGN-DOCS-01: 0001 sweep (removed agents and skills, the process
now run by superpowers). DESIGN-DOCS-03: 0002's unbuilt rules marked as such (arenas, command merging). SPECS-ROADMAP-03:
the phase table and chunk 5's statuses. GAP1-SWEEP-UP-BACKLOG-VS-CODE-01, -02: the backlog gets a status column and the
missing classes (in the project memory, not the repo). Last of the fix areas (after R13, the backlog sweep and the low and info pass), so the docs describe what they built.

**R13. Wasted work and a memory measure** (full; plan only). GAP1-THIRD-PARTY-LIBRARY-USAGE-02: `Host::Publish` culls a
body before building its instance, pose and glow. GAP2-MEMORY-BUDGET-VS-0002-S13-02: Tracy plots and a `Bytes()` account
for the game state (world, travel, relationships, paths) and a GPU-memory tally; `measure` reports peak RSS and the GPU
tally. GAP2-MEMORY-BUDGET-VS-0002-S13-01: 0002 §13's game-state line marked "proposed, unmeasured", restated per NPC and
per tile once the account exists; the cuts it shows are measured spikes for D2. After R5 (`host.cpp`).

### Inside shared-routes

**S. Routing at scale.** CORE-WORLD-01 (+ X-ARCHITECTURE-03, X-PERFORMANCE-01, GD-WORLD-SIM-04): replaced by the route
graph (stage 1 builds it, stage 2 switches the game to it); closes when stage 2 merges and its Outcome shows no whole-map
map per city remains. CORE-WORLD-02 (whole-map A* per click) and X-PERFORMANCE-04 (`PublishJourneys` walks every journey)
go into stage 2's plan, which owns the player's route and journeys; if stage 2 leaves them, a task after it takes them.

### Design projects (each a brainstorm, then a spec)

**D1. Game-design brainstorm.** GD-ROADMAP-SCOPE-01, -02, -09, GD-TOI-COVERAGE-01, -02, -03, -04, -05, GD-WORLD-SIM-03,
GD-COMBAT-SYSTEMS-01, -03, -04, -05, -06. Its agenda (README §9 item 8): the persistent player character and where its
state lives, enemy verbs and threat, collision, the Qi loop, NPC growth and life, the time model, autosave, and a
vertical slice. Each finding closes when the design document records a decision on it.

**D2. World generator spec.** GD-WORLD-SIM-01, X-ARCHITECTURE-02, GD-ROADMAP-SCOPE-04, SPECS-ROADMAP-01, and the scaling
that waits for target map sizes: GFX-WORLD-DRAW-01 (+ GFX-RENDERER-01, X-PERFORMANCE-02), X-PERFORMANCE-03
(+ X-ARCHITECTURE-04). The generator at run time, world identity (seed, generator version, data hash), how a new map reaches
the renderer, the target sizes, and per-view or per-region ribbons, fog and textures, each open size a measured spike.
After D1.

**D3. Architecture before content.** X-ARCHITECTURE-01 (Host split), X-ARCHITECTURE-05 (scene parameters),
X-ARCHITECTURE-06 (+ GD-TOI-COVERAGE-06: factions, per-caster loadouts, creature table), X-ARCHITECTURE-07 (NPC tiers on
the world map), GD-COMBAT-SYSTEMS-02 and GD-TOI-COVERAGE-08 (the data-driven sweep: abilities and sprites as data). Shaped
by D1 and D2; before chunk 6 adds content.

**D4. Chunks 6-11 re-brainstormed as a set.** GD-ROADMAP-SCOPE-03, -06, GD-TOI-COVERAGE-09, SPECS-ROADMAP-02, -04, -05, -06.
Against D1 and D2: Accessibility sections in every chunk, the chunk 9 roster bound, settings.yaml ownership, keyboard and
gamepad window moving, and whether the UI spike (S13) and chunk 8 move earlier.

**D5. Real Windows and macOS GPUs.** GD-ROADMAP-SCOPE-05: S9 and S10 on D3D12 and Metal. Needs hardware the user provides
(a Windows PC, a Mac, or a cloud GPU machine); stays open until then.

## Order

This is the project's what-next order (the user, 2026-11-26): every piece of work after phase 6's merged chunks comes from
this table, and the backlog's old priority list points here. Two tracks run side by side: shared-routes (its own plan;
stage 1 is PR #57, which merges before any area touching its files, R5b's `journey.hpp` item included; stage 2's plan
waits for D1 and D2 per decision 4) and this work. Within this work:

| Step | Areas | Needs | Why here | Status |
|---|---|---|---|---|
| 1 | R1 | none | every later session loads less; shared-routes' tasks then add one-line rules (tell its next dispatch) | done |
| 2 | R2, R11 (parallel) | R1 | R2 is small and stops start-up and save failures; R11 shares no files | done |
| 3 | R3 | R2 (`main.cpp`, `app.cpp`) | the silent-failure class | done |
| 4 | R4 | R3 (the save job's error path) | before shared-routes stage 2 changes the save layout | done |
| 5 | R5, R6 (parallel) | R4 for R5 (`host.cpp`) | concrete bugs | done |
| 6 | R5b, R7 (spec first), R8 (parallel) | R5 for R5b; R6 for R7 (`core/logic.cpp`); R5b and R7 both touch the tick, so R7 rebases on R5b | R7's spec can be written during step 5 | done |
| 7 | R9, R13 (parallel) | R8 for R9; R5 for R13 | |  |
| 8 | R10 (spec first) | R8 | its spec can be written during step 7 |  |
| 9 | Backlog sweep | R1-R11 (R5b included), R13 merged | walked with the user: each backlog item left after the fold-in below is fixed, parked with its trigger, or dropped; the fixes are grouped into branches by the files they share |  |
| 10 | Low and info pass | step 9 | every review finding no area closes ends fixed or ruled, as Goal 1's closings; first a triage table by review file, where a finding in code D2 or D3 will replace is ruled "superseded by D2/D3" rather than patched, then fix branches by area |  |
| 11 | R12 | steps 9 and 10 | the docs describe what was built; the backlog's status column (GAP1-SWEEP-UP-BACKLOG-VS-CODE-01, -02) records the sweep's results |  |
| 12 | D1, then D2, then D4 and D3 | R1-R12 | the review's items 8-10; shared-routes stage 2 is planned after D1 and D2 |  |
| 13 | D5 | the user's hardware | S9 and S10 on D3D12 and Metal |  |

Status says only what is done (what is open now lives in the project memory's `in-flight.md`). An area's pull request
marks its own paragraph above **Implemented**, as R1's is, so parallel areas never edit the same line; the step's Status
becomes `done` in the pull request that, rebased on main, finds every other area of its step already implemented. The
backlog items an area closed leave the backlog after its merge. Each area's plan also takes the backlog items assigned
to it in "Backlog items folded into the areas" (below), test-first where they are bugs; that table, not
the area's paragraph, is the list. A spec for the next area may be written while the current one's pull request waits on CI (the global
finishing rules' "never sit idle while CI runs").

## Decisions for the user (all four taken as recommended by the user, 2026-11-25)

1. **Base-world fingerprint in saves** (R4; README §7a, row 1). Decided: yes. It turns silent mis-loads into refusals at
   the cost of one hash at load (the load regenerates the base anyway), and fits "saves may break before 1.0".
2. **Pinned golden values** (R11; §7a row 2, against backlog 4b's "never pinned hashes"). Decided: pin `core::math` bit
   patterns, never world or state hashes. `core::math` promises the same bits only within one binary (0002 §7.4,
   contraction on), so each preset checks its own table; presets that agree share one.
3. **Cast buffer and hold-to-repeat** (R10; §7a row 7, beside chunk 4 decision 10). Decided: a buffer of a few ticks for
   an early press, and hold-to-repeat as an accessibility option, off by default; the cooldown stays the limit, so neither
   changes difficulty.
4. **shared-routes stage 2** (GD-ROADMAP-SCOPE-01). Decided: stage 1 carries on; stage 2's plan waits for D1's travel
   decisions and D2's target sizes, so it isn't built for assumptions they overturn.

## Calls made (for the user to check)

- R1 first, though the review puts docs at item 7: every session after it is cheaper, and nothing it touches is code.
- Small areas use this spec as their design (Goal 3); R7 and R10 get their own, since each has open behaviour to settle.
- Escape's confirmation is a second press shown on the HUD, not a stand-in dialog (anti-goal: no throwaway UI); chunk 10's
  pause menu replaces it.
- Device loss ends cleanly with a dialog; rebuilding the device is left for later.
- `.clang-tidy` is not changed (the user's file); the float-cast check is a sanitizer flag.
- R1's byte and line budgets apply to every AGENTS.md below the root; the root's dated process rules are the user's and
  stay as written (the check exempts it, saying why).
- R3 closes GAP1-SCENE-TRANSITION-FLOW-09's silent exit with the dialog; whether a mid-session failure first tries an
  emergency save goes to D1 with autosave.
- The interim cap on NPC power growth (GD-WORLD-SIM-03's cheap option) is not taken; D1 decides growth.

## Left to each area's plan

Task split and waves inside the area, exact thresholds (failed-frame count, size budgets, buffer ticks), test names,
which low findings in the area's clusters each task closes.

## Outcome: R1 (implemented)

R1's plan (`docs/superpowers/plans/2026-11-25-review-r1-agent-docs.md`, six tasks in three waves) is built.

- **Budgets** (set by the plan from what the cut files needed): every tracked `AGENTS.md` below the root ≤ 8,192 bytes
  and every line ≤ 300 characters; `.claude/skills/*/SKILL.md` ≤ 200 lines (a skill's `references/` files are not held
  to it); `.claude/agents/*.md` ≤ 60 lines. The root `AGENTS.md` is exempt. `doctor --docs` fails any file over its
  budget; its selftests pin each boundary (8,192 passes, 8,193 fails; 300 characters pass, 301 fail).
- **Sizes**, before → after: `src/AGENTS.md` 45,264 → 7,190 B (plus new `src/gfx/AGENTS.md` 441 B and
  `src/game/AGENTS.md` 1,379 B for rules true in one module), `tools/` 21,137 → 5,644, `tests/` 19,275 → 7,515,
  `.github/` 8,504 → 3,646, `assets/` 2,807 → 2,059, `art/` 2,533 → 1,395. A task under `src/` now loads about a
  sixth of what it did, and `src/AGENTS.md` keeps 1 KB of room for new rules (a rule binding more than one module
  stays there: a nested file loads only for its own module).
- **`doctor --docs`** also fails a `CLAUDE.md` that is not exactly the pointer to its `AGENTS.md`, and checks the
  commands quoted in `src/` headers and `.dox` files, where much of the cut text now lives.
- **Nothing lost:** each cut fact went to its home (Doxygen on its class or `module.dox`, the skill that owns the job, a
  comment at the CI step, or the Outcome it came from), was found already there, or was dropped only as stale history
  (incident anecdotes and dates). Each task's reviewer checked its fact map; facts a review found homeless were carried
  into a later task (below) rather than a second fix round.

Rulings made while building it:

- Tasks 3 and 4 ran in parallel though both edit `tools/project_n.py` docstrings: they own disjoint functions, so a
  rebase clash is a trivial hunk fix (none happened).
- Tasks that changed no compiled file skipped the full `test` (`selftest`, `lint --range` and `doctor --docs` were
  their gates): four cold worktree builds at once beside shared-routes would double the wait for nothing a doc can
  break. The controller's test and release builds after each wave covered the one C++ comment such a task touched.
- One fix pass per review: three findings that a re-review raised after the fix pass were carried into the next task
  that edited the same files (the look-at-the-game skill's view names, which also come from `CompareWithReference`
  and six helpers; the scene-ID counter in the saves line; a label wholly hidden by fog taking no room and the
  clouds' clock, as Doxygen), and one into the final review's fixes (the `Renderer::Impl::GatherLabels` name).
- The final review's commit-scope notes (three landed subjects that also touch other files) changed nothing:
  `commit-check` passes and each subject names its main change.
- The plan's at-budget selftest input was one 8,191-character line, which breaks its own line budget; the check's
  tests use 81 lines of 99 characters plus one of 91 (8,192 bytes, the budget exactly) to test the same byte boundary.

## Outcome: R2 (implemented)

R2's plan (`docs/superpowers/plans/2026-11-26-review-r2-windows-paths.md`, five tasks in five waves; Task 5 added by the
user's "UTF-8 everywhere" during Task 1) is built.

- **One conversion:** `core::PathText` (a path's UTF-8 bytes, from `u8string()`) and `core::PathOf` (UTF-8 text back to a
  path) in `core/path_text.hpp` replace the two private copies (`PngPath` in `gfx/image.cpp`, `FromUtf8` in
  `platform/paths.cpp`) and every `.string()` the review listed: logs, errors, `TTF_OpenFont`, the save job, settings,
  YAML, the log file name. The round trip is checked on named samples by their bytes and `native()`, so a changed
  separator shows, not only an unequal path.
- **Tests that fail without the fix** (RED recorded on windows-msvc under Wine): a save to a non-ASCII slot aborted the
  process (SIGABRT in the background job); settings and the font failed with "No Unicode translation"; the log case logs
  and reads back a unique line, so a file seeded by the fixture cannot pass it. The test folder is `u8"项目_é_🎮"`: outside
  every Western code page, inside 1252, and outside the BMP.
- **UTF-8 code page for windows-msvc executables:** `windows/utf8.manifest` (`activeCodePage` UTF-8) is embedded in every
  Windows binary with `/MANIFEST:EMBED /MANIFESTINPUT`, and a manifest edit relinks them (`linkdepfiles`, as XMake's own
  manifest rule does). Measured (spike S1): host Wine 10.0 reported `GetACP()` 1252 before and 65001 after, with the
  RT_MANIFEST resource present; the windows-msvc tests also ran in the container's Wine. `core_tests` checks
  `GetACP() == CP_UTF8` on every Windows run, so CI's native windows job is the native measurement.
- **UTF-8 everywhere:** every compiler reads sources and encodes narrow literals as UTF-8 (`set_encodings("utf-8")`,
  global); the Python tools run in UTF-8 mode (`PYTHONUTF8` in the Pixi environment); the logger sets the Windows
  console's output code page to UTF-8 from `Start` and the early logger alike, and puts the launching console's code
  page back at exit.
- **`lint`:** rejects `.string()`, `.generic_string()` and `->string()` in `src/`, and any tracked or new text file that
  is not UTF-8 or starts with a byte-order mark. Text is classified by git (content `-text`, a `-text`/`binary`
  attribute, or LFS), so a new file type needs no edit; the fuzz corpus is exempt (malformed on purpose).

Rulings made while building it:

- MSVC read the raw `u8` literals of Task 1's samples in code page 1252 (3 of 10 missed): fixed with
  `set_encodings("utf-8")` for every toolchain rather than escapes, since existing literals (`hud_tests`' 生命,
  `tests/support/world.hpp`'s 王) were mojibake on windows-msvc too; GCC and Clang already read UTF-8.
- The manifest goes in through linker flags, not `add_files(".manifest")` (XMake rejected it for these targets); the
  manifest path is project-relative, which resolves because XMake links from the project folder.
- `lint`'s `code_of()` is unchanged: its limits (block comments, multi-line raw strings) are shared by every check and no
  such case occurs in `src/`; a hit inside a commented-out call costs nothing. `.string ()` with a space is not matched:
  `fmt` never writes it.
- Text files are classified by git rather than a suffix list, which missed tracked text files.
- The console code-page tests each own a private console (`FreeConsole`, `AllocConsole`) in their own executable: the
  inherited console is shared with the shell and with test processes running in parallel, so setting and asserting its
  code page there raced and changed the caller's terminal. Where no console can be made (plain Wine), the case warns
  instead of passing silently; CI's native windows job runs the assertions.
- Each task's reviews and fixes: one fix pass each, Minors included; release builds of linux-gcc and windows-msvc passed
  after Tasks 2, 3 and at the branch head.
- The final review (Opus, and GLM-5.3-Flash, DeepSeek V4.1 Flash, GPT-6 Luna and Qwen3.8 Flash) found no Critical
  issue. Fixed from it: the manifest's `<application>` now declares the `asm.v3` namespace Microsoft documents for
  `activeCodePage` (Wine accepted it without; the native loader may not); the game restores the console's code page;
  the debug data folder's path is built with `PathOf`; and `lint`'s git listings use raw (`-z`) names, since
  `core.quotePath` quotes non-ASCII names, which then never matched a file. The UTF-8 check also classifies untracked
  binaries and runs before any lint step that decodes files, so a non-UTF-8 source gets its message, not a traceback.
- Rejected from it: including `<cstdlib>` in `log.cpp` for `std::atexit` (`pch.hpp` holds it, and a `.cpp` includes no
  standard header). Accepted: a console test run straight from a terminal sends doctest's output to its new console;
  under `xmake test` and CI the streams are redirected and unaffected.

## Outcome: R3 (implemented)

R3's plan (`docs/superpowers/plans/2026-11-27-review-r3-fail-loudly.md`, six tasks in three waves) is built, with its six
calls as the user approved them.

- **Jobs carry exceptions:** every parallel-for chunk, started (low-priority) chunk and background job catches what it
  throws. A parallel-for rethrows one exception on the joining thread once every chunk has finished or been skipped (the
  rest skip, a second exception is dropped), so the task no longer unwinds under running workers; a started chunk
  rethrows from `Pending::Done()` on the main thread, which polls it; a background job's failure comes back from
  `WaitForBackground()` (`[[nodiscard]]`), logged once at Error, since the game survives a failed save. Checked under
  ASan and TSan.
- **The log survives a crash:** Quill's backend starts with its handler for SIGABRT, SIGFPE, SIGILL, SIGSEGV and SIGBUS
  (SIGINT and SIGTERM stay with SDL, so Ctrl-C still quits through its quit event and logs a clean stop);
  `std::set_terminate` names the uncaught exception and flushes, and a terminate inside that handler aborts rather than
  recursing. `log_crash_tests` runs its own binary as a crashing child and reads the log back.
- **Runtime failures show the dialog:** a logic-thread failure, a scene that fails to load, and an uncaught exception in
  `main` end with "project_n has stopped", the failure and the log folder, and exit status 1. `App::Run` joins the logic
  thread on every way out before its final check, so a failure in the same turn as a quit or `--quit-after`, or after
  the loop, still sets the status; a scene failure wins over a simultaneous logic one, which is logged at Error.
  `app::EndOf` decides the loop's end from a table of all eight combinations. The logic thread's setup is built in
  `App`'s constructor, so it never reads `m_options` (APP-MAIN-02). "job system stopped" is logged once the workers
  have joined.
- **A graphics card that stops drawing:** `core::FailedFrames` calls the card lost after 120 failed frames in a row
  spanning 3 seconds, then the same dialog ("the graphics card stopped drawing: N frames failed in a row over T s"); no
  device rebuild. A frame that can't be judged (a minimised or hidden window) ends the run like a success. A debug and
  releasedbg flag, `--fail-frames`, makes every acquire fail: the only way to check this path without pulling a card.
- **A start-up banner:** the log opens with the version, commit (`-dirty` for any local change, untracked files
  included, except `xmake-requires.lock`), preset and mode, then the OS, CPU count and the GPU's name. The build stamp
  is rewritten at every configure, so it follows each `project_n` build.
- **0002 §12, 0002.1 and `src/AGENTS.md`** say how failures are caught, logged and shown.

Spikes, measured:

- S1: a doctest case runs its own binary as a child and reads its exit status on linux-gcc, linux-clang and
  windows-msvc under Wine (Wine needs the whole command quoted once more), so the crash cases run on every preset; no
  skip.
- S2: under Wine, `abort()` and SIGSEGV lost the last line until `quill::init_signal_handler` was also called for the
  starting thread on Windows (the CRT's handlers are per thread); with it both cases pass.
- S3: a failed acquire took about 6 µs (483,523 frames in 3.0 s unthrottled), under the 1 ms rule, so the loop pauses
  10 ms after a failed frame, once a run holds 10 (one transient failure costs no frame). With the pause, the
  `--fail-frames` hand check stopped after 292-293 frames in 3.0 s: the time bound decides, not the frame count.

Rulings made while building it:

- Failures the game survives (a background job, started chunks nobody took) log at Error, not the plan's Critical: a
  failure is logged once, at its consequence's level.
- The device-loss Critical line is folded into the failure's text, so `main` logs it once with the dialog.
- `FirstFailure()`, not the plan's `LastFailure()`: it returns the run's first error.
- The build stamp sets `always_update_configfiles`: XMake rewrote it only on a recheck, so the banner showed an old hash
  (the plan's call 6 assumed every build configured). It costs three recompiles per commit.
- Quill's `logger_name` is set to the game's logger name, not left empty as the plan said: an empty one can pick the
  console-only early logger, so the crash record would miss the file.
- `app.hpp` keeps including `game.hpp` (no forward declarations in headers, `src/AGENTS.md`).
- Unverified here: Ctrl-C on native Windows (no Windows host; the crash handler leaves SIGINT alone, and SDL's handler
  order is commented). On Windows Quill's unhandled-exception filter takes an uncaught exception before the terminate
  handler runs, so none is named there, the starting thread's included (measured under Wine with a main-thread case; the
  lines before it and Quill's record still land); job and logic threads catch at their entries, and naming it on
  Windows is in the backlog. `./dev run` reports 255 for the game's status 1 (`xmake run` maps every non-zero status):
  in the backlog.
- Each task's reviews and fixes: one fix pass each, Minors included; release builds of linux-gcc and windows-msvc, and
  the new windows-msvc tests under Wine, passed after every task.
- The final review (Opus, and GLM-5.3-Flash, DeepSeek V4.1 Flash, GPT-6 Luna and Qwen3.8 Flash) found no Critical or
  Important issue. Fixed from it: a logic failure is logged by `~App` when an exception escapes the loop first; one
  `core::Describe` names a caught exception everywhere; both of `main`'s ways out log the exit status; a frame that
  draws nothing (no swapchain) ends a failing run without a verdict, and the run's first error is forgotten with it;
  the crash tests also check Quill's own record, so they can't pass by a lucky drain; the save warning and §12's
  shutdown order say what is true. Rejected: Qwen's "the dialog after `SDL_Quit` never shows" (SDL documents its
  message box as usable at any time, the start-up path relies on it, and the hand check showed it after SDL stopped).

## Outcome: R4 (implemented)

R4's plan (`docs/superpowers/plans/2026-11-27-review-r4-saves-you-can-trust.md`, nine tasks in five waves) is built, with
its nine calls as the user approved them.

- **Saves survive a crash and a power loss:** a save is written to a temporary file, synced, closed and checked, the
  previous save renamed to `.bak`, the new one renamed into the slot (write-through on Windows), and the folder synced
  on POSIX (`F_FULLFSYNC` on macOS, every folder the write created included). A load reads the backup when the slot is
  missing or damaged (never when it is refused for its version or world, nor when it is there but can't be read: the
  backup would be refused alike, or is older), and says so; the next save then leaves that backup alone. A failed write is told apart as no folder, a full disk, a folder that can't be written,
  or another failure. Replays keep no backup.
- **A load names the check it failed:** `Host::Read` returns the section (`game::SaveSection`) and the reason
  (`game::Refused`, one per check, counted by `REFUSED_REASONS` beside it, which both of its tables' sizes are checked against);
  `Logic::Load` logs it once at WARNING, naming the file read (slot or backup). Every refusal test asserts its section
  and reason, every reason has a case, and each refusal builder has its sound twin that loads.
- **The base world and the layouts are part of a save's identity:** the world section holds the hash of the base world
  as generated (`game::BaseWorldHash`, made at the first save, so a game that never saves never hashes it), the scratch
  section the hash of its entry build, and each domain the layout fingerprint of its component list (`core::LayoutHash`
  of `WorldComponents` and `ActiveComponents`: every field's size, kind and signedness, tags included, never values). A
  load compares them after the version, so a save from before this branch is refused as another version, and a base
  that regenerates otherwise is refused naming both hashes. `WORLD_VERSION` 9, `ACTIVE_VERSION` 6. The committed save
  seeds are loaded by a test, so a stale seed fails it.
- **Replays carry their build and their limits:** a replay's header holds the game's version, commit and build string,
  and another build's replay is refused naming each part that differs (two `-dirty` builds of one commit play, with a
  warning). A recording stops at eight hours (1,728,000 ticks) or as many actions, and is finished and written, so every
  replay written can be played; a replay claiming more ticks than its bytes hold or than the limits is refused before
  anything is reserved.
- **A small damaged save can't ask for gigabytes:** every count a load reads is bounded by the bytes left over its
  element's least size on disk or by a game limit before anything is allocated; journeys are checked (members present,
  in one journey each, travelling, no more journeys than NPCs) before any route is rebuilt. A volley's saved targets are
  bounded by `core::MAX_VOLLEY_COUNT`, and the cast tags at most that many; `core::MAX_FLIGHTS` (64) caps volleys in
  flight, at cast (a cast at the limit does nothing and spends nothing) and at load.
- **The player is told:** "Saved", "Couldn't save: …", "Couldn't load: …" and "Loaded the backup save: …" show for
  4 seconds of wall time (so also while paused) on their own row below the date, wrapped at spaces (between CJK
  characters) rather than cut, so they stay whole at the 320 px minimum window; the reasons are seven localised categories
  from `strings.yaml`, the log has the full reason. The notice reaches the main thread as the snapshot's latest notice
  with a serial, so a dropped snapshot loses none.
- **0002 §7.6** says what a save promises and when a load refuses one.

Spikes, measured:

- S1 (measured before the `WORLD_VERSION` bump; agreement is what counts): the small test world's base hashes
  `1b6dd24dce54f7fd`, the shipped world's `15a3a360324068e8`, the world layout `3b38b5493c49e76d` and the active layout
  `0339544d08e77971`, identical on linux-clang, linux-gcc and windows-msvc (Wine), so the committed seeds load on every
  preset and the corpus test asserts that; after the bump the shipped base hashes `f00c31869a707e09`. macOS agrees:
  the pull request's `macos (release)` and `macos (address)` jobs ran the corpus test (`game_tests/save_exactness`) and
  passed (CI run 46483859239, 134 of 134 tests).
- S2: `BaseWorldHash` on the shipped base took 4.03, 4.10 and 3.91 ms (a release test's timing, the plan's fallback
  method); a whole load 34.8 ms cold, then 24.3 and 23.7 ms. Under the 100 ms rule, so the hash stays where it is.

Rulings made while building it:

- Every version field keeps its offset and the new fields follow it, so a pre-branch save is refused as another
  version, not as a base world mismatch (the plan put the hash before the version).
- Signedness is part of a field's kind in the layout fingerprint (u32 read as i32 reinterprets saved bytes), and an
  empty tag component is hashed too (it broke both game lists' fingerprints).
- A fault in a dev scene's creature is refused under the section its world is stored in (the scratch world's
  `Inconsistent`): the scene's entities live in the running world, which is checked whole.
- No doubled prefix in the log: `Describe` names the section ("the save's world …"); `Logic::Load` logs "save not
  loaded: …", `TogglePlayback` "no replay played: …" (its refusal stays an error: the replay can't play).
- `FailureOf` and `Describe` are tables whose sizes are asserted against `REFUSED_REASONS`, not switches: the warnings
  `src/AGENTS.md` sets reject both an exhaustive switch with a default and one without.
- `MAX_FLIGHTS = 64` (a peak of 5 measured over the game's tests) stays as the load guard until no saving during combat
  (the user's direction, in the backlog with D1) takes the fight out of the save.
- The replay build stamps' length (≤ 255) is asserted in debug only: they come from our own build and every debug test
  run checks them.
- Each task's reviews and fixes: Minors included; release builds of linux-gcc and windows-msvc passed after every wave.
- The final review (Opus, and GLM-5.3-Flash, DeepSeek V4.1 Flash, GPT-6 Luna and Qwen3.8 Flash) found no Critical issue.
  Fixed from it: the power-loss promise now holds on Windows (write-through renames) and macOS (`F_FULLFSYNC`); a
  damaged slot is never renamed over a good backup after a load fell back to it, and a failed final rename puts the
  backup back; a save that is there but can't be read is refused as unreadable (a seventh reason shown) rather than
  damaged, so it never falls back to an older backup; a filesystem that can't flush a folder no longer turns every save
  into "Couldn't save"; flash and seal counts are bounded by their size on disk; the reason tables are sized by their
  entries; replay build stamps are cut to 255 characters in every mode. Rejected: GPT-6 Luna's "a tiny damaged save can
  allocate 1 GiB" (the cap is `MAX_SAVE_BYTES`, reached only by a valid frame stating that size, which damage can't
  make). Not tested: the backup put back after a failed final rename (no portable way makes only that rename fail).

## Outcome: R5 (implemented)

R5's plan (`docs/superpowers/plans/2026-11-30-review-r5-game-and-data-bugs.md`, nine tasks) is built, with its seven calls
as decided.

- **One ranged f32 reader (DATA-COMBAT-01, DATA-COMBAT-03, DATA-COMBAT-02's `RefuseAbilities`):** abilities, effects and
  seals read through `NarrowedF32`, `TunedF32` and `RequiredF32` in `data/internal`, which refuse a number an f32 can't
  hold (a denormal, or beyond about 3.4e38) after the key's unit scaling, by the unscaled value; the data files' headers
  say so, and the seconds those files read as f64 (effects' `notice`, seals' `appear` and `fade`, abilities' cooldowns and
  durations) are held to the same rule (`TunedNormalNumber`). Abilities refuse through `internal::RefusalAt`. The reader classes' merger stays for the low pass.
- **Creatures' `walk_speed` and orbit are ranged (backlog audit 6):** `walk_speed` reads over 0 to `MAX_WALK_SPEED`
  (`core/game_data.hpp`), orbit radius and wobble from 0, orbit speed over any finite number, each through the shared
  reader and worded as such (an unbounded range reads "a finite number"). `MAX_WALK_SPEED` is 64 world units a tick, a
  quarter of the shipped map's 256-unit tile: the cultivator walks 4, so it leaves room for a creature sixteen times
  faster. The tile size is data, so the cap alone doesn't keep a held step from skipping a tile: `game::CheckScenes`
  also refuses a cultivator whose walk speed is above the loaded map's tile size (a speed equal to it loads).
- **Abilities refuse what never fires (GD-TOI-COVERAGE-07, GAME-COMBAT-02, -03, -04, GD-COMBAT-SYSTEMS-12, -13, -14):**
  `healing` is refused on every ability (each one that hits targets enemies, and no ally targeting exists), an
  affliction block must match the element (`burn:` with `burn`, `poison:` with `poison`) and an affliction on a `damage`
  ability is refused, a key not among those its kind takes is refused (a table per kind: the bolt's seal would still raise, but
  only the flying swords may carry one, the set `CheckSeals` walks), a fire bolt needs a speed above 0, flying swords
  need a `swords:` block with a count of at least 1, and the distance and duration a dash needs are keyed on the dash
  kind, not the movement slot (a bolt in the movement slot loads). Unknown keys still only warn.
- **A lance's use ends on the portal tick (GAME-COMBAT-01):** `Combat::EndUses` ends flights cast on the tick and every
  queued lance strike's use (`UseEnded`), then clears the strikes; `Host::Leave` takes the tick.
- **The cultivator stays on the world map (GAME-HOST-A-01, GAME-HOST-B-05's map half):** held walking clamps the player
  into the map's area per axis on world-map scenes, a load refuses a kept place off the map, and a world-map scene's
  player body off the map is refused as `Refused::PlayerOffMap`. Terrain stays walkable over (GAME-HOST-B-05's terrain half and
  SPECS-BUILT-B-10: ruled deliberate, the player-walk spec); GD-WORLD-SIM-06 is decided in D1.
- **A reloaded `sight` applies (backlog audit 15):** `Host::SetData` sets the world's sight radius (at most `MAX_SIGHT`)
  from the reloaded creatures, as health follows. It lives there and not in `ApplyData`, which a load also runs and
  which would overwrite the saved radius; the sight is hashed world state, which a reload already changes. The radius
  is set only when the map or the data's sight changed (a loaded save's radius survives an unrelated reload), and
  becomes 0 when the map is gone.
- **Seals are checked against the scene's sprite list (backlog "seal sprites"):** `game::CheckSeals` sits beside
  `CheckScenes` (it knows which scene raises which seal; each scene's own seals are in its traits, the portal's and the
  abilities' follow from the scene's flags). It refuses a seal whose flourish, emblem, script glyphs or satellites (to the
  depth `LoadSeals` bounds) a scene showing it doesn't load, naming the seal as a modder knows it. Start-up checks it
  after the seals load, and a reload checks the reloaded pair together first; when it fails, the seals are refused if they
  fail against the running data, the data if it fails against the running seals, and the data when they clash only
  together (`app::CheckReload`).
- **Unknown-key warnings are bounded (backlog "YAML alias amplification"):** a key an alias repeats warns once, and a
  file's warnings stop at 100 (`MOST_WARNINGS`) with one line saying more were skipped, added once even when other
  readers' warnings took the list past 100 first.

Rulings made while building it:

- The same unknown key of the same kind at a listed line warns once, so two maps on one line sharing an unknown key warn
  once (the message carries no column; an exact record would change the reader's signature).
- Speed and retarget speed are scaled per tick by multiplying with 1/60, not dividing; no shipped value changed, and no
  hashed value or save layout did.
- The world portal sits at a fixed offset from the start, so on a map small enough it fell off the map and was
  unreachable by walking. It is now clamped into the map's area per axis (the user's call; the shipped portal doesn't
  move, a test pins it). On a tile so small that the clamped portal's step area holds a place (the start city, under
  about 68 units), `game::CheckScenes` refuses the map. Placing it procedurally for generated maps stays open in the sweep-up backlog.
- Each task's reviews and fixes: Minors included; release builds of linux-gcc and windows-msvc passed after both waves.

## Outcome: R11 (implemented)

R11's plan (`docs/superpowers/plans/2026-11-26-review-r11-tests-tooling.md`, nine tasks in three waves, the Tracy task
alone and last) is built.

- **Pinned `core::math` bits** (TESTS-CORE-01): 20 named samples each for `Sin`, `Cos`, `Exp`, `Log`, `Pow` and `Atan2`,
  compared by bit pattern against a table per toolchain; a compiler and architecture with no table doesn't build, and
  a skipped case prints a toolchain's table. Spike S1, measured: the generated tables of linux-gcc, linux-clang and
  windows-msvc (under Wine, debug builds) are byte-identical, so the three share one table. clang-arm64 (the pull
  request's macOS CI log, release build) differs from it in 11 of the 120 values, each by one unit in the last place
  (1 of `Cos`, 6 of `Exp`, 1 of `Log`, 3 of `Pow`; `Sin` and `Atan2` agree), so it has its own table.
- **Replay sessions on the small test data** (TESTS-GAME-01): the replay file's median went from 29.5 s to 14.0 s; the
  world-scene case and the skipped workers case keep the shipped data. Each guarded property was shown to fail with
  its guard's subject broken (walk-to, exploring, arena, cells, painted, no-save); the exploring case was rewritten
  across a month's jump because the first version passed with `ExploreRoute` doing nothing.
- **Shared game test helpers** (TESTS-GAME-02): the local copies moved into `tests/support/`, each variant under its
  own name (`LivingFoxes`, `SameEventsIgnoringTick`, `StepMonthFrozen`, `PublishedAt`, `PublishedSnapshot`,
  `HostWithCultivatorAt` beside `AddCultivator`), and the two hand-built lone-cultivator world saves are one
  (`LoneCultivatorSave`); `game_tests` has 388 cases before and after on linux-clang and windows-msvc.
- **Font coverage** (X-TEXT-L10N-01): every codepoint of `strings.yaml` and `names.yaml` (both languages, characters
  and pinyin) is looked up in the shipped font, a miss naming its codepoint and its string's key. No glyph is missing.
- **`test --test`** matching no test file and no case now fails, naming the closest files and cases; the listing is
  taken with the run's own doctest arguments, so a skipped case named with `--no-skip` still runs (named without it,
  the run fails saying so), and a container run
  is handed the name as given and checks it against its own build (the first version passed the computed filter in,
  so the check never ran there).
- **`check --sanitizers`** says which sanitizer check only built (windows-msvc's AddressSanitizer off Windows) rather
  than "every supported sanitizer"; **`reference`** fails on a committed picture no case draws, not only under
  `--update`; **`build`** removes the 0-byte outputs a stopped build left in its own folder (a sanitizer build its own,
  never the plain one) before XMake takes them as up to date. `RendererFor` parses the manifest and the strings once
  per call (it parsed the manifest up to four times).
- **Tracy without forced callstacks or fibers** (GAP1-THIRD-PARTY-LIBRARY-USAGE-01), and `measure`'s baseline
  (`MEASURE_BASELINE`, shown as "baseline:") retaken with it: below.

Measurements and the rulings they led to:

- **The float-cast-overflow flag went to gcc, not clang** (GAP2-REPO-CONFIG-FILES-01; this spec and the plan named
  clang). Spike S2, measured with a throwaway `static_cast<int32_t>` of 1e20: clang's `-fsanitize=undefined` already
  reports it; gcc's does not (the run passed with no report) until `-fsanitize=float-cast-overflow` is added, when it
  reports "1e+20 is outside the range of representable values of type 'int'" and the run fails
  (`UBSAN_OPTIONS=halt_on_error=1`, already set). The flag is on `pixi-gcc`'s undefined builds only; gcc's whole
  undefined run then passed with no finding.
- **S3 uses the swords run's `work` median, not its frame median:** every frame median sat at 6.06 ms, the 165 Hz
  display's interval (the runs are paced by the display), so a frame delta cannot show a zone's cost.
- **The baseline is an interleaved A/B from one quiet sitting** (the user, 2026-11-27: measure only when they say the
  machine is quiet and the screen free). The plan's before and after runs, a night apart, could not be compared: swords
  work medians 0.97 to 0.98 ms before against 1.79 to 2.40 ms after, while the old configuration rebuilt in the after
  session read 2.62 ms, so the machine's state had changed, not the build (the first before runs were also unusable:
  window unfocused, one at about 59 Hz). A first re-baseline stopped at its own rule (the first old run's swords work
  median over 1.5 ms: it read 2.20 ms with another session's compiler at 100% of a core). The sitting that counts
  alternated old and new three times, both built beforehand, the load noted before each run (1-minute load 0.5 to
  0.9), all six runs trusted, on the 165.1 Hz display:

  | Work, main thread, ms (median/p99/worst) | burst | swords | seals |
  |---|---|---|---|
  | old 1 | 1.44/4.38/4.79 | 1.32/4.30/5.69 | 1.31/4.35/5.43 |
  | old 2 | 1.35/4.22/4.60 | 1.30/4.18/4.87 | 1.29/4.07/5.12 |
  | old 3 | 1.33/4.37/5.16 | 1.28/4.22/5.08 | 1.30/4.27/4.84 |
  | new 1 | 1.29/4.26/5.45 | 1.25/4.15/5.48 | 1.26/4.18/4.80 |
  | new 2 | 1.28/4.11/4.52 | 1.23/4.11/4.75 | 1.26/4.03/4.84 |
  | new 3 | 1.29/4.31/4.63 | 1.24/4.12/4.77 | 1.26/4.31/4.87 |
  | `MEASURE_BASELINE` (new, each column's median) | 1.29/4.26/4.63 | 1.24/4.12/4.77 | 1.26/4.18/4.84 |

- **S3, the zone cost:** swords work median 1.30 ms old (1.28 to 1.32) against 1.24 ms new (1.23 to 1.25); the 0.06 ms
  between them is beyond either side's spread and the ranges do not overlap. The measured window holds 120.3
  main-thread zones a frame (the first count, 246, took every thread over the whole capture), so forced callstacks and
  fibers together cost a zone about 0.5 µs, which `profile.hpp` now states. It is a difference, not a zone's whole
  cost, and its margin over the spread is small (0.02 ms). Seen beside it, not part of S3: the uncapped start-up
  second ran about 11,300 frames old against about 61,700 new.
- The machine read about 1.3 ms of work in that sitting against 0.97 ms the first evening: the baseline is for
  comparing runs of one sitting, as `measure` always was.
- `Pow(2, 1024)` is finite (0x7fefffffffffff2a), not infinity: `Exp(1024 · Log 2)` lands just under the largest
  double, which is `Pow`'s contract; the sample is named for it.
- The manifest and strings parses saved no wall time (`reference` 16 s warm before and after): they cost milliseconds
  beside the GPU work. The change stays for the single parse, not for speed.
- The "reference drift guard" backlog item was already closed by existing code (`reference` prints pictures that
  changed within tolerance); nothing was added for it.
- Task 9's implementer worked in the feature worktree itself: it ran alone and last, and its own worktree would have
  built releasedbg and Tracy cold twice.
- The lock's macOS section was renamed by hand (the two `tracy-libdl` hashes the Linux and Windows builds produced);
  the pull request's macOS job confirms it.
- Each task's reviews: one fix pass each, Minors included; release builds of linux-gcc and windows-msvc passed after
  each wave and at the branch head.
- The final review (Opus, and GLM-5.3-Flash, DeepSeek V4.1 Flash, GPT-6 Luna and Qwen3.8 Flash) found no Critical
  issue. Fixed from it: the two `CultivatorAt` helpers that shared a name and the two hand-built lone-cultivator saves
  (TESTS-GAME-02's last pair); the findings table's Closing cells; `--test` naming only skipped cases, or a test file
  with no case left to run, fails for that reason (the check had covered only the case-name form); the shared event
  comparison also compares `epoch` and `cosmetic`; `check --sanitizers --container` on a Windows host names
  windows-msvc's AddressSanitizer as built only (its container runs under Wine); the empty-output cleanup is anchored
  to the repository, not the working directory; the font check steps past a NUL byte (SDL's decoder stops on one
  without advancing) and opens the font through `core::PathText`; the pinned table's toolchain key names its
  architecture and refuses an unknown one rather than calling it gcc-x64; the last local `SamePoint`.
- Rejected from it: giving the replay tests' temp folders unique names. The collision under parallel runs is real
  (seen once during Task 1) and older than this branch; it is TESTS-GAME-09's cluster, which the low and info pass
  (step 10) closes across all eight test files that share the pattern. The empty clang-arm64 table, raised by three
  models, was the planned fill from the macOS CI log, not a defect of the design; it is filled now.

## Outcome: R6 (implemented)

R6's plan (`docs/superpowers/plans/2026-11-30-review-r6-rendering-bugs.md`, eight tasks in five waves, with the prep
refactor) is built, with its calls as the user approved them.

- **A snapshot is uploaded by its publish** (GAP1-SCENE-TRANSITION-FLOW-01, with GFX-RENDERER-02): `core::Logic` stamps
  every snapshot with `Snapshot::sequence`, counted by `m_publishes` in `RunBurst` and never saved, recorded or hashed;
  the renderer's held instance upload is keyed on it, so a scene change that lands on the old wall tick uploads the new
  scene's instances. `SnapshotId` and `UploadedSnapshot` are gone; 0002 §5 names the sequence.
- **One type for every once-per-version upload** (GFX-FEATURES-01, with GAP1-SWEEP-UP-BACKLOG-VS-CODE-05; backlog audit
  1): `HeldUpload<Key>` holds an upload's recorded and submitted states together (the prep commit; `HoldsAny` and
  `Forget` came with the other pairs). `QuadIndexBuffer` (in `gfx/internal/features/quad_indices.{hpp,cpp}`) is owned by meshes,
  ribbons, line ribbons and seals and counted as uploaded only when its frame is submitted, forwarded from
  `Impl::Submitted`; a failed index fill draws nothing. The seal pack, line-ribbon vertices, ground field, fog revision,
  terrain and glow table use the same type. A frame whose capture is cancelled after its uploads now redraws them: the
  GPU-side cancel is tested through `Renderer::CancelNextCapture`, which cancels the next capture where the draw passes
  run (a reference case compares a cancelled-then-retried renderer with a fresh one: 288071 differing pixels before the
  fix, 0 after).
- **Reduce motion no longer stretches a seal's appear and fade** (GFX-COMBAT-DRAW-01): `SealLifeTimes` and `SealLifeAt`
  (`seal_draw`) read the life in real seconds, so a spin scale below 1 only shortens them, and 0 makes them instant; a
  seal is never fainter under reduced motion than at full motion at any moment (the worst of every sample asserted once). Spins and
  particle age are unchanged.
- **Text the game can't show is refused** (GFX-TEXT-01): `TextFault` (`data/internal/text.hpp`) refuses control
  characters (C0, NUL to U+001F with TAB and LF, DEL and C1) and invalid UTF-8 (stray or missing continuation, overlong forms, surrogates, above
  U+10FFFF) in `strings.yaml` and `names.yaml`; `WarnMissing` steps over a NUL, which hung start-up.
- **A manifest page geometry the GPU can't take is refused** (X-UNTRUSTED-INPUT-05, with DATA-YAML-CORE-13 and
  DATA-YAML-CORE-14): `page_size` a power of two up to 16384 and at least 2^(mips-1), 1 to 2048 pages, no empty region,
  no file outside `assets/`, no empty or repeated scene name, all before any transfer size is computed;
  `gfx::SpriteUploadOf` computes the size and offsets and `UploadSprite` names the file on an error.
- **`renderer.cpp`'s world-map upload block is its own file** (the backlog item): `renderer.cpp` went from 1801 to 1355
  lines; `renderer_world_map.cpp` is 157 and `internal/renderer_impl.hpp` (`Renderer::Impl` and the types its members
  name) 397. A pure move, checked mechanically.

Spike, measured:

- S1: yaml-cpp 0.9.0 passes raw non-UTF-8 bytes through to `Scalar()` unchanged (plain `x\xFFy`, double-quoted `"x\xFFy"`
  and `"x\xC3"` all kept their bytes, no replacement, no exception), so the text check has to refuse them and its tests
  feed raw bytes.

Rulings made while building it:

- Task 3's glow "no upload on frame one" is left untested: no honest seam (a frame-one upload writes identical bytes, so
  no picture differs; a test-only counter isn't worth the API).
- `Renderer::Impl` sits between `/// @cond PRIVATE_IMPL` and `/// @endcond`: Doxygen can't tell an out-of-line private
  nested class is private, and reports every member undocumented otherwise (`src/AGENTS.md` Gotchas says so).
- SDL_ttf reads text as a C string, so a layout ends at a NUL: only the text before it draws (pinned by a test).
- A manifest with `page_size` 16384 can only parse with a few mips (a 16384 gutter leaves no room otherwise), so the
  largest-page test uses 5.
- The final review's fixes:
  - A manifest lists at most 65536 scenes (what a `SceneId` counts), refused on the `scenes` line, and its duplicate-name
    check is linear.
  - `gfx::SpriteUploadOf` bounds each product before multiplying further, so 2^31 by 2^31 texels no longer wraps to 0.
  - A manifest file part ending in a dot or a space is refused (Windows drops them, so `...` reaches `..`).
  - `Renderer::CancelNextCapture` is one-shot: a capture takes the flag as soon as it has its command buffer, before its
    upload can fail. No test: nothing makes a capture's upload fail on demand.
  - The reference rig's `Published()` gives each publish its own sequence; the sword-aura captures had drawn the lance
    snapshot's instances.
- The nine `fog_*` and `world_*` reference pictures drift within tolerance, the same on main; they are refreshed on
  their own branch (the user, 2026-12-01).
- Each task's reviews and fixes: Minors included; release builds of linux-gcc and windows-msvc passed after every wave
  (waves 3 and 4 together, at the end).

## Outcome: R8 (implemented)

R8's plan (`docs/superpowers/plans/2026-12-01-review-r8-input-and-settings.md`, eight tasks in four waves) is built, with
its calls as the user approved them.

- **Held input is let go** (X-ACCESSIBILITY-01, with backlog audit 5): `platform` reports a gamepad's removal in the
  event stream as `InputCode::PadRemoved` (the last code; `family` is the removed pad's as SDL still reports it).
  `Bindings` handles it by releasing every gamepad's held buttons and zeroing both sticks, and `Bindings::ReleaseAll`
  lets go of everything when the window loses the focus (`App::NoteFocus`, run after the frame's input so a same-frame
  stick event can't deflect again). A held camera pan no longer outlives the focus. `DeviceInUse` clears its sticks on a
  removal too, so a removal never switches the prompts.
- **Settings are written whole and read whole** (X-ACCESSIBILITY-05, DATA-YAML-CORE-01): `SaveSettings` writes every
  field, and a round trip over all of them is tested. `core::Settings` gains `textScale` (0.75 to 2, default 1),
  `reduceMotion` and `reduceFlashing` (off) and `StickDeadZones` (left and right, 0.05 to 0.9, default 0.2); a value out
  of range or of the wrong type keeps its default with a warning. The hooks that already read them are driven from the
  settings (`App`'s accessibility wiring): text scale, the seals' motion (reduce motion halves their spins and their
  particles' motion and life, so their appear and fade come shorter, never longer), light glows (half opacity),
  pulsing glows (held at their average strength) and the seals' brightness.
- **A settings file is replaced, never rewritten in place** (DATA-YAML-CORE-08): the write goes to a temporary file that
  is renamed over the file (`core`'s durable write, with the backup option off for settings); a failed write leaves the
  old file.
- **Quitting asks twice** (X-ACCESSIBILITY-03): `app::QuitGuard` arms on a first Escape or Start and quits on a second
  within `QUIT_CONFIRM_NS` (3 seconds); the HUD shows "Press {control} again to quit" on the notice's row
  (`Hud::BuildQuitPrompt`). `platform` gained the Start, East and West buttons and the two triggers; Start is bound to
  Quit.
- **Triggers are axes** (0 to 1, clamped), and the press point is left to whoever binds them: no control uses a trigger
  yet, and the area that binds casts to keyboard and gamepad (R10) sets and tests it. `TRIGGER_IN_USE` (0.5) only decides
  when a pulled trigger switches the prompts to the gamepad, so a resting trigger's noise doesn't.
- **The HUD names each control from its binding and the device last used** (X-TEXT-L10N-03): one `slot_line` template
  (`{control}  {ability}  {cooldown}`) in `strings.yaml`, with each key and the Start button as its own string
  (`key_1` to `key_5`, `key_escape`, `pad_start_xbox`, `pad_start_playstation`, `pad_start_nintendo`) and
  `quit_confirm`; `app::SlotControls` and `InputName` (`app/control_names`) pick them from `Bindings::InputFor`, falling
  back to the keyboard-or-mouse binding where the pad has none.

Rulings made while building it:

- An unknown gamepad's Start is named "Menu" (`InputName(PadStart, Other)` is the Xbox name): `GamepadFamily::Other`
  documents the Xbox layout's names, and a separate "Start" string would be unused.
- `Settings`, `StickDeadZones` and `UiColours` have no `operator==`: a defaulted one on floats needs `-Wfloat-equal`
  pragmas, and only tests compared them (field by field through a helper).
- `DeviceOf` stays an `||` chain with a `static_assert` that every emitted pad button is a gamepad code, because an
  exhaustive enum switch fails `-Wswitch-default` or `-Wcovered-switch-default` under one compiler or the other.
- `PadRemoved` carries `family = FamilyOf(which)`, though SDL may already report Other for a removed pad: nothing reads a
  removal's family.
- A removal releases every pad's held state, not only the removed one's (the remaining pad's next stick movement or
  press restores it): per-pad state has no user yet.
- `BuildQuitPrompt` takes a `core::StringId` and resolves it in the HUD's language, as the slot controls are, not a
  `string_view`.
- A save notice the quit prompt covers is held and gets its full time again when the prompt ends, because a failed save's
  reason must stay readable (accessibility first). App calls exactly one of `BuildQuitPrompt` and `BuildNotice` per HUD
  frame, which the hold relies on (stated in `hud.hpp`).
- No test-only `Bindings` constructor: the named-pad and empty-slot fallbacks of `SlotControls` can't be reached with the
  default bindings, so rebinding adds its table constructor and those cases.
- The strings fuzz seed was stale before this area and is refreshed from the shipped file.
- Each task's reviews and fixes: Minors included; release builds of linux-gcc and windows-msvc passed after every wave.
  The windows-msvc round trip of the float settings (0.1, 0.35 bit-exact through yaml-cpp) is proven by `check`'s
  windows-msvc test run.

## Outcome: R5b (implemented)

R5b's plan (`docs/superpowers/plans/2026-12-01-review-r5b-low-game-bugs.md`, seven tasks in three waves) is built.

- **A month due on a scene-change tick is asked for again after the change** (CORE-SIM-01): `RunTick` clears the
  calendar request before it starts the change, so the step neither runs on the change tick nor is published as a
  transition; the month is still due when the scene returns, and none is lost (the world clock is frozen while it is due).
- **A route ends with the cultivator it belongs to** (GAME-HOST-B-01): when the cultivator dies, `Host::Tick` also drops
  the route and restarts the drawn shift, so a later calendar step, save and load see no route without a player. The test
  ticks through `combat.dyingTicks`, as one tick is not enough.
- **A walk-to goes round the world portal and never through it** (GAME-HOST-A-02): `core::FindShortestRoute` takes an
  optional `avoid` tile, which no step and no diagonal corner may touch unless it is the start or the target;
  `Host::WalkTo` avoids the portal's tile through `core::FindShortestRouteAround`, which goes over it only when no other
  way leads there, and searches again without the avoid only when the avoided tile turned the first search back. The
  portal is entered only on a tick with held movement or a dash, while the world is not paused: a route (walked, held by
  the pause, or ended by a click on the tile it stands on) never enters the arena, wherever it leaves the foot.
- **Beyond the plan, from the reviews**: `CheckScenes` refuses a map whose portal's step area holds its own tile's
  centre. A step through from inside the step area (held movement from where a route or a month step's jump stood the
  cultivator) brings it back to that centre, beside the portal, not to the start city (the user, 2026-12-01). Both are
  rules the procedural generator must respect.
- **Arena NPCs keep off the showcase seals** (GAME-SCENES-02): a test checks that no wandering NPC, drawn (its body and
  shadow) anywhere in its wander box, reaches any seal as drawn over time (washes, upright planes, satellites and light;
  the portal's included). Three of the six `ACTIVE_CELLS` broke it, so the set is `{C+1, C+6, 2C+6, 1, C, 6}`
  (`arena_layout.cpp`): the clear cells left are few, so the NPCs of cells C and 2C+6 walk over the red wisps and the
  blighted treant, props rather than seals. `WanderArea` is the wander box the test reads; `DecideActive` still computes
  its own, and a test ties the two.
- **`CellAt` checks its float-to-integer conversion** (GAME-TRAVEL-NPCS-05): the row is clamped in f64 to
  `LAST_CELL_ROW` before it is converted, so a far point lands in the last row, not on an overflowed one, and both
  coordinates are clamped with `fmin` and `fmax`, so one that is not a number lands in the last column or row, as
  `WorldMap::TileAt` puts it. Audit 11's most-days-away journal clamp (255) has its own test.
- **A leg whose ticks would overflow is not made** (X-CPP-SAFETY-03, audit 13): `core::MakeTileLeg` returns no leg when
  an arrive tick would not fit 32 bits (summed in u64), as `core::MakePacedLeg` does. `core::Visit` then returns no
  journey, `core::Rebuild` a journey without parts (so a load refuses the plan), and an NPC whose visit can't be timed
  stays home that month. The map itself is never refused for its pace: a bound on the longest conceivable route refused
  the routing benchmark's scale-50 synthetic map (637,661 tiles), so the check is per leg (the user, 2026-12-01).

Rulings made while building it:

- The paused-route extension and the `WalkTo` fallback came from the walk-to task's reviews and each cost a test; the
  `CheckScenes` rule costs a test and one more refusal. The final review made the portal's rule the held step or dash
  itself, as the route gate left a click on the tile it stands on, or the pause, able to enter.
- A click can't take the cultivator through the world portal now; only held movement and dashes enter it. Mouse-only
  entry to the arena waits for the middle-mouse radial wheel or a later portal action (backlog).
- Each task's reviews and fixes: Minors included; release builds of linux-gcc and windows-msvc passed after each wave.

## The findings and their areas

Every medium finding, with the area that closes it. Each area's pull request updates its rows' Closing column.

| Finding | Area | Closing |
|---|---|---|
| APP-INPUT-UI-01 | R10 | |
| APP-MAIN-01 | R3 | fixed (the runtime dialog; Outcome: R3) |
| CORE-INFRA-01 | R3 | fixed |
| CORE-PERSIST-01 | R4 | fixed (synced writes and a backup; Outcome: R4) |
| CORE-WORLD-01 | S | |
| CORE-WORLD-02 | S | |
| DATA-COMBAT-01 | R5 | fixed (one ranged f32 reader; Outcome: R5) |
| DATA-YAML-CORE-01 | R8 | fixed (every setting written and read back; Outcome: R8) |
| DESIGN-DOCS-01 | R12 | |
| DESIGN-DOCS-02 | R1 | amended |
| DESIGN-DOCS-03 | R12 | |
| DESIGN-DOCS-04 | R4 | fixed (0002 §7.6) |
| DESIGN-DOCS-05 | R4 | fixed (0002 §7.6) |
| DESIGN-DOCS-06 | R3 | fixed |
| GAME-COMBAT-01 | R5 | fixed (a lance's use ends on the portal tick; Outcome: R5) |
| GAME-HOST-A-01 | R5 | fixed (walking clamped to the map, a load refuses an off-map place; Outcome: R5) |
| GAP1-CLOCK-DISCIPLINE-PAUSE-01 | R7 | fixed (the logic's pause stops the whole simulation; Outcome: the pause design) |
| GAP1-CLOCK-DISCIPLINE-PAUSE-02 | R7 | fixed (a paused game draws and uploads only on change; Outcome: the pause design) |
| GAP1-LOGGING-AND-COMMENT-RULE-CONFORMANCE-01 | R4 | fixed (one WARNING naming the check) |
| GAP1-LOGGING-AND-COMMENT-RULE-CONFORMANCE-02 | R3 | fixed (the start-up banner) |
| GAP1-SCENE-TRANSITION-FLOW-01 | R6 | fixed (a publish sequence keys the upload; Outcome: R6) |
| GAP1-SWEEP-UP-BACKLOG-VS-CODE-01 | R12 | |
| GAP1-SWEEP-UP-BACKLOG-VS-CODE-02 | R12 | |
| GAP1-THIRD-PARTY-LIBRARY-USAGE-01 | R11 | fixed (measured by the A/B; Outcome: R11) |
| GAP1-THIRD-PARTY-LIBRARY-USAGE-02 | R13 | |
| GAP2-COORDINATE-SPACES-AND-PICKING-01 | R10 | |
| GAP2-COORDINATE-SPACES-AND-PICKING-02 | R10 | |
| GAP2-MEMORY-BUDGET-VS-0002-S13-01 | R13 | |
| GAP2-MEMORY-BUDGET-VS-0002-S13-02 | R13 | |
| GAP2-REPO-CONFIG-FILES-01 | R11 | fixed (gcc's undefined builds, not clang's; Outcome: R11) |
| GD-COMBAT-SYSTEMS-01 | D1 | |
| GD-COMBAT-SYSTEMS-02 | D3 | |
| GD-COMBAT-SYSTEMS-03 | D1 | |
| GD-COMBAT-SYSTEMS-04 | D1 | |
| GD-COMBAT-SYSTEMS-05 | D1 | |
| GD-COMBAT-SYSTEMS-06 | D1 | |
| GD-COMBAT-SYSTEMS-07 | R10 | |
| GD-COMBAT-SYSTEMS-08 | R10 | |
| GD-ROADMAP-SCOPE-01 | D1 | |
| GD-ROADMAP-SCOPE-02 | D1 | |
| GD-ROADMAP-SCOPE-03 | D4 | |
| GD-ROADMAP-SCOPE-04 | D2 | |
| GD-ROADMAP-SCOPE-05 | D5 | |
| GD-ROADMAP-SCOPE-06 | D4 | |
| GD-ROADMAP-SCOPE-07 | R1 | amended |
| GD-ROADMAP-SCOPE-08 | R3 | fixed (its silent exit; Outcome: R3) |
| GD-ROADMAP-SCOPE-09 | D1 | |
| GD-TOI-COVERAGE-01 | D1 | |
| GD-TOI-COVERAGE-02 | D1 | |
| GD-TOI-COVERAGE-03 | D1 | |
| GD-TOI-COVERAGE-04 | D1 | |
| GD-TOI-COVERAGE-05 | D1 | |
| GD-TOI-COVERAGE-06 | D3 | |
| GD-TOI-COVERAGE-07 | R5 | fixed (healing and a mismatched affliction refused; Outcome: R5) |
| GD-TOI-COVERAGE-08 | D3 | |
| GD-TOI-COVERAGE-09 | D4 | |
| GD-WORLD-SIM-01 | D2 | |
| GD-WORLD-SIM-02 | R4 | fixed (the base world hash; S1, Outcome: R4) |
| GD-WORLD-SIM-03 | D1 | |
| GD-WORLD-SIM-04 | S | |
| GFX-COMBAT-DRAW-01 | R6 | fixed (appear and fade stay in real seconds; Outcome: R6) |
| GFX-FEATURES-01 | R6 | fixed (one quad-index type, submitted with its frame; Outcome: R6) |
| GFX-RENDERER-01 | D2 | |
| GFX-WORLD-DRAW-01 | D2 | |
| PLATFORM-01 | R9 | |
| SPECS-ROADMAP-01 | D2 | |
| SPECS-ROADMAP-02 | D4 | |
| SPECS-ROADMAP-03 | R12 | |
| SPECS-ROADMAP-04 | D4 | |
| SPECS-ROADMAP-05 | D4 | |
| SPECS-ROADMAP-06 | D4 | |
| TESTS-CORE-01 | R11 | fixed |
| TESTS-GAME-01 | R11 | fixed |
| TESTS-GAME-02 | R11 | fixed |
| TESTS-GAME-03 | R4 | fixed (every refusal asserts its reason) |
| TESTS-GAME-04 | R4 | fixed (the seeds are loaded by a test) |
| X-ACCESSIBILITY-01 | R8 | fixed (held input released on a pad's removal and on focus loss; Outcome: R8) |
| X-ACCESSIBILITY-02 | R10 | |
| X-ACCESSIBILITY-03 | R8 | fixed (a second Escape or Start within 3 seconds quits; Outcome: R8) |
| X-ACCESSIBILITY-04 | R7 | fixed (the pause works in the arena, by P, Back or a click; Outcome: the pause design) |
| X-ACCESSIBILITY-05 | R8 | fixed (every setting written and read back; Outcome: R8) |
| X-ARCHITECTURE-01 | D3 | |
| X-ARCHITECTURE-02 | D2 | |
| X-ARCHITECTURE-03 | S | |
| X-ARCHITECTURE-04 | D2 | |
| X-ARCHITECTURE-05 | D3 | |
| X-ARCHITECTURE-06 | D3 | |
| X-ARCHITECTURE-07 | D3 | |
| X-ARCHITECTURE-08 | R1 | amended |
| X-CPP-SAFETY-01 | R2 | fixed |
| X-CPP-SAFETY-02 | R2 | fixed |
| X-DETERMINISM-01 | R4 | fixed (the base world hash; Outcome: R4) |
| X-PERFORMANCE-01 | S | |
| X-PERFORMANCE-02 | D2 | |
| X-PERFORMANCE-03 | D2 | |
| X-PERFORMANCE-04 | S | |
| X-RESILIENCE-01 | R3 | fixed |
| X-RESILIENCE-02 | R3 | fixed |
| X-RESILIENCE-03 | R3 | fixed (no device rebuild; Outcome: R3) |
| X-RESILIENCE-04 | R3 | fixed |
| X-RESILIENCE-05 | R4 | fixed (synced writes and a backup; Outcome: R4) |
| X-RESILIENCE-06 | R4 | fixed (the HUD notice) |
| X-TEXT-L10N-01 | R11 | fixed |
| X-TEXT-L10N-02 | R2 | fixed |
| X-TEXT-L10N-03 | R8 | fixed (each control named from its binding and device; Outcome: R8) |
| X-UNTRUSTED-INPUT-01 | R2 | fixed |
| X-UNTRUSTED-INPUT-02 | R2 | fixed |

### The low findings added by the user

| Finding | Area | Closing |
|---|---|---|
| APP-MAIN-02 | R3 | fixed |
| CORE-PERSIST-03 | R4 | fixed (the layout fingerprints) |
| CORE-PERSIST-04 | R4 | fixed (bounded replay ticks) |
| X-DETERMINISM-02 | R4 | fixed (a replay names its build) |
| X-UNTRUSTED-INPUT-03 | R4 | fixed (counts bounded before allocating) |
| X-UNTRUSTED-INPUT-04 | R4 | fixed (journeys checked before rebuilding) |
| CORE-SIM-01 | R5b | fixed (a month's step waits for the scene change's end; Outcome: R5b) |
| GAME-HOST-A-02 | R5b | fixed (a route goes round the portal; Outcome: R5b) |
| GAME-HOST-B-01 | R5b | fixed (a route ends with its cultivator; Outcome: R5b) |
| GAME-SCENES-02 | R5b | fixed (three of six arena cells moved off the seals as drawn; Outcome: R5b) |
| GAME-TRAVEL-NPCS-05 | R5b | fixed (the row clamped in f64; Outcome: R5b) |
| X-CPP-SAFETY-03 | R5b | fixed (a leg whose ticks would overflow is not made; Outcome: R5b) |
| GFX-TEXT-01 | R6 | fixed (text with a NUL or bad UTF-8 refused; Outcome: R6) |
| X-UNTRUSTED-INPUT-05 | R6 | fixed (page geometry refused before any size; Outcome: R6) |
| DATA-YAML-CORE-08 | R8 | fixed (settings replaced through a temporary file; Outcome: R8) |

### Backlog items folded into the areas

Added by the user, 2026-11-26: open items of the project's sweep-up backlog (the project memory) that fit an area's files
go into that area's plan; the rest wait for the backlog sweep (step 9). An item marked "already" is a finding the area
closes anyway.

| Backlog item | Area |
|---|---|
| Audit 1: quad-index uploads flagged done when recorded | R6, already (GFX-FEATURES-01) |
| Audit 2: a malformed replay's claimed tick count reserves gigabytes (`ReadTicks`) | R4, with the amplification bounds |
| Audit 3: `check --sanitizers` reports "every supported sanitizer" though Linux skips windows-msvc's ASan | R11 |
| Audit 4: keyboard and gamepad casts aim at the mouse cursor | R10, already (the aim model) |
| Audit 5: the held camera pan ignores focus | R8, with the focus-loss release; fixed (Outcome: R8) |
| Audit 6: `creatures.yaml`'s `walk_speed` is read unranged | R5, through DATA-COMBAT-01's shared ranged reader |
| Audit 7: scene loading creates a transfer buffer and submit per sprite | R13 |
| Audit 9: `reference` flags committed pictures with no case only under `--update` | R11 |
| Audit 11: the travel journal's upper day clamp has no test | R5b, done (Outcome: R5b) |
| Audit 12: paused frames still animate and re-upload | R7, already; done (Outcome: the pause design) |
| Audit 13: a leg's arrive ticks only asserted to fit u32 | R5b, already (X-CPP-SAFETY-03), done (Outcome: R5b) |
| Audit 15: the sight radius doesn't follow a `creatures.yaml` reload | R5 |
| Cast queued behind the dash | R10, with decision 3's cast buffer |
| Seal sprites checked only against the manifest, not the scene's list | R5 |
| YAML alias amplification in unknown-key warnings | R5 |
| `core/journey.hpp` includes `core/calendar.hpp` only its .cpp needs | R5b, already gone before the branch |
| Split `renderer.cpp`'s world-map upload block into its own file | R6 |
| A stopped build leaves 0-byte binaries XMake treats as up to date | R11 |
| `reference_tests.cpp`'s `RendererFor` parses the manifest up to four times | R11 |
| Reference drift guard: pictures drift within tolerance unnoticed | R11, with audit 9 |
| `measure` counts `SubmitFrame`'s GPU wait as main-thread work | R13 |
| The main-thread hitch after a month step (a measured spike first) | R13 |
| Localisation to industry practice | D3, with the data-driven sweep, before chunk 6 |
