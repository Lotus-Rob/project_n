#pragma once

/// @file
/// @ingroup gfx
/// What the renderer keeps (`Renderer::Impl`) and the types its members name, shared by the files that implement it.

#include "core/error.hpp"
#include "core/frame.hpp"
#include "core/frame_failures.hpp"
#include "core/jobs.hpp"
#include "core/manifest.hpp"
#include "core/names.hpp"
#include "core/rect.hpp"
#include "core/repeated_failure.hpp"
#include "core/seals.hpp"
#include "core/strings.hpp"
#include "core/types.hpp"
#include "core/ui_colours.hpp"
#include "core/vec2.hpp"
#include "core/world_look.hpp"
#include "core/world_map.hpp"
#include "gfx/cloud_draw.hpp"
#include "gfx/glow_table.hpp"
#include "gfx/ground.hpp"
#include "gfx/internal/features/composite.hpp"
#include "gfx/internal/features/ground.hpp"
#include "gfx/internal/features/line_ribbons.hpp"
#include "gfx/internal/features/meshes.hpp"
#include "gfx/internal/features/ribbons.hpp"
#include "gfx/internal/features/seals.hpp"
#include "gfx/internal/features/sprites.hpp"
#include "gfx/internal/frame/frame.hpp"
#include "gfx/internal/gpu.hpp"
#include "gfx/internal/resources/scene_target.hpp"
#include "gfx/internal/resources/sprite_array.hpp"
#include "gfx/labels.hpp"
#include "gfx/renderer.hpp"
#include "gfx/seal_draw.hpp"
#include "gfx/terrain_draw.hpp"
#include "gfx/text_layout.hpp"
#include "gfx/text_place.hpp"
#include "gfx/uploads.hpp"
#include "gfx/volley_draw.hpp"

#include <SDL3/SDL.h>

#include <array>
#include <bit>
#include <expected>
#include <filesystem>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace gfx::internal {

/// A scene loading: its sprites decode on the job system, then upload a few each frame.
struct SceneLoad {
    /// Starts decoding `missing` on `jobs`, the sprites of `loading` that the atlas lacked.
    SceneLoad(
        core::SceneId loading,
        std::vector<core::atlas::SpriteId> missing,
        const std::filesystem::path& assets,
        const std::shared_ptr<const core::Manifest>& manifest,
        core::Jobs& jobs
    )
      : scene{ loading }
      , sprites{ std::move(missing) }
      , decoded(sprites.size())
      , decoding{ jobs.Start(
            static_cast<u32>(sprites.size()),
            [assets, manifest, names = std::span<const core::atlas::SpriteId>{ sprites }, slots = std::span{ decoded }](
                u32 chunk
            ) { slots[chunk] = internal::DecodeSprite(assets, manifest->Sprite(names[chunk])); }
        ) } {
    }

    /// The scene being loaded.
    core::SceneId scene;
    /// The sprites that were not in the atlas when the load began.
    std::vector<core::atlas::SpriteId> sprites;
    /// A slot per sprite, filled as its decode finishes.
    std::vector<std::expected<internal::DecodedSprite, core::Error>> decoded;
    /// The fields' total time, summed as they upload.
    u64 transformNs = 0;
    /// How many sprites have uploaded.
    std::size_t uploaded = 0;
    /// Last: destroyed first, waiting for the decodes before their slots go.
    core::Jobs::Pending decoding;
};

/// How wide a label stack of one string is laid out, once measured in a frame, in base pixels (a label scales it by its
/// own pixel size: a place name and a creature's label may share a string).
struct MeasuredStack {
    /// The width in base pixels; -1 while unmeasured.
    f32 width = -1.0F;
    /// Whether the layout it was measured from is complete.
    bool complete = false;
};

/// A label stack's widths in a frame, at each count it is measured at.
struct StackWidths {
    /// At the frame's widest count.
    MeasuredStack widest;
    /// At the widest count before it changed.
    MeasuredStack earlier;
};

/// Which count a label's stack text is measured at.
enum class StackCount : u8 {
    Widest,  ///< the frame's widest (WidestCount() of its label count): what a stack's room is kept for
    Earlier, ///< the widest before it last changed: stands in, from the cache only, while the frame's is laid out
};

