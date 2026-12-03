#include "gfx/renderer.hpp"

#include "core/assert.hpp"
#include "core/cxx23.hpp" // IWYU pragma: keep
#include "core/frame_failures.hpp"
#include "core/log.hpp"
#include "core/profile.hpp"
#include "core/repeated_failure.hpp"
#include "core/road_curve.hpp"
#include "core/tick_clock.hpp"
#include "gfx/cloud_draw.hpp"
#include "gfx/glow_table.hpp"
#include "gfx/internal/features/composite.hpp"
#include "gfx/internal/features/ground.hpp"
#include "gfx/internal/features/line_ribbons.hpp"
#include "gfx/internal/features/meshes.hpp"
#include "gfx/internal/features/ribbons.hpp"
#include "gfx/internal/features/seals.hpp"
#include "gfx/internal/features/sprites.hpp"
#include "gfx/internal/frame/frame.hpp"
#include "gfx/internal/gpu.hpp"
#include "gfx/internal/renderer_impl.hpp"
#include "gfx/internal/resources/scene_target.hpp"
#include "gfx/internal/resources/sprite_array.hpp"
#include "gfx/labels.hpp"
#include "gfx/route_draw.hpp"
#include "gfx/seal_draw.hpp"
#include "gfx/sprite_block.hpp"
#include "gfx/terrain_draw.hpp"
#include "gfx/text_layout.hpp"
#include "gfx/text_place.hpp"
#include "gfx/uploads.hpp"
#include "gfx/volley_draw.hpp"
#include "platform/clock.hpp"

#include <SDL3/SDL.h>

