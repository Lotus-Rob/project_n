// Renders fixed views offscreen and compares them with the committed pictures in tests/reference/. Run through `project_n
// reference`, which picks Mesa's software Vulkan and the working directory: each view's picture lands in build/reference/,
// where `--update` takes it from. Game text is also measured on the pictures: a label's ink must not shimmer at sub-pixel
// camera offsets, nor step while its creature moves. So are the glows' drives: a demo glow's drawn amount follows
// core::GlowStrength() from tick to tick, and reduce flashing holds and dims it. So are the seals: a screen-wide seal's ink,
// tile by tile, must not shimmer at sub-pixel camera offsets. So is the world map: its terrain and travellers at the
// smallest zoom, its road ribbons there, the fog's clouds over it, and its painted ground alone at three zooms, the same
// way.
//
// `project_n reference` runs the binary on Mesa's software Vulkan (Pixi's `lavapipe` environment) with SDL's offscreen
// video driver, so it needs no display and draws the same on every machine. It starts one process per case, all at once, so
// a case never relies on another having run before it; every wait or search loop here has a bound that fails loudly, naming
// what never happened (SCENE_LOAD_LIMIT_NS, MOST_TICKS_AFTER_CAST), and the harness bounds whole cases too. The cases are
// release builds only: under ThreadSanitizer every drawing case reports races inside lavapipe and LLVM, between threads
// lavapipe starts, and the library-wide suppressions that would silence them hide a race of ours inside Mesa as well.
// Every case's renderer draws seals in `seals.yaml`'s looks; only the world's cases also name NPCs from `names.yaml`
// (test::ShippedNames), as composing every name's glyphs ahead takes a second or two. The shimmer measurements print
// `world shimmer: <value>`, `cloud shimmer: <value>`, `ground shimmer <zoom>: <value>` and `road shimmer: <value>` as doctest
// messages in every run's output; `measure` reads the first three (the road's is not in its table). Each is a regression
// guard only.
#include "app/app.hpp"
#include "app/damage_numbers.hpp"
#include "app/hud.hpp"
#include "app/view.hpp"
#include "core/cxx23.hpp" // IWYU pragma: keep
#include "core/effects.hpp"
#include "core/frame.hpp"
#include "core/game_data.hpp"
#include "core/glow.hpp"
#include "core/instances.hpp"
#include "core/jobs.hpp"
#include "core/math.hpp"
#include "core/rect.hpp"
#include "core/seal.hpp"
#include "core/seals.hpp"
#include "core/settings.hpp"
#include "core/strings.hpp"
#include "core/tick_clock.hpp"
#include "core/ui_colours.hpp"
#include "core/volley.hpp"
#include "data/strings.hpp"
#include "game/combat.hpp"
#include "game/host.hpp"
#include "game/scenes/world.hpp"
#include "gfx/camera.hpp"
#include "gfx/fog.hpp"
#include "gfx/image.hpp"
#include "gfx/renderer.hpp"
#include "gfx/sprite_block.hpp"
#include "gfx/text_layout.hpp"
#include "gfx/text_place.hpp"
#include "platform/clock.hpp"
#include "platform/paths.hpp"
#include "platform/window.hpp"
#include "support/manifest.hpp"
#include "support/seals.hpp"
#include "support/world.hpp"

#include <doctest/doctest.h>

