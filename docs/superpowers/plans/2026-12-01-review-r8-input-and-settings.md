# R8: Input and settings Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Unplugging a gamepad or losing the focus never leaves the cultivator walking or the camera panning; `settings.yaml` round-trips every field, gains text scale, reduce motion, reduce flashing and stick dead zones, which drive the hooks that already read them, and is replaced atomically; Escape and the gamepad's Start quit only on a confirming second press shown on the HUD; the HUD names each slot's control from its binding and the device last used, through one translatable template.

**Architecture:** Platform gains the gamepad codes the game lacked (Start, East, West, both triggers) and a `PadRemoved` event in the input stream, so `Bindings` stays pure and is tested with constructed events. `Bindings` takes its dead zones from the settings and gains `ReleaseAll()`, which `App` calls when the window loses the focus. Settings writes go through a temp-file-and-rename helper split out of `core::WriteSaveFile`. A pure `app::QuitGuard` holds the confirm window; pure `app/control_names.hpp` and `app/accessibility.hpp` turn settings and bindings into what the HUD, the renderer and the seals take, computed when they change, never per frame.

**Tech Stack:** C++23, SDL3, yaml-cpp, doctest.

**Status:** draft, for the user's review.

**Spec:** `docs/superpowers/specs/2026-11-25-review-mediums-design.md`, area **R8. Input and settings** (full; plan only), and its rows in "Backlog items folded into the areas" (audit 5: the held camera pan ignores focus). Findings, all in `docs/reviews/2026-11-25-full-codebase-review/`: X-ACCESSIBILITY-01, X-ACCESSIBILITY-03, X-ACCESSIBILITY-05 (+ DATA-YAML-CORE-01), DATA-YAML-CORE-08 (low), X-TEXT-L10N-03.

## History

- `core::WriteSaveFile` (`src/core/save_file.cpp:223`, R4) already writes a temporary file beside the slot, flushes it (`WriteDurably`), renames it over the slot and flushes the folder; `Backup::None` skips the backup. `data::internal::WriteText` (`src/data/yaml.cpp:20`), the settings' only writer, opens the file with `trunc` in place. Task 1 shares R4's path instead of writing a second one.
- `SaveSettings` (`src/data/settings.cpp:165`) omits `edge_pan`, which `ParseSettings` reads (`:137`); only the first-run defaults write calls it today. `core::Settings::uiColours` is not a `settings.yaml` setting until the accessibility menu (chunk 11), and stays out of the file and the round trip.
- The hooks: `gfx::TextOptions::scale` (the text size; `main.cpp:156` and `app.cpp:255` build the options without it), `gfx::Renderer::SetReduceFlashing` (never called; glows at `core::REDUCED_LIGHT_OPACITY` = 0.5), `core::Seals::spinScale` and `brightness` (R6 made reduced motion never dim a seal's peak), and `app::STICK_DEAD_ZONE` = 0.2 (`bindings.hpp:72`), read by `Bindings` and `DeviceInUse`. The chunk 11 settings spec (`docs/superpowers/specs/2026-11-10-phase6-chunk11-settings-design.md`) builds the menu and wires the rest (numbers' bounce, camera easing, palettes); R8 only adds the fields and drives the hooks above.
- Values decided by the user (2026-12-01): reduce motion halves the seals' `spinScale`; reduce flashing calls `SetReduceFlashing` and multiplies the seals' `brightness` by `REDUCED_LIGHT_OPACITY`; `text_scale` 0.75 to 2.0; each stick's dead zone 0.05 to 0.9 (default 0.2); the quit confirm window 3 seconds.
- `SDL_EVENT_GAMEPAD_REMOVED` only closes the pad (`window.cpp:329`); the only focus-loss resets are `m_camera.LoseFocus()` and `m_drag.End()` (`app.cpp:596`, `:639`), so `Bindings::Pan()` keeps a held I/J/K/L or right stick (audit 5).
- R7 (pause, `review-r7`, spec approved, no plan) also edits `App::HandleInput`'s focus path: focus loss pauses until P, Back or a click. R8 leaves `WindowState::focused` and the pause untouched; whichever merges second rebases. R7 leaves Escape and Start to chunk 10's pause menu; R8's confirm is the interim guard until then.
- Casting ignores releases (`CastAction`, `cast.cpp:47`), and the drag ends on focus loss already, so releasing held state needs no synthesised release events: `Bindings` clears its own held keys and sticks.
- Nothing here was tried and rejected before.