namespace gfx {

namespace {

#ifdef NDEBUG
constexpr bool DEBUG_MODE = false;
#else
constexpr bool DEBUG_MODE = true; // SDL_GPU's validation, in debug builds only
#endif

/// Ink on dark paper, behind the scene where a window wider or taller than the reference shows past it.
/// Linear values, which the composite encodes to about (0.08, 0.08, 0.09).
constexpr SDL_FColor BACKDROP{ .r = 0.0072F, .g = 0.0072F, .b = 0.0085F, .a = 1.0F };

/// A text's shadow falls this many base pixels down and right of it, scaling with the text.
constexpr f32 TEXT_SHADOW_BASE_PIXELS = 2.0F;
/// Clip space spans this much across either axis.
constexpr f32 CLIP_SPAN = 2.0F;

std::string_view PresentModeName(SDL_GPUPresentMode mode) {
    if (mode == SDL_GPU_PRESENTMODE_MAILBOX) {
        return "mailbox";
    }
    return mode == SDL_GPU_PRESENTMODE_IMMEDIATE ? "immediate" : "vsync";
}

/// Logs the first of a run of uploads that left `dropped` of `what` out, past the buffer's `limit`, and the first after
/// such a run that fitted.
void ReportOverflow(core::RepeatedFailure& overflows, std::size_t dropped, std::string_view what, u32 limit) {
    PN_PROFILE_ZONE();
    if (dropped > 0) {
        if (overflows.Fail()) {
            PN_LOG_WARNING("{} {} past the buffer's {} aren't drawn", dropped, what, limit);
        }
    }
    else if (const u64 overflowed = overflows.Succeed(); overflowed > 0) {
        PN_LOG_INFO("the {} fit again, after {} uploads that didn't", what, overflowed);
    }
}

/// Logs, once until they draw again, seals DrawSeals() left out for a size too small to lay out: `tiny` this frame.
void ReportTinySeals(core::RepeatedFailure& failures, std::size_t tiny) {
    PN_PROFILE_ZONE();
    if (tiny > 0) {
        if (failures.Fail()) {
            PN_LOG_WARNING("{} seals too small to lay out (a size that isn't a normal float) aren't drawn", tiny);
        }
    }
    else if (const u64 failed = failures.Succeed(); failed > 0) {
        PN_LOG_INFO("every seal is large enough to draw again, after {} frames that weren't", failed);
    }
}

/// The transform that places target pixels (x right, y down from the top left) on a target `width` by `height` pixels.
ClipTransform PixelsToClip(u32 width, u32 height) {
    return { .scaleX = CLIP_SPAN / static_cast<f32>(width),
             .scaleY = -CLIP_SPAN / static_cast<f32>(height),
             .offsetX = -1.0F,
             .offsetY = 1.0F };
}

/// A glyph page: R8 distance fields, cleared to 0 (far outside any glyph) in a command buffer of its own, submitted at
/// once, so the padding around its fields reads as nothing whatever happens to the frame that needed it.
std::expected<internal::Gpu<SDL_GPUTexture>, core::Error> CreateGlyphPage(SDL_GPUDevice* device) {
    SDL_GPUTextureCreateInfo info{};
    info.type = SDL_GPU_TEXTURETYPE_2D;
    info.format = SDL_GPU_TEXTUREFORMAT_R8_UNORM;
    info.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER | SDL_GPU_TEXTUREUSAGE_COLOR_TARGET; // a target only to be cleared
    info.width = GLYPH_PAGE_SIZE;
    info.height = GLYPH_PAGE_SIZE;
    info.layer_count_or_depth = 1;
    info.num_levels = 1;
    info.props = SDL_CreateProperties();
    SDL_SetStringProperty(info.props, SDL_PROP_GPU_TEXTURE_CREATE_NAME_STRING, "glyph page");
    internal::Gpu<SDL_GPUTexture> page{ SDL_CreateGPUTexture(device, &info), { device } };
    SDL_DestroyProperties(info.props);
    SDL_GPUCommandBuffer* commands = page == nullptr ? nullptr : SDL_AcquireGPUCommandBuffer(device);
    if (commands == nullptr) {
        return std::unexpected{ core::Error{ std::format("a glyph page wasn't created: {}", SDL_GetError()) } };
    }
    SDL_GPUColorTargetInfo target{};
    target.texture = page.get();
    target.load_op = SDL_GPU_LOADOP_CLEAR;
    target.store_op = SDL_GPU_STOREOP_STORE;
    SDL_EndGPURenderPass(SDL_BeginGPURenderPass(commands, &target, 1, nullptr));
    if (!SDL_SubmitGPUCommandBuffer(commands)) {
        return std::unexpected{ core::Error{ std::format("a glyph page wasn't cleared: {}", SDL_GetError()) } };
    }
    return page;
}
/// SplitMix64's finaliser: every bit of `value` moves every bit of the result. The simulation's own (core/random.hpp)
/// stays its own, so a key of what a frame draws never ties the game's random numbers to the renderer.
[[nodiscard]] constexpr u64 Mixed(u64 value) {
    constexpr u64 MULTIPLIER_1 = 0xbf58'476d'1ce4'e5b9ULL;
    constexpr u64 MULTIPLIER_2 = 0x94d0'49bb'1331'11ebULL;
    constexpr u32 SHIFT_1 = 30;
    constexpr u32 SHIFT_2 = 27;
    constexpr u32 SHIFT_3 = 31;
    value = (value ^ (value >> SHIFT_1)) * MULTIPLIER_1;
    value = (value ^ (value >> SHIFT_2)) * MULTIPLIER_2;
    return value ^ (value >> SHIFT_3);
}

/// A hash of what `parts` say: the same for the same parts, and for different ones only by a 2^-64 chance.
class Hash {
public:
    void Add(u64 value) {
        constexpr u64 GOLDEN = 0x9e37'79b9'7f4a'7c15ULL; // keeps a zero part from vanishing
        m_value = Mixed(m_value ^ Mixed(value + GOLDEN));
    }
    void Add(f32 value) {
        Add(u64{ std::bit_cast<u32>(value) });
    }
    void Add(core::Vec2 value) {
        Add(value.x);
        Add(value.y);
    }
    void Add(std::string_view text) {
        Add(u64{ text.size() });
        Add(u64{ std::hash<std::string_view>{}(text) });
    }
    [[nodiscard]] u64 Value() const {
        return m_value;
    }

private:
    u64 m_value = 0;
};

// Each HashOf() takes its type apart with a structured binding, which stops compiling when a field is added: a new field
// must join the hash, or a change to it alone would draw the picture held from before.

/// A hash of the HUD's lines, every field of each.
u64 HashOf(std::span<const HudLine> lines) {
    Hash hash;
    hash.Add(u64{ lines.size() });
    for (const HudLine& line : lines) {
        const auto& [text, topLeft, colour, alignRight] = line;
        hash.Add(text);
        hash.Add(topLeft);
        hash.Add(u64{ colour });
        hash.Add(u64{ alignRight });
    }
    return hash.Value();
}

/// A hash of the HUD's bars, every field of each.
u64 HashOf(std::span<const HudBar> bars) {
    Hash hash;
    hash.Add(u64{ bars.size() });
    for (const HudBar& bar : bars) {
        const auto& [topLeft, size, fraction, fill, background] = bar;
        hash.Add(topLeft);
        hash.Add(size);
        hash.Add(fraction);
        hash.Add(u64{ fill });
        hash.Add(u64{ background });
    }
    return hash.Value();
}

/// A hash of how much of each health bar shows, every field of each.
u64 HashOf(std::span<const BarShown> bars) {
    Hash hash;
    hash.Add(u64{ bars.size() });
    for (const BarShown& bar : bars) {
        const auto& [entity, opacity] = bar;
        hash.Add(u64{ std::to_underlying(entity) });
        hash.Add(opacity);
    }
    return hash.Value();
}

/// A hash of texts, every field of each.
u64 HashOf(std::span<const core::TextItem> texts) {
    Hash hash;
    hash.Add(u64{ texts.size() });
    for (const core::TextItem& item : texts) {
        const auto& [kind, string, npcName, value, sign, previous, current, offset, scatter, lift, opacity, entity, height, nameKey, priority, fog, colour, align, direction] =
            item;
        hash.Add(u64{ std::to_underlying(kind) });
        hash.Add(u64{ std::to_underlying(string) });
        hash.Add(u64{ npcName.has_value() });
        if (npcName) {
            const auto& [surname, first, second] = *npcName;
            hash.Add(u64{ surname });
            hash.Add(u64{ first });
            hash.Add(u64{ second });
        }
        hash.Add(std::bit_cast<u64>(value));
        hash.Add(u64{ std::to_underlying(sign) });
        hash.Add(previous);
        hash.Add(current);
        hash.Add(offset);
        hash.Add(scatter);
        hash.Add(lift);
        hash.Add(opacity);
        hash.Add(u64{ std::to_underlying(entity) });
        hash.Add(height);
        hash.Add(u64{ nameKey });
        hash.Add(u64{ std::to_underlying(priority) });
        hash.Add(u64{ std::to_underlying(fog) });
        hash.Add(u64{ colour });
        hash.Add(u64{ std::to_underlying(align) });
        hash.Add(u64{ std::to_underlying(direction) });
    }
    return hash.Value();
}

/// `dropped`, an upload of `key` into what `held` tracks: recorded when it was copied, else forgotten, as a failed upload
/// leaves its buffer drawing nothing until the next succeeds.
template<typename Key>
internal::Dropped KeptAs(HeldUpload<Key>& held, const Key& key, std::expected<std::size_t, core::Error> dropped) {
    if (!dropped) {
        held.Forget();
        return std::unexpected{ std::move(dropped.error()) };
    }
    held.Recorded(key);
    return std::optional{ *dropped };
}

/// ReportOverflow() of an upload that was laid out and copied; nothing for one held from before, which was reported then.
void ReportDropped(core::RepeatedFailure& overflows, const internal::Dropped& dropped, std::string_view what, u32 limit) {
    if (dropped && dropped->has_value()) {
        ReportOverflow(overflows, **dropped, what, limit);
    }
}

/// A waiting label's index in the frame's label inputs while it hasn't gone in.
constexpr std::size_t NOT_IN = std::numeric_limits<std::size_t>::max();

/// `item`'s label priority, raised to the hovered or selected priority when it names those.
core::LabelPriority PriorityOf(const core::TextItem& item, core::StableId hovered, core::StableId selected) {
    if (item.entity != core::StableId{} && item.entity == selected) {
        return core::LabelPriority::Selected;
    }
    if (item.entity != core::StableId{} && item.entity == hovered) {
        return std::max(item.priority, core::LabelPriority::Hovered);
    }
    return item.priority;
}

} // namespace

std::expected<void, core::Error> Renderer::Impl::Upload(SDL_GPUCommandBuffer* commands, const Shown& shown, core::Jobs& jobs) {
    PN_PROFILE_ZONE();
    const core::Snapshot& snapshot = *shown.snapshot;
    const bool held = Holds(snapshot.scene);
    const bool newInstances = !uploaded.Holds(snapshot.sequence) && held;
    std::expected<void, core::Error> glyphs = MakeGlyphPages();
    const TextKey textKey = TextKeyOf(shown);
    TextHold hold = textLaid;
    hold.keyHeld = glyphs.has_value() && textUploaded.Holds(textKey);
    hold.standalone = textKey.standalone;
    const bool newTexts = !RepeatsTexts(hold);
    if (newTexts) {
        LayTexts(shown, jobs, glyphs.has_value());
    }
    else {
        // The next layout steps its fades by the time since this frame, not since the last layout.
        labels.Hold(shown.view->frameClock);
        captionFades.Hold(shown.view->frameClock);
    }
    const EffectKey effectKey = EffectKeyOf(shown, held);
    const bool newEffects = !overlayUploaded.Holds(effectKey) || !ribbonsUploaded.Holds(effectKey);
    const SealKey sealKey{ .sequence = snapshot.sequence,
                           .alpha = std::bit_cast<u64>(shown.view->alpha),
                           .look = lookVersion,
                           .showcase = shown.view->showcase,
                           .held = held };
    const bool newSeals = !sealsUploaded.Holds(sealKey);
    if (newEffects) {
        LayEffects(shown, jobs);
    }
    if (newSeals) {
        sealDrawing.Clear();
        if (held) {
            LaySeals(snapshot, core::RenderTick(snapshot.simulationTick, shown.view->alpha), shown.view->showcase);
        }
    }
    SDL_PushGPUDebugGroup(commands, "upload");
    internal::CopyPass copy{ .pass = SDL_BeginGPUCopyPass(commands) };
    const std::expected<std::size_t, core::Error> dropped =
        newInstances ? instances.Upload(copy, snapshot.instances) : std::expected<std::size_t, core::Error>{ 0 };
    std::expected<void, core::Error> glowsCopied{};
    if (!glowUploaded.Holds(glowVersion)) {
        glowsCopied = glowTable.Upload(copy, BuildGlowTable(effects, uiColours));
        if (glowsCopied) {
            glowUploaded.Recorded(glowVersion);
        }
    }
    if (glyphs) {
        glyphs = UploadGlyphs(copy);
    }
    const internal::Dropped quadsDropped = newTexts ? UploadTexts(copy, textKey, glyphs.has_value()) : internal::Dropped{};
    const std::expected<void, core::Error> groundCopied = UploadGround(copy, shown);
    const std::expected<std::size_t, core::Error> terrainDropped = UploadTerrain(copy, shown);
    const internal::Dropped routeDropped = UploadRoute(copy, shown);
    const internal::Dropped cloudsDropped = UploadClouds(copy, shown);
    internal::Dropped overlayDropped{};
    internal::Dropped ribbonsDropped{};
    if (newEffects) {
        overlayDropped = KeptAs(overlayUploaded, effectKey, overlay.Upload(copy, volleyDrawing.instances));
        ribbonsDropped = KeptAs(ribbonsUploaded, effectKey, ribbons.Upload(copy, volleyDrawing.ribbons));
    }
    const internal::Dropped sealQuadsDropped =
        newSeals ? KeptAs(sealsUploaded, sealKey, seals.Upload(copy, sealDrawing)) : internal::Dropped{};
    const std::expected<void, core::Error> fogCopied = fog.Update(copy, shown.view->fog, worldLook.fog);
    SDL_EndGPUCopyPass(copy.pass);
    SDL_PopGPUDebugGroup(commands);
    lastUploads = copy.copies;
    text->EndFrame(jobs, shown.view->frameClock);
    ReportDropped(meshOverflows, quadsDropped, "text quads", MAX_MESH_QUADS);
    if (terrainDropped) {
        ReportOverflow(terrainOverflows, *terrainDropped, "terrain instances", MAX_TERRAIN_INSTANCES);
    }
    ReportDropped(routeOverflows, routeDropped, "route instances", MAX_ROUTE_INSTANCES);
    ReportDropped(cloudOverflows, cloudsDropped, "cloud instances", MAX_CLOUD_INSTANCES);
    ReportDropped(overlayOverflows, overlayDropped, "overlay instances", MAX_OVERLAY_INSTANCES);
    if (newEffects) {
        // Swords left out whole by DrawVolleys(), where the overlay's or the trails' room ran out, whichever is less.
        ReportOverflow(swordOverflows, volleyDrawing.droppedSwords, "flying swords", static_cast<u32>(MAX_DRAWN_SWORDS));
    }
    ReportDropped(ribbonOverflows, ribbonsDropped, "ribbon quads", MAX_RIBBON_QUADS);
    if (newSeals) {
        // Seals left out whole by DrawSeals(), past the frame's room, particles past a seal's, and quads past the buffer's.
        ReportOverflow(sealOverflows, sealDrawing.droppedSeals, "seals", static_cast<u32>(MAX_SEALS_DRAWN));
        ReportTinySeals(tinySealFailures, sealDrawing.tinySeals);
        ReportOverflow(sealParticleOverflows, sealDrawing.droppedParticles, "seal particles", core::MAX_SEAL_PARTICLES);
    }
    ReportDropped(sealQuadOverflows, sealQuadsDropped, "seal quads", MAX_SEAL_QUADS);
    std::expected<void, core::Error> instancesCopied{};
    if (newInstances && dropped) {
        uploaded.Recorded(snapshot.sequence);
        ReportOverflow(overflows, *dropped, "sprite instances", internal::MAX_INSTANCES);
    }
    else if (newInstances) {
        instancesCopied = std::unexpected{ dropped.error() }; // not marked uploaded: the next frame tries again
    }
    const auto copied = [](std::size_t /*dropped*/) {};
    const auto laid = [](std::optional<std::size_t> /*dropped*/) {};
    return core::Combine(
        core::Combine(
            core::Combine(core::Combine(core::Combine(instancesCopied, glowsCopied), glyphs), quadsDropped.transform(laid)),
            core::Combine(fogCopied, groundCopied)
        ),
        core::Combine(
            core::Combine(overlayDropped.transform(laid), ribbonsDropped.transform(laid)),
            core::Combine(
                sealQuadsDropped.transform(laid),
                core::Combine(
                    core::Combine(terrainDropped.transform(copied), routeDropped.transform(laid)), cloudsDropped.transform(laid)
                )
            )
        )
    );
}

Renderer::Impl::EffectKey Renderer::Impl::EffectKeyOf(const Shown& shown, bool held) {
    const bool repeats = CanRepeat(shown);
    return { .sequence = shown.snapshot->sequence,
             .alpha = std::bit_cast<u64>(shown.view->alpha),
             .look = lookVersion,
             .hudBars = repeats ? HashOf(shown.hud.bars) : 0,
             .barsShown = repeats ? HashOf(barsShown) : 0,
             .unhashed = unhashedKeys.Next(repeats),
             .held = held };
}

bool Renderer::Impl::CanRepeat(const Shown& shown) {
    return shown.standalone || shown.snapshot->paused;
}

Renderer::Impl::TextKey Renderer::Impl::TextKeyOf(const Shown& shown) {
    PN_PROFILE_ZONE();
    const View& view = *shown.view;
    const bool repeats = CanRepeat(shown);
    return { .sequence = shown.snapshot->sequence,
             .alpha = std::bit_cast<u64>(view.alpha),
             .camera = CameraBits(view.camera),
             .width = shown.width,
             .height = shown.height,
             .outlined = view.outlined,
             .fog = view.fog.revision,
             .fogColumns = view.fog.columns,
             .fogRows = view.fog.rows,
             .hudLines = repeats ? HashOf(shown.hud.lines) : 0,
             .extra = repeats ? HashOf(shown.extra) : 0,
             .unhashed = unhashedKeys.Next(repeats),
             .look = lookVersion,
             .landings = text->Landings(),
             .standalone = shown.standalone };
}

internal::Dropped Renderer::Impl::UploadTexts(internal::CopyPass& copy, const TextKey& key, bool glyphsCopied) {
    PN_PROFILE_ZONE();
    // Without the glyph fields they draw from, the texts are left out, and laid out again next frame.
    internal::Dropped dropped = KeptAs(
        textUploaded,
        key,
        meshes.Upload(copy, glyphsCopied ? std::span<const MeshVertex>{ meshVertices } : std::span<const MeshVertex>{})
    );
    if (!glyphsCopied) {
        textUploaded.Forget();
    }
    return dropped;
}

void Renderer::Impl::LayEffects(const Shown& shown, core::Jobs& jobs) {
    PN_PROFILE_ZONE();
    const core::Snapshot& snapshot = *shown.snapshot;
    volleyDrawing.Clear();
    if (!Holds(snapshot.scene)) {
        return;
    }
    const auto alpha = static_cast<f32>(shown.view->alpha);
    DrawHudBars(shown.hud.bars, *manifest, volleyDrawing);
    DrawFlashes(
        snapshot.flashes,
        core::RenderTick(snapshot.simulationTick, shown.view->alpha),
        *manifest,
        uiColours,
        effects,
        volleyDrawing
    );
    DrawHealthBars(snapshot.healthBars, barsShown, alpha, *manifest, uiColours, effects, volleyDrawing);
    DrawVolleys(
        snapshot.volleys,
        snapshot.volleyTargets,
        snapshot.simulationTick,
        alpha,
        *manifest,
        uiColours,
        effects,
        jobs,
        volleyDrawing
    );
}

void Renderer::Impl::LayTexts(const Shown& shown, core::Jobs& jobs, bool pagesMade) {
    PN_PROFILE_ZONE();
    // A picture stands alone: its labels and captions start at their targets, not fading from the picture before.
    if (shown.standalone) {
        labels = LabelPass{};
        captionFades = CaptionFades{};
    }
    meshVertices.clear();
    meshRuns.clear();
    barsShown.clear();
    textLaid = { .labelsWaiting = true, .pagesMissing = true }; // without glyph pages nothing is laid out, so nothing repeats
    // The HUD first in both buffers, so an overflow drops the world's texts and effects, never it.
    openRun = 0;
    if (pagesMade) {
        PlaceHudLines(shown.hud.lines);
    }
    hudRuns = meshRuns.size();
    openRun = hudRuns;
    if (pagesMade) {
        PlaceTexts(shown, jobs);
        textLaid = { .labelsSettled = labels.Settled(),
                     .captionsSettled = captionFades.Settled(),
                     .labelsWaiting = !waitingLabels.empty() };
    }
}

void Renderer::Impl::LaySeals(const core::Snapshot& snapshot, f64 renderTick, bool showcase) {
    PN_PROFILE_ZONE();
    for (const core::Seal& seal : snapshot.seals) {
        if ((showcase || !seal.showcase) && sealLooks.Find(seal.key) == nullptr &&
            !std::ranges::contains(sealsMissing, seal.key)) {
            sealsMissing.push_back(seal.key);
            PN_LOG_WARNING("a seal (key {:#018x}) isn't in seals.yaml, so it draws nothing", seal.key);
        }
    }
    // The render clock's whole tick: a seal is in play from its start tick to the tick before its end.
    const u64 wholeTick = renderTick > 0.0 ? static_cast<u64>(std::floor(renderTick)) : 0;
    DrawSeals(
        snapshot.seals,
        sealLooks,
        seals.Pack(),
        uiColours,
        renderTick / static_cast<f64>(core::TICKS_PER_SECOND),
        wholeTick,
        showcase,
        sealDrawing
    );
}

std::expected<void, core::Error> Renderer::Impl::MakeGlyphPages() {
    PN_PROFILE_ZONE();
    while (glyphPages.size() < text->Pages()) {
        std::expected<internal::Gpu<SDL_GPUTexture>, core::Error> made = CreateGlyphPage(device.get());
        if (!made) {
            return std::unexpected{ std::move(made.error()) };
        }
        glyphPages.push_back(std::move(*made));
    }
    return {};
}

std::string_view Renderer::Impl::TextOf(const core::TextItem& item) {
    if (item.npcName) {
        return nameTexts.Of(names.get(), *item.npcName, textOptions.language);
    }
    if (item.kind != core::TextKind::Number) {
        return strings->Text(item.string, textOptions.language);
    }
    number.clear();
    std::format_to(std::back_inserter(number), "{}{}", item.sign == core::NumberSign::Plus ? "+" : "", item.value);
    return number;
}

void Renderer::Impl::PlaceTexts(const Shown& shown, core::Jobs& jobs) {
    PN_PROFILE_ZONE();
    nameTexts.Clear(); // a name is composed once a frame at most, in the language the frame shows
    const core::Snapshot& snapshot = *shown.snapshot;
    const auto idOf = [&snapshot](std::optional<std::size_t> instance) {
        return instance && *instance < snapshot.ids.size() ? snapshot.ids[*instance] : core::StableId{};
    };
    const core::StableId hovered = idOf(shown.view->outlined);
    const core::StableId selected = idOf(snapshot.selected);
    const f32 perUnit = PixelsPerUnit(shown.view->camera, shown.width, shown.height);
    textFrame = { .clip = WorldToClip(shown.view->camera, shown.width, shown.height),
                  .alpha = static_cast<f32>(shown.view->alpha),
                  .width = shown.width,
                  .height = shown.height,
                  .perUnit = perUnit,
                  .labelPixels = TextPixels(core::TextKind::Label, perUnit, textOptions.scale),
                  .placePixels = TextPixels(core::TextKind::Place, perUnit, textOptions.scale),
                  .captionPixels = TextPixels(core::TextKind::Caption, perUnit, textOptions.scale),
                  .numberPixels = TextPixels(core::TextKind::Number, perUnit, textOptions.scale),
                  .fog = shown.view->fog };
    const f32 captionOpacity = CaptionOpacity(textFrame.captionPixels, textOptions.scale);
    labelItems.clear();
    captionFades.Begin(shown.view->frameClock);
    for (const std::span<const core::TextItem> texts : { std::span<const core::TextItem>{ snapshot.texts }, shown.extra }) {
        for (const core::TextItem& item : texts) {
            if (item.kind == core::TextKind::Caption) {
                const Layout& layout = text->Lay(TextOf(item), item.direction);
                PlaceText(item, layout, captionOpacity * captionFades.Opacity(item.string, layout.complete));
            }
            else if (item.kind == core::TextKind::Label || item.kind == core::TextKind::Place) {
                labelItems.push_back(&item);
            }
        }
    }
    GatherLabels(hovered, selected);
    // The travellers' names keep off the player's cultivator's body, which the first Player label names.
    std::optional<core::Rect> body = std::nullopt;
    const auto player =
        std::ranges::find(labelItems, core::LabelPriority::Player, [](const core::TextItem* item) { return item->priority; });
    if (player != labelItems.end()) {
        body = KeptClearBox(labelInputs, (*player)->entity, [&](core::StableId entity) {
            return ScreenBoxOf(snapshot, entity, textFrame.clip, textFrame.alpha, shown.width, shown.height);
        });
    }
    // A label whose item has gone draws as the pass kept it, fading out.
    for (const PlacedLabel& placed :
         labels.Place(labelInputs, shown.width, shown.height, shown.view->frameClock, textOptions.scale, body)) {
        const core::TextItem& item = placed.label->item;
        const f32 pixels = placed.label->pixels;
        const f32 opacity = placed.opacity * FogOpacity(item, textFrame.fog, textFrame.alpha);
        PlaceLabel(item, placed.previous, opacity * (1.0F - placed.change), placed.anchor, pixels);
        PlaceLabel(item, placed.count, opacity * placed.change, placed.anchor, pixels);
        barsShown.push_back({ .entity = placed.label->entity, .opacity = BarOpacity(placed) });
    }
    std::ranges::sort(barsShown, {}, [](const BarShown& bar) { return std::to_underlying(bar.entity); });
    FindNumberOrigins();
    const NumberPlacement placement{ .face = NumberFaceOf(*text),
                                     .clip = textFrame.clip,
                                     .alpha = textFrame.alpha,
                                     .width = textFrame.width,
                                     .height = textFrame.height,
                                     .pixels = textFrame.numberPixels,
                                     .origins = numberOrigins };
    const auto firstQuad = static_cast<u32>(meshVertices.size() / QUAD_VERTICES);
    numberPages.clear();
    const std::array<std::span<const core::TextItem>, 2> sources{ { snapshot.texts, shown.extra } };
    for (const std::span<const core::TextItem> texts : sources) {
        PlaceNumbers(texts, placement, jobs, meshVertices, numberPages, numberQuads);
    }
    AddNumberRuns(firstQuad);
    // No number runs down so far; one that does is shaped, after those across.
    for (const std::span<const core::TextItem> texts : sources) {
        for (const core::TextItem& item : texts) {
            if (item.kind == core::TextKind::Number && item.direction != core::TextDirection::LeftToRight) {
                PlaceNumber(item);
            }
        }
    }
}

void Renderer::Impl::FindNumberOrigins() {
    PN_PROFILE_ZONE();
    numberOrigins.clear();
    for (const LabelInput& label : labelInputs) {
        if (TooSmallToSee(label.entityPixels)) {
            // From the top of its label's box, so its numbers rise off the label rather than over its text.
            if (const std::optional<core::Vec2> bottom = labels.Anchor(label.entity)) {
                numberOrigins.push_back({ .entity = label.entity, .start = { .x = bottom->x, .y = bottom->y - label.height } });
            }
        }
    }
    std::ranges::sort(numberOrigins, {}, &NumberOrigin::entity);
}

void Renderer::Impl::AddNumberRuns(u32 firstQuad) {
    PN_PROFILE_ZONE();
    u32 quad = firstQuad;
    for (const u32 pageIndex : numberPages) {
        SDL_GPUTexture* const page = glyphPages.at(pageIndex).get();
        if (meshRuns.size() <= openRun || meshRuns.back().page != page) {
            meshRuns.push_back({ .page = page, .firstQuad = quad, .quads = 0 });
        }
        ++meshRuns.back().quads;
        ++quad;
    }
}

void Renderer::Impl::PlaceNumber(const core::TextItem& item) {
    if (item.opacity <= 0.0F) {
        return;
    }
    const f32 pixels = textFrame.numberPixels;
    const auto origin = std::ranges::lower_bound(numberOrigins, item.entity, {}, &NumberOrigin::entity);
    core::Vec2 start = origin != numberOrigins.end() && origin->entity == item.entity
                           ? origin->start
                           : TextAnchor(item, textFrame.clip, textFrame.alpha, textFrame.width, textFrame.height);
    start.x += item.scatter.x * pixels;
    start.y += (item.scatter.y - item.lift) * pixels;
    PlaceLayout(
        text->Lay(TextOf(item), item.direction),
        start,
        item.align,
        pixels,
        TextColour(item, uiColours, textOptions.outline, textOptions.shadow)
    );
}

void Renderer::Impl::GatherLabels(core::StableId hovered, core::StableId selected) {
    PN_PROFILE_ZONE();
    // A stack's count is below the number of labels, so the stack text with that many digits is as wide as any can be:
    // the font's digits are tabular (Noto Sans SC's '0' to '9' are all 555 units wide), so the digits' number decides.
    // Measuring the widest count of that length keeps the text, and so its cached layout, the same while the label
    // count changes by a few each frame. When it gains or loses a digit, every stack text is new at once: the earlier
    // count's stands in until each label's turn lays the new one out, so labels on the screen never wait for theirs.
    if (const u32 widest = WidestCount(static_cast<u32>(labelItems.size())); widest != 0 && widest != stackCount) {
        earlierStackCount = stackCount;
        stackCount = widest;
    }
    measured.assign(strings->text.size(), {});
    measuredNames.clear();
    labelInputs.clear();
    waitingLabels.clear();
    waitingInputs.assign(labelItems.size(), NOT_IN);
    for (std::size_t index = 0; index < labelItems.size(); ++index) {
        const core::TextItem& item = *labelItems[index];
        // One the fog hides wholly would still take room and win overlaps against labels that show.
        if (FogOpacity(item, textFrame.fog, textFrame.alpha) <= 0.0F) {
            continue;
        }
        const core::LabelPriority priority = PriorityOf(item, hovered, selected);
        const core::Vec2 anchor = TextAnchor(item, textFrame.clip, textFrame.alpha, textFrame.width, textFrame.height);
        const Layout* name = text->Cached(TextOf(item), item.direction);
        if (!Readable(LabelPixels(item), textOptions.scale)) {
            // It only fades out, so it isn't worth a turn of the budget, and needs no stack text.
            if (name != nullptr) {
                labelInputs.push_back(LabelOf(item, priority, anchor, *name, std::nullopt));
            }
            continue;
        }
        // A cached layout missing a glyph waits, as its turn makes it again once the glyph has landed.
        const bool named = name != nullptr && name->complete;
        if (const std::optional<internal::MeasuredStack> stack =
                named ? StackOf(item, internal::StackCount::Widest, internal::Laying::CachedOnly) : std::nullopt) {
            labelInputs.push_back(LabelOf(item, priority, anchor, *name, stack));
            continue;
        }
        if (const std::optional<internal::MeasuredStack> earlier =
                named && earlierStackCount != 0 ? StackOf(item, internal::StackCount::Earlier, internal::Laying::CachedOnly)
                                                : std::nullopt) {
            waitingInputs[index] = labelInputs.size();
            labelInputs.push_back(LabelOf(item, priority, anchor, *name, earlier));
        }
        waitingLabels.push_back({ .item = index, .entity = item.entity, .priority = priority, .anchor = anchor });
    }
    TakeTurns();
}

void Renderer::Impl::TakeTurns() {
    constexpr f32 HALF = 0.5F;
    OrderWaiting(
        waitingLabels, { .x = static_cast<f32>(textFrame.width) * HALF, .y = static_cast<f32>(textFrame.height) * HALF }
    );
    for (const WaitingLabel& waiting : waitingLabels) {
        const core::TextItem& item = *labelItems[waiting.item];
        if (const std::size_t input = waitingInputs[waiting.item]; input != NOT_IN) {
            const std::optional<internal::MeasuredStack> stack =
                StackOf(item, internal::StackCount::Widest, internal::Laying::InBudget);
            if (!stack) {
                break; // the budget is spent: the rest keep their turns for the frames after
            }
            // One still missing a glyph would fade the label out; the earlier width serves until it is complete.
            if (stack->complete) {
                LabelInput& label = labelInputs[input];
                label.stackWidth = stack->width * (label.pixels / SDF_BASE_PIXELS);
            }
            continue;
        }
        const Layout* name = text->TryLay(TextOf(item), item.direction);
        const std::optional<internal::MeasuredStack> stack =
            name != nullptr ? StackOf(item, internal::StackCount::Widest, internal::Laying::InBudget) : std::nullopt;
        if (!stack) {
            break;
        }
        labelInputs.push_back(LabelOf(item, waiting.priority, waiting.anchor, *name, stack));
    }
}

std::optional<internal::MeasuredStack> Renderer::Impl::StackOf(
    const core::TextItem& item,
    internal::StackCount count,
    internal::Laying laying
) {
    internal::StackWidths& widths =
        item.npcName ? measuredNames[(u64{ core::NameKey(*item.npcName) } << 1U) | std::to_underlying(item.direction)]
                     : measured.at(std::to_underlying(item.string)).at(std::to_underlying(item.direction));
    internal::MeasuredStack& stackText = count == internal::StackCount::Widest ? widths.widest : widths.earlier;
    if (stackText.width < 0.0F) {
        StackText(
            stacked,
            strings->Text(core::StringId::LabelStack, textOptions.language),
            TextOf(item),
            count == internal::StackCount::Widest ? stackCount : earlierStackCount
        );
        const Layout* layout = laying == internal::Laying::InBudget ? text->TryLay(stacked, item.direction)
                                                                    : text->Cached(stacked, item.direction);
        if (layout == nullptr || (laying == internal::Laying::CachedOnly && !layout->complete)) {
            return std::nullopt;
        }
        stackText = { .width = layout->width, .complete = layout->complete };
    }
    return stackText;
}

void Renderer::Impl::PlaceLabel(const core::TextItem& item, u32 count, f32 opacity, core::Vec2 anchor, f32 pixels) {
    if (opacity <= 0.0F) {
        return;
    }
    core::TextItem faded = item;
    faded.opacity *= opacity;
    std::string_view says = TextOf(item);
    if (count > 0) {
        StackText(stacked, strings->Text(core::StringId::LabelStack, textOptions.language), says, count);
        says = stacked;
    }
    PlaceLayout(
        text->Lay(says, item.direction),
        anchor,
        core::TextAlign::BottomCentre,
        pixels,
        TextColour(faded, uiColours, textOptions.outline, textOptions.shadow)
    );
}

LabelInput Renderer::Impl::LabelOf(
    const core::TextItem& item,
    core::LabelPriority priority,
    core::Vec2 anchor,
    const Layout& layout,
    std::optional<internal::MeasuredStack> stack
) const {
    const f32 pixels = LabelPixels(item);
    const f32 scale = pixels / SDF_BASE_PIXELS;
    const f32 height = layout.height * scale;
    if (item.align == core::TextAlign::TopCentre) {
        anchor.y += height; // the pass takes the middle of a box's bottom edge
    }
    return { .entity = item.entity,
             .nameKey = LabelKey(item),
             .priority = priority,
             .anchor = anchor,
             .width = layout.width * scale,
             .height = height,
             .stackWidth = stack ? stack->width * scale : 0.0F,
             .pixels = pixels,
             .entityPixels = item.height * textFrame.perUnit,
             .complete = layout.complete && (!stack || stack->complete),
             .item = item };
}

void Renderer::Impl::PlaceText(const core::TextItem& item, const Layout& layout, f32 opacity) {
    if (opacity <= 0.0F) {
        return;
    }
    core::TextItem faded = item;
    faded.opacity *= opacity;
    PlaceLayout(
        layout,
        TextAnchor(item, textFrame.clip, textFrame.alpha, textFrame.width, textFrame.height),
        item.align,
        TextPixels(item.kind, textFrame.perUnit, textOptions.scale),
        TextColour(faded, uiColours, textOptions.outline, textOptions.shadow)
    );
}

void Renderer::Impl::PlaceLayout(const Layout& layout, core::Vec2 anchor, core::TextAlign align, f32 pixels, u32 colour) {
    const f32 scale = pixels / SDF_BASE_PIXELS;
    PlaceAt(layout, TextTopLeft(anchor, { .x = layout.width * scale, .y = layout.height * scale }, align), pixels, colour);
}

void Renderer::Impl::PlaceAt(const Layout& layout, core::Vec2 topLeft, f32 pixels, u32 colour) {
    auto quad = static_cast<u32>(meshVertices.size() / QUAD_VERTICES);
    PlaceGlyphs(layout, topLeft, pixels, colour, meshVertices);
    for (const PlacedGlyph& glyph : layout.glyphs) {
        SDL_GPUTexture* const page = glyphPages.at(glyph.page).get();
        if (meshRuns.size() <= openRun || meshRuns.back().page != page) {
            meshRuns.push_back({ .page = page, .firstQuad = quad, .quads = 0 });
        }
        ++meshRuns.back().quads;
        ++quad;
    }
}

void Renderer::Impl::PlaceHudLines(std::span<const HudLine> lines) {
    PN_PROFILE_ZONE();
    const f32 pixels = HUD_PIXELS * textOptions.scale;
    for (const HudLine& line : lines) {
        const Layout& layout = text->Lay(line.text, core::TextDirection::LeftToRight);
        core::Vec2 topLeft = line.topLeft;
        if (line.alignRight) {
            topLeft.x -= HudWidth(layout);
        }
        PlaceAt(layout, topLeft, pixels, line.colour);
    }
}

std::expected<void, core::Error> Renderer::Impl::UploadGlyphs(internal::CopyPass& copy) {
    PN_PROFILE_ZONE();
    const std::span<const GlyphUpload> pending = text->Pending();
    if (pending.empty()) {
        return {};
    }
    std::size_t bytes = 0;
    for (const GlyphUpload& glyph : pending) {
        bytes += glyph.field.size();
    }
    SDL_GPUTransferBufferCreateInfo info{};
    info.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
    info.size = static_cast<u32>(bytes);
    // Released once recorded: SDL keeps it until the copy has run.
    const internal::Gpu<SDL_GPUTransferBuffer> transfer{ SDL_CreateGPUTransferBuffer(device.get(), &info), { device.get() } };
    void* mapped = transfer == nullptr ? nullptr : SDL_MapGPUTransferBuffer(device.get(), transfer.get(), false);
    if (mapped == nullptr) {
        return std::unexpected{ core::Error{
            std::format("no transfer buffer for {} new glyph fields: {}", pending.size(), SDL_GetError()) } };
    }
    const std::span<std::byte> staging = internal::BytesAt(mapped, bytes);
    std::size_t offset = 0;
    for (const GlyphUpload& glyph : pending) {
        std::ranges::copy(std::as_bytes(std::span{ glyph.field }), staging.subspan(offset).begin());
        offset += glyph.field.size();
    }
    SDL_UnmapGPUTransferBuffer(device.get(), transfer.get());
    offset = 0;
    for (const GlyphUpload& glyph : pending) {
        SDL_GPUTextureTransferInfo source{};
        source.transfer_buffer = transfer.get();
        source.offset = static_cast<u32>(offset);
        source.pixels_per_row = glyph.width;
        source.rows_per_layer = glyph.height;
        SDL_GPUTextureRegion region{};
        region.texture = glyphPages.at(glyph.page).get();
        region.x = glyph.x;
        region.y = glyph.y;
        region.w = glyph.width;
        region.h = glyph.height;
        region.d = 1;
        SDL_UploadToGPUTexture(copy.pass, &source, &region, false); // never cycled: the page's other fields stay
        ++copy.copies;
        offset += glyph.field.size();
    }
    glyphsRecorded = pending.size();
    return {};
}

void Renderer::Impl::Submitted(bool submitted) {
    PN_PROFILE_ZONE();
    uploaded.Submitted(submitted);
    seals.Submitted(submitted);
    meshes.Submitted(submitted);
    ribbons.Submitted(submitted);
    fog.Submitted(submitted);
    ground.Submitted(submitted);
    rivers.Submitted(submitted);
    roads.Submitted(submitted);
    terrainUploaded.Submitted(submitted);
    glowUploaded.Submitted(submitted);
    textUploaded.Submitted(submitted);
    overlayUploaded.Submitted(submitted);
    ribbonsUploaded.Submitted(submitted);
    sealsUploaded.Submitted(submitted);
    routeUploaded.Submitted(submitted);
    cursorUploaded.Submitted(submitted);
    cloudsUploaded.Submitted(submitted);
    if (submitted) {
        text->Uploaded(glyphsRecorded);
    }
    glyphsRecorded = 0;
}

std::expected<void, core::Error> Renderer::Impl::DrawPasses(
    SDL_GPUCommandBuffer* commands,
    SDL_GPUTexture* target,
    u32 width,
    u32 height,
    const core::Snapshot& snapshot,
    const View& view
) {
    PN_PROFILE_ZONE();
    if (std::expected<void, core::Error> fitted = internal::FitSceneTarget(device.get(), sceneTarget, width, height); !fitted) {
        return fitted;
    }
    DrawWorld(commands, snapshot, view);
    DrawFinal(commands, target);
    return {};
}

void Renderer::Impl::DrawFinal(SDL_GPUCommandBuffer* commands, SDL_GPUTexture* target) const {
    PN_PROFILE_ZONE();
    SDL_PushGPUDebugGroup(commands, "final");
    SDL_GPUColorTargetInfo info{};
    info.texture = target;
    info.load_op = SDL_GPU_LOADOP_DONT_CARE; // the composite covers every pixel
    info.store_op = SDL_GPU_STOREOP_STORE;
    SDL_GPURenderPass* pass = SDL_BeginGPURenderPass(commands, &info, 1, nullptr);
    compositor.Draw(pass, sceneTarget.texture.get());
    SDL_EndGPURenderPass(pass);
    SDL_PopGPUDebugGroup(commands);
}

void Renderer::Impl::DrawWorld(SDL_GPUCommandBuffer* commands, const core::Snapshot& snapshot, const View& view) const {
    PN_PROFILE_ZONE();
    const auto alpha = static_cast<f32>(view.alpha);
    const std::optional<std::size_t> outlined = view.outlined;
    SDL_PushGPUDebugGroup(commands, "world");
    SDL_GPUColorTargetInfo target{};
    target.texture = sceneTarget.texture.get();
    target.clear_color = BACKDROP;
    target.load_op = SDL_GPU_LOADOP_CLEAR;
    target.store_op = SDL_GPU_STOREOP_STORE;
    target.cycle = true; // nothing loads the old contents
    SDL_GPURenderPass* pass = SDL_BeginGPURenderPass(commands, &target, 1, nullptr);
    if (!Holds(snapshot.scene)) {
        SDL_EndGPURenderPass(pass);
        SDL_PopGPUDebugGroup(commands);
        return;
    }
    const ClipTransform transform = WorldToClip(view.camera, sceneTarget.width, sceneTarget.height);
    const internal::SealTarget sealTarget{ .worldToClip = transform, .width = sceneTarget.width, .height = sceneTarget.height };
    const internal::GlowFrame glows = GlowFrameOf(snapshot, view);
    const std::span<const core::Batch> batches{ snapshot.batches };
    const std::size_t groundBatches = std::min<std::size_t>(snapshot.groundBatches, batches.size());
    // The map under all of it: it is the ground of a scene that shows it, which publishes none. Its painted ground first,
    // then the rivers on it, the roads over them, then the crossings, stamps and paintings, the veil's haze over them all, and
    // the places' markers above the haze so every place reads; none of it where the view misses the map. Plain paper alone, its
    // groundUniforms in the paper mode, when the view asks for nothing else.
    const bool paperOnly = view.terrainParts == TerrainParts::PaperOnly;
    if (groundQuad) {
        ground.Draw(commands, pass, transform, *groundQuad, groundUniforms, fog);
    }
    if (groundQuad && !paperOnly) {
        rivers.Draw(commands, pass, transform, fog);
    }
    if (groundQuad && !paperOnly && view.terrainParts != TerrainParts::AllButRoads) {
        roads.Draw(commands, pass, transform, fog);
    }
    const std::span<const core::Batch> terrainBatches{ terrainDrawing.batches };
    const std::size_t underVeil = std::min<std::size_t>(terrainDrawing.markersFrom, terrainBatches.size());
    if (terrainShown && !paperOnly) {
        terrain.Draw(commands, pass, terrainBatches.first(underVeil), sprites, transform, alpha, glows, fog);
    }
    if (groundQuad && !paperOnly) {
        ground.Draw(commands, pass, transform, *groundQuad, veilUniforms, fog);
    }
    if (terrainShown && !paperOnly) {
        terrain.Draw(commands, pass, terrainBatches.subspan(underVeil), sprites, transform, alpha, glows, fog);
    }
    // Over the map, under the ground and everything on it: the line is the map's, not a thing standing on it.
    if (routeShown) {
        route.Draw(commands, pass, routeDrawing.batches, sprites, transform, alpha, glows, fog);
    }
    instances.Draw(commands, pass, batches.first(groundBatches), sprites, transform, alpha, glows, fog);
    seals.DrawGround(commands, pass, sealTarget, sprites);
    instances.Draw(commands, pass, batches.subspan(groundBatches), sprites, transform, alpha, glows, fog);
    if (snapshot.selected) {
        instances.DrawGlowOnly(
            commands, pass, *snapshot.selected, core::GlowRole::Selected, sprites, transform, alpha, glows, fog
        );
    }
    // Hovering the selected entity keeps its gold: the selection is what a click changed.
    if (outlined && *outlined < snapshot.instances.size() && *outlined != snapshot.selected) {
        instances.DrawGlowOnly(
            commands, pass, static_cast<u32>(*outlined), core::GlowRole::Hover, sprites, transform, alpha, glows, fog
        );
    }
    // The clouds hide what is unexplored, so they come after the things standing on the map, and the cursor's tile after
    // them: the player always sees where the click will go. Under them the shade they cast hides what stands on
    // unexplored land, which would otherwise show through their gaps (only the debug sight draws walkers there).
    if (groundQuad && view.fog.columns != 0) {
        ground.Draw(commands, pass, transform, *groundQuad, cloudShadeUniforms, fog);
    }
    if (cloudsShown) {
        clouds.Draw(commands, pass, cloudDrawing.batches, sprites, transform, alpha, glows, fog);
    }
    if (targetShown) {
        cursor.Draw(commands, pass, targetDrawing.batches, sprites, transform, alpha, glows, fog);
    }
    // The upright and overhead seals over the creatures, capped in opacity, under all that follows: the swords fly out over
    // them, and the health bars, damage numbers and HUD stay readable.
    seals.DrawAbove(commands, pass, sealTarget, sprites);
    // The overlay's instances hold no motion between ticks, so its alpha changes nothing.
    ribbons.Draw(commands, pass, transform);
    overlay.Draw(commands, pass, volleyDrawing.batches, sprites, transform, alpha, glows, fog);
    const f32 shadowShift = TEXT_SHADOW_BASE_PIXELS / static_cast<f32>(GLYPH_PAGE_SIZE); // a texel a base pixel
    const ClipTransform pixels = PixelsToClip(sceneTarget.width, sceneTarget.height);
    const internal::TextStyle style{ .outline = textOptions.outline ? 1.0F : 0.0F,
                                     .shadow = textOptions.shadow ? 1.0F : 0.0F,
                                     .shadowOffsetU = shadowShift,
                                     .shadowOffsetV = shadowShift,
                                     .ink = internal::InkOf(uiColours.Of(core::UiColour::TextInk)) };
    const std::span<const internal::MeshRun> runs{ meshRuns };
    const std::size_t hudRun = std::min(hudRuns, runs.size());
    meshes.Draw(commands, pass, runs.subspan(hudRun), pixels, style);
    overlay.Draw(commands, pass, volleyDrawing.hud, sprites, pixels, alpha, glows, fog);
    meshes.Draw(commands, pass, runs.first(hudRun), pixels, style);
    SDL_EndGPURenderPass(pass);
    SDL_PopGPUDebugGroup(commands);
}

internal::GlowFrame Renderer::Impl::GlowFrameOf(const core::Snapshot& snapshot, const View& view) const {
    PN_PROFILE_ZONE();
    const GlowTime time = GlowTimeAt(snapshot.simulationTick, view.alpha);
    internal::GlowFrame glows{ .table = glowTable.Buffer(),
                               .tick = time.tick,
                               .fraction = time.fraction,
                               .zoom = view.camera.zoom,
                               .reduceFlashing = reduceFlashing,
                               .texelUv = 1.0F / static_cast<f32>(manifest->pageSize) };
    for (std::size_t element = 0; element < core::HIT_KINDS; ++element) {
        glows.elementColours.at(element) = uiColours.Of(core::EffectColour(static_cast<core::HitKind>(element)));
    }
    return glows;
}

void Renderer::Impl::GlowsChanged() {
    ++glowVersion;
}

std::expected<void, core::Error> Renderer::Impl::Frame(const internal::Frame& acquired, const Shown& shown, core::Jobs& jobs) {
    PN_PROFILE_ZONE();
    // A failed upload draws without what it held, but the frame is still submitted, as SDL requires.
    uploadsCopied = true;
    if (const std::expected<void, core::Error> copied = Upload(acquired.commands, shown, jobs); !copied) {
        uploadsCopied = false;
        if (uploadFailures.Fail()) {
            PN_LOG_ERROR("{}; what it held isn't drawn until an upload succeeds", copied.error().message);
        }
    }
    else if (const u64 failed = uploadFailures.Succeed(); failed > 0) {
        PN_LOG_INFO("uploads succeed again, after {} that failed", failed);
    }
    // Without a swapchain texture (the window can't be shown), the copy still runs and nothing is drawn.
    std::expected<void, core::Error> drawn{};
    if (acquired.swapchain != nullptr) {
        drawn =
            DrawPasses(acquired.commands, acquired.swapchain, acquired.width, acquired.height, *shown.snapshot, *shown.view);
    }
    const std::expected<void, core::Error> submitted = internal::SubmitFrame(acquired);
    Submitted(submitted.has_value());
    return core::Combine(drawn, submitted);
}

void Renderer::Impl::Report(const std::expected<void, core::Error>& drawn, bool judged) {
    PN_PROFILE_ZONE();
    // A failure counts even when nothing could be drawn (no swapchain): an upload or submit that failed is real.
    if (!drawn) {
        if (failures.Fail(drawn.error())) {
            PN_LOG_ERROR("frames are failing: {}", drawn.error().message);
        }
    }
    else if (!judged) {
        ForgetFailures();
    }
    else if (const u64 failed = failures.End(); failed > 0) {
        PN_LOG_WARNING("frames are drawn again after {} failed", failed);
    }
}

void Renderer::Impl::ForgetFailures() {
    if (const u64 failed = failures.End(); failed > 0) {
        PN_LOG_WARNING("{} failed frames ended without a verdict: the window can't be drawn to", failed);
    }
}

bool Renderer::Impl::Holds(core::SceneId scene) const {
    PN_PROFILE_ZONE();
    return std::ranges::all_of(manifest->Scene(scene).sprites, [this](core::atlas::SpriteId sprite) {
        return resident.at(std::to_underlying(sprite));
    });
}

std::span<const PresentMode> PresentModeOrder(bool unpaced) {
    static constexpr auto PACED = std::to_array({ PresentMode::Mailbox, PresentMode::Immediate });
    static constexpr auto UNPACED = std::to_array({ PresentMode::Immediate, PresentMode::Mailbox });
    return unpaced ? std::span<const PresentMode>{ UNPACED } : std::span<const PresentMode>{ PACED };
}

std::expected<Renderer, core::Error> Renderer::Create(
    platform::Window& window,
    const std::filesystem::path& assets,
    std::shared_ptr<const core::Manifest> manifest,
    std::shared_ptr<const core::Strings> strings,
    const TextOptions& text,
    const core::UiColours& colours,
    bool unpaced
) {
    auto impl = std::make_unique<Impl>();
    impl->manifest = std::move(manifest);
    impl->strings = std::move(strings);
    impl->textOptions = text;
    impl->uiColours = colours;
    impl->assets = assets;
    impl->resident.resize(impl->manifest->sprites.size());
    impl->window = static_cast<SDL_Window*>(window.Handle());
    const SDL_PropertiesID properties = SDL_CreateProperties();
    SDL_SetBooleanProperty(properties, SDL_PROP_GPU_DEVICE_CREATE_SHADERS_SPIRV_BOOLEAN, true);
    SDL_SetBooleanProperty(properties, SDL_PROP_GPU_DEVICE_CREATE_SHADERS_DXIL_BOOLEAN, true);
    SDL_SetBooleanProperty(properties, SDL_PROP_GPU_DEVICE_CREATE_SHADERS_MSL_BOOLEAN, true);
    SDL_SetBooleanProperty(properties, SDL_PROP_GPU_DEVICE_CREATE_DEBUGMODE_BOOLEAN, DEBUG_MODE);
    impl->device.reset(SDL_CreateGPUDeviceWithProperties(properties));
    SDL_DestroyProperties(properties);
    if (impl->device == nullptr) {
        return std::unexpected{ core::Error{ std::format("SDL_CreateGPUDeviceWithProperties failed: {}", SDL_GetError()) } };
    }
    SDL_GPUDevice* device = impl->device.get();
    if (!SDL_ClaimWindowForGPUDevice(device, impl->window)) {
        return std::unexpected{ core::Error{ std::format("SDL_ClaimWindowForGPUDevice failed: {}", SDL_GetError()) } };
    }
    impl->claim = internal::Gpu<SDL_Window>{ impl->window, { device } };

    // Rendering is uncapped, in PresentModeOrder(); vsync is always there.
    SDL_GPUPresentMode mode = SDL_GPU_PRESENTMODE_VSYNC;
    for (const PresentMode uncapped : PresentModeOrder(unpaced)) {
        SDL_GPUPresentMode candidate = SDL_GPU_PRESENTMODE_VSYNC;
        if (uncapped == PresentMode::Immediate) {
            candidate = SDL_GPU_PRESENTMODE_IMMEDIATE;
        }
        else if (uncapped == PresentMode::Mailbox) {
            candidate = SDL_GPU_PRESENTMODE_MAILBOX;
        }
        if (SDL_WindowSupportsGPUPresentMode(device, impl->window, candidate)) {
            mode = candidate;
            break;
        }
    }
    // Always plain SDR, which SDL guarantees: the composite encodes sRGB itself.
    if (!SDL_SetGPUSwapchainParameters(device, impl->window, SDL_GPU_SWAPCHAINCOMPOSITION_SDR, mode)) {
        return std::unexpected{ core::Error{ std::format("SDL_SetGPUSwapchainParameters failed: {}", SDL_GetError()) } };
    }
    const SDL_PropertiesID gpuProperties = SDL_GetGPUDeviceProperties(device);
    const auto gpuText = [gpuProperties](const char* property) {
        return SDL_GetStringProperty(gpuProperties, property, "unknown");
    };
    PN_LOG_INFO(
        "GPU: {} ({} {}), driver {}, presenting with {}{}",
        gpuText(SDL_PROP_GPU_DEVICE_NAME_STRING),
        gpuText(SDL_PROP_GPU_DEVICE_DRIVER_NAME_STRING),
        gpuText(SDL_PROP_GPU_DEVICE_DRIVER_VERSION_STRING),
        SDL_GetGPUDeviceDriver(device),
        PresentModeName(mode),
        DEBUG_MODE ? ", debug mode" : ""
    );
    if (mode == SDL_GPU_PRESENTMODE_VSYNC) {
        PN_LOG_WARNING("neither mailbox nor immediate presentation is available, so frames follow the display");
    }

    // Pipelines are made at start-up, so each backend checks the shaders when the game starts.
    std::expected<internal::SpriteRenderer, core::Error> instances =
        internal::SpriteRenderer::Create(device, internal::SCENE_FORMAT);
    if (!instances) {
        return std::unexpected{ std::move(instances.error()) };
    }
    impl->instances = std::move(*instances);
    std::expected<internal::MeshRenderer, core::Error> meshes = internal::MeshRenderer::Create(device, internal::SCENE_FORMAT);
    if (!meshes) {
        return std::unexpected{ std::move(meshes.error()) };
    }
    impl->meshes = std::move(*meshes);
    std::expected<internal::SpriteRenderer, core::Error> overlay =
        internal::SpriteRenderer::Create(device, internal::SCENE_FORMAT, MAX_OVERLAY_INSTANCES, "overlay instances");
    if (!overlay) {
        return std::unexpected{ std::move(overlay.error()) };
    }
    impl->overlay = std::move(*overlay);
    if (std::expected<void, core::Error> ground = impl->CreateGround(device); !ground) {
        return std::unexpected{ std::move(ground.error()) };
    }
    std::expected<internal::SpriteRenderer, core::Error> terrain =
        internal::SpriteRenderer::Create(device, internal::SCENE_FORMAT, MAX_TERRAIN_INSTANCES, "terrain instances");
    if (!terrain) {
        return std::unexpected{ std::move(terrain.error()) };
    }
    impl->terrain = std::move(*terrain);
    std::expected<internal::SpriteRenderer, core::Error> route =
        internal::SpriteRenderer::Create(device, internal::SCENE_FORMAT, MAX_ROUTE_INSTANCES, "route instances");
    if (!route) {
        return std::unexpected{ std::move(route.error()) };
    }
    impl->route = std::move(*route);
    std::expected<internal::SpriteRenderer, core::Error> clouds =
        internal::SpriteRenderer::Create(device, internal::SCENE_FORMAT, MAX_CLOUD_INSTANCES, "cloud instances");
    if (!clouds) {
        return std::unexpected{ std::move(clouds.error()) };
    }
    impl->clouds = std::move(*clouds);
    std::expected<internal::SpriteRenderer, core::Error> cursor =
        internal::SpriteRenderer::Create(device, internal::SCENE_FORMAT, MAX_TARGET_INSTANCES, "target instances");
    if (!cursor) {
        return std::unexpected{ std::move(cursor.error()) };
    }
    impl->cursor = std::move(*cursor);
    std::expected<internal::GlowTableBuffer, core::Error> glowTable =
        internal::GlowTableBuffer::Create(device, BuildGlowTable(impl->effects, impl->uiColours));
    if (!glowTable) {
        return std::unexpected{ std::move(glowTable.error()) };
    }
    impl->glowTable = std::move(*glowTable);
    // Create() filled the table for the first version, so frame one needs no upload.
    impl->glowUploaded.Recorded(impl->glowVersion);
    impl->glowUploaded.Submitted(true);
    std::expected<internal::FogTexture, core::Error> fog = internal::FogTexture::Create(device);
    if (!fog) {
        return std::unexpected{ std::move(fog.error()) };
    }
    impl->fog = std::move(*fog);
    std::expected<internal::RibbonRenderer, core::Error> ribbons =
        internal::RibbonRenderer::Create(device, internal::SCENE_FORMAT);
    if (!ribbons) {
        return std::unexpected{ std::move(ribbons.error()) };
    }
    impl->ribbons = std::move(*ribbons);
    std::expected<internal::SealRenderer, core::Error> seals = internal::SealRenderer::Create(device, internal::SCENE_FORMAT);
    if (!seals) {
        return std::unexpected{ std::move(seals.error()) };
    }
    impl->seals = std::move(*seals);
    std::expected<internal::Compositor, core::Error> compositor =
        internal::Compositor::Create(device, SDL_GetGPUSwapchainTextureFormat(device, impl->window));
    if (!compositor) {
        return std::unexpected{ std::move(compositor.error()) };
    }
    impl->compositor = std::move(*compositor);
    std::expected<internal::SpriteArray, core::Error> sprites = internal::CreateSpriteArray(device, *impl->manifest);
    if (!sprites) {
        return std::unexpected{ std::move(sprites.error()) };
    }
    impl->sprites = std::move(*sprites);
    std::expected<TextLayout, core::Error> layout = TextLayout::Open(assets / "fonts");
    if (!layout) {
        return std::unexpected{ std::move(layout.error()) };
    }
    impl->text = std::make_unique<TextLayout>(std::move(*layout));
    impl->text->Prewarm(*impl->strings);
    return Renderer{ std::move(impl) };
}

Renderer::Renderer(std::unique_ptr<Impl> impl)
  : m_impl{ std::move(impl) } {
}
Renderer::Renderer(Renderer&& other) noexcept = default;
Renderer::~Renderer() = default;

void Renderer::BeginScene(core::SceneId scene, core::Jobs& jobs) {
    PN_ASSERT(!m_impl->load, "a scene began loading while another loads");
    std::vector<core::atlas::SpriteId> missing;
    for (const core::atlas::SpriteId sprite : m_impl->manifest->Scene(scene).sprites) {
        if (!m_impl->resident.at(std::to_underlying(sprite))) {
            missing.push_back(sprite);
        }
    }
    if (!missing.empty()) {
        m_impl->load.emplace(scene, std::move(missing), m_impl->assets, m_impl->manifest, jobs);
    }
}

std::expected<bool, core::Error> Renderer::ContinueScene(u64 budgetNs) {
    PN_PROFILE_ZONE();
    Impl& impl = *m_impl;
    if (!impl.load) {
        return true;
    }
    internal::SceneLoad& load = *impl.load;
    if (!load.decoding.Done()) {
        return false;
    }
    const u64 startNs = platform::NowNs();
    const std::size_t first = load.uploaded;
    while (load.uploaded < load.sprites.size() && (load.uploaded == first || platform::NowNs() - startNs < budgetNs)) {
        const std::expected<internal::DecodedSprite, core::Error>& image = load.decoded.at(load.uploaded);
        if (image) {
            load.transformNs += image->fieldNs;
        }
        const std::expected<void, core::Error> uploaded = image.and_then([&](const internal::DecodedSprite& decoded) {
            return internal::UploadSprite(
                impl.device.get(),
                impl.sprites,
                impl.manifest->Sprite(load.sprites.at(load.uploaded)),
                impl.manifest->Edge(),
                decoded
            );
        });
        if (!uploaded) {
            core::Error error = uploaded.error();
            impl.load.reset();
            return std::unexpected{ std::move(error) };
        }
        load.decoded.at(load.uploaded) = internal::DecodedSprite{}; // its pixels are on the GPU now
        ++load.uploaded;
    }
    if (load.uploaded < load.sprites.size()) {
        return false;
    }
    if (const std::expected<void, core::Error> mips = internal::GenerateMips(impl.device.get(), impl.sprites); !mips) {
        impl.load.reset();
        return std::unexpected{ mips.error() };
    }
    for (const core::atlas::SpriteId sprite : load.sprites) {
        impl.resident.at(std::to_underlying(sprite)) = true;
    }
    PN_LOG_DEBUG(
        "{} sprites of scene {} decoded and uploaded; distance fields: {} bytes, {:.1f} ms to compute (all jobs)",
        load.sprites.size(),
        impl.manifest->Scene(load.scene).name,
        internal::FieldBytes(*impl.manifest),
        static_cast<f64>(load.transformNs) / static_cast<f64>(core::NS_PER_MS)
    );
    impl.load.reset();
    return true;
}

void Renderer::Acquire() {
    PN_PROFILE_ZONE();
    PN_ASSERT(!m_impl->frame, "Acquire() twice without a Draw() between");
    if (m_impl->failAcquires) {
        m_impl->Report(std::unexpected{ core::Error{ "frames fail on request" } }, true);
        return;
    }
    std::expected<internal::Frame, core::Error> acquired = internal::AcquireFrame(m_impl->device.get(), m_impl->window);
    if (!acquired) {
        m_impl->Report(std::unexpected{ std::move(acquired.error()) }, true);
        return;
    }
    m_impl->frame = *acquired;
}

void Renderer::FailAcquires() {
    m_impl->failAcquires = true;
}

void Renderer::ForgetFailures() {
    m_impl->ForgetFailures();
}

u64 Renderer::FailedFrames() const {
    return m_impl->failures.Failures();
}

const core::Error& Renderer::FirstFailure() const {
    return m_impl->failures.First();
}

void Renderer::Draw(
    const core::Snapshot& snapshot,
    const View& view,
    core::Jobs& jobs,
    std::span<const core::TextItem> extra,
    const HudDraw& hud
) {
    PN_PROFILE_ZONE();
    m_impl->presented = false;
    if (!m_impl->frame) {
        return; // the acquire failed, and said so
    }
    const internal::Frame acquired = *m_impl->frame;
    m_impl->frame.reset();
    const std::expected<void, core::Error> drawn = m_impl->Frame(
        acquired,
        { .snapshot = &snapshot,
          .extra = extra,
          .hud = hud,
          .view = &view,
          .width = acquired.width,
          .height = acquired.height,
          .standalone = false },
        jobs
    );
    // Without a swapchain texture (the window can't be shown, or its swapchain is out of date after a resize or a
    // restore) nothing is drawn, so the frame says nothing about the card.
    m_impl->presented = gfx::Presented(m_impl->uploadsCopied, drawn.has_value(), acquired.swapchain != nullptr);
    m_impl->Report(drawn, acquired.swapchain != nullptr);
}

void Renderer::SetTextOptions(const TextOptions& text) {
    m_impl->textOptions = text;
    ++m_impl->lookVersion;
}

void Renderer::SetUiColours(const core::UiColours& colours) {
    m_impl->uiColours = colours;
    m_impl->GlowsChanged();
    ++m_impl->lookVersion;
}

void Renderer::SetEffects(const core::Effects& effects) {
    m_impl->effects = effects;
    m_impl->GlowsChanged();
    ++m_impl->lookVersion;
}

void Renderer::SetSeals(const core::Seals& seals) {
    m_impl->sealLooks = seals;
    m_impl->seals.SetPack(PackSeals(seals, *m_impl->manifest), seals);
    ++m_impl->lookVersion;
}

void Renderer::SetNames(std::shared_ptr<const core::Names> names) {
    if (names == m_impl->names) {
        return; // the reload kept the table: its glyphs are there
    }
    m_impl->nameTexts.Clear();
    m_impl->names = std::move(names);
    ++m_impl->lookVersion;
    if (m_impl->names) {
        m_impl->text->PrewarmNames(*m_impl->strings, *m_impl->names);
    }
}

void Renderer::SetWorld(std::shared_ptr<const core::WorldMap> map, const core::WorldLook& look) {
    m_impl->roadCurves = map != nullptr ? core::RoadCurves(*map) : std::vector<std::vector<core::Vec2>>{};
    m_impl->worldMap = std::move(map);
    m_impl->worldLook = look;
    ++m_impl->worldVersion;
    ++m_impl->lookVersion;
}

f32 Renderer::HudLineWidth(std::string_view line) {
    return m_impl->HudWidth(m_impl->text->Lay(line, core::TextDirection::LeftToRight));
}

void Renderer::SetTargetTile(std::optional<core::Vec2> centre) {
    m_impl->targetTile = centre;
}

void Renderer::SetReduceFlashing(bool reduce) {
    m_impl->reduceFlashing = reduce;
    ++m_impl->lookVersion;
}

bool Renderer::Presented() const {
    return m_impl->presented;
}

bool Renderer::TextsSettled() const {
    return gfx::TextsSettled(m_impl->textLaid);
}

u32 Renderer::LastUploads() const {
    return m_impl->lastUploads;
}

void Renderer::CancelNextCapture() {
    m_impl->cancelNextCapture = true;
}

std::expected<Image, core::Error> Renderer::Capture(
    const core::Snapshot& snapshot,
    const View& view,
    core::Jobs& jobs,
    u32 width,
    u32 height,
    std::span<const core::TextItem> extra,
    const HudDraw& hud
) {
    // Every glyph the texts need is asked for, then waited for: a picture never misses one.
    const auto ask = [this](const core::TextItem& item) {
        static_cast<void>(m_impl->text->Lay(m_impl->TextOf(item), item.direction));
    };
    std::ranges::for_each(snapshot.texts, ask);
    std::ranges::for_each(extra, ask);
    for (const HudLine& line : hud.lines) {
        static_cast<void>(m_impl->text->Lay(line.text, core::TextDirection::LeftToRight));
    }
    m_impl->text->Flush(jobs);
    const Impl::Shown shown{
        .snapshot = &snapshot, .extra = extra, .hud = hud, .view = &view, .width = width, .height = height, .standalone = true
    };
    SDL_GPUDevice* device = m_impl->device.get();
    // The composite's pipeline is made for the swapchain's format, so the picture is drawn in it too.
    const SDL_GPUTextureFormat format = SDL_GetGPUSwapchainTextureFormat(device, m_impl->window);
    SDL_GPUTextureCreateInfo textureInfo{};
    textureInfo.type = SDL_GPU_TEXTURETYPE_2D;
    textureInfo.format = format;
    textureInfo.usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET;
    textureInfo.width = width;
    textureInfo.height = height;
    textureInfo.layer_count_or_depth = 1;
    textureInfo.num_levels = 1;
    const internal::Gpu<SDL_GPUTexture> texture{ SDL_CreateGPUTexture(device, &textureInfo), { device } };
    const u32 bytes = width * height * static_cast<u32>(BYTES_PER_TEXEL);
    SDL_GPUTransferBufferCreateInfo transferInfo{};
    transferInfo.usage = SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD;
    transferInfo.size = bytes;
    const internal::Gpu<SDL_GPUTransferBuffer> transfer{ SDL_CreateGPUTransferBuffer(device, &transferInfo), { device } };
    SDL_GPUCommandBuffer* commands = texture == nullptr || transfer == nullptr ? nullptr : SDL_AcquireGPUCommandBuffer(device);
    if (commands == nullptr) {
        return std::unexpected{ core::Error{ std::format("nothing to capture into: {}", SDL_GetError()) } };
    }
    // Taken here, before anything can fail, so a capture that errs early doesn't leave the cancel for the next one.
    const bool cancelAfterUploads = std::exchange(m_impl->cancelNextCapture, false);
    // A picture has every label: none waits for a later frame's budget.
    m_impl->text->SetLayoutBudget(std::numeric_limits<u64>::max());
    std::expected<void, core::Error> uploaded = m_impl->Upload(commands, shown, jobs);
    m_impl->text->SetLayoutBudget(LAYOUT_BUDGET_NS);
    return AfterUpload(
        std::move(uploaded),
        [this, commands] {
            SDL_CancelGPUCommandBuffer(commands); // allowed: no swapchain texture is acquired
            m_impl->Submitted(false);
        },
        [&]() -> std::expected<Image, core::Error> {
            std::expected<void, core::Error> drawn =
                cancelAfterUploads ? std::unexpected{ core::Error{ "the capture was cancelled" } }
                                   : m_impl->DrawPasses(commands, texture.get(), width, height, snapshot, view);
            if (!drawn) {
                SDL_CancelGPUCommandBuffer(commands);
                m_impl->Submitted(false);
                return std::unexpected{ std::move(drawn.error()) };
            }
            SDL_GPUCopyPass* copy = SDL_BeginGPUCopyPass(commands);
            SDL_GPUTextureRegion region{};
            region.texture = texture.get();
            region.w = width;
            region.h = height;
            region.d = 1;
            SDL_GPUTextureTransferInfo destination{};
            destination.transfer_buffer = transfer.get();
            SDL_DownloadFromGPUTexture(copy, &region, &destination);
            SDL_EndGPUCopyPass(copy);
            const bool submitted = SDL_SubmitGPUCommandBuffer(commands);
            m_impl->Submitted(submitted);
            if (!submitted) {
                return std::unexpected{ core::Error{ std::format("the capture wasn't submitted: {}", SDL_GetError()) } };
            }
            if (!SDL_WaitForGPUIdle(device)) {
                return std::unexpected{ core::Error{ std::format("the capture didn't finish: {}", SDL_GetError()) } };
            }
            void* mapped = SDL_MapGPUTransferBuffer(device, transfer.get(), false);
            if (mapped == nullptr) {
                return std::unexpected{ core::Error{ std::format("the capture wasn't read back: {}", SDL_GetError()) } };
            }
            const std::span<const std::byte> pixels = internal::BytesAt(mapped, bytes);
            Image image{ .width = width, .height = height, .rgba = { pixels.begin(), pixels.end() } };
            SDL_UnmapGPUTransferBuffer(device, transfer.get());
            if (format == SDL_GPU_TEXTUREFORMAT_B8G8R8A8_UNORM) {
                for (std::size_t blue = 0; blue + 2 < image.rgba.size(); blue += BYTES_PER_TEXEL) {
                    std::swap(image.rgba[blue], image.rgba[blue + 2]);
                }
            }
            return image;
        }
    );
}

} // namespace gfx