namespace {

// The shipped combat rules (assets/data/abilities.yaml's `combat:` section, which a data test checks).
constexpr core::CombatRules RULES{};

constexpr u32 WIDTH = 1280;
constexpr u32 HEIGHT = 720;
// Room for another CPU's rounding, not for a visible change: a missing orb must fail. Runs at other
// vector widths and thread counts, and from GCC and Clang, came out identical to the byte.
constexpr u8 TOLERANCE = 2;
constexpr std::size_t ALLOWED_PIXELS = std::size_t{ WIDTH } * HEIGHT / 10'000;

constexpr u64 TWO_SECONDS = 120; // of ticks: the foxes and orbs have moved off their starting places
constexpr f64 HALFWAY = 0.5;
// Between the tablet and the player, so both and their texts show at the largest zoom; at the others the whole ground does.
constexpr core::Vec2 TABLET_AND_PLAYER{ .x = 880.0F, .y = 690.0F };
// The foxes' orbit round the player in the crowd picture, in world units: close enough that their labels overlap.
constexpr f32 CROWD_ORBIT = 50.0F;
constexpr f32 CROWD_WOBBLE = 10.0F;
// Zoomed out as far as a label still reads on the pictures' 1280 by 720 (10 pixels: 20 world units × 2/3 × 0.75).
constexpr f32 CROWD_ZOOM = 0.75F;

/// The worker count the harness sets in PROJECT_N_REFERENCE_WORKERS: a whole decimal from 1 to `app::MAX_WORKERS`.
/// Unset (`text` null: a case run by hand) it is the game's default, `core::Jobs::DefaultWorkers()`.
std::expected<u32, std::string> WorkersFrom(const char* text) {
    if (text == nullptr) {
        return core::Jobs::DefaultWorkers();
    }
    const std::string_view value{ text };
    u32 workers = 0;
    const char* last = std::to_address(value.end());
    const auto [end, error] = std::from_chars(std::to_address(value.begin()), last, workers);
    if (error != std::errc{} || end != last || workers < 1 || workers > app::MAX_WORKERS) {
        return std::unexpected{
            std::format("PROJECT_N_REFERENCE_WORKERS: '{}' isn't a count from 1 to {}", value, app::MAX_WORKERS)
        };
    }
    return workers;
}

// Every case runs at once in its own process, so each takes its slice of the cores rather than all of them: a worker
// per core in every process starves the software renderer's own threads.
u32 ReferenceWorkers() {
    constexpr const char* NAME = "PROJECT_N_REFERENCE_WORKERS";
    std::optional<std::string> text;
#ifdef _MSC_VER
    // MSVC rejects getenv (C4996); _dupenv_s hands back a buffer to free.
    char* buffer = nullptr;
    std::size_t size = 0;
    if (_dupenv_s(&buffer, &size, NAME) == 0 && buffer != nullptr) {
        text = buffer;
    }
    std::free(buffer); // NOLINT(cppcoreguidelines-no-malloc,cppcoreguidelines-owning-memory): _dupenv_s allocates with malloc
#else
    // NOLINTNEXTLINE(concurrency-mt-unsafe): nothing in this process writes the environment, so no write can race the read
    if (const char* value = std::getenv(NAME)) {
        text = value;
    }
#endif
    const auto workers = WorkersFrom(text ? text->c_str() : nullptr);
    if (!workers) {
        FAIL(workers.error());
    }
    return *workers;
}

/// A click's WalkTo to `to`, sent on simulation tick `tick`.
struct Walk {
    u64 tick = 1;
    core::Vec2 to{};
};

constexpr std::span<const Walk> NO_WALKS{};

struct View {
    std::string_view name;
    core::SceneKey scene = game::ARENA_SCENE;
    u64 ticks = 0;
    f64 alpha = 1.0;
    f32 zoom = 1.0F;
    bool outlines = false; // centred on the player's cultivator, hovered, with the first fox selected
    bool refit = false;    // a smaller picture first, so a scene target that isn't refitted shows
    bool crowd = false;    // the foxes bunched round the player's cultivator, centred on it
    std::optional<core::Vec2> centre = std::nullopt;
    // Drawn as the game draws it, which the older pictures predate: published stamped with its tick and culled to the
    // picture's view and its margin (app::CullArea()) instead of to the widest view round where the camera starts (a map
    // larger than that needs it).
    bool asInGame = false;
    // The clicks' WalkTos, each sent on its tick: the picture shows the cultivator on the last route at `ticks`, which
    // must still run unless `walkEnded`.
    std::span<const Walk> walks = NO_WALKS;
    bool walkEnded = false;
    // The target cursor drawn on the last walk's end, over the fog's clouds.
    bool cursorOnTarget = false;
    // The fog eased a tick at a time from the first tick, so the picture shows a fade partway; otherwise it snaps to the
    // snapshot, as on entering the scene.
    bool fogEased = false;
    // Before publishing, the world map explored under the picture's view and its margin (Host::Explore()), so every place
    // in it is named.
    bool exploreAll = false;
    // Published with the debug sight on (Host::SetDebugSight()), so every traveller in view is drawn, wherever the
    // cultivator stands.
    bool debugSight = false;
    // The picture's size; `refit` and the measures assume WIDTH by HEIGHT.
    u32 width = WIDTH;
    u32 height = HEIGHT;
};

std::filesystem::path Assets() {
    const std::expected<std::filesystem::path, core::Error> assets = platform::AssetsDirectory();
    const std::string assetsWhy = assets.error_or(core::Error{}).message;
    REQUIRE_MESSAGE(assets.has_value(), assetsWhy);
    return *assets;
}

// How long a scene's sprites may take to load: far past what a run takes, so a load that never finishes fails loudly
// instead of hanging the suite.
constexpr u64 SCENE_LOAD_LIMIT_NS = 60 * core::NS_PER_SECOND;

platform::Window OpenWindow() {
    std::expected<platform::Window, core::Error> window = platform::Window::Open("reference", WIDTH, HEIGHT);
    const std::string windowWhy = window.error_or(core::Error{}).message;
    REQUIRE_MESSAGE(window.has_value(), windowWhy);
    return std::move(*window);
}

// A renderer for `window` holding `scene`'s sprites, its texts in English with outline and shadow, its seals in
// seals.yaml's looks (a scene's portal among them) and, for the world, the NPCs' names from names.yaml, as the game
// draws them.
gfx::Renderer RendererFor(platform::Window& window, core::SceneId scene, core::Jobs& jobs) {
    const std::shared_ptr<const core::Strings> strings = [] {
        std::expected<core::Strings, core::Error> loaded = data::LoadStrings(Assets() / "data");
        const std::string why = loaded.error_or(core::Error{}).message;
        REQUIRE_MESSAGE(loaded.has_value(), why);
        return std::make_shared<const core::Strings>(std::move(*loaded));
    }();
    const std::shared_ptr<const core::Manifest> manifest = test::TestManifest();
    std::expected<gfx::Renderer, core::Error> renderer =
        gfx::Renderer::Create(window, Assets(), manifest, strings, {}, core::UiColours{}, false);
    const std::string rendererWhy = renderer.error_or(core::Error{}).message;
    REQUIRE_MESSAGE(renderer.has_value(), rendererWhy);
    renderer->SetSeals(test::ShippedSeals());
    // Only the world's travellers carry names, and composing every name's glyphs ahead takes a second or two.
    if (manifest->SceneNamed(game::SceneName(game::WORLD_SCENE)) == std::optional{ scene }) {
        renderer->SetNames(test::ShippedNames());
    }
    const std::shared_ptr<const core::WorldMap> world = test::ShippedWorld(*strings);
    renderer->SetWorld(world, test::ShippedWorldLook(*manifest, *world));
    renderer->BeginScene(scene, jobs);
    std::expected<bool, core::Error> held = false;
    const u64 startedNs = platform::NowNs();
    while (held && !*held) {
        if (platform::NowNs() - startedNs > SCENE_LOAD_LIMIT_NS) {
            FAIL("the scene ", manifest->Scene(scene).name, " wasn't resident within a minute");
        }
        held = renderer->ContinueScene(std::numeric_limits<u64>::max());
    }
    const std::string heldWhy = held.error_or(core::Error{}).message;
    REQUIRE_MESSAGE(held.has_value(), heldWhy);
    return std::move(*renderer);
}

// What `host` publishes at simulation tick `tick`, culled to `view` (none: the widest view round where the camera starts).
core::Snapshot Published(
    game::Host& host,
    core::Jobs& jobs,
    u64 tick = 0,
    const std::optional<core::Rect>& view = std::nullopt
) {
    // Every publish has its own sequence, as core::Logic's do, so the renderer uploads a different snapshot's instances
    // instead of drawing the last one's. The step leaves room for the snapshots derived from one by adding to its sequence:
    // Without()'s +1 and +2 and the world fog's backdrop's +1.
    constexpr u64 FIRST_SEQUENCE = 1000;
    constexpr u64 SEQUENCE_STEP = 8;
    static u64 published = 0;
    core::Snapshot snapshot;
    snapshot.simulationTick = tick; // as core::Logic stamps it
    snapshot.sequence = FIRST_SEQUENCE + (published++ * SEQUENCE_STEP);
    host.Publish(snapshot, jobs, view);
    snapshot.scene = host.Scene(); // as core::Logic names it
    return snapshot;
}

gfx::Image Captured(
    gfx::Renderer& renderer,
    const core::Snapshot& snapshot,
    const gfx::View& view,
    core::Jobs& jobs,
    u32 width = WIDTH,
    u32 height = HEIGHT,
    std::span<const core::TextItem> extra = {},
    const gfx::HudDraw& hud = {}
) {
    std::expected<gfx::Image, core::Error> drawn = renderer.Capture(snapshot, view, jobs, width, height, extra, hud);
    const std::string drawnWhy = drawn.error_or(core::Error{}).message;
    REQUIRE_MESSAGE(drawn.has_value(), drawnWhy);
    return std::move(*drawn);
}

void CompareWithReference(const gfx::Image& drawn, std::string_view name) {
    const std::string file = std::format("{}.png", name);
    const std::expected<void, core::Error> saved = gfx::SavePng(drawn, std::filesystem::path{ "build/reference" } / file);
    const std::string savedWhy = saved.error_or(core::Error{}).message;
    REQUIRE_MESSAGE(saved.has_value(), savedWhy);
    const std::expected<gfx::Image, core::Error> reference = gfx::LoadPng(std::filesystem::path{ "tests/reference" } / file);
    const std::string referenceWhy = reference.error_or(core::Error{}).message;
    REQUIRE_MESSAGE(reference.has_value(), referenceWhy);
    const std::size_t differing = gfx::DifferingPixels(drawn, *reference, TOLERANCE);
    INFO("compare build/reference/", file, " with tests/reference/", file);
    CHECK(differing <= ALLOWED_PIXELS);
}

constexpr f32 TICK_SECONDS = 1.0F / static_cast<f32>(core::TICKS_PER_SECOND);

// A quarter second of ticks: how far into a tile's uncover `fog_uncovering` is drawn.
constexpr u64 FADE_TICKS = core::TICKS_PER_SECOND / 4;

/// The shipped world map and the seconds its fog takes to fade, for the cases on the world scene.
struct WorldFog {
    std::shared_ptr<const core::WorldMap> map = test::ShippedWorld();
    f32 fadeSeconds = test::ShippedWorldLook(*test::TestManifest(), *map).fog.fadeSeconds;
};

/// Ticks `host` through `view`'s ticks, sending its walks; with `view.fogEased` the fog eases tick by tick and the last
/// tick that explored new land must lie exactly FADE_TICKS - 1 ticks before the picture, so it shows a quarter second of fade.
void TickToPicture(
    const View& view,
    game::Host& host,
    core::Jobs& jobs,
    const std::optional<core::Rect>& sent,
    app::FogFade& fog,
    const WorldFog* world
) {
    std::vector<core::Event> events; // the hits the ticks start, which no picture shows
    u64 version = 0;
    u64 lastExplored = 0;
    for (u64 tick = 1; tick <= view.ticks; ++tick) {
        const auto walk = std::ranges::find(view.walks, tick, &Walk::tick);
        if (walk != view.walks.end() && tick > 1) {
            REQUIRE_MESSAGE(!host.PlayerRoute().has_value(), "the route before tick ", tick, " was still running");
        }
        const std::array<core::Action, 1> actions{ { { .kind = core::ActionKind::WalkTo,
                                                       .point = walk == view.walks.end() ? core::Vec2{} : walk->to } } };
        const core::TickInput input =
            walk != view.walks.end() ? core::TickInput{ .actions = actions, .held = {} } : core::TickInput{};
        host.Tick({ .wall = tick, .simulation = tick, .state = tick }, input, events);
        if (view.fogEased) {
            const core::Snapshot published = Published(host, jobs, tick, sent);
            if (published.fog.version != version) {
                version = published.fog.version;
                lastExplored = tick;
            }
            if (tick < view.ticks) {
                fog.Update(published, *world->map, TICK_SECONDS, world->fadeSeconds);
            }
        }
    }
    if (view.fogEased) {
        const bool inTime = lastExplored > 1 && view.ticks - lastExplored + 1 == FADE_TICKS;
        REQUIRE_MESSAGE(
            inTime,
            "the last tile explored at tick ",
            lastExplored,
            " isn't a quarter second before tick ",
            view.ticks,
            ": set the picture's ticks to ",
            lastExplored + FADE_TICKS - 1
        );
    }
}

/// Has `host` select the fox that spawned first (the lowest ID among them) on simulation tick `tick`.
void SelectFirstFox(game::Host& host, u64 tick) {
    std::vector<core::Event> events; // the hits the select tick starts, which no picture shows
    core::StableId fox{ std::numeric_limits<u64>::max() };
    const core::Registry& entities = host.State()[game::ACTIVE].Entities();
    for (auto [entity, creature, stableId] : entities.view<const game::Creature, const core::StableId>().each()) {
        if (creature.kind == game::CreatureKind::Fox && std::to_underlying(stableId) < std::to_underlying(fox)) {
            fox = stableId;
        }
    }
    const std::array<core::Action, 1> select{ { { .kind = core::ActionKind::Select, .target = fox } } };
    host.Tick({ .wall = tick, .simulation = tick, .state = tick }, { .actions = select, .held = {} }, events);
    REQUIRE(host.Selected() == fox);
}

/// What a case checks on its picture once it matches the reference: with the renderer, snapshot, view and jobs it was
/// drawn with, so it can draw the same frame changed.
using AfterPicture =
    std::function<void(gfx::Renderer&, const core::Snapshot&, const gfx::View&, core::Jobs&, const gfx::Image&)>;

/// What a case checks on the published snapshot before drawing it, with the host that published it and the manifest it
/// draws by.
using BeforePicture = std::function<void(const game::Host&, const core::Snapshot&, const core::Manifest&)>;

void CheckAgainstReference(const View& view, const AfterPicture& after = {}, const BeforePicture& before = {}) {
    core::math::SetFloatingPointEnvironment();
    core::Jobs jobs{ ReferenceWorkers() };
    core::GameData data = test::ShippedData();
    if (view.crowd) {
        data.fox.orbitRadius = CROWD_ORBIT;
        data.fox.orbitWobble = CROWD_WOBBLE;
    }
    const std::shared_ptr<const core::Manifest> manifest = test::TestManifest(); // held: the host and the checks share it
    game::Host host(manifest, view.scene, data);
    host.SetAnimations(test::ShippedAnimations(*manifest));
    // The view sent is the camera's, and only a fixed centre is known before publishing (outlines and crowd follow).
    REQUIRE((!view.asInGame || view.centre.has_value()));
    const gfx::Camera centred{ .centre = view.centre.value_or(gfx::REFERENCE_CENTRE), .zoom = view.zoom };
    const core::Rect area = app::CullArea(centred, static_cast<i32>(view.width), static_cast<i32>(view.height));
    const std::optional<core::Rect> sent = view.asInGame ? std::optional{ area } : std::nullopt;
    // Only the world scene has fog; loading its map and look costs a second the others needn't pay.
    const std::optional<WorldFog> world =
        view.scene == game::WORLD_SCENE ? std::optional<WorldFog>{ std::in_place } : std::nullopt;
    REQUIRE((world || !(view.fogEased || view.cursorOnTarget)));
    app::FogFade fog;
    TickToPicture(view, host, jobs, sent, fog, world ? &*world : nullptr);
    if (!view.walks.empty()) {
        REQUIRE(host.PlayerRoute().has_value() != view.walkEnded);
    }
    if (view.outlines) {
        SelectFirstFox(host, view.ticks + 1);
    }
    if (view.exploreAll) {
        host.Explore(area);
    }
    host.SetDebugSight(view.debugSight);
    const core::Snapshot snapshot = Published(host, jobs, view.asInGame ? view.ticks : 0, sent);
    REQUIRE((world.has_value() || !snapshot.worldMap));
    if (before) {
        before(host, snapshot, *manifest);
    }
    if (world && snapshot.worldMap) {
        fog.Update(snapshot, *world->map, view.fogEased ? TICK_SECONDS : 0.0F, world->fadeSeconds);
    }

    platform::Window window = OpenWindow();
    gfx::Renderer renderer = RendererFor(window, snapshot.scene, jobs);
    gfx::View shown{ .alpha = view.alpha, .camera = { .zoom = view.zoom }, .showcase = false, .fog = fog.Frame() };
    if (view.outlines) {
        const auto player = std::ranges::find(snapshot.ids, host.Player());
        REQUIRE(player != snapshot.ids.end());
        shown.outlined = static_cast<std::size_t>(player - snapshot.ids.begin());
        shown.camera.centre = snapshot.follow.value_or(core::Follow{}).current;
    }
    if (view.crowd) {
        shown.camera.centre = snapshot.follow.value_or(core::Follow{}).current;
    }
    if (view.centre) {
        shown.camera.centre = *view.centre;
    }
    if (view.cursorOnTarget && world) {
        renderer.SetTargetTile(world->map->TileCentre(world->map->TileAt(view.walks.back().to)));
    }
    if (view.refit) {
        static_cast<void>(Captured(renderer, snapshot, shown, jobs, WIDTH / 2, HEIGHT / 3));
    }
    const gfx::Image drawn = Captured(renderer, snapshot, shown, jobs, view.width, view.height);
    CompareWithReference(drawn, view.name);
    if (after) {
        after(renderer, snapshot, shown, jobs, drawn);
    }
}

TEST_CASE("the painted scene: sprites, shadows and overlapping glows, after a smaller picture") {
    CheckAgainstReference({ .name = "painted", .scene = game::PAINTED_SCENE, .refit = true });
}

TEST_CASE("the map cells at zoom 1") {
    CheckAgainstReference({ .name = "cells", .scene = game::CELLS_SCENE });
}

TEST_CASE("the map cells at the smallest zoom: the low mips") {
    CheckAgainstReference({ .name = "cells_far", .scene = game::CELLS_SCENE, .zoom = gfx::MIN_ZOOM });
}

// Halfway from the cultivator, on the start city's tile centre, to the world's portal: both show at the largest zoom.
core::Vec2 StartAndPortal() {
    const std::shared_ptr<const core::WorldMap> map = test::ShippedWorld();
    return map->StartCentre() + (game::WORLD_PORTAL_OFFSET * static_cast<f32>(HALFWAY));
}
// The tile centre of the bridge nearest the start city in `map`, by tiles (the lower index on a tie).
core::Vec2 NearestBridgeToStart(const core::WorldMap& map) {
    const core::TilePoint capital = map.Places()[map.Start()].tile;
    const auto distance = [&](core::TilePoint point) {
        const i64 across = static_cast<i64>(point.column) - static_cast<i64>(capital.column);
        const i64 down = static_cast<i64>(point.row) - static_cast<i64>(capital.row);
        return (across * across) + (down * down);
    };
    std::optional<core::TilePoint> nearest;
    for (u32 tile = 0; tile < map.Columns() * map.Rows(); ++tile) {
        const core::TilePoint point = map.PointOf(tile);
        if ((map.FlagsAt(tile) & std::to_underlying(core::TileFlag::Bridge)) != 0 &&
            (!nearest || distance(point) < distance(*nearest))) {
            nearest = point;
        }
    }
    REQUIRE(nearest.has_value());
    return map.TileCentre(map.TileIndex(nearest.value_or(core::TilePoint{})));
}
// The middle zoom `--camera-path` judges labels at. Labels fade out below 9 pixels, 20 world units × 2/3 × 0.675 on 720
// lines, so this picture is 1080 lines high, as the measured fullscreen window is at least: 12 pixels.
constexpr f32 LABELS_ZOOM = 0.6F;
constexpr u32 FULL_HD_WIDTH = 1920;
constexpr u32 FULL_HD_HEIGHT = 1080;

// The world's pictures are drawn as in the game: centred on the busiest region, the widest one reaches past the widest view
// round the start, the fallback culled to without a view sent. Two seconds in, the travellers have walked on from where
// the world's build set them and the portal's seal has appeared.
TEST_CASE("the world at the smallest zoom over its busiest region: the painted ground and travellers to the edges") {
    CheckAgainstReference(
        { .name = "world_widest",
          .scene = game::WORLD_SCENE,
          .ticks = TWO_SECONDS,
          .zoom = gfx::MIN_ZOOM,
          .centre = game::WORLD_BUSIEST,
          .asInGame = true,
          .exploreAll = true,
          .debugSight = true }
    );
}

TEST_CASE("the world at a middle zoom over its busiest region: travellers with their labels") {
    CheckAgainstReference(
        { .name = "world_middle",
          .scene = game::WORLD_SCENE,
          .ticks = TWO_SECONDS,
          .zoom = LABELS_ZOOM,
          .centre = game::WORLD_BUSIEST,
          .asInGame = true,
          .exploreAll = true,
          .debugSight = true,
          .width = FULL_HD_WIDTH,
          .height = FULL_HD_HEIGHT }
    );
}

TEST_CASE("the world at the largest zoom: the cultivator at the start and the portal") {
    CheckAgainstReference(
        { .name = "world_close",
          .scene = game::WORLD_SCENE,
          .ticks = TWO_SECONDS,
          .zoom = gfx::MAX_ZOOM,
          .centre = StartAndPortal(),
          .asInGame = true,
          .exploreAll = true,
          .debugSight = true }
    );
}

// The capital's name, roads, the river and a bridge at one zoom. Centred on the capital, as the game starts; if the nearest
// bridge, with one bridge sprite's room round it, lies outside that view, the centre moves halfway towards the bridge so
// the picture holds both.
TEST_CASE("the world's capital at a middle zoom: its name, roads, the river and a bridge") {
    const std::shared_ptr<const core::WorldMap> map = test::ShippedWorld();
    const core::Vec2 capital = map->StartCentre();
    const core::Vec2 bridge = NearestBridgeToStart(*map);
    const std::shared_ptr<const core::Manifest> manifest = test::TestManifest(); // held: sprite points into it
    const core::SpriteInfo& sprite = manifest->Sprite(core::atlas::SpriteId::BridgeV);
    const f32 room = static_cast<f32>(std::max(sprite.width, sprite.height));
    const core::Vec2 reach = core::REFERENCE_SIZE * (static_cast<f32>(HALFWAY) / LABELS_ZOOM); // the view's half size
    const bool shows = std::abs(bridge.x - capital.x) + room < reach.x && std::abs(bridge.y - capital.y) + room < reach.y;
    CheckAgainstReference(
        { .name = "world_places",
          .scene = game::WORLD_SCENE,
          .ticks = TWO_SECONDS,
          .zoom = LABELS_ZOOM,
          .centre = shows ? capital : capital + ((bridge - capital) * static_cast<f32>(HALFWAY)),
          .asInGame = true,
          .exploreAll = true,
          .debugSight = true,
          .width = FULL_HD_WIDTH,
          .height = FULL_HD_HEIGHT }
    );
}

// The start, as the game begins, at the widest zoom: the capital's name reads there (a place's name is 18 pixels, a
// creature's label too small to read), though the cultivator stands on it: its label gives way instead of hiding the name.
TEST_CASE("the world at the smallest zoom over the capital: its name reads under the cultivator") {
    const std::shared_ptr<const core::WorldMap> map = test::ShippedWorld();
    CheckAgainstReference(
        { .name = "world_places_widest",
          .scene = game::WORLD_SCENE,
          .ticks = TWO_SECONDS,
          .zoom = gfx::MIN_ZOOM,
          .centre = map->StartCentre(),
          .asInGame = true,
          .exploreAll = true,
          .debugSight = true,
          .width = FULL_HD_WIDTH,
          .height = FULL_HD_HEIGHT }
    );
}

// How far along its route the cultivator is in the route's picture: a few tiles out from the capital, the route's dots still
// ahead of it.
constexpr u64 ROUTE_TICKS = 280;

// A click's route to the tile 8 tiles east of the capital, which leaves the road partway, the cultivator on the road: the
// route's dots and its marker over the tiles, with the travellers on the roads. The view is centred between the two.
TEST_CASE("the world at a middle zoom with the cultivator mid-route: the route line and the travellers") {
    const std::shared_ptr<const core::WorldMap> map = test::ShippedWorld();
    const core::Vec2 target = map->StartCentre() + core::Vec2{ .x = 8.0F * map->TileSize(), .y = 0.0F };
    CheckAgainstReference(
        { .name = "world_route",
          .scene = game::WORLD_SCENE,
          .ticks = ROUTE_TICKS,
          .zoom = LABELS_ZOOM,
          .centre = map->StartCentre() + ((target - map->StartCentre()) * static_cast<f32>(HALFWAY)),
          .asInGame = true,
          .walks = std::array{ Walk{ .tick = 1, .to = target } },
          .exploreAll = true,
          .debugSight = true,
          .width = FULL_HD_WIDTH,
          .height = FULL_HD_HEIGHT }
    );
}

// How far the cultivator is along its way west in the walk's picture: far enough to be mid-stride on a contact frame,
// still among the crowd the travellers make by the capital.
constexpr u64 WALK_TICKS = 44;

/// Which of the cultivator's eight walk frames (0 to 7) `instance` draws, by its place on its atlas page, or none.
std::optional<u32> CultivatorWalkFrame(const core::Manifest& manifest, const core::Instance& instance) {
    constexpr u32 FRAMES = 8;
    for (u32 frame = 0; frame < FRAMES; ++frame) {
        const auto sprite =
            static_cast<core::atlas::SpriteId>(std::to_underlying(core::atlas::SpriteId::CultivatorWalk0) + frame);
        const core::Instance walking = core::MakeInstance(manifest, { .sprite = sprite });
        if (walking.regionMin == instance.regionMin && walking.regionMax == instance.regionMax) {
            return frame;
        }
    }
    return std::nullopt;
}

// The cultivator setting out 4 tiles west from the capital, mirrored, at zoom 1, on a contact frame where its feet are
// furthest apart, with the travellers crowding past it: the names of those over its body are faded off it, and they walk
// both ways on the roads leaving the capital. The case checks the cultivator's mirrored contact frame on the snapshot.
TEST_CASE("the world at zoom 1 with the cultivator walking west: a mirrored contact step among the travellers") {
    const std::shared_ptr<const core::WorldMap> map = test::ShippedWorld();
    const core::Vec2 target = map->StartCentre() - core::Vec2{ .x = 4.0F * map->TileSize(), .y = 0.0F };
    CheckAgainstReference(
        { .name = "world_walk",
          .scene = game::WORLD_SCENE,
          .ticks = WALK_TICKS,
          .zoom = 1.0F,
          .centre = map->StartCentre(),
          .asInGame = true,
          .walks = std::array{ Walk{ .tick = 1, .to = target } },
          .exploreAll = true,
          .debugSight = true,
          .width = FULL_HD_WIDTH,
          .height = FULL_HD_HEIGHT },
        {},
        [](const game::Host& host, const core::Snapshot& snapshot, const core::Manifest& manifest) {
            const auto player = std::ranges::find(snapshot.ids, host.Player());
            REQUIRE(player != snapshot.ids.end());
            const core::Instance& body = snapshot.instances[static_cast<std::size_t>(player - snapshot.ids.begin())];
            CHECK(core::UnpackHalf(static_cast<u16>(body.size & 0xFFFFU)) < 0.0F);
            const std::optional<u32> frame = CultivatorWalkFrame(manifest, body);
            REQUIRE(frame.has_value());
            CHECK_MESSAGE((*frame == 0 || *frame == 4), "the cultivator shows walk frame ", *frame, ", not a contact one");
        }
    );
}

/// The tile centre of the place `key` in `map`.
core::Vec2 PlaceCentre(const core::WorldMap& map, std::string_view key) {
    const std::span<const core::Place> places = map.Places();
    const auto place = std::ranges::find(places, key, &core::Place::key);
    REQUIRE(place != places.end());
    return map.TileCentre(map.TileIndex(place->tile));
}

/// The tile centre of the last waypoint, of all `map`'s rivers, nearest `point`: where the river runs out.
core::Vec2 RiverEndNearest(const core::WorldMap& map, core::Vec2 point) {
    std::optional<core::Vec2> nearest;
    const auto distance = [&](core::Vec2 end) { return std::hypot(end.x - point.x, end.y - point.y); };
    for (const std::vector<core::TilePoint>& river : map.Rivers()) {
        const core::Vec2 end = map.TileCentre(map.TileIndex(river.back()));
        if (!nearest || distance(end) < distance(*nearest)) {
            nearest = end;
        }
    }
    REQUIRE(nearest.has_value());
    return nearest.value_or(core::Vec2{});
}

// The coast by the port at zoom 1, as the world's pictures are drawn: centred between the port and the end of the river
// that runs out beside it, so the river's mouth into the sea, the shore, the water deepening away from it and the port's
// painting all show.
TEST_CASE("the world's coast by the port at zoom 1: a river's mouth, the shore, deep water and the port's painting") {
    const std::shared_ptr<const core::WorldMap> map = test::ShippedWorld();
    const core::Vec2 port = PlaceCentre(*map, "port");
    CheckAgainstReference(
        { .name = "world_coast",
          .scene = game::WORLD_SCENE,
          .ticks = TWO_SECONDS,
          .zoom = 1.0F,
          .centre = port + ((RiverEndNearest(*map, port) - port) * static_cast<f32>(HALFWAY)),
          .asInGame = true,
          .exploreAll = true,
          .debugSight = true }
    );
}

// How far from the sect the mountains' picture is centred, in tiles: east and down, over the range of peaks below it, with
// the sect's painting whole at the picture's left edge.
constexpr core::Vec2 MOUNTAINS_FROM_SECT{ .x = 2.5F, .y = 1.0F };

// The mountains by the sect at zoom 1, as the world's pictures are drawn: ranges of peaks, rock and snow overlapping, the
// sect's painting among them, mist at their feet and the veil over them.
TEST_CASE("the world's mountains by the sect at zoom 1: overlapping ranges, the sect's painting, mist and the veil") {
    const std::shared_ptr<const core::WorldMap> map = test::ShippedWorld();
    CheckAgainstReference(
        { .name = "world_mountains",
          .scene = game::WORLD_SCENE,
          .ticks = TWO_SECONDS,
          .zoom = 1.0F,
          .centre = PlaceCentre(*map, "sect") + (MOUNTAINS_FROM_SECT * map->TileSize()),
          .asInGame = true,
          .exploreAll = true,
          .debugSight = true }
    );
}

// The zoom the fork's picture is drawn at: the whole fork round Ghostlight Woods, both its ends and the danger between,
// fits in the view.
constexpr f32 FORK_ZOOM = 0.3F;

// A road forking past a danger, as the world's pictures are drawn: centred on Ghostlight Woods, the short road through
// its reach and the longer one round it, parting and joining again, the travellers on both.
TEST_CASE("the world's road forking at Ghostlight Woods: the short road past the danger and the long way round") {
    const std::shared_ptr<const core::WorldMap> map = test::ShippedWorld();
    CheckAgainstReference(
        { .name = "world_fork",
          .scene = game::WORLD_SCENE,
          .ticks = TWO_SECONDS,
          .zoom = FORK_ZOOM,
          .centre = PlaceCentre(*map, "ghostlight_woods"),
          .asInGame = true,
          .exploreAll = true,
          .debugSight = true }
    );
}

constexpr u64 FOG_PATH_BACK_TICK = 900;
constexpr u64 FOG_PATH_TICKS = 1800;
constexpr f32 FOG_PATH_TILES = 4.0F;
// The cultivator's third step explores a new row of tiles at tick 187; TickToPicture checks this is a quarter second before.
constexpr u64 FOG_UNCOVER_TICKS = 201;
constexpr f32 FOG_UNCOVER_TILES = 8.0F;

/// A new game's start: the cultivator's diamond of sight over the land it has explored, the clouds past it. Drawn as the
/// game draws it, with the fog but no debug sight and nothing explored by the view; the zooms are the clouds' levels: 1
/// and 0.4 and 0.25 show one level alone, 0.71 two at once.
void CheckFogStart(std::string_view name, f32 zoom) {
    CheckAgainstReference(
        { .name = name,
          .scene = game::WORLD_SCENE,
          .ticks = TWO_SECONDS,
          .zoom = zoom,
          .centre = test::ShippedWorld()->StartCentre(),
          .asInGame = true,
          .width = FULL_HD_WIDTH,
          .height = FULL_HD_HEIGHT }
    );
}

TEST_CASE("a new game's fog at zoom 1: the sight's diamond, the shaded edge and the clouds beyond") {
    CheckFogStart("fog_start_close", 1.0F);
}

TEST_CASE("a new game's fog at zoom 0.71: two levels of cloud cross-fading") {
    CheckFogStart("fog_start_step", 0.71F);
}

TEST_CASE("a new game's fog at zoom 0.4: the clouds' first level") {
    CheckFogStart("fog_start_middle", 0.4F);
}

TEST_CASE("a new game's fog at the smallest zoom: the clouds' second level") {
    CheckFogStart("fog_start_widest", gfx::MIN_ZOOM);
}

// East 4 tiles and back to the capital: the land the cultivator passed stays explored, so it shows drained where it is out of
// sight and misted at sight's far edge, with the clouds beyond.
TEST_CASE("the fog after a route east and back: land explored but out of sight is drained, then misted") {
    const std::shared_ptr<const core::WorldMap> map = test::ShippedWorld();
    const core::Vec2 start = map->StartCentre();
    CheckAgainstReference(
        { .name = "fog_explored_path",
          .scene = game::WORLD_SCENE,
          .ticks = FOG_PATH_TICKS,
          .zoom = LABELS_ZOOM,
          .centre = start,
          .asInGame = true,
          .walks = std::array{ Walk{ .tick = 1, .to = start + core::Vec2{ .x = FOG_PATH_TILES * map->TileSize(), .y = 0.0F } },
                               Walk{ .tick = FOG_PATH_BACK_TICK, .to = start } },
          .walkEnded = true,
          .width = FULL_HD_WIDTH,
          .height = FULL_HD_HEIGHT }
    );
}

// A route into land never seen, its target the far end: the picture is a quarter second into the first step's uncover, the
// route's dots under the clouds and the target cursor over them.
TEST_CASE("the fog uncovering a new tile: a quarter second into its fade, the route under the clouds, the cursor over them") {
    const std::shared_ptr<const core::WorldMap> map = test::ShippedWorld();
    const core::Vec2 start = map->StartCentre();
    const core::Vec2 target = start + core::Vec2{ .x = FOG_UNCOVER_TILES * map->TileSize(), .y = 0.0F };
    CheckAgainstReference(
        { .name = "fog_uncovering",
          .scene = game::WORLD_SCENE,
          .ticks = FOG_UNCOVER_TICKS,
          .zoom = LABELS_ZOOM,
          .centre = start + ((target - start) * static_cast<f32>(HALFWAY)),
          .asInGame = true,
          .walks = std::array{ Walk{ .tick = 1, .to = target } },
          .cursorOnTarget = true,
          .fogEased = true,
          .width = FULL_HD_WIDTH,
          .height = FULL_HD_HEIGHT }
    );
}

/// A walker the world map draws: its villager, its shadow and its name label, by their places in a snapshot, and the
/// world rectangle its villager and shadow cover.
struct Walker {
    std::size_t body = 0;
    std::size_t shadow = 0;
    std::size_t label = 0;
    core::Rect area{};
};

/// The world rectangle `instance` covers at the tick: its quad, unrotated, about its current centre.
core::Rect InstanceArea(const core::Instance& instance) {
    constexpr u32 HALF_BITS = 16;
    constexpr u32 LOW_HALF = 0xFFFFU;
    const core::Vec2 half = core::Vec2{ .x = core::UnpackHalf(static_cast<u16>(instance.size & LOW_HALF)),
                                        .y = core::UnpackHalf(static_cast<u16>(instance.size >> HALF_BITS)) } *
                            static_cast<f32>(HALFWAY);
    return { .min = instance.current - half, .max = instance.current + half };
}

/// Every walker `snapshot` names, found by its label: the villager carrying the label's entity and the shadow at the
/// label's foot.
std::vector<Walker> WalkersIn(const core::Snapshot& snapshot) {
    // The shadow's foot is the label's anchor moved down by its height, so the two may differ in the last bits.
    constexpr f32 SAME_POINT = 0.01F;
    const std::shared_ptr<const core::Manifest> manifest = test::TestManifest();
    std::vector<Walker> walkers;
    for (std::size_t label = 0; label < snapshot.texts.size(); ++label) {
        const core::TextItem& item = snapshot.texts[label];
        if (item.fog != core::TextFog::Sight || !item.npcName) {
            continue;
        }
        const core::Vec2 foot{ .x = item.current.x, .y = item.current.y + item.height };
        const core::Instance expected =
            core::MakeInstance(*manifest, { .sprite = core::atlas::SpriteId::Shadow, .current = foot });
        const auto body = std::ranges::find(snapshot.ids, item.entity);
        const auto shadow = std::ranges::find_if(snapshot.instances, [&](const core::Instance& instance) {
            return instance.regionMin == expected.regionMin && instance.regionMax == expected.regionMax &&
                   std::abs(instance.current.x - expected.current.x) < SAME_POINT &&
                   std::abs(instance.current.y - expected.current.y) < SAME_POINT;
        });
        REQUIRE(body != snapshot.ids.end());
        REQUIRE(shadow != snapshot.instances.end());
        const auto bodyIndex = static_cast<std::size_t>(body - snapshot.ids.begin());
        const core::Rect bodyArea = InstanceArea(snapshot.instances.at(bodyIndex));
        const core::Rect shadowArea = InstanceArea(*shadow);
        walkers.push_back(
            { .body = bodyIndex,
              .shadow = static_cast<std::size_t>(shadow - snapshot.instances.begin()),
              .label = label,
              .area = {
                  .min = { .x = std::min(bodyArea.min.x, shadowArea.min.x), .y = std::min(bodyArea.min.y, shadowArea.min.y) },
                  .max = { .x = std::max(bodyArea.max.x, shadowArea.max.x),
                           .y = std::max(bodyArea.max.y, shadowArea.max.y) } } }
        );
    }
    return walkers;
}

/// Whether every tile whose explored value reaches into `area` through the fog's linear filter (the tiles whose centres
/// lie within a tile of it) is on the map and holds `explored` in `fog`: 0 for never explored, 255 for explored whole.
bool AllTilesHold(const gfx::FogFrame& fog, const core::Rect& area, u8 explored) {
    const auto first = [&](f32 edge) {
        return static_cast<i64>(std::floor((edge / fog.tileSize) - static_cast<f32>(HALFWAY)));
    };
    for (i64 row = first(area.min.y); row <= first(area.max.y) + 1; ++row) {
        for (i64 column = first(area.min.x); column <= first(area.max.x) + 1; ++column) {
            if (row < 0 || column < 0 || row >= i64{ fog.rows } || column >= i64{ fog.columns }) {
                return false;
            }
            const auto tile = static_cast<std::size_t>((row * i64{ fog.columns }) + column);
            if (fog.values[(tile * 2) + gfx::FOG_EXPLORED] != explored) {
                return false;
            }
        }
    }
    return true;
}

/// `area` in the pixels of a `width` by `height` picture drawn with `camera`, if it lies wholly inside the picture.
std::optional<core::Rect> PixelsOf(const core::Rect& area, const gfx::Camera& camera, u32 width, u32 height) {
    const f32 perUnit = gfx::PixelsPerUnit(camera, width, height);
    const core::Vec2 middle =
        core::Vec2{ .x = static_cast<f32>(width), .y = static_cast<f32>(height) } * static_cast<f32>(HALFWAY);
    const core::Rect pixels{ .min = middle + ((area.min - camera.centre) * perUnit),
                             .max = middle + ((area.max - camera.centre) * perUnit) };
    if (pixels.min.x < 0.0F || pixels.min.y < 0.0F || pixels.max.x > static_cast<f32>(width) ||
        pixels.max.y > static_cast<f32>(height)) {
        return std::nullopt;
    }
    return pixels;
}

/// How many pixels inside `box` (pixels, wholly in the pictures) differ in any channel between two pictures of one size.
std::size_t DifferingPixelsIn(const gfx::Image& first, const gfx::Image& second, const core::Rect& box) {
    REQUIRE(first.width == second.width);
    REQUIRE(first.height == second.height);
    std::size_t differing = 0;
    for (auto row = static_cast<u32>(box.min.y); row < static_cast<u32>(std::ceil(box.max.y)); ++row) {
        for (auto column = static_cast<u32>(box.min.x); column < static_cast<u32>(std::ceil(box.max.x)); ++column) {
            const std::size_t offset = ((std::size_t{ row } * first.width) + column) * gfx::BYTES_PER_TEXEL;
            const auto pixel = [offset](const gfx::Image& image) {
                return std::span{ image.rgba }.subspan(offset, gfx::BYTES_PER_TEXEL);
            };
            if (!std::ranges::equal(pixel(first), pixel(second))) {
                ++differing;
            }
        }
    }
    return differing;
}

/// `snapshot` with `walker` taken out: its villager and shadow drawn clear and its label gone. `sequence` is one no other
/// snapshot the renderer drew carried, so it uploads the changed instances rather than keep the last ones.
core::Snapshot Without(const core::Snapshot& snapshot, const Walker& walker, u64 sequence) {
    core::Snapshot without = snapshot;
    // Premultiplied, a clear colour adds nothing, and the batches stay as they were.
    without.instances.at(walker.body).colour = 0;
    without.instances.at(walker.shadow).colour = 0;
    without.texts.erase(without.texts.begin() + static_cast<std::ptrdiff_t>(walker.label));
    without.sequence = sequence;
    return without;
}

// The start with the debug sight on and nothing explored but what the cultivator has seen: every walker in view is
// published, those past the explored land too. Under the clouds no walker, shadow or name may show, through the clouds'
// gaps or over them: the frame with such a walker taken out is the same to the last bit, everywhere (which holds its
// box), as the shade under the clouds is opaque there and its name is not drawn. A walker on explored land still draws.
TEST_CASE("the debug sight past the explored land: walkers there and their names hide under the clouds") {
    CheckAgainstReference(
        { .name = "fog_debug_sight",
          .scene = game::WORLD_SCENE,
          .ticks = TWO_SECONDS,
          .zoom = LABELS_ZOOM,
          .centre = test::ShippedWorld()->StartCentre(),
          .asInGame = true,
          .debugSight = true,
          .width = FULL_HD_WIDTH,
          .height = FULL_HD_HEIGHT },
        [](gfx::Renderer& renderer,
           const core::Snapshot& snapshot,
           const gfx::View& shown,
           core::Jobs& jobs,
           const gfx::Image& drawn) {
            const std::vector<Walker> walkers = WalkersIn(snapshot);
            const auto inPicture = [&](const Walker& walker) {
                return PixelsOf(walker.area, shown.camera, drawn.width, drawn.height).has_value();
            };
            const auto hidden = std::ranges::find_if(walkers, [&](const Walker& walker) {
                return inPicture(walker) && AllTilesHold(shown.fog, walker.area, 0);
            });
            const auto seen = std::ranges::find_if(walkers, [&](const Walker& walker) {
                return inPicture(walker) && AllTilesHold(shown.fog, walker.area, 255);
            });
            REQUIRE_MESSAGE(hidden != walkers.end(), "no walker in the picture stands wholly on land never explored");
            REQUIRE_MESSAGE(seen != walkers.end(), "no walker in the picture stands wholly on explored land");
            const gfx::Image withoutHidden =
                Captured(renderer, Without(snapshot, *hidden, snapshot.sequence + 1), shown, jobs, drawn.width, drawn.height);
            CHECK(gfx::DifferingPixels(drawn, withoutHidden, 0) == 0);
            const gfx::Image withoutSeen =
                Captured(renderer, Without(snapshot, *seen, snapshot.sequence + 2), shown, jobs, drawn.width, drawn.height);
            const std::optional<core::Rect> seenBox = PixelsOf(seen->area, shown.camera, drawn.width, drawn.height);
            CHECK(DifferingPixelsIn(drawn, withoutSeen, seenBox.value_or(core::Rect{})) > 0);
        }
    );
}

TEST_CASE("the arena halfway between two ticks: interpolation and foot-y order") {
    CheckAgainstReference({ .name = "arena_halfway", .scene = game::ARENA_SCENE, .ticks = TWO_SECONDS, .alpha = HALFWAY });
}

TEST_CASE("a fox dissolving, at half its progress") {
    constexpr u64 AURA_TICK = 60; // the aura's first hit, which kills every fox in its reach
    constexpr u64 SHOWN_AT = AURA_TICK + (RULES.dyingTicks / 2);
    constexpr core::Vec2 CRYSTAL_FOOT{ .x = 420.0F, .y = 620.0F };
    core::math::SetFloatingPointEnvironment();
    core::Jobs jobs{ ReferenceWorkers() };
    core::GameData data = game::BuiltInData();
    data.fox.health = 1;
    const std::shared_ptr<const core::Manifest> manifest = test::TestManifest();
    game::Host host(manifest, game::ARENA_SCENE, data);
    host.SetAnimations(test::ShippedAnimations(*manifest));
    std::vector<core::Event> events;
    for (u64 tick = 1; tick <= SHOWN_AT; ++tick) {
        host.Tick({ .wall = tick, .simulation = tick, .state = tick }, {}, events);
    }
    // The dying fox nearest the crystal, centred: the middle of its sprite, half its foot's height over its foot.
    const core::Registry& entities = host.State()[game::ACTIVE].Entities();
    std::optional<core::Vec2> nearest;
    for (auto [entity, body, dying] : entities.view<const game::Body, const game::Dying>().each()) {
        const auto distance = [](core::Vec2 foot) { return std::hypot(foot.x - CRYSTAL_FOOT.x, foot.y - CRYSTAL_FOOT.y); };
        if (!nearest || distance(body.current) < distance(*nearest)) {
            nearest = body.current;
        }
    }
    REQUIRE(nearest.has_value());
    const f32 footY = static_cast<f32>(test::TestManifest()->Sprite(core::atlas::SpriteId::Fox).footY);
    const core::Vec2 centre = nearest.value_or(core::Vec2{}) - core::Vec2{ .x = 0.0F, .y = footY / 2.0F };
    const core::Snapshot snapshot = Published(host, jobs, SHOWN_AT);
    platform::Window window = OpenWindow();
    gfx::Renderer renderer = RendererFor(window, snapshot.scene, jobs);
    const gfx::View view{ .camera = { .centre = centre, .zoom = gfx::MAX_ZOOM }, .showcase = false };
    CompareWithReference(Captured(renderer, snapshot, view, jobs), "fox_dissolving");
}

// An ability cast at CAST_TICK among the foxes to the player's lower left, drawn some ticks later.
constexpr u64 CAST_TICK = 120;
constexpr core::Vec2 AMONG_THE_FOXES{ .x = 690.0F, .y = 700.0F };

// The arena with `slot`'s ability cast at AMONG_THE_FOXES on CAST_TICK, published `after` ticks later, with Qi enough
// for any cast.
core::Snapshot CastThenPublish(core::Slot slot, u64 after, core::Jobs& jobs) {
    // Well past any ability's end: a later picture is a broken computation, which fails here instead of ticking on.
    constexpr u64 MOST_TICKS_AFTER_CAST = 600;
    REQUIRE(after <= MOST_TICKS_AFTER_CAST);
    core::GameData data = game::BuiltInData();
    data.abilities.qiStart = data.abilities.qiMax;
    const std::shared_ptr<const core::Manifest> manifest = test::TestManifest();
    game::Host host(manifest, game::ARENA_SCENE, data);
    host.SetAnimations(test::ShippedAnimations(*manifest));
    std::vector<core::Event> events;
    const std::array<core::Action, 1> cast{ { { .kind = core::ActionKind::Cast, .slot = slot, .point = AMONG_THE_FOXES } } };
    const u64 shownAt = CAST_TICK + after;
    for (u64 tick = 1; tick <= shownAt; ++tick) {
        const core::TickInput input = tick == CAST_TICK ? core::TickInput{ .actions = cast, .held = {} } : core::TickInput{};
        host.Tick({ .wall = tick, .simulation = tick, .state = tick }, input, events);
    }
    return Published(host, jobs, shownAt);
}

// CastThenPublish() of a volley: one in flight.
core::Snapshot CastAndWait(core::Slot slot, u64 after, core::Jobs& jobs) {
    core::Snapshot snapshot = CastThenPublish(slot, after, jobs);
    REQUIRE(snapshot.volleys.size() == 1);
    return snapshot;
}

void CheckVolley(std::string_view name, u64 after, const gfx::View& view = { .showcase = false }) {
    core::math::SetFloatingPointEnvironment();
    core::Jobs jobs{ ReferenceWorkers() };
    core::Snapshot snapshot = CastAndWait(core::Slot::Special1, after, jobs);
    snapshot.seals.clear(); // the seal the cast raises has its own picture, seal_swords, drawn with its look
    platform::Window window = OpenWindow();
    gfx::Renderer renderer = RendererFor(window, snapshot.scene, jobs);
    CompareWithReference(Captured(renderer, snapshot, view, jobs), name);
}

TEST_CASE("the flying swords mid-volley: the ring and the converging paths") {
    // A copy: the game data BuiltInData() returns is a temporary, gone at the end of this line.
    const core::VolleyShape swords = game::BuiltInData().abilities.Of(core::AbilityKind::FlyingSwords).volley;
    // The third ring halfway through fading in round the first two, which stand still, tip to heel (none leaves before
    // its appearing and hold are over): o then O. Then the third wave's middle swords halfway through their flight.
    constexpr u64 THIRD_WAVE = 2;
    const u64 appearing = (THIRD_WAVE * swords.waveGapTicks) + ((swords.staggerTicks + swords.outTicks) / 2);
    REQUIRE(appearing < swords.outTicks + swords.holdTicks);
    CheckVolley("volley_ring", appearing);
    const u64 leaving = (THIRD_WAVE * swords.waveGapTicks) + (swords.staggerTicks / 2) + swords.outTicks + swords.holdTicks +
                        (swords.departJitterTicks / 2);
    CheckVolley("volley_converging", leaving + (swords.flightTicks / 2));
}

TEST_CASE("the flying swords plunging, close up: the foxes they flew at died, so they stay where they fell and fade") {
    // A copy: the game data BuiltInData() returns is a temporary, gone at the end of this line.
    const core::VolleyShape swords = game::BuiltInData().abilities.Of(core::AbilityKind::FlyingSwords).volley;
    // The middle wave's middle swords arrived a few ticks ago, into foxes the first swords killed.
    constexpr u64 SINCE_ARRIVAL = 4;
    const u64 middleWave = swords.waves / 2;
    const u64 after = (middleWave * swords.waveGapTicks) + (swords.staggerTicks / 2) + swords.outTicks + swords.holdTicks +
                      (swords.departJitterTicks / 2) + swords.flightTicks + SINCE_ARRIVAL;
    {
        core::Jobs jobs{ ReferenceWorkers() };
        const core::Snapshot snapshot = CastAndWait(core::Slot::Special1, after, jobs);
        const auto dead = [](const core::VolleyTarget& target) { return target.diedTick != 0; };
        REQUIRE(std::ranges::all_of(snapshot.volleyTargets, dead));
    }
    CheckVolley("volley_plunge", after, { .camera = { .centre = AMONG_THE_FOXES, .zoom = gfx::MAX_ZOOM }, .showcase = false });
}

TEST_CASE("a fire bolt in flight, close up: its burn's colour shows on the pale ground") {
    constexpr u64 IN_FLIGHT = 6; // of about a dozen ticks to the foxes
    core::math::SetFloatingPointEnvironment();
    core::Jobs jobs{ ReferenceWorkers() };
    const core::Snapshot snapshot = CastAndWait(core::Slot::Generator, IN_FLIGHT, jobs);
    const core::VolleyView& bolt = snapshot.volleys.front();
    REQUIRE(bolt.ability == core::AbilityKind::FireBolt);
    const std::span<const core::VolleyTarget> targets =
        std::span{ snapshot.volleyTargets }.subspan(bolt.firstTarget, bolt.targets);
    const core::Vec2 aim = core::SwordAim(bolt.volley, 0, snapshot.simulationTick, 1.0F, targets);
    const core::SwordPose pose = core::SwordAt(bolt.volley, 0, core::RenderTick(snapshot.simulationTick, 1.0), aim);
    REQUIRE(pose.shown > 0.0F);
    platform::Window window = OpenWindow();
    gfx::Renderer renderer = RendererFor(window, snapshot.scene, jobs);
    const gfx::View view{ .camera = { .centre = pose.position, .zoom = gfx::MAX_ZOOM }, .showcase = false };
    CompareWithReference(Captured(renderer, snapshot, view, jobs), "bolt_burn");
}

// The poison lance cast this many ticks before the picture: its burst a third of the way through, its slot cooling.
constexpr u64 SINCE_LANCE = 4;

TEST_CASE("the poison lance's burst, close up: a flash at the point in the poison's colour") {
    core::math::SetFloatingPointEnvironment();
    core::Jobs jobs{ ReferenceWorkers() };
    const core::Snapshot snapshot = CastThenPublish(core::Slot::Spender, SINCE_LANCE, jobs);
    REQUIRE(snapshot.flashes.size() == 1);
    platform::Window window = OpenWindow();
    gfx::Renderer renderer = RendererFor(window, snapshot.scene, jobs);
    const gfx::View view{ .camera = { .centre = AMONG_THE_FOXES, .zoom = gfx::MAX_ZOOM }, .showcase = false };
    CompareWithReference(Captured(renderer, snapshot, view, jobs), "lance_burst");
}

TEST_CASE("new effects change the next picture of the same snapshot, and the shipped ones bring it back") {
    constexpr f32 TIMES = 3.0F;
    core::math::SetFloatingPointEnvironment();
    core::Jobs jobs{ ReferenceWorkers() };
    const core::Snapshot snapshot = CastThenPublish(core::Slot::Spender, SINCE_LANCE, jobs);
    REQUIRE(snapshot.flashes.size() == 1);
    platform::Window window = OpenWindow();
    gfx::Renderer renderer = RendererFor(window, snapshot.scene, jobs);
    const gfx::View view{ .camera = { .centre = AMONG_THE_FOXES, .zoom = gfx::MAX_ZOOM }, .showcase = false };
    const gfx::Image shipped = Captured(renderer, snapshot, view, jobs);
    core::Effects bigger;
    bigger.poisonLance.startScale *= TIMES;
    bigger.poisonLance.endScale *= TIMES;
    renderer.SetEffects(bigger);
    const gfx::Image changed = Captured(renderer, snapshot, view, jobs);
    CHECK(changed.rgba != shipped.rgba);
    renderer.SetEffects(core::Effects{});
    const gfx::Image restored = Captured(renderer, snapshot, view, jobs);
    CHECK(restored.rgba == shipped.rgba);

    // A glow tuned live while a volley flies (the debug data watch): a smaller sword aura shows in the next picture.
    constexpr u64 SINCE_SWORDS = 30; // half a second: the first rings stand and their first swords leave
    constexpr f32 SMALLER_AURA = 4.0F;
    core::Snapshot swords = CastAndWait(core::Slot::Special1, SINCE_SWORDS, jobs);
    swords.seals.clear(); // as in CheckVolley(): the seal the cast raises has its own picture
    const gfx::Image auraShipped = Captured(renderer, swords, { .showcase = false }, jobs);
    core::Effects smaller;
    smaller.glows.at(std::to_underlying(core::GlowRole::FlyingSwords)).size = SMALLER_AURA;
    renderer.SetEffects(smaller);
    const gfx::Image auraChanged = Captured(renderer, swords, { .showcase = false }, jobs);
    CHECK(auraChanged.rgba != auraShipped.rgba);
    renderer.SetEffects(core::Effects{});
    const gfx::Image auraRestored = Captured(renderer, swords, { .showcase = false }, jobs);
    CHECK(auraRestored.rgba == auraShipped.rgba);
}

// The seal the flying swords raise, as their cast raises it: in the damage element, its outer radius `size`, raised at
// `startTick` and never ending, so a picture holds it whatever its tick.
constexpr std::string_view SWORD_SEAL = "sword_formation";
core::Seal SwordSeal(core::Vec2 point, f32 size, u64 startTick) {
    return { .key = core::SealKeyOf(SWORD_SEAL),
             .point = point,
             .size = size,
             .startTick = startTick,
             .endTick = core::NEVER_ENDS,
             .element = core::HitKind::Damage,
             .hasElement = true };
}

// The seals' pictures are drawn at this tick, of a seal raised SINCE_RAISED ticks before: whole, its rings turned.
constexpr u64 SEAL_TICK = 600;
constexpr u64 SINCE_RAISED = 90;

// The arena at rest at SEAL_TICK with the swords' seal at its shipped size among the foxes, which stand on it.
core::Snapshot ArenaWithSwordSeal(core::Jobs& jobs) {
    const std::shared_ptr<const core::Manifest> manifest = test::TestManifest();
    game::Host host(manifest);
    host.SetAnimations(test::ShippedAnimations(*manifest));
    core::Snapshot snapshot = Published(host, jobs, SEAL_TICK);
    // A copy: the game data BuiltInData() returns is a temporary, gone at the end of this line.
    const std::optional<core::SealCast> cast = game::BuiltInData().abilities.Of(core::AbilityKind::FlyingSwords).seal;
    REQUIRE(cast.has_value());
    snapshot.seals.push_back(SwordSeal(AMONG_THE_FOXES, cast.value_or(core::SealCast{}).size, SEAL_TICK - SINCE_RAISED));
    return snapshot;
}

TEST_CASE("a seal on the pale ground: coloured lines glowing on their wash") {
    core::math::SetFloatingPointEnvironment();
    core::Jobs jobs{ ReferenceWorkers() };
    const core::Snapshot snapshot = ArenaWithSwordSeal(jobs);
    platform::Window window = OpenWindow();
    gfx::Renderer renderer = RendererFor(window, snapshot.scene, jobs);
    const gfx::View view{ .camera = { .centre = AMONG_THE_FOXES, .zoom = gfx::MAX_ZOOM }, .showcase = false };
    CompareWithReference(Captured(renderer, snapshot, view, jobs), "seal_ground");
}

TEST_CASE("new seals change the next picture of the same snapshot") {
    constexpr f32 WIDER = 4.0F;
    core::math::SetFloatingPointEnvironment();
    core::Jobs jobs{ ReferenceWorkers() };
    const core::Snapshot snapshot = ArenaWithSwordSeal(jobs);
    platform::Window window = OpenWindow();
    gfx::Renderer renderer = RendererFor(window, snapshot.scene, jobs);
    const core::Seals shipped = test::ShippedSeals();
    renderer.SetSeals(shipped);
    const gfx::View view{ .camera = { .centre = AMONG_THE_FOXES, .zoom = gfx::MAX_ZOOM }, .showcase = false };
    const gfx::Image drawn = Captured(renderer, snapshot, view, jobs);
    // A part's width, which only a new pack of the table carries to the GPU.
    core::Seals wider = shipped;
    const auto look =
        std::ranges::find(wider.looks, core::SealKeyOf(SWORD_SEAL), &std::pair<core::SealKey, core::SealLook>::first);
    REQUIRE(look != wider.looks.end());
    REQUIRE_FALSE(look->second.layers.empty());
    REQUIRE_FALSE(look->second.layers.front().parts.empty());
    look->second.layers.front().parts.front().width *= WIDER;
    renderer.SetSeals(wider);
    const gfx::Image changed = Captured(renderer, snapshot, view, jobs);
    CHECK(changed.rgba != drawn.rgba);
    renderer.SetSeals(shipped);
    const gfx::Image restored = Captured(renderer, snapshot, view, jobs);
    CHECK(restored.rgba == drawn.rgba);
}

TEST_CASE("an overhead seal's light on the pale ground: pillars falling from it, sparks rising") {
    // The swords' seal's look hung overhead, with pillars and more sparks: a look made here, as the table ships none yet.
    constexpr std::string_view LIT = "lit_overhead";
    constexpr f32 LIFT = 170.0F;
    constexpr f32 SIZE = 260.0F;
    constexpr core::Vec2 BELOW{ .x = 0.0F, .y = 110.0F }; // its point, from the foxes: its pillars reach the ground there
    constexpr core::SealLight LIGHT{ .pillars = 12,
                                     .pillarHeight = 160.0F,
                                     .pillarWidth = 0.035F,
                                     .pillarFade = 0.6F,
                                     .pillarCycle = 1.6,
                                     .sparks = 40,
                                     .sparkRise = 40.0F,
                                     .sparkLife = 1.2,
                                     .sparkSize = 0.035F };
    core::math::SetFloatingPointEnvironment();
    core::Jobs jobs{ ReferenceWorkers() };
    const std::shared_ptr<const core::Manifest> manifest = test::TestManifest();
    game::Host host(manifest);
    host.SetAnimations(test::ShippedAnimations(*manifest));
    core::Snapshot snapshot = Published(host, jobs, SEAL_TICK);
    core::Seal seal = SwordSeal(AMONG_THE_FOXES + BELOW, SIZE, SEAL_TICK - SINCE_RAISED);
    seal.key = core::SealKeyOf(LIT);
    snapshot.seals.push_back(seal);
    core::Seals seals = test::ShippedSeals();
    const core::SealLook* swords = seals.Find(core::SealKeyOf(SWORD_SEAL));
    REQUIRE(swords != nullptr);
    core::SealLook look = *swords;
    look.plane = core::SealPlane::Overhead;
    look.lift = LIFT;
    look.light = LIGHT;
    seals.looks.emplace_back(seal.key, std::move(look));
    std::ranges::sort(seals.looks, {}, &std::pair<core::SealKey, core::SealLook>::first);
    platform::Window window = OpenWindow();
    gfx::Renderer renderer = RendererFor(window, snapshot.scene, jobs);
    renderer.SetSeals(seals);
    const gfx::View view{ .camera = { .centre = AMONG_THE_FOXES, .zoom = gfx::MAX_ZOOM }, .showcase = false };
    CompareWithReference(Captured(renderer, snapshot, view, jobs), "seal_light");
}

// The arena at rest at SEAL_TICK with its showcase seals, in the shipped looks, shown by `view` (the showcase drawn).
void CheckShowcase(std::string_view name, const gfx::View& view) {
    core::math::SetFloatingPointEnvironment();
    core::Jobs jobs{ ReferenceWorkers() };
    const std::shared_ptr<const core::Manifest> manifest = test::TestManifest();
    game::Host host(manifest);
    host.SetAnimations(test::ShippedAnimations(*manifest));
    const core::Snapshot snapshot = Published(host, jobs, SEAL_TICK);
    const bool shown = std::ranges::any_of(snapshot.seals, &core::Seal::showcase);
    REQUIRE(shown);
    platform::Window window = OpenWindow();
    gfx::Renderer renderer = RendererFor(window, snapshot.scene, jobs);
    CompareWithReference(Captured(renderer, snapshot, view, jobs), name);
}

TEST_CASE("the arena's showcase at zoom 1: seals of every kind and placement round the fight") {
    CheckShowcase("seal_showcase", {});
}

// Close up, each of the showcase's seals (game/scenes/arena.cpp's SHOWCASE) is in one of these.
TEST_CASE("the showcase close up: the overhead seal's pillars falling into its shadow, and the small seals of 1 and 3 rings") {
    constexpr core::Vec2 OVERHEAD_AND_SMALL{ .x = 970.0F, .y = 270.0F };
    CheckShowcase("seal_showcase_above", { .camera = { .centre = OVERHEAD_AND_SMALL, .zoom = gfx::MAX_ZOOM } });
}

TEST_CASE("the showcase close up: the grand seal and the upright seal with its satellites") {
    constexpr core::Vec2 GRAND_AND_UPRIGHT{ .x = 480.0F, .y = 800.0F };
    CheckShowcase("seal_showcase_left", { .camera = { .centre = GRAND_AND_UPRIGHT, .zoom = gfx::MAX_ZOOM } });
}

TEST_CASE("the showcase close up: the tiers of square and diamond frames") {
    constexpr core::Vec2 TIERS{ .x = 975.0F, .y = 810.0F };
    CheckShowcase("seal_showcase_tiers", { .camera = { .centre = TIERS, .zoom = gfx::MAX_ZOOM } });
}

TEST_CASE("the showcase close up: the flames spilling past their ring, and the drifting shards") {
    constexpr core::Vec2 FLAME{ .x = 1440.0F, .y = 810.0F };
    CheckShowcase("seal_showcase_flame", { .camera = { .centre = FLAME, .zoom = gfx::MAX_ZOOM } });
}

TEST_CASE("the swords' seal mid-formation, under their rings") {
    // A copy: the game data BuiltInData() returns is a temporary, gone at the end of this line.
    const core::VolleyShape swords = game::BuiltInData().abilities.Of(core::AbilityKind::FlyingSwords).volley;
    // As volley_ring: the third ring halfway through fading in round the first two, which stand still; the seal has just
    // finished appearing under them.
    constexpr u64 THIRD_WAVE = 2;
    const u64 forming = (THIRD_WAVE * swords.waveGapTicks) + ((swords.staggerTicks + swords.outTicks) / 2);
    REQUIRE(forming < swords.outTicks + swords.holdTicks);
    core::math::SetFloatingPointEnvironment();
    core::Jobs jobs{ ReferenceWorkers() };
    const core::Snapshot snapshot = CastAndWait(core::Slot::Special1, forming, jobs);
    const std::vector<core::Seal> raised = test::RaisedSeals(snapshot);
    REQUIRE(raised.size() == 1);
    const core::Vec2 point = raised.front().point; // at the rings' centre, under the caster
    platform::Window window = OpenWindow();
    gfx::Renderer renderer = RendererFor(window, snapshot.scene, jobs);
    constexpr f32 WHOLE_SEAL = 1.5F; // close, with the whole seal and its rings in the picture
    const gfx::View view{ .camera = { .centre = point, .zoom = WHOLE_SEAL }, .showcase = false };
    CompareWithReference(Captured(renderer, snapshot, view, jobs), "seal_swords");
}

TEST_CASE("a first capture cancelled after its uploads leaves text, sword trails and seals drawing") {
    constexpr u64 SINCE_SWORDS = 30; // a ring stands and its first swords leave: trails, the seal and labels all show
    constexpr i64 NUMBER = 42;
    core::math::SetFloatingPointEnvironment();
    core::Jobs jobs{ ReferenceWorkers() };
    const core::Snapshot snapshot = CastAndWait(core::Slot::Special1, SINCE_SWORDS, jobs);
    REQUIRE_FALSE(snapshot.seals.empty());
    const std::array<core::TextItem, 1> number{
        { { .kind = core::TextKind::Number, .value = NUMBER, .previous = AMONG_THE_FOXES, .current = AMONG_THE_FOXES } }
    };
    const gfx::View view{ .camera = { .centre = AMONG_THE_FOXES, .zoom = gfx::MAX_ZOOM }, .showcase = false };
    platform::Window window = OpenWindow();
    // One renderer holds the window at a time: the untouched one is gone before the cancelled one is made.
    const gfx::Image expected = [&] {
        gfx::Renderer untouched = RendererFor(window, snapshot.scene, jobs);
        return Captured(untouched, snapshot, view, jobs, WIDTH, HEIGHT, number);
    }();
    // The same frame from a renderer whose first capture is cancelled after recording every upload: its quad index
    // buffers were never submitted filled, so the second capture must fill them again.
    gfx::Renderer cancelled = RendererFor(window, snapshot.scene, jobs);
    cancelled.CancelNextCapture();
    CHECK_FALSE(cancelled.Capture(snapshot, view, jobs, WIDTH, HEIGHT, number).has_value());
    const gfx::Image retried = Captured(cancelled, snapshot, view, jobs, WIDTH, HEIGHT, number);
    CHECK(gfx::DifferingPixels(retried, expected, 0) == 0);
}

/// A text width below the date line's least box, whatever the text: the picture takes no click.
f32 Narrow(std::string_view /*text*/) {
    return 0.0F;
}

TEST_CASE("the HUD at zoom 1, one slot cooling down") {
    core::math::SetFloatingPointEnvironment();
    core::Jobs jobs{ ReferenceWorkers() };
    const core::Snapshot snapshot = CastThenPublish(core::Slot::Spender, SINCE_LANCE, jobs);
    REQUIRE(snapshot.caster.has_value());
    std::expected<core::Strings, core::Error> strings = data::LoadStrings(Assets() / "data");
    const std::string stringsWhy = strings.error_or(core::Error{}).message;
    REQUIRE_MESSAGE(strings.has_value(), stringsWhy);
    app::Hud hud(std::make_shared<const core::Strings>(std::move(*strings)), {}, core::UiColours{}); // parentheses: MSVC C4868
    std::vector<gfx::HudLine> lines;
    std::vector<gfx::HudBar> bars;
    hud.Build(
        snapshot.caster.value_or(core::CasterView{}), core::RenderTick(snapshot.simulationTick, 1.0), HEIGHT, lines, bars
    );
    // The date line too, paused, so its right-aligned text is in the picture.
    constexpr core::CalendarView PAUSED_MARCH_TWELFTH{ .month = 2, .day = 11, .paused = true };
    hud.BuildDate(PAUSED_MARCH_TWELFTH, WIDTH, Narrow, lines);
    platform::Window window = OpenWindow();
    gfx::Renderer renderer = RendererFor(window, snapshot.scene, jobs);
    const gfx::Image drawn =
        Captured(renderer, snapshot, { .showcase = false }, jobs, WIDTH, HEIGHT, {}, { .lines = lines, .bars = bars });
    CompareWithReference(drawn, "hud_zoom_one");
}

// A frame repeated unchanged, as a paused game draws it, copies nothing to the GPU; one whose inputs changed copies what
// they build, and draws as a renderer drawing it first would.

/// A frame to draw: a snapshot as a view shows it, with the main thread's texts, the HUD and the target cursor's tile.
struct Shot {
    std::string_view why;
    const core::Snapshot* snapshot = nullptr;
    gfx::View view{};
    std::span<const core::TextItem> extra{};
    gfx::HudDraw hud{};
    std::optional<core::Vec2> cursor = std::nullopt;
    u32 width = WIDTH;
    u32 height = HEIGHT;
};

gfx::Image Drawn(gfx::Renderer& renderer, const Shot& shot, core::Jobs& jobs) {
    renderer.SetTargetTile(shot.cursor);
    return Captured(renderer, *shot.snapshot, shot.view, jobs, shot.width, shot.height, shot.extra, shot.hud);
}

/// Each of `shots` after the first, drawn by one renderer straight after the shot before it, matches the same shot drawn
/// by a renderer that drew nothing before: no upload the renderer kept from the shot before shows. Each shot must look
/// different from the one before, or nothing is checked.
void CheckEachDrawnAsFirst(platform::Window& window, core::SceneId scene, core::Jobs& jobs, std::span<const Shot> shots) {
    // One renderer holds the window at a time: each first drawing's is gone before the next is made.
    std::vector<gfx::Image> first;
    for (const Shot& shot : shots.subspan(1)) {
        gfx::Renderer fresh = RendererFor(window, scene, jobs);
        first.push_back(Drawn(fresh, shot, jobs));
    }
    gfx::Renderer kept = RendererFor(window, scene, jobs);
    gfx::Image before = Drawn(kept, shots.front(), jobs);
    for (std::size_t index = 1; index < shots.size(); ++index) {
        const Shot& shot = shots[index];
        INFO(shot.why);
        const gfx::Image after = Drawn(kept, shot, jobs);
        CHECK(kept.LastUploads() > 0);
        REQUIRE(gfx::DifferingPixels(before, first.at(index - 1), 0) > 0);
        CHECK(gfx::DifferingPixels(after, first.at(index - 1), 0) == 0);
        before = after;
    }
}

/// The world the cultivator set out on to the tile FOG_UNCOVER_TILES east of the capital, FOG_UNCOVER_TICKS in, published
/// culled to `camera`'s view between the two on a FULL_HD_WIDTH by FULL_HD_HEIGHT picture as the game sends it, and its fog
/// snapped to it: the map, its clouds, the route and the travellers' labels.
struct WorldMidRoute {
    std::shared_ptr<const core::WorldMap> map = test::ShippedWorld();
    core::Vec2 target = map->StartCentre() + core::Vec2{ .x = FOG_UNCOVER_TILES * map->TileSize(), .y = 0.0F };
    gfx::Camera camera{ .centre = map->StartCentre() + ((target - map->StartCentre()) * static_cast<f32>(HALFWAY)),
                        .zoom = LABELS_ZOOM };
    core::Snapshot snapshot;
    app::FogFade fog;

