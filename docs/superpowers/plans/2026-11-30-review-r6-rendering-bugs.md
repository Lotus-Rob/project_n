# R6: Rendering bugs Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** A scene change draws the new scene's own sprites from its first frame; a cancelled or failed first frame never leaves text, sword trails or seals drawing from empty index buffers; reduce motion never makes a seal fainter; a NUL or broken UTF-8 in a string can't hang start-up; and a manifest's page geometry is checked before any transfer size is computed.

**Architecture:** `core::Logic` numbers every publish (`Snapshot::sequence`, never saved, recorded or hashed) and the renderer keys its instance upload on that number. One template, `gfx::HeldUpload<Key>`, holds "recorded in this frame's command buffer" and "held once submitted" for every upload the renderer makes once or by version; `internal::QuadIndexBuffer` uses it for the four quad-index buffers, and `Renderer::Impl::Submitted` forwards to every renderer that owns one. A seal's appear and fade run on real seconds, only ever shortened by reduce motion. Text is checked once where it enters (strings and names tables) and stepped safely where it is drawn. The manifest reader bounds page size and count, and the sprite upload's size is computed in `u64` and refused past `u32`.

**Tech Stack:** C++23, SDL_GPU, SDL3_ttf (`SDL_StepUTF8`), yaml-cpp 0.9.0, doctest, the reference pictures on software Vulkan.

**Status:** approved by the user (2026-11-30), every call as written; Task 2 gets a renderer test hook so its bug has a test that fails first.