/// Where a text not yet measured this frame gets its layout.
enum class Laying : u8 {
    CachedOnly, ///< only from the cache, complete, never made: a label laid out at once, without spending the budget
    InBudget,   ///< TextLayout::TryLay(), within the frame's budget: a label's turn
};

/// How many of an upload's instances or quads didn't fit; none when nothing was laid out or copied, as what the GPU holds
/// was built from the same.
using Dropped = std::expected<std::optional<std::size_t>, core::Error>;

} // namespace gfx::internal

namespace gfx {

/// @cond PRIVATE_IMPL
// Doxygen documents only a class it can place in a public scope; Renderer::Impl is private.
struct Renderer::Impl {
    Impl() = default;
    Impl(const Impl&) = delete;
    Impl& operator=(const Impl&) = delete;
    Impl(Impl&&) = delete;
    Impl& operator=(Impl&&) = delete;
    ~Impl() = default;

    /// What a frame or a capture shows, and on a target how large.
    struct Shown {
        const core::Snapshot* snapshot = nullptr;
        std::span<const core::TextItem> extra; // the main thread's texts, drawn after the snapshot's
        HudDraw hud;                           // drawn over everything, in target pixels
        const View* view = nullptr;
        u32 width = 0;
        u32 height = 0;
        bool standalone = false; // a capture: its labels and captions start at their targets, with no frame before it
    };

    // Each is named and sized before anything returns one: MSVC warns (C4686) at the first call of a function returning a
    // `std::array` nothing has instantiated yet.
    /// The bits of a camera's centre and zoom.
    using CameraBitsOf = std::array<u32, 3>;
    static_assert(sizeof(CameraBitsOf) == 3 * sizeof(u32));
    /// The bits of a point's x and y.
    using PointBits = std::array<u32, 2>;
    static_assert(sizeof(PointBits) == 2 * sizeof(u32));

    /// The bits of `camera`'s centre and zoom: equal for the same camera, and never for another.
    [[nodiscard]] static CameraBitsOf CameraBits(const Camera& camera) {
        return {
            { std::bit_cast<u32>(camera.centre.x), std::bit_cast<u32>(camera.centre.y), std::bit_cast<u32>(camera.zoom) }
        };
    }

    /// What the text meshes are built from (PlaceHudLines(), PlaceTexts()), but for the frame clock: the snapshot, the
    /// render clock, the camera on its target, the hovered instance, the fog, the HUD's lines, the main thread's texts, the
    /// settings, the glyphs landed and whether it is a capture. Floats are kept as their bits.
    struct TextKey {
        u64 sequence = 0;
        u64 alpha = 0;
        CameraBitsOf camera{};
        u32 width = 0;
        u32 height = 0;
        std::optional<std::size_t> outlined = std::nullopt;
        u64 fog = 0;
        u32 fogColumns = 0;
        u32 fogRows = 0;
        u64 hudLines = 0; // a hash, 0 while `unhashed`
        u64 extra = 0;    // a hash, 0 while `unhashed`
        u64 unhashed = 0; // UnhashedKeys::Next(): 0 for a hashed key, else a number no other key has
        u64 look = 0;
        u64 landings = 0;
        bool standalone = false;
        [[nodiscard]] bool operator==(const TextKey& other) const = default;
    };
    /// What the overlay's sprites and the ribbons (VolleyDrawing) are built from: the snapshot, the render clock, the
    /// settings, the HUD's bars, the health bars the labels show and whether the scene's sprites are in.
    struct EffectKey {
        u64 sequence = 0;
        u64 alpha = 0;
        u64 look = 0;
        u64 hudBars = 0;   // a hash, 0 while `unhashed`
        u64 barsShown = 0; // a hash, 0 while `unhashed`
        u64 unhashed = 0;  // UnhashedKeys::Next(): 0 for a hashed key, else a number no other key has
        bool held = false;
        [[nodiscard]] bool operator==(const EffectKey& other) const = default;
    };
    /// What the seals (SealDrawing) are built from: the snapshot, the render clock, the settings, whether the showcase
    /// shows and whether the scene's sprites are in.
    struct SealKey {
        u64 sequence = 0;
        u64 alpha = 0;
        u64 look = 0;
        bool showcase = false;
        bool held = false;
        [[nodiscard]] bool operator==(const SealKey& other) const = default;
    };
    /// What the route is built from: the snapshot and the map and look.
    struct RouteKey {
        u64 sequence = 0;
        u64 world = 0;
        [[nodiscard]] bool operator==(const RouteKey& other) const = default;
    };
    /// What the cursor's tile is built from: its centre's bits, if it shows, and the map and look.
    struct CursorKey {
        std::optional<PointBits> centre = std::nullopt;
        u64 world = 0;
        [[nodiscard]] bool operator==(const CursorKey& other) const = default;
    };
    /// What the clouds are built from: the fog frame, the render clock's seconds, the camera on its target, and the map
    /// and look.
    struct CloudKey {
        u64 fog = 0;
        u32 fogColumns = 0;
        u32 fogRows = 0;
        u64 seconds = 0;
        CameraBitsOf camera{};
        u32 width = 0;
        u32 height = 0;
        u64 world = 0;
        [[nodiscard]] bool operator==(const CloudKey& other) const = default;
    };