    explicit WorldMidRoute(core::Jobs& jobs) {
        const std::shared_ptr<const core::Manifest> manifest = test::TestManifest();
        game::Host host(manifest, game::WORLD_SCENE, test::ShippedData());
        host.SetAnimations(test::ShippedAnimations(*manifest));
        std::vector<core::Event> events; // the hits the ticks start, which no picture shows
        const std::array<core::Action, 1> walk{ { { .kind = core::ActionKind::WalkTo, .point = target } } };
        for (u64 tick = 1; tick <= FOG_UNCOVER_TICKS; ++tick) {
            const core::TickInput input = tick == 1 ? core::TickInput{ .actions = walk, .held = {} } : core::TickInput{};
            host.Tick({ .wall = tick, .simulation = tick, .state = tick }, input, events);
        }
        REQUIRE(host.PlayerRoute().has_value());
        snapshot = Published(
            host,
            jobs,
            FOG_UNCOVER_TICKS,
            app::CullArea(camera, static_cast<i32>(FULL_HD_WIDTH), static_cast<i32>(FULL_HD_HEIGHT))
        );
        REQUIRE(snapshot.worldMap);
        REQUIRE_FALSE(snapshot.route.empty());
        fog.Update(snapshot, *map, 0.0F, test::ShippedWorldLook(*manifest, *map).fog.fadeSeconds);
    }
};

/// The arena SINCE_SWORDS ticks after the flying swords' cast, close up among the foxes, with a damage number, a HUD line
/// and a HUD bar: a raised seal, swords and their trails, labels, texts from the main thread and the HUD.
struct ArenaMidVolley {
    static constexpr u64 SINCE_SWORDS = 30; // a ring stands and its first swords leave: trails, the seal and labels all show
    core::Snapshot snapshot;
    gfx::View view{ .camera = { .centre = AMONG_THE_FOXES, .zoom = gfx::MAX_ZOOM }, .showcase = false };
    std::array<core::TextItem, 1> number{
        { { .kind = core::TextKind::Number, .value = 42, .previous = AMONG_THE_FOXES, .current = AMONG_THE_FOXES } }
    };
    std::array<gfx::HudLine, 1> lines{
        { { .text = "Qi", .topLeft = { .x = 20.0F, .y = 20.0F }, .colour = core::TEXT_WHITE } }
    };
    std::array<gfx::HudBar, 1> bars{ { { .topLeft = { .x = 20.0F, .y = 60.0F },
                                         .size = { .x = 200.0F, .y = 12.0F },
                                         .fraction = 0.25F,
                                         .fill = core::TEXT_WHITE,
                                         .background = 0xFF000000U } } };