## Global Constraints

- Bugs in `src/` are fixed test-first: each task's failing test is committed with its fix.
- Settings never change difficulty; every setting here is also reachable later from the menu by mouse, keyboard and gamepad (chunk 11); R8 adds no menu.
- A setting `settings.yaml` holds out of range, of the wrong type or not finite keeps its default with a warning naming the line, as the booleans do; it never refuses the file.
- No compatibility before 1.0: the file's layout may change; no migration.
- Strings the player reads live in `assets/data/strings.yaml` with `en` and `zh`, filled by `core::Fill*` helpers; no concatenation of translatable parts.
- Hot paths compute only what is shown: the slot controls' names are chosen when the device in use or the bindings change, never per frame.
- Code comments say why, never cite the review, spec or plan.
- Gates: a round runs `pixi run project_n test --suite <s> [--test <t>]`; a task ends with `pixi run project_n test` and `pixi run project_n lint --range <task base>..HEAD`; the controller builds `pixi run project_n build --preset linux-gcc --mode release` and `--preset windows-msvc --mode release` in the main checkout after each wave lands.

## Review Focus

1. A pad unplugged while its d-pad is held and both sticks are deflected, with W also held on the keyboard: after `PadRemoved`, `Pan()` is zero and `Move()` is W's alone. Task 5.
2. Alt-Tab while W and I are held: `ReleaseAll()` on the focus loss zeroes `Move()` and `Pan()`, and a W release arriving after the focus returns changes nothing. Task 5.
3. `text_scale: big`, `text_scale: 5`, `text_scale: .nan`, `left_stick_dead_zone: 0.01`: each keeps its default with one warning naming the line, and the rest of the file still loads. Task 2.
4. Escape, then Escape again at exactly 3 s: the second press arms again rather than quitting (the window is `[0, 3 s)`); at 2.999 s it quits; Escape then Start quits. Task 7.
5. A settings write that fails (the temporary path is taken by a folder): the previous `settings.yaml` is left whole and no `.tmp` file remains. Task 1.

## Waves

| Wave | Tasks | Needs |
|---|---|---|
| 1 | 1, 2, 4 | main; 1 and 2 both add cases to `tests/unit/data/settings_tests.cpp` (the second to pass review rebases) |
| 2 | 3, 5 | Task 2 (`core::StickDeadZones`, the new fields) for both; Task 4 (`PadRemoved`, `DeviceOf`) for 5; 3 edits `App`'s constructor and `main.cpp`, 5 `App`'s member initialisers and `HandleInput`, so the second rebases |
| 3 | 6 | Task 5 (`bindings.*`), Task 4 (`PadStart`) |
| 4 | 7 | Task 6 (`InputName`, `core::FillControl`, `hud.*`, `strings.yaml`) |
| 5 | 8 | every task (docs) |

---

### Task 1: settings replace their file atomically

implementer: sonnet · review: full

**Files:**
- Modify: `src/core/save_file.hpp`, `src/core/save_file.cpp` (split the write-and-rename tail of `WriteSaveFile` into `WriteFileDurably`)
- Modify: `src/data/yaml.cpp:20` (`WriteText`), `src/data/internal/yaml.hpp:34` (its doc)
- Test: `tests/unit/core/save_file_tests.cpp`, `tests/unit/data/settings_tests.cpp`

