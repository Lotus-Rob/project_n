# R5b: Low game bugs Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** A month due on the tick that changes the scene waits for the world instead of running across the change; a cultivator's death ends its route; a walk-to never throws the cultivator through the world portal; the arena's NPCs keep off the showcase seals; `CellAt` and a leg's arrive ticks can't overflow; the journal's upper day clamp is tested.

**Architecture:** One task per bug, each test-first. `core::Logic` drops a calendar step asked for on a tick that starts a scene change (the simulation, still due, asks again). `Host` resets the route where it forgets the player. `core::FindShortestRoute` gains a tile to avoid, which `Host::WalkTo` sets to the running scene's portal tile, and a route-driven move never steps through. `game::WanderArea` names the box an NPC wanders in, so the showcase test can hold the arena's NPCs off the seals. `CellAt` clamps its row. `core::WorldMap::Build` refuses a profile whose pace could overflow a leg's arrive ticks.

**Tech Stack:** C++23, EnTT, doctest.

**Status:** approved 2026-12-01 as written (the route-driven portal guard included), subagent-driven.

**Spec:** `docs/superpowers/specs/2026-11-25-review-mediums-design.md`, area **R5b. Low game bugs the review puts first** (full; plan only; one task per bug, test-first), and its rows in "Backlog items folded into the areas" (audit 11, audit 13, the `core/journey.hpp` include). Findings, all in `docs/reviews/2026-11-25-full-codebase-review/`: CORE-SIM-01 (`core-sim.md`), GAME-HOST-B-01 (`game-host-b.md`), GAME-HOST-A-02 (`game-host-a.md`), GAME-SCENES-02 (`game-scenes.md`), GAME-TRAVEL-NPCS-05 (`game-travel-npcs.md`), X-CPP-SAFETY-03 (`x-cpp-safety.md`).

## History