    explicit ArenaMidVolley(core::Jobs& jobs)
      : snapshot{ CastAndWait(core::Slot::Special1, SINCE_SWORDS, jobs) } {
        REQUIRE_FALSE(snapshot.seals.empty());
        REQUIRE_FALSE(snapshot.texts.empty());
    }

    [[nodiscard]] Shot ShotOf() const {
        return { .why = "the arena mid-volley",
                 .snapshot = &snapshot,
                 .view = view,
                 .extra = number,
                 .hud = { .lines = lines, .bars = bars } };
    }
};

TEST_CASE("a paused, unchanged frame uploads nothing") {
    core::math::SetFloatingPointEnvironment();
    core::Jobs jobs{ ReferenceWorkers() };
    platform::Window window = OpenWindow();
    {
        const WorldMidRoute world(jobs);
        gfx::Renderer renderer = RendererFor(window, world.snapshot.scene, jobs);
        const Shot shot{ .why = "the world mid-route",
                         .snapshot = &world.snapshot,
                         .view = { .camera = world.camera, .showcase = false, .fog = world.fog.Frame() },
                         .cursor = world.map->TileCentre(world.map->TileAt(world.target)),
                         .width = FULL_HD_WIDTH,
                         .height = FULL_HD_HEIGHT };
        const gfx::Image first = Drawn(renderer, shot, jobs);
        CHECK(renderer.LastUploads() > 0);
        const gfx::Image again = Drawn(renderer, shot, jobs);
        CHECK(renderer.LastUploads() == 0);
        CHECK(gfx::DifferingPixels(first, again, 0) == 0);
    }
    const ArenaMidVolley arena(jobs);
    gfx::Renderer renderer = RendererFor(window, arena.snapshot.scene, jobs);
    const gfx::Image first = Drawn(renderer, arena.ShotOf(), jobs);
    CHECK(renderer.LastUploads() > 0);
    const gfx::Image again = Drawn(renderer, arena.ShotOf(), jobs);
    CHECK(renderer.LastUploads() == 0);
    CHECK(gfx::DifferingPixels(first, again, 0) == 0);
}

TEST_CASE("a new snapshot uploads again") {
    core::math::SetFloatingPointEnvironment();
    core::Jobs jobs{ ReferenceWorkers() };
    platform::Window window = OpenWindow();
    const ArenaMidVolley arena(jobs);
    gfx::Renderer renderer = RendererFor(window, arena.snapshot.scene, jobs);
    static_cast<void>(Drawn(renderer, arena.ShotOf(), jobs));
    static_cast<void>(Drawn(renderer, arena.ShotOf(), jobs));
    REQUIRE(renderer.LastUploads() == 0);
    core::Snapshot next = arena.snapshot;
    ++next.sequence;
    Shot shot = arena.ShotOf();
    shot.snapshot = &next;
    static_cast<void>(Drawn(renderer, shot, jobs));
    CHECK(renderer.LastUploads() > 0);
}

TEST_CASE("a world frame whose fog, cursor, camera or size alone changed draws as a fresh renderer draws it") {
    core::math::SetFloatingPointEnvironment();
    core::Jobs jobs{ ReferenceWorkers() };
    const WorldMidRoute world(jobs);
    // The fog lifted from the whole map: the snapshot and the camera stay, so only the fog frame tells the clouds it went.
    const gfx::FogFrame fogged = world.fog.Frame();
    std::vector<u8> explored(fogged.values.begin(), fogged.values.end());
    for (std::size_t tile = 0; tile < explored.size(); tile += 2) {
        explored[tile + gfx::FOG_EXPLORED] = std::numeric_limits<u8>::max();
    }
    gfx::FogFrame lifted = fogged;
    lifted.values = explored;
    lifted.revision = fogged.revision + 1;
    const core::Vec2 cursor = world.map->TileCentre(world.map->TileAt(world.target));
    const Shot start{ .why = "the world mid-route",
                      .snapshot = &world.snapshot,
                      .view = { .camera = world.camera, .showcase = false, .fog = fogged },
                      .cursor = cursor,
                      .width = FULL_HD_WIDTH,
                      .height = FULL_HD_HEIGHT };
    Shot clear = start;
    clear.why = "the fog lifted";
    clear.view.fog = lifted;
    Shot moved = clear;
    moved.why = "the cursor a tile north";
    moved.cursor = cursor - core::Vec2{ .x = 0.0F, .y = world.map->TileSize() };
    Shot panned = moved;
    panned.why = "the camera a tile east and closer";
    panned.view.camera = { .centre = world.camera.centre + core::Vec2{ .x = world.map->TileSize(), .y = 0.0F },
                           .zoom = world.camera.zoom * 1.25F };
    Shot smaller = panned;
    smaller.why = "a smaller picture";
    smaller.width = WIDTH;
    smaller.height = HEIGHT;
    const std::array<Shot, 5> shots{ { start, clear, moved, panned, smaller } };
    platform::Window window = OpenWindow();
    CheckEachDrawnAsFirst(window, world.snapshot.scene, jobs, shots);
}

TEST_CASE("an arena frame whose render clock, camera, own texts or HUD alone changed draws as a fresh renderer draws it") {
    core::math::SetFloatingPointEnvironment();
    core::Jobs jobs{ ReferenceWorkers() };
    const ArenaMidVolley arena(jobs);
    const Shot start = arena.ShotOf();
    Shot clock = start;
    clock.why = "the render clock half a tick back";
    clock.view.alpha = HALFWAY;
    Shot panned = clock;
    panned.why = "the camera a little east";
    panned.view.camera.centre = AMONG_THE_FOXES + core::Vec2{ .x = 40.0F, .y = 0.0F };
    const std::array<core::TextItem, 1> otherNumber{ { [&] {
        core::TextItem item = arena.number.front();
        item.value = 7;
        return item;
    }() } };
    Shot texts = panned;
    texts.why = "another damage number";
    texts.extra = otherNumber;
    const std::array<gfx::HudLine, 1> otherLines{ { [&] {
        gfx::HudLine line = arena.lines.front();
        line.text = "Health";
        return line;
    }() } };
    Shot lines = texts;
    lines.why = "another HUD line";
    lines.hud.lines = otherLines;
    const std::array<gfx::HudBar, 1> otherBars{ { [&] {
        gfx::HudBar bar = arena.bars.front();
        bar.fraction = 0.75F;
        return bar;
    }() } };
    Shot bars = lines;
    bars.why = "a HUD bar filled further";
    bars.hud.bars = otherBars;
    const std::array<Shot, 6> shots{ { start, clock, panned, texts, lines, bars } };
    platform::Window window = OpenWindow();
    CheckEachDrawnAsFirst(window, arena.snapshot.scene, jobs, shots);
}

TEST_CASE("a capture cancelled after its uploads, then the frame drawn before it, draws that frame as before") {
    core::math::SetFloatingPointEnvironment();
    core::Jobs jobs{ ReferenceWorkers() };
    const ArenaMidVolley arena(jobs);
    platform::Window window = OpenWindow();
    gfx::Renderer renderer = RendererFor(window, arena.snapshot.scene, jobs);
    const Shot shot = arena.ShotOf();
    const gfx::Image drawn = Drawn(renderer, shot, jobs);
    // Every upload of another frame recorded, then dropped: what the renderer holds of the first may be gone with it.
    gfx::View other = shot.view;
    other.alpha = HALFWAY;
    other.camera.centre = other.camera.centre + core::Vec2{ .x = 40.0F, .y = 0.0F };
    renderer.CancelNextCapture();
    CHECK_FALSE(renderer.Capture(arena.snapshot, other, jobs, shot.width, shot.height, shot.extra, shot.hud).has_value());
    const gfx::Image again = Drawn(renderer, shot, jobs);
    CHECK(renderer.LastUploads() > 0);
    CHECK(gfx::DifferingPixels(drawn, again, 0) == 0);
}

TEST_CASE("the hovered entity's pale outline and the selected one's gold, close up") {
    CheckAgainstReference({ .name = "outlines", .scene = game::ARENA_SCENE, .zoom = gfx::MAX_ZOOM, .outlines = true });
}

// The arena at tick GLOW_TICK, where the shrine, the stele and the ice crystal wear the demo glows (game::DemoGlow()), its
// snapshot stamped with that tick as core::Logic stamps it, shown at `zoom` round `centre`. Each glow is near its strongest
// there: the pulse an eighth of a beat past its top (0.87), the charge just full and held (1), the progress showing its
// second loop's result (1).
void CheckGlows(std::string_view name, f32 zoom, core::Vec2 centre) {
    constexpr u64 GLOW_TICK = 492;
    core::math::SetFloatingPointEnvironment();
    core::Jobs jobs{ ReferenceWorkers() };
    const std::shared_ptr<const core::Manifest> manifest = test::TestManifest();
    game::Host host(manifest, game::ARENA_SCENE, game::BuiltInData());
    host.SetAnimations(test::ShippedAnimations(*manifest));
    std::vector<core::Event> events;
    for (u64 tick = 1; tick <= GLOW_TICK; ++tick) {
        host.Tick({ .wall = tick, .simulation = tick, .state = tick }, {}, events);
    }
    const core::Snapshot snapshot = Published(host, jobs, GLOW_TICK);
    platform::Window window = OpenWindow();
    gfx::Renderer renderer = RendererFor(window, snapshot.scene, jobs);
    const gfx::View view{ .camera = { .centre = centre, .zoom = zoom }, .showcase = false };
    CompareWithReference(Captured(renderer, snapshot, view, jobs), name);
}

TEST_CASE("the demo glows at zoom 1") {
    // Among the shrine (its foot at 960, 330), the stele (760, 980) and the crystal (420, 620): all three in view.
    constexpr core::Vec2 AMONG_THE_THREE{ .x = 720.0F, .y = 580.0F };
    CheckGlows("glows_zoom_one", 1.0F, AMONG_THE_THREE);
}

TEST_CASE("at zoom 2 the glows thin") {
    // Between the crystal and the stele, both in view.
    constexpr core::Vec2 CRYSTAL_AND_STELE{ .x = 590.0F, .y = 740.0F };
    CheckGlows("glows_zoom_two", gfx::MAX_ZOOM, CRYSTAL_AND_STELE);
}

TEST_CASE("at the smallest zoom the glows stop at the field's reach") {
    CheckGlows("glows_zoom_quarter", gfx::MIN_ZOOM, gfx::REFERENCE_CENTRE);
}

TEST_CASE("at the smallest zoom the labels and the tablet's caption, too small to read, are faded out") {
    CheckAgainstReference({ .name = "text_zoom_quarter", .zoom = gfx::MIN_ZOOM });
}

TEST_CASE("at zoom one half the labels, too small to read, are faded out and the tablet's caption shows") {
    constexpr f32 HALF_ZOOM = 0.5F;
    CheckAgainstReference({ .name = "text_zoom_half", .zoom = HALF_ZOOM });
}

TEST_CASE("labels and the tablet's caption at zoom 1") {
    CheckAgainstReference({ .name = "text_zoom_one", .zoom = 1.0F });
}

TEST_CASE("crowded labels: the foxes' names stack into one, the player's shows") {
    CheckAgainstReference({ .name = "labels_crowd", .zoom = CROWD_ZOOM, .crowd = true });
}

TEST_CASE("labels and the tablet's caption at the largest zoom") {
    CheckAgainstReference({ .name = "text_zoom_two", .zoom = gfx::MAX_ZOOM, .centre = TABLET_AND_PLAYER });
}

// Damage numbers in a grid over the arena at rest, as app::DamageNumbers plays them at NUMBERS_TICK: a column per
// kind, a row per motion and age since the hit (0.1 and 0.5 s, and 0.8 s, fading), less each number's stagger delay
// (under NUMBER_STAGGER_MIN_SECONDS: each hits its own target, alone in its tick).
constexpr u64 NUMBERS_TICK = 600;
constexpr std::array<u64, 3> NUMBER_AGES{ { 6, 30, 48 } }; // in ticks
constexpr std::array<i32, core::HIT_KINDS> NUMBER_VALUES{ { 7, 23, 58, 140 } };
constexpr u64 NUMBER_TARGETS = 1'000'000; // the first of the grid's targets: no entity in the arena
// The grid's top-left number and the space between numbers, in world units: apart at the smallest zoom too.
constexpr core::Vec2 NUMBERS_ORIGIN{ .x = 600.0F, .y = 160.0F };
constexpr core::Vec2 NUMBERS_SPACING{ .x = 240.0F, .y = 160.0F };

// With `bare`, the outline and the shadow are off, and the numbers take their dark colours.
std::vector<core::TextItem> NumberGrid(bool bare, const core::UiColours& colours = {}) {
    std::vector<core::TextItem> texts;
    f32 row = 0.0F;
    for (const core::NumberMotion motion : { core::NumberMotion::Bounce, core::NumberMotion::Rise }) {
        app::DamageNumbers numbers(
            { .damageNumberMotion = motion, .textOutline = !bare, .textShadow = !bare, .uiColours = colours }
        );
        for (const u64 age : NUMBER_AGES) {
            for (std::size_t kind = 0; kind < core::HIT_KINDS; ++kind) {
                // Each kind on a target of its own, alone in its tick, so each stagger window is the narrowest.
                numbers.Play(
                    { .tick = NUMBERS_TICK - age,
                      .hit = static_cast<core::HitKind>(kind),
                      .target = core::StableId{ NUMBER_TARGETS + kind },
                      .position = NUMBERS_ORIGIN +
                                  core::Vec2{ .x = NUMBERS_SPACING.x * static_cast<f32>(kind), .y = NUMBERS_SPACING.y * row },
                      .value = NUMBER_VALUES.at(kind) }
                );
            }
            ++row;
        }
        numbers.Texts(static_cast<f64>(NUMBERS_TICK), texts);
    }
    return texts;
}

// The grid of numbers over the arena at rest, at `zoom`; with `bare`, the outline and the shadow off.
void CheckNumbers(std::string_view name, f32 zoom, bool bare = false) {
    core::math::SetFloatingPointEnvironment();
    core::Jobs jobs{ ReferenceWorkers() };
    const std::shared_ptr<const core::Manifest> manifest = test::TestManifest();
    game::Host host(manifest);
    host.SetAnimations(test::ShippedAnimations(*manifest));
    const core::Snapshot snapshot = Published(host, jobs);
    platform::Window window = OpenWindow();
    gfx::Renderer renderer = RendererFor(window, snapshot.scene, jobs);
    if (bare) {
        renderer.SetTextOptions({ .outline = false, .shadow = false });
    }
    const std::vector<core::TextItem> numbers = NumberGrid(bare);
    const gfx::View view{ .camera = { .zoom = zoom }, .showcase = false };
    CompareWithReference(Captured(renderer, snapshot, view, jobs, WIDTH, HEIGHT, numbers), name);
}

TEST_CASE("damage numbers of every kind, bouncing and rising, at zoom 1") {
    CheckNumbers("numbers_one", 1.0F);
}

TEST_CASE("damage numbers at the smallest zoom keep their minimum size") {
    CheckNumbers("numbers_quarter", gfx::MIN_ZOOM);
}

TEST_CASE("with the outline and the shadow off, damage numbers turn dark, as labels do") {
    CheckNumbers("numbers_bare", 1.0F, /*bare=*/true);
}

// A table of one distinct, garish colour per entry: six saturated hues, each a little dimmer than the one 6 before it.
core::UiColours GarishColours() {
    constexpr std::array<std::array<u8, 3>, 6> HUES{
        { { 1, 0, 1 }, { 0, 1, 0 }, { 1, 1, 0 }, { 0, 1, 1 }, { 1, 0, 0 }, { 0, 0, 1 } }
    };
    constexpr u8 FULL = 255;
    constexpr u8 STEP = 30;
    core::UiColours colours;
    for (std::size_t colour = 0; colour < core::UI_COLOURS; ++colour) {
        const std::array<u8, 3>& hue = HUES.at(colour % HUES.size());
        const auto level = static_cast<u8>(FULL - (STEP * (colour / HUES.size())));
        colours.colours.at(colour) = core::FromSrgb(
            static_cast<u8>(hue[0] * level), static_cast<u8>(hue[1] * level), static_cast<u8>(hue[2] * level), FULL
        );
    }
    return colours;
}

// The arena at rest with the first fox selected and the player hovered, in the garish table, and the numbers grid; with
// `bare`, the outline and the shadow are off, so labels, the caption and the numbers take the table's ink and dark colours.
void CheckRecoloured(std::string_view name, bool bare) {
    core::math::SetFloatingPointEnvironment();
    core::Jobs jobs{ ReferenceWorkers() };
    const std::shared_ptr<const core::Manifest> manifest = test::TestManifest();
    game::Host host(manifest);
    host.SetAnimations(test::ShippedAnimations(*manifest));
    SelectFirstFox(host, 1);
    const core::Snapshot snapshot = Published(host, jobs);
    platform::Window window = OpenWindow();
    gfx::Renderer renderer = RendererFor(window, snapshot.scene, jobs);
    const core::UiColours garish = GarishColours();
    renderer.SetUiColours(garish);
    if (bare) {
        renderer.SetTextOptions({ .outline = false, .shadow = false });
    }
    const auto player = std::ranges::find(snapshot.ids, host.Player());
    REQUIRE(player != snapshot.ids.end());
    const gfx::View view{ .outlined = static_cast<std::size_t>(player - snapshot.ids.begin()), .showcase = false };
    const std::vector<core::TextItem> numbers = NumberGrid(bare, garish);
    CompareWithReference(Captured(renderer, snapshot, view, jobs, WIDTH, HEIGHT, numbers), name);
}

TEST_CASE("labels, the caption, outlines and numbers in a recoloured table") {
    CheckRecoloured("recoloured", false);
}

TEST_CASE("with the outline and the shadow off, a recoloured table's ink and dark number colours show") {
    CheckRecoloured("recoloured_bare", true);
}

TEST_CASE("a number on a creature too small to see starts from its label") {
    // Two foxes' numbers, both anchored far from them on bare ground: the one whose label says its fox is
    // under gfx::VISIBLE_CREATURE_PIXELS stands on that label instead; the other stays at its own anchor.
    constexpr f32 TINY = 6.0F;                                   // world units: 4 pixels at zoom 1 on the 1280-wide picture
    constexpr core::Vec2 FAR_ANCHOR{ .x = 330.0F, .y = 900.0F }; // on bare ground, bottom left
    constexpr core::Vec2 NEXT_TO_IT{ .x = 120.0F, .y = 0.0F };
    constexpr i32 ON_TINY = 77;
    constexpr i32 ON_SEEN = 33;
    core::math::SetFloatingPointEnvironment();
    core::Jobs jobs{ ReferenceWorkers() };
    const std::shared_ptr<const core::Manifest> manifest = test::TestManifest();
    game::Host host(manifest);
    host.SetAnimations(test::ShippedAnimations(*manifest));
    core::Snapshot snapshot = Published(host, jobs);
    std::vector<core::TextItem*> foxes;
    for (core::TextItem& text : snapshot.texts) {
        if (text.kind == core::TextKind::Label && text.priority == core::LabelPriority::Rest) {
            foxes.push_back(&text);
        }
    }
    REQUIRE(foxes.size() >= 2);
    foxes[0]->height = TINY;
    REQUIRE(TINY * gfx::PixelsPerUnit({}, WIDTH, HEIGHT) < gfx::VISIBLE_CREATURE_PIXELS);
    const std::array<core::TextItem, 2> numbers{ {
        { .kind = core::TextKind::Number,
          .value = ON_TINY,
          .previous = FAR_ANCHOR,
          .current = FAR_ANCHOR,
          .entity = foxes[0]->entity },
        { .kind = core::TextKind::Number,
          .value = ON_SEEN,
          .previous = FAR_ANCHOR + NEXT_TO_IT,
          .current = FAR_ANCHOR + NEXT_TO_IT,
          .entity = foxes[1]->entity },
    } };
    platform::Window window = OpenWindow();
    gfx::Renderer renderer = RendererFor(window, snapshot.scene, jobs);
    CompareWithReference(Captured(renderer, snapshot, { .showcase = false }, jobs, WIDTH, HEIGHT, numbers), "numbers_label");
}

// What a label is measured over: the backdrop's flat dark, where its light fill is most of its ink, or a flat pale
// ground like the painted paper, where its dark outline and shadow are.
enum class Ground : u8 {
    Backdrop,
    Pale,
};
constexpr std::array<Ground, 2> GROUNDS{ { Ground::Backdrop, Ground::Pale } };

std::string_view Over(Ground ground) {
    return ground == Ground::Pale ? "over the pale ground" : "over the backdrop";
}

// The player's label in a snapshot of the arena at rest, the label's measures and the snapshot without it, so a
// picture's difference from the other is that label's ink alone. Both leave out the arena's sprites: over one flat
// colour, the ink is the text's own, not the ground's grass resampled at another phase or an orb passing under it.
struct LabelScene {
    core::Snapshot with{};
    core::Snapshot without{};
    core::TextItem label{};
    gfx::Layout layout{};
};

// The manifest's arena scene, whose sprites the label measurements' renderer holds.
core::SceneId ArenaScene() {
    const std::optional<core::SceneId> arena = test::TestManifest()->SceneNamed(game::SceneName(game::ARENA_SCENE));
    REQUIRE(arena.has_value());
    return arena.value_or(core::SceneId{});
}

// The painted ground with its region shrunk to one texel at its middle: the whole ground in one flat pale colour.
core::Instance FlatPaleGround() {
    constexpr u32 HALF_BITS = 16;
    constexpr u32 LOW_HALF = 0xFFFFU;
    core::Instance ground = core::MakeInstance(*test::TestManifest(), { .sprite = core::atlas::SpriteId::Ground });
    const auto middle = [&](u32 shift) {
        return static_cast<u16>((((ground.regionMin >> shift) & LOW_HALF) + ((ground.regionMax >> shift) & LOW_HALF)) / 2);
    };
    ground.regionMin = core::PackPair(middle(0), middle(HALF_BITS));
    ground.regionMax = ground.regionMin;
    return ground;
}

LabelScene PlayerLabel(core::Jobs& jobs, Ground ground) {
    const std::shared_ptr<const core::Manifest> manifest = test::TestManifest();
    game::Host host(manifest);
    host.SetAnimations(test::ShippedAnimations(*manifest));
    LabelScene scene{ .with = Published(host, jobs) };
    const auto label = std::ranges::find(scene.with.texts, core::LabelPriority::Player, &core::TextItem::priority);
    REQUIRE(label != scene.with.texts.end());
    scene.label = *label;
    scene.with.instances.clear();
    scene.with.batches.clear();
    scene.with.groundBatches = 0;
    scene.with.ids.clear();
    if (ground == Ground::Pale) {
        scene.with.instances.push_back(FlatPaleGround());
        scene.with.batches.push_back({ .first = 0, .count = 1, .pipeline = core::Pipeline::Normal });
        scene.with.ids.emplace_back();
    }
    // Each snapshot has its own sequence, as each publish does, so the renderer uploads what tells them apart.
    scene.with.sequence = (u64{ std::to_underlying(ground) } * 2U) + 1U;
    scene.without = scene.with;
    scene.without.sequence = scene.with.sequence + 1U;
    scene.without.texts.erase(scene.without.texts.begin() + (label - scene.with.texts.begin()));
    std::expected<gfx::TextLayout, core::Error> layout = gfx::TextLayout::Open(Assets() / "fonts");
    const std::string layoutWhy = layout.error_or(core::Error{}).message;
    REQUIRE_MESSAGE(layout.has_value(), layoutWhy);
    std::expected<core::Strings, core::Error> strings = data::LoadStrings(Assets() / "data");
    const std::string stringsWhy = strings.error_or(core::Error{}).message;
    REQUIRE_MESSAGE(strings.has_value(), stringsWhy);
    scene.layout = layout->Lay(strings->Text(scene.label.string, core::Language::English), scene.label.direction);
    return scene;
}

// The ink a label adds: its pixels' darkness (1 − luminance) less the picture's without it, summed. Signed, as light
// adds: a pixel half fill and half outline counts both, where an absolute difference would cancel them.
struct Ink {
    f64 total = 0.0;   // its size, whichever way it goes (a light label on the dark backdrop lightens)
    f64 centreX = 0.0; // the ink-weighted mean x, in pixels
};

// A pixel's red, green and blue, linear, as the scene is blended: what a pixel gains then grows in proportion to how much
// of it a glyph or a glow covers.
std::array<f64, 3> LinearAt(const gfx::Image& image, std::size_t pixel) {
    constexpr f64 LEVELS = 255.0;
    constexpr f64 KNEE = 0.04045;
    constexpr f64 SLOPE = 12.92;
    constexpr f64 SHIFT = 0.055;
    constexpr f64 GAMMA = 2.4;
    const std::size_t first = pixel * gfx::BYTES_PER_TEXEL;
    std::array<f64, 3> linear{};
    for (std::size_t channel = 0; channel < linear.size(); ++channel) {
        const f64 encoded = static_cast<f64>(std::to_integer<u8>(image.rgba.at(first + channel))) / LEVELS;
        linear.at(channel) = encoded <= KNEE ? encoded / SLOPE : std::pow((encoded + SHIFT) / (1.0 + SHIFT), GAMMA);
    }
    return linear;
}

f64 Luminance(const gfx::Image& image, std::size_t pixel) {
    constexpr f64 RED = 0.2126;
    constexpr f64 GREEN = 0.7152;
    constexpr f64 BLUE = 0.0722;
    const std::array<f64, 3> linear = LinearAt(image, pixel);
    return (RED * linear[0]) + (GREEN * linear[1]) + (BLUE * linear[2]);
}

// The label's ink between two pictures, inside the label's box as the renderer places it for `view`: the box holds
// its glyphs' fields whole, with the outline and the shadow.
Ink InkOf(const LabelScene& scene, const gfx::View& view, const gfx::Image& with, const gfx::Image& without) {
    const f32 pixels = gfx::TextPixels(scene.label.kind, gfx::PixelsPerUnit(view.camera, WIDTH, HEIGHT), 1.0F);
    const f32 scale = pixels / gfx::SDF_BASE_PIXELS;
    const core::Vec2 size{ .x = scene.layout.width * scale, .y = scene.layout.height * scale };
    const core::Vec2 topLeft = gfx::TextTopLeft(gfx::TextAnchor(scene.label, view, WIDTH, HEIGHT), size, scene.label.align);
    const auto left = static_cast<u32>(std::floor(topLeft.x));
    const auto top = static_cast<u32>(std::floor(topLeft.y));
    const auto right = static_cast<u32>(std::ceil(topLeft.x + size.x));
    const auto bottom = static_cast<u32>(std::ceil(topLeft.y + size.y));
    REQUIRE(right < WIDTH);
    REQUIRE(bottom < HEIGHT);
    f64 sum = 0.0;
    f64 weightedX = 0.0;
    for (u32 row = top; row <= bottom; ++row) {
        for (u32 column = left; column <= right; ++column) {
            const std::size_t pixel = (std::size_t{ row } * WIDTH) + column;
            const f64 added = Luminance(without, pixel) - Luminance(with, pixel);
            sum += added;
            constexpr f64 PIXEL_CENTRE = 0.5;
            weightedX += added * (static_cast<f64>(column) + PIXEL_CENTRE);
        }
    }
    REQUIRE(sum != 0.0);
    return { .total = std::abs(sum), .centreX = weightedX / sum };
}

TEST_CASE("a label's ink is the same at sub-pixel camera offsets, over a dark and a pale ground") {
    constexpr std::array<f32, 3> OFFSETS{ { 0.0F, 1.0F / 3.0F, 2.0F / 3.0F } }; // in pixels
    constexpr f64 MOST_CHANGE = 0.02;
    core::math::SetFloatingPointEnvironment();
    core::Jobs jobs{ ReferenceWorkers() };
    platform::Window window = OpenWindow();
    gfx::Renderer renderer = RendererFor(window, ArenaScene(), jobs);
    for (const Ground ground : GROUNDS) {
        const LabelScene scene = PlayerLabel(jobs, ground);
        const gfx::Camera centred{ .centre = scene.label.current, .zoom = 1.0F };
        const f32 worldPerPixel = 1.0F / gfx::PixelsPerUnit(centred, WIDTH, HEIGHT);
        std::vector<f64> totals;
        for (const f32 offsetX : OFFSETS) {
            for (const f32 offsetY : OFFSETS) {
                gfx::View view{ .camera = centred, .showcase = false };
                view.camera.centre = view.camera.centre + (core::Vec2{ .x = offsetX, .y = offsetY } * worldPerPixel);
                const gfx::Image with = Captured(renderer, scene.with, view, jobs);
                const gfx::Image without = Captured(renderer, scene.without, view, jobs);
                totals.push_back(InkOf(scene, view, with, without).total);
            }
        }
        const auto [least, most] = std::ranges::minmax(totals);
        INFO(Over(ground), ", the label's ink from ", least, " to ", most);
        CHECK((most / least) - 1.0 < MOST_CHANGE);
    }
}

TEST_CASE("a label following its creature doesn't step, over a dark and a pale ground") {
    constexpr std::array<f64, 5> ALPHAS{ { 0.0, 0.25, 0.5, 0.75, 1.0 } };
    constexpr f32 MOVED = 8.0F; // world units in x between the two ticks
    constexpr f64 MOST_ERROR = 0.15;
    core::math::SetFloatingPointEnvironment();
    core::Jobs jobs{ ReferenceWorkers() };
    platform::Window window = OpenWindow();
    gfx::Renderer renderer = RendererFor(window, ArenaScene(), jobs);
    for (const Ground ground : GROUNDS) {
        LabelScene scene = PlayerLabel(jobs, ground);
        scene.label.previous = scene.label.current - core::Vec2{ .x = MOVED, .y = 0.0F };
        std::ranges::find(scene.with.texts, core::LabelPriority::Player, &core::TextItem::priority)->previous =
            scene.label.previous;
        const gfx::Camera camera{ .centre = scene.label.current, .zoom = 1.0F };
        // A step's pixels: not a whole number here, so a label snapped to whole pixels would step unevenly.
        const f64 step = static_cast<f64>(MOVED) / static_cast<f64>(ALPHAS.size() - 1) *
                         static_cast<f64>(gfx::PixelsPerUnit(camera, WIDTH, HEIGHT));
        std::vector<f64> centres;
        for (const f64 alpha : ALPHAS) {
            const gfx::View view{ .alpha = alpha, .camera = camera, .showcase = false };
            const gfx::Image with = Captured(renderer, scene.with, view, jobs);
            const gfx::Image without = Captured(renderer, scene.without, view, jobs);
            centres.push_back(InkOf(scene, view, with, without).centreX);
        }
        for (std::size_t index = 1; index < centres.size(); ++index) {
            INFO(
                Over(ground), ", from alpha ", ALPHAS.at(index - 1), " to ", ALPHAS.at(index), ", expecting ", step, " pixels"
            );
            CHECK(std::abs(centres.at(index) - centres.at(index - 1) - step) < MOST_ERROR);
        }
    }
}

// A demo glow drawn alone, to be measured: its prop at simulation `tick`, the render
// clock `alpha` of the way from the tick before, with nothing else but, if `ground`, the pale ground (else the dark
// backdrop, where a light glow adds without saturating).
struct GlowShot {
    core::GlowRole role = core::GlowRole::None;
    u64 tick = 0;
    f64 alpha = 1.0;
    bool ground = true;
    // A start tick in place of the demo's, as core::MakeInstance keeps it: its low 32 bits.
    std::optional<u64> start = std::nullopt;
};

// The prop wearing `shot`'s glow as the arena publishes it at the shot's tick, its start tick replaced if the shot gives one.
core::Instance GlowingProp(game::Host& host, core::Jobs& jobs, const GlowShot& shot) {
    constexpr u32 ROLE_BITS = 0xFFU;
    const core::Snapshot published = Published(host, jobs, shot.tick);
    const auto prop = std::ranges::find_if(published.instances, [&](const core::Instance& instance) {
        return (instance.glow & ROLE_BITS) == std::to_underlying(shot.role);
    });
    REQUIRE(prop != published.instances.end());
    core::Instance found = *prop;
    if (shot.start) {
        found.glowStart = static_cast<u32>(*shot.start);
    }
    return found;
}

// A snapshot at `tick` of `instances` alone, in one batch; `sequence` tells it apart, so the renderer uploads it.
core::Snapshot SnapshotOf(std::span<const core::Instance> instances, u64 tick, u64 sequence) {
    core::Snapshot snapshot{ .simulationTick = tick, .sequence = sequence, .scene = ArenaScene() };
    snapshot.instances.assign(instances.begin(), instances.end());
    snapshot.ids.resize(instances.size());
    snapshot.batches.push_back({ .first = 0, .count = static_cast<u32>(instances.size()), .pipeline = core::Pipeline::Normal });
    return snapshot;
}

TEST_CASE("a new scene published at the old one's wall tick draws its own sprites") {
    constexpr u64 WALL_TICK = 5;
    constexpr u64 TICK = 1;
    core::math::SetFloatingPointEnvironment();
    core::Jobs jobs{ ReferenceWorkers() };
    platform::Window window = OpenWindow();
    const game::Host host(test::TestManifest(), game::ARENA_SCENE, test::ShippedData());
    gfx::Renderer renderer = RendererFor(window, host.Scene(), jobs);
    const core::Instance sprite = core::MakeInstance(*test::TestManifest(), { .sprite = core::atlas::SpriteId::Ground });
    const core::Instance smaller =
        core::MakeInstance(*test::TestManifest(), { .sprite = core::atlas::SpriteId::Ground, .scale = 0.5F });
    core::Snapshot old = SnapshotOf(std::span{ &smaller, 1 }, TICK, 1);
    core::Snapshot fresh = SnapshotOf(std::span{ &sprite, 1 }, TICK, 2);
    old.wallTick = WALL_TICK;
    fresh.wallTick = WALL_TICK;
    const gfx::View view{ .showcase = false };
    const gfx::Image oldPicture = Captured(renderer, old, view, jobs);
    const gfx::Image freshPicture = Captured(renderer, fresh, view, jobs);
    fresh.wallTick = WALL_TICK + 1;
    fresh.sequence = 3;
    const gfx::Image again = Captured(renderer, fresh, view, jobs);
    REQUIRE(gfx::DifferingPixels(oldPicture, freshPicture, 0) > 0); // the two scenes' sprites draw differently
    CHECK(gfx::DifferingPixels(freshPicture, again, 0) == 0);
}

// A packed colour's channels from 0 to 1, as the shader unpacks them (linear, premultiplied).
std::array<f64, 4> Unpacked(u32 packed) {
    constexpr u32 BYTE = 0xFFU;
    constexpr u32 BITS_PER_CHANNEL = 8;
    constexpr f64 LEVELS = 255.0;
    std::array<f64, 4> channels{};
    for (std::size_t channel = 0; channel < channels.size(); ++channel) {
        channels.at(channel) = static_cast<f64>((packed >> (BITS_PER_CHANNEL * channel)) & BYTE) / LEVELS;
    }
    return channels;
}

// What a glow measurement draws with: the renderer, the arena whose props wear the demo glows, the effects the renderer
// holds, and a count of the snapshots shown, which tells each new one apart.
struct GlowRig {
    gfx::Renderer* renderer = nullptr;
    game::Host* host = nullptr;
    core::Jobs* jobs = nullptr;
    core::Effects effects{};
    u64 uploads = 0;
};

// How much glow `shot` draws: summed over the picture, each pixel's change from the prop without its glow, as a fraction
// of the most the glow's colour can change it there (ink takes what is under it towards the colour, light adds the
// colour). That is the glow's coverage times its drawn opacity, summed: the same shape at two strengths gives their ratio,
// whatever the colour.
f64 GlowAmount(GlowRig& rig, const GlowShot& shot) {
    const core::GlowLook& look = rig.effects.glows.at(std::to_underlying(shot.role));
    const core::GlowInput input = game::DemoGlow(shot.role, shot.tick);
    // As the shader picks it: a result's colour, else the look's, which may be the element's effect colour.
    const core::UiColour own = look.colour.element ? core::EffectColour(input.element) : look.colour.colour;
    const core::UiColour colour = input.result == 0 ? own : look.drive.results.at(std::size_t{ input.result } - 1);
    const std::array<f64, 4> tint = Unpacked(core::UiColours{}.Of(colour));
    const core::Instance prop = GlowingProp(*rig.host, *rig.jobs, shot);
    core::Instance plain = prop;
    plain.glow = 0;
    std::vector<core::Instance> under;
    if (shot.ground) {
        under.push_back(core::MakeInstance(*test::TestManifest(), { .sprite = core::atlas::SpriteId::Ground }));
    }
    const gfx::View view{ .alpha = shot.alpha, .camera = { .centre = prop.current, .zoom = 1.0F }, .showcase = false };
    const auto capture = [&](std::optional<core::Instance> top) {
        std::vector<core::Instance> drawn = under;
        if (top) {
            drawn.push_back(*top);
        }
        return Captured(*rig.renderer, SnapshotOf(drawn, shot.tick, ++rig.uploads), view, *rig.jobs);
    };
    const gfx::Image glowing = capture(prop);
    const gfx::Image bare = capture(plain);
    const gfx::Image beneath = capture(std::nullopt);
    constexpr std::size_t ALPHA = 3;
    f64 amount = 0.0;
    for (std::size_t pixel = 0; pixel < std::size_t{ WIDTH } * HEIGHT; ++pixel) {
        const std::array<f64, 3> with = LinearAt(glowing, pixel);
        const std::array<f64, 3> without = LinearAt(bare, pixel);
        const std::array<f64, 3> background = LinearAt(beneath, pixel);
        f64 along = 0.0;
        f64 most = 0.0;
        for (std::size_t channel = 0; channel < with.size(); ++channel) {
            const f64 full = look.blend == core::GlowBlend::Ink ? tint.at(channel) - (tint.at(ALPHA) * background.at(channel))
                                                                : tint.at(channel);
            along += (with.at(channel) - without.at(channel)) * full;
            most += full * full;
        }
        if (most > 0.0) {
            amount += along / most;
        }
    }
    return amount;
}

// The glow `shot` should draw, up to its shape (GlowAmount() sums it over the shape): core::GlowStrength() of the demo's
// inputs at the shot's render time (its value between the two ticks, its age from the start, negative before it), times
// the look's opacity, which reduce flashing scales for light.
f64 ExpectedGlow(const core::Effects& effects, const GlowShot& shot, bool reduceFlashing) {
    const core::GlowLook& look = effects.glows.at(std::to_underlying(shot.role));
    const core::GlowInput input = game::DemoGlow(shot.role, shot.tick);
    const f64 age = core::RenderTick(shot.tick, shot.alpha) - static_cast<f64>(shot.start.value_or(input.startTick));
    const auto value =
        static_cast<f32>(std::lerp(static_cast<f64>(input.previousValue), static_cast<f64>(input.currentValue), shot.alpha));
    const f32 strength = core::GlowStrength(look.drive, value, age, input.result, input.released, reduceFlashing);
    const f32 dimmed = reduceFlashing && look.blend == core::GlowBlend::Light ? core::REDUCED_LIGHT_OPACITY : 1.0F;
    return static_cast<f64>(strength * look.opacity * dimmed);
}

// Two shots of one glow, whose drawn amounts' ratio is checked against GlowStrength()'s.
struct GlowPair {
    std::string_view why;
    GlowShot first{};
    GlowShot second{};
};

TEST_CASE("each drive's drawn glow follows GlowStrength, also with start ticks across 2^32 and ahead of the clock") {
    constexpr f64 MOST_ERROR = 0.05;
    constexpr u64 PAST_32_BITS = u64{ 1 } << 32U;
    // Just short of 2^32: the pulse's age crosses the wrap of the low 32 bits between the two shots.
    constexpr u64 LATE_START = PAST_32_BITS - 10;
    constexpr u64 HALF_BEAT = 48; // 0.8 s: the pulse at its lowest
    constexpr u64 HELD = 120;
    constexpr u64 HALF_FADED = 156;
    constexpr u64 HALF_FILLED = 90;
    constexpr u64 WITH_RESULT = 200;
    constexpr u64 RELEASED = 150; // released at 144 when full: its release moved to this tick
    using enum core::GlowRole;
    const std::array<GlowPair, 5> pairs{ {
        { .why = "the pulse at its beat's start and half",
          .first = { .role = DemoPulse, .tick = 0 },
          .second = { .role = DemoPulse, .tick = HALF_BEAT } },
        { .why = "the charge held and half faded",
          .first = { .role = DemoCharge, .tick = HELD },
          .second = { .role = DemoCharge, .tick = HALF_FADED } },
        { .why = "the progress at one half and with a result",
          .first = { .role = DemoProgress, .tick = HALF_FILLED },
          .second = { .role = DemoProgress, .tick = WITH_RESULT } },
        { .why = "the pulse at its beat's start and half, its start tick near 2^32",
          .first = { .role = DemoPulse, .tick = LATE_START, .start = LATE_START },
          .second = { .role = DemoPulse, .tick = LATE_START + HALF_BEAT, .start = LATE_START } },
        // The render clock half a tick short of the release: the age is -0.5, the wrapping difference read signed, and the
        // charge hasn't begun to fade (read unsigned, the age would be 2^32 and the glow gone).
        { .why = "the charge released a tick ahead of the clock's whole tick, and half faded",
          .first = { .role = DemoCharge, .tick = RELEASED, .alpha = HALFWAY, .start = RELEASED },
          .second = { .role = DemoCharge, .tick = HALF_FADED } },
    } };
    core::math::SetFloatingPointEnvironment();
    core::Jobs jobs{ ReferenceWorkers() };
    const std::shared_ptr<const core::Manifest> manifest = test::TestManifest();
    game::Host host(manifest, game::ARENA_SCENE, game::BuiltInData());
    host.SetAnimations(test::ShippedAnimations(*manifest));
    platform::Window window = OpenWindow();
    gfx::Renderer renderer = RendererFor(window, ArenaScene(), jobs);
    GlowRig rig{ .renderer = &renderer, .host = &host, .jobs = &jobs };
    for (const GlowPair& pair : pairs) {
        const f64 drawn = GlowAmount(rig, pair.first) / GlowAmount(rig, pair.second);
        const f64 expected = ExpectedGlow(rig.effects, pair.first, false) / ExpectedGlow(rig.effects, pair.second, false);
        INFO(pair.why, ": drawn ", drawn, " to 1, GlowStrength ", expected, " to 1");
        CHECK(std::abs((drawn / expected) - 1.0) < MOST_ERROR);
    }
}

TEST_CASE("reduce flashing holds a pulse at its average and dims light glows, and leaves other ink glows alone") {
    constexpr f64 MOST_ERROR = 0.05;
    constexpr f64 MOST_FLICKER = 0.02;
    constexpr u64 HALF_BEAT = 48;
    constexpr u64 HALF_FILLED = 90;
    using enum core::GlowRole;
    core::math::SetFloatingPointEnvironment();
    core::Jobs jobs{ ReferenceWorkers() };
    const std::shared_ptr<const core::Manifest> manifest = test::TestManifest();
    game::Host host(manifest, game::ARENA_SCENE, game::BuiltInData());
    host.SetAnimations(test::ShippedAnimations(*manifest));
    platform::Window window = OpenWindow();
    gfx::Renderer renderer = RendererFor(window, ArenaScene(), jobs);
    GlowRig rig{ .renderer = &renderer, .host = &host, .jobs = &jobs };
    const GlowShot beat{ .role = DemoPulse, .tick = 0 };
    const GlowShot halfBeat{ .role = DemoPulse, .tick = HALF_BEAT };
    const GlowShot filling{ .role = DemoProgress, .tick = HALF_FILLED };
    const f64 full = GlowAmount(rig, beat);
    const f64 progress = GlowAmount(rig, filling);
    renderer.SetReduceFlashing(true);
    const f64 held = GlowAmount(rig, beat);
    const f64 heldHalf = GlowAmount(rig, halfBeat);
    const f64 progressReduced = GlowAmount(rig, filling);
    const f64 average = ExpectedGlow(rig.effects, beat, true) / ExpectedGlow(rig.effects, beat, false);
    {
        INFO("an ink pulse held at ", held / full, " of its full strength at its beat's start, GlowStrength ", average);
        INFO("and at ", heldHalf / full, " at its half");
        CHECK(std::abs((heldHalf / held) - 1.0) < MOST_FLICKER);
        CHECK(std::abs((held / full / average) - 1.0) < MOST_ERROR);
    }
    {
        INFO("an ink progress: ", progressReduced / progress, " of its strength without reducing flashing");
        CHECK(std::abs((progressReduced / progress) - 1.0) < MOST_FLICKER);
    }
    // The shrine's pulse as light, over the dark backdrop.
    rig.effects.glows.at(std::to_underlying(DemoPulse)).blend = core::GlowBlend::Light;
    renderer.SetEffects(rig.effects);
    const GlowShot lit{ .role = DemoPulse, .tick = 0, .ground = false };
    const f64 lightReduced = GlowAmount(rig, lit);
    renderer.SetReduceFlashing(false);
    const f64 lightFull = GlowAmount(rig, lit);
    const f64 dimmed = ExpectedGlow(rig.effects, lit, true) / ExpectedGlow(rig.effects, lit, false);
    INFO("a light pulse reducing flashing: ", lightReduced / lightFull, " of its full strength, GlowStrength ", dimmed);
    CHECK(std::abs((lightReduced / lightFull / dimmed) - 1.0) < MOST_ERROR);
}

// Each pixel's ink `with` adds over `without`: its darkness (1 - luminance) less the other's, signed, so a pixel's share of a
// line counts in proportion to how much of it the line covers (LinearAt()).
std::vector<f64> InkPerPixel(const gfx::Image& with, const gfx::Image& without) {
    std::vector<f64> ink(std::size_t{ WIDTH } * HEIGHT);
    for (std::size_t pixel = 0; pixel < ink.size(); ++pixel) {
        ink[pixel] = Luminance(without, pixel) - Luminance(with, pixel);
    }
    return ink;
}

// The shimmer measure's tiles: one every SHIMMER_TILE pixels each way, weighing the pixels round its centre by a Gaussian
// SHIMMER_SIGMA pixels wide, cut off SHIMMER_REACH pixels out. Local, so a line that crawls shows in its tile instead of
// averaging out over the picture; smooth, so a tile's ink stays put while what it covers moves less than a pixel.
constexpr i32 SHIMMER_TILE = 32;
constexpr f64 SHIMMER_SIGMA = 16.0;
constexpr i32 SHIMMER_REACH = 48;

// The ink under each tile's window, row by row, of a picture whose camera stood `shift` pixels right of and below the
// first's, so its content `shift` pixels up and left: the windows move with the content. Drawn without aliasing, a tile
// keeps its ink at every shift; lines that hit or miss pixels as they move change it. Only the tiles whose whole window
// lies in the picture: in one the edge cuts, the shift moves content into or out of the window with no crawl at all.
std::vector<f64> TileInks(std::span<const f64> ink, f64 shift) {
    constexpr f64 PIXEL_CENTRE = 0.5;
    constexpr f64 HALF = 0.5;
    const auto weight = [shift](i32 pixel, i32 centre) {
        const f64 away = static_cast<f64>(pixel) + PIXEL_CENTRE + shift - static_cast<f64>(centre);
        return std::exp(-HALF * (away / SHIMMER_SIGMA) * (away / SHIMMER_SIGMA));
    };
    std::vector<f64> tiles;
    constexpr auto WIDE = static_cast<i32>(WIDTH);
    constexpr auto HIGH = static_cast<i32>(HEIGHT);
    const auto whole = [](i32 centre, i32 size) { return centre - SHIMMER_REACH >= 0 && centre + SHIMMER_REACH <= size; };
    for (i32 centreY = SHIMMER_TILE / 2; centreY < HIGH; centreY += SHIMMER_TILE) {
        if (!whole(centreY, HIGH)) {
            continue;
        }
        for (i32 centreX = SHIMMER_TILE / 2; centreX < WIDE; centreX += SHIMMER_TILE) {
            if (!whole(centreX, WIDE)) {
                continue;
            }
            f64 sum = 0.0;
            for (i32 row = centreY - SHIMMER_REACH; row < centreY + SHIMMER_REACH; ++row) {
                const f64 down = weight(row, centreY);
                for (i32 column = centreX - SHIMMER_REACH; column < centreX + SHIMMER_REACH; ++column) {
                    sum += ink[(static_cast<std::size_t>(row) * WIDTH) + static_cast<std::size_t>(column)] * down *
                           weight(column, centreX);
                }
            }
            tiles.push_back(sum);
        }
    }
    return tiles;
}

// The tiles' inks (TileInks()) that `with` drawn as `withView` shows it adds over `without` drawn as `withoutView` shows it,
// both through `withView`'s camera, then through it moved a quarter pixel right and down.
std::array<std::vector<f64>, 2> QuarterPixelApart(
    gfx::Renderer& renderer,
    const core::Snapshot& with,
    const core::Snapshot& without,
    const gfx::View& withView,
    const gfx::View& withoutView,
    core::Jobs& jobs
) {
    constexpr f32 QUARTER_PIXEL = 0.25F;
    const f32 worldPerPixel = 1.0F / gfx::PixelsPerUnit(withView.camera, WIDTH, HEIGHT);
    std::array<std::vector<f64>, 2> tiles{};
    for (std::size_t shot = 0; shot < tiles.size(); ++shot) {
        const f32 offset = shot == 0 ? 0.0F : QUARTER_PIXEL;
        gfx::View shown = withView;
        shown.camera.centre = shown.camera.centre + (core::Vec2{ .x = offset, .y = offset } * worldPerPixel);
        gfx::View under = withoutView;
        under.camera = shown.camera;
        const gfx::Image drawn = Captured(renderer, with, shown, jobs);
        const gfx::Image bare = Captured(renderer, without, under, jobs);
        tiles.at(shot) = TileInks(InkPerPixel(drawn, bare), static_cast<f64>(offset));
    }
    return tiles;
}

// The worst change of ink between two shots' tiles, among the tiles holding enough ink to measure, and how many those are.
struct TileChange {
    f64 worst = 0.0;
    std::size_t measured = 0;
};

TileChange WorstTileChange(const std::array<std::vector<f64>, 2>& tiles) {
    constexpr f64 ENOUGH_INK = 0.1; // a tile measured holds at least this share of the inkiest tile's ink
    const f64 most = std::ranges::max(tiles[0], {}, [](f64 ink) { return std::abs(ink); });
    REQUIRE(std::abs(most) > 0.0);
    TileChange change;
    for (std::size_t tile = 0; tile < tiles[0].size(); ++tile) {
        if (std::abs(tiles[0][tile]) >= ENOUGH_INK * std::abs(most)) {
            change.worst = std::max(change.worst, std::abs((tiles[1][tile] / tiles[0][tile]) - 1.0));
            ++change.measured;
        }
    }
    return change;
}

TEST_CASE("a screen-wide seal at the smallest zoom: no shimmer") {
    // Its outer radius, in world units: most of the half of the 7,680 the smallest zoom shows across.
    constexpr f32 SCREEN_WIDE = 3'600.0F;
    // A label's, at its sub-pixel offsets. Measured 0.0110 over the backdrop and 0.0032 over the pale ground (three runs alike;
    // the tiles whose windows the picture's edge cuts left out, which changed neither).
    constexpr f64 MOST_CHANGE = 0.02;
    // The pale ground's foot and scale: the painted ground, one flat colour, grown to cover the whole view.
    constexpr core::Vec2 PALE_FOOT{ .x = -3'000.0F, .y = -1'800.0F };
    constexpr f32 PALE_SCALE = 5.0F;
    core::math::SetFloatingPointEnvironment();
    core::Jobs jobs{ ReferenceWorkers() };
    platform::Window window = OpenWindow();
    gfx::Renderer renderer = RendererFor(window, ArenaScene(), jobs);
    const core::Seals shipped = test::ShippedSeals();
    // Over the backdrop, the seal's light alone, without its wash: there it adds without saturating.
    core::Seals unwashed = shipped;
    for (auto& [key, look] : unwashed.looks) {
        look.washDarkness = 0.0F;
    }
    u64 uploads = 0;
    for (const Ground ground : GROUNDS) {
        renderer.SetSeals(ground == Ground::Pale ? shipped : unwashed);
        std::vector<core::Instance> under;
        if (ground == Ground::Pale) {
            core::Instance pale = FlatPaleGround();
            const core::Instance placed = core::MakeInstance(
                *test::TestManifest(),
                { .sprite = core::atlas::SpriteId::Ground, .previous = PALE_FOOT, .current = PALE_FOOT, .scale = PALE_SCALE }
            );
            pale.previous = placed.previous;
            pale.current = placed.current;
            pale.size = placed.size;
            under.push_back(pale);
        }
        core::Snapshot without = SnapshotOf(under, SEAL_TICK, ++uploads);
        without.groundBatches = static_cast<u32>(without.batches.size());
        core::Snapshot with = without;
        with.sequence = ++uploads;
        with.seals.push_back(SwordSeal(gfx::REFERENCE_CENTRE, SCREEN_WIDE, SEAL_TICK - SINCE_RAISED));
        const gfx::View seen{ .camera = { .zoom = gfx::MIN_ZOOM } };
        const TileChange change = WorstTileChange(QuarterPixelApart(renderer, with, without, seen, seen, jobs));
        INFO(Over(ground), ": of ", change.measured, " tiles, the worst changed its ink by ", change.worst);
        CHECK(change.worst < MOST_CHANGE);
    }
}

// A regression guard for the map and its travellers together. Over the dark backdrop the paper's large even ink dilutes the
// crawl of the ground's detail, which the ground's own cases below measure against flat paper instead.
TEST_CASE("the world's painted ground and travellers at the smallest zoom: shimmer held to its bound") {
    // Measured 0.00204 over the painted ground with its travellers; about 1.25 times that (the seals' 0.02 is about twice
    // their 0.011).
    constexpr f64 MOST_CHANGE = 0.0026;
    core::math::SetFloatingPointEnvironment();
    core::Jobs jobs{ ReferenceWorkers() };
    const std::shared_ptr<const core::Manifest> manifest = test::TestManifest();
    game::Host host(manifest, game::WORLD_SCENE, test::ShippedData());
    host.SetAnimations(test::ShippedAnimations(*manifest));
    // Over the busiest region, published culled to the unshifted picture's view, as the game sends it (its margin holds
    // the shifted one); the travellers' labels are hidden at this zoom.
    const gfx::Camera far{ .centre = game::WORLD_BUSIEST, .zoom = gfx::MIN_ZOOM };
    const core::Rect area = app::CullArea(far, static_cast<i32>(WIDTH), static_cast<i32>(HEIGHT));
    // Explored and seen whole, as the world's pictures are: the travellers far from the cultivator are drawn.
    host.Explore(area);
    host.SetDebugSight(true);
    const core::Snapshot world = Published(host, jobs, 0, area);
    // Snapped, as the game draws the fog on entering the scene: the whole view explored and seen.
    const WorldFog look;
    app::FogFade fade;
    fade.Update(world, *look.map, 0.0F, look.fadeSeconds);
    const core::Snapshot backdrop{ .simulationTick = world.simulationTick,
                                   .sequence = world.sequence + 1,
                                   .scene = world.scene };
    platform::Window window = OpenWindow();
    gfx::Renderer renderer = RendererFor(window, world.scene, jobs);
    // Over the dark backdrop the lit ground's ink is negative (lighter); the ratios don't mind.
    const gfx::View fogged{ .camera = far, .fog = fade.Frame() };
    const gfx::View bare{ .camera = far };
    const TileChange change = WorstTileChange(QuarterPixelApart(renderer, world, backdrop, fogged, bare, jobs));
    // The line `project_n measure` reads from the reference run's output.
    MESSAGE("world shimmer: ", change.worst);
    INFO("of ", change.measured, " tiles, the worst changed its ink by ", change.worst);
    CHECK(change.worst < MOST_CHANGE);
}

/// The worst tile's change (WorstTileChange()) in what the world map's terrain drawn as `shown` adds over it drawn as
/// `under`, a quarter pixel apart, at `zoom` over the busiest region, explored and seen whole (the debug sight, as the
/// world's case). The snapshot's instances, batches and texts are cleared, so no traveller, cultivator or label is drawn.
TileChange TerrainShimmer(f32 zoom, gfx::TerrainParts shown, gfx::TerrainParts under) {
    core::math::SetFloatingPointEnvironment();
    core::Jobs jobs{ ReferenceWorkers() };
    const std::shared_ptr<const core::Manifest> manifest = test::TestManifest();
    game::Host host(manifest, game::WORLD_SCENE, test::ShippedData());
    host.SetAnimations(test::ShippedAnimations(*manifest));
    const gfx::Camera camera{ .centre = game::WORLD_BUSIEST, .zoom = zoom };
    const core::Rect area = app::CullArea(camera, static_cast<i32>(WIDTH), static_cast<i32>(HEIGHT));
    host.Explore(area);
    host.SetDebugSight(true);
    core::Snapshot ground = Published(host, jobs, 0, area);
    ground.instances.clear();
    ground.batches.clear();
    ground.ids.clear();
    ground.texts.clear();
    ground.groundBatches = 0;
    const WorldFog look;
    app::FogFade fade;
    fade.Update(ground, *look.map, 0.0F, look.fadeSeconds);
    platform::Window window = OpenWindow();
    gfx::Renderer renderer = RendererFor(window, ground.scene, jobs);
    gfx::View drawn{ .camera = camera, .fog = fade.Frame() };
    drawn.terrainParts = shown;
    gfx::View bare = drawn;
    bare.terrainParts = under;
    return WorstTileChange(QuarterPixelApart(renderer, ground, ground, drawn, bare, jobs));
}

// The road ribbons' own ink over the rest of the terrain, at the smallest zoom, where their soft edges are narrowest in
// pixels and a band that hits or misses pixels as the view pans would crawl most.
TEST_CASE("the world's road ribbons at the smallest zoom: shimmer held to its bound") {
    // Measured 0.00608 with the shipped road look; about 1.25 times that, as the world's bound is, and well inside the
    // 0.02 a label's or a seal's line may crawl. The crawl is taken as a share of the road's own ink, so a paler road
    // scores higher for the same visible crawl: when the road's look changes, the bound is set again from the shipped
    // look's value.
    constexpr f64 MOST_CHANGE = 0.0076;
    const TileChange change = TerrainShimmer(gfx::MIN_ZOOM, gfx::TerrainParts::All, gfx::TerrainParts::AllButRoads);
    MESSAGE("road shimmer: ", change.worst);
    INFO("of ", change.measured, " tiles, the worst changed its ink by ", change.worst);
    CHECK(change.worst < MOST_CHANGE);
}

// What the fog's clouds and shade add over a fogless picture of the same unexplored land, at the smallest zoom, where the
// clouds' fine detail sits near a pixel.
TEST_CASE("the fog's clouds at the smallest zoom: shimmer held to its bound") {
    // Measured 0.0165 (clouds at rest, the frame clock at 0); about 1.25 times that, as the world's bound is.
    constexpr f64 MOST_CHANGE = 0.0206;
    core::math::SetFloatingPointEnvironment();
    core::Jobs jobs{ ReferenceWorkers() };
    const std::shared_ptr<const core::Manifest> manifest = test::TestManifest();
    game::Host host(manifest, game::WORLD_SCENE, test::ShippedData());
    host.SetAnimations(test::ShippedAnimations(*manifest));
    // Over the busiest region, far from the start's small explored diamond, so clouds cover the whole picture.
    const gfx::Camera far{ .centre = game::WORLD_BUSIEST, .zoom = gfx::MIN_ZOOM };
    const core::Rect area = app::CullArea(far, static_cast<i32>(WIDTH), static_cast<i32>(HEIGHT));
    const core::Snapshot world = Published(host, jobs, 0, area);
    const WorldFog look;
    app::FogFade fade;
    fade.Update(world, *look.map, 0.0F, look.fadeSeconds);
    platform::Window window = OpenWindow();
    gfx::Renderer renderer = RendererFor(window, world.scene, jobs);
    // Against the fogless world, so the terrain's own shimmer (the world case guards it) is part of the change wherever clouds
    // cover it; the shade depends on the terrain beneath, so the same land is the fair baseline.
    const gfx::View fogged{ .camera = far, .fog = fade.Frame() };
    const gfx::View fogless{ .camera = far };
    const TileChange change = WorstTileChange(QuarterPixelApart(renderer, world, world, fogged, fogless, jobs));
    // The line `project_n measure` reads from the reference run's output.
    MESSAGE("cloud shimmer: ", change.worst);
    INFO("of ", change.measured, " tiles, the worst changed its ink by ", change.worst);
    CHECK(change.worst < MOST_CHANGE);
}

/// The painted ground's shimmer at `zoom` (TerrainShimmer()): what the ground, the veil, rivers, stamps, mist, paintings,
/// crossings and markers add over the same frame painted as flat paper. The road ribbons are left out
/// (gfx::TerrainParts::AllButRoads): their own case guards them. Over paper rather than the dark backdrop, so the paper's
/// large even ink doesn't dilute the crawl of the grid's, shores', rivers' and stamps' edges. Prints
/// `ground shimmer <zoom>: <value>` and checks the worst tile changed less than `mostChange`.
void CheckGroundShimmer(f32 zoom, f64 mostChange) {
    const TileChange change = TerrainShimmer(zoom, gfx::TerrainParts::AllButRoads, gfx::TerrainParts::PaperOnly);
    // The line `project_n measure` reads from the reference run's output.
    MESSAGE("ground shimmer ", zoom, ": ", change.worst);
    INFO("of ", change.measured, " tiles, the worst changed its ink by ", change.worst);
    CHECK(change.worst < mostChange);
}

TEST_CASE("the ground at zoom 1: shimmer held to its bound") {
    // Measured 0.0117; about 1.25 times that.
    CheckGroundShimmer(1.0F, 0.0146);
}

TEST_CASE("the ground at zoom 0.5: shimmer held to its bound") {
    // Measured 0.00607; about 1.25 times that.
    CheckGroundShimmer(0.5F, 0.0076);
}

TEST_CASE("the ground at zoom 0.25: shimmer held to its bound") {
    // Measured 0.00397; about 1.25 times that.
    CheckGroundShimmer(0.25F, 0.0050);
}

TEST_CASE("reference workers come from the harness") {
    CHECK(WorkersFrom(nullptr) == core::Jobs::DefaultWorkers());
    CHECK(WorkersFrom("1") == 1);
    CHECK(WorkersFrom("3") == 3);
    const auto top = WorkersFrom(std::to_string(app::MAX_WORKERS).c_str());
    REQUIRE(top.has_value());
    CHECK(*top == app::MAX_WORKERS);
    const std::string pastTop = std::to_string(app::MAX_WORKERS + 1);
    for (const char* bad : { "", "0", "x", "3x", "-1", pastTop.c_str() }) {
        INFO("value '", bad, "'");
        const auto workers = WorkersFrom(bad);
        REQUIRE(!workers.has_value());
        CHECK(workers.error().find("PROJECT_N_REFERENCE_WORKERS") != std::string::npos);
        CHECK(workers.error().find(std::string{ "'" } + bad + "'") != std::string::npos);
    }
}

} // namespace
