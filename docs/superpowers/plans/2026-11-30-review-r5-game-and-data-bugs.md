# R5: Game and data bugs Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** A lance cast on the portal tick ends its use cleanly, the cultivator can't walk off the world map nor load there, every number the data narrows to an f32 is range-checked, abilities refuse fields their kind never reads (healing on an attack, a mismatched affliction key, a seal on the bolt), and four backlog items in the same code close.

**Architecture:** Fixes in place, one per task, each test-first. One shared f32 reader in `src/data/internal/yaml.hpp` replaces the bare `static_cast<f32>` of the abilities, effects, seals and creatures readers. Abilities are validated by their `core::AbilityKind` against a table of the fields each kind reads. `Combat::EndUses` takes the tick and ends strikes and same-tick volleys too. `Host::Walk` clamps to the map's area on world-map scenes and `WorldFits` refuses an off-map place. `game::CheckScenes` also checks each scene's seals' sprites against its sprite list.

**Tech Stack:** C++23, yaml-cpp, EnTT, doctest.

**Status:** approved by the user (2026-11-30), every call as written.

**Spec:** `docs/superpowers/specs/2026-11-25-review-mediums-design.md`, area **R5. Game and data bugs** (full; plan only; one task per bug, test-first), and its rows in "Backlog items folded into the areas" (audit 6, audit 15, seal sprites against the scene's list, YAML alias amplification). Findings, all in `docs/reviews/2026-11-25-full-codebase-review/`: GAME-COMBAT-01; GAME-HOST-A-01 (+ GAME-HOST-B-05's map half, SPECS-BUILT-B-10 and GD-WORLD-SIM-06 noted below); GD-TOI-COVERAGE-07 (+ GAME-COMBAT-02, GAME-COMBAT-03, GD-COMBAT-SYSTEMS-12, -13, -14, GAME-COMBAT-04); DATA-COMBAT-01 (+ DATA-COMBAT-03, and DATA-COMBAT-02's duplicate refusal helper).

## History

- R4 (merged 2026-11-30, PR #64) added `game::Refused` within a `game::SaveSection`; `CheckWorld` (`src/game/host.cpp:~842`) already returns `Refuse(section, Refused::OffMap)` when `WorldFits()` (`:587`) fails, and the player sees it as "malformed" (`:1954`). `MapArea(map)` (`:598`) and `core::Contains` exist; `Host::WalkTo` already refuses a point off the map (`:1195`).
- Held walking over impassable ground is deliberate (the player-walk spec, `docs/superpowers/specs/2026-11-22-player-walk-and-camera-design.md`; GAME-HOST-B-05 and SPECS-BUILT-B-10 are rated "deliberate"); leaving the map was never decided (review README §6). So this branch clamps to the map and leaves terrain alone; GD-WORLD-SIM-06 (the map gives the player no decisions) belongs to the game-design brainstorm, D1.
- `Combat::Lance` (`src/game/combat.cpp:260`) only queues into `m_strikes`, which only `Strike()` drains; `Host::Tick` returns after `Leave()` on the portal (`host.cpp:~1091`) before `Strike`; `EndUses` (`combat.cpp:688`, `const`) ends only pending flights and afflictions; `Combat::Save` asserts `m_strikes.empty()` (`combat.hpp:283`), which `Logic::CheckReplay` reaches at `wall % 60 == 0` while recording. The existing test `"the step onto the portal ends the uses still open"` (`tests/unit/game/host_tests.cpp:1211`) covers a bolt only.
- `seals.cpp`'s `Fields::Read` (`:85-105`) is the one reader with both narrowing guards (too large for an f32; an open low bound narrowing to 0 or a denormal). `abilities.cpp` (`NonNegative` `:47`, `Motion` `:83-130`, `SealAt`'s size, `data.speed` `:370`, `rules.auraReach` `:554`) and `effects.cpp`'s `EffectFields::Read` (`:27-41`) cast bare. `creatures.yaml`'s numbers go through `game_data.cpp`'s own `Number()` (`node.as<f32>()`, finite only; `walk_speed` is already refused below `MIN_WALK_SPEED` unless 0, but has no cap). `RefuseAbilities` (`abilities.cpp:19`) duplicates `internal::RefusalAt`.
- Ability validation is by YAML block (`swords`, `speed`), while `combat.cpp` dispatches on `AbilityKind` (`Start` `:240`, `Launch` `:308`, `Lance` `:260`, the dash `:28`). `AfflictionOf` (`:100`) picks the slot from the element alone; nothing negates damage for `healing` but the arena's aura (`scenes/arena.cpp:90`).
- `game::CheckScenes` (`src/game/scenes.cpp:77`) is the precedent for the seals check: it refuses data whose creature sprites a scene with creatures doesn't load; `main.cpp:140` and the data reload (`app.cpp:552`) call it. `world_look.cpp:19-40` checks its sprites against the world scene's list. The portal seal (`PORTAL_SEAL`, `scene.hpp:51`) names no sprites today; the arena's showcases (`arena.cpp:43-54`) and `sword_formation` name runes and emblems, which only the arena loads.
- `NoteUnknownKeys` (`src/data/yaml.cpp:233`) adds a warning per occurrence, so an aliased map repeats its warnings (seals: up to 1,024 × 63); the other readers' tables are already capped (names, animations, glow results, world kinds and profiles).
- The sight radius is set only by a new game (`world_state.cpp:63`) and `Host::SetSightRadius` (harnesses); `Host::ApplyData` (`host.cpp:2032`) refreshes health, Qi and orbits on a reload.
- "No saving during combat" (the user, 2026-11-28) is D1's, not this branch's. Nothing here was tried and rejected before.

## Global Constraints

- Bugs in `src/` are fixed test-first: each task's failing test is committed with its fix.
- A refusal names the file and line: "`what` line N: ..." through `internal::RefusalAt`; an unknown key stays a warning, a known key the ability's kind never reads is refused.
- The shipped data (`assets/data/*.yaml`) loads unchanged except where a task says so; each YAML file's header comment says what its reader now accepts.
- Nothing here changes a save layout or a hashed value of the shipped data; no version bump.
- Code comments say why, never cite the review, spec or plan.
- Gates: a round runs `pixi run project_n test --suite <s> [--test <t>]`; a task ends with `pixi run project_n test` and `pixi run project_n lint --range <task base>..HEAD`; the controller builds `pixi run project_n build --preset linux-gcc --mode release` and `--preset windows-msvc --mode release` in the main checkout after each wave lands.
- R6 runs in parallel (`review-r6`) and doesn't touch `src/data/` readers named here or `src/game/`; if it adds a helper to `src/data/internal/yaml.hpp` for strings and names, the second branch to merge rebases.

## Review Focus

1. A lance cast on the tick the cultivator steps onto the portal while a replay records, at a wall tick that is a multiple of 60: no assertion, exactly one UseEnded. Task 4.
2. A debug hot reload of `abilities.yaml` that adds a field the ability's kind never reads (a `seal:` on `fire_bolt`): the reload is refused with the line, the old data stays. Task 3 (`ParseGameData` test).
3. Held movement into a corner of the world map (two edges at once): the foot stops at the corner and `previous` stays the last place on the map. Task 5.
4. A save written by an earlier build with the cultivator's place off the map: refused as `Refused::OffMap`, never loaded. Task 5.
5. The shipped data still loads after every new rule (abilities, effects, seals, creatures). Tasks 1, 2, 3 and 7 each keep their file's shipped-data test passing.

## Waves

| Wave | Tasks | Needs |
|---|---|---|
| 0 | prep commit (controller) | main |
| 1 | 1, 4, 5, 7 | prep; 4 and 5 both edit `host.cpp` in different functions (4: `Leave`'s one call; 5: `Walk`, `WorldFits`, `CheckWorld`), so the second to pass review rebases |
| 2 | 2, 3, 6, 8 | Task 1 (`internal::NarrowedF32` for 2 and 3; 3 and 1 share `abilities.cpp`, 8 and 1 share `yaml.cpp`); 6 after 5 (`host.cpp`) |
| 3 | 9 | every task (docs) |

**Prep commit** (`docs(design): record that macOS regenerates the same base world`; the controller writes it before wave 1): PR #64's `macos (release)` and `macos (address)` jobs ran `game_tests/save_exactness`, the committed save seeds' corpus test, and passed (CI run 46483859239, 134 of 134 tests). Add "macOS agrees" to the spec's Outcome: R4, S1 (`docs/superpowers/specs/2026-11-25-review-mediums-design.md:493-497`, replacing "macOS: read from the pull request's `macos` jobs, which run the corpus test"), and in `docs/design/0002-engine-architecture.md` §7.6 replace "(linux-clang, linux-gcc and windows-msvc; macOS is not yet measured)" with "(linux-clang, linux-gcc, windows-msvc and macos-clang)".

---

### Task 1: one ranged f32 reader for the data files

implementer: sonnet · review: full

**Files:**
- Modify: `src/data/internal/yaml.hpp`, `src/data/yaml.cpp`, `src/data/abilities.cpp`, `src/data/effects.cpp`, `src/data/seals.cpp`
- Test: `tests/unit/data/abilities_tests.cpp`, `tests/unit/data/effects_tests.cpp`, `tests/unit/data/seals_tests.cpp`

**Interfaces:**
- Produces, in `data::internal`:
  - `[[nodiscard]] std::expected<f32, core::Error> NarrowedF32(std::string_view what, const YAML::Node& map, std::string_view name, const char* key, f64 value, f64 scale = 1.0, bool lowOpen = false);`: `value` (already read and range-checked in the file's units) times `scale` as an f32, refused at `map[key]`'s line when its magnitude is above `std::numeric_limits<f32>::max()` ("`name`'s `key` is too large for an f32") or when it isn't 0 but narrows to 0 or a denormal ("`name`'s `key` is too small for an f32"); with `lowOpen`, 0 itself is refused the same way.
  - `[[nodiscard]] std::expected<f32, core::Error> TunedF32(std::string_view what, const YAML::Node& map, std::string_view name, const char* key, f32 fallback, const Range& range, f64 scale = 1.0);` and `RequiredF32(what, map, name, key, range, scale = 1.0)`: `TunedNumber()`/`RequiredNumber()` (the fallback given in the file's units as `fallback / scale`) then `NarrowedF32()`; an absent key returns `fallback` unchanged.
- `RefuseAbilities` goes; `abilities.cpp` refuses through `internal::RefusalAt("abilities", node, why)` (DATA-COMBAT-02's duplicate).

- [ ] **Step 1: Write the failing tests:**
  - abilities: `"an ability's number too large for an f32 is refused"` (`fire_bolt`'s `radius: 1e300`; `motion`'s `short_bend: 1e300`), `"an ability's number above 0 that an f32 holds as 0 is refused"` (`motion`'s `retarget_speed: 1e-50`, `short_bend: 1e-50`), `"a nonzero number that narrows to a denormal is refused"` (`radius: 1e-40`): each `CHECK_FALSE(parsed)` and the message contains `"line "` and the key.
  - effects: `"an effect's number too large for an f32 is refused"` (one of `trail`, `sword_scale`), `"an effect's size above 0 that an f32 holds as 0 is refused"` (`size: 1e-50`).
  - seals: `"a seal's lift that narrows to a denormal is refused"` (`lift: 1e-40`; DATA-COMBAT-03).
  - Each file's shipped-data case still passes (unchanged).
- [ ] **Step 2: Run** `pixi run project_n test --suite data_tests --test abilities` (and `effects`, `seals`): the new cases FAIL.
- [ ] **Step 3: Implement** the three functions in `yaml.cpp`; use them in `NonNegative`, `Motion`, `SealAt`'s size, `data.speed` (scale `1 / TICKS_PER_SECOND`), `rules.auraReach`, `EffectFields::Read(f32)` (its `scale`), and seals' `Fields::Read` for `f32` fields (its own guard goes). `EffectFields::Read(const char*, f64&, ...)` stays only if something calls it; otherwise delete it.
- [ ] **Step 4: Run** the three suites: PASS; then `pixi run project_n test` and `pixi run project_n lint --range <task base>..HEAD`.
- [ ] **Step 5: Commit** `fix(data): refuse numbers an f32 can't hold in abilities, effects and seals`.

Closes DATA-COMBAT-01, DATA-COMBAT-03; DATA-COMBAT-02's `RefuseAbilities` (the reader classes' merger stays for step 10).

### Task 2: creatures' numbers in range

implementer: sonnet · review: full

**Files:**
- Modify: `src/data/game_data.cpp`, `src/core/game_data.hpp`, `assets/data/creatures.yaml` (header comment only)
- Test: `tests/unit/data/game_data_tests.cpp`

**Interfaces:**
- Consumes: `internal::TunedF32`/`RequiredF32` (Task 1).
- Produces: `inline constexpr f32 MAX_WALK_SPEED = 64.0F;` in `core/game_data.hpp` beside `MIN_WALK_SPEED`, documented as the most world units a creature walks a tick (a quarter of a world-map tile, so a held step never skips a tile the fog and the clamp judge).

- [ ] **Step 1: Write the failing tests:** `"a walk_speed above the most is refused"` (`64.5`), `"the most walk_speed loads"` (`64`), `"a walk_speed too large for an f32 is refused"` (`1e300`), `"an orbit's negative radius or wobble is refused"` (`radius: -1`, `wobble: -1`), `"an orbit's speed may be negative"` (`-0.006` loads). Keep `"a walk_speed below the least is refused"` if it exists; add it with `0.005` if not.
- [ ] **Step 2: Run** `pixi run project_n test --suite data_tests --test game_data`: FAIL.
- [ ] **Step 3: Implement:** `Number()` goes; `walk_speed` is `RequiredF32` from 0 to `MAX_WALK_SPEED`, then the existing "neither 0 nor at least `MIN_WALK_SPEED`" check; orbit `radius` and `wobble` `RequiredF32` from 0; `speed` `RequiredF32` over every finite number (`Range{ .low = -max f64 }` or a named `ANY` range in `internal`). `creatures.yaml`'s line 9 comment says "0 (it doesn't walk) or 0.01 to 64".
- [ ] **Step 4: Run:** PASS; `pixi run project_n test`, `lint --range`.
- [ ] **Step 5: Commit** `fix(data): range-check the creatures' walk speed and orbit`.

Closes backlog audit 6.

### Task 3: abilities refuse fields their kind never reads

implementer: opus · review: full

**Files:**
- Modify: `src/data/abilities.cpp`, `assets/data/abilities.yaml` (header comment only)
- Test: `tests/unit/data/abilities_tests.cpp`, `tests/unit/data/game_data_tests.cpp` (one reload-shaped case)

**Interfaces:**
- Consumes: Task 1's readers.
- The fields each kind reads (from `combat.cpp`); every kind also takes `slot`, `cooldown`, `qi_cost`, `qi_gain`:

| Kind | Reads | Refused |
|---|---|---|
| `fire_bolt` | `damage`, `element`, `radius`, `speed` (required, above 0), `burn`/`poison`, `motion` | `swords`, `seal`, `distance`, `duration` |
| `poison_lance` | `damage`, `element`, `radius`, `burn`/`poison` | `speed`, `swords`, `motion`, `seal`, `distance`, `duration` |
| `dash` | `distance`, `duration` | `damage`, `element`, `radius`, `speed`, `burn`, `poison`, `swords`, `motion`, `seal` |
| `flying_swords` | `damage`, `element`, `radius`, `swords` (`count` at least 1), `motion`, `seal`, `burn`/`poison` | `speed`, `distance`, `duration` |

- Also refused: `element: healing` on any ability ("`name` hits enemies, so its element can't be healing": every kind that hits targets enemies, and nothing heals through combat); a `burn:` block unless the element is `burn`, a `poison:` block unless it is `poison` ("`name`'s burn needs the element burn"). The refusal for a field: "`name` has a `key`, which a `kind` never uses" at the key's line.
- `Ability()` takes the entry's `core::AbilityKind` (the `Read` loop already finds it); the "flies nothing" checks in `Flight()` and for `seal` become rows of this table.

- [ ] **Step 1: Write the failing tests** (about one per row and rule, ~12): `"a seal on the fire bolt is refused"`, `"swords on the fire bolt are refused"`, `"the fire bolt needs a speed above 0"`, `"a speed on the poison lance is refused"`, `"a motion on the poison lance is refused"`, `"damage on the dash is refused"`, `"an element on the dash is refused"`, `"a speed on the flying swords is refused"`, `"flying swords with a count of 0 are refused"`, `"a healing element is refused"` (on `fire_bolt` and `flying_swords`), `"a burn block on a poison ability is refused"`, `"a poison block on a damage ability is refused"`; each checks the message names the ability and the key, with `"line "`. Then `"the shipped abilities load"` stays green, and in `game_data_tests.cpp` `"game data with a seal on the fire bolt is refused"` through `ParseGameData` (what a reload calls).
- [ ] **Step 2: Run** `pixi run project_n test --suite data_tests --test abilities` and `--test game_data`: FAIL.
- [ ] **Step 3: Implement** the table as one `constexpr` array indexed by `AbilityKind` of the keys each kind reads, checked once per ability before its fields are read; then the element and affliction rules. Update `abilities.yaml`'s header: "element (damage, poison or burn: nothing heals through combat yet)", "burn or poison { ticks, damage }, matching the element", "seal (the flying swords)".
- [ ] **Step 4: Run:** PASS; `pixi run project_n test`, `lint --range`.
- [ ] **Step 5: Commit** `fix(data): refuse ability fields their kind never uses`.

Closes GD-TOI-COVERAGE-07, GAME-COMBAT-02, GAME-COMBAT-03, GD-COMBAT-SYSTEMS-12, GD-COMBAT-SYSTEMS-13, GD-COMBAT-SYSTEMS-14, GAME-COMBAT-04.

### Task 4: a lance cast on the portal tick ends its use

implementer: sonnet · review: full

**Files:**
- Modify: `src/game/combat.hpp`, `src/game/combat.cpp`, `src/game/host.cpp` (`Leave`'s call only)
- Test: `tests/unit/game/host_tests.cpp`, `tests/unit/game/combat_tests.cpp`

**Interfaces:**
- Produces: `void Combat::EndUses(const core::State& state, u64 tick, std::vector<core::Event>& events);` (no longer `const`): ends, each once, every pending flight's use, every flight cast on `tick` whose volley has no swords (`volley.startTick == tick && !Pending()`), every queued strike's use and every open affliction's; then clears `m_strikes`. Its doc says so.

- [ ] **Step 1: Write the failing tests:**
  - host: `"a lance cast on the step onto the portal ends its use with the step"`: as the existing `"the step onto the portal ends the uses still open"` (`host_tests.cpp:1211`), the cast on `Slot::Spender` at a fox's place on the stepping tick; `REQUIRE(events.size() == 1)`, its kind `UseEnded`, its use `game::CastUse(1, core::Slot::Spender)`; then `host.StateHash()` returns (in debug builds the old code asserts here).
  - combat: `"ending the uses ends a volley of no swords cast that tick"`: a `Combat` with a flying-swords ability of `count = 0` built in C++ (the parser refuses it after Task 3), cast at tick 5, `EndUses(state, 5, events)` gives one UseEnded with its use.
- [ ] **Step 2: Run** `pixi run project_n test --suite game_tests --test host` and `--test combat`: FAIL (debug: the assertion).
- [ ] **Step 3: Implement**; `Host::Leave` gains a `u64 tick` parameter; both callers in `Host::Tick` (`host.cpp:1079`, `:1094`) pass `counters.simulation`.
- [ ] **Step 4: Run:** PASS; `pixi run project_n test`, `lint --range`.
- [ ] **Step 5: Commit** `fix(game): end a lance's use cast on the step through the portal`.

Closes GAME-COMBAT-01.

### Task 5: the cultivator stays on the world map

implementer: sonnet · review: full

**Files:**
- Modify: `src/game/host.cpp` (`Walk`, `WorldFits`, `CheckWorld` if the body check sits there), `src/game/host.hpp` (`Refused::OffMap`'s comment)
- Test: `tests/unit/game/host_tests.cpp`, `tests/unit/game/save_tests.cpp`

**Interfaces:**
- `Host::Walk` on a scene whose traits show the world map clamps `body.current` into `MapArea(*m_data.world)` per axis, so `core::Contains(MapArea(map), foot)` holds after every step; other scenes unchanged. Ground the player can't walk to stays walkable by held movement (deliberate).
- `WorldFits` refuses a kept `mapPlace` that `core::Contains(MapArea(*map), place)` rejects; a world-map scene's saved player body outside the area is refused as `Refused::OffMap` too.

- [ ] **Step 1: Write the failing tests:** host: `"held movement stops at each edge of the world map"` (four cases from a foot one step inside each edge, held outwards for 10 ticks: the foot ends on the edge, `Contains` holds), `"held movement into a corner stops at the corner"`, `"held movement on the arena isn't clamped to the world map"`; save: `"a save with a place kept off the world map is refused"` and `"a save whose world-map scene has the player off the map is refused"` (each `Refused::OffMap` in `SaveSection::World`/the active section as `Host::Read` reports it), `"a place kept on the map's last row and column loads"`.
- [ ] **Step 2: Run** `pixi run project_n test --suite game_tests --test host` and `--test save`: FAIL.
- [ ] **Step 3: Implement.**
- [ ] **Step 4: Run:** PASS; `pixi run project_n test`, `lint --range`.
- [ ] **Step 5: Commit** `fix(game): keep the cultivator on the world map and refuse a save off it`.

Closes GAME-HOST-A-01 and GAME-HOST-B-05's map half; its terrain half and SPECS-BUILT-B-10 stand as deliberate (the player-walk spec); GD-WORLD-SIM-06 goes to D1.

### Task 6: the sight radius follows a creatures reload

implementer: sonnet · review: full

**Files:**
- Modify: `src/game/host.cpp` (`ApplyData`)
- Test: `tests/unit/game/host_tests.cpp`

- [ ] **Step 1: Write the failing test:** `"reloaded game data with another sight changes the sight radius"`: a host on the world scene with small world data, `SetData` with `cultivator.sight` changed from 3 to 5, `host.SightRadius() == 5`; and `"reloaded data leaves the sight radius alone on a world without a map"` (no world map: stays 0, as `WorldFits` requires).
- [ ] **Step 2: Run** `pixi run project_n test --suite game_tests --test host`: FAIL.
- [ ] **Step 3: Implement:** `ApplyData` sets `m_world.sightRadius` to `min(m_data.cultivator.sight, core::MAX_SIGHT)` when `m_data.world` is set, as health already follows a reload, and explores round the foot the next tick as any change does.
- [ ] **Step 4: Run:** PASS; `pixi run project_n test`, `lint --range`.
- [ ] **Step 5: Commit** `fix(game): apply a reloaded sight radius`.

Closes backlog audit 15.

### Task 7: a scene loads the sprites of the seals it raises

implementer: sonnet · review: full

**Files:**
- Modify: `src/game/scene.hpp` (`SceneTraits`), `src/game/scenes.hpp`, `src/game/scenes.cpp`, `src/game/scenes/arena.cpp`, `src/main.cpp`, `src/app/app.cpp` (the seals and game-data reloads)
- Test: `tests/unit/game/host_tests.cpp` (beside the `CheckScenes` cases at `:693-709`)

**Interfaces:**
- Produces: `SceneTraits::seals`, `std::span<const core::SealKey>`: the seals the scene raises of its own (the arena's showcases; empty elsewhere).
- Produces: `[[nodiscard]] std::expected<void, core::Error> CheckSeals(const core::Manifest& manifest, const core::GameData& data, const core::Seals& seals);` in `game`: for each scene, the seals it raises are its own (`traits.seals`), `PORTAL_SEAL` when it has a portal (`traits.portal` or `traits.portalFromMap`), and every ability's seal in `data.abilities` when it is a combat scene; each such seal's sprites (its flourishes' `sprites` and its scripts' glyph sets) must be in the scene's manifest sprite list, else "the scene S doesn't load X, which the seal N draws: add it to art/scenes.toml and run `./dev atlas`". A key with no look in `seals` is skipped (drawing skips it already).
- Callers: `main.cpp` after the seals load (start-up fails with the message, as `CheckScenes`'s does); `app.cpp` refuses reloaded seals that fail it ("the old seals stay") and reloaded game data that fails it with the current seals.

- [ ] **Step 1: Write the failing tests:** `"the shipped scenes load their seals' sprites"` (`TestManifest`, `ShippedData`, the shipped seals), `"a showcase seal drawing a sprite the arena doesn't load is refused"` (a seals table whose `showcase_grand` glyph set names a sprite outside the arena's list, e.g. `cloud_0`), `"an ability's seal drawing a sprite a combat scene doesn't load is refused"`, `"a portal seal drawing a sprite the stress scene doesn't load is refused"` (stress has a portal and no runes): each message names the scene, the sprite and the seal.
- [ ] **Step 2: Run** `pixi run project_n test --suite game_tests --test host`: FAIL.
- [ ] **Step 3: Implement.**
- [ ] **Step 4: Run:** PASS; `pixi run project_n test`, `lint --range`.
- [ ] **Step 5: Commit** `fix(game): refuse seals whose sprites a scene showing them doesn't load`.

Closes the backlog's "Seal sprites checked only against the manifest, not the scene's list".

### Task 8: unknown keys repeated through aliases warn once

implementer: sonnet · review: full

**Files:**
- Modify: `src/data/yaml.cpp`, `src/data/internal/yaml.hpp` (`NoteUnknownKeys`' doc)
- Test: `tests/unit/data/seals_tests.cpp` (aliases are most likely there), one case in `abilities_tests.cpp`

**Interfaces:**
- `NoteUnknownKeys` adds a warning for an unknown key at one place in the file once, however many aliases repeat that map (the key's `Mark()`, line and column, identifies the place), and stops adding at `MOST_WARNINGS = 100` warnings in the vector, adding one last line "`what`: more unknown keys; only the first 100 are listed".

- [ ] **Step 1: Write the failing tests:** `"an unknown key in an aliased seal warns once"` (an anchor `&a` map with one unknown key used by 3 seals through `*a`: one warning), `"two unknown keys at different places both warn"`, `"warnings stop at the most with one line saying so"` (101+ distinct unknown keys: 101 lines, the last the summary).
- [ ] **Step 2: Run** `pixi run project_n test --suite data_tests --test seals`: FAIL.
- [ ] **Step 3: Implement:** a scan of the warnings already added is bounded by the cap; no signature changes.
- [ ] **Step 4: Run:** PASS; `pixi run project_n test`, `lint --range`.
- [ ] **Step 5: Commit** `fix(data): warn once per unknown key however aliases repeat it`.

Closes the backlog's "YAML alias amplification in unknown-key warnings" (every other reader's table already has a cap).

### Task 9: docs

implementer: sonnet · review: light

**Files:**
- Modify: `docs/superpowers/specs/2026-11-25-review-mediums-design.md` (R5's paragraph **Implemented**, an **Outcome: R5** section after Outcome: R4, the Closing cells of the findings above), `src/game/AGENTS.md` or `assets/AGENTS.md` only if a rule they state changed (the abilities' per-kind fields, the seals check)

- [ ] **Step 1:** Outcome: R5: what each task changed in a line, the calls below as decided, `MAX_WALK_SPEED`'s value and why; Closing cells: "fixed" for each ID closed above, "ruled (deliberate: the player-walk spec)" for SPECS-BUILT-B-10 and GAME-HOST-B-05's terrain half, "decided: D1" for GD-WORLD-SIM-06. Order step 5's Status becomes `done` only if R6 is implemented on main when this branch rebases.
- [ ] **Step 2:** `pixi run project_n doctor --docs` passes.
- [ ] **Step 3: Commit** `docs(design): record what the game and data bug fixes closed`.

## Finishing (the controller, not a task)

The final review, `check`, the PR. After the merge, the backlog loses audit 6, audit 15, "Seal sprites outside the scene's list" and "YAML alias amplification".

## Calls made (for the user to check)

1. `MAX_WALK_SPEED` is 64 world units a tick (a quarter tile; the cultivator walks 4).
2. Healing is refused on every ability: each that hits targets enemies, and no ally targeting exists; a healing ability waits for the data-driven element design.
3. An affliction block must match the element (`burn:` with `burn`, `poison:` with `poison`); an affliction on a `damage` ability is refused.
4. A field an ability's kind never reads is refused (not warned), as the existing "flies nothing" checks already do; unknown keys still only warn.
5. A reloaded `sight` applies to the running world, as health does; it is hashed world state, which a reload already changes.
6. The seals check lives in `game` beside `CheckScenes` (it knows which scene raises which seal), with each scene's own seals in its traits.
7. Unknown-key warnings stop at 100 a file, with a line saying so.