- R5 (PR #67) clamped held walking and the world portal to the map, made a load refuse an off-map place (`Refused::PlayerOffMap`), and made `game::CheckScenes` refuse a map whose portal's step area holds a place. X-CPP-SAFETY-03 follows the same pattern: refuse the map up front. R6 (PR #66) only added `Snapshot::sequence` to `logic.cpp`. R7 (pause, `review-r7`) rebases on this branch, because both touch the tick.
- CORE-SIM-01: the step can't run in the arena because of the fix. The arena's scratch world starts with its calendar at the start (`Host::BuildScratch`, `host.cpp:1018`), and the world clock runs only on the world map (`clockRuns`, `host.cpp:1085`). So `Host::MonthDue()` is false in the arena and true again when the world map returns. The bug was that `Calendar::Requested` survived `StartChange`, so the change's snapshots carried `transition`, which drops the main thread to 20 frames a second while loading. The step then ran on the arena's scratch world.
- GAME-HOST-A-02: the user decided on 2026-12-01 that a route goes round the portal. The portal's tile is impassable to the cultivator's routes unless the route starts or ends on it. Two straight runs between tile centres touch that tile: a route that starts on it (the cultivator comes back from the arena just short of the portal, `mapPlace`) and a route that ends on it. Either can still clip the 48-unit step area, so the plan also never counts the portal for a route-driven move. Held movement and dashes enter it as before.
- GAME-SCENES-02: `core::Seal::size` is the seal's outer radius (`core/seal.hpp:46`). A seal's ground disc is therefore `size` across each way from its point by `size × SEAL_VIEW_RATIO` deep. An NPC wanders within its cell centre ± `WANDER_SPAN × CELL_SIZE / 2` (±102.4). Of today's `ACTIVE_CELLS`, (4,1) reaches `showcase_small_3`, (2,3) reaches `showcase_grand` and (3,3) reaches `showcase_tiers`; (1,1), (6,1) and (5,3) clear every seal. The cells (2,0), (4,0) and (6,0) clear every seal, the portal, and every prop's foot. (4,0) misses `showcase_small_1` by 6 units.
- X-CPP-SAFETY-03 is backlog item 13 (audit 13): "unreachable with the shipped map … fix is to bound it where the map is built". The spec says "the map is refused first". A step costs at most `MAX_WALK_COST × 7/5` = 1,400, and a route visits each tile at most once. At the shipped pace of 16, the largest map is 191,739 tiles (about 437 × 437). At the highest pace, 65,535, it is 47 tiles.
- The `core/journey.hpp` include item is already done: the header no longer includes `core/calendar.hpp` (only `journey.cpp` does). It closes with no change.
- Audit 11: `EntryOf` (`travel.cpp:28`) clamps `daysAway` to `MOST_DAYS_AWAY` (255). Only the clamp below zero is tested (`travel_tests.cpp:134`).
- Nothing here was tried and rejected before. R5 ruled that terrain is walkable over, so the portal is the only thing a route avoids.

## Global Constraints

- Bugs in `src/` are fixed test-first: each task's failing test is committed with its fix. The test fails because of the bug, not because a symbol is missing.
- No compatibility before 1.0: replays, saves and hashes may change; no migration.
- Simulation code stays deterministic. `DecideActive`'s wander formula is unchanged.
- Hot paths compute only what is used. The portal check in route finding is one compare per neighbour, on a click.
- Code comments say why and never cite the review, spec or plan. Tests follow `tests/AGENTS.md` (~20 samples, no sweeps).
- Gates: a round runs `pixi run project_n test --suite <s> [--test <t>]`. A task ends with `pixi run project_n test` and `pixi run project_n lint --range <task base>..HEAD`. After each wave lands, the controller builds `pixi run project_n build --preset linux-gcc --mode release` and `--preset windows-msvc --mode release` in the main checkout.

## Review Focus

1. The cultivator steps onto the world portal on the very tick a month ends. In the arena no step runs and the world's `months` is unchanged. Back on the world map, the step runs once and `months` rises by 1. Task 1 (host case).
2. A walk-to on the portal's own tile, clicked near its centre. The route ends at the tile centre and the cultivator stays on the world map. Task 3.
3. The cultivator comes back from the arena (standing just short of the portal, in its tile) and walks to a tile on the far side, across the step area. It never re-enters the arena. Task 3.
4. The stress arena shares the arena's layout. Its NPCs are held off its seals by the same test. Task 5.
5. A map exactly at the pace bound builds, and one tile more is refused. The refusal names the profile and the tile count. Task 6.

## Waves

| Wave | Tasks | Needs |
|---|---|---|
| 1 | 1, 2, 4, 6 | main. Tasks 1 and 2 both add cases to `tests/unit/game/host_tests.cpp` (the second to pass review rebases) |
| 2 | 3, 5 | Task 2 for 3 (`host.cpp`'s `Tick`); Task 4 for 5 (`npcs.hpp`, `npcs.cpp`) |
| 3 | 7 | every task (docs) |

---

### Task 1: a month due on a scene-change tick waits for the world

implementer: sonnet · review: full

**Files:**
- Modify: `src/core/logic.cpp:143-146` (`RunTick`'s scene request), `src/core/logic.hpp:165` (the calendar bullet of `RunBurst`'s doc)
- Test: `tests/unit/core/logic_tests.cpp`, `tests/unit/game/host_tests.cpp`

**Interfaces:**
- Produces: no new symbol. `Logic`'s contract: a tick that starts a scene change leaves `m_calendar` at `Calendar::None`.

- [ ] **Step 1: Write the failing tests**

`logic_tests.cpp`, `TEST_CASE("a month due on the tick that changes the scene is asked for again after the change")`:
- Set up a `Rig` with `simulation.dueAfter = 1`. Send `CycleScene`, then run `asked = rig.Burst(3).snapshot`.
- `CHECK(asked.wallTick == 1)` and `CHECK_FALSE(asked.transition)`.
- Drive the change with `rig.Answer(snapshot)` and `rig.Burst(3)`, bounded to 8 bursts (`REQUIRE` it ends), until `snapshot.sceneChange.stage == core::SceneStage::Running` and `snapshot.scene == OTHER_SCENE`. Every snapshot on the way `CHECK_FALSE(transition)`, and `rig.simulation.steps` stays empty.
- The next `rig.Burst(3)` runs one tick in the new scene and publishes `transition`. The burst after it runs the step: `rig.simulation.steps.size() == 1`.

`host_tests.cpp`, `TEST_CASE("a month due when the cultivator leaves the world map waits there for its return")`:
- On a world-map host whose world clock is at a month's last tick, so `MonthDue()` is true, tick a `CycleScene` and enter the next scene (the arena).
- `CHECK_FALSE(host.MonthDue())` and the world's `Months()` is unchanged.
- Cycle back to the world map: `CHECK(host.MonthDue())`.
- This case pins the premise. It may pass before the fix. Say so in the report.

- [ ] **Step 2: Run** `pixi run project_n test --suite core_tests --test logic`. Expected: FAIL. `asked.transition` is true, and the step runs on the first tick after the change.

- [ ] **Step 3: Implement.** In `RunTick`, before `StartChange(*requested)`, set `m_calendar = Calendar::None`. The comment says why: the simulation is still due (`MonthDue()`), so the scene that made it due asks again when it next runs. An AdvanceCalendar press can't reach this line, because it freezes the tick and a frozen tick asks for no scene. Amend the `logic.hpp` bullet: "…unless the same tick starts a scene change: the step is dropped, and the simulation, still due, asks again on its next running tick."

- [ ] **Step 4: Run** `--suite core_tests --test logic` and `--suite game_tests --test host`. Expected: PASS, and the existing calendar cases (`logic_tests.cpp:426-490`) still pass.

- [ ] **Step 5: Commit** `fix(core): keep a month's step out of the scene change that ends it`

---

### Task 2: the cultivator's death ends its route

implementer: sonnet · review: full

**Files:**
- Modify: `src/game/host.cpp:1125-1128` (`Tick`, where `m_player` is cleared)
- Test: `tests/unit/game/host_tests.cpp`

**Interfaces:**
- Produces: the invariant "a held route implies a player". `AdvanceCalendar`'s `if (m_route)` block relies on it, so it stays unguarded.

- [ ] **Step 1: Write the failing test** `TEST_CASE("a cultivator that dies on its route ends the route, and the game saves and loads")`:
- Build `TravelWorldOf({}, true)`. `WalkTo` a tile several tiles away, then run one tick so the route is held.
- `host.Damage(player, <more than its health>, tick)`, then run one more tick. `REQUIRE(host.Player() == core::StableId{})`.
- `REQUIRE_FALSE(host.PlayerRoute().has_value())`. Use REQUIRE so the test stops before the old code's `PlayerBody()` on a missing entity.
- `host.AdvanceCalendar(...)` runs.
- A save then loads back, through the save/load round-trip helper the file already uses.

- [ ] **Step 2: Run** `pixi run project_n test --suite game_tests --test host`. Expected: FAIL at the `PlayerRoute()` REQUIRE.

- [ ] **Step 3: Implement.** Where `Tick` clears `m_player`, also `m_route.reset()` and `RestartDrawnShift()`, as the scene build does (`host.cpp:1032-1034`).

- [ ] **Step 4: Run** `--suite game_tests --test host`. Expected: PASS.

- [ ] **Step 5: Commit** `fix(game): end the route with the cultivator it belongs to`

---

### Task 3: a walk-to goes round the portal and never steps through it

implementer: opus · review: full

**Files:**
- Modify: `src/core/paths.hpp:78-85`, `src/core/paths.cpp:196` (`FindShortestRoute`)
- Modify: `src/game/host.cpp` (`WalkTo` at `:1203`; `Move`; `Tick` at `:1086-1097`), `src/game/host.hpp` (`Move`'s declaration, and the WalkTo action's doc at `:190`)
- Test: `tests/unit/core/paths_tests.cpp`, `tests/unit/game/host_tests.cpp`

**Interfaces:**
- Produces: `[[nodiscard]] std::vector<u32> core::FindShortestRoute(const WorldMap& map, u32 from, u32 target, std::optional<u32> avoid = std::nullopt);`. `avoid` is treated as an impassable tile, for both the step and the diagonal-corner rule, unless it is `from` or `target`. Its doc says so.
- Produces: `bool Host::Move(core::Vec2 move, u64 worldTick, u64 tick)`, `[[nodiscard]]`. It returns whether a held route moved the cultivator this tick.

- [ ] **Step 1: Write the failing tests**

`paths_tests.cpp`, `TEST_CASE("a shortest route keeps off the tile it avoids, unless it starts or ends there")`, on the existing test map at `:121`:
- The route 0→8 avoiding a middle tile of the straight route doesn't contain that tile and runs from 0 to 8. Its exact tiles are worked out by hand under the corner rule and written as a literal vector.
- `avoid == 0` gives the unavoided route.
- `avoid == 8` gives the unavoided route.

`host_tests.cpp`, `TEST_CASE("a walk-to whose shortest line crosses the portal walks round it on the world map")`:
- On a world-map host with its portal, pick a start foot and a target tile for which `core::FindShortestRoute(map, from, target)` without `avoid` contains the portal's tile. `REQUIRE` it.
- `WalkTo` the target and tick to the route's `EndTick` + 1, a bounded loop.
- Every tick the scene stays the world map: no scene is `Requested()`.
- `PlayerRoute()`'s tiles never held the portal's tile, and the foot ends at the target's centre.
- If `TravelWorldOf`'s map has no room round its portal, use `test::ShippedData()`'s world.

`host_tests.cpp`, `TEST_CASE("a walk-to from beside the portal never steps through it")`:
- Place the foot in the portal's tile, just outside the step area on one side, as a return from the arena leaves it (`mapPlace`).
- Walk to a tile on the far side, where the first straight run from the foot crosses the step area. `REQUIRE` that crossing as a precondition, using `game::InStepArea` on the run's nearest point.
- Tick to arrival. The scene stays the world map throughout.

`host_tests.cpp`, `TEST_CASE("a walk-to onto the portal's own tile stops at its centre on the world map")`: the target is the portal's tile, and the cultivator arrives at its centre without leaving.

- [ ] **Step 2: Run** `--suite core_tests --test paths` (fails to compile without the parameter: add the parameter as a no-op first, then see the avoid case FAIL) and `--suite game_tests --test host`. Expected: FAIL. The cultivator leaves for the arena.

- [ ] **Step 3: Implement.**
- `FindShortestRoute` skips `avoid`, where it is neither `from` nor `target`, in both its neighbour step and its corner check.
- `WalkTo` passes `Portal().transform([&map](core::Vec2 portal) { return map.TileAt(portal); })`.
- `Move` returns true when `FollowRoute` ran.
- `Tick` keeps `const bool routed = !dashing && Move(...)` and checks `OnPortal()` only when `!routed`. The comment says why: a route's straight runs from or onto the portal's tile may clip the step area, and only held movement and dashes enter it.
- Update `paths.hpp`'s and `host.hpp`'s docs.

- [ ] **Step 4: Run** both suites. Expected: PASS. The existing portal cases (`host_tests.cpp:1198-1294`, held movement and dashes) still enter.

- [ ] **Step 5: Commit** `fix(game): walk a route round the world portal, never through it`

---

### Task 4: `CellAt` clamps its row, and the journal's day clamp is tested

implementer: sonnet · review: full

**Files:**
- Modify: `src/game/npcs.hpp:37-50` (a row limit and `CellAt`'s doc), `src/game/npcs.cpp:131-135`
- Test: `tests/unit/game/npcs_tests.cpp`, `tests/unit/game/travel_tests.cpp`

**Interfaces:**
- Produces: `inline constexpr u32 LAST_CELL_ROW = (std::numeric_limits<u32>::max() / MAP_COLUMNS) - 1;`, documented as "the grid's last row, so every cell's index fits in 32 bits". `CellAt` keeps its signature. A point off any edge of the grid counts in the nearest edge cell.

- [ ] **Step 1: Write the tests**

`npcs_tests.cpp`, `TEST_CASE("a point off the grid's edges counts in its nearest edge cell")`. Each sample carries its own CAPTURE:
- `CellAt({ .x = 0.0F, .y = 1e30F }) == LAST_CELL_ROW * MAP_COLUMNS`
- `CellAt({ .x = 1e30F, .y = 1e30F }) == (LAST_CELL_ROW * MAP_COLUMNS) + MAP_COLUMNS - 1`
- `CellAt({ .x = -1e30F, .y = -1e30F }) == 0`
- `CellAt({ .x = -5.0F, .y = -5.0F }) == 0`
- `CellAt({ .x = 2.5F * CELL_SIZE, .y = 3.5F * CELL_SIZE }) == (3 * MAP_COLUMNS) + 2`

`travel_tests.cpp`, `TEST_CASE("a journey away longer than a journal counts is written as the most days away")`: a hand-built journey whose stay ends 300 days after its departure finishes with `daysAway == 255`. This test pins the existing clamp, so it passes at once.

- [ ] **Step 2: Run** `--suite game_tests --test npcs`. Expected: FAIL on the `1e30` samples (an out-of-range float-to-integer conversion gives garbage cells).

- [ ] **Step 3: Implement.** In `CellAt`, clamp the row in `f64` to `[0, LAST_CELL_ROW]` before the cast; `f64` holds `LAST_CELL_ROW` exactly. Fix the doc's claim about the bottom edge.

- [ ] **Step 4: Run** `--suite game_tests --test npcs` and `--test travel`. Expected: PASS.

- [ ] **Step 5: Commit** `fix(game): clamp a far point's row to the NPC grid's last row`. Commit the journal test separately as `test(game): cover the journal's most days away`.

---

### Task 5: the arena's NPCs keep off the showcase seals

implementer: sonnet · review: full

**Files:**
- Modify: `src/game/npcs.hpp`, `src/game/npcs.cpp` (`WanderArea`), `src/game/scenes/arena_layout.cpp:64-67` (`ACTIVE_CELLS`), `src/game/scenes/arena.cpp:28` (the grand seal's comment, which stays true), `src/game/scenes/arena_layout.hpp:23-25` (`ARENA_PORTAL`'s doc: the test also holds the NPCs)
- Test: `tests/unit/app/showcase_tests.cpp`
- Pictures: `tests/reference/` (the arena's PNGs)

**Interfaces:**
- Consumes: Task 4's `npcs.hpp`.
- Produces: `[[nodiscard]] core::Rect game::WanderArea(u32 cell);`, documented as "the box `DecideActive` picks a wandering NPC of `cell`'s targets in: `CellCentre(cell)` ± `WANDER_SPAN × CELL_SIZE / 2`". It doesn't change `DecideActive`.

- [ ] **Step 1: Write the failing test** `TEST_CASE("the arena's wandering NPCs keep off every seal, the portal's included")`:
- For the arena and the stress arena, build the host as the first showcase case does and publish.
- For each entity in the `ACTIVE` domain with `Npc` and `Wander`, compute `WanderArea(npc.cell)`. It must not overlap any published seal's ground disc. The disc is a `Box` of `point ± (size, size × looks.viewRatio)`, written as a helper `DiscOf(const core::Seal&, f32 viewRatio)`.
- Report every overlap in the `INFO` text, as the first case does, then `CHECK(overlaps == 0)`.

- [ ] **Step 2: Run** `--suite app_tests --test showcase`. Expected: FAIL. Cells (4,1), (2,3) and (3,3) overlap `showcase_small_3`, `showcase_grand` and `showcase_tiers`.

- [ ] **Step 3: Implement.**
- Add `WanderArea`.
- Set `ACTIVE_CELLS` to `{ MAP_COLUMNS + 1, MAP_COLUMNS + 6, (3 * MAP_COLUMNS) + 5, 2, 4, 6 }`. This keeps the three cells that clear every seal and moves the other three to (2,0), (4,0) and (6,0), which clear every seal, the portal and every prop's foot.
- Keep the grand seal's "nothing stands on it" comment, which is now true. Update the `ARENA_PORTAL` doc.

- [ ] **Step 4: Run** `--suite app_tests --test showcase` and `--suite game_tests`. Expected: PASS.

- [ ] **Step 5: Update the reference pictures.**
- Run `pixi run project_n reference --update`.
- Look at the arena's new pictures (look-at-the-game skill): no NPC stands on a seal, and the top-row NPCs aren't cut off at the ground's top edge.
- If a top-row NPC is cut off, use (1,0) or (3,0) instead of its cell, provided its box clears the seals; rerun the test; report the swap.

- [ ] **Step 6: Commit** `fix(game): move the arena's NPCs off the showcase seals`, with the PNGs.

---

### Task 6: the map refuses a pace whose longest route overflows a leg

implementer: sonnet · review: full

**Files:**
- Modify: `src/core/world_map.hpp` (a `MOST_STEP_COST` constant), `src/core/world_map.cpp` (`Build`, after the default profile is added at `:596-598`), `src/core/journey.hpp:107` (`MakeTileLeg`'s doc: its ticks fit because `Build` bounds the pace)
- Test: `tests/unit/core/world_map_tests.cpp`

**Interfaces:**
- Produces: `inline constexpr u32 MOST_STEP_COST = MAX_WALK_COST * DIAGONAL_NUMERATOR / DIAGONAL_DENOMINATOR;`, documented as "the most an allowed step costs (StepCost())".
- Produces: `Build`'s refusal `"profile {index} ('{key}') takes {pace} ticks per cost: a route across the map's {tiles} tiles could take more ticks than a leg counts"`. The check is `u64{ tiles - 1 } * MOST_STEP_COST * ticksPerCost > std::numeric_limits<u32>::max()`, for every profile, the default `OnFoot` one included.

- [ ] **Step 1: Write the failing test** `TEST_CASE("Build refuses a pace whose longest route could overflow a leg's ticks")`, on a 48 × 1 map built from `ProfileSource()`'s kinds:
- pace 65,273 builds
- pace 65,274 is refused, and the refusal contains `"could take more ticks than a leg counts"` and `"48 tiles"`
- a 47 × 1 map at pace 65,535 builds

- [ ] **Step 2: Run** `--suite core_tests --test world_map`. Expected: FAIL. The 65,274 map builds.

- [ ] **Step 3: Implement** the check as `CheckPaces(const WorldMapSource&)`, beside `CheckProfiles`. Call it in `Build` after the default profile is added. `MakeTileLeg`'s `PN_ASSERT` stays, and its message names the bound.

- [ ] **Step 4: Run** `--suite core_tests` and `--suite data_tests`. Expected: PASS, and the shipped `world.yaml` still loads.

- [ ] **Step 5: Commit** `fix(core): refuse a map whose pace could overflow a leg's ticks`

---

### Task 7: docs

implementer: sonnet · review: light

**Files:**
- Modify: `docs/superpowers/specs/2026-11-25-review-mediums-design.md`:
  - R5b's paragraph ends **Implemented** (Outcome: R5b, below).
  - An "Outcome: R5b" section says what each finding became. It records the user's route-round-the-portal ruling and the route-driven-move guard, the drop-and-ask-again calendar rule, the six arena cells, and the pace bound's numbers (191,739 tiles at pace 16; 47 at 65,535).
  - The closing column of the fold-in tables for the six findings, audit 11, audit 13, and the `journey.hpp` include (already done; no change).
  - Step 6's Status stays open unless R7 and R8 are also marked done.

- [ ] **Step 1:** Write the above. `pixi run project_n doctor --docs` and `pixi run project_n lint --range <task base>..HEAD` pass.
- [ ] **Step 2: Commit** `docs(design): record R5b's outcome`

---

## After the merge

Drop audit 11, audit 13 (item 13) and the `core/journey.hpp` include item from the project memory's `sweep-up-backlog.md`.

## Open for the user

- With the route guard, a click can't take the cultivator through the world portal; only held movement and dashes enter it, as today. Mouse-only entry to the arena waits for the middle-mouse radial wheel or a later portal action (backlog).
