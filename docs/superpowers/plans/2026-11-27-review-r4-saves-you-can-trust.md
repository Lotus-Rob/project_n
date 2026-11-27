# R4: Saves you can trust Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** A save survives power loss and keeps a backup, a load refuses anything it can't apply exactly (another base world, another layout, another build's replay) and says why in the log and on the HUD, and a small damaged file can't make the game allocate gigabytes.

**Architecture:** `core/save_file` writes through the platform's file calls (write, sync, close, rotate the old save to `.bak`, rename, sync the folder) and reports a failure's kind; `core::Saves` falls back to the backup on a damaged or missing file and hands the write's outcome back without blocking. `Host::Read` names the first check a save fails (`game::Refused` within a `game::SaveSection`); `core::Logic` logs a refusal once at WARNING and puts the latest save or load outcome into every snapshot as a `core::Notice`, which the HUD shows for a few seconds. The world section stores the hash of the base as generated and a fingerprint of each component list's layout; replays store the build's identity.

**Tech Stack:** C++23, Zstandard, POSIX `open`/`write`/`fsync`, Win32 `CreateFileW`/`WriteFile`/`FlushFileBuffers`, XMake configvars (`build_info.hpp.in`), doctest.

**Status:** approved by the user 2026-11-27, with the calls below as written.

**Spec:** `docs/superpowers/specs/2026-11-25-review-mediums-design.md`, area **R4. Saves you can trust** (full; plan only), and its row in "Backlog items folded into the areas" (audit 2). Findings, all in `docs/reviews/2026-11-25-full-codebase-review/`: X-DETERMINISM-01 (+ DESIGN-DOCS-04, GD-WORLD-SIM-02), X-RESILIENCE-05 (+ DESIGN-DOCS-05), X-RESILIENCE-06, GAP1-LOGGING-AND-COMMENT-RULE-CONFORMANCE-01, CORE-PERSIST-01, TESTS-GAME-03, TESTS-GAME-04; low: CORE-PERSIST-03, CORE-PERSIST-04, X-DETERMINISM-02, X-UNTRUSTED-INPUT-03, X-UNTRUSTED-INPUT-04. CORE-PERSIST-02 (the same issue as X-DETERMINISM-01) closes with Task 4.

## History

- Base identity today: seed, `GENERATOR_VERSION` (1 since it was introduced, bumped by hand) and `core::GameData::BaseHash()`, the data only (`src/game/host.cpp:164`, checked in `ReadGameWorld` `:266-338`; `src/game/AGENTS.md`). The scratch section (`ReadScratch` `:347`) has no identity at all. `Host::WorldHash()` and the file-local `HashWorld()` (`:127`) already hash a `WorldState`.
- Decision 1 (the user, 2026-11-25): store the base world's fingerprint; saves may break before 1.0 (memory `pre-1-0-no-compat`: bump versions, no migrations). Decision 2: never pin world or state hashes, so X-DETERMINISM-01's "golden test of the shipped base's hash" is not taken.
- R3's Outcome: a background job's exception comes back from `Jobs::WaitForBackground()` and is logged once at Error on its thread. `core::Saves::Write` (`src/core/saves.cpp:11`) logs the write's own result inside the job and returns nothing; `app::Game::~Game` drops the last result.
- `WriteSaveFile` (`src/core/save_file.cpp:52`) writes `.tmp` through `std::ofstream`, flushes the stream (no fsync), renames over the slot; its doc says "add a platform flush once saves matter". `core/log.cpp` is the precedent for `#ifdef _WIN32` platform calls inside a `core` `.cpp`.
- Refusals: `ReadGameWorld`/`ReadScratch` log some of theirs; `Host::Load` (`:1637-1704`) refuses about 15 checks silently; `Logic::Load` (`src/core/logic.cpp:372`) then logs one generic ERROR. Backlog item "Saves refused without a reason in the log" (2026-11-19) closes here.
- Tests: `tests/unit/game/save_tests.cpp` has 57 `CHECK_FALSE(Loads(...))`; `tests/support/saves.hpp:46-50` hand-copies `HOST_FORMAT`, `ACTIVE_VERSION`, `WORLD_VERSION`. Hand-built saves use the small test data; `test::ShippedData()` regenerates the 50,000-NPC world and once made the save tests go from ~27 s to ~100 s, so only cases that need its size use it. `save_exactness_tests.cpp:486` regenerates the fuzz seeds in memory and never reads `tests/fuzz/corpus/save/`.
- No HUD notice exists; the closest is the Qi bar's "Not enough Qi" warning (`app::Hud::Play`, `HudLayout::notEnoughQiSeconds` from `effects.yaml`'s `not_enough_qi`). Events are stamped with the simulation tick and played on the render clock, which holds while paused.
- Replays: `REPLAY_FORMAT = 5`, the version string `PN_GAME_VERSION` (0.1.0 on every commit) and the data hash (`src/core/replay.cpp:15`). R3 added `PN_GAME_COMMIT` and `PN_BUILD` to `build_info.hpp.in`, refreshed on every build (`always_update_configfiles`). Backlog audit 2: `ReadTicks` (`:79`) reserves per claimed tick.
- Chunk 5c1's spec (2026-11-16) lists "a save that loads against a different base without a word" as an anti-goal: this branch makes that true.
- Nothing tried and rejected before for the save format. R5 waits for this branch (both edit `host.cpp`); shared-routes stage 2 changes the journeys' save layout after it.