**Interfaces:**
- Produces: `[[nodiscard]] std::expected<void, core::SaveFileError> core::WriteFileDurably(const std::filesystem::path& path, std::span<const std::byte> bytes, core::Backup backup = core::Backup::None);` — creating `path`'s folder, the `.tmp` file, the flushes, the optional backup rename and the final rename, exactly as `WriteSaveFile` does after compressing; `WriteSaveFile` becomes size check + compress + header + `WriteFileDurably(path, file, backup)`, its doc keeping the durability promises by reference.

- [ ] **Step 1: Write the failing tests**

`tests/unit/data/settings_tests.cpp`, `TEST_CASE("a settings write that fails leaves the previous file whole")`: in a fresh temp folder, write `settings.yaml` holding `language: zh\n`; create a folder at `settings.yaml.tmp`; `SaveSettings(path, core::Settings{})` returns an error; the file still reads `language: zh\n` exactly.
`tests/unit/core/save_file_tests.cpp`, `TEST_CASE("a durable write replaces the file and leaves no temporary")`: write `"old"` then `WriteFileDurably(path, bytes of "new")`; the file reads `"new"`, `path.tmp` doesn't exist, `BackupOf(path)` doesn't exist.

- [ ] **Step 2: Run them**

Run: `pixi run project_n test --suite data_tests --test settings` — Expected: FAIL (the save succeeds and the file holds the defaults). `--suite core_tests --test save_file` fails to compile (no `WriteFileDurably`).

- [ ] **Step 3: Implement** `WriteFileDurably` by moving `WriteSaveFile`'s tail (from `const std::filesystem::path folder` to the end) into it; `WriteText` converts `text` to bytes (`std::as_bytes(std::span{ text })`) and maps a `SaveFileError` to `core::Error{ failure.message }`. Its doc: "replaces `path` with `text` through a temporary file, flushed and renamed (core::WriteFileDurably): a failed write leaves the previous file whole".

- [ ] **Step 4: Run** `pixi run project_n test --suite data_tests --test settings` and `--suite core_tests --test save_file` — Expected: PASS, and every existing save-file case still passes.

- [ ] **Step 5: Commit** `fix(data): replace the settings file through a temporary file`

---

### Task 2: every setting round-trips, with the accessibility fields

implementer: sonnet · review: full

**Files:**
- Modify: `src/core/settings.hpp`, `src/data/settings.hpp`, `src/data/settings.cpp`
- Test: `tests/unit/data/settings_tests.cpp`

**Interfaces:**
- Produces, in `src/core/settings.hpp`:
  - `struct StickDeadZones { f32 left = DEFAULT_DEAD_ZONE; f32 right = DEFAULT_DEAD_ZONE; bool operator==(const StickDeadZones&) const = default; };` with `inline constexpr f32 DEFAULT_DEAD_ZONE = 0.2F; MIN_DEAD_ZONE = 0.05F; MAX_DEAD_ZONE = 0.9F;` (doc: a stick pushed less far than this, of its full travel, is at rest).
  - `inline constexpr f32 MIN_TEXT_SCALE = 0.75F; MAX_TEXT_SCALE = 2.0F;`
  - `Settings` gains `f32 textScale = 1.0F; bool reduceMotion = false; bool reduceFlashing = false; StickDeadZones deadZones{};` and `bool operator==(const Settings&) const = default;` (needs `UiColours` comparable; add its defaulted `==` if missing). The `uiColours` doc keeps saying `settings.yaml` doesn't hold it yet.
- YAML keys (flat, as today): `text_scale`, `reduce_motion`, `reduce_flashing`, `left_stick_dead_zone`, `right_stick_dead_zone`; `edge_pan` is now written.

- [ ] **Step 1: Write the failing tests**