**Spec:** `docs/superpowers/specs/2026-11-25-review-mediums-design.md`, area **R6. Rendering bugs** (full; plan only), and its row in "Backlog items folded into the areas" (split `renderer.cpp`'s world-map upload block; audit 1 is GFX-FEATURES-01). Findings, all in `docs/reviews/2026-11-25-full-codebase-review/`: GAP1-SCENE-TRANSITION-FLOW-01 (+ GFX-RENDERER-02), GFX-FEATURES-01 (+ GAP1-SWEEP-UP-BACKLOG-VS-CODE-05), GFX-COMBAT-DRAW-01; low: GFX-TEXT-01, X-UNTRUSTED-INPUT-05 (+ DATA-YAML-CORE-13, DATA-YAML-CORE-14).

## History

- Snapshot identity today: `gfx::SnapshotId{epoch, wallTick}` (`src/gfx/uploads.hpp:17`, "wall ticks never repeat within an epoch"), built at `src/gfx/renderer.cpp:463` and recorded at `:557`. A waiting burst runs `Wait()` and no tick (`src/core/logic.cpp:26`), so the Leaving, Loading, Entering and first Running publishes of a scene change all carry the same wall tick; `logic_tests.cpp`'s "a tick that changes the scene ends its burst…" asserts it. `reference_tests.cpp` (`:900`, `:937`, `:1603`, `:2095`, `:2127`) bumps `wallTick` by hand to force uploads. 0002 §5 (`docs/design/0002-engine-architecture.md:159`) lists what a snapshot carries; the adoption rule (two finished snapshots kept in order, the newest due one adopted) must not change.
- Recorded → held: `LineRibbonRenderer` already does it for its indices (`line_ribbons.cpp:66-96`); `UploadedSnapshot`, the seal pack (`seals.cpp:263`, `:337`), `FogTexture`, `GroundRenderer`, the terrain and the glow table (`renderer.cpp:1133-1150`) each hand-roll the same pair. `MeshRenderer`, `RibbonRenderer` and `SealRenderer` set `m_indicesUploaded` at record time (`meshes.cpp:155`, `ribbons.cpp:111`, `seals.cpp:271`); `Impl::Submitted` forwards to neither meshes nor ribbons. The cancel paths are Capture's (`renderer.cpp:1751`) and a failed submit.
- Seals: `SealDrawLook` multiplies the life times by `spinScale` (`seal_draw.cpp:613-615`), switching to "whole at once" at exactly 0. Spins (`:29`, `:477`, `:518`, `:737`) and particle age (`:399`) rightly use it. `assets/data/seals.yaml:10-12` documents the scale as also stretching "the appear and fade". The accessibility rule: settings never change difficulty (the review's `README.md:500`; memory `accessibility-first`).
- Text: `TextLayout::Impl::WarnMissing` (`text_layout.cpp:344`) loops on `SDL_StepUTF8`, which returns 0 at a NUL without advancing. `data::ParseStrings` (`strings.cpp:59`) and `ParseNames`' `EntryText` (`names.cpp:25`) refuse only empty text. No shipped string holds a newline or tab.
- Manifest: `Parse` (`manifest.cpp:139`) range-checks `mip_levels` (2 to 15; "a 16384-texel page's") and the gutter, not `page_size` or `pages`; `Sprite()` accepts an empty region and any `file`; `Scene()` accepts an empty or repeated name. `UploadSprite` (`sprite_array.cpp:162`) narrows `fieldOffset + fieldBytes` to `u32` but writes the full size. Audit 7 (R13) will batch these uploads later; it keeps whatever size check this branch adds.
- Nothing tried and rejected for these five items (docs, git, palace). R7 rebases on this branch for `core/logic.cpp`. R5 runs beside it and edits `src/data/` (abilities, effects, seals, game_data, `internal/yaml.hpp`, `yaml.cpp`) and `src/game/`.

## Global Constraints

- Bugs in `src/` are fixed test-first: each task's failing test is committed with its fix.
- `Snapshot::sequence` is never saved, recorded in a replay, hashed or read by the simulation; the adoption rule is untouched.
- Reduce motion never makes a seal fainter or shorter-lived on screen than at full motion; spins and particle motion keep scaling with `spin_scale`.
- A text refusal names its line, as every data refusal does; a hot reload that refuses keeps the old table (unchanged).
- Comments say why, never cite the review, spec or plan.
- Pre-1.0: no compatibility shims; the manifest is generated, so a stricter reader needs no migration.
- R5 runs in parallel: this branch adds no helper to `src/data/internal/yaml.hpp` or `src/data/yaml.cpp` (the text check gets its own `src/data/internal/text.hpp`). If R5 changes `internal::NoteUnknownKeys`' signature, whichever branch merges second rebases `strings.cpp` and `names.cpp`.
- Gates: a round runs `pixi run project_n test --suite <s> [--test <t>]`; a task ends with `pixi run project_n test` and `pixi run project_n lint --range <task base>..HEAD`; tasks touching `src/gfx/` or `tests/reference/` also run `pixi run project_n reference` (no `--update` unless the task says pictures move: none here do). The controller builds `pixi run project_n build --preset linux-gcc --mode release` and `--preset windows-msvc --mode release` in the main checkout after each wave. Tasks changing a data reader also run `pixi run project_n test --preset linux-clang --sanitizer address --suite fuzz_yaml`.
- Tests check about 20 representative samples, each named for why it is there; a loop's worst value is asserted once.

## Review Focus

1. A portal step or F2 between two scenes sharing coordinates (arena → stress): the first frame drawn of the new scene shows its own sprites, not the old instance buffer. Task 1 (reference case).
2. A capture or frame whose command buffer is cancelled on the very first frame: the next frame records the quad indices again and text, trails and seals draw. Task 2 (reference case through `CancelNextCapture`).
3. Reduce motion at `spin_scale` 0.1 on a seal that lives shorter than its appear plus fade: it reaches at least the opacity it reaches at 1. Task 4.
4. `strings.yaml` or `names.yaml` with `"\0"`, `"\a"` or raw bytes that aren't UTF-8: refused with the line; and a runtime text holding a NUL lays out without hanging. Task 5.
5. A hand-edited manifest with `page_size: 32768`, `page_size: 3000` or `pages: 0`: refused with the line, never reaching texture creation. Task 6.

## Spikes (measured inside their task, before its code)

| Spike | Measured by | Decision rule | When |
|---|---|---|---|
| S1: does yaml-cpp 0.9.0 hand raw bytes that aren't UTF-8 (`\xFF`, a lone `\xC3`) through to `Scalar()`, replace them, or throw? | Task 5, step 1: a temporary doctest case parsing `"k: a\xFFb"` and `"k: a\xC3"` with `YAML::Load` and `CAPTURE`-ing the scalar's bytes (or the exception), run once on the native preset | Passed through: Task 5's strings and names tests feed raw bytes and expect a refusal. Replaced or thrown: those tests assert what yaml-cpp does (a refusal by our check is then only reachable through `TextFault` itself, whose own test keeps the raw-byte samples); the result goes in the Outcome. Remove the temporary case before committing. | Task 5, first step |

## Waves

| Wave | Tasks | Needs |
|---|---|---|
| 0 | prep commit (controller) | main: `gfx::HeldUpload<Key>` below, so Tasks 1-3 share it |
| 1 | 1, 4, 5, 6 | prep. No shared file: 1 is `core/frame.hpp`, `core/logic.*`, `gfx/uploads.hpp`, `renderer.cpp`'s `Upload`, `reference_tests.cpp`; 4 is `seal_draw.*`, `seals.yaml`; 5 is `text_layout.cpp`, `data/strings.cpp`, `data/names.cpp`, new `data/internal/text.hpp`; 6 is `data/manifest.cpp`, `gfx/sprite_block.*`, `sprite_array.cpp` |
| 2 | 2 | Task 1 (`renderer.cpp`, `uploads.hpp`) |
| 3 | 3 | Task 2 (`line_ribbons.*`, `seals.*`, `renderer.cpp`'s `Submitted`) |
| 4 | 7 | Tasks 1-3 (moves `renderer.cpp` code they edit) |
| 5 | 8 | all |

**Prep commit** (`refactor(gfx): hold an upload's recorded and submitted states in one type`; the controller writes it on `review-r6` before wave 1): in `src/gfx/uploads.hpp`, `UploadedSnapshot` becomes `template<std::equality_comparable Key> class HeldUpload` with the same three members (`[[nodiscard]] bool Holds(const Key&) const`, `void Recorded(Key)`, `void Submitted(bool submitted)`: held only once a submitted frame recorded it; a failed or cancelled one forgets the record, never what was held), plus `using UploadedSnapshot = HeldUpload<SnapshotId>;` so nothing else changes. `uploads_tests.cpp` passes unchanged.

---

### Task 1: snapshots numbered by publish, instances uploaded by that number

implementer: sonnet · review: full

**Files:**
- Modify: `src/core/frame.hpp` (`Snapshot`), `src/core/logic.hpp`, `src/core/logic.cpp` (`RunBurst`), `src/gfx/uploads.hpp` (drop `SnapshotId` and the alias), `src/gfx/renderer.cpp` (`Impl::uploaded`, `Impl::Upload`), `docs/design/0002-engine-architecture.md` (§5's State row: "the publish sequence number, never saved, recorded or hashed, by which the renderer tells snapshots apart")
- Test: `tests/unit/core/logic_tests.cpp`, `tests/unit/gfx/uploads_tests.cpp`, `tests/reference/reference_tests.cpp`

**Interfaces:**
- Consumes: `gfx::HeldUpload<Key>` (prep).
- Produces: `core::Snapshot::sequence` (`u64`, 0 in a snapshot no `Logic` published; every `RunBurst` publish is one more than the last, from 1); `Renderer::Impl::uploaded` is `HeldUpload<u64>` keyed on it.

- [ ] **Step 1: Write the failing tests**

`logic_tests.cpp`, beside "a tick that changes the scene ends its burst…":

```cpp
TEST_CASE("every publish has its own sequence number, a waiting burst's too") {
    constexpr u64 TICKS = 3;
    Rig rig;
    rig.handover.SendInput({ .kind = core::ActionKind::CycleScene });
    const core::Snapshot asked = rig.Burst(TICKS).snapshot;
    rig.Answer(asked);
    const core::Snapshot changed = rig.Burst(TICKS).snapshot;
    const core::Snapshot waiting = rig.Burst(TICKS).snapshot;
    CHECK(changed.wallTick == asked.wallTick); // the case the wall tick can't tell apart
    CHECK(changed.sequence == asked.sequence + 1);
    CHECK(waiting.sequence == changed.sequence + 1);
}
```

`reference_tests.cpp`: `TEST_CASE("a new scene published at the old one's wall tick draws its own sprites")`: two arena snapshots `a` and `b` at `wallTick = 5` with different instances (b's sprites where a has none; reuse the case-local snapshot builders), `a.sequence = 1`, `b.sequence = 2`; capture `a`, then `b`; then capture `b` again as published a tick later (`wallTick = 6`, `sequence = 3`, which uploads whatever the key); `CHECK` the count of differing pixels between the two pictures of `b` (the file's pixel-diff helper) is 0. Every existing case that bumps `wallTick` only to force an upload bumps `sequence` instead (the comment at `:884` goes).

- [ ] **Step 2: Run them to verify they fail**

Run: `pixi run project_n test --suite core_tests --test logic` (fails to compile: no `sequence`), then after adding only the field, `pixi run project_n reference` (the new case fails: `b` drawn from `a`'s instances).

- [ ] **Step 3: Implement**

`Snapshot`: `/// Counts the logic's publishes, so no two snapshots share one; never saved, recorded or hashed.` `u64 sequence = 0;`. `Logic`: `u64 m_publishes = 0;`, and `RunBurst` sets `snapshot.sequence = ++m_publishes;` with the other fields. Renderer: `HeldUpload<u64> uploaded;` (comment: the publish whose instances the storage buffer holds), `newInstances = !uploaded.Holds(snapshot.sequence) && Holds(snapshot.scene)`, `uploaded.Recorded(snapshot.sequence)`. `uploads_tests.cpp`'s cases use `HeldUpload<u64>` and keep their names.

- [ ] **Step 4: Run the gates**

`pixi run project_n test`, `pixi run project_n reference` (every picture unchanged), `pixi run project_n lint --range <base>..HEAD`.

- [ ] **Step 5: Commit**

`fix(gfx): upload a snapshot's instances by its publish, not its wall tick` (core, gfx, tests and the 0002 line together).

---

### Task 2: one quad-index buffer, held only once submitted

implementer: sonnet · review: full

**Files:**
- Modify: `src/gfx/internal/features/meshes.hpp`, `meshes.cpp` (`QuadIndexBuffer`; `UploadQuadIndices` becomes file-local), `ribbons.hpp`, `ribbons.cpp` (`RibbonBuffers` loses `indices`; `RibbonRenderer` gains `Submitted`), `line_ribbons.hpp`, `line_ribbons.cpp`, `seals.hpp`, `seals.cpp`, `src/gfx/renderer.hpp` (`CancelNextCapture`), `src/gfx/renderer.cpp` (`Impl::Submitted`, `Capture`)
- Test: `tests/reference/reference_tests.cpp`, `tests/unit/gfx/uploads_tests.cpp`

**Interfaces:**
- Consumes: `HeldUpload<u64>`'s template (prep).
- Produces, in `gfx::internal` (`meshes.hpp`):

```cpp
/// An index buffer of QUAD_INDICES indices for each of its quads, filled once: the fill counts only once its command
/// buffer is submitted, so a cancelled or failed first frame fills it again.
class QuadIndexBuffer {
public:
    /// A buffer for `quads` quads, named "`name` quad indices" for graphics debuggers, or why it couldn't be made.
    [[nodiscard]] static std::expected<QuadIndexBuffer, core::Error> Create(SDL_GPUDevice* device, u32 quads, std::string_view name);
    /// Records filling it in `copy`, unless a submitted frame already did.
    [[nodiscard]] std::expected<void, core::Error> Upload(SDL_GPUCopyPass* copy);
    /// The command buffer of the last Upload() was `submitted`, or failed to be.
    void Submitted(bool submitted);
    /// Its binding for SDL_BindGPUIndexBuffer.
    [[nodiscard]] SDL_GPUBufferBinding Binding() const;
};
```

And on `gfx::Renderer` (`renderer.hpp`), the test hook that reaches the cancel path:

```cpp
/// The next Capture() records its uploads, then cancels its command buffer and says so instead of drawing, as a capture
/// whose drawing fails does. For tests: a frame cancelled after its uploads were recorded.
void CancelNextCapture();
```

`Capture` checks and clears the flag right after `Upload` succeeds and takes the same path as a failed `DrawPasses` (`SDL_CancelGPUCommandBuffer`, `Impl::Submitted(false)`, an error "the capture was cancelled"). Nothing else reads it.

Its state is a `HeldUpload<u32>` keyed on its quad count. `MeshRenderer`, `RibbonRenderer`, `LineRibbonRenderer` and `SealRenderer` each own one and call its `Upload` where they called `UploadQuadIndices`; `MeshRenderer` and `RibbonRenderer` gain `void Submitted(bool submitted)`; `Impl::Submitted` forwards to `meshes` and `ribbons` too.

- [ ] **Step 1: Write the failing test, through the hook**

`reference_tests.cpp`, `TEST_CASE("a first capture cancelled after its uploads leaves text, sword trails and seals drawing")`: a fresh renderer (the case builds its own, so no earlier capture filled its quad indices) on a snapshot that draws text, a mesh, a sword ribbon, a line ribbon and a seal (reuse the case-local builders, e.g. `ArenaWithSwordSeal` plus a label); `CancelNextCapture()`, `Capture` → an error; `Capture` again → `CHECK` the count of differing pixels against the same snapshot's picture from a second fresh renderer that was never cancelled (the file's pixel-diff helper) is 0. Today the second capture draws those features from never-filled index buffers, so it differs.

Then add only `CancelNextCapture` (Step 2's first part) and run `pixi run project_n reference` to see the new case fail for that reason, before the `QuadIndexBuffer` work.

In `uploads_tests.cpp`, on `HeldUpload<u32>` (the quad-index state), the rule each buffer now follows:
- `"quad indices recorded in a cancelled frame are recorded again"`: `Recorded(64)`, `Submitted(false)` → `!Holds(64)`.
- `"quad indices held by a submitted frame stay held through a later failed one"`: `Recorded(64)`, `Submitted(true)`, `Submitted(false)` → `Holds(64)`.
- `"a buffer held for fewer quads isn't held for more"`: held 64 → `!Holds(128)`.

The reviewer also checks with `LSP` that every owner of a `QuadIndexBuffer` forwards `Submitted` from `Impl::Submitted`.

- [ ] **Step 2: Add `CancelNextCapture` (and see Step 1's case fail), then implement `QuadIndexBuffer` and move the four renderers onto it**

Remove `m_indicesUploaded` (meshes, ribbons, seals) and `m_indicesHeld`/`m_indicesRecorded` (line ribbons). Error text as today ("the mesh quad indices weren't uploaded: …", by `name`).

- [ ] **Step 3: Run the gates**

`pixi run project_n test`, `pixi run project_n reference` (every existing picture unchanged; the new case passes), `pixi run project_n lint --range <base>..HEAD`.

- [ ] **Step 4: Commit**

`fix(gfx): count quad indices as uploaded only once their frame is submitted`

---

### Task 3: the renderer's other recorded/held pairs on the same type

implementer: sonnet · review: light (no behaviour change; the tests and pictures are the check)

**Files:**
- Modify: `src/gfx/internal/features/seals.hpp`, `seals.cpp` (the pack: `m_packHeld`/`m_packRecorded` → `HeldUpload<u64>` on `m_packVersion`), `line_ribbons.hpp`, `line_ribbons.cpp` (the vertices' version), `ground.hpp`, `ground.cpp`, `sprites.hpp`, `sprites.cpp` (`FogTexture`'s revision), `src/gfx/renderer.cpp` (`terrainHeld`/`terrainRecorded` → `HeldUpload<TerrainKey>`, `glowHeld`/`glowRecorded` → `HeldUpload<u64>`)

Each pair's first-frame behaviour stays: a pair that started "held: none" or held a version no frame publishes uploads on the first frame. The glyph pages' count (`text->Uploaded`) is not a pair and stays.

- [ ] **Step 1: Replace each pair; each `Submitted` becomes one `HeldUpload::Submitted` call**
- [ ] **Step 2: Run the gates:** `pixi run project_n test`, `pixi run project_n reference` (unchanged), `pixi run project_n lint --range <base>..HEAD`
- [ ] **Step 3: Commit:** `refactor(gfx): track every once-per-version upload with one type`

---

### Task 4: reduce motion never stretches a seal's appear and fade

implementer: sonnet · review: full

**Files:**
- Modify: `src/gfx/seal_draw.hpp`, `src/gfx/seal_draw.cpp` (`SealDrawLook`), `assets/data/seals.yaml` (the `spin_scale` lines of its header)
- Test: `tests/unit/gfx/seal_draw_tests.cpp`

**Interfaces:**
- Produces, in `seal_draw.hpp`:

```cpp
/// A seal's times as its appear and fade read them, in seconds since it started and to its end.
struct SealLifeTimes { f64 since = 0.0; f64 toEnd = 0.0; };
/// The times SealLifeOpacity() reads for a seal `since` seconds up and `toEnd` from its end at spin scale `spinScale`: real
/// seconds at 1 or more; below 1 reduce motion runs them faster by 1 / spinScale, so the appear and fade are shorter and
/// the seal is never fainter than at full motion; at 0 both are infinite, the seal whole from start to end.
[[nodiscard]] SealLifeTimes SealLifeAt(f64 since, f64 toEnd, f32 spinScale);
```

`SealLifeOpacity`'s doc loses "The caller scales both times by core::Seals::spinScale" and names `SealLifeAt` instead. `seals.yaml`'s header: spin_scale "scales the seals' spins and particle motion (0 to 10; reduce motion lowers it; at 0 nothing moves). Below 1 it also shortens the appear and fade, never lengthens them; at 0 seals appear and go at once."

- [ ] **Step 1: Write the failing tests** (with `ThreeLayers(core::GlowCurve::Linear, false)`: appear 0.3 s, fade 0.4 s)

```cpp
TEST_CASE("reduce motion shortens a seal's appear and fade, never lengthens them") {
    constexpr f64 SINCE = 0.2;
    constexpr f64 TO_END = 0.3;
    CHECK(gfx::SealLifeAt(SINCE, TO_END, 1.0F).since == doctest::Approx(SINCE));
    CHECK(gfx::SealLifeAt(SINCE, TO_END, 2.0F).toEnd == doctest::Approx(TO_END)); // speeding spins up leaves life alone
    CHECK(gfx::SealLifeAt(SINCE, TO_END, 0.5F).since == doctest::Approx(0.4));
    CHECK(gfx::SealLifeAt(SINCE, TO_END, 0.5F).toEnd == doctest::Approx(0.6));
    CHECK(gfx::SealLifeAt(SINCE, TO_END, 0.0F).since == FOREVER);
}

TEST_CASE("a seal shorter than its appear and fade is never fainter under reduced motion") {
    constexpr f64 LIFE = 0.5; // it starts fading before its last layer has appeared
    constexpr u32 STEPS = 10; // every 0.05 s
    const core::SealLook look = ThreeLayers(core::GlowCurve::Linear, false);
    const auto peak = [&look](f32 spinScale) {
        f32 most = 0.0F;
        for (u32 step = 0; step <= STEPS; ++step) {
            const f64 since = LIFE * step / STEPS;
            const gfx::SealLifeTimes life = gfx::SealLifeAt(since, LIFE - since, spinScale);
            for (std::size_t layer = 0; layer < look.layers.size(); ++layer) {
                most = std::max(most, gfx::SealLifeOpacity(look, layer, life.since, life.toEnd));
            }
        }
        return most;
    };
    // Still, reduced, full motion's own and sped up.
    constexpr std::array<f32, 5> SCALES{ { 0.0F, 0.1F, 0.5F, 2.0F, 10.0F } };
    f32 worst = std::numeric_limits<f32>::infinity();
    for (const f32 scale : SCALES) {
        worst = std::min(worst, peak(scale) - peak(1.0F));
    }
    CHECK(worst >= -CLOSE);
}
```

- [ ] **Step 2: Run to verify they fail:** `pixi run project_n test --suite gfx_tests --test seal_draw` (no `SealLifeAt`; with it stubbed as today's multiply, the second case fails at 0.1).
- [ ] **Step 3: Implement `SealLifeAt` and use it in `SealDrawLook`;** spins and particle age keep `spinScale` as they are.
- [ ] **Step 4: Run the gates:** `pixi run project_n test`, `pixi run project_n reference` (unchanged: the pictures draw at spin scale 1), `pixi run project_n lint --range <base>..HEAD`.
- [ ] **Step 5: Commit:** `fix(gfx): keep reduce motion from stretching a seal's appear and fade`

---

### Task 5: text that can't hang: stepped safely, checked where it enters

implementer: sonnet · review: full

**Files:**
- Create: `src/data/internal/text.hpp`, `src/data/text.cpp`
- Modify: `src/gfx/text_layout.cpp` (`WarnMissing`), `src/data/strings.cpp`, `src/data/names.cpp` (`EntryText`), `assets/data/strings.yaml` and `assets/data/names.yaml` headers if they describe what text may hold
- Test: `tests/unit/data/text_tests.cpp` (new), `tests/unit/data/strings_tests.cpp`, `tests/unit/data/names_tests.cpp`, `tests/unit/gfx/text_layout_tests.cpp`

**Interfaces:**
- Produces, in `data::internal` (`text.hpp`):

```cpp
/// Why `text` can't be shown, or nothing: it holds a control character (U+0000 to U+001F, U+007F to U+009F), or isn't
/// well-formed UTF-8 (a stray or missing continuation byte, an overlong form, a surrogate, past U+10FFFF). The reason reads
/// after a subject: "holds U+0007, a control character", "isn't UTF-8 at byte 3".
[[nodiscard]] std::optional<std::string> TextFault(std::string_view text);
```

Libraries checked: utfcpp (BSL-1.0, header-only) and simdutf (Apache-2.0/MIT) validate UTF-8; not taken, as one function of about 30 lines over a few hundred strings at load doesn't earn a new package (a lock entry, a licence record, builds on every preset).

- [ ] **Step 1: Spike S1** (table above); note the result for the Outcome.
- [ ] **Step 2: Write the failing tests**
  - `text_tests.cpp`, `TEST_CASE("text the game can show passes, and each fault is named")`: passes `"Fox"`, `"狐狸"`, `"😀"` (4 bytes), `"{name} Lv. {level}"`; faults: `std::string_view{ "a\0b", 3 }` (U+0000), `"\a"`, `"\n"`, `"\x7F"`, `"\xC2\x85"` (U+0085), `"\xFF"`, `"a\xC3"` (cut short), `"\xC0\xAF"` (overlong), `"\xED\xA0\x80"` (surrogate), `"\xF4\x90\x80\x80"` (past U+10FFFF); each fault's text checked for the code point or byte it names.
  - `strings_tests.cpp`, `TEST_CASE("a string with a NUL, a control character or bytes that aren't UTF-8 is refused, naming its line")`: `en: "a\0b"`, `zh: "a\ab"` (YAML escapes), and raw bytes per S1.
  - `names_tests.cpp`, `TEST_CASE("a name with a NUL or a control character is refused, naming its line")`: on `zh` and on `pinyin`.
  - `text_layout_tests.cpp`, `TEST_CASE("a text holding a NUL or bytes that aren't UTF-8 is laid out")`: `Lay(std::string_view{ "a\0b", 3 }, ACROSS)` and `Lay("a\xFF", ACROSS)` return (the first hangs today).
- [ ] **Step 3: Run to verify they fail:** `timeout 120 pixi run project_n test --suite gfx_tests --test text_layout` (hangs: exit 124), `pixi run project_n test --suite data_tests`.
- [ ] **Step 4: Implement.** `WarnMissing`: when `SDL_StepUTF8` returns 0 with bytes left, take it as U+0000 and step one byte (the font lacks it, so it is warned about once). `ParseStrings`: after the empty check, `FailAt(text, std::format("{}'s {} {}", name, code, *fault))`. `EntryText`: `RefuseNames(node, std::format("an entry of {} has a {} that {}", list, key, *fault))`.
- [ ] **Step 5: Run the gates:** `pixi run project_n test`, `pixi run project_n test --preset linux-clang --sanitizer address --suite fuzz_yaml`, `pixi run project_n lint --range <base>..HEAD`.
- [ ] **Step 6: Commit:** `fix(data): refuse text the game can't show, and step over a NUL when drawing`

---

### Task 6: manifest geometry checked, sprite uploads sized without narrowing

implementer: sonnet · review: full

**Files:**
- Modify: `src/data/manifest.cpp` (`Parse`, `Sprite`, `Scene`), `src/gfx/sprite_block.hpp`, `src/gfx/sprite_block.cpp` (`UPLOAD_ALIGNMENT` moves here), `src/gfx/internal/resources/sprite_array.cpp` (`UploadSprite`)
- Test: `tests/unit/data/manifest_tests.cpp` ("each refusal names its line"'s `CASES`), `tests/unit/gfx/sprite_block_tests.cpp`

**Interfaces:**
- Produces, in `gfx` (`sprite_block.hpp`):

```cpp
/// Where a sprite's upload puts its parts: its colour block, then its field from the next UPLOAD_ALIGNMENT bytes.
struct SpriteUpload { u32 fieldOffset = 0; u32 bytes = 0; };
/// The upload of `colour` (BYTES_PER_TEXEL a texel) and `field` (a byte a texel), worked in u64; refused past a u32.
[[nodiscard]] std::expected<SpriteUpload, core::Error> SpriteUploadOf(const SpriteBlock& colour, const SpriteBlock& field);
```

The reader's new refusals (constants beside `MAX_MIP_LEVELS`: `MAX_PAGE_SIZE = 16384`, `MAX_PAGES = 2048`, D3D12's array limit):
- `page_size` not a power of two: "a 3000-texel page, which isn't a power of two"; over the most: "a 32768-texel page, over 16384"; under `2^(mip_levels - 1)`: "an 8-texel page, under the 16 its 5 mip levels need".
- `pages` 0 or over 2048: "0 pages, not 1 to 2048".
- a region of width or height 0: "{name}'s region is empty".
- a `file` that is empty, starts with `/` or `\`, holds `:` or has a `..` part (split on `/` and `\`): "{name}'s file {file} isn't a path inside the assets folder".
- a scene's empty name: "a scene has no name"; a repeated one: "scene {name} is there twice".

- [ ] **Step 1: Write the failing tests:** one `Case` per refusal above (with its line), plus `"page_size: 128"` → `"page_size: 16384"` with `mip_levels: 15` still parsing (the largest, in its own `TEST_CASE("the largest page and the most pages parse")` with `pages: 2048`). `sprite_block_tests.cpp`, `TEST_CASE("a sprite's upload is its colour block, its field from the next 512 bytes, refused past a u32")`: a 10×20 colour block and 4×4 field (offset 1024, bytes 1040); a colour block of exactly 512 bytes (offset 512, no padding); the largest a 16384 page allows (16384×16384 colour, same field: fits); 32768×32768 (2^32: refused); 65535×65535 (refused, no wrap).
- [ ] **Step 2: Run to verify they fail:** `pixi run project_n test --suite data_tests --test manifest`, `pixi run project_n test --suite gfx_tests --test sprite_block`.
- [ ] **Step 3: Implement;** `UploadSprite` takes its sizes from `SpriteUploadOf` and returns its error naming the sprite's file.
- [ ] **Step 4: Run the gates:** `pixi run project_n test`, `pixi run project_n test --preset linux-clang --sanitizer address --suite fuzz_yaml`, `pixi run project_n reference` (unchanged), `pixi run project_n lint --range <base>..HEAD`.
- [ ] **Step 5: Commit:** `fix(data): refuse a manifest page geometry the GPU can't take`

---

### Task 7: the world map's uploads out of `renderer.cpp`

implementer: sonnet · review: light (a pure move)

**Files:**
- Create: `src/gfx/internal/renderer_impl.hpp` (`struct Renderer::Impl` and the file-local types and helpers its members name: `SceneLoad`, `MeasuredStack`, `StackWidths`, …, as `gfx::internal` declarations where both files need them, defined once), `src/gfx/renderer_world_map.cpp` (`Impl::ViewRect`, `UploadTerrain`, `UploadGround`, `CreateGround`, `UploadRoute`, `UploadClouds`)
- Modify: `src/gfx/renderer.cpp`

No name, signature or behaviour changes; no helper is defined in two files' anonymous namespaces (unity builds would clash).

- [ ] **Step 1: Move the code;** record `renderer.cpp`'s line count before and after in the report.
- [ ] **Step 2: Run the gates:** `pixi run project_n test`, `pixi run project_n reference` (unchanged), `pixi run project_n lint --range <base>..HEAD`; the controller's two release builds after it.
- [ ] **Step 3: Commit:** `refactor(gfx): move the world map's uploads into their own file`

---

### Task 8: the spec's record

implementer: sonnet · review: light

**Files:**
- Modify: `docs/superpowers/specs/2026-11-25-review-mediums-design.md`

- [ ] **Step 1:** R6's paragraph ends **Implemented** (Outcome: R6, below), as R1's does. A new `## Outcome: R6 (implemented)` after the last Outcome: what was built per item (one bullet each), S1's result, the cluster lows closed with their canonicals (GFX-RENDERER-02, GAP1-SWEEP-UP-BACKLOG-VS-CODE-05, DATA-YAML-CORE-13, DATA-YAML-CORE-14), the backlog rows closed (audit 1; the `renderer.cpp` split with its line counts), and that the GPU-side cancel is tested through `Renderer::CancelNextCapture`.
- [ ] **Step 2:** Closing cells: GAP1-SCENE-TRANSITION-FLOW-01, GFX-FEATURES-01, GFX-COMBAT-DRAW-01 (medium table), GFX-TEXT-01, X-UNTRUSTED-INPUT-05 (low table): `fixed (…; Outcome: R6)`.
- [ ] **Step 3:** Rebased on main: if R5's paragraph is already **Implemented**, Order step 5's Status becomes `done` here; otherwise R5's pull request does it.
- [ ] **Step 4:** `pixi run project_n doctor --docs`, `pixi run project_n lint --range <base>..HEAD`; commit `docs(design): record R6, rendering bugs`.