## Global Constraints

- Bugs in `src/` are fixed test-first: each task's failing test is committed with its fix.
- Saves may break: every layout change bumps its version (`WORLD_VERSION`, `ACTIVE_VERSION`, `REPLAY_FORMAT`, `SAVE_FILE_VERSION` as it applies) with a line in the constant's history comment, and the fuzz seeds are regenerated (`tests/AGENTS.md`). No migration code.
- A refusal is logged once, at WARNING, by `core::Logic`; nothing below it logs a refusal. A write failure stays logged once at Error by the job.
- Nothing about notices is saved, hashed, recorded or read by the simulation; a notice is UI and moves while the game is paused.
- Hand-built saves use the small test data; `test::ShippedData()` only where a case needs the shipped world's size.
- Every player-facing string is in `assets/data/strings.yaml` in `en` and `zh` (texts below), with its `core::StringId`.
- Code comments say why, never cite the review, spec or plan.
- Every new test passes on linux-gcc, linux-clang and windows-msvc (Wine); the save and replay fuzz targets build for linux-clang ASan whenever their readers change (`pixi run project_n test --preset linux-clang --sanitizer address --suite fuzz_save`, `--suite fuzz_replay`).

## Review Focus

1. Power lost between the two renames of a save (the slot gone, `.bak` there): the load reads the backup and the HUD says it did. Task 1 (`Saves` test), Task 8 (notice).
2. Two saves in a row (F5 twice): the second waits for the first, `.bak` holds the first, and the notice shows the second's outcome. Task 1.
3. A save from before this branch: refused as another version (`Refused::Version` in the world section, "Couldn't load: the save is from another version of the game"), never "damaged" or "malformed". Task 4.
4. A save whose base regenerates differently (a forgotten `GENERATOR_VERSION` bump, another compiler's maths): refused as `Refused::BaseWorld`, the log naming both hashes. Task 4.
5. A failed save while the game is paused: the notice still appears and fades on wall time. Task 8.

## Spikes (measured inside their task, before its code)

| Spike | Measured by | Decision rule | When |
|---|---|---|---|
| S1: does the base world hash of the small test world and of the shipped world agree across presets? | Task 4, step 1: a temporary `MESSAGE` of `game::BaseWorldHash` for `test::TravellingSmallData()` and `test::ShippedData()`, run on linux-gcc, linux-clang and windows-msvc (Wine); macOS from the PR's CI `macos` jobs (the controller reads their logs) | All agree: the committed fuzz seeds load on every preset and Task 4's corpus test asserts that. A preset disagrees: that preset refuses other presets' saves, which is this branch's intended behaviour; the corpus test asserts loading on presets that agree with the seed writer and `Refused::BaseWorld` on the others (named in the test with the measured reason), and the controller takes the numbers to the user before the PR, since they settle GD-WORLD-SIM-02's cross-build contract. Remove the `MESSAGE` before committing. | Task 4, first step |
| S2: what does hashing the shipped base add to a load? | Task 4: the "an expected stall … took N ms" log line of `./dev run --mode release` loading a shipped-world save, three loads before the change and three after | Recorded in the Outcome. Over 100 ms added: the controller decides with the user whether the hash moves into `GenerateWorld`'s parallel pass; otherwise nothing changes. | Task 4, after its code |

## Waves

| Wave | Tasks | Needs |
|---|---|---|
| 0 | prep commit (controller) | main + R3: `src/core/save_outcome.hpp` below, so Tasks 1, 2 and 8 share the types |
| 1 | 1, 5, 6, 7 | prep; only `logic.cpp` is shared, in different functions (1: `Load`/`TogglePlayback`'s reads; 6: finishing a full recording), so the second to pass review rebases (1: `core/save_file.*`, `core/saves.*`; 5: new `core/layout.hpp`; 6: `core/replay.*`, `build_info.hpp.in`; 7: `game/combat.cpp`, `game/travel.cpp`) |
| 2 | 2 | Task 1 (`Saves::Read`'s new result); 6 and 2 both edit `logic.cpp` in different functions: 2 rebases on 6 |
| 3 | 3, 8 | Task 2 (`Host::Read`, `Refused`; `Logic::Load`'s refusal); 3 is tests only, 8 is `frame.hpp`, `logic.*`, `app/`, data |
| 4 | 4, 9 | Task 3 (`tests/support/saves.hpp`), Task 5 (`core::LayoutHash`); 9 is docs only |

**Prep commit** (`build(core): add the save and load outcome types`; the controller writes it on `review-r4` before wave 1): `src/core/save_outcome.hpp`, `/// @ingroup core`, including only `core/types.hpp` and `<string>`:
- `enum class SaveFailure : u8 { NoFolder, DiskFull, NotAllowed, Other };`: why a save wasn't written (no folder for saves; the disk is full; the folder or file can't be written; anything else).
- `enum class LoadFailure : u8 { NoFolder, NoSave, Damaged, OtherVersion, OtherWorld, Malformed };`: why a load was refused, as the player is told.
- `struct LoadRefusal { LoadFailure kind = LoadFailure::Malformed; std::string message; };`: `message` is the log's full reason.

---

### Task 1: durable save files with a backup, and failures by kind

implementer: sonnet · review: full

**Files:**
- Modify: `src/core/save_file.hpp`, `src/core/save_file.cpp`, `src/core/saves.hpp`, `src/core/saves.cpp`, `src/core/logic.cpp` (only `Logic::Load` and `TogglePlayback`'s calls of `Read()`, to compile: same logs as now), `src/app/game.cpp` (if `Saves`' destructor needs nothing new, untouched)
- Test: `tests/unit/core/save_file_tests.cpp`, `tests/unit/core/saves_tests.cpp`

**Interfaces:**
- Consumes: `core/save_outcome.hpp` (prep).
- Produces:
  - `struct SaveFileError { SaveFailure kind = SaveFailure::Other; std::string message; };` in `save_file.hpp`.
  - `[[nodiscard]] std::expected<void, SaveFileError> WriteSaveFile(const std::filesystem::path& path, std::span<const std::byte> state);`
  - `[[nodiscard]] std::expected<std::vector<std::byte>, LoadRefusal> ReadSaveFile(const std::filesystem::path& path);`: a missing file is `NoSave`, another `SAVE_FILE_VERSION` is `OtherVersion`, everything else (unreadable, header, sizes, decompression, checksum) `Damaged`.
  - `[[nodiscard]] std::filesystem::path BackupOf(const std::filesystem::path& slot);`: the slot's path with `.bak` appended.
  - `[[nodiscard]] SaveFailure SaveFailureOf(std::error_code error);`: `no_space_on_device` → `DiskFull`; `permission_denied`, `operation_not_permitted`, `read_only_file_system` → `NotAllowed`; else `Other` (compared through `default_error_condition()`, so Win32 codes map too).
  - `struct SavedState { std::vector<std::byte> bytes; bool fromBackup = false; };` and `[[nodiscard]] std::expected<SavedState, LoadRefusal> Saves::Read();`: an empty slot is `NoFolder`; when the slot reads as `Damaged` or `NoSave` and its backup reads, the backup, with `fromBackup`, logging at WARNING "the save at {slot} is {reason}; reading its backup"; otherwise the slot's refusal.
  - `[[nodiscard]] std::optional<std::expected<void, SaveFailure>> Saves::TakeWritten();`: the outcome of the last write that finished, once, never blocking; a `Write()` with an empty slot gives `NoFolder` at once. Safe against the job's thread (a mutex-guarded box the job holds by `shared_ptr`).

- [ ] **Step 1: Write the failing tests.** In `save_file_tests.cpp`: `TEST_CASE("a save whose checksum doesn't match its contents is refused as its checksum")` (write a save, flip one bit of the header's checksum at byte offset 28, `CHECK(read.error().kind == core::LoadFailure::Damaged)` and the message contains `"checksum"`); `"a second save keeps the first as the backup"` (`ReadSaveFile(BackupOf(path))` gives the first state, the slot the second); `"a missing save is refused as no save, another file version as another version"`; `"write failures are told apart by kind"` (`SaveFailureOf` for `std::make_error_code(std::errc::no_space_on_device)`, `permission_denied`, `read_only_file_system`, `operation_not_permitted`, `io_error`: `DiskFull`, `NotAllowed` ×3, `Other`). In `saves_tests.cpp`: `"a damaged save is read from its backup"` (two writes, truncate the slot to 10 bytes, `Read()` gives the first state with `fromBackup`); `"a save lost between its renames is read from its backup"` (two writes, remove the slot); `"a damaged save with no backup is refused as damaged"`; `"a write's outcome is taken once, after it finishes"` (`Write`, `Read()` to wait, `TakeWritten()` is a success, then `nullopt`); `"with no slot, a write's outcome is no folder"`.
- [ ] **Step 2: Run** `pixi run project_n test --suite core_tests --test save_file` and `--test saves`: the new cases fail to compile or fail.
- [ ] **Step 3: Implement.** `WriteSaveFile`: compress and frame as now, then a file-local `WriteDurably(temporary, bytes)` in `save_file.cpp` (POSIX: `open(O_WRONLY|O_CREAT|O_TRUNC|O_CLOEXEC, 0644)`, `write` in a loop, `fsync`, `close`, each checked with `errno`; Windows: `CreateFileW(CREATE_ALWAYS)`, `WriteFile`, `FlushFileBuffers`, `CloseHandle`, each checked with `GetLastError()` in `std::system_category()`); then, when the slot exists, `rename(slot, BackupOf(slot))`, then `rename(temporary, slot)`, then on POSIX `fsync` of the folder (`open(O_RDONLY|O_DIRECTORY)`). A failure removes the temporary file and returns `SaveFailureOf` its code with the message naming the step and path. The header's doc says what is now promised (survives a crash and a power loss once the call returns; the previous save stays as `.bak`).
- [ ] **Step 4: Run** the suite again: PASS. Then `pixi run project_n test` and `pixi run project_n lint --range <task base>..HEAD`.
- [ ] **Step 5: Commit** `fix(core): sync saves to disk and keep the previous one as a backup`.

Closes X-RESILIENCE-05, CORE-PERSIST-01 (and DESIGN-DOCS-05's code half).

### Task 2: a load names the check it failed

implementer: opus · review: full

**Files:**
- Modify: `src/core/logic.hpp` (`Simulation::Load`), `src/core/logic.cpp` (`Restore`, `Load`, `TogglePlayback`), `src/game/host.hpp`, `src/game/host.cpp` (`ReadGameWorld`, `ReadScratch`, `Host::Load`), `tests/fuzz/save.cpp`, the fake simulations in `tests/unit/core/logic_tests.cpp` (and any other `core::Simulation` implementer `LSP findReferences` shows)
- Test: `tests/unit/core/logic_tests.cpp`, `tests/unit/game/save_tests.cpp` (its `Loads()` helpers and a few new cases; the full conversion is Task 3)

**Interfaces:**
- Consumes: `core::LoadRefusal`, `core::LoadFailure` (prep); `Saves::Read()` → `std::expected<SavedState, LoadRefusal>` (Task 1).
- Produces:
  - `[[nodiscard]] virtual std::expected<void, LoadRefusal> core::Simulation::Load(Reader& archive, u64 simulationTick) = 0;`
  - In `game/host.hpp`: `enum class SaveSection : u8 { Header, World, Scratch, Scene };` and `enum class Refused : u8 { Truncated, Format, UnknownScene, NeedsWorldMap, GeneratorVersion, WorldData, BaseWorld, Version, Layout, Counters, IdsBehind, Delta, Order, Relationships, Journeys, SceneDomain, Route, Combat, TrailingBytes, Inconsistent, OffMap, RelationshipsOutside, OnPortal, PlayerMissing, RouteDoesntFit, AimsAtMissing, FlashesStartLate, SealsStartLate };` (`BaseWorld` and `Layout` are produced from Task 4 on); `struct HostRefusal { SaveSection section = SaveSection::Header; Refused reason = Refused::Truncated; std::string detail; };`
  - `[[nodiscard]] core::LoadFailure FailureOf(Refused reason);`: `Format`, `GeneratorVersion`, `Version`, `Layout` → `OtherVersion`; `NeedsWorldMap`, `WorldData`, `BaseWorld` → `OtherWorld`; the rest `Malformed`.
  - `[[nodiscard]] std::string Describe(const HostRefusal& refusal);`: `"save refused: "`, the section (`"its header"`, `"its world"`, `"its scratch world"`, `"its scene"`), what failed in words, then `detail` (e.g. `"made by world generator version 2, and this game's is 1"`).
  - `[[nodiscard]] std::expected<void, HostRefusal> Host::Read(core::Reader& archive, u64 simulationTick);`: today's `Load()` body, returning the first check failed (a failure of the archive itself is the section's `Truncated` unless a named check failed first); `Host::Load` = `Read(...)` with the error mapped to `LoadRefusal{ FailureOf(reason), Describe(refusal) }`.
  - `Logic::Restore` returns `std::expected<void, LoadRefusal>` (another `SAVE_FORMAT`: `OtherVersion`, "its format is version {}, not {}"); `Logic::Load` logs once at WARNING: `"not loaded: {}"` with the file's or the host's message, and still returns `bool` (Task 8 keeps the refusal for the HUD). `TogglePlayback`'s start-state refusal keeps its ERROR, with the reason.

- [ ] **Step 1: Write the failing tests.** `logic_tests.cpp`: `TEST_CASE("a refused load is logged once at WARNING with the simulation's reason")` (a fake simulation whose `Load` returns `LoadRefusal{ Malformed, "save refused: its scene's route doesn't fit" }`; the log capture holds exactly one WARNING line containing it and no ERROR). `save_tests.cpp`: add `std::pair<game::SaveSection, game::Refused> RefusedAs(const std::vector<std::byte>& bytes, u64 savedTick = SAVED_TICK)` beside `Loads()` (CHECKs the refusal; fails the test when the save loads) and cases `"a save of another host format is refused as its format"`, `"a save with bytes after its scene is refused as trailing bytes"`, `"a save made by another generator version is refused as its generator version"`, `"a save of an unknown scene is refused as its scene"`: each `CHECK(RefusedAs(...) == std::pair{ SaveSection::X, Refused::Y })`.
- [ ] **Step 2: Run** `pixi run project_n test --suite core_tests --test logic` and `--suite game_tests --test save`: FAIL.
- [ ] **Step 3: Implement.** `ReadGameWorld`/`ReadScratch` return the refusal alongside their worlds (an out-parameter `std::optional<HostRefusal>&` or `std::expected` of the pair: the implementer's choice) and log nothing; every check in `Host::Load` becomes one `Refused` (the composite `worldsFit` splits into `Inconsistent`, `OffMap`, `RelationshipsOutside`, `OnPortal`, per section); `Describe` holds the words once. Move `ARENA_FORMAT`, `ACTIVE_VERSION`, `WORLD_VERSION` from `host.cpp` into `host.hpp` as documented `inline constexpr` constants (Task 3 deletes the test copies). Update `tests/fuzz/save.cpp` to the new return and build `fuzz_save` (Global Constraints).
- [ ] **Step 4: Run** both suites: PASS; then `pixi run project_n test`, `fuzz_save`, `pixi run project_n lint --range <task base>..HEAD`.
- [ ] **Step 5: Commit** `fix(game): name the check a refused save failed, logged once`.

Closes GAP1-LOGGING-AND-COMMENT-RULE-CONFORMANCE-01 and the backlog's "Saves refused without a reason in the log".

### Task 3: every refusal test asserts its reason

implementer: sonnet · review: full

**Files:**
- Modify: `tests/unit/game/save_tests.cpp`, `tests/unit/game/save_exactness_tests.cpp`, `tests/unit/game/save_stress_tests.cpp` (any `CHECK_FALSE` of a load), `tests/support/saves.hpp`
- Test: the same

**Interfaces:**
- Consumes: `RefusedAs()`, `game::Refused`, `game::SaveSection`, `game::ARENA_FORMAT`, `game::ACTIVE_VERSION`, `game::WORLD_VERSION` (Task 2).

- [ ] **Step 1:** Replace every `CHECK_FALSE(Loads(...))`, `CHECK_FALSE(LoadsWithMap(...))` and `CHECK_FALSE(LoadsWith(...))` with `CHECK(RefusedAs(...) == std::pair{ section, reason })` (a `RefusedAsWithMap`/`RefusedAsWith` beside the other helpers), the reason the case's name says it tests. A case that turns out refused for another reason than its name says is a finding: fix the save it builds until it fails for its own reason, and report it to the controller in the task's report.
- [ ] **Step 2:** Delete `tests/support/saves.hpp`'s `HOST_FORMAT`, `ACTIVE_VERSION`, `WORLD_VERSION` copies; use the host's.
- [ ] **Step 3:** Every `Refused` value except `BaseWorld` and `Layout` (Task 4's) has at least one case; add one for each that has none (`Truncated` in each section, `Relationships`, `RelationshipsOutside`, `OnPortal`, …), named `"a save … is refused as …"`. Each builder that makes a refusal also has its sound twin loading (`CHECK(Loads(...))`) when none exists yet.
- [ ] **Step 4: Run** `pixi run project_n test --suite game_tests`: PASS; then `pixi run project_n test`, `pixi run project_n lint --range <task base>..HEAD`.
- [ ] **Step 5: Commit** `test(game): assert why each refused save is refused`.

Closes TESTS-GAME-03.

### Task 4: the base world and the layouts are part of a save's identity

implementer: opus · review: full

**Files:**
- Modify: `src/game/host.hpp`, `src/game/host.cpp`, `tests/support/saves.hpp`, `tests/fuzz/corpus/save/{fight,world,delta,scratch}` (regenerated), `src/game/AGENTS.md` (the save line)
- Test: `tests/unit/game/save_tests.cpp`, `tests/unit/game/save_exactness_tests.cpp`

**Interfaces:**
- Consumes: `template<typename... Components> [[nodiscard]] u64 core::LayoutHash(core::ComponentList<Components...>)` (Task 5); `Refused::BaseWorld`, `Refused::Layout` (Task 2).
- Produces: `[[nodiscard]] u64 game::BaseWorldHash(const WorldState& world);` (today's `HashWorld`, public, for the tests' hand-built saves). The world section becomes `seed, GENERATOR_VERSION, BaseHash, base world hash, next, clock, WORLD_VERSION, world layout, …`; the scratch section `base world hash, next, clock, WORLD_VERSION, world layout, …`; the scene `player, selected, ACTIVE_VERSION, active layout, …`. `WORLD_VERSION` 8 → 9, `ACTIVE_VERSION` 5 → 6, each with its history line.

- [ ] **Step 1: Spike S1** (above); record the hashes per preset for the ledger.
- [ ] **Step 2: Write the failing tests** (`save_tests.cpp`, small data): `"a save whose base world hashes otherwise is refused as its base world, naming both"` (a hand-built save with the base hash plus one: `RefusedAs == { World, BaseWorld }` and `Describe` contains both values in hex); `"a dev scene's save whose build hashes otherwise is refused as its base"` (`{ Scratch, BaseWorld }`); `"a save whose world layout differs is refused as its layout"` and `"… scene layout …"` (`{ World, Layout }`, `{ Scene, Layout }`); `"a save from before the base world hash is refused as its version"` (`WORLD_VERSION` 8 → `{ World, Version }`, `FailureOf` = `OtherVersion`). In `save_exactness_tests.cpp`: `"the committed save seeds load in the save fuzz target's game"`: each of `tests/fuzz/corpus/save/{fight,world,delta,scratch}`, read from `PN_FUZZ_CORPUS`, passes `FuzzGameLoads` (per S1's rule).
- [ ] **Step 3: Run** `pixi run project_n test --suite game_tests --test save` and `--test save_exactness`: FAIL.
- [ ] **Step 4: Implement.** The host keeps `std::optional<u64> m_baseWorldHash`, computed at the first save and set from the load's comparison (`Loaded` carries it), so a game that never saves never hashes its base; the scratch base is hashed when saved (it is small). `ReadGameWorld` compares after `GenerateWorld`, `ReadScratch` after `makeBase()`; the layouts are `core::LayoutHash(WorldComponents{})` and `core::LayoutHash(ActiveComponents{})` (constants, compared next to the versions). `tests/support/saves.hpp` writes the new fields from `BaseWorldHash` of the base it generates and the host's layouts (export the two as `game::WORLD_LAYOUT()`/`game::ACTIVE_LAYOUT()` functions or constants in `host.hpp`). `src/game/AGENTS.md`'s save line names the identity as seed, `GENERATOR_VERSION`, `BaseHash`, the base world's hash and the layouts.
- [ ] **Step 5:** Regenerate the four seeds (`pixi run project_n test --target game_tests -- --test-case='write the <name> save seed' --no-skip` for `fight`, `world`, `delta`, `scratch`); run the suite: PASS; `fuzz_save` replays them; `pixi run project_n test`, `pixi run project_n lint --range <task base>..HEAD`.
- [ ] **Step 6: Spike S2** (above), numbers to the ledger.
- [ ] **Step 7: Commit** `fix(game)!: refuse a save whose base world or layouts differ` with a `BREAKING CHANGE:` footer (older saves are refused).

Closes X-DETERMINISM-01, DESIGN-DOCS-04 (code half), GD-WORLD-SIM-02, CORE-PERSIST-02, CORE-PERSIST-03, TESTS-GAME-04.

### Task 5: a fingerprint of a component list's layout

implementer: sonnet · review: full

**Files:**
- Create: `src/core/layout.hpp`
- Test: `tests/unit/core/layout_tests.cpp` (registered as the other core suites are)

**Interfaces:**
- Produces: `template<typename... Components> [[nodiscard]] u64 LayoutHash(ComponentList<Components...>);`: a `core::Hasher` over the list's length, then per component in order its field count and, walking a value-initialised component through its `Fields()` with a layout archive, each scalar leaf's `sizeof` and kind (integer, float, enum, bool), and for a `Sequence` a marker then its element type's layout (from a value-initialised element). Values never enter it.

- [ ] **Step 1: Write the failing tests:** `"a component list's layout hash is the same for the same fields"` (two lists of the same test component), `"…changes when a field is added"`, `"…when a field's size changes"` (`u32` → `u64`), `"…when two fields of different kinds swap"` (`u32, f32` → `f32, u32`), `"…when the components' order changes"`, `"…when a vector's element type changes"`, `"…not when a default value changes"`; test components defined in the test file with their own `Fields()`.
- [ ] **Step 2: Run** `pixi run project_n test --suite core_tests --test layout`: FAIL.
- [ ] **Step 3: Implement** in `core/layout.hpp` (header-only, beside `core/archive.hpp`'s dispatch on `Scalar` and `Sequence`).
- [ ] **Step 4: Run:** PASS; `pixi run project_n test`, `pixi run project_n lint --range <task base>..HEAD`.
- [ ] **Step 5: Commit** `feat(core): fingerprint a component list's saved layout`.

### Task 6: replays carry their build, and a replay can't ask for gigabytes

implementer: sonnet · review: full

**Files:**
- Modify: `src/core/replay.hpp`, `src/core/replay.cpp`, `src/build_info.hpp.in` (comments only: the commit and build are stamped into replays now), `src/core/logic.cpp` (`Record`'s caller: finish a full recording), `tests/fuzz/corpus/replay/seed` (regenerated as its header says), `tests/fuzz/replay.cpp` if it needs the new constructor
- Test: `tests/unit/core/replay_tests.cpp`, `tests/unit/core/logic_tests.cpp`

**Interfaces:**
- Produces:
  - `struct BuildId { std::string version; std::string commit; std::string build; };` and `[[nodiscard]] BuildId ThisBuild();` (from `PN_GAME_VERSION`, `PN_GAME_COMMIT`, `PN_BUILD`); `explicit Replay(BuildId build = ThisBuild());`
  - `inline constexpr u64 MAX_REPLAY_TICKS = 8 * 60 * 60 * TICKS_PER_SECOND;` (eight hours) and `inline constexpr u64 MAX_REPLAY_ACTIONS = MAX_REPLAY_TICKS;`
  - `[[nodiscard]] bool Replay::Full() const;`: a recording holds `MAX_REPLAY_TICKS` ticks or `MAX_REPLAY_ACTIONS` actions; the logic then finishes and writes it, logging at INFO "the replay reached its {} limit and was finished".
  - `REPLAY_FORMAT` 5 → 6: the header holds the three strings (a `u8` length and characters each) instead of the version alone. `StartPlaying` refuses another build naming each part that differs: `"recorded by commit 1a2b3c4d5e6f, and this game is 9f8e7d6c5b4a"` (version, commit, build); a commit ending `-dirty` that matches logs at WARNING that local changes may make it diverge.
  - `ReadTicks` refuses `ticks > Remaining() / 2` (a tick takes at least its count and held-change bytes), `ticks > MAX_REPLAY_TICKS` and more than `MAX_REPLAY_ACTIONS` actions, and reserves nothing.

- [ ] **Step 1: Write the failing tests:** `"a replay recorded by another commit is refused, naming the commit"` (record with `Replay{ BuildId{ v, "aaaaaaaaaaaa", b } }`, play with `ThisBuild()`); `"…by another build string…"`; `"a replay claiming more ticks than its bytes hold is refused before reading them"` (forged header, `ticks = 1'000'000'000`); `"a replay with more actions than the limit is refused"` (forged: `MAX_REPLAY_ACTIONS + 1` one-byte `Pause` actions packed 255 to a tick); `"a recording that reaches the tick limit is finished and written"` (logic test with a `Replay` whose limits are reached: give `Full()` a test seam only if the constants can't be reached in a small test, e.g. a constructor argument for the limits defaulting to the constants).
- [ ] **Step 2: Run** `pixi run project_n test --suite core_tests --test replay` (and `--test logic`): FAIL.
- [ ] **Step 3: Implement**; regenerate the replay seed; build `fuzz_replay`.
- [ ] **Step 4: Run:** PASS; `pixi run project_n test`, `fuzz_replay`, `pixi run project_n lint --range <task base>..HEAD`.
- [ ] **Step 5: Commit** `fix(core)!: refuse another build's replay and replays past their limits` (`BREAKING CHANGE:` older replays are refused).

Closes X-DETERMINISM-02, CORE-PERSIST-04, backlog audit 2.

### Task 7: game loads bound counts by the bytes and the game before allocating

implementer: sonnet · review: full

**Files:**
- Modify: `src/game/combat.cpp` (`Combat::Load`, the volley targets ~829), `src/game/travel.cpp` (`Travel::LoadDelta` ~560-580), `src/game/travel.hpp` if a helper is declared there
- Test: `tests/unit/game/combat_tests.cpp`, `tests/unit/game/travel_tests.cpp`

**Interfaces:**
- Produces: `[[nodiscard]] bool PlansFit(std::span<const core::VisitPlan> plans, std::span<const core::Journey> whole, const core::State& state);` (file-local or in `travel.hpp`, the implementer's choice): at most as many journeys as world NPCs, every member present, in no two journeys, and travelling; `LoadDelta` checks it before any `core::Rebuild`.

- [ ] **Step 1: Write the failing tests:** `"a volley claiming more targets than a volley can have is refused"` (a combat save with `core::MAX_VOLLEY_COUNT + 1` well-formed targets: refused); `"journeys naming an NPC that isn't there are refused before any route is rebuilt"` (`PlansFit` false; `LoadDelta` refuses); `"more journeys than NPCs are refused"`; `"an NPC in two journeys is refused"`.
- [ ] **Step 2: Run** `pixi run project_n test --suite game_tests --test combat` and `--test travel`: FAIL.
- [ ] **Step 3: Implement:** targets bounded by `core::MAX_VOLLEY_COUNT` and by `Remaining()` over one target's bytes on disk, read by `push_back`. Then audit every `reserve`/`resize` reached from a load (`npcs.cpp:214`, `combat.cpp:536-544`, `:750-816`, `delta.cpp:61`, `delta.hpp:409`, `archive.hpp:226`): each is bounded by the bytes left over its element's least size on disk or by a game limit; one that isn't gets the bound and a test like the volley's. List the audit's verdicts in the task report.
- [ ] **Step 4: Run:** PASS; `pixi run project_n test`, `fuzz_save`, `pixi run project_n lint --range <task base>..HEAD`.
- [ ] **Step 5: Commit** `fix(game): bound a save's counts before allocating for them`.

Closes X-UNTRUSTED-INPUT-03, X-UNTRUSTED-INPUT-04.

### Task 8: the player is told how a save or load went

implementer: sonnet · review: full

**Files:**
- Modify: `src/core/frame.hpp` (`Notice`, `Snapshot::notice`), `src/core/logic.hpp`, `src/core/logic.cpp`, `src/core/strings.hpp` (+ its names table), `src/core/effects.hpp` (`HudLayout::noticeSeconds`, `shipped::HUD_NOTICE_SECONDS = 4.0`), `src/data/effects.cpp` (`notice`, `POSITIVE`), `assets/data/effects.yaml`, `assets/data/strings.yaml`, `src/app/hud.hpp`, `src/app/hud.cpp`, `src/app/app.cpp` (beside `BuildDate`)
- Test: `tests/unit/core/logic_tests.cpp`, `tests/unit/app/hud_tests.cpp`, `tests/unit/core/strings_tests.cpp` if names are checked there, the effects data tests

**Interfaces:**
- Consumes: `Saves::TakeWritten()`, `SavedState::fromBackup` (Task 1); `Logic::Load`'s `LoadRefusal` (Task 2).
- Produces:
  - `enum class NoticeKind : u8 { None, Saved, SaveFailed, LoadRefused, LoadedBackup };` and `struct Notice { u64 serial = 0; NoticeKind kind = NoticeKind::None; SaveFailure saveFailure = SaveFailure::Other; LoadFailure loadFailure = LoadFailure::Malformed; };` in `frame.hpp`; `Snapshot::notice`: the latest notice, set by the logic on every publish, its `serial` one more for each new notice, so a dropped snapshot loses none that a later one doesn't carry.
  - `Logic` sets a notice when a write's outcome is taken (polled each burst before publishing), when a load is refused (its `kind`), and when a load succeeds from the backup.
  - `void Hud::BuildNotice(const core::Notice& notice, u64 nowNs, u32 width, const TextWidth& textWidth, std::vector<gfx::HudLine>& lines);`: a new `serial` starts it; for `noticeSeconds` of wall time it appends one line centred `dateInset` below the top, in `HudWarning` for a failure and `HudText` otherwise. App calls it every frame with the drawn snapshot's notice and the frame's time, paused or not.
  - Strings (`key`: en / zh; `{reason}` filled by a `core::FillReason(std::string& into, std::string_view text, std::string_view reason)` beside `FillValue`):
    `notice_saved`: Saved / 已保存 · `notice_save_failed`: Couldn't save: {reason} / 无法保存：{reason} · `notice_load_failed`: Couldn't load: {reason} / 无法读取：{reason} · `notice_loaded_backup`: Loaded the backup save: the save was missing or damaged / 已读取备份存档：存档缺失或已损坏 · `reason_no_folder`: there is no folder for saves / 找不到存档文件夹 · `reason_disk_full`: the disk is full / 磁盘已满 · `reason_not_allowed`: the save folder can't be written / 存档文件夹无法写入 · `reason_save_other`: the save couldn't be written (see the log) / 存档写入失败（详见日志） · `reason_no_save`: there is no save / 没有存档 · `reason_damaged`: the save is damaged / 存档已损坏 · `reason_other_version`: the save is from another version of the game / 存档来自另一版本的游戏 · `reason_other_world`: the save's world doesn't match this game's / 存档的世界与本游戏不符 · `reason_malformed`: the save is malformed (see the log) / 存档格式有误（详见日志）.

- [ ] **Step 1: Write the failing tests:** logic: `"a finished save puts a Saved notice in the next snapshot"`, `"a failed save's notice says why"` (`SaveFailed`, `NoFolder` with an empty slot), `"a refused load's notice says why"` (`NoSave` on an empty folder), `"a load from the backup says so"`, `"each new notice has a new serial"`; HUD: `"a notice shows for its seconds of wall time, then goes"` (`nowNs` at 0, 3.9 s, 4.1 s), `"a notice keeps showing while the game is paused"` (same render tick, wall time moving), `"a failure's notice is drawn in the warning colour with its reason filled in"`, `"the same notice again starts nothing"`; data: `notice` is read from `effects.yaml` and refused at 0.
- [ ] **Step 2: Run** `pixi run project_n test --suite core_tests --test logic` and `--suite app_tests --test hud`: FAIL.
- [ ] **Step 3: Implement.**
- [ ] **Step 4: Run:** PASS; `pixi run project_n test` (gfx's `font_coverage` checks the font has every new `zh` character: a missing one goes to the controller, never a changed text), `pixi run project_n lint --range <task base>..HEAD`. Then `./dev run` once: F5 shows "Saved", F9 (load) with the save removed shows "Couldn't load: there is no save"; one screenshot each for the ledger (look-at-the-game skill).
- [ ] **Step 5: Commit** `feat(app): tell the player whether a save or load worked`.

Closes X-RESILIENCE-06.

### Task 9: the docs say what is true

implementer: sonnet · review: light

**Files:**
- Modify: `docs/design/0002-engine-architecture.md` §7.6 (lines 292-296), `src/core/save_file.hpp`'s file comment if Task 1 left it, `tests/AGENTS.md` (the seeds line: the corpus test now fails on a stale seed)

- [ ] **Step 1:** §7.6: the base's identity adds the base world's hash and the layout fingerprints, so a base regenerated differently (another generator, compiler or platform) is refused naming both hashes, and `GENERATOR_VERSION` becomes a fast first check; a save crosses builds only when they regenerate the same base (S1's numbers decide whether to name presets); **Saves survive a crash and a power loss**: written, synced, closed and checked, the old save kept as `.bak`, renamed, the folder synced on POSIX; a load falls back to `.bak` when the save is missing or damaged; a refusal is logged once with its reason and shown on the HUD. Dated nothing, no finding IDs.
- [ ] **Step 2:** `pixi run project_n doctor --docs` passes.
- [ ] **Step 3: Commit** `docs(design): describe what a save promises and when a load refuses one`.

Closes DESIGN-DOCS-04 and DESIGN-DOCS-05 (doc halves).

## Finishing (the controller, not a task)

The spec's **Outcome: R4** from the ledger (S1 and S2's numbers, the rulings, the calls below), R4 marked **Implemented**, Order step 4 `done`, each finding's Closing cell; then `check`, the final review, the PR. After the merge, the backlog loses "Saves refused without a reason in the log" and audit 2.

## Calls made (for the user to check)

1. Notices go through the snapshot as the latest notice with a serial, not as tick events: events play on the render clock, which holds while the game is paused, and a notice is UI.
2. A fourth line beyond the spec's three, "Loaded the backup save: the save was missing or damaged", so a fallback never loses progress silently.
3. The backup is read only when the save is missing or damaged, never when it is refused for its version or world: the backup would be refused alike.
4. Tests assert a refusal as a game enum (`Refused` within a `SaveSection`); the player sees one of six localised categories; the log gets the full reason.
5. Load refusals log at WARNING (they were ERROR): the game carries on, so the consequence is a warning.
6. Replays stop at eight hours (1,728,000 ticks) and as many actions; a recording that reaches the limit is finished and written, so every replay written can be played.
7. A replay's build is its version, commit and build string; two `-dirty` builds of one commit match, with a warning.
8. The layout fingerprint covers the component lists (`WorldComponents`, `ActiveComponents`), as the finding asks; the travel, route and combat sections keep their hand-bumped versions.
9. A notice shows for 4 seconds, centred at the top.