`TEST_CASE("every setting the file holds survives a save and a read")`: a `core::Settings` with every field off its default (window 1600x900 fullscreen, `zh`, combined numbers, rise, outline and shadow off, `edgePan = false`, `textScale = 1.5F`, both reduce flags on, dead zones 0.1 and 0.35); `SaveSettings` to a temp file, `ParseSettings` of its text with a warnings vector; the result `==` the input (with `uiColours` left default) and no warnings.
`TEST_CASE("an accessibility setting out of range or of the wrong type keeps its default with a warning")`, samples each checked for the field's default and exactly one warning containing `"line 1"` and the key: `text_scale: 0.74` (just below), `text_scale: 2.01` (just above), `text_scale: big`, `text_scale: .nan`, `left_stick_dead_zone: 0.04`, `right_stick_dead_zone: 0.91`, `reduce_motion: maybe`. Plus edge samples that load without a warning: `text_scale: 0.75`, `text_scale: 2`, `left_stick_dead_zone: 0.9`.
`TEST_CASE("a file without the new settings gets their defaults")`: `language: en\n` parses to `textScale` 1, both reduce flags off, dead zones 0.2.

- [ ] **Step 2: Run** `pixi run project_n test --suite data_tests --test settings` — Expected: FAIL to compile (no fields), then FAIL on the round trip (no `edge_pan`).

- [ ] **Step 3: Implement** a `ReadRanged(root, key, f32& value, f32 low, f32 high, warnings)` beside `ReadBoolean` (a finite number within `[low, high]`, else the default kept with "settings line N: `key` is a number from `low` to `high`, not `text`; `value` is used"); add the five keys to `NoteUnknownKeys`' list; extend `SaveSettings`' format with each field and a comment giving its range (`text_scale: {}  # 0.75 to 2: how much larger game text is drawn`, the dead zones "0.05 to 0.9: how far the stick moves before it counts"); `edge_pan` written with "true: the pointer at the window's edge pans the roaming camera". Update `ParseSettings`' doc to list every key and its fallback.

- [ ] **Step 4: Run** the same command — Expected: PASS; the existing settings cases still pass.

- [ ] **Step 5: Commit** `fix(data): write every setting and read the accessibility ones`

---

### Task 3: the accessibility settings drive their hooks

implementer: sonnet · review: full