    /// Once a swapchain texture is acquired, the frame is submitted even on an error: SDL requires it.
    std::expected<void, core::Error> Frame(const internal::Frame& acquired, const Shown& shown, core::Jobs& jobs);
    /// Uploads what the frame draws that the GPU doesn't hold yet: the snapshot's instances when they're new; the overlay's
    /// sprites and the trails (the HUD's bars first, then the bursts, health bars and swords at the render time), the seals,
    /// the texts' quads (the HUD's lines first, drawn last), the route, the cursor's tile and the clouds, each laid out and
    /// copied only when its key (TextKey, EffectKey, SealKey, RouteKey, CursorKey, CloudKey) differs from the one held;
    /// and the glyph fields landed. Then ends the glyph cache's frame, and counts the copies (lastUploads). A recorded copy
    /// counts as uploaded only once its commands are submitted (Submitted()): a dropped buffer must upload again.
    std::expected<void, core::Error> Upload(SDL_GPUCommandBuffer* commands, const Shown& shown, core::Jobs& jobs);
    /// The text meshes' key for `shown`. Its hashes are made only for a frame that can repeat (a paused game or a
    /// capture); a running game's key, which its changing clock never lets match, carries none and equals no other.
    [[nodiscard]] TextKey TextKeyOf(const Shown& shown);
    /// The effects' key for `shown`, hashed as TextKeyOf() is; `held` is whether the scene's sprites are in.
    [[nodiscard]] EffectKey EffectKeyOf(const Shown& shown, bool held);
    /// Whether a frame can draw the same inputs as the one before, so its keys are worth their hashes.
    [[nodiscard]] static bool CanRepeat(const Shown& shown);
    /// Lays out the HUD's lines and the texts into meshVertices and meshRuns, and the health bars' opacities into
    /// barsShown, from nothing for a capture; nothing unless the glyph pages were made (`pagesMade`). Sets textLaid.
    void LayTexts(const Shown& shown, core::Jobs& jobs, bool pagesMade);
    /// Places the overlay's sprites and the trails into volleyDrawing at the render time: the HUD's bars, then the bursts,
    /// health bars (as barsShown says) and swords; none while the scene's sprites aren't in.
    void LayEffects(const Shown& shown, core::Jobs& jobs);
    /// Copies the laid-out texts' quads as `key`'s, none unless the glyph pages and fields were made and copied
    /// (`glyphsCopied`); how many quads didn't fit.
    internal::Dropped UploadTexts(internal::CopyPass& copy, const TextKey& key, bool glyphsCopied);
    /// Lays out and copies the world map's sprites (DrawTerrain()) for the world `shown` shows at its zoom, when it shows the
    /// map and they differ from what the buffer holds; returns how many instances didn't fit.
    std::expected<std::size_t, core::Error> UploadTerrain(internal::CopyPass& copy, const Shown& shown);
    /// Builds and copies the world map's ground field, rivers and roads when the map or the look changed, and works out the
    /// part of the view the ground covers and its uniforms, when `shown` shows the map; nothing of either draws otherwise.
    std::expected<void, core::Error> UploadGround(internal::CopyPass& copy, const Shown& shown);
    /// Creates the world map's ground, river and road pipelines on `gpu`, or says why it couldn't.
    std::expected<void, core::Error> CreateGround(SDL_GPUDevice* gpu);
    /// The world the camera shows, as a rectangle, for the window's size.
    static core::Rect ViewRect(const Shown& shown);
    /// Lays out the route and the cursor tile for the frame and copies each into its buffer when its key changed, none when
    /// neither shows; the route's overflow, if it was laid out.
    internal::Dropped UploadRoute(internal::CopyPass& copy, const Shown& shown);
    /// Lays out the fog's clouds for the view and the render clock and copies them when their key changed, none without
    /// fog on the world map; the buffer's overflow, if they were laid out.
    internal::Dropped UploadClouds(internal::CopyPass& copy, const Shown& shown);
    /// Lays out the snapshot's seals at the render time into sealDrawing, its showcase seals only when `showcase`, and logs
    /// once each seal key the table lacks among those drawn.
    void LaySeals(const core::Snapshot& snapshot, f64 renderTick, bool showcase);
    /// Makes the glyph pages the cache's fields are on.
    std::expected<void, core::Error> MakeGlyphPages();
    /// What `item` says, in the language shown.
    std::string_view TextOf(const core::TextItem& item);
    /// Lays out the texts into meshVertices and meshRuns, in target pixels, unrounded: captions, then the labels as the
    /// label pass places them, then numbers (on `jobs`), so each draws over the one before.
    void PlaceTexts(const Shown& shown, core::Jobs& jobs);
    /// The numbers that start from their creature's label (NumberOrigin), from this frame's labels as placed.
    void FindNumberOrigins();
    /// Each quad of numberPages from meshVertices' quad `firstQuad` on, into meshRuns.
    void AddNumberRuns(u32 firstQuad);
    /// `item`, laid out as `layout`, at its own anchor and size, its colour scaled by `opacity`.
    void PlaceText(const core::TextItem& item, const Layout& layout, f32 opacity);
    /// `item`, a number running top to bottom, shaped and drawn at `pixels`, moved by its scatter and risen by its lift
    /// from its anchor, or from its creature's NumberOrigin. Numbers across are composed instead (PlaceNumbers()).
    void PlaceNumber(const core::TextItem& item);
    /// Puts labelItems into labelInputs. One too small to read goes in only when its name is cached, and measures no
    /// stack text: it covers no room. A readable one whose name and stack text are cached and complete goes in at once;
    /// so does one whose stack text at the widest count isn't but at the earlier count is, which then waits its turn to
    /// lay out the new text. The others wait and take their turns (OrderWaiting()) laying out their name, then their
    /// stack text, within the frame's layout budget, until it is spent: that label and every later one stay out this
    /// frame (or keep the earlier stack width). One the fog hides wholly (FogOpacity() 0) stays out: it would take room
    /// and win overlaps against labels that show.
    void GatherLabels(core::StableId hovered, core::StableId selected);
    /// GatherLabels()' turns: the waiting labels in OrderWaiting()'s order, each laying out what it lacks within the
    /// frame's layout budget, until it is spent.
    void TakeTurns();
    /// The label pass's input for `item`, a label at `priority` whose anchor point is at `anchor` (TextAnchor()), laid out
    /// as `layout`, its stack text measured as `stack`; without one it keeps no room for a stack.
    [[nodiscard]] LabelInput LabelOf(
        const core::TextItem& item,
        core::LabelPriority priority,
        core::Vec2 anchor,
        const Layout& layout,
        std::optional<internal::MeasuredStack> stack
    ) const;
    /// The pixel size `item`, a label or a place's name, is drawn at this frame.
    [[nodiscard]] f32 LabelPixels(const core::TextItem& item) const {
        return item.kind == core::TextKind::Place ? textFrame.placePixels : textFrame.labelPixels;
    }
    /// How wide `item`'s name is as a stack counting `count` (stackCount or earlierStackCount): measured once a frame per
    /// name, direction and count, then kept, laid out as `laying` says the first time; none when that gives no layout.
    [[nodiscard]] std::optional<internal::MeasuredStack> StackOf(
        const core::TextItem& item,
        internal::StackCount count,
        internal::Laying laying
    );
    /// A label, `item`, showing `count` (its name, or the stack with that count) at `opacity` of its colour, its box's
    /// bottom middle at `anchor`, drawn at `pixels`.
    void PlaceLabel(const core::TextItem& item, u32 count, f32 opacity, core::Vec2 anchor, f32 pixels);
    /// `layout` drawn at `pixels` with its `align` point at `anchor`, in `colour`.
    void PlaceLayout(const Layout& layout, core::Vec2 anchor, core::TextAlign align, f32 pixels, u32 colour);
    /// `layout` drawn at `pixels` with its box's top left at `topLeft`, in `colour`, its quads added to the last run when
    /// they share its page and it is openRun or later.
    void PlaceAt(const Layout& layout, core::Vec2 topLeft, f32 pixels, u32 colour);
    /// The HUD's lines, placed first, so the quads' room is theirs before the world's texts take any: the runs before
    /// hudRuns, drawn after every other text.
    void PlaceHudLines(std::span<const HudLine> lines);
    /// How wide a HUD line laid out as `layout` draws, in target pixels at the text scale.
    [[nodiscard]] f32 HudWidth(const Layout& layout) const {
        return layout.width * (HUD_PIXELS * textOptions.scale / SDF_BASE_PIXELS);
    }
    std::expected<void, core::Error> UploadGlyphs(internal::CopyPass& copy);
    /// The command buffer holding the last Upload() was submitted, or failed to be, or was cancelled.
    void Submitted(bool submitted);
    void Report(const std::expected<void, core::Error>& drawn, bool judged);
    void ForgetFailures();
    [[nodiscard]] bool Holds(core::SceneId scene) const;
    /// The world pass into the scene target, fitted to `width` by `height`, then the final pass into `target`.
    std::expected<void, core::Error> DrawPasses(
        SDL_GPUCommandBuffer* commands,
        SDL_GPUTexture* target,
        u32 width,
        u32 height,
        const core::Snapshot& snapshot,
        const View& view
    );
    void DrawWorld(SDL_GPUCommandBuffer* commands, const core::Snapshot& snapshot, const View& view) const;
    /// What every glow of the frame showing `snapshot` as `view` shows it shares.
    [[nodiscard]] internal::GlowFrame GlowFrameOf(const core::Snapshot& snapshot, const View& view) const;
    /// The glow table changed (new effects or palette): the next Upload() copies it again.
    void GlowsChanged();
    void DrawFinal(SDL_GPUCommandBuffer* commands, SDL_GPUTexture* target) const;