**Files:**
- Create: `src/app/accessibility.hpp`, `src/app/accessibility.cpp`
- Modify: `src/main.cpp:156`, `src/app/app.cpp` (`m_hud`'s options `:255`, `SetSeals` at `:270` and `:526`, and one `m_renderer.SetReduceFlashing(m_options.settings.reduceFlashing)` beside the first `SetSeals`)
- Test: `tests/unit/app/accessibility_tests.cpp`

**Interfaces:**
- Consumes: Task 2's `Settings` fields.
- Produces: `inline constexpr f32 REDUCED_MOTION_SPIN = 0.5F;` (doc: how much reduce motion slows the seals' spins and particles); `[[nodiscard]] gfx::TextOptions TextOptionsOf(const core::Settings& settings);` (language, outline, shadow, `scale = textScale`); `[[nodiscard]] core::Seals AccessibleSeals(core::Seals seals, const core::Settings& settings);` (`spinScale *= REDUCED_MOTION_SPIN` under reduce motion, `brightness *= core::REDUCED_LIGHT_OPACITY` under reduce flashing, else unchanged).

- [ ] **Step 1: Write the failing tests** — `TEST_CASE("the text options carry the text scale with the language and edges")` (`textScale = 1.5F`, `zh`, outline off → those three plus shadow on); `TEST_CASE("reduce motion halves the seals' spin and leaves their brightness")`; `TEST_CASE("reduce flashing dims the seals' light as it dims glows, and leaves their spin")`; `TEST_CASE("with both off the seals are as the data has them")` (a `Seals` with `spinScale = 0.8F`, `brightness = 0.9F` kept exactly).
- [ ] **Step 2: Run** `pixi run project_n test --suite app_tests --test accessibility` — Expected: FAIL to compile.
- [ ] **Step 3: Implement** the two functions and the call sites: `main.cpp` passes `app::TextOptionsOf(settings)` to `Renderer::Create`, `App` builds `m_hud` with `TextOptionsOf(m_options.settings)`, and both `SetSeals` calls take `AccessibleSeals(m_options.seals, m_options.settings)`.
- [ ] **Step 4: Run** `pixi run project_n test` — Expected: PASS.
- [ ] **Step 5: Commit** `feat(app): drive text scale, reduce motion and reduce flashing from the settings`

---

### Task 4: the gamepad's Start, East, West, triggers and removal reach the game

implementer: sonnet · review: full

**Files:**
- Modify: `src/platform/window.hpp` (`InputCode`, a `DeviceOf`), `src/platform/window.cpp` (`AxisInput`, `PadButtonInput`'s `BUTTONS`, `SDL_EVENT_GAMEPAD_REMOVED` in `Poll`)
- Modify: `src/app/bindings.cpp:17` (the `static_assert` names the new last code)
- Test: `tests/unit/platform/window_tests.cpp`

**Interfaces:**
- Produces: `InputCode` appends, after `PadDpadRight`: `PadStart` (SDL's Start: Xbox's Menu, PlayStation's Options, Switch's Plus), `PadEast` (Xbox's B, PlayStation's Circle, Switch's A), `PadWest` (Xbox's X, PlayStation's Square, Switch's Y), `PadLeftTrigger`, `PadRightTrigger` (`value`: 0 at rest to 1 pulled; axis events, not buttons, so whoever binds them picks the press point), `PadRemoved` (not an input: a gamepad was disconnected; `family` is the removed pad's as SDL still reports it).
- Produces: `[[nodiscard]] constexpr Device DeviceOf(InputCode code);` — Gamepad for every `Pad*` code, Mouse for `MouseLeft`, `MouseRight`, `MouseMiddle`, `MouseWheel`, Keyboard otherwise.
- Every `SDL_EVENT_GAMEPAD_REMOVED` appends `InputEvent{ .device = Device::Gamepad, .family = FamilyOf(which), .code = InputCode::PadRemoved }` to the poll's inputs, in order, before closing the pad (a removal of a pad never opened still appends it: releasing is harmless).

- [ ] **Step 1: Write the failing tests** — rename and change `"the sticks' axes become inputs scaled to -1 to 1, and the triggers are ignored"` to `"... and the triggers from 0 to 1"` with samples `LEFT_TRIGGER` raw 0 → 0, raw `SDL_JOYSTICK_AXIS_MAX` → `PadLeftTrigger` 1, `RIGHT_TRIGGER` raw 16384 → about 0.5; extend `"the shoulders, the right stick's click and Back become inputs, other buttons are ignored"` with Start, East and West (keep one button still ignored: `SDL_GAMEPAD_BUTTON_GUIDE`); `TEST_CASE("a gamepad's removal becomes an input after the inputs before it")` pushes a button down then `SDL_EVENT_GAMEPAD_REMOVED` and expects `[PadSouth pressed, PadRemoved]`; `TEST_CASE("each input code names its device")` samples `KeyW`, `KeyEscape`, `MouseLeft`, `MouseWheel`, `PadLeftX`, `PadStart`, `PadRightTrigger`, `PadRemoved`.
- [ ] **Step 2: Run** `pixi run project_n test --suite platform_tests --test window` — Expected: FAIL.
- [ ] **Step 3: Implement** as the Interfaces say; triggers scale `value / SDL_JOYSTICK_AXIS_MAX` clamped to 0..1.
- [ ] **Step 4: Run** the same — Expected: PASS; then `pixi run project_n test --suite app_tests` (the bit `static_assert`).
- [ ] **Step 5: Commit** `feat(platform): read the gamepad's Start, East, West, triggers and removal`

---

### Task 5: held input lets go on a pad's removal and the focus's loss, with the settings' dead zones

implementer: sonnet · review: full

**Files:**
- Modify: `src/app/bindings.hpp`, `src/app/bindings.cpp`, `src/app/app.hpp` (`m_bindings`, `m_device` initialisers; a `bool m_focused = true;`), `src/app/app.cpp` (`HandleInput`)
- Test: `tests/unit/app/bindings_tests.cpp`

**Interfaces:**
- Consumes: Task 2's `core::StickDeadZones`; Task 4's `PadRemoved`, `PadLeftTrigger`, `PadRightTrigger`, `DeviceOf`.
- Produces: `explicit Bindings(core::StickDeadZones deadZones = {});` and `explicit DeviceInUse(core::StickDeadZones deadZones = {});` replacing `STICK_DEAD_ZONE` (removed): the left zone judges `Move()` and the left stick's use, the right zone `Pan()` and the right stick's. `void Bindings::ReleaseAll();` — every held key and both sticks at rest. `Handle(PadRemoved)` clears the held bits of gamepad codes (`DeviceOf`) and both sticks, returning none; `DeviceInUse::Take(PadRemoved)` zeroes its sticks and returns false (a removal never puts the gamepad in use). A trigger counts as gamepad use past `TRIGGER_IN_USE = 0.5F` (doc: half a pull, so a resting trigger's noise never switches prompts).
- `App::HandleInput`: when `state.focused` goes from true to false, `m_bindings.ReleaseAll()` once, logged "the window lost the focus: held movement and camera pan let go"; `m_bindings{ m_options.settings.deadZones }`, `m_device{ m_options.settings.deadZones }`.

- [ ] **Step 1: Write the failing tests** — `TEST_CASE("a gamepad's removal lets go of its sticks and d-pad, and keeps the keyboard's keys")` (left stick at (0.9, 0), right stick at (0, 0.9), d-pad up and W held; after `PadRemoved`, `Pan()` is zero and `Move()` is W's (0, −1)); `TEST_CASE("letting go of everything stops the walk and the pan")` (W, I and both sticks; `ReleaseAll()`; both zero; a later W release keeps them zero); `TEST_CASE("a gamepad's removal never puts the gamepad in use")`; `TEST_CASE("each stick's dead zone is the settings'")` (left 0.4, right 0.1: left at 0.35 rests, at 0.45 moves; right at 0.15 pans); `TEST_CASE("a trigger past half a pull puts the gamepad in use, one resting doesn't")` (0.1 no, 0.6 yes). Keep the existing dead-zone cases passing at the default 0.2.
- [ ] **Step 2: Run** `pixi run project_n test --suite app_tests --test bindings` — Expected: FAIL.
- [ ] **Step 3: Implement** as the Interfaces say.
- [ ] **Step 4: Run** `pixi run project_n test` — Expected: PASS.
- [ ] **Step 5: Commit** `fix(app): let go of held input when a gamepad goes or the window loses the focus`

---

### Task 6: the HUD names each slot's control from its binding and the device in use

implementer: sonnet · review: full

**Files:**
- Create: `src/app/control_names.hpp`, `src/app/control_names.cpp`
- Modify: `src/app/bindings.hpp`/`.cpp` (`InputFor`), `src/app/hud.hpp`/`.cpp` (`KeyOf`, `DIGIT_KEYS`, `SEPARATOR` go; `SetSlotControls`), `src/app/app.cpp` (`NoteDevice` and the cursor's device change call `m_hud.SetSlotControls(...)`; once in the constructor), `src/core/strings.hpp`/`.cpp` (`FillSlotLine`, `FillControl`, the new `StringId`s and `STRING_NAMES`), `assets/data/strings.yaml`
- Test: `tests/unit/app/control_names_tests.cpp`, `tests/unit/app/hud_tests.cpp`, `tests/unit/core/strings_tests.cpp` (or where `FillValue` is tested)

**Interfaces:**
- Consumes: Task 4's `DeviceOf`, `PadStart`; Task 5's `Bindings`.
- Produces: `[[nodiscard]] std::optional<platform::InputCode> Bindings::InputFor(Control control, platform::Device device) const;` — the first binding of `control` on a gamepad when `device` is Gamepad, else on the keyboard or mouse.
- Produces: `[[nodiscard]] std::optional<core::StringId> InputName(platform::InputCode code, platform::GamepadFamily family);` (names for `MouseLeft`, `MouseRight`, `KeySpace`, `Key1`–`Key5`, `KeyEscape`, and `PadStart` per family; none for the rest until something shows them) and `[[nodiscard]] std::array<core::StringId, core::SLOTS> SlotControls(const Bindings& bindings, platform::Device device, platform::GamepadFamily family);` — each slot's control (`Primary`, `Secondary`, `Movement`, `Special1`–`4`, `Ultimate`, in `core::Slot` order) named for the device in use, falling back to its keyboard-or-mouse binding where the gamepad has none or no name (pad casting comes with the keyboard and gamepad play area).
- Produces: `void Hud::SetSlotControls(const std::array<core::StringId, core::SLOTS>& controls);` (until it is called the HUD holds the keyboard-and-mouse names, so a HUD built without it reads as today); `void core::FillSlotLine(std::string& into, std::string_view text, std::string_view control, std::string_view ability, std::string_view cooldown);` (fills `{control}`, `{ability}`, `{cooldown}`, then drops trailing spaces, so a ready slot ends at its ability) and `void core::FillControl(std::string& into, std::string_view text, std::string_view control);` (fills `{control}`, for Task 7).
- Strings (`StringId` / key / en / zh): `SlotLine` `slot_line` "{control}  {ability}  {cooldown}" / "{control}  {ability}  {cooldown}"; `Key1`–`Key5` `key_1`… "1"…"5" both; `KeyEscape` `key_escape` "Esc" / "Esc"; `PadStartXbox` `pad_start_xbox` "Menu" / "菜单键"; `PadStartPlayStation` `pad_start_playstation` "Options" / "OPTIONS键"; `PadStartNintendo` `pad_start_nintendo` "+" / "+键"; `PadStart` `pad_start` "Start" / "开始键". The existing `KeyLeftClick`, `KeyRightClick`, `KeySpace` stay.

- [ ] **Step 1: Write the failing tests** — `SlotControls` with the keyboard (Left click, Right click, Space, 1–5) and with an Xbox pad (the same: no pad casts bound yet); `InputName(PadStart, …)` per family (four samples) and `InputName(PadEast, Xbox)` none; `FillSlotLine` ready ("Left click  Fire bolt", no trailing spaces) and cooling ("Left click  Fire bolt  3s"); `TEST_CASE("the HUD's slot lines name the controls it was given")` sets a changed array (Space for the generator's slot) and expects that line to start with "Space"; the existing HUD cases still pass unchanged.
- [ ] **Step 2: Run** `pixi run project_n test --suite app_tests` and `--suite core_tests` — Expected: FAIL to compile.
- [ ] **Step 3: Implement** as the Interfaces say; `Hud::Build` fills each line with `FillSlotLine(line, Text(StringId::SlotLine), Text(m_slotControls[i]), Text(ability), cooling ? m_seconds : "")`.
- [ ] **Step 4: Run** `pixi run project_n test` — Expected: PASS.
- [ ] **Step 5: Commit** `feat(app): name each slot's control from its binding and the device in use`

---

### Task 7: Escape and Start quit on a second press within 3 seconds

implementer: sonnet · review: full

**Files:**
- Create: `src/app/quit_guard.hpp`, `src/app/quit_guard.cpp`
- Modify: `src/app/bindings.cpp` (`{ PadStart, Quit }`; the constructor's doc), `src/app/app.hpp`/`.cpp` (`m_quitGuard`; the `Control::Quit` branch; drawing the prompt where `BuildNotice` is called, `app.cpp:952`), `src/app/hud.hpp`/`.cpp` (`BuildQuitPrompt`), `src/core/strings.hpp`, `assets/data/strings.yaml`
- Test: `tests/unit/app/quit_guard_tests.cpp`, `tests/unit/app/hud_tests.cpp`, `tests/unit/app/bindings_tests.cpp`

**Interfaces:**
- Consumes: Task 6's `InputName`, `core::FillControl`; Task 4's `PadStart`.
- Produces: `inline constexpr u64 QUIT_CONFIRM_NS = 3 * core::NS_PER_SECOND;` and

```cpp
/// The quit's guard: a first press arms it, a second within QUIT_CONFIRM_NS quits.
class QuitGuard {
public:
    /// What the prompt names: the input that armed it, and its pad's family.
    struct Armed { platform::InputCode code; platform::GamepadFamily family; };
    /// True when this press confirms (any quit input, `nowNs` within [armed, armed + QUIT_CONFIRM_NS)); else arms it.
    [[nodiscard]] bool Press(platform::InputCode code, platform::GamepadFamily family, u64 nowNs);
    /// The arming press while the window is open at `nowNs`.
    [[nodiscard]] std::optional<Armed> ArmedAt(u64 nowNs) const;
};
```

- Produces: `void Hud::BuildQuitPrompt(std::string_view control, u32 width, const TextWidth& textWidth, std::vector<gfx::HudLine>& lines);` — "Press {control} again to quit" laid out on the notice's row exactly as `BuildNotice` lays it out (share that layout code), in HudText; while the guard is armed `App` draws it instead of the notice. String `QuitConfirm` `quit_confirm` en "Press {control} again to quit", zh "再按{control}退出游戏".
- `App`: a `Quit` press calls `m_quitGuard.Press(input.code, input.family, platform::NowNs())`; true sets `m_quit`; false logs "quit asked: press again within 3 s to quit". Closing the window still quits at once.

- [ ] **Step 1: Write the failing tests** — `QuitGuard`: one press doesn't quit and arms; a second at +2.999 s quits; at +3 s exactly arms again (no quit); Escape then Start quits; `ArmedAt` at +1 s names Escape, at +3 s none. `TEST_CASE("the gamepad's Start asks to quit")` in bindings_tests. `TEST_CASE("the quit prompt names its control on the notice's row")` in hud_tests (the Escape name "Esc", the line reads "Press Esc again to quit" and is centred as a notice is).
- [ ] **Step 2: Run** `pixi run project_n test --suite app_tests` — Expected: FAIL to compile.
- [ ] **Step 3: Implement** as the Interfaces say.
- [ ] **Step 4: Run** `pixi run project_n test` — Expected: PASS.
- [ ] **Step 5: Commit** `feat(app): ask for a second Escape or Start before quitting`

---

### Task 8: docs

implementer: sonnet · review: light

**Files:**
- Modify: `src/app/module.dox` (bindings: Start; quit's confirm; the settings keys), `docs/superpowers/specs/2026-11-25-review-mediums-design.md` (R8's paragraph ends **Implemented** (Outcome: R8, below); an "Outcome: R8" section: what each finding became, the decided values, `PadRemoved` in the stream, triggers as axes with the press point left to whoever binds them; the fold-in tables' Closing column for X-ACCESSIBILITY-01, -03, -05, X-TEXT-L10N-03, DATA-YAML-CORE-08 and audit 5)
- Step 6's Status stays open (R5b and R7 aren't implemented).

- [ ] **Step 1:** Write the above; `pixi run project_n doctor --docs` and `pixi run project_n lint --range <task base>..HEAD` pass.
- [ ] **Step 2: Commit** `docs(design): record R8's outcome`

---

## Open for the user

- `TRIGGER_IN_USE` (0.5) is a stated default, not measured: it only decides when a trigger switches the prompts to the gamepad; the area that binds the triggers to casts (keyboard and gamepad play) sets and tests their press point.
- Two gamepads with one removed: the removal lets go of every gamepad's held state (the remaining pad's next stick movement or press restores it). Tracking state per pad has no user yet.