    /// Resources: the device and what lasts as long as it.
    SDL_Window* window = nullptr;
    internal::Device device = nullptr; // first: destroyed after everything it made
    internal::Gpu<SDL_Window> claim = nullptr;
    internal::SpriteArray sprites{};
    std::vector<internal::Gpu<SDL_GPUTexture>> glyphPages;
    std::unique_ptr<TextLayout> text = nullptr; // made by Create(): never null after
    std::shared_ptr<const core::Manifest> manifest = nullptr;
    std::shared_ptr<const core::Strings> strings = nullptr;
    std::shared_ptr<const core::Names> names = nullptr; // null until SetNames(): a named label says nothing
    TextOptions textOptions{};
    core::UiColours uiColours{};
    core::Effects effects{};
    core::Seals sealLooks{};                                  // empty until SetSeals(): no seal is drawn
    std::shared_ptr<const core::WorldMap> worldMap = nullptr; // null until SetWorld(): no map is drawn
    core::WorldLook worldLook{};
    std::vector<std::vector<core::Vec2>> roadCurves; // worldMap's, made by SetWorld(): the ribbons and bridges follow them
    std::filesystem::path assets;
    std::vector<bool> resident;
    std::optional<internal::SceneLoad> load = std::nullopt;
    /// Features: what draws, each with its pipelines and buffers.
    internal::SpriteRenderer instances{};
    internal::MeshRenderer meshes{};
    internal::GroundRenderer ground{};     // the world map's painted ground, under everything on it
    internal::LineRibbonRenderer rivers{}; // the world map's rivers, over the ground
    internal::LineRibbonRenderer roads{};  // the world map's roads, over the rivers
    internal::SpriteRenderer terrain{};    // the world map's crossings, stamps and markers (TerrainDrawing)
    internal::SpriteRenderer route{};      // the player's route (TerrainDrawing), over the map
    internal::SpriteRenderer clouds{};     // the fog's clouds (CloudDrawing), over the world's sprites
    internal::SpriteRenderer cursor{};     // the cursor's tile (TerrainDrawing), over the clouds
    internal::SpriteRenderer overlay{};    // the per-frame sprites: swords, bursts and health bars (VolleyDrawing)
    internal::GlowTableBuffer glowTable{};
    internal::FogTexture fog{}; // the world map's fog, which every sprite draw is shaded by
    internal::RibbonRenderer ribbons{};
    internal::SealRenderer seals{}; // with the table's pack
    internal::Compositor compositor{};
    internal::SceneTarget sceneTarget{};
    /// What every text of a frame shares, worked out once a frame by PlaceTexts(): the functions it calls for each text
    /// (TextOf(), LabelOf(), LabelPixels(), StackOf(), PlaceText(), PlaceNumber(), PlaceLabel(), PlaceLayout()) read it
    /// and have no zones, as a zone costs more than one text's work (core/profile.hpp); PlaceTexts()' zone measures them.
    struct TextFrame {
        ClipTransform clip{};
        f32 alpha = 1.0F;
        u32 width = 0;
        u32 height = 0;
        f32 perUnit = 0.0F; // PixelsPerUnit()
        f32 labelPixels = 0.0F;
        f32 placePixels = 0.0F;
        f32 captionPixels = 0.0F;
        f32 numberPixels = 0.0F;
        FogFrame fog{}; // the view's: labels fade by it (FogOpacity())
    };
    TextFrame textFrame{};
    /// Per-frame state: the frame in flight, what its uploads hold, and the failures being counted.
    std::optional<internal::Frame> frame = std::nullopt; // acquired by Acquire(), submitted by Draw()
    bool cancelNextCapture = false;                      // CancelNextCapture(): the next capture is cancelled after its uploads
    HeldUpload<u64> uploaded{};                          // the publish whose instances the storage buffer holds
    /// The glow table's upload: the latest version (effects and palette), and the one the table holds on the GPU.
    u64 glowVersion = 0;
    HeldUpload<u64> glowUploaded{};
    bool reduceFlashing = false;
    TextHold textLaid{}; // how the last LayTexts() left its labels and captions (its keyHeld and standalone unused)
    /// Counts each change to a setting the frame's uploads are built from (SetTextOptions(), SetUiColours(), SetEffects(),
    /// SetSeals(), SetNames(), SetWorld(), SetReduceFlashing()), so a change lays them out again.
    u64 lookVersion = 0;
    UnhashedKeys unhashedKeys; // numbers for the keys made without their hashes
    HeldUpload<TextKey> textUploaded{};
    HeldUpload<EffectKey> overlayUploaded{};
    HeldUpload<EffectKey> ribbonsUploaded{};
    HeldUpload<SealKey> sealsUploaded{};
    HeldUpload<RouteKey> routeUploaded{};
    HeldUpload<CursorKey> cursorUploaded{};
    HeldUpload<CloudKey> cloudsUploaded{};
    std::size_t glyphsRecorded = 0; // of the cache's pending fields, in the command buffer not yet submitted
    std::string number;             // a number's text, made again for each
    NameTexts nameTexts;            // the NPC names this frame's labels show, each composed once
    std::unordered_map<u64, internal::StackWidths> measuredNames; // a named label's stack widths per NameKey and direction
    std::vector<std::array<internal::StackWidths, 2>> measured;   // a label stack's widths per string and direction, likewise
    std::string stacked;                                          // a label stack's text, likewise
    u32 stackCount = 0;        // the widest count of the last frame that had labels (WidestCount())
    u32 earlierStackCount = 0; // the widest count before stackCount changed to what it is
    u32 lastUploads = 0;       // Renderer::LastUploads()
    bool presented = false;    // Renderer::Presented()
    bool uploadsCopied = true; // whether the last Frame()'s uploads all copied
    LabelPass labels;
    CaptionFades captionFades;
    std::vector<const core::TextItem*> labelItems; // the frame's labels and place names, in the snapshot's order
    std::vector<WaitingLabel> waitingLabels;       // the labels in labelItems not laid out yet, in their turns
    std::vector<std::size_t> waitingInputs;        // per label in labelItems: its index in labelInputs while it waits
    std::vector<LabelInput> labelInputs;
    std::vector<NumberOrigin> numberOrigins; // by entity: where this frame's tiny creatures' numbers start
    std::vector<u32> numberPages;            // the glyph page of each quad PlaceNumbers() placed this frame
    std::vector<std::size_t> numberQuads;    // PlaceNumbers()' scratch: each chunk's first quad
    std::vector<MeshVertex> meshVertices;
    std::vector<internal::MeshRun> meshRuns;
    /// What the terrain's buffer holds is what TerrainDrawing laid out for the tiles `span` reaches at `zoom` (stamps thin
    /// out with it) and the map and look `version` counts (SetWorld()): laid out and copied again only when that changes.
    /// Held once its commands are submitted.
    struct TerrainKey {
        core::TileSpan span;
        f32 zoom = 1.0F;
        u64 version = 0;
        [[nodiscard]] bool operator==(const TerrainKey& other) const {
            return version == other.version && std::bit_cast<u32>(zoom) == std::bit_cast<u32>(other.zoom) &&
                   span.firstColumn == other.span.firstColumn && span.lastColumn == other.span.lastColumn &&
                   span.firstRow == other.span.firstRow && span.lastRow == other.span.lastRow;
        }
    };
    TerrainDrawing terrainDrawing;                        // the last layout, which the buffer holds when terrainShown
    std::optional<TerrainKey> terrainLaid = std::nullopt; // what terrainDrawing was laid out for
    HeldUpload<TerrainKey> terrainUploaded{};
    u64 worldVersion = 0;
    TerrainDrawing routeDrawing;  // the route as last laid out, which its buffer holds when routeShown
    TerrainDrawing targetDrawing; // the cursor tile as last laid out, which its buffer holds when targetShown
    CloudDrawing cloudDrawing;    // the clouds as last laid out, which their buffer holds when cloudsShown
    bool targetShown = false;     // whether this frame draws the cursor's tile
    bool cloudsShown = false;     // whether this frame draws the clouds
    std::optional<core::Vec2> targetTile = std::nullopt; // SetTargetTile(): the cursor tile's centre, if it shows
    bool routeShown = false;                             // whether this frame draws the route buffer: it holds something
    bool terrainShown = false; // whether this frame draws the terrain: the snapshot shows the map and its buffer is current
    std::optional<core::Rect> groundQuad =
        std::nullopt;                    // the part of this frame's view the ground, rivers and roads cover, if any
    GroundUniforms groundUniforms{};     // what this frame's ground is painted by
    GroundUniforms veilUniforms{};       // what this frame's veil is painted by
    GroundUniforms cloudShadeUniforms{}; // what this frame's shade under the clouds is painted by
    // The map and look version and whether paper alone was asked for when the three uniforms were last made.
    std::optional<std::pair<u64, bool>> groundUniformsFor = std::nullopt;
    VolleyDrawing volleyDrawing;             // the health bars and swords as last placed at the render time, and the HUD's bars
    SealDrawing sealDrawing;                 // the seals as last laid out at the render time
    std::vector<core::SealKey> sealsMissing; // the seal keys the table lacked, each logged once
    std::size_t hudRuns = 0;                 // meshRuns' first runs, which draw the HUD's lines
    std::size_t openRun = 0;                 // the first of meshRuns a quad may join: none of the HUD's takes the world's texts
    std::vector<BarShown> barsShown;         // by entity: how much of each creature's health bar shows, from its label
    core::FrameFailures failures;
    bool failAcquires = false; // `--fail-frames`
    core::RepeatedFailure overflows;
    core::RepeatedFailure meshOverflows;
    core::RepeatedFailure overlayOverflows;
    core::RepeatedFailure terrainOverflows;
    core::RepeatedFailure routeOverflows;
    core::RepeatedFailure cloudOverflows;
    core::RepeatedFailure ribbonOverflows;
    core::RepeatedFailure swordOverflows;
    core::RepeatedFailure sealOverflows;
    core::RepeatedFailure tinySealFailures;
    core::RepeatedFailure sealQuadOverflows;
    core::RepeatedFailure sealParticleOverflows;
    core::RepeatedFailure uploadFailures;
};

/// @endcond

} // namespace gfx
