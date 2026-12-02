#include "core/animations.hpp"
#include "core/archive.hpp"
#include "core/cxx23.hpp" // IWYU pragma: keep
#include "core/draw_list.hpp"
#include "core/fog.hpp"
#include "core/instances.hpp"
#include "core/jobs.hpp"
#include "core/journey.hpp"
#include "core/names.hpp"
#include "core/paths.hpp"
#include "core/rect.hpp"
#include "core/road_curve.hpp"
#include "core/seal.hpp"
#include "core/state.hpp"
#include "core/view_limits.hpp"
#include "data/effects.hpp"
#include "data/game_data.hpp"
#include "game/host.hpp"
#include "game/npcs.hpp"
#include "game/scenes/world.hpp"
#include "game/travel.hpp"
#include "platform/paths.hpp"
#include "support/fog.hpp"
#include "support/hand_map.hpp"
#include "support/host.hpp"
#include "support/journeys.hpp"
#include "support/manifest.hpp"
#include "support/road_curves.hpp"
#include "support/same.hpp"
#include "support/saves.hpp"
#include "support/seals.hpp"
#include "support/session.hpp"
#include "support/world.hpp"

#include <doctest/doctest.h>

namespace {

using core::atlas::SpriteId;
using test::At;
using test::FootOf;
using test::Foxes;
using test::NearTheCrystal;
using test::PublishedSnapshot;
using test::SamePoint;
using test::StepMonthFrozen;
using test::Tick;

// Whether an instance draws `sprite`: its region starts where the sprite's does, on the same page (the low half of
// layerFlags; sprites on different pages can start at the same point).
bool Draws(const core::Instance& instance, SpriteId sprite) {
    constexpr u32 PAGE_MASK = 0xFFFFU;
    const core::Instance expected = core::MakeInstance(*test::TestManifest(), { .sprite = sprite });
    return instance.regionMin == expected.regionMin && (instance.layerFlags & PAGE_MASK) == (expected.layerFlags & PAGE_MASK);
}

TEST_CASE("the ground is drawn first") {
    game::Host host(test::TestManifest());
    const core::Snapshot snapshot = PublishedSnapshot(host);
    REQUIRE_FALSE(snapshot.instances.empty());
    CHECK(Draws(snapshot.instances.front(), SpriteId::Ground));
}

TEST_CASE("shadows are drawn before what casts them") {
    game::Host host(test::TestManifest());
    const core::Snapshot snapshot = PublishedSnapshot(host);
    const auto firstShadow =
        std::ranges::find_if(snapshot.instances, [](const auto& instance) { return Draws(instance, SpriteId::Shadow); });
    const auto firstFox =
        std::ranges::find_if(snapshot.instances, [](const auto& instance) { return Draws(instance, SpriteId::Fox); });
    REQUIRE(firstShadow != snapshot.instances.end());
    REQUIRE(firstFox != snapshot.instances.end());
    CHECK(firstShadow < firstFox);
}

// The positions of every instance, sorted, so two snapshots compare whatever order they drew in.
std::vector<std::pair<f32, f32>> Positions(const core::Snapshot& snapshot, core::Vec2 core::Instance::* which) {
    std::vector<std::pair<f32, f32>> positions;
    positions.reserve(snapshot.instances.size());
    for (const core::Instance& instance : snapshot.instances) {
        positions.emplace_back((instance.*which).x, (instance.*which).y);
    }
    std::ranges::sort(positions);
    return positions;
}

TEST_CASE("a tick moves the foxes, and their previous position is where they were") {
    game::Host host(test::TestManifest());
    const core::Snapshot before = PublishedSnapshot(host);
    Tick(host, { .wall = 1, .simulation = 1, .state = 1 }, {});
    const core::Snapshot after = PublishedSnapshot(host);
    // Copied, not recomputed: the previous positions are the same floats.
    CHECK(Positions(after, &core::Instance::previous) == Positions(before, &core::Instance::current));
    CHECK(Positions(after, &core::Instance::current) != Positions(before, &core::Instance::current));
}

// The packed rotation (previous half low, current half high) of the first instance drawing `sprite`.
u32 RotationOf(const core::Snapshot& snapshot, SpriteId sprite) {
    const auto found =
        std::ranges::find_if(snapshot.instances, [sprite](const core::Instance& instance) { return Draws(instance, sprite); });
    REQUIRE(found != snapshot.instances.end());
    return found->rotation;
}

TEST_CASE("the ice crystal turns each tick, from where it was") {
    constexpr u32 HALF_BITS = 16;
    game::Host host(test::TestManifest());
    Tick(host, { .wall = 1, .simulation = 1, .state = 1 }, {});
    const u32 before = RotationOf(PublishedSnapshot(host), SpriteId::CrystalIce);
    Tick(host, { .wall = 2, .simulation = 2, .state = 2 }, {});
    const u32 after = RotationOf(PublishedSnapshot(host), SpriteId::CrystalIce);
    CHECK((after & 0xFFFFU) == (before >> HALF_BITS)); // its previous rotation is the last tick's current one
    CHECK((after >> HALF_BITS) != (after & 0xFFFFU));
}

// The current position of the instance drawing `entity`, or NaN when none does.
core::Vec2 PositionOf(const core::Snapshot& snapshot, core::StableId entity) {
    const auto found = std::ranges::find(snapshot.ids, entity);
    if (found == snapshot.ids.end()) {
        return { .x = std::numeric_limits<f32>::quiet_NaN(), .y = std::numeric_limits<f32>::quiet_NaN() };
    }
    return snapshot.instances.at(static_cast<std::size_t>(found - snapshot.ids.begin())).current;
}

constexpr core::HeldInput HELD_RIGHT{ .move = { .x = 1.0F, .y = 0.0F } };

TEST_CASE("the cultivator walks where the held input points, and the camera follows it") {
    game::Host host(test::TestManifest());
    REQUIRE(host.Player() != core::StableId{});
    const core::Snapshot before = PublishedSnapshot(host);
    REQUIRE(before.follow.has_value());
    Tick(host, { .wall = 1, .simulation = 1, .state = 1 }, { .actions = {}, .held = HELD_RIGHT });
    const core::Snapshot after = PublishedSnapshot(host);
    REQUIRE(after.follow.has_value());
    const core::Follow from = before.follow.value_or(core::Follow{});
    const core::Follow onto = after.follow.value_or(core::Follow{});
    CHECK(onto.previous.x == from.current.x);
    CHECK(onto.current.x > from.current.x);
    CHECK(onto.current.y == from.current.y);
    CHECK(PositionOf(after, host.Player()).x - PositionOf(before, host.Player()).x == onto.current.x - from.current.x);
}

TEST_CASE("the cultivator walks at the game data's speed") {
    constexpr f32 SPEED = 7.0F;
    core::GameData data = game::BuiltInData();
    data.cultivator.walkSpeed = SPEED;
    game::Host host(test::TestManifest(), game::ARENA_SCENE, data);
    const core::Vec2 before = PositionOf(PublishedSnapshot(host), host.Player());
    Tick(host, { .wall = 1, .simulation = 1, .state = 1 }, { .actions = {}, .held = HELD_RIGHT });
    const core::Vec2 after = PositionOf(PublishedSnapshot(host), host.Player());
    CHECK(after.x - before.x == doctest::Approx(SPEED));
}

// How far apart, left to right, the instances drawing `sprite` lie.
f32 Spread(const core::Snapshot& snapshot, SpriteId sprite) {
    f32 left = std::numeric_limits<f32>::max();
    f32 right = std::numeric_limits<f32>::lowest();
    for (const core::Instance& instance : snapshot.instances) {
        if (Draws(instance, sprite)) {
            left = std::min(left, instance.current.x);
            right = std::max(right, instance.current.x);
        }
    }
    return right - left;
}

// Where the leftmost instance drawing `sprite` stands, left to right, after `ticks` ticks of `held` under `data`.
f32 LeftmostAfter(const core::GameData& data, u64 ticks, core::HeldInput held, SpriteId sprite) {
    game::Host host(test::TestManifest(), game::ARENA_SCENE, data);
    for (u64 tick = 1; tick <= ticks; ++tick) {
        Tick(host, { .wall = tick, .simulation = tick, .state = tick }, { .actions = {}, .held = held });
    }
    f32 left = std::numeric_limits<f32>::max();
    for (const core::Instance& instance : PublishedSnapshot(host).instances) {
        if (Draws(instance, sprite)) {
            left = std::min(left, instance.current.x);
        }
    }
    return left;
}

TEST_CASE("foxes that orbit the player follow where it walks; others keep circling its start") {
    constexpr u64 TICKS = 30;
    core::GameData data = game::BuiltInData();
    data.fox.orbitsPlayer = true;
    const f32 walked = static_cast<f32>(TICKS) * data.cultivator.walkSpeed;
    CHECK(
        LeftmostAfter(data, TICKS, HELD_RIGHT, SpriteId::Fox) - LeftmostAfter(data, TICKS, {}, SpriteId::Fox) ==
        doctest::Approx(walked)
    );
    data.fox.orbitsPlayer = false;
    CHECK(LeftmostAfter(data, TICKS, HELD_RIGHT, SpriteId::Fox) == LeftmostAfter(data, TICKS, {}, SpriteId::Fox));
}

TEST_CASE("new game data changes the foxes' sprite and orbit at once") {
    constexpr f32 WIDER = 2.0F;
    constexpr f32 CLEARLY_WIDER = 1.5F; // the foxes' foot offsets blur the doubling
    game::Host host(test::TestManifest());
    core::GameData data = game::BuiltInData();
    data.fox.sprite = SpriteId::FoxYellow;
    data.fox.orbitRadius *= WIDER;
    const u64 before = host.DataHash();
    const f32 builtInSpread = Spread(PublishedSnapshot(host), SpriteId::Fox);
    host.SetData(data);
    CHECK(host.DataHash() == data.Hash());
    CHECK(host.DataHash() != before);
    Tick(host, { .wall = 1, .simulation = 1, .state = 1 }, {});
    const core::Snapshot snapshot = PublishedSnapshot(host);
    CHECK(std::ranges::none_of(snapshot.instances, [](const auto& instance) { return Draws(instance, SpriteId::Fox); }));
    CHECK(Spread(snapshot, SpriteId::FoxYellow) > builtInSpread * CLEARLY_WIDER);
}

TEST_CASE("standing still, the cultivator draws still") {
    game::Host host(test::TestManifest());
    Tick(host, { .wall = 1, .simulation = 1, .state = 1 }, { .actions = {}, .held = HELD_RIGHT });
    Tick(host, { .wall = 2, .simulation = 2, .state = 2 }, {});
    const core::Snapshot snapshot = PublishedSnapshot(host);
    REQUIRE(snapshot.follow.has_value());
    const core::Follow follow = snapshot.follow.value_or(core::Follow{});
    CHECK(follow.previous.x == follow.current.x);
}

TEST_CASE("each entity's instance carries its ID; the ground and shadows carry none") {
    game::Host host(test::TestManifest());
    const core::Snapshot snapshot = PublishedSnapshot(host);
    REQUIRE(snapshot.ids.size() == snapshot.instances.size());
    CHECK(snapshot.ids.front() == core::StableId{});
    CHECK(std::ranges::contains(snapshot.ids, host.Player()));
}

TEST_CASE("the snapshot names the selected entity's instance; selecting nothing clears it") {
    game::Host host(test::TestManifest());
    const std::array<core::Action, 1> select{ { { .kind = core::ActionKind::Select, .target = host.Player() } } };
    Tick(host, { .wall = 1, .simulation = 1, .state = 1 }, { .actions = select, .held = {} });
    CHECK(host.Selected() == host.Player());
    const core::Snapshot snapshot = PublishedSnapshot(host);
    const auto drawn = std::ranges::find(snapshot.ids, host.Player());
    REQUIRE(drawn != snapshot.ids.end());
    CHECK(snapshot.selected == std::optional<u32>{ static_cast<u32>(drawn - snapshot.ids.begin()) });

    const std::array<core::Action, 1> none{ { { .kind = core::ActionKind::Select } } };
    Tick(host, { .wall = 2, .simulation = 2, .state = 2 }, { .actions = none, .held = {} });
    CHECK(host.Selected() == core::StableId{});
    CHECK_FALSE(PublishedSnapshot(host).selected.has_value());
}

TEST_CASE("a cast outside a combat scene is ignored") {
    constexpr core::TickCounters COUNTERS{ .wall = 1, .simulation = 1, .state = 1 };
    const std::array<core::Action, 1> cast{
        { { .kind = core::ActionKind::Cast, .slot = core::Slot::Generator, .point = { .x = 50.0F, .y = 60.0F } } }
    };
    for (const core::SceneKey scene : { game::STRESS_SCENE, game::PAINTED_SCENE, game::CELLS_SCENE, game::WORLD_SCENE }) {
        game::Host casting(test::TestManifest(), scene, test::SmallData());
        game::Host idle(test::TestManifest(), scene, test::SmallData());
        std::vector<core::Event> events;
        casting.Tick(COUNTERS, { .actions = cast, .held = {} }, events);
        Tick(idle, COUNTERS, { .actions = {}, .held = {} });
        CHECK(events.empty());
        CHECK(casting.StateHash() == idle.StateHash());
    }
}

TEST_CASE("the arena is a combat scene and the others aren't") {
    for (const core::SceneKey scene :
         { game::ARENA_SCENE, game::STRESS_SCENE, game::PAINTED_SCENE, game::CELLS_SCENE, game::WORLD_SCENE }) {
        game::Host host(test::TestManifest(), scene, test::SmallData());
        const bool combat = scene == game::ARENA_SCENE;
        CHECK(host.IsCombatScene() == combat);
        CHECK(PublishedSnapshot(host).combat == combat);
    }
}

TEST_CASE("a stale ID selects nothing") {
    constexpr core::StableId NEVER_HANDED_OUT{ 1'000'000 };
    game::Host host(test::TestManifest());
    const std::array<core::Action, 1> select{ { { .kind = core::ActionKind::Select, .target = NEVER_HANDED_OUT } } };
    Tick(host, { .wall = 1, .simulation = 1, .state = 1 }, { .actions = select, .held = {} });
    CHECK(host.Selected() == core::StableId{});
}

TEST_CASE("the still scenes have no player and follow nothing") {
    game::Host host(test::TestManifest(), game::PAINTED_SCENE);
    CHECK(host.Player() == core::StableId{});
    CHECK_FALSE(PublishedSnapshot(host).follow.has_value());
}

TEST_CASE("the snapshot names the camera") {
    game::Host host(test::TestManifest());
    game::Host painted(test::TestManifest(), game::PAINTED_SCENE);
    CHECK(PublishedSnapshot(host).camera == core::CameraKind::Follow);
    CHECK(PublishedSnapshot(painted).camera == core::CameraKind::Pan);
}

// `area` grown by `margin` on every side.
core::Rect Grown(const core::Rect& area, core::Vec2 margin) {
    return { .min = area.min - margin, .max = area.max + margin };
}

// What a publish culled to round the player before the window's view: the fallback still covers it, so the reference
// pictures and the headless benchmark stay as they were.
constexpr core::Vec2 FOLLOW_HALF_VIEW{ .x = 7'680.0F, .y = 4'320.0F };
static_assert(
    std::bit_cast<u64>(core::WIDEST_HALF_VIEW) == std::bit_cast<u64>(FOLLOW_HALF_VIEW),
    "the widest view is what culling covered"
);

// The view a publish culls to with none sent: the widest a window shows round `centre`.
core::Rect WidestRound(core::Vec2 centre) {
    return Grown({ .min = centre, .max = centre }, core::WIDEST_HALF_VIEW);
}

constexpr core::Vec2 DRAW_MARGIN{ .x = core::DrawList::CULL_MARGIN, .y = core::DrawList::CULL_MARGIN };

TEST_CASE("a publish with a view holds only what lies within it") {
    constexpr core::Vec2 HALF_VIEW{ .x = 200.0F, .y = 150.0F }; // a 400 by 300 view round the cultivator
    game::Host host(test::TestManifest());
    const core::Snapshot everything = PublishedSnapshot(host);
    const core::Vec2 cultivator = PositionOf(everything, host.Player());
    const core::Rect view = Grown({ .min = cultivator, .max = cultivator }, HALF_VIEW);
    const core::Snapshot culled = PublishedSnapshot(host, view);
    REQUIRE(culled.instances.size() > 1);
    CHECK(Draws(culled.instances.front(), SpriteId::Ground)); // drawn whole: larger than the margin allows
    const bool allWithin = std::ranges::all_of(std::span{ culled.instances }.subspan(1), [&](const core::Instance& instance) {
        return core::Contains(Grown(view, DRAW_MARGIN), instance.current);
    });
    CHECK(allWithin);
    // And everything within it is kept: as many as lie there in the publish with no view, which holds the whole arena.
    REQUIRE(Draws(everything.instances.front(), SpriteId::Ground));
    const auto inside = static_cast<std::size_t>(
        std::ranges::count_if(std::span{ everything.instances }.subspan(1), [&](const core::Instance& instance) {
            return core::Contains(Grown(view, DRAW_MARGIN), instance.current);
        })
    );
    CHECK(culled.instances.size() == inside + 1);
    CHECK(std::ranges::contains(culled.ids, host.Player()));
    // A creature published with no view, outside this one and its margin, is absent.
    std::optional<core::StableId> outside;
    for (std::size_t i = 0; i < everything.ids.size() && !outside; ++i) {
        if (everything.ids[i] != core::StableId{} &&
            !core::Contains(Grown(view, DRAW_MARGIN), everything.instances[i].current)) {
            outside = everything.ids[i];
        }
    }
    REQUIRE(outside.has_value());
    CHECK_FALSE(std::ranges::contains(culled.ids, outside.value_or(core::StableId{})));
}

TEST_CASE("with no view, a publish culls to the widest view round the followed cultivator") {
    core::GameData data = game::BuiltInData();
    // One step takes the cultivator so far right that the widest view's left edge, margin and all, crosses the arena.
    data.cultivator.walkSpeed = core::WIDEST_HALF_VIEW.x + core::DrawList::CULL_MARGIN;
    game::Host host(test::TestManifest(), game::ARENA_SCENE, data);
    Tick(host, { .wall = 1, .simulation = 1, .state = 1 }, { .actions = {}, .held = HELD_RIGHT });
    const core::Snapshot fallback = PublishedSnapshot(host);
    REQUIRE(fallback.follow.has_value());
    const core::Rect widest = WidestRound(fallback.follow.value_or(core::Follow{}).current);
    // The same bytes as a publish sent that view: the same instances, the world's depth measured from the same top.
    const core::Snapshot sent = PublishedSnapshot(host, widest);
    CHECK(std::ranges::equal(std::as_bytes(std::span{ fallback.instances }), std::as_bytes(std::span{ sent.instances })));
    // Some of the arena lies within it and some past it.
    constexpr core::Rect ALL{ .min = { .x = -1.0e6F, .y = -1.0e6F }, .max = { .x = 1.0e6F, .y = 1.0e6F } };
    const core::Snapshot everything = PublishedSnapshot(host, ALL);
    REQUIRE(Draws(everything.instances.front(), SpriteId::Ground)); // drawn whole either way, so left out of the count
    const auto kept = static_cast<std::size_t>(
        std::ranges::count_if(std::span{ everything.instances }.subspan(1), [&](const core::Instance& instance) {
            return core::Contains(Grown(widest, DRAW_MARGIN), instance.current);
        })
    );
    CHECK(kept > 0);
    CHECK(kept < everything.instances.size() - 1);
    CHECK(fallback.instances.size() == kept + 1);
}

TEST_CASE("with no view and no player, a publish culls to the widest view round the scene's view centre") {
    constexpr core::Vec2 CENTRE{ .x = 960.0F, .y = 540.0F }; // the middle of the painted scene's view, the ground
    game::Host host(test::TestManifest(), game::PAINTED_SCENE);
    const core::Snapshot fallback = PublishedSnapshot(host);
    const core::Snapshot sent = PublishedSnapshot(host, WidestRound(CENTRE));
    REQUIRE(fallback.instances.size() > 1);
    CHECK(std::ranges::equal(std::as_bytes(std::span{ fallback.instances }), std::as_bytes(std::span{ sent.instances })));
    // A view far from the scene's culls all but the ground: the fallback isn't simply "keep everything".
    constexpr core::Rect FAR_AWAY{ .min = { .x = 50'000.0F, .y = 50'000.0F }, .max = { .x = 51'000.0F, .y = 51'000.0F } };
    CHECK(PublishedSnapshot(host, FAR_AWAY).instances.size() == 1);
}

// The sprite an instance draws, and where its foot stands: MakeInstance offsets the quad's
// centre from the foot by a fixed amount per sprite, times the scale the instance's size shows.
std::optional<std::pair<SpriteId, f32>> SpriteAndFootY(const core::Instance& instance) {
    constexpr u32 LOW_HALF = 0xFFFFU;
    for (std::size_t id = 0; id < core::atlas::SPRITE_NAMES.size(); ++id) {
        const auto sprite = static_cast<SpriteId>(id);
        if (Draws(instance, sprite)) {
            const core::Instance unscaled = core::MakeInstance(*test::TestManifest(), { .sprite = sprite });
            const f32 scale = core::UnpackHalf(static_cast<u16>(instance.size & LOW_HALF)) /
                              core::UnpackHalf(static_cast<u16>(unscaled.size & LOW_HALF));
            return std::pair{ sprite, instance.current.y - (unscaled.current.y * scale) };
        }
    }
    return std::nullopt;
}

// The arena after enough ticks that foxes have moved in front of and behind things.
core::Snapshot MovedHost() {
    constexpr u64 TICKS = 90;
    game::Host host(test::TestManifest());
    for (u64 tick = 1; tick <= TICKS; ++tick) {
        Tick(host, { .wall = tick, .simulation = tick, .state = tick }, {});
    }
    return PublishedSnapshot(host);
}

TEST_CASE("the arena publishes the ground's normal batch, the world's, then an additive one that ends the snapshot") {
    const core::Snapshot snapshot = MovedHost();
    REQUIRE(snapshot.batches.size() == 3);
    CHECK(snapshot.groundBatches == 1);
    CHECK(snapshot.batches[0].pipeline == core::Pipeline::Normal);
    CHECK(snapshot.batches[1].pipeline == core::Pipeline::Normal);
    CHECK(snapshot.batches[2].pipeline == core::Pipeline::Additive);
    CHECK(snapshot.batches[2].first + snapshot.batches[2].count == snapshot.instances.size());
}

TEST_CASE("the world draws in foot-y order, after the ground and its decals") {
    const core::Snapshot snapshot = MovedHost();
    REQUIRE_FALSE(snapshot.batches.empty());
    f32 lastFoot = -std::numeric_limits<f32>::infinity();
    std::size_t world = 0;
    for (u32 i = 0; i < snapshot.batches.back().first; ++i) {
        const auto drawn = SpriteAndFootY(snapshot.instances[i]);
        if (!drawn) {
            FAIL("an instance draws no sprite of the manifest");
            break;
        }
        if (drawn->first == SpriteId::Ground || drawn->first == SpriteId::Shadow) {
            CHECK(world == 0); // the ground and its decals come before the world
            continue;
        }
        ++world;
        CHECK(drawn->second >= lastFoot);
        lastFoot = drawn->second;
    }
    CHECK(world > 0);
}

TEST_CASE("the additive batch holds only the orbs") {
    const core::Snapshot snapshot = MovedHost();
    REQUIRE_FALSE(snapshot.batches.empty());
    for (u32 i = snapshot.batches.back().first; i < snapshot.instances.size(); ++i) {
        CHECK(
            (Draws(snapshot.instances[i], SpriteId::OrbBlue) || Draws(snapshot.instances[i], SpriteId::OrbRed) ||
             Draws(snapshot.instances[i], SpriteId::OrbGold))
        );
    }
}

TEST_CASE("the stress arena publishes 100,000 instances") {
    constexpr std::size_t INSTANCES = 100'000;
    game::Host host(test::TestManifest(), game::STRESS_SCENE);
    CHECK(PublishedSnapshot(host).instances.size() >= INSTANCES);
}

TEST_CASE("the stress arena's 10,000 bullets draw last, in an additive batch") {
    constexpr u32 BULLETS = 10'000;
    game::Host host(test::TestManifest(), game::STRESS_SCENE);
    const core::Snapshot snapshot = PublishedSnapshot(host);
    REQUIRE_FALSE(snapshot.batches.empty());
    const core::Batch& effects = snapshot.batches.back();
    CHECK(effects.pipeline == core::Pipeline::Additive);
    CHECK(effects.count >= BULLETS);
    CHECK(effects.first + effects.count == snapshot.instances.size());
}

TEST_CASE("the painted scene's glows draw last, in an additive batch") {
    constexpr u32 GLOWS = 5;
    game::Host host(test::TestManifest(), game::PAINTED_SCENE);
    const core::Snapshot snapshot = PublishedSnapshot(host);
    REQUIRE_FALSE(snapshot.batches.empty());
    CHECK(snapshot.batches.back().pipeline == core::Pipeline::Additive);
    CHECK(snapshot.batches.back().count == GLOWS);
}

TEST_CASE("the painted scene holds still") {
    constexpr u64 TICK = 7;
    game::Host host(test::TestManifest(), game::PAINTED_SCENE);
    const core::Snapshot before = PublishedSnapshot(host);
    Tick(host, { .wall = TICK, .simulation = TICK, .state = TICK }, {});
    const core::Snapshot after = PublishedSnapshot(host);
    CHECK(std::ranges::equal(std::as_bytes(std::span{ before.instances }), std::as_bytes(std::span{ after.instances })));
}

TEST_CASE("the cell grid publishes every cell, with none culled at its far corners") {
    constexpr std::size_t CELLS = 640;
    game::Host host(test::TestManifest(), game::CELLS_SCENE);
    const core::Snapshot snapshot = PublishedSnapshot(host);
    CHECK(snapshot.instances.size() == CELLS + 1); // and the ground, hidden beneath them
}

// Whether an instance draws one of `terrain`, the instances of the world's terrain sprites, by region and page as Draws().
bool DrawsTerrain(const core::Instance& instance, std::span<const core::Instance> terrain) {
    constexpr u32 PAGE_MASK = 0xFFFFU;
    return std::ranges::any_of(terrain, [&](const core::Instance& tile) {
        return instance.regionMin == tile.regionMin && (instance.layerFlags & PAGE_MASK) == (tile.layerFlags & PAGE_MASK);
    });
}

TEST_CASE("a world publish holds no tiles in view and no painted ground: the renderer draws the map") {
    // A screen at zoom 1, off the tile grid on both axes: eight columns and five rows of tiles, which the map once published.
    constexpr core::Rect VIEW{ .min = { .x = 10'000.0F, .y = 5'000.0F }, .max = { .x = 11'920.0F, .y = 6'080.0F } };
    const std::shared_ptr<const core::Manifest> manifest = test::TestManifest();
    // The shipped map, as VIEW lies far past the small test map's edge and a screen needs a map larger than one.
    game::Host host(manifest, game::WORLD_SCENE, test::ShippedData());
    const core::Snapshot snapshot = PublishedSnapshot(host, VIEW);
    // The terrain's stamp sprites, which art/sprites.toml lists together.
    std::vector<core::Instance> terrain;
    for (auto id = std::to_underlying(SpriteId::StampForest0); id <= std::to_underlying(SpriteId::StampWater3); ++id) {
        terrain.push_back(core::MakeInstance(*manifest, { .sprite = static_cast<SpriteId>(id) }));
    }
    CHECK(snapshot.worldMap);
    CHECK(std::ranges::none_of(snapshot.instances, [&](const core::Instance& instance) {
        return DrawsTerrain(instance, terrain) || Draws(instance, SpriteId::Ground);
    }));
}

TEST_CASE("the stress arena publishes the same bytes with one worker and with many") {
    constexpr u64 TICK = 7;
    constexpr u32 MANY_WORKERS = 7;
    std::vector<std::vector<core::Instance>> published;
    for (const u32 workers : { 1U, MANY_WORKERS }) {
        game::Host host(test::TestManifest(), game::STRESS_SCENE);
        Tick(host, { .wall = TICK, .simulation = TICK, .state = TICK }, {});
        core::Jobs jobs{ workers };
        core::Snapshot snapshot;
        host.Publish(snapshot, jobs, std::nullopt);
        published.push_back(std::move(snapshot.instances));
    }
    REQUIRE_FALSE(published[0].empty());
    CHECK(std::ranges::equal(std::as_bytes(std::span{ published[0] }), std::as_bytes(std::span{ published[1] })));
}

TEST_CASE("two hosts ticked alike publish the same bytes") {
    constexpr u64 TICKS = 120;
    game::Host first(test::TestManifest());
    game::Host second(test::TestManifest());
    for (u64 tick = 1; tick <= TICKS; ++tick) {
        Tick(first, { .wall = tick, .simulation = tick, .state = tick }, {});
        Tick(second, { .wall = tick, .simulation = tick, .state = tick }, {});
    }
    const std::vector<core::Instance> mine = PublishedSnapshot(first).instances;
    const std::vector<core::Instance> theirs = PublishedSnapshot(second).instances;
    CHECK(std::ranges::equal(std::as_bytes(std::span{ mine }), std::as_bytes(std::span{ theirs })));
}

TEST_CASE("an orbit stays on its circle after many ticks") {
    constexpr f64 RADIUS = 150.0;
    constexpr f32 SPEED = -0.02F;
    constexpr game::Orbit ORBIT{ .radius = static_cast<f32>(RADIUS), .speed = SPEED };
    constexpr f64 VIEW_TILT = 0.6;  // game/components.hpp's: the circle is drawn flattened in y
    constexpr f64 TOLERANCE = 0.01; // world units
    constexpr std::array<u64, 2> TICKS{ { 16'777'217, 100'000'000 } }; // 2^24 + 1, and about 19 days at 60 Hz
    for (const u64 tick : TICKS) {
        CAPTURE(tick);
        const f64 angle = static_cast<f64>(SPEED) * static_cast<f64>(tick); // exact in f64
        const core::Vec2 point = game::OrbitPoint(ORBIT, tick);
        CHECK(std::abs(static_cast<f64>(point.x) - (RADIUS * std::cos(angle))) < TOLERANCE);
        CHECK(std::abs(static_cast<f64>(point.y) - (RADIUS * std::sin(angle) * VIEW_TILT)) < TOLERANCE);
    }
}

TEST_CASE("months pass for the stress arena's world NPCs, and its active NPCs stay put") {
    constexpr u32 WORLD_NPCS = 50'000;
    constexpr std::size_t ACTIVE_NPCS = 6;
    game::Host host(test::TestManifest(), game::STRESS_SCENE);
    core::Jobs jobs{ 1 };
    const core::State& state = host.State();
    CHECK(state[game::WORLD].Entities().storage<game::Npc>()->size() == WORLD_NPCS);
    CHECK(state[game::ACTIVE].Entities().storage<game::Npc>()->size() == ACTIVE_NPCS);

    constexpr u64 MONTHS = 12; // loneliness outweighs ambition after several
    for (u64 month = 1; month <= MONTHS; ++month) {
        host.AdvanceCalendar({ .wall = month, .simulation = 0, .state = month }, jobs, {});
    }
    CHECK_FALSE(host.NpcRelationships().All().empty());
    CHECK(state[game::ACTIVE].Entities().storage<game::Npc>()->size() == ACTIVE_NPCS);
}

TEST_CASE("a host needs the manifest's scene named after the scene it runs") {
    const std::shared_ptr<const core::Manifest> manifest = test::TestManifest();
    const core::SceneId arena = game::Host(manifest).Scene();
    const core::SceneId painted = game::Host(manifest, game::PAINTED_SCENE).Scene();
    CHECK(arena == manifest->SceneNamed("arena"));
    CHECK(painted == manifest->SceneNamed("painted"));
}

TEST_CASE("each scene is found by its name") {
    for (const core::SceneKey scene :
         { game::ARENA_SCENE, game::STRESS_SCENE, game::PAINTED_SCENE, game::CELLS_SCENE, game::WORLD_SCENE }) {
        const std::optional<core::SceneKey> found = game::SceneNamed(game::SceneName(scene));
        CHECK(found == scene);
    }
    const std::optional<core::SceneKey> unknown = game::SceneNamed("nowhere");
    CHECK_FALSE(unknown.has_value());
}

TEST_CASE("F2's CycleScene visits every scene in order and back, clearing the selection") {
    const std::shared_ptr<const core::Manifest> manifest = test::TestManifest();
    game::Host host(manifest, game::ARENA_SCENE, test::SmallData());
    const std::array<core::Action, 1> select{ { { .kind = core::ActionKind::Select, .target = host.Player() } } };
    Tick(host, { .wall = 1, .simulation = 1, .state = 1 }, { .actions = select, .held = {} });
    REQUIRE(host.Selected() == host.Player());
    const std::array<core::Action, 1> cycle{ { { .kind = core::ActionKind::CycleScene } } };
    u64 tick = 1;
    for (const std::string_view name : { "stress", "painted", "cells", "world", "arena" }) {
        ++tick;
        Tick(host, { .wall = tick, .simulation = tick, .state = tick }, { .actions = cycle, .held = {} });
        host.EnterScene(); // as the logic does after the tick
        const std::optional<core::SceneId> expected = manifest->SceneNamed(name);
        CHECK(host.Scene() == expected);
    }
    CHECK(host.Selected() == core::StableId{});
    CHECK(host.Player() != core::StableId{});
}

TEST_CASE("CycleScene asks for the next scene and EnterScene builds it") {
    constexpr core::TickCounters CAST_TICK{ .wall = 1, .simulation = 1, .state = 1 };
    constexpr core::TickCounters CHANGE_TICK{ .wall = 2, .simulation = 2, .state = 2 };
    constexpr core::Vec2 FAR_POINT{ .x = 1'500.0F, .y = 500.0F }; // a bolt's flight there outlasts a tick
    constexpr u64 BOLT_USE = game::CastUse(CAST_TICK.simulation, core::Slot::Generator);
    const std::shared_ptr<const core::Manifest> manifest = test::TestManifest();
    game::Host host(manifest);
    const core::SceneFacts arenaFacts{ .key = core::SceneKey{ 0 }, .sprites = host.Scene(), .combat = true };
    REQUIRE(host.Current() == arenaFacts);
    const std::array<core::Action, 1> cast{
        { { .kind = core::ActionKind::Cast, .slot = core::Slot::Generator, .point = FAR_POINT } }
    };
    Tick(host, CAST_TICK, { .actions = cast, .held = {} });
    const std::array<core::Action, 1> cycle{ { { .kind = core::ActionKind::CycleScene } } };
    std::vector<core::Event> events;
    host.Tick(CHANGE_TICK, { .actions = cycle, .held = {} }, events);
    const std::optional<core::SceneId> stressSprites = manifest->SceneNamed("stress");
    REQUIRE(stressSprites.has_value());
    const core::SceneFacts stress{ .key = core::SceneKey{ 1 },
                                   .sprites = stressSprites.value_or(core::SceneId{}),
                                   .combat = false };
    const std::optional<core::SceneFacts> requested = host.Requested();
    CHECK(requested == stress);
    CHECK(host.Current() == arenaFacts);
    REQUIRE(events.size() == 1); // the bolt's use, still open, ends on the tick that asks
    CHECK(events.front().kind == core::EventKind::UseEnded);
    CHECK(events.front().use == BOLT_USE);
    host.EnterScene();
    CHECK(host.Current() == stress);
    CHECK(host.Scene() == stress.sprites);
    CHECK_FALSE(host.Requested().has_value());
}

TEST_CASE("a load held over a scene asked for wins, and EnterScene forgets both") {
    constexpr core::TickCounters CHANGE_TICK{ .wall = 1, .simulation = 1, .state = 1 };
    const std::shared_ptr<const core::Manifest> manifest = test::TestManifest();
    game::Host saved(manifest, game::CELLS_SCENE);
    std::vector<std::byte> bytes;
    core::Writer writer{ bytes };
    saved.Save(writer);

    game::Host host(manifest);
    const std::array<core::Action, 1> cycle{ { { .kind = core::ActionKind::CycleScene } } };
    Tick(host, CHANGE_TICK, { .actions = cycle, .held = {} }); // asks for the stress arena
    core::Reader reader{ bytes };
    REQUIRE(host.Load(reader, CHANGE_TICK.simulation));
    const std::optional<core::SceneFacts> requested = host.Requested();
    CHECK(requested == saved.Current());
    host.EnterScene();
    CHECK(host.Current() == saved.Current());
    CHECK(host.StateHash() == saved.StateHash());
    CHECK_FALSE(host.Requested().has_value());
}

TEST_CASE("the shipped creatures and abilities tables are the built-in data") {
    const std::expected<core::GameData, core::Error> shipped =
        platform::AssetsDirectory().and_then([](const std::filesystem::path& assets) {
            return data::LoadGameData(assets / "data");
        });
    REQUIRE_MESSAGE(shipped.has_value(), shipped.error().message);
    const u64 shippedHash = shipped->Hash();
    const u64 builtInHash = game::BuiltInData().Hash();
    CHECK(shippedHash == builtInHash);
}

TEST_CASE("the shipped effects table is the default looks and layout") {
    const std::expected<core::Effects, core::Error> shipped =
        platform::AssetsDirectory().and_then([](const std::filesystem::path& assets) {
            return data::LoadEffects(assets / "data");
        });
    REQUIRE_MESSAGE(shipped.has_value(), shipped.error().message);
    CHECK(shipped->Hash() == core::Effects{}.Hash());
}

TEST_CASE("the shipped manifest runs every scene with the shipped data") {
    const std::expected<void, core::Error> checked = game::CheckScenes(*test::TestManifest(), test::ShippedData());
    CHECK(checked.has_value());
}

TEST_CASE("a manifest without one of the scenes is refused") {
    core::Manifest manifest = *test::TestManifest();
    std::erase_if(manifest.scenes, [](const core::SceneInfo& scene) { return scene.name == "cells"; });
    const std::expected<void, core::Error> checked = game::CheckScenes(manifest, game::BuiltInData());
    REQUIRE_FALSE(checked.has_value());
    CHECK(checked.error().message.contains("cells"));
}

TEST_CASE("a scene with creatures that doesn't load their data's sprites is refused") {
    const core::Manifest manifest = *test::TestManifest();
    core::GameData data = game::BuiltInData();
    data.fox.sprite = SpriteId::CellCity; // which only the cells load
    const std::expected<void, core::Error> checked = game::CheckScenes(manifest, data);
    REQUIRE_FALSE(checked.has_value());
    CHECK(checked.error().message.contains("cell_city"));
}

TEST_CASE("the shipped scenes load their seals' sprites") {
    const std::expected<void, core::Error> checked =
        game::CheckSeals(*test::TestManifest(), test::ShippedData(), test::ShippedSeals());
    REQUIRE_MESSAGE(checked.has_value(), checked.error().message);
}

TEST_CASE("a showcase seal drawing a sprite the arena doesn't load is refused") {
    const core::Seals seals = test::WithScriptOf(test::ShippedSeals(), core::SealKeyOf("showcase_grand"), SpriteId::Cloud0);
    const std::expected<void, core::Error> checked = game::CheckSeals(*test::TestManifest(), test::ShippedData(), seals);
    REQUIRE_FALSE(checked.has_value());
    CHECK(checked.error().message.contains("arena"));
    CHECK(checked.error().message.contains("cloud_0"));
    CHECK(checked.error().message.contains("showcase_grand"));
}

TEST_CASE("an ability's seal drawing a sprite a combat scene doesn't load is refused") {
    const core::Seals seals = test::WithScriptOf(test::ShippedSeals(), core::SealKeyOf("sword_formation"), SpriteId::Cloud0);
    const std::expected<void, core::Error> checked = game::CheckSeals(*test::TestManifest(), test::ShippedData(), seals);
    REQUIRE_FALSE(checked.has_value());
    CHECK(checked.error().message.contains("arena"));
    CHECK(checked.error().message.contains("cloud_0"));
    CHECK(checked.error().message.contains("flying_swords"));
}

TEST_CASE("a portal seal drawing a sprite the stress scene doesn't load is refused") {
    const core::Seals seals = test::WithScriptOf(test::ShippedSeals(), game::PORTAL_SEAL, SpriteId::Rune00);
    const std::expected<void, core::Error> checked = game::CheckSeals(*test::TestManifest(), test::ShippedData(), seals);
    REQUIRE_FALSE(checked.has_value());
    CHECK(checked.error().message.contains("stress"));
    CHECK(checked.error().message.contains("rune_00"));
    CHECK(checked.error().message.contains("portal"));
}

TEST_CASE("a showcase seal whose emblem the arena doesn't load is refused") {
    core::Seals seals = test::ShippedSeals();
    const auto look =
        std::ranges::find(seals.looks, core::SealKeyOf("showcase_grand"), &std::pair<core::SealKey, core::SealLook>::first);
    REQUIRE(look != seals.looks.end());
    look->second.emblem = core::SealEmblem{ .sprite = SpriteId::Cloud0, .size = 0.2F };
    const std::expected<void, core::Error> checked = game::CheckSeals(*test::TestManifest(), test::ShippedData(), seals);
    REQUIRE_FALSE(checked.has_value());
    CHECK(checked.error().message.contains("arena"));
    CHECK(checked.error().message.contains("cloud_0"));
    CHECK(checked.error().message.contains("showcase_grand"));
}

TEST_CASE("a satellite on the portal seal drawing sprites the stress scene doesn't load is refused") {
    core::Seals seals = test::ShippedSeals();
    const auto portal = std::ranges::find(seals.looks, game::PORTAL_SEAL, &std::pair<core::SealKey, core::SealLook>::first);
    REQUIRE(portal != seals.looks.end());
    portal->second.satellites.push_back({ .seal = core::SealKeyOf("showcase_grand"), .layer = 0, .size = 0.2F });
    const std::expected<void, core::Error> checked = game::CheckSeals(*test::TestManifest(), test::ShippedData(), seals);
    REQUIRE_FALSE(checked.has_value());
    CHECK(checked.error().message.contains("stress"));
    CHECK(checked.error().message.contains("emblem_lotus"));
    CHECK(checked.error().message.contains("satellite"));
    CHECK(checked.error().message.contains("portal"));
}

namespace {

/// The shipped seals with a chain of satellites from the portal seal down: each of `names` is a one-layer seal that sits on
/// the layer 0 of the one before it (the first on the portal's), and the last draws cloud_0, which no scene with the portal
/// loads.
core::Seals SatelliteChainFromPortal(std::span<const std::string_view> names) {
    core::Seals seals = test::ShippedSeals();
    core::SealKey parent = game::PORTAL_SEAL;
    for (const std::string_view name : names) {
        const auto above = std::ranges::find(seals.looks, parent, &std::pair<core::SealKey, core::SealLook>::first);
        REQUIRE(above != seals.looks.end());
        above->second.satellites.push_back({ .seal = core::SealKeyOf(name), .layer = 0, .size = 0.2F });
        core::SealLook look;
        look.layers.emplace_back();
        seals.looks.emplace_back(core::SealKeyOf(name), std::move(look));
        std::ranges::sort(seals.looks, {}, &std::pair<core::SealKey, core::SealLook>::first);
        parent = core::SealKeyOf(name);
    }
    return test::WithScriptOf(std::move(seals), parent, SpriteId::Cloud0);
}

std::expected<void, core::Error> CheckedInStress(const core::Seals& seals) {
    return game::CheckSeals(*test::TestManifest(), test::ShippedData(), seals);
}

} // namespace

TEST_CASE("a sprite two satellite levels down that a scene with the portal doesn't load is refused") {
    constexpr std::array<std::string_view, 2> CHAIN{ "probe_a", "probe_b" };
    const std::expected<void, core::Error> checked = CheckedInStress(SatelliteChainFromPortal(CHAIN));
    REQUIRE_FALSE(checked.has_value());
    CHECK(checked.error().message.contains("cloud_0"));
    CHECK(checked.error().message.contains("a satellite on layer 0 of a satellite on layer 0 of the seal portal"));
}

TEST_CASE("a sprite three satellite levels down is past the nesting the seals table allows, so it isn't checked") {
    constexpr std::array<std::string_view, 3> CHAIN{ "probe_a", "probe_b", "probe_c" };
    const std::expected<void, core::Error> checked = CheckedInStress(SatelliteChainFromPortal(CHAIN));
    CHECK(checked.has_value());
}

TEST_CASE("a satellite on a layer its seal lacks is skipped, as drawing skips it") {
    core::Seals seals = test::ShippedSeals();
    const auto portal = std::ranges::find(seals.looks, game::PORTAL_SEAL, &std::pair<core::SealKey, core::SealLook>::first);
    REQUIRE(portal != seals.looks.end());
    portal->second.satellites.push_back(
        { .seal = core::SealKeyOf("showcase_grand"), .layer = static_cast<u32>(portal->second.layers.size()), .size = 0.2F }
    );
    CHECK(CheckedInStress(seals).has_value());
}

TEST_CASE("a satellite naming a seal the table lacks is skipped, as drawing skips it") {
    core::Seals seals = test::ShippedSeals();
    const auto portal = std::ranges::find(seals.looks, game::PORTAL_SEAL, &std::pair<core::SealKey, core::SealLook>::first);
    REQUIRE(portal != seals.looks.end());
    portal->second.satellites.push_back({ .seal = core::SealKeyOf("no_such_seal"), .layer = 0, .size = 0.2F });
    CHECK(CheckedInStress(seals).has_value());
}

// Hits: the aura and the debug burst.

constexpr u64 AURA_TICK = 60;
constexpr u64 BURST_TICK = 1;
constexpr i64 AURA_DAMAGE_MIN = 50;
constexpr i64 AURA_DAMAGE_MAX = 400;
constexpr i64 AURA_HEALING_MIN = 50;
constexpr i64 AURA_HEALING_MAX = 200;
constexpr i64 BURST_MIN = 1;
constexpr i64 BURST_MAX = 99;
constexpr u32 USE_AURA = 1;
constexpr u32 USE_DEBUG_BURST = 2;
constexpr f32 AURA_REACH = 320.0F;
constexpr core::Vec2 CRYSTAL_FOOT{ .x = 420.0F, .y = 620.0F };
constexpr core::HeldInput HELD_LEFT{ .move = { .x = -1.0F, .y = 0.0F } };

// Ticks `host` from tick 1 to `last`, the first tick walking left, and returns every event of them.
std::vector<core::Event> TickAll(game::Host& host, u64 last) {
    std::vector<core::Event> events;
    for (u64 tick = 1; tick <= last; ++tick) {
        const core::HeldInput held = tick == 1 ? HELD_LEFT : core::HeldInput{};
        host.Tick(At(tick), { .actions = {}, .held = held }, events);
    }
    return events;
}

// The same, returning the events of the last tick alone.
std::vector<core::Event> TickTo(game::Host& host, u64 last) {
    std::vector<core::Event> events = TickAll(host, last - 1);
    events.clear();
    host.Tick(At(last), {}, events);
    return events;
}

bool InReach(core::Vec2 foot) {
    return std::hypot(foot.x - CRYSTAL_FOOT.x, foot.y - CRYSTAL_FOOT.y) <= AURA_REACH;
}

std::vector<core::Event> HitsOf(const std::vector<core::Event>& events) {
    std::vector<core::Event> hits;
    std::ranges::copy_if(events, std::back_inserter(hits), [](const core::Event& event) {
        return event.kind == core::EventKind::Hit;
    });
    return hits;
}

TEST_CASE("the aura hits a fox in reach once a second and none between") {
    game::Host host(test::TestManifest(), game::ARENA_SCENE, NearTheCrystal());
    CHECK(TickAll(host, AURA_TICK - 1).empty());
    std::vector<core::Event> events;
    host.Tick(At(AURA_TICK), {}, events);
    REQUIRE_FALSE(events.empty());
    CHECK(events.back().kind == core::EventKind::UseEnded);
    CHECK(events.back().use == core::AbilityUse(AURA_TICK, USE_AURA));
    std::size_t damaged = 0;
    for (const core::StableId fox : Foxes(host)) {
        const bool reached = InReach(FootOf(host, fox));
        const auto hit = std::ranges::find_if(events, [fox](const core::Event& event) {
            return event.kind == core::EventKind::Hit && event.target == fox;
        });
        CHECK((hit != events.end()) == reached);
        if (hit != events.end()) {
            ++damaged;
            CHECK(hit->hit == core::HitKind::Damage);
            CHECK(hit->value >= AURA_DAMAGE_MIN);
            CHECK(hit->value <= AURA_DAMAGE_MAX);
            CHECK(hit->use == events.back().use);
        }
    }
    CHECK(damaged > 0);
    CHECK(damaged < Foxes(host).size());
}

TEST_CASE("the aura misses a fox out of reach") {
    constexpr f32 FAR_ORBIT = 1'000.0F; // round the cultivator, 540 units from the crystal: no fox comes within reach
    core::GameData data = game::BuiltInData();
    data.fox.orbitRadius = FAR_ORBIT;
    data.fox.orbitWobble = 0.0F;
    game::Host host(test::TestManifest(), game::ARENA_SCENE, data);
    const std::vector<core::Event> events = TickTo(host, AURA_TICK);
    for (const core::StableId fox : Foxes(host)) {
        REQUIRE_FALSE(InReach(FootOf(host, fox)));
    }
    REQUIRE(events.size() == 1);
    CHECK(events.front().kind == core::EventKind::UseEnded);
}

TEST_CASE("the aura heals the player in reach") {
    game::Host host(test::TestManifest(), game::ARENA_SCENE, NearTheCrystal());
    const std::vector<core::Event> events = TickTo(host, AURA_TICK);
    const auto heal = std::ranges::find(events, host.Player(), &core::Event::target);
    REQUIRE(heal != events.end());
    CHECK(heal->kind == core::EventKind::Hit);
    CHECK(heal->hit == core::HitKind::Healing);
    CHECK(heal->value >= AURA_HEALING_MIN);
    CHECK(heal->value <= AURA_HEALING_MAX);
}

TEST_CASE("the aura's hits are the same on a rerun") {
    game::Host first(test::TestManifest(), game::ARENA_SCENE, NearTheCrystal());
    game::Host second(test::TestManifest(), game::ARENA_SCENE, NearTheCrystal());
    const std::vector<core::Event> one = TickTo(first, AURA_TICK);
    const std::vector<core::Event> two = TickTo(second, AURA_TICK);
    REQUIRE(one.size() == two.size());
    for (std::size_t index = 0; index < one.size(); ++index) {
        CHECK(one.at(index).kind == two.at(index).kind);
        CHECK(one.at(index).hit == two.at(index).hit);
        CHECK(one.at(index).target == two.at(index).target);
        CHECK(one.at(index).value == two.at(index).value);
        CHECK(one.at(index).use == two.at(index).use);
        CHECK(std::bit_cast<u64>(one.at(index).position) == std::bit_cast<u64>(two.at(index).position));
    }
}

TEST_CASE("the aura hits at a fox's head") {
    game::Host host(test::TestManifest(), game::ARENA_SCENE, NearTheCrystal());
    const std::vector<core::Event> events = TickTo(host, AURA_TICK);
    const std::vector<core::Event> hits = HitsOf(events);
    REQUIRE_FALSE(hits.empty());
    const core::Vec2 foot = FootOf(host, hits.front().target);
    CHECK(hits.front().position.x == doctest::Approx(foot.x));
    CHECK(hits.front().position.y < foot.y);
}

TEST_CASE("the debug burst leaves the state hash alone") {
    game::Host burst(test::TestManifest());
    game::Host plain(test::TestManifest());
    const std::array<core::Action, 1> actions{ { { .kind = core::ActionKind::DebugBurst } } };
    std::vector<core::Event> events;
    burst.Tick(At(BURST_TICK), { .actions = actions, .held = {} }, events);
    plain.Tick(At(BURST_TICK), {}, events);
    CHECK(burst.StateHash() == plain.StateHash());
}

TEST_CASE("the debug burst hits every fox with all four kinds") {
    constexpr std::size_t HITS = 4'000;
    constexpr std::size_t KINDS = 4;
    game::Host host(test::TestManifest());
    const std::array<core::Action, 1> actions{ { { .kind = core::ActionKind::DebugBurst } } };
    std::vector<core::Event> events;
    host.Tick(At(BURST_TICK), { .actions = actions, .held = {} }, events);
    REQUIRE(events.size() == HITS + 1);
    CHECK(events.back().kind == core::EventKind::UseEnded);
    CHECK(events.back().use == core::AbilityUse(BURST_TICK, USE_DEBUG_BURST));
    const std::vector<core::StableId> foxes = Foxes(host);
    std::unordered_map<core::StableId, std::size_t> perFox;
    std::unordered_map<core::StableId, std::array<std::size_t, KINDS>> kindsPerFox;
    std::array<std::size_t, KINDS> perKind{};
    bool allHits = true; // each of the burst's hits, with one check for what they have in common
    bool ofTheUse = true;
    i64 least = BURST_MAX;
    i64 most = BURST_MIN;
    for (std::size_t index = 0; index < HITS; ++index) {
        const core::Event& event = events.at(index);
        allHits = allHits && event.kind == core::EventKind::Hit;
        ofTheUse = ofTheUse && event.use == events.back().use;
        least = std::min(least, event.value);
        most = std::max(most, event.value);
        ++perFox[event.target];
        ++kindsPerFox[event.target].at(std::to_underlying(event.hit));
        ++perKind.at(std::to_underlying(event.hit));
    }
    REQUIRE(allHits);
    CHECK(ofTheUse);
    CHECK(least >= BURST_MIN);
    CHECK(most <= BURST_MAX);
    CHECK(perFox.size() == foxes.size());
    std::size_t fewest = HITS;
    std::size_t mostOnOne = 0;
    for (const auto& [fox, count] : perFox) {
        fewest = std::min(fewest, count);
        mostOnOne = std::max(mostOnOne, count);
    }
    CHECK(fewest >= HITS / foxes.size());
    CHECK(mostOnOne <= (HITS / foxes.size()) + 1);
    std::size_t fewestOfAKind = HITS; // every fox gets every kind, whatever the number of foxes
    for (const auto& [fox, kinds] : kindsPerFox) {
        fewestOfAKind = std::min(fewestOfAKind, std::ranges::min(kinds));
    }
    CHECK(fewestOfAKind > 0);
    // The kinds take turns by round over the foxes, so the totals depend on the fox count: with the arena's 12, of the
    // 333 full rounds of 12 hits damage takes 84 and each other kind 83, and the last 4 hits are healing.
    constexpr std::size_t ARENA_FOXES = 12;
    constexpr std::array<std::size_t, KINDS> TOTALS{ { 1'008, 1'000, 996, 996 } }; // damage, healing, poison, burn
    REQUIRE(foxes.size() == ARENA_FOXES);
    for (std::size_t kind = 0; kind < KINDS; ++kind) {
        INFO("kind ", kind);
        CHECK(perKind.at(kind) == TOTALS.at(kind));
    }
}

TEST_CASE("the debug burst hits nothing in a scene without foxes") {
    game::Host host(test::TestManifest(), game::PAINTED_SCENE);
    const std::array<core::Action, 1> actions{ { { .kind = core::ActionKind::DebugBurst } } };
    std::vector<core::Event> events;
    host.Tick(At(BURST_TICK), { .actions = actions, .held = {} }, events);
    REQUIRE(events.size() == 1);
    CHECK(events.front().kind == core::EventKind::UseEnded);
}

TEST_CASE("the arena labels the player and every fox, and captions the tablet") {
    constexpr std::size_t FOXES = 12;
    game::Host host(test::TestManifest());
    const core::Snapshot snapshot = PublishedSnapshot(host);
    const auto labels = [&](core::LabelPriority priority) {
        return std::ranges::count_if(snapshot.texts, [priority](const core::TextItem& text) {
            return text.kind == core::TextKind::Label && text.priority == priority;
        });
    };
    CHECK(labels(core::LabelPriority::Player) == 1);
    CHECK(labels(core::LabelPriority::Rest) == FOXES);
    std::vector<core::StableId> foxes;
    std::vector<u32> foxKeys;
    for (const core::TextItem& text : snapshot.texts) {
        if (text.kind == core::TextKind::Label && text.priority == core::LabelPriority::Rest) {
            CHECK(text.string == core::StringId::FoxName);
            foxes.push_back(text.entity);
            foxKeys.push_back(text.nameKey);
        }
    }
    std::vector<core::StableId> expected = Foxes(host);
    std::ranges::sort(foxes);
    std::ranges::sort(expected);
    CHECK(foxes == expected);
    CHECK(std::ranges::adjacent_find(foxKeys, std::ranges::not_equal_to{}) == foxKeys.end());
    const auto captions = std::ranges::count_if(snapshot.texts, [](const core::TextItem& text) {
        return text.kind == core::TextKind::Caption && text.string == core::StringId::TabletCaption &&
               text.direction == core::TextDirection::TopToBottom;
    });
    CHECK(captions == 1);
}

TEST_CASE("labels and the caption leave their colour to the table") {
    game::Host host(test::TestManifest());
    const core::Snapshot snapshot = PublishedSnapshot(host);
    REQUIRE_FALSE(snapshot.texts.empty());
    for (const core::TextItem& text : snapshot.texts) {
        CHECK(text.colour == core::TextItem{}.colour);
    }
}

TEST_CASE("the player's label stands a little over its head") {
    constexpr f32 CULTIVATOR_FOOT_Y = 122.0F; // assets/manifest.yaml
    game::Host host(test::TestManifest());
    const core::Snapshot snapshot = PublishedSnapshot(host);
    const auto label = std::ranges::find(snapshot.texts, core::LabelPriority::Player, &core::TextItem::priority);
    REQUIRE(label != snapshot.texts.end());
    const core::Vec2 foot = FootOf(host, host.Player());
    CHECK(label->entity == host.Player());
    CHECK(label->string == core::StringId::CultivatorName);
    CHECK(label->nameKey == std::to_underlying(core::StringId::CultivatorName));
    CHECK(label->current.x == foot.x);
    CHECK(label->current.y == foot.y - CULTIVATOR_FOOT_Y);
    CHECK(label->height == CULTIVATOR_FOOT_Y);
    CHECK(label->offset.y < 0.0F);
}

TEST_CASE("the still scenes publish no texts") {
    game::Host host(test::TestManifest(), game::PAINTED_SCENE);
    CHECK(PublishedSnapshot(host).texts.empty());
}

constexpr u32 GLOW_ROLE_MASK = 0xFFU; // the role fills the glow word's low byte
constexpr f32 HALF = 0.5F;
constexpr f32 CHARGE_RISE_TICKS = 108.0F; // the demo charge's rise, in ticks
constexpr f32 CHARGE_BEFORE_MIDWAY = 53.0F;
constexpr f32 CHARGE_TEN = 10.0F;

// The role in an instance's glow words (core::Frame's Instance::glow).
core::GlowRole GlowRoleOf(const core::Snapshot& snapshot, SpriteId sprite) {
    const auto found =
        std::ranges::find_if(snapshot.instances, [sprite](const core::Instance& instance) { return Draws(instance, sprite); });
    REQUIRE(found != snapshot.instances.end());
    return static_cast<core::GlowRole>(found->glow & GLOW_ROLE_MASK);
}

TEST_CASE("the shrine, stele and crystal wear the demo glows") {
    game::Host host(test::TestManifest());
    const core::Snapshot snapshot = PublishedSnapshot(host);
    CHECK(GlowRoleOf(snapshot, SpriteId::Shrine) == core::GlowRole::DemoPulse);
    CHECK(GlowRoleOf(snapshot, SpriteId::Stele) == core::GlowRole::DemoCharge);
    CHECK(GlowRoleOf(snapshot, SpriteId::CrystalIce) == core::GlowRole::DemoProgress);
    CHECK(GlowRoleOf(snapshot, SpriteId::Pine) == core::GlowRole::None);
    CHECK(GlowRoleOf(snapshot, SpriteId::Fox) == core::GlowRole::None);
}

TEST_CASE("the demo pulse starts at tick 0") {
    const core::GlowInput glow = game::DemoGlow(core::GlowRole::DemoPulse, 500);
    CHECK(glow.role == core::GlowRole::DemoPulse);
    CHECK(glow.startTick == 0);
}

TEST_CASE("the demo charge rises, holds, releases and loops") {
    const core::GlowInput rising = game::DemoGlow(core::GlowRole::DemoCharge, 54);
    CHECK(rising.currentValue == doctest::Approx(HALF));
    CHECK(rising.previousValue == doctest::Approx(CHARGE_BEFORE_MIDWAY / CHARGE_RISE_TICKS));
    CHECK_FALSE(rising.released);
    const core::GlowInput held = game::DemoGlow(core::GlowRole::DemoCharge, 120);
    CHECK(held.currentValue == doctest::Approx(1.0F));
    CHECK_FALSE(held.released);
    const core::GlowInput released = game::DemoGlow(core::GlowRole::DemoCharge, 150);
    CHECK(released.released);
    CHECK(released.startTick == 144);
    const core::GlowInput next = game::DemoGlow(core::GlowRole::DemoCharge, 192 + 10);
    CHECK(next.currentValue == doctest::Approx(CHARGE_TEN / CHARGE_RISE_TICKS));
    CHECK_FALSE(next.released);
    CHECK(game::DemoGlow(core::GlowRole::DemoCharge, 192).previousValue == 0.0F); // a loop starts clean
    const core::GlowInput later = game::DemoGlow(core::GlowRole::DemoCharge, 342);
    CHECK(later.released);
    CHECK(later.startTick == 336); // the absolute tick, not the one in the loop
}

TEST_CASE("the demo progress fills, then shows a result that changes each loop") {
    const core::GlowInput filling = game::DemoGlow(core::GlowRole::DemoProgress, 90);
    CHECK(filling.currentValue == doctest::Approx(HALF));
    CHECK(filling.result == 0);
    CHECK(game::DemoGlow(core::GlowRole::DemoProgress, 200).result == 1);
    CHECK(game::DemoGlow(core::GlowRole::DemoProgress, 500).result == 2);
    const core::GlowInput restarted = game::DemoGlow(core::GlowRole::DemoProgress, 300); // a loop starts clean
    CHECK(restarted.previousValue == 0.0F);
    CHECK(restarted.result == 0);
    CHECK(game::DemoGlow(core::GlowRole::DemoProgress, 1400).result == 1);
}

TEST_CASE("a role without a demo drive has no glow") {
    CHECK(game::DemoGlow(core::GlowRole::Hover, 10).role == core::GlowRole::None);
}

// The arena's showcase seals, in the order it publishes them.
constexpr std::array<core::SealKey, 7> SHOWCASE{ { core::SealKeyOf("showcase_grand"),
                                                   core::SealKeyOf("showcase_upright"),
                                                   core::SealKeyOf("showcase_overhead"),
                                                   core::SealKeyOf("showcase_tiers"),
                                                   core::SealKeyOf("showcase_flame"),
                                                   core::SealKeyOf("showcase_small_1"),
                                                   core::SealKeyOf("showcase_small_3") } };

// The keys of `snapshot`'s showcase seals, in its order: the seals test::RaisedSeals() leaves out.
std::vector<core::SealKey> ShowcaseKeys(const core::Snapshot& snapshot) {
    std::vector<core::SealKey> keys;
    keys.reserve(snapshot.seals.size());
    for (const core::Seal& seal : snapshot.seals) {
        if (seal.showcase) {
            keys.push_back(seal.key);
        }
    }
    return keys;
}

TEST_CASE("the arena publishes its showcase seals, unsaved") {
    constexpr u64 SAVED_AT = 30;
    const std::vector<core::SealKey> expected(SHOWCASE.begin(), SHOWCASE.end());
    game::Host host(test::TestManifest());
    for (u64 tick = 1; tick <= SAVED_AT; ++tick) {
        Tick(host, At(tick), {});
    }
    const core::Snapshot published = PublishedSnapshot(host);
    const std::vector<core::SealKey> shown = ShowcaseKeys(published);
    CHECK(shown == expected);
    const std::vector<core::Seal> raised = test::RaisedSeals(published);
    CHECK(raised.empty());
    // Shown from the scene's start and never ending, of no element: scene content, not a seal raised in play.
    const bool lasting = std::ranges::all_of(published.seals, [](const core::Seal& seal) {
        return seal.startTick == 0 && seal.endTick == core::NEVER_ENDS && !seal.hasElement && seal.Valid();
    });
    CHECK(lasting);

    // Not state: publishing them leaves the save's bytes alone, and a load brings them back from the scene.
    std::vector<std::byte> before;
    core::Writer beforeWriter{ before };
    game::Host unpublished(test::TestManifest());
    for (u64 tick = 1; tick <= SAVED_AT; ++tick) {
        Tick(unpublished, At(tick), {});
    }
    unpublished.Save(beforeWriter);
    std::vector<std::byte> bytes;
    core::Writer writer{ bytes };
    host.Save(writer);
    CHECK(bytes == before);
    game::Host loaded(test::TestManifest(), game::CELLS_SCENE);
    const std::vector<core::SealKey> shownElsewhere = ShowcaseKeys(PublishedSnapshot(loaded));
    CHECK(shownElsewhere.empty()); // the other scenes show none
    core::Reader reader{ bytes };
    REQUIRE(loaded.Load(reader, SAVED_AT));
    loaded.EnterScene(); // as the logic does at the swap
    const core::Snapshot reloaded = PublishedSnapshot(loaded);
    const std::vector<core::SealKey> shownAgain = ShowcaseKeys(reloaded);
    CHECK(shownAgain == expected);
    const std::vector<core::Seal> raisedAgain = test::RaisedSeals(reloaded);
    CHECK(raisedAgain.empty());
}

TEST_CASE("glows leave the state hash alone") {
    game::Host published(test::TestManifest());
    game::Host plain(test::TestManifest());
    std::vector<core::Event> events;
    for (const u64 tick : { BURST_TICK, BURST_TICK + 1 }) {
        published.Tick(At(tick), {}, events);
        plain.Tick(At(tick), {}, events);
        if (tick == BURST_TICK) {
            static_cast<void>(PublishedSnapshot(published)); // between ticks, so a publish that changed state would show
        }
    }
    CHECK(published.StateHash() == plain.StateHash());
}

// Tiles large enough that the world's portal, set off from the start tile's centre, lies on the map.
constexpr f32 PORTAL_TILE = 5.0F * test::small::TILE;

// The small test data on tiles of PORTAL_TILE: the data the portal tests walk on.
core::GameData PortalData() {
    return test::SmallData(false, PORTAL_TILE);
}

// The portal's point in `scene`, which must have one, in a game on PortalData() (the world's follows its map).
core::Vec2 PortalOf(core::SceneKey scene) {
    game::Host host(test::TestManifest(), scene, PortalData());
    const std::optional<core::Vec2> portal = host.Portal();
    REQUIRE(portal.has_value());
    if (scene == game::WORLD_SCENE) {
        REQUIRE(core::Contains(test::MapArea(*PortalData().world), portal.value_or(core::Vec2{})));
    }
    return portal.value_or(core::Vec2{});
}

// Ticks `host` once at `tick` with `actions`, its cultivator walking from where it stands to `target`: held movement is at
// most 1 long, so the game data's walk speed becomes the distance. The data it reloads keeps the host's sight radius,
// which a reload would otherwise reset to the data's.
void StepTo(
    game::Host& host,
    u64 tick,
    core::Vec2 target,
    std::vector<core::Event>& events,
    std::span<const core::Action> actions = {}
) {
    const core::Vec2 away = target - FootOf(host, host.Player());
    const f32 distance = std::hypot(away.x, away.y);
    core::GameData data = PortalData(); // the data the hosts here walk on, the walk speed and sight aside
    data.cultivator.walkSpeed = distance;
    data.cultivator.sight = host.SightRadius();
    host.SetData(data);
    host.Tick(At(tick), { .actions = actions, .held = { .move = away * (1.0F / distance) } }, events);
}

// Ticks `host` at ticks 1 and 2, its cultivator stepping to `step` from its portal's point straight in from three times as
// far out, so its path this tick crosses no more of the step area than `step` itself reaches.
void StepInTo(game::Host& host, core::Vec2 portal, core::Vec2 step, std::vector<core::Event>& events) {
    constexpr f32 FAR_OUT = 3.0F;
    StepTo(host, 1, portal + (step * FAR_OUT), events);
    REQUIRE_FALSE(host.Requested().has_value());
    StepTo(host, 2, portal + step, events);
}

// Each walkable scene and the one its portal leads to.
constexpr std::array<std::pair<core::SceneKey, core::SceneKey>, 3> PORTAL_LEADS{ {
    { game::ARENA_SCENE, game::STRESS_SCENE },
    { game::STRESS_SCENE, game::WORLD_SCENE },
    { game::WORLD_SCENE, game::ARENA_SCENE },
} };

TEST_CASE("stepping onto the portal asks for the next walkable scene") {
    for (const auto& [scene, next] : PORTAL_LEADS) {
        CAPTURE(game::SceneName(scene));
        game::Host host(test::TestManifest(), scene, PortalData());
        std::vector<core::Event> events;
        StepTo(host, 1, PortalOf(scene), events);
        const std::optional<core::SceneFacts> requested = host.Requested();
        REQUIRE(requested.has_value());
        CHECK(requested.value_or(core::SceneFacts{}).key == next);
    }
    // Near the step area's edges, on the seal's inner rings: across, and up and down where the drawn seal is flatter.
    constexpr f32 ACROSS = 0.9F * game::PORTAL_RADIUS;
    constexpr f32 DEEP = 0.9F * game::PORTAL_RADIUS * game::PORTAL_DEPTH_RATIO;
    const core::Vec2 portal = PortalOf(game::ARENA_SCENE);
    for (const core::Vec2 step : { core::Vec2{ .x = ACROSS }, core::Vec2{ .y = DEEP }, core::Vec2{ .y = -DEEP } }) {
        CAPTURE(step.x);
        CAPTURE(step.y);
        game::Host host(test::TestManifest());
        std::vector<core::Event> events;
        StepInTo(host, portal, step, events);
        CHECK(host.Requested().has_value());
    }
}

TEST_CASE("a dash onto or across the portal asks for the next walkable scene") {
    constexpr u64 MOST_TICKS = 12; // longer than the dash lasts
    const core::Vec2 portal = PortalOf(game::ARENA_SCENE);
    // Ending on it from the right; and straight down across it, from above to below, where its eased steps in the middle
    // land either side of the step area, farther apart than it is deep.
    constexpr core::Vec2 RIGHT{ .x = 200.0F };
    constexpr core::Vec2 ABOVE{ .y = -130.0F };
    for (const auto& [from, onto] : { std::pair{ portal + RIGHT, portal }, std::pair{ portal + ABOVE, portal - ABOVE } }) {
        CAPTURE(from.y);
        game::Host host(test::TestManifest());
        std::vector<core::Event> events;
        StepTo(host, 1, from, events);
        REQUIRE_FALSE(host.Requested().has_value());
        const std::array<core::Action, 1> dash{
            { { .kind = core::ActionKind::Cast, .slot = core::Slot::Movement, .point = onto } }
        };
        host.Tick(At(2), { .actions = dash, .held = {} }, events);
        for (u64 tick = 3; tick < MOST_TICKS && !host.Requested(); ++tick) {
            host.Tick(At(tick), {}, events);
        }
        const std::optional<core::SceneFacts> requested = host.Requested();
        REQUIRE(requested.has_value());
        CHECK(requested.value_or(core::SceneFacts{}).key == game::STRESS_SCENE);
    }
}

TEST_CASE("the step onto the portal ends the uses still open") {
    constexpr core::Vec2 FAR_POINT{ .x = 1'500.0F, .y = 500.0F }; // a bolt's flight there outlasts a tick
    constexpr u64 BOLT_USE = game::CastUse(1, core::Slot::Generator);
    game::Host host(test::TestManifest());
    const std::array<core::Action, 1> cast{
        { { .kind = core::ActionKind::Cast, .slot = core::Slot::Generator, .point = FAR_POINT } }
    };
    std::vector<core::Event> events;
    host.Tick(At(1), { .actions = cast, .held = {} }, events);
    events.clear();
    StepTo(host, 2, PortalOf(game::ARENA_SCENE), events);
    REQUIRE(host.Requested().has_value());
    REQUIRE(events.size() == 1); // nothing of the arena's goes on to hit
    CHECK(events.front().kind == core::EventKind::UseEnded);
    CHECK(events.front().use == BOLT_USE);

    // A bolt cast on the stepping tick itself ends with it.
    constexpr u64 SAME_TICK_USE = game::CastUse(1, core::Slot::Generator);
    game::Host casting(test::TestManifest());
    events.clear();
    StepTo(casting, 1, PortalOf(game::ARENA_SCENE), events, cast);
    REQUIRE(casting.Requested().has_value());
    REQUIRE(events.size() == 1);
    CHECK(events.front().kind == core::EventKind::UseEnded);
    CHECK(events.front().use == SAME_TICK_USE);
}

TEST_CASE("a lance cast on the step onto the portal ends its use with the step") {
    constexpr u64 LANCE_USE = game::CastUse(1, core::Slot::Spender);
    game::Host host(test::TestManifest());
    const core::Vec2 foxPlace = FootOf(host, Foxes(host).front());
    const std::array<core::Action, 1> cast{
        { { .kind = core::ActionKind::Cast, .slot = core::Slot::Spender, .point = foxPlace } }
    };
    std::vector<core::Event> events;
    StepTo(host, 1, PortalOf(game::ARENA_SCENE), events, cast);
    REQUIRE(host.Requested().has_value());
    REQUIRE(events.size() == 1);
    CHECK(events.front().kind == core::EventKind::UseEnded);
    CHECK(events.front().use == LANCE_USE);
    CHECK(host.StateHash() != 0); // hashing asserts on a strike still queued
}

TEST_CASE("a step beside the portal asks for nothing") {
    constexpr f32 BESIDE = 1.5F * game::PORTAL_RADIUS;
    // Straight up or down, past the drawn seal's rim (PORTAL_DEPTH_RATIO of its size, twice the radius) but within the radius.
    constexpr f32 PAST_THE_RIM = 0.9F * game::PORTAL_RADIUS;
    const core::Vec2 portal = PortalOf(game::ARENA_SCENE);
    for (const core::Vec2 step : { core::Vec2{ .x = BESIDE },
                                   core::Vec2{ .x = -BESIDE },
                                   core::Vec2{ .y = BESIDE },
                                   core::Vec2{ .y = PAST_THE_RIM },
                                   core::Vec2{ .y = -PAST_THE_RIM } }) {
        CAPTURE(step.x);
        CAPTURE(step.y);
        game::Host host(test::TestManifest());
        std::vector<core::Event> events;
        StepInTo(host, portal, step, events);
        CHECK_FALSE(host.Requested().has_value());
    }
}

TEST_CASE("arriving through a portal lands off the next scene's portal") {
    constexpr u64 FIRST_TICKS = 3;
    for (const auto& [scene, next] : PORTAL_LEADS) {
        CAPTURE(game::SceneName(scene));
        game::Host host(test::TestManifest(), scene, PortalData());
        std::vector<core::Event> events;
        StepTo(host, 1, PortalOf(scene), events);
        REQUIRE(host.Requested().has_value());
        host.EnterScene(); // as the logic does after the tick
        REQUIRE(host.Current().key == next);
        const core::Vec2 away = FootOf(host, host.Player()) - PortalOf(next);
        CHECK(std::hypot(away.x, away.y) > game::PORTAL_RADIUS);
        for (u64 tick = 2; tick < 2 + FIRST_TICKS; ++tick) {
            host.Tick(At(tick), {}, events);
        }
        CHECK_FALSE(host.Requested().has_value());
    }
}

// Ticks `host` from tick `first` to `last` under `held` movement, with no actions.
void TickRange(game::Host& host, u64 first, u64 last, core::HeldInput held = {}) {
    std::vector<core::Event> events;
    for (u64 tick = first; tick <= last; ++tick) {
        host.Tick(At(tick), { .actions = {}, .held = held }, events);
    }
}

// Ticks `host` once at `tick` with one action of `kind`.
void TickWith(game::Host& host, u64 tick, core::ActionKind kind, core::HeldInput held = {}) {
    const std::array<core::Action, 1> actions{ { { .kind = kind } } };
    std::vector<core::Event> events;
    host.Tick(At(tick), { .actions = actions, .held = held }, events);
}

// How long a case below holds the pause.
constexpr u64 PAUSED_TICKS = 10;

/// The folder of this suite's case `name`.
struct Folder : test::TempFolder {
    explicit Folder(std::string_view name)
      : TempFolder("host_tests", name) {
    }
};

TEST_CASE("the world clock runs only on the world map and not while the game is paused") {
    constexpr u64 TICKS = 10;
    const core::GameData data = test::SmallData();
    const core::Vec2 start = data.world->StartCentre();
    const Folder folder{ "world_clock" };
    test::Session world(folder.Path(), test::LoneCultivatorSave(data, start), data);
    REQUIRE(world.started);
    world.Burst(TICKS);
    CHECK(world.host.WorldTicks() == TICKS);

    world.Send(core::ActionKind::TogglePause);
    world.Hold(HELD_RIGHT.move);
    world.Burst(TICKS);
    CHECK(world.paused);
    CHECK(world.host.WorldTicks() == TICKS);
    CHECK(SamePoint(FootOf(world.host, world.host.Player()), start)); // the cultivator stands under held movement

    world.Send(core::ActionKind::TogglePause);
    world.Hold({});
    world.Burst(TICKS);
    CHECK_FALSE(world.paused);
    CHECK(world.host.WorldTicks() == 2 * TICKS); // resumed from the toggle's own tick

    game::Host arena(test::TestManifest());
    TickRange(arena, 1, TICKS);
    CHECK(arena.WorldTicks() == 0);
}

/// Cycles `session`'s scenes (F2) through the logic until `scene` runs; REQUIREs it within one lap.
void CycleTo(test::Session& session, core::SceneKey scene) {
    for (std::size_t cycled = 0; cycled < game::Scenes().size() && session.host.Current().key != scene; ++cycled) {
        session.Send(core::ActionKind::CycleScene);
        session.Burst(1);
        REQUIRE(session.Settle());
    }
    REQUIRE(session.host.Current().key == scene);
}

TEST_CASE("the pause holds through a scene change, and the world keeps its clock through other scenes' own calendars") {
    constexpr u64 TICKS = 10;
    const Folder folder{ "other_scenes" };
    test::Session session(folder.Path(), game::WORLD_SCENE);
    session.Burst(TICKS);
    REQUIRE(session.host.WorldTicks() == TICKS);
    session.Send(core::ActionKind::CycleScene);
    session.Burst(1); // asks for the arena
    session.Send(core::ActionKind::TogglePause);
    REQUIRE(session.Settle());
    REQUIRE(session.host.Current().key == game::ARENA_SCENE);
    CHECK(session.paused);
    CHECK(session.host.WorldTicks() == 0); // the arena's own world
    const u64 hash = session.host.StateHash();
    session.Burst(TICKS);
    CHECK(session.host.StateHash() == hash);

    session.Send(core::ActionKind::TogglePause);
    session.Burst(TICKS);
    CHECK_FALSE(session.paused);
    CHECK(session.host.WorldTicks() == 0); // its own clock, which stands still off the map

    CycleTo(session, game::WORLD_SCENE);
    CHECK(session.host.WorldTicks() == TICKS);
    session.Burst(TICKS);
    CHECK(session.host.WorldTicks() == 2 * TICKS);
}

// A host with the small test map that has loaded and entered an empty world save at `clock`: a world clock anywhere in a
// month without ticking the world scene there.
std::unique_ptr<game::Host> WorldAt(const test::SavedClock& clock) {
    auto host = std::make_unique<game::Host>(test::TestManifest(), game::ARENA_SCENE, test::SmallData());
    const std::vector<std::byte> bytes = test::WorldSaveAt(clock);
    core::Reader reader{ bytes };
    REQUIRE(host->Load(reader, 0)); // at tick 0: it holds no flash or seal to date
    host->EnterScene();
    REQUIRE(host->Current().key == game::WORLD_SCENE);
    return host;
}

// What `host` publishes as its calendar.
std::optional<core::CalendarView> CalendarOf(game::Host& host) {
    core::Jobs jobs{ 1 };
    core::Snapshot snapshot;
    host.Publish(snapshot, jobs, std::nullopt);
    return snapshot.calendar;
}

TEST_CASE("a month's last day ends in the month step") {
    const std::unique_ptr<game::Host> world = WorldAt({ .ticks = game::TICKS_PER_MONTH - 1, .months = 0 });
    CHECK_FALSE(world->MonthDue()); // the last day's last tick is still to run
    TickRange(*world, 1, 1);
    CHECK(world->MonthDue());
    CHECK(world->WorldTicks() == game::TICKS_PER_MONTH);
    TickRange(*world, 2, 2);
    CHECK(world->WorldTicks() == game::TICKS_PER_MONTH); // the clock waits for the step

    StepMonthFrozen(*world, 3);
    CHECK(world->Months() == 1);
    CHECK_FALSE(world->MonthDue());
    CHECK(world->WorldTicks() == game::TICKS_PER_MONTH);
    TickRange(*world, 3, 3);
    CHECK(world->WorldTicks() == game::TICKS_PER_MONTH + 1); // and runs again
}

TEST_CASE("a month due when the cultivator leaves the world map waits there for its return") {
    const std::unique_ptr<game::Host> world = WorldAt({ .ticks = game::TICKS_PER_MONTH - 1, .months = 0 });
    TickRange(*world, 1, 1);
    REQUIRE(world->MonthDue());
    TickWith(*world, 2, core::ActionKind::CycleScene);
    world->EnterScene();
    REQUIRE(world->Current().key != game::WORLD_SCENE);
    CHECK_FALSE(world->MonthDue()); // the scene it entered has no month waiting

    const std::size_t scenes = game::Scenes().size(); // one lap of the cycle reaches the world map
    u64 tick = 3;
    for (std::size_t cycled = 0; cycled < scenes && world->Current().key != game::WORLD_SCENE; ++cycled) {
        TickWith(*world, tick++, core::ActionKind::CycleScene);
        world->EnterScene();
    }
    REQUIRE(world->Current().key == game::WORLD_SCENE);
    CHECK(world->MonthDue());    // back on the map, the step is still owed
    CHECK(world->Months() == 0); // the game world's count, unchanged while away
}

TEST_CASE("M moves the clock to the next month's first tick") {
    constexpr u64 CLOCK = 1'000;
    const std::unique_ptr<game::Host> world = WorldAt({ .ticks = CLOCK, .months = 0 });
    StepMonthFrozen(*world, 1);
    CHECK(world->WorldTicks() == game::TICKS_PER_MONTH);
    CHECK(world->Months() == 1);
    CHECK_FALSE(world->MonthDue());

    // Off the map the clock still moves with the steps, so the calendar keeps up with them.
    game::Host arena(test::TestManifest());
    StepMonthFrozen(arena, 1);
    CHECK(arena.WorldTicks() == game::TICKS_PER_MONTH);
    CHECK(arena.Months() == 1);
}

TEST_CASE("M while the game is paused is dropped: the clock, the months and the cultivator on its route hold") {
    constexpr u64 MONTH = game::TICKS_PER_MONTH;
    constexpr u64 BEFORE_MONTH = 40;
    constexpr u64 BURST = 3;
    constexpr core::Vec2 EAST{ .x = 4.0F, .y = 0.0F }; // in tiles from the start city's
    const core::GameData data = test::SmallData();
    const core::Vec2 start = data.world->StartCentre();
    const Folder folder{ "paused_month" };
    test::Session session(folder.Path(), test::LoneCultivatorSave(data, start, { .ticks = MONTH - BEFORE_MONTH }), data);
    REQUIRE(session.started);
    session.WalkTo(start + (EAST * data.world->TileSize()));
    session.Burst(1);
    REQUIRE(session.host.PlayerRoute().has_value());
    session.Send(core::ActionKind::TogglePause);
    session.Burst(1);
    REQUIRE(session.paused);
    const u64 clock = session.host.WorldTicks();
    const game::Body body = test::BodyOf(session.host, session.host.Player());

    session.Send(core::ActionKind::AdvanceCalendar);
    session.Burst(BURST);
    CHECK(session.paused);
    CHECK(session.host.WorldTicks() == clock);
    CHECK(session.host.Months() == 0);
    CHECK(SamePoint(test::BodyOf(session.host, session.host.Player()).current, body.current));
    CHECK(session.host.PlayerRoute().has_value());

    // Resumed, the same press runs the step.
    session.Send(core::ActionKind::TogglePause);
    session.Send(core::ActionKind::AdvanceCalendar);
    session.Burst(BURST); // ends at the request
    session.Burst(BURST); // the month step
    CHECK_FALSE(session.paused);
    CHECK(session.host.Months() == 1);
    CHECK(session.host.WorldTicks() == MONTH); // an early step moves the clock to the next month's first tick
}

TEST_CASE("the calendar view shows the month and the day") {
    constexpr u64 MONTH = game::TICKS_PER_MONTH;
    constexpr u64 DAY = game::TICKS_PER_DAY;
    constexpr u32 ELEVENTH = 11;
    constexpr u32 LAST_DAY = game::DAYS_PER_MONTH - 1;
    constexpr u64 INTO_DAY = 5;
    const auto calendarAt = [](u64 ticks, u64 months) { return CalendarOf(*WorldAt({ .ticks = ticks, .months = months })); };
    CHECK(calendarAt(0, 0) == core::CalendarView{ .month = 0, .day = 0 });                // the first tick
    CHECK(calendarAt(DAY - 1, 0) == core::CalendarView{ .month = 0, .day = 0 });          // a day's last
    CHECK(calendarAt(DAY, 0) == core::CalendarView{ .month = 0, .day = 1 });              // the next day's first
    CHECK(calendarAt(MONTH - 1, 0) == core::CalendarView{ .month = 0, .day = LAST_DAY }); // a month's last
    CHECK(calendarAt(MONTH, 0) == core::CalendarView{ .month = 1, .day = 0 });            // its step due
    constexpr u64 MID_MONTH = (MONTH * 2) + (DAY * ELEVENTH) + INTO_DAY; // two months on, five ticks into the 11th day
    CHECK(calendarAt(MID_MONTH, 2) == core::CalendarView{ .month = 2, .day = ELEVENTH });

    // Paused through the logic, the snapshot says so beside the calendar, which holds the date.
    const core::GameData data = test::SmallData();
    const Folder folder{ "paused_calendar" };
    test::Session paused(folder.Path(), test::WorldSaveAt({ .ticks = MID_MONTH, .months = 2 }, &data), data);
    REQUIRE(paused.started);
    paused.Send(core::ActionKind::TogglePause);
    paused.Burst(DAY);
    CHECK(paused.paused);
    CHECK(CalendarOf(paused.host) == core::CalendarView{ .month = 2, .day = ELEVENTH });

    game::Host arena(test::TestManifest());
    CHECK_FALSE(CalendarOf(arena).has_value());
}

TEST_CASE("the calendar ends at its last month's first tick, and a save of it loads") {
    constexpr u64 CALENDAR_END = game::LAST_MONTH * game::TICKS_PER_MONTH;
    const std::unique_ptr<game::Host> world = WorldAt({ .ticks = CALENDAR_END - 1, .months = game::LAST_MONTH - 1 });
    TickRange(*world, 1, 1);
    CHECK(world->MonthDue());
    StepMonthFrozen(*world, 2);
    CHECK(world->Months() == game::LAST_MONTH);
    CHECK_FALSE(world->MonthDue());
    TickRange(*world, 2, 2);
    CHECK(world->WorldTicks() == CALENDAR_END); // the clock stands still rather than wrap
    StepMonthFrozen(*world, 3);
    CHECK(world->Months() == game::LAST_MONTH); // M no longer counts
    CHECK(world->WorldTicks() == CALENDAR_END);

    std::vector<std::byte> bytes;
    core::Writer writer{ bytes };
    world->Save(writer);
    game::Host loaded(test::TestManifest(), game::ARENA_SCENE, test::SmallData());
    core::Reader reader{ bytes };
    CHECK(loaded.Load(reader, 0));
}

// The world clock the hand-built travelling worlds below are saved at, early in the first month.
constexpr u64 TRAVEL_CLOCK = 1'000;
// The state seed of those worlds, which names their travellers.
constexpr u64 TRAVEL_SEED = 11;
// Their visits' stays, in days, and the seed the stays' day points are drawn from.
constexpr u32 TRAVEL_STAY_DAYS = 2;
constexpr u32 TRAVEL_STAY_SEED = 0x7e57;
// How far into its first step a traveller just setting out has walked.
constexpr i64 JUST_LEFT = 30;
// Half the side of a view round the first city's tile: it holds a traveller just setting out from it, not one in the next
// city.
constexpr f32 NEAR_HOME = 250.0F;

/// `map`'s first two cities, the walk from the first's tile to the second's, and how long the walk out and a
/// whole visit take.
struct Road {
    u16 from = core::NO_PLACE;
    u16 to = core::NO_PLACE;
    std::vector<u32> tiles;
    std::vector<u32> arrive; // the ticks from setting out to reach each tile's centre on the way out
    i64 outTicks = 0;
    i64 visitTicks = 0;
};

Road FirstRoad(const core::WorldMap& map) {
    Road road;
    std::vector<u16> cities;
    for (std::size_t index = 0; index < map.Places().size() && cities.size() < 2; ++index) {
        if (map.Places()[index].kind == core::PlaceKind::City) {
            cities.push_back(static_cast<u16>(index));
        }
    }
    REQUIRE(cities.size() == 2);
    road.from = cities[0];
    road.to = cities[1];
    road.tiles = core::FindRoute(
        map, core::WALKING, map.TileIndex(map.Places()[road.from].tile), map.TileIndex(map.Places()[road.to].tile)
    );
    REQUIRE(road.tiles.size() >= 3);
    const core::Journey probe = test::MadeVisit(
        map, road.tiles, core::WALKING, core::StableId{ 1 }, road.from, road.to, 0, TRAVEL_STAY_DAYS, TRAVEL_STAY_SEED
    );
    road.arrive = probe.parts.front().leg.arrive;
    road.outTicks = core::EndTick(probe.parts.front().leg);
    road.visitTicks = core::EndTick(probe);
    return road;
}

/// One visit along the first road: when it leaves, and how many travel together.
struct Departure {
    i64 tick = 0;
    u32 members = 1;
    /// The tiles it walks out by, from the road's first city's tile to its second's; the road's when none.
    std::optional<std::vector<u32>> route = std::nullopt;
};

/// A world on the small test map and the shipped names, loaded from a save at TRAVEL_CLOCK, the journeys it holds and its
/// player, if any.
struct TravelWorld {
    std::unique_ptr<game::Host> host;
    std::vector<core::Journey> journeys;
    std::shared_ptr<const core::WorldMap> map;
    core::StableId player{};
};

/// A cultivator of `data` for the player, standing at `foot` in `state`'s active domain.
core::StableId AddCultivator(core::State& state, const core::GameData& data, core::Vec2 foot) {
    const auto [stableId, entity] = state.Create(game::ACTIVE, core::IdRange::Scene);
    core::Registry& entities = state[game::ACTIVE].Entities();
    entities.emplace<game::Body>(entity, foot, foot);
    entities.emplace<game::Look>(entity, game::Look{ .sprite = data.cultivator.sprite, .shadow = true });
    entities.emplace<game::Creature>(entity, game::CreatureKind::Cultivator);
    entities.emplace<game::Health>(entity, data.cultivator.health, data.cultivator.health);
    entities.emplace<game::Caster>(entity, data.abilities.qiStart);
    return stableId;
}

/// A world save as TravelSaveOf() writes it, with the game data it is for and what it holds.
struct TravelSave {
    std::vector<std::byte> bytes;
    core::GameData data;
    std::vector<core::Journey> journeys;
    std::shared_ptr<const core::WorldMap> map;
    core::StableId player{};
};

/// A world save at `clock`, with the months it has passed, holding one visit along FirstRoad() per departure, its members
/// world NPCs at home in the road's first city, and, with `player`, the player's cultivator on that city's tile centre:
/// nothing else lives there. A `walkSpeed` replaces the cultivator's in the game data, and a `map` the small map.
TravelSave TravelSaveOf(
    std::span<const Departure> departures,
    bool player = false,
    u64 clock = TRAVEL_CLOCK,
    std::optional<f32> walkSpeed = std::nullopt,
    std::shared_ptr<const core::WorldMap> map = nullptr
) {
    TravelSave world;
    // The shipped names, so a party's two members are named apart.
    core::GameData data = test::SmallData();
    if (walkSpeed) {
        data.cultivator.walkSpeed = *walkSpeed;
    }
    if (map) {
        data.world = std::move(map);
    }
    data.names = test::ShippedNames();
    world.map = data.world;
    const Road road = FirstRoad(*world.map);
    core::State state{ game::DOMAINS, TRAVEL_SEED };
    if (player) {
        world.player = AddCultivator(state, data, world.map->TileCentre(road.tiles.front()));
    }
    game::Travel travel;
    for (const Departure& departure : departures) {
        std::vector<core::StableId> members;
        for (u32 member = 0; member < departure.members; ++member) {
            const core::StableId npc = game::SpawnNpc(state, road.tiles.front(), road.from);
            state[game::WORLD].Entities().get<game::Npc>(state[game::WORLD].Find(npc)).action = game::Action::Travel;
            members.push_back(npc);
        }
        core::Journey journey = test::MadeVisit(
            *world.map,
            departure.route.value_or(road.tiles),
            core::WALKING,
            members.front(),
            road.from,
            road.to,
            departure.tick,
            TRAVEL_STAY_DAYS,
            TRAVEL_STAY_SEED
        );
        journey.members = members;
        travel.Start(journey);
        world.journeys.push_back(std::move(journey));
    }
    world.bytes = test::ArenaSave(
        state,
        world.player,
        std::nullopt,
        std::nullopt,
        std::nullopt,
        game::WORLD_SCENE,
        game::WORLD_VERSION,
        game::ACTIVE_VERSION,
        { .ticks = clock, .months = clock / game::TICKS_PER_MONTH },
        travel,
        std::nullopt,
        game::Relationships{},
        {},
        &data
    );
    world.data = std::move(data);
    return world;
}

/// A host that has loaded and entered TravelSaveOf()'s save for the same arguments. Without a player the debug sight is
/// on, as no one else sees the travellers.
TravelWorld TravelWorldOf(
    std::span<const Departure> departures,
    bool player = false,
    u64 clock = TRAVEL_CLOCK,
    std::optional<f32> walkSpeed = std::nullopt,
    std::shared_ptr<const core::WorldMap> map = nullptr
) {
    TravelSave save = TravelSaveOf(departures, player, clock, walkSpeed, std::move(map));
    TravelWorld world{ .host = std::make_unique<game::Host>(test::TestManifest(), game::ARENA_SCENE, save.data),
                       .journeys = std::move(save.journeys),
                       .map = save.map,
                       .player = save.player };
    core::Reader reader{ save.bytes };
    REQUIRE(world.host->Load(reader, 0));
    world.host->EnterScene();
    world.host->SetDebugSight(!player);
    return world;
}

/// A view `half` either way of the first road's first city's tile centre.
core::Rect NearHome(const core::WorldMap& map, f32 half = NEAR_HOME) {
    const core::Vec2 home = map.TileCentre(FirstRoad(map).tiles.front());
    return { .min = home - core::Vec2{ .x = half, .y = half }, .max = home + core::Vec2{ .x = half, .y = half } };
}

/// The label `snapshot` publishes for `entity`; REQUIREs one.
core::TextItem LabelOf(const core::Snapshot& snapshot, core::StableId entity) {
    const auto found = std::ranges::find(snapshot.texts, entity, &core::TextItem::entity);
    REQUIRE(found != snapshot.texts.end());
    return *found;
}

/// Whether `snapshot` draws `entity`, or labels it.
bool Shows(const core::Snapshot& snapshot, core::StableId entity) {
    return std::ranges::contains(snapshot.ids, entity) ||
           std::ranges::contains(snapshot.texts, entity, &core::TextItem::entity);
}

/// The instance drawing `entity` in `snapshot`; REQUIREs one.
core::Instance InstanceOf(const core::Snapshot& snapshot, core::StableId entity) {
    const auto found = std::ranges::find(snapshot.ids, entity);
    REQUIRE(found != snapshot.ids.end());
    return snapshot.instances.at(static_cast<std::size_t>(found - snapshot.ids.begin()));
}

/// Whether two instances have the same bytes.
bool SameInstance(const core::Instance& lhs, const core::Instance& rhs) {
    return std::ranges::equal(std::as_bytes(std::span{ &lhs, 1 }), std::as_bytes(std::span{ &rhs, 1 }));
}

/// Whether two points have the same bits.
TEST_CASE("travellers in view are drawn and labelled with their names") {
    const std::array<Departure, 1> departures{ { { .tick = static_cast<i64>(TRAVEL_CLOCK) - JUST_LEFT, .members = 2 } } };
    const TravelWorld world = TravelWorldOf(departures);
    const std::shared_ptr<const core::Manifest> manifest = test::TestManifest();
    const core::Snapshot snapshot = PublishedSnapshot(*world.host, NearHome(*world.map));
    const std::shared_ptr<const core::Names> names = test::ShippedNames();
    const core::Journey& journey = world.journeys.front();
    const f32 height = static_cast<f32>(manifest->Sprite(SpriteId::Villager).footY);
    const core::Vec2 head{ .x = 0.0F, .y = -height };
    // Both members of the party, the second beside the first.
    for (std::size_t member = 0; member < journey.members.size(); ++member) {
        CAPTURE(member);
        const core::StableId traveller = journey.members[member];
        const core::Vec2 foot = core::Where(*world.map, journey, static_cast<i64>(TRAVEL_CLOCK), member);
        const core::Instance expected = core::MakeInstance(
            *manifest, { .sprite = SpriteId::Villager, .previous = foot, .current = foot, .flags = core::INSTANCE_SIGHT_FADE }
        );
        CHECK(SameInstance(InstanceOf(snapshot, traveller), expected));
        const core::Instance shadow = core::MakeInstance(
            *manifest, { .sprite = SpriteId::Shadow, .previous = foot, .current = foot, .flags = core::INSTANCE_SIGHT_FADE }
        );
        CHECK(std::ranges::any_of(snapshot.instances, [&](const core::Instance& drawn) {
            return SameInstance(drawn, shadow);
        }));
        const core::TextItem label = LabelOf(snapshot, traveller);
        const core::NpcName name = core::NameOf(*names, TRAVEL_SEED, traveller);
        CHECK(label.kind == core::TextKind::Label);
        CHECK(label.npcName == std::optional{ name });
        CHECK(label.nameKey == core::NameKey(name));
        CHECK(label.priority == core::LabelPriority::Named);
        CHECK(SamePoint(label.current, foot + head));
        CHECK(SamePoint(label.previous, foot + head));
        CHECK(SamePoint(label.offset, game::LABEL_OFFSET));
        CHECK(label.height == height);
    }
    CHECK(core::NameOf(*names, TRAVEL_SEED, journey.members[0]) != core::NameOf(*names, TRAVEL_SEED, journey.members[1]));
}

TEST_CASE("travellers outside the view are not published") {
    const Road road = FirstRoad(*test::SmallWorld());
    const auto clock = static_cast<i64>(TRAVEL_CLOCK);
    const std::array<Departure, 2> departures{ {
        { .tick = clock - JUST_LEFT },                                                   // by its home
        { .tick = clock - road.outTicks - (static_cast<i64>(game::TICKS_PER_DAY) / 2) }, // half a day into its stay
    } };
    const TravelWorld world = TravelWorldOf(departures);
    const core::Rect view = NearHome(*world.map);
    const core::Vec2 away = core::Where(*world.map, world.journeys[1], clock);
    REQUIRE_FALSE(core::Contains(view, away));
    const core::Snapshot snapshot = PublishedSnapshot(*world.host, view);
    CHECK(Shows(snapshot, world.journeys[0].members.front()));
    CHECK_FALSE(Shows(snapshot, world.journeys[1].members.front()));
}

TEST_CASE("a traveller still at home or home again isn't drawn") {
    const Road road = FirstRoad(*test::SmallWorld());
    const auto clock = static_cast<i64>(TRAVEL_CLOCK);
    constexpr i64 SOON = 100;
    const std::array<Departure, 4> departures{ {
        { .tick = clock - JUST_LEFT },       // under way, to show the others aren't culled for their place
        { .tick = clock + SOON },            // yet to leave
        { .tick = clock },                   // leaving on this very tick
        { .tick = clock - road.visitTicks }, // home on this very tick
    } };
    const TravelWorld world = TravelWorldOf(departures);
    const core::Snapshot snapshot = PublishedSnapshot(*world.host, NearHome(*world.map));
    CHECK(Shows(snapshot, world.journeys[0].members.front()));
    CHECK_FALSE(Shows(snapshot, world.journeys[1].members.front()));
    CHECK(Shows(snapshot, world.journeys[2].members.front()));
    CHECK_FALSE(Shows(snapshot, world.journeys[3].members.front()));
}

TEST_CASE("a selected traveller's label outranks a place's") {
    const std::array<Departure, 1> departures{ { { .tick = static_cast<i64>(TRAVEL_CLOCK) - JUST_LEFT, .members = 2 } } };
    const TravelWorld world = TravelWorldOf(departures);
    const core::StableId chosen = world.journeys.front().members[0];
    const core::StableId other = world.journeys.front().members[1];
    const std::array<core::Action, 1> select{ { { .kind = core::ActionKind::Select, .target = chosen } } };
    std::vector<core::Event> events;
    world.host->Tick(At(1), { .actions = select, .held = {} }, events);
    REQUIRE(world.host->Selected() == chosen);
    world.host->Explore(NearHome(*world.map)); // a place is named only once explored
    const core::Snapshot snapshot = PublishedSnapshot(*world.host, NearHome(*world.map));
    const auto place = std::ranges::find(snapshot.texts, core::TextKind::Place, &core::TextItem::kind);
    REQUIRE(place != snapshot.texts.end());
    CHECK(LabelOf(snapshot, chosen).priority == core::LabelPriority::Selected);
    CHECK(LabelOf(snapshot, chosen).priority > place->priority);
    CHECK(LabelOf(snapshot, other).priority == core::LabelPriority::Named);
    const auto drawn = static_cast<u32>(std::ranges::find(snapshot.ids, chosen) - snapshot.ids.begin());
    CHECK(snapshot.selected == std::optional{ drawn }); // outlined
}

TEST_CASE("the cultivator draws over a traveller standing where it stands") {
    // One setting out on this tick from the city's tile centre, where the cultivator stands, and one a step on its way.
    const auto clock = static_cast<i64>(TRAVEL_CLOCK);
    const std::array<Departure, 2> departures{ { { .tick = clock }, { .tick = clock - JUST_LEFT } } };
    const TravelWorld world = TravelWorldOf(departures, true);
    const core::Snapshot snapshot = PublishedSnapshot(*world.host, NearHome(*world.map));
    const auto indexOf = [&snapshot](core::StableId entity) {
        const auto found = std::ranges::find(snapshot.ids, entity);
        REQUIRE(found != snapshot.ids.end());
        return found - snapshot.ids.begin();
    };
    const core::Vec2 foot = core::Where(*world.map, world.journeys[0], clock);
    REQUIRE(SamePoint(foot, world.map->TileCentre(FirstRoad(*world.map).tiles.front())));
    CHECK(indexOf(world.player) > indexOf(world.journeys[0].members.front()));
    CHECK(indexOf(world.player) > indexOf(world.journeys[1].members.front()));
}

TEST_CASE("travellers stand still while the game is paused") {
    const std::array<Departure, 1> departures{ { { .tick = static_cast<i64>(TRAVEL_CLOCK) - JUST_LEFT } } };
    const TravelSave save = TravelSaveOf(departures);
    const core::StableId traveller = save.journeys.front().members.front();
    const Folder folder{ "travellers_paused" };
    test::Session session(folder.Path(), save.bytes, save.data);
    REQUIRE(session.started);
    session.keepSnapshot = true;
    session.ShowView(NearHome(*save.map), nullptr, true); // the debug sight: no one else sees the travellers

    // Running, a tick takes it from where the clock was to where it is.
    session.Burst(1);
    const core::Snapshot running = session.snapshot;
    const core::Vec2 from = core::Where(*save.map, save.journeys.front(), static_cast<i64>(TRAVEL_CLOCK));
    const core::Vec2 onward = core::Where(*save.map, save.journeys.front(), static_cast<i64>(TRAVEL_CLOCK) + 1);
    REQUIRE_FALSE(SamePoint(from, onward));
    const std::shared_ptr<const core::Manifest> manifest = test::TestManifest();
    CHECK(SameInstance(
        InstanceOf(running, traveller),
        core::MakeInstance(
            *manifest, { .sprite = SpriteId::Villager, .previous = from, .current = onward, .flags = core::INSTANCE_SIGHT_FADE }
        )
    ));

    // Paused, the paused ticks move it nowhere.
    session.Send(core::ActionKind::TogglePause);
    session.Burst(PAUSED_TICKS);
    REQUIRE(session.paused);
    CHECK(SameInstance(InstanceOf(session.snapshot, traveller), InstanceOf(running, traveller)));
    const core::TextItem label = LabelOf(session.snapshot, traveller);
    const core::TextItem ran = LabelOf(running, traveller);
    CHECK(SamePoint(label.previous, ran.previous));
    CHECK(SamePoint(label.current, ran.current));
}

TEST_CASE("a month step asked for early stands travellers where the new clock puts them, with no streak") {
    const auto nextMonth = static_cast<i64>(game::TICKS_PER_MONTH);
    const std::array<Departure, 1> departures{ { { .tick = nextMonth - JUST_LEFT } } };
    const TravelWorld world = TravelWorldOf(departures);
    const core::StableId traveller = world.journeys.front().members.front();
    TickRange(*world.host, 1, 1);
    StepMonthFrozen(*world.host, 2);
    REQUIRE(world.host->WorldTicks() == game::TICKS_PER_MONTH);
    const core::Vec2 foot = core::Where(*world.map, world.journeys.front(), nextMonth);
    const core::Instance expected = core::MakeInstance(
        *test::TestManifest(),
        { .sprite = SpriteId::Villager, .previous = foot, .current = foot, .flags = core::INSTANCE_SIGHT_FADE }
    );
    CHECK(SameInstance(InstanceOf(PublishedSnapshot(*world.host, NearHome(*world.map)), traveller), expected));
}

/// The villager's walk: its 8 frames, each shown for 12 world units walked; `reversed` steps through them backwards, so the
/// frame any distance picks differs from the forward order's.
std::shared_ptr<const core::Animations> VillagerWalks(bool reversed = false) {
    constexpr f32 STRIDE = 12.0F;
    std::vector<SpriteId> frames{ SpriteId::VillagerWalk0, SpriteId::VillagerWalk1, SpriteId::VillagerWalk2,
                                  SpriteId::VillagerWalk3, SpriteId::VillagerWalk4, SpriteId::VillagerWalk5,
                                  SpriteId::VillagerWalk6, SpriteId::VillagerWalk7 };
    if (reversed) {
        std::ranges::reverse(frames);
    }
    core::Animations animations;
    animations.walks.push_back({ .standing = SpriteId::Villager, .frames = std::move(frames), .stride = STRIDE });
    return std::make_shared<const core::Animations>(std::move(animations));
}

/// Whether `instance` is drawn mirrored: its width is negative.
bool Mirrored(const core::Instance& instance) {
    constexpr u32 WIDTH_MASK = 0xFFFFU;
    return core::UnpackHalf(static_cast<u16>(instance.size & WIDTH_MASK)) < 0.0F;
}

/// How many of `snapshot`'s instances draw a villager's walk frame, and how many of those are mirrored.
std::pair<u32, u32> WalkFrames(const core::Snapshot& snapshot) {
    constexpr u32 PAGE_MASK = 0xFFFFU;
    const std::shared_ptr<const core::Manifest> manifest = test::TestManifest();
    const std::shared_ptr<const core::Animations> walks = VillagerWalks();
    const core::WalkClip* const clip = walks->WalkOf(SpriteId::Villager);
    REQUIRE(clip != nullptr);
    // Each frame's region and page, as Draws() tells a sprite.
    std::vector<std::pair<u32, u32>> frames;
    for (const SpriteId frame : clip->frames) {
        const core::Instance drawn = core::MakeInstance(*manifest, { .sprite = frame });
        frames.emplace_back(drawn.regionMin, drawn.layerFlags & PAGE_MASK);
    }
    u32 walking = 0;
    u32 mirrored = 0;
    for (const core::Instance& instance : snapshot.instances) {
        if (std::ranges::contains(frames, std::pair{ instance.regionMin, instance.layerFlags & PAGE_MASK })) {
            ++walking;
            mirrored += Mirrored(instance) ? 1U : 0U;
        }
    }
    return { walking, mirrored };
}

/// A visit along the first road whose clock, TRAVEL_CLOCK, finds its traveller a little way into its way home: walking
/// west, near its home city.
i64 HomewardDeparture() {
    const Road road = FirstRoad(*test::SmallWorld());
    return static_cast<i64>(TRAVEL_CLOCK) - (road.visitTicks - JUST_LEFT);
}

/// What `world`'s one journey's member `member` is drawn as, ticked from TRAVEL_CLOCK to the tick after it: `sprite`,
/// `widthScale` wide, on the road it walks by `roads`, the world's map's road curves.
core::Instance TravellerDrawn(
    const TravelWorld& world,
    const core::RoadCurveIndex& roads,
    std::size_t member,
    SpriteId sprite,
    f32 widthScale
) {
    const auto clock = static_cast<i64>(TRAVEL_CLOCK);
    const core::Journey& journey = world.journeys.front();
    return core::MakeInstance(
        *test::TestManifest(),
        { .sprite = sprite,
          .previous = core::DrawnWhere(*world.map, roads, journey, clock, member),
          .current = core::DrawnWhere(*world.map, roads, journey, clock + 1, member),
          .widthScale = widthScale,
          .flags = core::INSTANCE_SIGHT_FADE }
    );
}

TEST_CASE("a traveller draws the walk frame its distance picks, facing its way") {
    const auto clock = static_cast<i64>(TRAVEL_CLOCK);
    const std::shared_ptr<const core::Animations> walks = VillagerWalks();
    const core::WalkClip* const clip = walks->WalkOf(SpriteId::Villager);
    REQUIRE(clip != nullptr);

    // Eastward, setting out: a party of two, both members stepping alike.
    const std::array<Departure, 1> out{ { { .tick = clock - JUST_LEFT, .members = 2 } } };
    const TravelWorld east = TravelWorldOf(out);
    east.host->SetAnimations(walks);
    TickRange(*east.host, 1, 1);
    const core::Walked eastward = core::WalkedAt(*east.map, east.journeys.front(), clock + 1);
    REQUIRE(eastward.moving);
    REQUIRE_FALSE(eastward.facesLeft);
    const SpriteId eastFrame = core::PoseSprite(clip, SpriteId::Villager, eastward.distance, eastward.moving);
    CHECK(eastFrame != SpriteId::Villager);
    const core::Snapshot eastSnapshot = PublishedSnapshot(*east.host, NearHome(*east.map));
    const core::RoadCurveIndex eastRoads{ *east.map };
    for (std::size_t member = 0; member < east.journeys.front().members.size(); ++member) {
        CAPTURE(member);
        const core::Instance drawn = InstanceOf(eastSnapshot, east.journeys.front().members[member]);
        CHECK(SameInstance(drawn, TravellerDrawn(east, eastRoads, member, eastFrame, 1.0F)));
        CHECK_FALSE(Mirrored(drawn));
    }

    // Westward, nearly home: mirrored, its shadow not.
    const std::array<Departure, 1> home{ { { .tick = HomewardDeparture() } } };
    const TravelWorld west = TravelWorldOf(home);
    west.host->SetAnimations(walks);
    TickRange(*west.host, 1, 1);
    const core::Walked westward = core::WalkedAt(*west.map, west.journeys.front(), clock + 1);
    REQUIRE(westward.moving);
    REQUIRE(westward.facesLeft);
    const SpriteId westFrame = core::PoseSprite(clip, SpriteId::Villager, westward.distance, westward.moving);
    CHECK(westFrame != SpriteId::Villager);
    const core::Snapshot westSnapshot = PublishedSnapshot(*west.host, NearHome(*west.map));
    const core::RoadCurveIndex westRoads{ *west.map };
    const core::Instance drawn = InstanceOf(westSnapshot, west.journeys.front().members.front());
    CHECK(SameInstance(drawn, TravellerDrawn(west, westRoads, 0, westFrame, -1.0F)));
    CHECK(Mirrored(drawn));
    const core::Instance shadow = TravellerDrawn(west, westRoads, 0, SpriteId::Shadow, 1.0F);
    CHECK(std::ranges::any_of(westSnapshot.instances, [&](const core::Instance& instance) {
        return SameInstance(instance, shadow);
    }));
}

TEST_CASE("a traveller with no clip draws as before") {
    // Walking west, which would mirror it if it had a clip.
    const std::array<Departure, 1> home{ { { .tick = HomewardDeparture() } } };
    const TravelWorld world = TravelWorldOf(home);
    const core::StableId traveller = world.journeys.front().members.front();
    TickRange(*world.host, 1, 1);
    REQUIRE(core::WalkedAt(*world.map, world.journeys.front(), static_cast<i64>(TRAVEL_CLOCK) + 1).facesLeft);
    const core::RoadCurveIndex roads{ *world.map };
    const core::Instance standing = TravellerDrawn(world, roads, 0, SpriteId::Villager, 1.0F);

    // No table set.
    CHECK(SameInstance(InstanceOf(PublishedSnapshot(*world.host, NearHome(*world.map)), traveller), standing));
    // An empty table.
    world.host->SetAnimations(std::make_shared<const core::Animations>());
    CHECK(SameInstance(InstanceOf(PublishedSnapshot(*world.host, NearHome(*world.map)), traveller), standing));
    // No table again.
    world.host->SetAnimations(nullptr);
    CHECK(SameInstance(InstanceOf(PublishedSnapshot(*world.host, NearHome(*world.map)), traveller), standing));
}

TEST_CASE("a swapped table changes the next publish") {
    const auto clock = static_cast<i64>(TRAVEL_CLOCK);
    const std::array<Departure, 1> out{ { { .tick = clock - JUST_LEFT } } };
    const TravelWorld world = TravelWorldOf(out);
    const core::StableId traveller = world.journeys.front().members.front();
    TickRange(*world.host, 1, 1);
    const core::Walked walked = core::WalkedAt(*world.map, world.journeys.front(), clock + 1);
    REQUIRE(walked.moving);
    const core::RoadCurveIndex roads{ *world.map };
    const auto drawnWith = [&](const std::shared_ptr<const core::Animations>& animations) {
        world.host->SetAnimations(animations);
        return InstanceOf(PublishedSnapshot(*world.host, NearHome(*world.map)), traveller);
    };

    const std::shared_ptr<const core::Animations> forward = VillagerWalks();
    const SpriteId forwardFrame =
        core::PoseSprite(forward->WalkOf(SpriteId::Villager), SpriteId::Villager, walked.distance, walked.moving);
    CHECK(SameInstance(drawnWith(forward), TravellerDrawn(world, roads, 0, forwardFrame, 1.0F)));

    const std::shared_ptr<const core::Animations> backward = VillagerWalks(true);
    const SpriteId backwardFrame =
        core::PoseSprite(backward->WalkOf(SpriteId::Villager), SpriteId::Villager, walked.distance, walked.moving);
    REQUIRE(backwardFrame != forwardFrame);
    CHECK(SameInstance(drawnWith(backward), TravellerDrawn(world, roads, 0, backwardFrame, 1.0F)));

    // An entry removed: the villager stands.
    CHECK(SameInstance(
        drawnWith(std::make_shared<const core::Animations>()), TravellerDrawn(world, roads, 0, SpriteId::Villager, 1.0F)
    ));
}

TEST_CASE("travellers' frames are alike on 1 and 4 workers and after a load") {
    constexpr u32 MANY_WORKERS = 4;
    // Two days into the first month, when that month's first visits are under way.
    constexpr u64 SAVED_AT = 2 * game::TICKS_PER_DAY;
    const core::GameData data = test::ShippedData();
    const std::shared_ptr<const core::Animations> walks = VillagerWalks();
    const core::Rect whole{ .min = {},
                            .max = { .x = static_cast<f32>(data.world->Columns()) * data.world->TileSize(),
                                     .y = static_cast<f32>(data.world->Rows()) * data.world->TileSize() } };
    const auto published = [&](game::Host& host, u32 workers) {
        host.SetDebugSight(true);
        host.SetAnimations(walks);
        core::Jobs jobs{ workers };
        core::Snapshot snapshot;
        host.Publish(snapshot, jobs, whole);
        return snapshot;
    };
    const auto same = [](const core::Snapshot& lhs, const core::Snapshot& rhs) {
        return std::ranges::equal(std::as_bytes(std::span{ lhs.instances }), std::as_bytes(std::span{ rhs.instances })) &&
               lhs.ids == rhs.ids;
    };
    game::Host host(test::TestManifest(), game::WORLD_SCENE, data);
    StepMonthFrozen(host, 1);
    TickRange(host, 2, SAVED_AT);

    const core::Snapshot one = published(host, 1);
    const auto [walking, mirrored] = WalkFrames(one);
    REQUIRE(mirrored > 0);           // some walk west
    REQUIRE(walking - mirrored > 0); // and some east
    CHECK(same(one, published(host, MANY_WORKERS)));

    std::vector<std::byte> bytes;
    core::Writer writer{ bytes };
    host.Save(writer);
    game::Host loaded(test::TestManifest(), game::ARENA_SCENE, data);
    core::Reader reader{ bytes };
    REQUIRE(loaded.Load(reader, SAVED_AT));
    loaded.EnterScene();
    TickRange(host, SAVED_AT + 1, SAVED_AT + 1);
    TickRange(loaded, SAVED_AT + 1, SAVED_AT + 1);
    const core::Snapshot carried = published(host, 1);
    REQUIRE(WalkFrames(carried).first > 0);
    CHECK(same(carried, published(loaded, 1)));
}

TEST_CASE("walking changes no hash") {
    constexpr u64 TICKS = 30;
    const std::array<Departure, 1> out{ { { .tick = static_cast<i64>(TRAVEL_CLOCK) - JUST_LEFT, .members = 2 } } };
    const TravelWorld standing = TravelWorldOf(out);
    const TravelWorld walking = TravelWorldOf(out);
    const core::StableId traveller = walking.journeys.front().members.front();
    walking.host->SetAnimations(VillagerWalks());
    CHECK(walking.host->StateHash() == standing.host->StateHash());
    CHECK(walking.host->WorldHash() == standing.host->WorldHash());

    for (u64 tick = 1; tick <= TICKS; ++tick) {
        TickRange(*standing.host, tick, tick);
        TickRange(*walking.host, tick, tick);
        const core::Snapshot stood = PublishedSnapshot(*standing.host, NearHome(*standing.map));
        const core::Snapshot walked = PublishedSnapshot(*walking.host, NearHome(*walking.map));
        REQUIRE_FALSE(SameInstance(InstanceOf(stood, traveller), InstanceOf(walked, traveller)));
    }
    CHECK(walking.host->StateHash() == standing.host->StateHash());
    CHECK(walking.host->WorldHash() == standing.host->WorldHash());
}

TEST_CASE("a paused game draws the same frames") {
    const std::array<Departure, 1> out{ { { .tick = static_cast<i64>(TRAVEL_CLOCK) - JUST_LEFT, .members = 2 } } };
    const TravelSave save = TravelSaveOf(out);
    const Folder folder{ "frames_paused" };
    test::Session session(folder.Path(), save.bytes, save.data);
    REQUIRE(session.started);
    session.keepSnapshot = true;
    session.ShowView(NearHome(*save.map), VillagerWalks(), true);
    session.Burst(1);
    const core::Snapshot running = session.snapshot;
    REQUIRE(WalkFrames(running).first == 2);

    session.Send(core::ActionKind::TogglePause);
    session.Burst(PAUSED_TICKS);
    REQUIRE(session.paused);
    REQUIRE(WalkFrames(session.snapshot).first == 2);
    CHECK(
        std::ranges::equal(
            std::as_bytes(std::span{ running.instances }), std::as_bytes(std::span{ session.snapshot.instances })
        )
    );
}

/// FirstRoad()'s tiles with one between its ends swapped for another tile next to both its neighbours that walking can enter:
/// a route between the same cities by as many tiles, but another way.
std::vector<u32> Detour(const core::WorldMap& map) {
    std::vector<u32> tiles = FirstRoad(map).tiles;
    for (std::size_t index = 1; index + 1 < tiles.size(); ++index) {
        std::optional<u32> other;
        map.ForEachNeighbour(tiles[index - 1], [&](u32 tile) {
            if (!other && !std::ranges::contains(tiles, tile) &&
                map.StepCost(tiles[index - 1], tile, core::WALKING) != core::IMPASSABLE_COST &&
                map.StepCost(tile, tiles[index + 1], core::WALKING) != core::IMPASSABLE_COST) {
                other = tile;
            }
        });
        if (other) {
            tiles[index] = *other;
            return tiles;
        }
    }
    FAIL("the first road has no detour");
    return tiles;
}

TEST_CASE("travellers on one route share its walk table, made once one is drawn walking, until the journeys or map change") {
    const auto clock = static_cast<i64>(TRAVEL_CLOCK);
    const std::vector<u32> detour = Detour(*test::SmallWorld());
    // Two setting out along the road at different ticks, and one by the detour between the same cities.
    const std::array<Departure, 3> departures{
        { { .tick = clock - JUST_LEFT }, { .tick = clock - (2 * JUST_LEFT) }, { .tick = clock - JUST_LEFT, .route = detour } }
    };
    const TravelWorld world = TravelWorldOf(departures);
    TickRange(*world.host, 1, 1);
    const core::Rect whole{ .min = {},
                            .max = { .x = static_cast<f32>(world.map->Columns()) * world.map->TileSize(),
                                     .y = static_cast<f32>(world.map->Rows()) * world.map->TileSize() } };

    // Standing, with no walk clip: no walk is worked out.
    REQUIRE(WalkFrames(PublishedSnapshot(*world.host, whole)).first == 0);
    CHECK(world.host->LegWalkTables() == 0);
    // Walking but all out of view.
    const std::shared_ptr<const core::Animations> walks = VillagerWalks();
    world.host->SetAnimations(walks);
    const core::Vec2 far{ .x = -10'000.0F, .y = -10'000.0F };
    REQUIRE(
        PublishedSnapshot(*world.host, core::Rect{ .min = far, .max = far + core::Vec2{ .x = 1.0F, .y = 1.0F } }).ids.empty()
    );
    CHECK(world.host->LegWalkTables() == 0);

    // All drawn, each on its way out: the road's way out once, the detour's once.
    const core::Snapshot drawn = PublishedSnapshot(*world.host, whole);
    REQUIRE(WalkFrames(drawn).first == 3);
    CHECK(world.host->LegWalkTables() == 2);
    // Each traveller steps by its own route's table.
    const core::WalkClip* const clip = walks->WalkOf(SpriteId::Villager);
    REQUIRE(clip != nullptr);
    std::size_t wrong = 0;
    for (const core::Journey& journey : world.journeys) {
        const core::Walked walked = core::WalkedAt(*world.map, journey, clock + 1);
        const SpriteId frame = core::PoseSprite(clip, SpriteId::Villager, walked.distance, walked.moving);
        wrong += Draws(InstanceOf(drawn, journey.members.front()), frame) ? 0 : 1;
    }
    CHECK(wrong == 0);
    // Drawn again, nothing new is made.
    std::ignore = PublishedSnapshot(*world.host, whole);
    CHECK(world.host->LegWalkTables() == 2);

    // A load brings its own journeys, and the tables go with the old.
    std::vector<std::byte> bytes;
    core::Writer writer{ bytes };
    world.host->Save(writer);
    core::Reader reader{ bytes };
    REQUIRE(world.host->Load(reader, 1));
    world.host->EnterScene();
    CHECK(world.host->LegWalkTables() == 0);
    REQUIRE(WalkFrames(PublishedSnapshot(*world.host, whole)).first == 3);
    CHECK(world.host->LegWalkTables() == 2);

    // Another map, its tiles twice as large: the old map's tables go, and the walks are the new map's.
    core::GameData larger = test::SmallData();
    larger.names = test::ShippedNames();
    larger.world = test::SmallWorld(false, {}, 2.0F * test::small::TILE);
    world.host->SetData(larger);
    CHECK(world.host->LegWalkTables() == 0);
    const core::Rect largerWhole{ .min = {}, .max = whole.max * 2.0F };
    const core::Snapshot onLarger = PublishedSnapshot(*world.host, largerWhole);
    CHECK(world.host->LegWalkTables() == 2);
    std::size_t stale = 0;
    std::size_t moved = 0;
    for (const core::Journey& journey : world.journeys) {
        const core::Walked walked = core::WalkedAt(*larger.world, journey, clock + 1);
        const core::Walked before = core::WalkedAt(*world.map, journey, clock + 1);
        const SpriteId frame = core::PoseSprite(clip, SpriteId::Villager, walked.distance, walked.moving);
        stale += Draws(InstanceOf(onLarger, journey.members.front()), frame) ? 0 : 1;
        moved += frame != core::PoseSprite(clip, SpriteId::Villager, before.distance, before.moving) ? 1 : 0;
    }
    CHECK(stale == 0);
    // The larger tiles step some traveller on to another frame, so an old table read would show.
    REQUIRE(moved > 0);

    // A month step brings the month's journeys in place of the last's, and the tables go with the old.
    StepMonthFrozen(*world.host, 2);
    CHECK(world.host->LegWalkTables() == 0);
}

/// Of the journeys under way at `host`'s world clock: how many `snapshot` draws some member of, and how many of their
/// members drawn show another frame or facing than `clip` gives for the journey's walk on `map` worked out afresh
/// (core::WalkedAt() without tables).
struct WalksDrawn {
    std::size_t journeys = 0;
    std::size_t wrong = 0;
};

WalksDrawn WalksDrawnIn(
    const game::Host& host,
    const core::Snapshot& snapshot,
    const core::WorldMap& map,
    const core::WalkClip& clip
) {
    std::unordered_map<core::StableId, std::size_t> drawn;
    for (std::size_t index = 0; index < snapshot.ids.size(); ++index) {
        drawn.emplace(snapshot.ids[index], index);
    }
    const auto now = static_cast<i64>(host.WorldTicks());
    WalksDrawn walks;
    for (const core::Journey& journey : host.NpcTravel().Journeys()) {
        if (!core::Underway(journey, now) ||
            std::ranges::none_of(journey.members, [&](core::StableId member) { return drawn.contains(member); })) {
            continue;
        }
        ++walks.journeys;
        const core::Walked walked = core::WalkedAt(map, journey, now);
        const SpriteId frame = core::PoseSprite(&clip, SpriteId::Villager, walked.distance, walked.moving);
        for (const core::StableId member : journey.members) {
            if (const auto found = drawn.find(member); found != drawn.end()) {
                const core::Instance& instance = snapshot.instances.at(found->second);
                walks.wrong += Draws(instance, frame) && Mirrored(instance) == walked.facesLeft ? 0 : 1;
            }
        }
    }
    return walks;
}

TEST_CASE("a drawn traveller keeps its walk until the journeys or the map change") {
    // Two days into a month, when its first visits are under way.
    constexpr u64 TICKS_IN = 2 * game::TICKS_PER_DAY;
    constexpr u16 RAISED_SHARE = 300;
    core::GameData data = test::ShippedData();
    const std::shared_ptr<const core::Animations> walks = VillagerWalks();
    const core::WalkClip* const clip = walks->WalkOf(SpriteId::Villager);
    REQUIRE(clip != nullptr);
    const core::Rect whole{ .min = {},
                            .max = { .x = static_cast<f32>(data.world->Columns()) * data.world->TileSize(),
                                     .y = static_cast<f32>(data.world->Rows()) * data.world->TileSize() } };
    game::Host host(test::TestManifest(), game::WORLD_SCENE, data);
    host.SetDebugSight(true);
    host.SetAnimations(walks);
    const auto drawn = [&] { return WalksDrawnIn(host, PublishedSnapshot(host, whole), *data.world, *clip); };
    StepMonthFrozen(host, 1);
    TickRange(host, 2, TICKS_IN);
    CHECK(host.KeptWalks() == 0);

    const WalksDrawn first = drawn();
    REQUIRE(first.journeys > 0);
    CHECK(first.wrong == 0);
    CHECK(host.KeptWalks() == first.journeys);
    // A tick on, each walks on from what it kept.
    TickRange(host, TICKS_IN + 1, TICKS_IN + 1);
    CHECK(drawn().wrong == 0);

    // A month step brings the month's journeys in place of the last's, and what each kept goes with the old.
    StepMonthFrozen(host, 2);
    CHECK(host.KeptWalks() == 0);
    const WalksDrawn stepped = drawn();
    REQUIRE(stepped.journeys > 0);
    CHECK(stepped.wrong == 0);
    CHECK(host.KeptWalks() == stepped.journeys);

    // So does a load, though it brings the same journeys back.
    std::vector<std::byte> bytes;
    core::Writer writer{ bytes };
    host.Save(writer);
    core::Reader reader{ bytes };
    REQUIRE(host.Load(reader, TICKS_IN + 1));
    host.EnterScene();
    CHECK(host.KeptWalks() == 0);
    const WalksDrawn loaded = drawn();
    REQUIRE(loaded.journeys > 0);
    CHECK(loaded.wrong == 0);
    CHECK(host.KeptWalks() == loaded.journeys);

    // And another map.
    REQUIRE(game::SetTravelShare(data, RAISED_SHARE).has_value());
    host.SetData(data);
    CHECK(host.KeptWalks() == 0);
    CHECK(drawn().wrong == 0);
}

/// A 10 by 4 meadow map with the small map's costs, a city on (0, 0) (the start) and one on (9, 3), joined by a road laid
/// straight between them: its tiles step as a staircase, whose corner tiles' centres stand off the road's curve.
std::shared_ptr<const core::WorldMap> StaircaseWorld() {
    constexpr u32 COLUMNS = 10;
    constexpr u32 ROWS = 4;
    core::WorldMapSource source;
    source.columns = COLUMNS;
    source.rows = ROWS;
    source.tileSize = test::small::TILE;
    source.roadCost = test::small::ROAD_COST;
    source.fordCost = test::small::FORD_COST;
    source.kinds = { { .name = "meadow", .symbol = '.', .cost = test::small::MEADOW_COST } };
    source.grid.assign(std::size_t{ COLUMNS } * ROWS, test::small::MEADOW);
    source.roads = { { { .column = 0, .row = 0 }, { .column = COLUMNS - 1, .row = ROWS - 1 } } };
    for (const u32 city : { 0U, 1U }) {
        source.places.push_back(
            { .key = std::format("city{}", city),
              .kind = core::PlaceKind::City,
              .sort = "",
              .tile = { .column = city * (COLUMNS - 1), .row = city * (ROWS - 1) },
              .nameKey = std::format("city_{}", city),
              .name = {},
              .people = test::small::PEOPLE,
              .start = city == 0 }
        );
    }
    std::expected<core::WorldMap, core::Error> built = core::WorldMap::Build(std::move(source));
    REQUIRE(built);
    return std::make_shared<const core::WorldMap>(*std::move(built));
}

TEST_CASE("a traveller on a road is published on its curve, and its label moves with it") {
    const std::shared_ptr<const core::WorldMap> map = StaircaseWorld();
    const std::vector<core::Vec2> curve = core::RoadCurves(*map)[0];
    const Road road = FirstRoad(*map);
    // The tile of the way out, short of its end, whose centre stands farthest off the curve; the traveller is a tick short
    // of it, so the tick below takes it there.
    std::size_t corner = 1;
    for (std::size_t index = 1; index + 1 < road.tiles.size(); ++index) {
        if (test::OffCurve(map->TileCentre(road.tiles[index]), curve) >
            test::OffCurve(map->TileCentre(road.tiles[corner]), curve)) {
            corner = index;
        }
    }
    const auto clock = static_cast<i64>(TRAVEL_CLOCK);
    const std::array<Departure, 1> departures{ { { .tick = clock + 1 - i64{ road.arrive.at(corner) }, .members = 1 } } };
    const TravelWorld world = TravelWorldOf(departures, false, TRAVEL_CLOCK, std::nullopt, map);
    const core::Journey& journey = world.journeys.front();
    const core::StableId traveller = journey.members.front();
    REQUIRE(test::OffCurve(core::Where(*map, journey, clock + 1), curve) > 0.25F * test::small::TILE);

    TickRange(*world.host, 1, 1);
    const core::Rect whole{ .min = {}, .max = { .x = 10.0F * test::small::TILE, .y = 4.0F * test::small::TILE } };
    const core::Snapshot snapshot = PublishedSnapshot(*world.host, whole);
    const core::RoadCurveIndex roads{ *map };
    const core::Vec2 from = core::DrawnWhere(*map, roads, journey, clock);
    const core::Vec2 onward = core::DrawnWhere(*map, roads, journey, clock + 1);
    CHECK(test::OffCurve(onward, curve) < 0.02F * test::small::TILE);
    const std::shared_ptr<const core::Manifest> manifest = test::TestManifest();
    CHECK(SameInstance(
        InstanceOf(snapshot, traveller),
        core::MakeInstance(
            *manifest, { .sprite = SpriteId::Villager, .previous = from, .current = onward, .flags = core::INSTANCE_SIGHT_FADE }
        )
    ));
    const core::Vec2 head{ .x = 0.0F, .y = -static_cast<f32>(manifest->Sprite(SpriteId::Villager).footY) };
    const core::TextItem label = LabelOf(snapshot, traveller);
    CHECK(SamePoint(label.previous, from + head));
    CHECK(SamePoint(label.current, onward + head));
}

// How many tiles along the first road a walk-to below goes, and a tile farther on.
constexpr std::size_t ROUTE_TILES = 4;
constexpr std::size_t FARTHER = ROUTE_TILES + 2;
// The ticks the cultivator walks a route before a test changes something: still on its first step.
constexpr u64 WALKED = 10;

using test::BodyOf;

/// Ticks `host` once at `tick` with a walk-to towards `point`, under `held` movement.
void WalkTo(game::Host& host, u64 tick, core::Vec2 point, core::HeldInput held = {}) {
    const std::array<core::Action, 1> walk{ { { .kind = core::ActionKind::WalkTo, .point = point } } };
    std::vector<core::Event> events;
    host.Tick(At(tick), { .actions = walk, .held = held }, events);
}

/// The leg a walk-to from `foot` towards `point` on `map` takes, set out on world tick `clock`: the shortest way on foot
/// from the foot's tile, round the world portal's tile, starting from the foot itself, at the cultivator's walk speed.
/// REQUIREs a step at least, and a leg that can be timed.
core::Leg LegTo(const core::WorldMap& map, core::Vec2 foot, core::Vec2 point, u64 clock) {
    const std::vector<u32> tiles =
        core::FindShortestRoute(map, map.TileAt(foot), map.TileAt(point), map.TileAt(game::WorldPortal(map)));
    REQUIRE(tiles.size() >= 2);
    const std::optional<core::Leg> leg =
        core::MakePacedLeg(map, static_cast<i64>(clock), foot, tiles, test::SmallData().cultivator.walkSpeed);
    REQUIRE(leg.has_value());
    return leg.value_or(core::Leg{});
}

/// Whether `route`, as a snapshot publishes one, is `foot` and then the centres of `leg`'s tiles from its `next`th on.
bool RouteIs(
    std::span<const core::Vec2> route,
    const core::WorldMap& map,
    core::Vec2 foot,
    const core::Leg& leg,
    std::size_t next
) {
    std::vector<core::Vec2> expected{ foot };
    for (std::size_t tile = next; tile < leg.tiles.size(); ++tile) {
        expected.push_back(map.TileCentre(leg.tiles[tile]));
    }
    return std::ranges::equal(route, expected, SamePoint);
}

/// The player's route in `host`; REQUIREs one.
core::Journey RouteOf(const game::Host& host) {
    REQUIRE(host.PlayerRoute().has_value());
    return host.PlayerRoute().value_or(core::Journey{});
}

/// The leg of the player's route in `host`; REQUIREs a route of one leg.
core::Leg RouteLegOf(const game::Host& host) {
    const core::Journey route = RouteOf(host);
    REQUIRE(route.parts.size() == 1);
    REQUIRE_FALSE(route.parts.front().stay);
    return route.parts.front().leg;
}

/// Whether `lhs` and `rhs` are the same leg, bit for bit.
bool SameLeg(const core::Leg& lhs, const core::Leg& rhs) {
    return lhs.shape == rhs.shape && lhs.profile == rhs.profile && lhs.startTick == rhs.startTick &&
           SamePoint(lhs.origin, rhs.origin) && lhs.tiles == rhs.tiles && lhs.arrive == rhs.arrive;
}

/// The first road's tiles on `map`, with room for the walks below.
std::vector<u32> RouteRoad(const core::WorldMap& map) {
    const Road road = FirstRoad(map);
    REQUIRE(road.tiles.size() > FARTHER);
    return road.tiles;
}

TEST_CASE("a walk-to sends the cultivator along the route") {
    const TravelWorld world = TravelWorldOf({}, true);
    const core::WorldMap& map = *world.map;
    const core::Vec2 start = FootOf(*world.host, world.player);
    const core::Vec2 target = map.TileCentre(RouteRoad(map)[ROUTE_TILES]);
    const core::Leg leg = LegTo(map, start, target, TRAVEL_CLOCK);

    // It sets out from its foot, the route a journey of its own.
    WalkTo(*world.host, 1, target);
    const core::Vec2 first = core::Where(map, leg, TRAVEL_CLOCK + 1);
    CHECK(SamePoint(BodyOf(*world.host, world.player).previous, start));
    CHECK(SamePoint(BodyOf(*world.host, world.player).current, first));
    const std::vector<core::StableId> alone{ world.player };
    CHECK(RouteOf(*world.host).members == alone);
    CHECK(SameLeg(RouteLegOf(*world.host), leg));
    const bool fromFirst = RouteIs(PublishedSnapshot(*world.host).route, map, first, leg, 1);
    CHECK(fromFirst);

    // Halfway between its second and third tiles, it has those two and the rest still to walk.
    const u64 midway = TRAVEL_CLOCK + ((u64{ leg.arrive[1] } + u64{ leg.arrive[2] }) / 2);
    TickRange(*world.host, 2, midway - TRAVEL_CLOCK);
    const core::Vec2 there = core::Where(map, leg, static_cast<i64>(midway));
    CHECK(SamePoint(FootOf(*world.host, world.player), there));
    const bool fromThere = RouteIs(PublishedSnapshot(*world.host).route, map, there, leg, 2);
    CHECK(fromThere);

    // On its end's tick it stands on the last tile's centre, the route done.
    const auto end = static_cast<u64>(core::EndTick(leg));
    TickRange(*world.host, midway - TRAVEL_CLOCK + 1, end - TRAVEL_CLOCK);
    CHECK(SamePoint(FootOf(*world.host, world.player), map.TileCentre(leg.tiles.back())));
    CHECK_FALSE(world.host->PlayerRoute().has_value());
    CHECK(PublishedSnapshot(*world.host).route.empty());

    // Then it walks freely again.
    TickRange(*world.host, end - TRAVEL_CLOCK + 1, end - TRAVEL_CLOCK + 1, HELD_RIGHT);
    const core::Vec2 walked = map.TileCentre(leg.tiles.back()) + core::Vec2{ .x = test::SmallData().cultivator.walkSpeed };
    CHECK(SamePoint(FootOf(*world.host, world.player), walked));
}

TEST_CASE("a cultivator that dies on its route ends the route, and the game saves and loads") {
    const TravelWorld world = TravelWorldOf({}, true);
    game::Host& host = *world.host;
    WalkTo(host, 1, world.map->TileCentre(RouteRoad(*world.map)[ROUTE_TILES]));
    TickRange(host, 2, 2);
    REQUIRE(host.PlayerRoute().has_value());

    host.Damage(world.player, test::SmallData().cultivator.health + 1, 3);
    const u64 dying = test::SmallData().combat.dyingTicks;
    TickRange(host, 4, 3 + dying + 1); // it dissolves first, then is gone
    REQUIRE(host.Player() == core::StableId{});
    REQUIRE_FALSE(host.PlayerRoute().has_value());

    const u64 months = host.Months();
    test::StepMonth(host, 5 + dying);
    CHECK(host.Months() == months + 1);

    std::vector<std::byte> bytes;
    core::Writer writer{ bytes };
    host.Save(writer);
    core::Reader reader{ bytes };
    CHECK(host.Load(reader, 5 + dying));
}

/// A cultivator walking a route along StaircaseWorld()'s road towards its far city, stopped on the route's road tile
/// whose centre stands farthest off the road's curve.
struct CornerWalk {
    TravelWorld world;
    std::vector<core::Vec2> curve; // the road's
    core::Journey route;
    std::size_t corner = 0;  // the tile of the route it stands on
    u64 tick = 0;            // the last simulation tick run
    core::Snapshot snapshot; // published there, over the whole map
};

/// The whole of StaircaseWorld(), as a view.
constexpr core::Rect STAIRCASE_VIEW{ .min = {}, .max = { .x = 10.0F * test::small::TILE, .y = 4.0F * test::small::TILE } };

CornerWalk WalkedToCorner() {
    CornerWalk walk;
    const std::shared_ptr<const core::WorldMap> map = StaircaseWorld();
    walk.world = TravelWorldOf({}, true, TRAVEL_CLOCK, std::nullopt, map);
    walk.curve = core::RoadCurves(*map)[0];
    WalkTo(*walk.world.host, 1, map->TileCentre(map->TileIndex({ .column = 9, .row = 3 })));
    walk.route = RouteOf(*walk.world.host);
    const core::Leg leg = RouteLegOf(*walk.world.host);
    f32 off = 0.0F;
    for (std::size_t index = 1; index + 1 < leg.tiles.size(); ++index) {
        const bool road = (map->FlagsAt(leg.tiles[index]) & std::to_underlying(core::TileFlag::Road)) != 0;
        const f32 apart = test::OffCurve(map->TileCentre(leg.tiles[index]), walk.curve);
        if (road && apart > off) {
            walk.corner = index;
            off = apart;
        }
    }
    REQUIRE(off > 0.25F * test::small::TILE);
    // A walk-to's tick takes the clock a tick on, as each tick after it does.
    walk.tick = leg.arrive[walk.corner];
    TickRange(*walk.world.host, 2, walk.tick);
    REQUIRE(walk.world.host->WorldTicks() == TRAVEL_CLOCK + walk.tick);
    walk.snapshot = PublishedSnapshot(*walk.world.host, STAIRCASE_VIEW);
    return walk;
}

/// The distance between two points.
f32 Apart(core::Vec2 lhs, core::Vec2 rhs) {
    return std::hypot(lhs.x - rhs.x, lhs.y - rhs.y);
}

TEST_CASE("the cultivator walking a road is drawn on its curve, with its label and its route line") {
    const CornerWalk walk = WalkedToCorner();
    const core::WorldMap& map = *walk.world.map;
    const core::Snapshot& snapshot = walk.snapshot;
    const auto reached = static_cast<i64>(TRAVEL_CLOCK + walk.tick);
    const core::RoadCurveIndex roads{ map };
    const core::Vec2 from = core::DrawnWhere(map, roads, walk.route, reached - 1);
    const core::Vec2 onward = core::DrawnWhere(map, roads, walk.route, reached);
    CHECK(test::OffCurve(onward, walk.curve) < 0.02F * test::small::TILE);
    const auto near = [](core::Vec2 lhs, core::Vec2 rhs) { return Apart(lhs, rhs) < 0.01F; };
    const std::shared_ptr<const core::Manifest> manifest = test::TestManifest();
    const SpriteId sprite = test::SmallData().cultivator.sprite;
    const core::Instance expected = core::MakeInstance(*manifest, { .sprite = sprite, .previous = from, .current = onward });
    const core::Instance drawn = InstanceOf(snapshot, walk.world.player);
    CHECK(near(drawn.previous, expected.previous));
    CHECK(near(drawn.current, expected.current));
    const core::Vec2 head{ .x = 0.0F, .y = -static_cast<f32>(manifest->Sprite(sprite).footY) };
    const core::TextItem label = LabelOf(snapshot, walk.world.player);
    CHECK(near(label.previous, from + head));
    CHECK(near(label.current, onward + head));
    REQUIRE_FALSE(snapshot.route.empty());
    CHECK(near(snapshot.route.front(), onward));
}

TEST_CASE("the route line ahead follows the road's curve and ends on the clicked tile's centre") {
    const CornerWalk walk = WalkedToCorner();
    const core::WorldMap& map = *walk.world.map;
    const core::Leg leg = RouteLegOf(*walk.world.host);
    const std::vector<core::Vec2>& line = walk.snapshot.route;
    // The foot, then the tiles after the corner it stands on.
    REQUIRE(line.size() == leg.tiles.size() - walk.corner);
    const u8 roadFlag = std::to_underlying(core::TileFlag::Road);
    bool shifted = false;
    for (std::size_t point = 1; point + 1 < line.size(); ++point) {
        const u32 tile = leg.tiles[walk.corner + point];
        if ((map.FlagsAt(tile) & roadFlag) != 0) {
            CHECK(test::OffCurve(line[point], walk.curve) < 0.02F * test::small::TILE);
            shifted = shifted || Apart(line[point], map.TileCentre(tile)) > 0.25F * test::small::TILE;
        }
        else {
            CHECK(Apart(line[point], map.TileCentre(tile)) < 0.01F);
        }
    }
    CHECK(shifted);
    CHECK(Apart(line.back(), map.TileCentre(leg.tiles.back())) < 0.01F);
}

TEST_CASE("a walk-to changing course mid-road draws the cultivator on from where it was drawn") {
    const CornerWalk walk = WalkedToCorner();
    const core::WorldMap& map = *walk.world.map;
    game::Host& host = *walk.world.host;
    const core::TextItem before = LabelOf(walk.snapshot, walk.world.player);
    const core::Instance drawnBefore = InstanceOf(walk.snapshot, walk.world.player);
    // Back west to a tile off the road: a new route, setting out from the foot.
    WalkTo(host, walk.tick + 1, map.TileCentre(map.TileIndex({ .column = 0, .row = 3 })));
    REQUIRE(RouteLegOf(host).startTick == static_cast<i64>(TRAVEL_CLOCK + walk.tick));
    const core::Snapshot after = PublishedSnapshot(host, STAIRCASE_VIEW);
    const core::TextItem label = LabelOf(after, walk.world.player);
    CHECK(SamePoint(label.previous, before.current));
    CHECK(SamePoint(InstanceOf(after, walk.world.player).previous, drawnBefore.current));
    const game::Body body = BodyOf(host, walk.world.player);
    CHECK(Apart(label.current, label.previous) <= Apart(body.current, body.previous) + (0.05F * test::small::TILE));
    // The route line starts at the drawn foot, under the label.
    const core::Vec2 head = before.current - walk.snapshot.route.front();
    REQUIRE_FALSE(after.route.empty());
    CHECK(Apart(after.route.front() + head, label.current) < 0.01F);
}

TEST_CASE("a walk-to onto the tile the cultivator stands on keeps it where it was drawn") {
    const CornerWalk walk = WalkedToCorner();
    const core::WorldMap& map = *walk.world.map;
    game::Host& host = *walk.world.host;
    const core::TextItem before = LabelOf(walk.snapshot, walk.world.player);
    WalkTo(host, walk.tick + 1, map.TileCentre(walk.route.parts.front().leg.tiles[walk.corner]));
    REQUIRE_FALSE(host.PlayerRoute().has_value());
    const core::TextItem label = LabelOf(PublishedSnapshot(host, STAIRCASE_VIEW), walk.world.player);
    CHECK(SamePoint(label.previous, before.current));
    CHECK(SamePoint(label.current, label.previous)); // it stands, so it never slides back to its body
}

TEST_CASE("held movement taking over mid-road fades the cultivator's shift over its next tile of walking") {
    const CornerWalk walk = WalkedToCorner();
    game::Host& host = *walk.world.host;
    const core::StableId player = walk.world.player;
    const core::TextItem before = LabelOf(walk.snapshot, player);
    const core::Vec2 head = before.current - walk.snapshot.route.front(); // the label over the drawn foot

    // A tick held south ends the route; it walks on from where it was drawn.
    TickRange(host, walk.tick + 1, walk.tick + 1, { .move = { .x = 0.0F, .y = 1.0F } });
    REQUIRE_FALSE(host.PlayerRoute().has_value());
    const core::TextItem took = LabelOf(PublishedSnapshot(host, STAIRCASE_VIEW), player);
    CHECK(SamePoint(took.previous, before.current));
    const game::Body body = BodyOf(host, player);
    CHECK(Apart(took.current, took.previous) <= Apart(body.current, body.previous) + (0.05F * test::small::TILE));

    // Standing, it stays where it is drawn: no slide while nothing is held.
    TickRange(host, walk.tick + 2, walk.tick + 3);
    const core::TextItem standing = LabelOf(PublishedSnapshot(host, STAIRCASE_VIEW), player);
    CHECK(SamePoint(standing.current, took.current));

    // After a tile of held walking east it is drawn on its body again.
    const auto walkTicks = static_cast<u64>(std::ceil(test::small::TILE / test::SmallData().cultivator.walkSpeed));
    TickRange(host, walk.tick + 4, walk.tick + 4 + walkTicks, { .move = { .x = 1.0F, .y = 0.0F } });
    const core::TextItem walked = LabelOf(PublishedSnapshot(host, STAIRCASE_VIEW), player);
    CHECK(Apart(walked.current, BodyOf(host, player).current + head) < 0.01F);
}

TEST_CASE("a cultivator that stops walking mid-fade keeps what is left of its shift, standing") {
    const CornerWalk walk = WalkedToCorner();
    game::Host& host = *walk.world.host;
    const core::StableId player = walk.world.player;
    const core::Vec2 head = LabelOf(walk.snapshot, player).current - walk.snapshot.route.front();
    // Eight ticks held south take over the route and fade part of its shift, far short of a tile.
    TickRange(host, walk.tick + 1, walk.tick + 8, { .move = { .x = 0.0F, .y = 1.0F } });
    REQUIRE_FALSE(host.PlayerRoute().has_value());
    const core::TextItem walking = LabelOf(PublishedSnapshot(host, STAIRCASE_VIEW), player);
    REQUIRE(Apart(walking.current, BodyOf(host, player).current + head) > 0.1F * test::small::TILE);
    // The first tick standing: none of the leftover goes, as the body moved none of the way.
    TickRange(host, walk.tick + 9, walk.tick + 9);
    const core::TextItem stood = LabelOf(PublishedSnapshot(host, STAIRCASE_VIEW), player);
    CHECK(SamePoint(stood.previous, walking.current));
    CHECK(SamePoint(stood.current, walking.current));
}

TEST_CASE("the cultivator reaching its route's end is drawn without a jump") {
    const std::shared_ptr<const core::WorldMap> map = StaircaseWorld();
    const TravelWorld world = TravelWorldOf({}, true, TRAVEL_CLOCK, std::nullopt, map);
    // Two road tiles on, the step before the end starting from (1, 0), whose centre stands off the curve.
    WalkTo(*world.host, 1, map->TileCentre(map->TileIndex({ .column = 2, .row = 0 })));
    const u64 end = RouteLegOf(*world.host).arrive.back();
    TickRange(*world.host, 2, end - 1);
    const core::TextItem before = LabelOf(PublishedSnapshot(*world.host, STAIRCASE_VIEW), world.player);
    TickRange(*world.host, end, end);
    REQUIRE_FALSE(world.host->PlayerRoute().has_value());
    const core::TextItem after = LabelOf(PublishedSnapshot(*world.host, STAIRCASE_VIEW), world.player);
    CHECK(SamePoint(after.previous, before.current));
}

TEST_CASE("a walk-to crosses meadow at the held walk's pace") {
    constexpr u64 SOUTH_TICKS = 70; // a step south takes 64
    constexpr u64 TILES_EAST = 5;
    constexpr u64 COMPARED_TICKS = 100;
    const TravelWorld world = TravelWorldOf({}, true);
    const core::WorldMap& map = *world.map;
    const f32 walkSpeed = test::SmallData().cultivator.walkSpeed;
    const core::Vec2 row = map.TileCentre(map.TileIndex({ .column = 0, .row = 1 }));
    // One step south, off the road's row, so the five tiles east are all meadow, which the old cost timing took 800 ticks
    // over.
    WalkTo(*world.host, 1, row);
    TickRange(*world.host, 2, SOUTH_TICKS);
    REQUIRE_FALSE(world.host->PlayerRoute().has_value());
    const core::Vec2 start = FootOf(*world.host, world.player);
    const u64 clock = world.host->WorldTicks();
    const core::Vec2 target = start + core::Vec2{ .x = static_cast<f32>(TILES_EAST) * test::small::TILE, .y = 0.0F };
    WalkTo(*world.host, SOUTH_TICKS + 1, target);
    const auto ticks = static_cast<i64>(std::ceil((target.x - start.x) / walkSpeed));
    REQUIRE(ticks == 320);
    CHECK(core::EndTick(RouteOf(*world.host)) == static_cast<i64>(clock) + ticks);
    CHECK(RouteLegOf(*world.host).tiles.size() == TILES_EAST + 1);
    CHECK(SamePoint(core::Where(map, RouteLegOf(*world.host), static_cast<i64>(clock) + ticks), target));

    // After the same number of ticks the route's foot is where held movement walking east would be.
    TickRange(*world.host, SOUTH_TICKS + 2, SOUTH_TICKS + COMPARED_TICKS);
    const TravelWorld held = TravelWorldOf({}, true);
    WalkTo(*held.host, 1, row);
    TickRange(*held.host, 2, SOUTH_TICKS);
    TickRange(*held.host, SOUTH_TICKS + 1, SOUTH_TICKS + COMPARED_TICKS, HELD_RIGHT);
    const core::Vec2 walked = FootOf(*held.host, held.player);
    CHECK(FootOf(*world.host, world.player).x == doctest::Approx(walked.x).epsilon(0.0001));
    CHECK(FootOf(*world.host, world.player).y == doctest::Approx(walked.y).epsilon(0.0001));
}

TEST_CASE("a walk-to goes the shortest way whatever the ground") {
    const TravelWorld world = TravelWorldOf({}, true);
    const core::WorldMap& map = *world.map;
    // The bottom row's column 5 is two diagonals and three straight steps from the start city. The cheapest way runs along
    // the road first; the shortest keeps near the straight line.
    const u32 target = map.TileIndex({ .column = test::small::ROAD_END, .row = 2 });
    WalkTo(*world.host, 1, map.TileCentre(target));
    const core::Leg leg = RouteLegOf(*world.host);
    CHECK(leg.tiles == std::vector<u32>{ 0, 1, 9, 10, 18, 19 });
    CHECK(core::FindRoute(map, core::WALKING, 0, target) == std::vector<u32>{ 0, 1, 2, 3, 11, 19 });
    // Three straight steps of 64 ticks and two diagonals: ceil((3 * 256 + 2 * 256 * sqrt 2) / 4).
    CHECK(leg.arrive.back() == 374);
    CHECK(game::LegSound(leg, map));
}

TEST_CASE("a walk-to from a cultivator with no walk speed changes nothing") {
    constexpr f32 NO_SPEED = 0.0F;
    const TravelWorld world = TravelWorldOf({}, true, TRAVEL_CLOCK, NO_SPEED);
    const core::WorldMap& map = *world.map;
    const core::Vec2 start = FootOf(*world.host, world.player);
    WalkTo(*world.host, 1, map.TileCentre(RouteRoad(map)[ROUTE_TILES]));
    CHECK_FALSE(world.host->PlayerRoute().has_value());
    CHECK(SamePoint(FootOf(*world.host, world.player), start));
}

TEST_CASE("a walk-to too slow for a leg's ticks changes nothing") {
    // A tile of 256 units at a billionth of a unit a tick is 2.56e11 ticks, past a leg's 32-bit arrive ticks.
    constexpr f32 CRAWL = 1e-9F;
    const TravelWorld world = TravelWorldOf({}, true, TRAVEL_CLOCK, CRAWL);
    const core::WorldMap& map = *world.map;
    const core::Vec2 start = FootOf(*world.host, world.player);
    WalkTo(*world.host, 1, map.TileCentre(RouteRoad(map)[ROUTE_TILES]));
    CHECK_FALSE(world.host->PlayerRoute().has_value());
    CHECK(SamePoint(FootOf(*world.host, world.player), start));
}

TEST_CASE("a walk-to that would end past the last tick a journey can be timed to changes nothing") {
    // The host's own limit, half of i64's range; the clock stands just inside it, so only the walk's end passes it.
    constexpr u64 LAST_TIMED = static_cast<u64>(std::numeric_limits<i64>::max() / 2);
    const TravelWorld world = TravelWorldOf({}, true, LAST_TIMED - 1);
    const core::WorldMap& map = *world.map;
    const core::Vec2 start = FootOf(*world.host, world.player);
    WalkTo(*world.host, 1, map.TileCentre(RouteRoad(map)[ROUTE_TILES]));
    CHECK_FALSE(world.host->PlayerRoute().has_value());
    CHECK(SamePoint(FootOf(*world.host, world.player), start));
}

TEST_CASE("a route's soundness check accepts a paced leg whose first step takes a single tick") {
    const std::shared_ptr<const core::WorldMap> world = test::SmallWorld();
    const core::WorldMap& map = *world;
    constexpr f32 NEAR = 1.0F;
    const std::optional<core::Leg> leg = core::MakePacedLeg(
        map,
        static_cast<i64>(TRAVEL_CLOCK),
        map.TileCentre(1) - core::Vec2{ .x = NEAR, .y = 0.0F },
        std::array<u32, 2>{ { 0, 1 } },
        test::SmallData().cultivator.walkSpeed
    );
    REQUIRE(leg.has_value());
    CHECK(game::LegSound(leg.value_or(core::Leg{}), map));
}

TEST_CASE("held movement cancels a route") {
    const TravelWorld world = TravelWorldOf({}, true);
    const core::WorldMap& map = *world.map;
    const core::Vec2 start = FootOf(*world.host, world.player);
    const core::Vec2 target = map.TileCentre(RouteRoad(map)[ROUTE_TILES]);
    const core::Leg leg = LegTo(map, start, target, TRAVEL_CLOCK);
    WalkTo(*world.host, 1, target);
    TickRange(*world.host, 2, WALKED);
    const core::Vec2 onRoute = FootOf(*world.host, world.player);
    REQUIRE(SamePoint(onRoute, core::Where(map, leg, static_cast<i64>(TRAVEL_CLOCK + WALKED))));

    TickRange(*world.host, WALKED + 1, WALKED + 1, HELD_RIGHT);
    const core::Vec2 walked = onRoute + core::Vec2{ .x = test::SmallData().cultivator.walkSpeed };
    CHECK_FALSE(world.host->PlayerRoute().has_value());
    CHECK(SamePoint(BodyOf(*world.host, world.player).previous, onRoute));
    CHECK(SamePoint(BodyOf(*world.host, world.player).current, walked));
    CHECK(PublishedSnapshot(*world.host).route.empty());

    // Let go, it stands where it walked to rather than taking the route up again.
    TickRange(*world.host, WALKED + 2, WALKED + 3);
    CHECK(SamePoint(FootOf(*world.host, world.player), walked));
}

TEST_CASE("a second walk-to replaces the route from where the cultivator stands") {
    const TravelWorld world = TravelWorldOf({}, true);
    const core::WorldMap& map = *world.map;
    const std::vector<u32> road = RouteRoad(map);
    const core::Vec2 start = FootOf(*world.host, world.player);
    const core::Leg leg = LegTo(map, start, map.TileCentre(road[ROUTE_TILES]), TRAVEL_CLOCK);
    WalkTo(*world.host, 1, map.TileCentre(road[ROUTE_TILES]));
    const u64 midway = TRAVEL_CLOCK + ((u64{ leg.arrive[1] } + u64{ leg.arrive[2] }) / 2);
    TickRange(*world.host, 2, midway - TRAVEL_CLOCK);
    const core::Vec2 there = FootOf(*world.host, world.player);

    // From the tile under its foot and the foot itself: no walk back to the first route's start, no jump.
    const core::Vec2 farther = map.TileCentre(road[FARTHER]);
    const core::Leg next = LegTo(map, there, farther, midway);
    REQUIRE(next.tiles.front() != leg.tiles.front());
    WalkTo(*world.host, midway - TRAVEL_CLOCK + 1, farther);
    CHECK(SamePoint(BodyOf(*world.host, world.player).previous, there));
    CHECK(SamePoint(BodyOf(*world.host, world.player).current, core::Where(map, next, static_cast<i64>(midway + 1))));
    CHECK(SameLeg(RouteLegOf(*world.host), next));
}

TEST_CASE("a walk-to the cultivator's own tile stops it where it stands") {
    const TravelWorld world = TravelWorldOf({}, true);
    const core::WorldMap& map = *world.map;
    const core::Vec2 start = FootOf(*world.host, world.player);
    const core::Vec2 target = map.TileCentre(RouteRoad(map)[ROUTE_TILES]);

    // Standing on its tile, it starts no route.
    WalkTo(*world.host, 1, start);
    CHECK_FALSE(world.host->PlayerRoute().has_value());
    CHECK(SamePoint(FootOf(*world.host, world.player), start));

    // Walking, it stops on the spot, with no route left that never ends.
    WalkTo(*world.host, 2, target);
    TickRange(*world.host, 3, WALKED);
    const core::Vec2 there = FootOf(*world.host, world.player);
    REQUIRE_FALSE(SamePoint(there, start));
    WalkTo(*world.host, WALKED + 1, there);
    CHECK_FALSE(world.host->PlayerRoute().has_value());
    CHECK(SamePoint(BodyOf(*world.host, world.player).previous, there));
    CHECK(SamePoint(BodyOf(*world.host, world.player).current, there));
    TickRange(*world.host, WALKED + 2, WALKED + 3);
    CHECK(SamePoint(FootOf(*world.host, world.player), there));
    CHECK(PublishedSnapshot(*world.host).route.empty());
}

/// The centre of the first tile of `map` that no one can walk onto.
core::Vec2 FirstImpassable(const core::WorldMap& map) {
    for (u32 tile = 0; tile < map.Columns() * map.Rows(); ++tile) {
        if (map.CostAt(tile, core::WALKING) == core::IMPASSABLE_COST) {
            return map.TileCentre(tile);
        }
    }
    FAIL("the map has no impassable tile");
    return {};
}

TEST_CASE("a walk-to an impassable tile or off the map does nothing") {
    const TravelWorld world = TravelWorldOf({}, true);
    const core::WorldMap& map = *world.map;
    const core::Vec2 start = FootOf(*world.host, world.player);
    const core::Vec2 target = map.TileCentre(RouteRoad(map)[ROUTE_TILES]);
    const core::Vec2 impassable = FirstImpassable(map);
    const core::Vec2 offMap{ .x = -map.TileSize(), .y = map.TileSize() };

    // Standing, it stays.
    WalkTo(*world.host, 1, impassable);
    WalkTo(*world.host, 2, offMap);
    CHECK_FALSE(world.host->PlayerRoute().has_value());
    CHECK(SamePoint(FootOf(*world.host, world.player), start));

    // Walking, its route goes on as it was.
    constexpr u64 SET_OUT = 3;
    const core::Leg leg = LegTo(map, start, target, TRAVEL_CLOCK + SET_OUT - 1);
    WalkTo(*world.host, SET_OUT, target);
    WalkTo(*world.host, SET_OUT + 1, impassable);
    WalkTo(*world.host, SET_OUT + 2, offMap);
    CHECK(SameLeg(RouteLegOf(*world.host), leg));
    CHECK(SamePoint(FootOf(*world.host, world.player), core::Where(map, leg, static_cast<i64>(TRAVEL_CLOCK + SET_OUT + 2))));
}

TEST_CASE("a walk-to lets go of the selection, wherever it points") {
    const TravelWorld world = TravelWorldOf({}, true);
    const core::WorldMap& map = *world.map;
    const std::array<core::Action, 1> select{ { { .kind = core::ActionKind::Select, .target = world.player } } };
    std::vector<core::Event> events;
    const std::array<core::Vec2, 3> targets{
        { map.TileCentre(RouteRoad(map)[ROUTE_TILES]), FirstImpassable(map), { .x = -map.TileSize(), .y = map.TileSize() } }
    };
    u64 tick = 1;
    for (const core::Vec2 target : targets) {
        CAPTURE(tick); // a tile it walks to, an impassable one, a point off the map
        world.host->Tick(At(tick), { .actions = select, .held = {} }, events);
        REQUIRE(world.host->Selected() == world.player);
        WalkTo(*world.host, tick + 1, target);
        CHECK(world.host->Selected() == core::StableId{});
        tick += 2;
    }
}

/// Ticks `host` from `tick` on to the tick after the world clock reaches the end of the player's route, which it REQUIREs,
/// or until a tick asks for another scene. Returns the tick after the last it ran.
u64 TickPastRoute(game::Host& host, u64 tick) {
    const auto end = static_cast<u64>(core::EndTick(RouteOf(host)));
    const u64 last = tick + (end - host.WorldTicks());
    for (; tick <= last && !host.Requested().has_value(); ++tick) {
        TickRange(host, tick, tick);
    }
    return tick;
}

/// Ticks `host` at `tick` with a walk-to towards `point`, then on as TickPastRoute() does. Returns the tick after the last
/// it ran.
u64 WalkToEnd(game::Host& host, u64 tick, core::Vec2 point) {
    WalkTo(host, tick, point);
    return TickPastRoute(host, tick + 1);
}

/// The tile `columns` across and `rows` down from `tile` on `map`.
u32 TileFrom(const core::WorldMap& map, u32 tile, i32 columns, i32 rows) {
    const core::TilePoint point = map.PointOf(tile);
    return map.TileIndex(
        { .column = static_cast<u32>(static_cast<i32>(point.column) + columns),
          .row = static_cast<u32>(static_cast<i32>(point.row) + rows) }
    );
}

/// The point of the straight run from `from` to `to` nearest `portal`, measured in its step area's units, where the area is
/// a circle: the point of the run deepest in the step area.
core::Vec2 NearestOnRun(core::Vec2 from, core::Vec2 to, core::Vec2 portal) {
    const core::Vec2 scale{ .x = 1.0F / game::PORTAL_RADIUS, .y = 1.0F / (game::PORTAL_RADIUS * game::PORTAL_DEPTH_RATIO) };
    const core::Vec2 start{ .x = (from.x - portal.x) * scale.x, .y = (from.y - portal.y) * scale.y };
    const core::Vec2 run{ .x = (to.x - from.x) * scale.x, .y = (to.y - from.y) * scale.y };
    const f32 along = std::clamp(-((start.x * run.x) + (start.y * run.y)) / ((run.x * run.x) + (run.y * run.y)), 0.0F, 1.0F);
    return from + ((to - from) * along);
}

// The shipped map in these: the small one holds its portal in its corner tile, where no route runs through or past it.

TEST_CASE("a walk-to whose shortest line crosses the portal walks round it on the world map") {
    const core::GameData data = test::ShippedData();
    const core::WorldMap& map = *data.world;
    game::Host host(test::TestManifest(), game::WORLD_SCENE, data);
    const std::optional<core::Vec2> portal = host.Portal();
    REQUIRE(portal.has_value());
    const u32 portalTile = map.TileAt(portal.value_or(core::Vec2{}));
    // From the tile up and right of the portal's to the one down and left of it: the diagonal between runs through the
    // portal's tile, across its step area.
    const u32 from = TileFrom(map, portalTile, 1, -1);
    const u32 target = TileFrom(map, portalTile, -1, 1);
    const u64 tick = WalkToEnd(host, 1, map.TileCentre(from));
    REQUIRE_FALSE(host.Requested().has_value());
    REQUIRE(map.TileAt(FootOf(host, host.Player())) == from);
    REQUIRE(std::ranges::contains(core::FindShortestRoute(map, from, target), portalTile));

    WalkTo(host, tick, map.TileCentre(target));
    CHECK_FALSE(std::ranges::contains(RouteLegOf(host).tiles, portalTile));
    TickPastRoute(host, tick + 1);
    CHECK_FALSE(host.Requested().has_value());
    CHECK(SamePoint(FootOf(host, host.Player()), map.TileCentre(target)));
    CHECK_FALSE(host.PlayerRoute().has_value());
}

/// Takes `host`'s cultivator from the start city through the world map's portal at `portal` by held walking, then round
/// the scenes back to the world map, where it comes back as a return from the arena leaves it: where it stood before the
/// step onto the portal, on the portal's tile just outside the step area, on the side it came from. Returns the next tick.
u64 BackBesidePortal(game::Host& host, core::Vec2 portal) {
    constexpr u64 MOST_TICKS = 400; // from the start city at 4 units a tick: far more than the walk takes
    u64 tick = 1;
    for (; tick <= MOST_TICKS && !host.Requested().has_value(); ++tick) {
        const core::Vec2 away = portal - FootOf(host, host.Player());
        const f32 distance = std::hypot(away.x, away.y);
        Tick(host, At(tick), { .actions = {}, .held = { .move = away * (1.0F / std::max(distance, 1.0F)) } });
    }
    REQUIRE(host.Requested().has_value());
    host.EnterScene();
    for (std::size_t cycled = 0; cycled < game::Scenes().size() && host.Current().key != game::WORLD_SCENE; ++cycled) {
        TickWith(host, tick++, core::ActionKind::CycleScene);
        host.EnterScene();
    }
    REQUIRE(host.Current().key == game::WORLD_SCENE);
    return tick;
}

TEST_CASE("a walk-to from beside the portal never steps through it") {
    const core::GameData data = test::ShippedData();
    const core::WorldMap& map = *data.world;
    game::Host host(test::TestManifest(), game::WORLD_SCENE, data);
    const std::optional<core::Vec2> portal = host.Portal();
    REQUIRE(portal.has_value());
    const core::Vec2 point = portal.value_or(core::Vec2{});
    const u32 portalTile = map.TileAt(point);
    const u64 tick = BackBesidePortal(host, point);
    const core::Vec2 foot = FootOf(host, host.Player());
    REQUIRE(map.TileAt(foot) == portalTile);
    REQUIRE_FALSE(game::InStepArea(foot, point));

    // To the tile on the far side: the straight run there from the foot crosses the step area.
    const u32 target = TileFrom(map, portalTile, -1, 0);
    REQUIRE(game::InStepArea(NearestOnRun(foot, map.TileCentre(target), point), point));
    WalkToEnd(host, tick, map.TileCentre(target));
    CHECK_FALSE(host.Requested().has_value());
    CHECK(SamePoint(FootOf(host, host.Player()), map.TileCentre(target)));
}

/// Whether a straight run of `leg` (from its origin to its second tile's centre, then centre to centre) crosses the step
/// area of the portal at `portal`.
bool LegCrossesStepArea(const core::WorldMap& map, const core::Leg& leg, core::Vec2 portal) {
    core::Vec2 from = leg.origin;
    for (std::size_t index = 1; index < leg.tiles.size(); ++index) {
        const core::Vec2 to = map.TileCentre(leg.tiles[index]);
        if (game::InStepArea(NearestOnRun(from, to, portal), portal)) {
            return true;
        }
        from = to;
    }
    return false;
}

TEST_CASE("a walk-to whose one way lies over the portal's tile walks over it and stays on the world map") {
    // Peaks down the diagonal from the second column's top tile but for the tile where the portal stands (the start city's
    // centre plus the portal's offset, 48 units left and 56 down from that tile's centre): the one way from the start city
    // to the bottom left corner, whose cheapest route cuts diagonally through the portal's tile and its step area.
    core::GameData data = test::SmallData();
    data.world = std::make_shared<const core::WorldMap>(
        test::hand::MustBuild(test::hand::Source({ ".^.....", ".......", "...^0..", "....^.." }))
    );
    const core::WorldMap& map = *data.world;
    game::Host host(test::TestManifest(), game::WORLD_SCENE, data);
    const std::optional<core::Vec2> portal = host.Portal();
    REQUIRE(portal.has_value());
    const core::Vec2 point = portal.value_or(core::Vec2{});
    const u32 pass = map.TileIndex({ .column = 2, .row = 1 });
    REQUIRE(map.TileAt(point) == pass);
    const u32 target = map.TileIndex({ .column = 0, .row = 3 });

    WalkTo(host, 1, map.TileCentre(target));
    const core::Leg leg = RouteLegOf(host);
    CHECK(std::ranges::contains(leg.tiles, pass));
    REQUIRE(LegCrossesStepArea(map, leg, point));
    TickPastRoute(host, 2);
    CHECK_FALSE(host.Requested().has_value());
    CHECK(SamePoint(FootOf(host, host.Player()), map.TileCentre(target)));
}

/// Takes `host`'s cultivator back beside the world map's portal at `portal` (BackBesidePortal()), then on a walk-to to the
/// tile on the portal's far side until its route stands its foot in the portal's step area, still on the portal's tile,
/// which it REQUIREs. Returns the next tick.
u64 IntoStepArea(game::Host& host, const core::WorldMap& map, core::Vec2 portal) {
    constexpr u64 MOST_TICKS = 100; // far more than the walk from beside the portal into its step area takes
    u64 tick = BackBesidePortal(host, portal);
    WalkTo(host, tick++, map.TileCentre(TileFrom(map, map.TileAt(portal), -1, 0)));
    const u64 first = tick;
    for (; tick < first + MOST_TICKS && !game::InStepArea(FootOf(host, host.Player()), portal); ++tick) {
        TickRange(host, tick, tick);
    }
    REQUIRE_FALSE(host.Requested().has_value());
    REQUIRE(game::InStepArea(FootOf(host, host.Player()), portal));
    REQUIRE(map.TileAt(FootOf(host, host.Player())) == map.TileAt(portal));
    REQUIRE(host.PlayerRoute().has_value());
    return tick;
}

/// A game on `data` through the logic, its saves and replays in `folder`, whose host, before the logic took it, a route
/// stood the cultivator of in the world portal's step area (IntoStepArea()), paused there; REQUIREs it.
std::unique_ptr<test::Session> PausedInStepArea(const std::filesystem::path& folder, const core::GameData& data) {
    auto session = std::make_unique<test::Session>(folder, game::WORLD_SCENE, data, [&data](game::Host& host) {
        const std::optional<core::Vec2> portal = host.Portal();
        REQUIRE(portal.has_value());
        static_cast<void>(IntoStepArea(host, *data.world, portal.value_or(core::Vec2{})));
        return true;
    });
    REQUIRE(session->started);
    const std::optional<core::Vec2> portal = session->host.Portal();
    REQUIRE(portal.has_value());
    REQUIRE(game::InStepArea(FootOf(session->host, session->host.Player()), portal.value_or(core::Vec2{})));
    session->Send(core::ActionKind::TogglePause);
    session->Burst(1);
    REQUIRE(session->paused);
    return session;
}

TEST_CASE("a route paused with the cultivator in the portal's step area holds it there") {
    const core::GameData data = test::ShippedData();
    const Folder folder{ "step_area_route" };
    const std::unique_ptr<test::Session> session = PausedInStepArea(folder.Path(), data);
    const core::Vec2 foot = FootOf(session->host, session->host.Player());

    // Held on its route by the pause, it no more steps through than its route would.
    session->Burst(PAUSED_TICKS);
    CHECK(session->shown.stage == core::SceneStage::Running); // no scene change asked for
    CHECK(session->host.Current().key == game::WORLD_SCENE);
    CHECK(session->host.PlayerRoute().has_value());
    CHECK(SamePoint(FootOf(session->host, session->host.Player()), foot));
}

TEST_CASE("a walk-to onto the tile it stands on, in the portal's step area, stops it there and stays on the world map") {
    const core::GameData data = test::ShippedData();
    const core::WorldMap& map = *data.world;
    game::Host host(test::TestManifest(), game::WORLD_SCENE, data);
    const std::optional<core::Vec2> portal = host.Portal();
    REQUIRE(portal.has_value());
    const core::Vec2 point = portal.value_or(core::Vec2{});
    u64 tick = IntoStepArea(host, map, point);
    const core::Vec2 foot = FootOf(host, host.Player());

    // The click ends the route, so nothing moved the cultivator, standing in the step area, this tick.
    WalkTo(host, tick++, map.TileCentre(map.TileAt(point)));
    CHECK_FALSE(host.Requested().has_value());
    CHECK_FALSE(host.PlayerRoute().has_value());
    CHECK(SamePoint(FootOf(host, host.Player()), foot));
    TickRange(host, tick, tick + 1);
    CHECK_FALSE(host.Requested().has_value());
}

TEST_CASE("a walk-to onto the tile it stands on, in the portal's step area, while paused stays on the world map") {
    const core::GameData data = test::ShippedData();
    const core::WorldMap& map = *data.world;
    game::Host host(test::TestManifest(), game::WORLD_SCENE, data);
    const std::optional<core::Vec2> portal = host.Portal();
    REQUIRE(portal.has_value());
    const core::Vec2 point = portal.value_or(core::Vec2{});
    const u64 tick = IntoStepArea(host, map, point);

    // Paused, the logic hands the walk-to to the host to decide, ticking nothing.
    const std::array<core::Action, 1> walk{ { { .kind = core::ActionKind::WalkTo,
                                                .point = map.TileCentre(map.TileAt(point)) } } };
    CHECK(host.Decide(At(tick), walk));
    CHECK_FALSE(host.Requested().has_value());
    CHECK_FALSE(host.PlayerRoute().has_value());
    TickRange(host, tick, tick + 1); // resumed, standing in the step area
    CHECK_FALSE(host.Requested().has_value());
}

TEST_CASE("held movement while paused, in the portal's step area, stays on the world map") {
    const core::GameData data = test::ShippedData();
    const Folder folder{ "step_area_held" };
    const std::unique_ptr<test::Session> session = PausedInStepArea(folder.Path(), data);
    const core::Vec2 foot = FootOf(session->host, session->host.Player());

    // The pause holds the cultivator where it stands, so the key moves nothing across the step area.
    session->Hold({ .x = 1.0F, .y = 0.0F });
    session->Burst(PAUSED_TICKS);
    CHECK(session->shown.stage == core::SceneStage::Running); // no scene change asked for
    CHECK(session->host.Current().key == game::WORLD_SCENE);
    CHECK(SamePoint(FootOf(session->host, session->host.Player()), foot));
}

TEST_CASE("held movement from inside the portal's step area enters it, and the return is to the portal tile's centre") {
    const core::GameData data = test::ShippedData();
    const core::WorldMap& map = *data.world;
    game::Host host(test::TestManifest(), game::WORLD_SCENE, data);
    const std::optional<core::Vec2> portal = host.Portal();
    REQUIRE(portal.has_value());
    const core::Vec2 point = portal.value_or(core::Vec2{});
    u64 tick = IntoStepArea(host, map, point);

    TickRange(host, tick, tick, { .move = { .x = 1.0F } });
    ++tick;
    REQUIRE(host.Requested().has_value());
    host.EnterScene();
    for (std::size_t cycled = 0; cycled < game::Scenes().size() && host.Current().key != game::WORLD_SCENE; ++cycled) {
        TickWith(host, tick++, core::ActionKind::CycleScene);
        host.EnterScene();
    }
    REQUIRE(host.Current().key == game::WORLD_SCENE);
    // Where it stood before the step lay in the step area, so it comes back beside the portal, not to the start city.
    CHECK(SamePoint(FootOf(host, host.Player()), map.TileCentre(map.TileAt(point))));
    TickRange(host, tick, tick);
    CHECK_FALSE(host.Requested().has_value());
}

TEST_CASE("a walk-to onto the portal's own tile stops at its centre on the world map") {
    const core::GameData data = test::ShippedData();
    const core::WorldMap& map = *data.world;
    game::Host host(test::TestManifest(), game::WORLD_SCENE, data);
    const std::optional<core::Vec2> portal = host.Portal();
    REQUIRE(portal.has_value());
    const core::Vec2 point = portal.value_or(core::Vec2{});
    const u32 portalTile = map.TileAt(point);
    // From the tile down and left of the portal's: the diagonal onto its centre crosses the step area on the way in.
    const u32 from = TileFrom(map, portalTile, -1, 1);
    u64 tick = WalkToEnd(host, 1, map.TileCentre(from));
    REQUIRE_FALSE(host.Requested().has_value());
    REQUIRE(map.TileAt(FootOf(host, host.Player())) == from);
    REQUIRE(game::InStepArea(NearestOnRun(FootOf(host, host.Player()), map.TileCentre(portalTile), point), point));

    tick = WalkToEnd(host, tick, map.TileCentre(portalTile));
    CHECK_FALSE(host.Requested().has_value());
    CHECK(SamePoint(FootOf(host, host.Player()), map.TileCentre(portalTile)));
    CHECK_FALSE(host.PlayerRoute().has_value());
    TickRange(host, tick, tick); // standing on its tile's centre, off the step area
    CHECK_FALSE(host.Requested().has_value());
}

/// A game on the small map through the logic, its saves and replays in `folder`, whose cultivator, alone, set out from
/// the first road's first city on world tick TRAVEL_CLOCK on a walk-to towards the first road's ROUTE_TILES'th tile and
/// has walked WALKED ticks of it; REQUIREs the route.
std::unique_ptr<test::Session> WalkingAlongTheRoad(const std::filesystem::path& folder, const core::GameData& data) {
    const core::WorldMap& map = *data.world;
    const core::Vec2 home = map.TileCentre(FirstRoad(map).tiles.front());
    auto session =
        std::make_unique<test::Session>(folder, test::LoneCultivatorSave(data, home, { .ticks = TRAVEL_CLOCK }), data);
    REQUIRE(session->started);
    session->WalkTo(map.TileCentre(RouteRoad(map)[ROUTE_TILES]));
    session->Burst(WALKED);
    REQUIRE(session->host.PlayerRoute().has_value());
    return session;
}

TEST_CASE("the paused game holds the cultivator on its route") {
    const core::GameData data = test::SmallData();
    const core::WorldMap& map = *data.world;
    const Folder folder{ "route_held" };
    const std::unique_ptr<test::Session> session = WalkingAlongTheRoad(folder.Path(), data);
    const core::StableId player = session->host.Player();
    const core::Leg leg =
        LegTo(map, map.TileCentre(FirstRoad(map).tiles.front()), map.TileCentre(RouteRoad(map)[ROUTE_TILES]), TRAVEL_CLOCK);
    REQUIRE(leg.arrive[1] > WALKED + 1);
    const core::Vec2 held = core::Where(map, leg, static_cast<i64>(TRAVEL_CLOCK + WALKED));
    REQUIRE(SamePoint(BodyOf(session->host, player).current, held));

    // Paused, it stands, its route held.
    constexpr u64 PAUSED = 5;
    session->Send(core::ActionKind::TogglePause);
    session->Burst(PAUSED);
    REQUIRE(session->paused);
    CHECK(SamePoint(BodyOf(session->host, player).current, held));
    CHECK(session->host.PlayerRoute().has_value());
    const bool fromHeld = RouteIs(session->route, map, held, leg, 1);
    CHECK(fromHeld);

    // Resumed, it goes on from there.
    session->Send(core::ActionKind::TogglePause);
    session->Burst(1);
    CHECK(SamePoint(BodyOf(session->host, player).previous, held));
    CHECK(SamePoint(BodyOf(session->host, player).current, core::Where(map, leg, static_cast<i64>(TRAVEL_CLOCK + WALKED + 1))));
}

TEST_CASE("held movement while the game is paused ends no route") {
    const core::GameData data = test::SmallData();
    const Folder folder{ "route_held_key" };
    const std::unique_ptr<test::Session> session = WalkingAlongTheRoad(folder.Path(), data);
    const core::StableId player = session->host.Player();
    const core::Vec2 there = FootOf(session->host, player);

    // Paused, the held direction ends nothing, and the cultivator stands.
    constexpr u64 PAUSED = 5;
    session->Send(core::ActionKind::TogglePause);
    session->Hold(HELD_RIGHT.move);
    session->Burst(PAUSED);
    REQUIRE(session->paused);
    CHECK(session->host.PlayerRoute().has_value());
    CHECK(SamePoint(FootOf(session->host, player), there));
    CHECK_FALSE(session->route.empty());

    // Resumed with it still held, it walks where the held input points, not along the old route.
    session->Send(core::ActionKind::TogglePause);
    session->Burst(1);
    const core::Vec2 walked = there + core::Vec2{ .x = data.cultivator.walkSpeed };
    CHECK_FALSE(session->host.PlayerRoute().has_value());
    CHECK(SamePoint(BodyOf(session->host, player).previous, there));
    CHECK(SamePoint(BodyOf(session->host, player).current, walked));
}

/// A world loaded `before` ticks ahead of the first month's end with the player's cultivator walking a route along the
/// first road, set out on tick 1, and that route's leg.
std::pair<TravelWorld, core::Leg> WalkingBeforeMonthEnd(u64 before) {
    TravelWorld world = TravelWorldOf({}, true, game::TICKS_PER_MONTH - before);
    const core::WorldMap& map = *world.map;
    const core::Leg leg = LegTo(
        map, FootOf(*world.host, world.player), map.TileCentre(RouteRoad(map)[ROUTE_TILES]), game::TICKS_PER_MONTH - before
    );
    REQUIRE(core::EndTick(leg) > static_cast<i64>(game::TICKS_PER_MONTH + 1)); // still walking past the step
    WalkTo(*world.host, 1, map.TileCentre(leg.tiles.back()));
    return { std::move(world), leg };
}

TEST_CASE("the automatic month step and an early one carry the cultivator on along its route") {
    constexpr u64 MONTH = game::TICKS_PER_MONTH;
    constexpr u64 BEFORE_MONTH = 40;
    {
        // The clock reaches the month's end on tick BEFORE_MONTH and waits there for the step.
        const auto [world, leg] = WalkingBeforeMonthEnd(BEFORE_MONTH);
        const core::WorldMap& map = *world.map;
        TickRange(*world.host, 2, BEFORE_MONTH);
        REQUIRE(world.host->MonthDue());
        const core::Vec2 due = core::Where(map, leg, static_cast<i64>(MONTH));
        TickRange(*world.host, BEFORE_MONTH + 1, BEFORE_MONTH + 2);
        CHECK(SamePoint(BodyOf(*world.host, world.player).previous, due)); // it stands while the step is due
        CHECK(SamePoint(BodyOf(*world.host, world.player).current, due));
        CHECK(world.host->PlayerRoute().has_value());
        StepMonthFrozen(*world.host, BEFORE_MONTH + 3);
        CHECK(SamePoint(FootOf(*world.host, world.player), due));
        TickRange(*world.host, BEFORE_MONTH + 3, BEFORE_MONTH + 3);
        CHECK(SamePoint(BodyOf(*world.host, world.player).previous, due));
        CHECK(SamePoint(BodyOf(*world.host, world.player).current, core::Where(map, leg, static_cast<i64>(MONTH + 1))));
    }
    {
        // M mid-route, unpaused, lands it where the new tick puts it, still on its way.
        const auto [world, leg] = WalkingBeforeMonthEnd(BEFORE_MONTH);
        const core::WorldMap& map = *world.map;
        TickRange(*world.host, 2, WALKED);
        StepMonthFrozen(*world.host, WALKED + 1);
        REQUIRE(world.host->WorldTicks() == MONTH);
        const core::Vec2 stepped = core::Where(map, leg, static_cast<i64>(MONTH));
        CHECK(SamePoint(BodyOf(*world.host, world.player).previous, stepped));
        CHECK(SamePoint(BodyOf(*world.host, world.player).current, stepped));
        CHECK(world.host->PlayerRoute().has_value());
        TickRange(*world.host, WALKED + 1, WALKED + 1);
        CHECK(SamePoint(BodyOf(*world.host, world.player).previous, stepped));
        CHECK(SamePoint(BodyOf(*world.host, world.player).current, core::Where(map, leg, static_cast<i64>(MONTH + 1))));
    }
}

TEST_CASE("a month step past the end of the cultivator's route leaves it on the route's last tile, the route done") {
    constexpr u64 MONTH = game::TICKS_PER_MONTH;
    constexpr u64 BEFORE_MONTH = 40;
    const TravelWorld world = TravelWorldOf({}, true, MONTH - BEFORE_MONTH);
    const core::WorldMap& map = *world.map;
    const core::Vec2 start = FootOf(*world.host, world.player);
    const core::Leg leg = LegTo(map, start, map.TileCentre(RouteRoad(map)[ROUTE_TILES]), MONTH - BEFORE_MONTH);
    REQUIRE(core::EndTick(leg) > static_cast<i64>(MONTH + 1)); // still walking past the first step
    REQUIRE(core::EndTick(leg) < static_cast<i64>(2 * MONTH));
    WalkTo(*world.host, 1, map.TileCentre(leg.tiles.back()));
    StepMonthFrozen(*world.host, 2);
    REQUIRE(world.host->WorldTicks() == MONTH);
    REQUIRE(world.host->PlayerRoute().has_value());

    StepMonthFrozen(*world.host, 3);
    REQUIRE(world.host->WorldTicks() == 2 * MONTH);
    CHECK(SamePoint(BodyOf(*world.host, world.player).previous, map.TileCentre(leg.tiles.back())));
    CHECK(SamePoint(BodyOf(*world.host, world.player).current, map.TileCentre(leg.tiles.back())));
    CHECK_FALSE(world.host->PlayerRoute().has_value());
}

TEST_CASE("leaving the world map drops the route") {
    const TravelWorld world = TravelWorldOf({}, true);
    const core::WorldMap& map = *world.map;
    WalkTo(*world.host, 1, map.TileCentre(RouteRoad(map)[ROUTE_TILES]));
    TickRange(*world.host, 2, WALKED);
    REQUIRE(world.host->PlayerRoute().has_value());
    const u64 clock = world.host->WorldTicks();

    TickWith(*world.host, WALKED + 1, core::ActionKind::CycleScene);
    world.host->EnterScene();
    REQUIRE(world.host->Current().key == game::ARENA_SCENE);
    CHECK_FALSE(world.host->PlayerRoute().has_value());
    TickRange(*world.host, WALKED + 2, WALKED + 3);

    // Back round to the world map: still none, and the clock stood still all the way.
    u64 tick = WALKED + 4;
    while (world.host->Current().key != game::WORLD_SCENE) {
        TickWith(*world.host, tick++, core::ActionKind::CycleScene);
        world.host->EnterScene();
    }
    CHECK_FALSE(world.host->PlayerRoute().has_value());
    CHECK(world.host->WorldTicks() == clock);
    CHECK(PublishedSnapshot(*world.host).route.empty());
}

/// The small test data on tiles of `tileSize` with the cultivator's sight cut to `sight`, so a walk along its top row leaves
/// tiles unexplored.
core::GameData SmallDataSeeing(u32 sight, f32 tileSize = test::small::TILE) {
    core::GameData data = test::SmallData(false, tileSize);
    data.cultivator.sight = sight;
    return data;
}

using test::Diamonds;
using test::ExploredCount;
using test::ExploredOf;

/// A rectangle of no size on `tile`'s centre of `map`: Host::Explore() of it explores that tile alone.
core::Rect OnTile(const core::WorldMap& map, u32 tile) {
    const core::Vec2 centre = map.TileCentre(tile);
    return { .min = centre, .max = centre };
}

TEST_CASE("a new game explores the start diamond and nothing else") {
    const core::GameData data = test::SmallData();
    const core::WorldMap& map = *data.world;
    const game::Host host(test::TestManifest(), game::WORLD_SCENE, data);
    CHECK(host.SightRadius() == data.cultivator.sight);
    const std::vector<u32> start{ map.TileAt(map.StartCentre()) };
    const std::vector<u64> diamond = Diamonds(map, start, data.cultivator.sight);
    CHECK(ExploredOf(host) == diamond);
    // The start city lies in the map's corner, so the diamond is clipped to the 9 tiles within 3 of it.
    CHECK(ExploredCount(host.ExploredTiles()) == 9);

    // A game that has never shown the map has explored nothing, and one without the map has no tiles to explore.
    const game::Host arena(test::TestManifest(), game::ARENA_SCENE, data);
    CHECK(ExploredCount(arena.ExploredTiles()) == 0);
    CHECK(arena.ExploredTiles().size() == core::FogWords(test::small::TILES));
    const game::Host mapless(test::TestManifest());
    CHECK(mapless.ExploredTiles().empty());
    CHECK(mapless.SightRadius() == 0);
}

TEST_CASE("walking a route explores within sight of every tile on it") {
    const core::GameData data = SmallDataSeeing(1);
    const core::WorldMap& map = *data.world;
    game::Host host(test::TestManifest(), game::WORLD_SCENE, data);
    WalkTo(host, 1, map.TileCentre(test::small::COLUMNS - 1)); // along the top row to its far end
    const core::Leg leg = RouteLegOf(host);
    REQUIRE(leg.tiles.size() == test::small::COLUMNS);
    const auto end = static_cast<u64>(core::EndTick(leg));

    // As its foot first stands on the route's fourth tile: round the tiles it passed and that one, nothing ahead.
    constexpr std::size_t FOURTH = 3;
    u64 tick = 2;
    for (; tick <= end && map.TileAt(FootOf(host, host.Player())) != leg.tiles[FOURTH]; ++tick) {
        TickRange(host, tick, tick);
    }
    REQUIRE(map.TileAt(FootOf(host, host.Player())) == leg.tiles[FOURTH]);
    CHECK(ExploredOf(host) == Diamonds(map, std::span{ leg.tiles }.first(FOURTH + 1), 1));

    // At its end: round every tile of the route, and the bottom row beyond sight left under cloud.
    TickRange(host, tick, end);
    REQUIRE_FALSE(host.PlayerRoute().has_value());
    CHECK(ExploredOf(host) == Diamonds(map, leg.tiles, 1));
    CHECK_FALSE(core::IsExplored(host.ExploredTiles(), map.TileIndex({ .column = 0, .row = test::small::ROWS - 1 })));
}

TEST_CASE("a month's jump along a route explores every tile it passes") {
    constexpr u64 MONTH = game::TICKS_PER_MONTH;
    constexpr std::size_t FOURTH = 3;
    // The walk sets out a little before the month's end, so the jump carries it past its fourth tile's centre, a quarter
    // of the way on to the fifth: several tiles in one go, and still short of the end.
    const core::GameData probeData = test::SmallData();
    const core::WorldMap& probeMap = *probeData.world;
    const core::Leg probe = LegTo(probeMap, probeMap.StartCentre(), probeMap.TileCentre(test::small::COLUMNS - 1), 0);
    REQUIRE(probe.tiles.size() > FOURTH + 1);
    const u64 walked = probe.arrive[FOURTH] + ((probe.arrive[FOURTH + 1] - probe.arrive[FOURTH]) / 4);
    const TravelWorld world = TravelWorldOf({}, true, MONTH - walked);
    const core::WorldMap& map = *world.map;
    world.host->SetSightRadius(1);
    WalkTo(*world.host, 1, map.TileCentre(test::small::COLUMNS - 1));
    const core::Leg leg = RouteLegOf(*world.host);
    REQUIRE(leg.tiles == probe.tiles);
    const std::vector<u32> first{ leg.tiles.front() };
    REQUIRE(ExploredOf(*world.host) == Diamonds(map, first, 1));

    StepMonthFrozen(*world.host, 2);
    REQUIRE(world.host->WorldTicks() == MONTH);
    REQUIRE(map.TileAt(FootOf(*world.host, world.player)) == leg.tiles[FOURTH]);
    CHECK(ExploredOf(*world.host) == Diamonds(map, std::span{ leg.tiles }.first(FOURTH + 1), 1));

    // The next jump carries it to the route's end, round every tile of it.
    StepMonthFrozen(*world.host, 3);
    REQUIRE_FALSE(world.host->PlayerRoute().has_value());
    CHECK(ExploredOf(*world.host) == Diamonds(map, leg.tiles, 1));
}

TEST_CASE("a grown sight radius explores the new ring at the next tick") {
    const core::GameData data = SmallDataSeeing(1);
    const core::WorldMap& map = *data.world;
    game::Host host(test::TestManifest(), game::WORLD_SCENE, data);
    const std::vector<u32> start{ map.TileAt(map.StartCentre()) };
    const std::vector<u64> before = ExploredOf(host);
    const u64 version = host.FogVersion();

    host.SetSightRadius(2);
    CHECK(host.SightRadius() == 2);
    CHECK(ExploredOf(host) == before); // not until the tick
    CHECK(host.FogVersion() == version);
    TickRange(host, 1, 1);
    CHECK(ExploredOf(host) == Diamonds(map, start, 2));
    CHECK(host.FogVersion() > version);

    // A tick that uncovers nothing new leaves the fog's version alone.
    const u64 grown = host.FogVersion();
    TickRange(host, 2, 2);
    CHECK(host.FogVersion() == grown);
}

TEST_CASE("a dev scene's world has no explored tiles and leaves the game's alone") {
    game::Host host(test::TestManifest(), game::WORLD_SCENE, test::SmallData());
    const std::vector<u64> explored = ExploredOf(host);
    REQUIRE(ExploredCount(explored) > 0);
    TickWith(host, 1, core::ActionKind::CycleScene);
    host.EnterScene();
    REQUIRE(host.Current().key == game::ARENA_SCENE);
    REQUIRE(host.KeptScratchBase() != nullptr);
    CHECK(host.KeptScratchBase()->explored.empty());
    CHECK(host.KeptScratchBase()->sightRadius == 0);

    // The cultivator walks the arena, and the game's world, set aside, keeps what it had explored.
    constexpr u64 WALK = 20;
    TickRange(host, 2, 1 + WALK, HELD_RIGHT);
    CHECK(ExploredOf(host) == explored);
}

TEST_CASE("coming back to the world map explores round where the cultivator lands") {
    const core::GameData data = SmallDataSeeing(1);
    const core::WorldMap& map = *data.world;
    // A game in the arena whose world, set aside, has explored nothing and keeps a place on the bottom row's far side.
    const std::vector<u32> landing{ map.TileIndex({ .column = test::small::COLUMNS - 2, .row = test::small::ROWS - 1 }) };
    const core::State state{ game::DOMAINS, test::EMPTY_SAVE_SEED };
    const std::vector<std::byte> bytes = test::ArenaSave(
        state,
        {},
        std::nullopt,
        std::nullopt,
        std::nullopt,
        game::ARENA_SCENE,
        game::WORLD_VERSION,
        game::ACTIVE_VERSION,
        {},
        game::Travel{},
        std::nullopt,
        game::Relationships{},
        { .place = map.TileCentre(landing.front()) },
        &data
    );
    game::Host host(test::TestManifest(), game::ARENA_SCENE, data);
    core::Reader reader{ bytes };
    REQUIRE(host.Load(reader, 0));
    host.EnterScene();
    REQUIRE(ExploredCount(host.ExploredTiles()) == 0);

    // Entered, before any tick: round the tile it lands on, and nothing round the start city.
    u64 tick = 1;
    while (host.Current().key != game::WORLD_SCENE) {
        TickWith(host, tick++, core::ActionKind::CycleScene);
        host.EnterScene();
    }
    const u64 version = host.FogVersion();
    REQUIRE(map.TileAt(FootOf(host, host.Player())) == landing.front());
    CHECK(ExploredOf(host) == Diamonds(map, landing, 1));
    CHECK_FALSE(core::IsExplored(host.ExploredTiles(), map.TileAt(map.StartCentre())));

    // Each scene entered counts a new fog version, as the publish must hand the fog on again.
    TickWith(host, tick++, core::ActionKind::CycleScene);
    host.EnterScene();
    CHECK(host.FogVersion() > version);
}

TEST_CASE("leaving the world map through its portal and coming back keeps the explored tiles and explores the landing") {
    const core::GameData data = SmallDataSeeing(1, PORTAL_TILE);
    const core::WorldMap& map = *data.world;
    game::Host host(test::TestManifest(), game::WORLD_SCENE, data);
    std::vector<core::Event> events;
    // A step out to a tile of its own, then one onto the portal, which keeps that tile's centre as where it comes back.
    const std::vector<u32> landing{ map.TileIndex({ .column = 3, .row = 1 }) };
    StepTo(host, 1, map.TileCentre(landing.front()), events);
    const std::vector<u64> before = ExploredOf(host);
    REQUIRE(core::IsExplored(before, landing.front()));
    const std::optional<core::Vec2> worldPortal = host.Portal();
    REQUIRE(worldPortal.has_value());
    StepTo(host, 2, worldPortal.value_or(core::Vec2{}), events);
    REQUIRE(host.Requested().has_value());
    host.EnterScene();
    REQUIRE(host.Current().key == game::ARENA_SCENE);
    CHECK(ExploredOf(host) == before);

    // Its sight grows while it is away, then the arena's and the stress arena's portals lead back to the world.
    host.SetSightRadius(2);
    u64 tick = 3;
    while (host.Current().key != game::WORLD_SCENE) {
        const std::optional<core::Vec2> portal = host.Portal();
        REQUIRE(portal.has_value());
        StepTo(host, tick++, portal.value_or(core::Vec2{}), events);
        REQUIRE(host.Requested().has_value());
        host.EnterScene();
    }
    REQUIRE(map.TileAt(FootOf(host, host.Player())) == landing.front());

    // Entered, before any tick: what it had explored, and the grown diamond round where it landed.
    std::vector<u64> expected = Diamonds(map, landing, 2);
    for (std::size_t word = 0; word < expected.size(); ++word) {
        expected[word] |= before[word];
    }
    CHECK(ExploredOf(host) == expected);
}

TEST_CASE("the world's hash changes with an explored tile and with the radius") {
    const core::GameData data = SmallDataSeeing(1);
    const core::WorldMap& map = *data.world;
    game::Host host(test::TestManifest(), game::WORLD_SCENE, data);
    const u32 far = map.TileIndex({ .column = test::small::COLUMNS - 1, .row = test::small::ROWS - 1 });
    REQUIRE_FALSE(core::IsExplored(host.ExploredTiles(), far));
    const u64 unexplored = host.WorldHash();
    const u64 version = host.FogVersion();

    host.Explore(OnTile(map, far));
    CHECK(core::IsExplored(host.ExploredTiles(), far));
    CHECK(ExploredCount(host.ExploredTiles()) == 4); // the start's diamond of 3, and that tile alone
    const u64 explored = host.WorldHash();
    CHECK(explored != unexplored);
    CHECK(host.FogVersion() > version);

    // A tile explored already changes nothing.
    const u64 exploredVersion = host.FogVersion();
    host.Explore(OnTile(map, far));
    CHECK(host.WorldHash() == explored);
    CHECK(host.FogVersion() == exploredVersion);

    host.SetSightRadius(2);
    CHECK(host.WorldHash() != explored);
}

TEST_CASE("exploring an area explores every tile it covers, edges included, and none off the map") {
    const core::GameData data = SmallDataSeeing(0);
    const core::WorldMap& map = *data.world;
    game::Host host(test::TestManifest(), game::WORLD_SCENE, data);
    REQUIRE(ExploredCount(host.ExploredTiles()) == 1); // the start's own tile

    // From the bottom row's second tile's centre to the third's left edge: both tiles.
    const u32 second = map.TileIndex({ .column = 1, .row = test::small::ROWS - 1 });
    const u32 third = map.TileIndex({ .column = 2, .row = test::small::ROWS - 1 });
    const core::Vec2 edge{ .x = 2.0F * test::small::TILE, .y = map.TileCentre(third).y };
    host.Explore({ .min = map.TileCentre(second), .max = edge });
    CHECK(core::IsExplored(host.ExploredTiles(), second));
    CHECK(core::IsExplored(host.ExploredTiles(), third));
    CHECK(ExploredCount(host.ExploredTiles()) == 3);

    // An area wholly off the map, or not a number, explores nothing.
    host.Explore({ .min = { .x = -2.0F * test::small::TILE, .y = 0.0F }, .max = { .x = -test::small::TILE, .y = 0.0F } });
    constexpr f32 NOT_A_NUMBER = std::numeric_limits<f32>::quiet_NaN();
    host.Explore({ .min = { .x = NOT_A_NUMBER, .y = 0.0F }, .max = { .x = NOT_A_NUMBER, .y = 0.0F } });
    CHECK(ExploredCount(host.ExploredTiles()) == 3);
}

TEST_CASE("walkers beyond sight's ring aren't published, those in sight and on the ring are") {
    const Road road = FirstRoad(*test::SmallWorld());
    const auto clock = static_cast<i64>(TRAVEL_CLOCK);
    // Each stands on the top row's tile 3, 4 or 5 columns from the cultivator's, the first: in sight, on the ring just
    // beyond it, and past that.
    constexpr std::array<u32, 3> COLUMNS{ 3, 4, 5 };
    const std::array<Departure, 3> departures{ {
        { .tick = clock - i64{ road.arrive.at(COLUMNS[0]) } },
        { .tick = clock - i64{ road.arrive.at(COLUMNS[1]) } },
        { .tick = clock - i64{ road.arrive.at(COLUMNS[2]) } },
    } };
    const TravelWorld world = TravelWorldOf(departures, true);
    const core::WorldMap& map = *world.map;
    REQUIRE(world.host->SightRadius() == 3);
    REQUIRE(map.TileAt(FootOf(*world.host, world.player)) == map.TileIndex({ .column = 0, .row = 0 }));
    for (std::size_t index = 0; index < COLUMNS.size(); ++index) {
        const core::Vec2 foot = core::Where(map, world.journeys[index], clock);
        REQUIRE(map.TileAt(foot) == map.TileIndex({ .column = COLUMNS[index], .row = 0 }));
    }
    const core::Snapshot snapshot = PublishedSnapshot(*world.host, world.host->View());
    CHECK(Shows(snapshot, world.journeys[0].members.front()));
    CHECK(Shows(snapshot, world.journeys[1].members.front()));
    CHECK_FALSE(Shows(snapshot, world.journeys[2].members.front()));
}

TEST_CASE("with the debug sight every walker in view is published") {
    const Road road = FirstRoad(*test::SmallWorld());
    const auto clock = static_cast<i64>(TRAVEL_CLOCK);
    // One just setting out beside the cultivator, one 5 tiles off, past sight's ring.
    const std::array<Departure, 2> departures{ { { .tick = clock - JUST_LEFT },
                                                 { .tick = clock - i64{ road.arrive.at(5) } } } };
    const TravelWorld world = TravelWorldOf(departures, true);
    const core::StableId near = world.journeys[0].members.front();
    const core::StableId far = world.journeys[1].members.front();
    REQUIRE_FALSE(Shows(PublishedSnapshot(*world.host, world.host->View()), far));

    world.host->SetDebugSight(true);
    const core::Snapshot whole = PublishedSnapshot(*world.host, world.host->View());
    CHECK(Shows(whole, near));
    CHECK(Shows(whole, far));
    CHECK(whole.fog.debugSight);
    // The view still culls.
    const core::Snapshot home = PublishedSnapshot(*world.host, NearHome(*world.map));
    CHECK(Shows(home, near));
    CHECK_FALSE(Shows(home, far));

    // With no cultivator to see them, only the debug sight shows them.
    const TravelWorld alone = TravelWorldOf(departures);
    CHECK(Shows(PublishedSnapshot(*alone.host, alone.host->View()), alone.journeys[1].members.front()));
    alone.host->SetDebugSight(false);
    const core::Snapshot unseen = PublishedSnapshot(*alone.host, alone.host->View());
    CHECK_FALSE(Shows(unseen, alone.journeys[0].members.front()));
    CHECK_FALSE(Shows(unseen, alone.journeys[1].members.front()));
    CHECK(unseen.fog.on);
    CHECK(unseen.fog.playerTile == std::nullopt);
}

TEST_CASE("walkers and their shadows and labels are flagged to fade with sight") {
    const std::array<Departure, 1> departures{ { { .tick = static_cast<i64>(TRAVEL_CLOCK) - JUST_LEFT } } };
    const TravelWorld world = TravelWorldOf(departures, true);
    const std::shared_ptr<const core::Manifest> manifest = test::TestManifest();
    const core::StableId traveller = world.journeys.front().members.front();
    const core::Vec2 foot = core::Where(*world.map, world.journeys.front(), static_cast<i64>(TRAVEL_CLOCK));
    const core::Snapshot snapshot = PublishedSnapshot(*world.host, NearHome(*world.map));

    CHECK(InstanceOf(snapshot, traveller).flags == core::INSTANCE_SIGHT_FADE);
    const core::Instance shadow = core::MakeInstance(
        *manifest, { .sprite = SpriteId::Shadow, .previous = foot, .current = foot, .flags = core::INSTANCE_SIGHT_FADE }
    );
    CHECK(std::ranges::any_of(snapshot.instances, [&](const core::Instance& drawn) { return SameInstance(drawn, shadow); }));
    const core::TextItem label = LabelOf(snapshot, traveller);
    CHECK(label.fog == core::TextFog::Sight);
    CHECK(label.current.y + label.height == doctest::Approx(foot.y)); // anchor and height reach its foot

    // The cultivator, whose sight it is, never fades.
    CHECK(InstanceOf(snapshot, world.player).flags == 0);
    CHECK(LabelOf(snapshot, world.player).fog == core::TextFog::None);
}

TEST_CASE("the fog in the snapshot follows exploring") {
    constexpr u64 MOST_TICKS = 1'000; // far more than a tile's walk
    const core::GameData data = SmallDataSeeing(1);
    const core::WorldMap& map = *data.world;
    game::Host host(test::TestManifest(), game::WORLD_SCENE, data);
    const u32 start = map.TileIndex({ .column = 0, .row = 0 });
    const u32 next = map.TileIndex({ .column = 1, .row = 0 });
    const core::Snapshot first = PublishedSnapshot(host);
    CHECK(first.fog.on);
    CHECK(first.fog.version == host.FogVersion());
    CHECK(std::ranges::equal(first.fog.explored, host.ExploredTiles()));
    CHECK(first.fog.playerTile == std::optional{ start });
    CHECK(first.fog.sightRadius == 1);
    CHECK_FALSE(first.fog.debugSight);

    // A step onto the next tile uncovers the one beyond it.
    u64 tick = 1;
    for (; tick <= MOST_TICKS && map.TileAt(FootOf(host, host.Player())) != next; ++tick) {
        TickRange(host, tick, tick, HELD_RIGHT);
    }
    REQUIRE(map.TileAt(FootOf(host, host.Player())) == next);
    const core::Snapshot onward = PublishedSnapshot(host);
    CHECK(onward.fog.version > first.fog.version);
    CHECK(std::ranges::equal(onward.fog.explored, host.ExploredTiles()));
    CHECK(onward.fog.explored != first.fog.explored);
    CHECK(onward.fog.playerTile == std::optional{ next });

    // A step back within explored land uncovers nothing.
    const u64 back = tick + MOST_TICKS;
    for (; tick <= back && map.TileAt(FootOf(host, host.Player())) != start; ++tick) {
        TickRange(host, tick, tick, HELD_LEFT);
    }
    REQUIRE(map.TileAt(FootOf(host, host.Player())) == start);
    const core::Snapshot home = PublishedSnapshot(host);
    CHECK(home.fog.version == onward.fog.version);
    CHECK(home.fog.explored == onward.fog.explored);
    CHECK(home.fog.playerTile == std::optional{ start });
}

TEST_CASE("debug sight changes no state: the same ticks hash alike with it on and off") {
    constexpr u64 TICKS = 300;
    // The ticks the debug sight goes on and off again for one host, mid-route with the walker selected.
    constexpr u64 SIGHT_ON = 100;
    constexpr u64 SIGHT_OFF = 200;
    const std::array<Departure, 1> departures{ { { .tick = static_cast<i64>(TRAVEL_CLOCK) - JUST_LEFT } } };
    const TravelWorld seen = TravelWorldOf(departures, true);
    const TravelWorld shown = TravelWorldOf(departures, true);
    const core::WorldMap& map = *seen.map;
    const core::StableId chosen = seen.journeys.front().members.front();
    // The cultivator walks down to the bottom row while the walker it selects heads east along the top: out of sight.
    const core::Vec2 target = map.TileCentre(map.TileIndex({ .column = 0, .row = test::small::ROWS - 1 }));
    const std::array<core::Action, 1> select{ { { .kind = core::ActionKind::Select, .target = chosen } } };
    for (game::Host* const host : { seen.host.get(), shown.host.get() }) {
        host->SetSightRadius(1);
        WalkTo(*host, 1, target);
        std::vector<core::Event> events;
        host->Tick(At(2), { .actions = select, .held = {} }, events);
        for (u64 tick = 3; tick <= TICKS; ++tick) {
            if (host == shown.host.get() && (tick == SIGHT_ON || tick == SIGHT_OFF)) {
                host->SetDebugSight(tick == SIGHT_ON);
            }
            TickRange(*host, tick, tick);
            static_cast<void>(PublishedSnapshot(*host, host->View()));
        }
    }
    CHECK(seen.host->StateHash() == shown.host->StateHash());
    CHECK(seen.host->Selected() == chosen);
    CHECK(shown.host->Selected() == chosen);
    // Out of sight, the walker is kept selected though it isn't drawn, and the debug sight draws it again.
    CHECK_FALSE(Shows(PublishedSnapshot(*seen.host, seen.host->View()), chosen));
    CHECK_FALSE(Shows(PublishedSnapshot(*shown.host, shown.host->View()), chosen));
    shown.host->SetDebugSight(true);
    CHECK(Shows(PublishedSnapshot(*shown.host, shown.host->View()), chosen));
}

// How far the cultivator walks a tick in the tests of its walk.
constexpr f32 CULTIVATOR_SPEED = 4.0F;

/// The cultivator's walk, its 8 frames each shown for 14 world units walked, beside the villager's (VillagerWalks()).
std::shared_ptr<const core::Animations> CultivatorWalks() {
    constexpr f32 STRIDE = 14.0F;
    core::Animations animations = *VillagerWalks();
    animations.walks.push_back(
        { .standing = SpriteId::Cultivator,
          .frames = { SpriteId::CultivatorWalk0,
                      SpriteId::CultivatorWalk1,
                      SpriteId::CultivatorWalk2,
                      SpriteId::CultivatorWalk3,
                      SpriteId::CultivatorWalk4,
                      SpriteId::CultivatorWalk5,
                      SpriteId::CultivatorWalk6,
                      SpriteId::CultivatorWalk7 },
          .stride = STRIDE }
    );
    return std::make_shared<const core::Animations>(std::move(animations));
}

/// An arena whose cultivator walks CULTIVATOR_SPEED a tick, drawn by `animations`.
std::unique_ptr<game::Host> WalkingArena(const std::shared_ptr<const core::Animations>& animations = CultivatorWalks()) {
    core::GameData data = game::BuiltInData();
    data.cultivator.walkSpeed = CULTIVATOR_SPEED;
    auto host = std::make_unique<game::Host>(test::TestManifest(), game::ARENA_SCENE, data);
    host->SetAnimations(animations);
    return host;
}

/// The player's cultivator as `host` draws it now.
core::Instance PlayerDrawn(game::Host& host) {
    return InstanceOf(PublishedSnapshot(host), host.Player());
}

/// Whether `host`'s cultivator is dashing.
bool Dashes(const game::Host& host) {
    const core::Domain& active = host.State()[game::ACTIVE];
    return active.Entities().all_of<game::Dashing>(active.Find(host.Player()));
}

constexpr core::HeldInput HELD_UP{ .move = { .x = 0.0F, .y = -1.0F } };

TEST_CASE("the cultivator's held walk picks frames by distance") {
    // Its first frame shows for the first 14 units, its second for the next 14.
    constexpr f64 THREE_TICKS = 12.0;
    constexpr f64 FOUR_TICKS = 16.0;
    const std::unique_ptr<game::Host> host = WalkingArena();
    TickRange(*host, 1, 3, HELD_RIGHT);
    CHECK(host->PlayerWalk().distance == THREE_TICKS);
    CHECK(host->PlayerWalk().moving);
    const core::Snapshot three = PublishedSnapshot(*host);
    CHECK(Draws(InstanceOf(three, host->Player()), SpriteId::CultivatorWalk0));
    CHECK_FALSE(Mirrored(InstanceOf(three, host->Player())));
    // The crowd wandering round it has a clip in the table too, but only the cultivator walks by one.
    REQUIRE(std::ranges::any_of(three.instances, [](const core::Instance& instance) {
        return Draws(instance, SpriteId::Villager);
    }));
    CHECK(WalkFrames(three).first == 0);

    TickRange(*host, 4, 4, HELD_RIGHT);
    CHECK(host->PlayerWalk().distance == FOUR_TICKS);
    const core::Instance four = PlayerDrawn(*host);
    CHECK(Draws(four, SpriteId::CultivatorWalk1));
    CHECK_FALSE(Mirrored(four));
}

TEST_CASE("it turns with held movement and keeps its facing") {
    const std::unique_ptr<game::Host> host = WalkingArena();
    TickRange(*host, 1, 1, HELD_LEFT);
    CHECK(Mirrored(PlayerDrawn(*host)));

    // Straight up: no step left or right to turn it by.
    TickRange(*host, 2, 2, HELD_UP);
    const core::Instance upward = PlayerDrawn(*host);
    CHECK(Draws(upward, SpriteId::CultivatorWalk0));
    CHECK(Mirrored(upward));

    TickRange(*host, 3, 3);
    const core::Instance released = PlayerDrawn(*host);
    CHECK(Draws(released, SpriteId::Cultivator));
    CHECK(Mirrored(released));

    // Down and to the right: turned by its step's x, and walked by its whole length, not its x alone.
    constexpr core::HeldInput HELD_DOWN_RIGHT{ .move = { .x = 0.6F, .y = 0.8F } };
    const f64 before = host->PlayerWalk().distance;
    TickRange(*host, 4, 4, HELD_DOWN_RIGHT);
    CHECK(host->PlayerWalk().distance - before == doctest::Approx(CULTIVATOR_SPEED));
    CHECK_FALSE(Mirrored(PlayerDrawn(*host)));
}

TEST_CASE("a cast doesn't turn it") {
    constexpr core::Vec2 RIGHT{ .x = 300.0F };
    const std::unique_ptr<game::Host> host = WalkingArena();
    TickRange(*host, 1, 1, HELD_LEFT);
    REQUIRE(Mirrored(PlayerDrawn(*host)));
    const std::array<core::Action, 1> cast{
        { { .kind = core::ActionKind::Cast, .slot = core::Slot::Generator, .point = FootOf(*host, host->Player()) + RIGHT } }
    };
    std::vector<core::Event> events;
    host->Tick(At(2), { .actions = cast, .held = {} }, events);
    const core::Snapshot snapshot = PublishedSnapshot(*host);
    REQUIRE(snapshot.volleys.size() == 1); // the bolt is on its way
    CHECK(Mirrored(InstanceOf(snapshot, host->Player())));
}

TEST_CASE("a dash turns it and holds its frame") {
    constexpr u64 WALKED_LEFT = 5; // 20 units: its second frame
    constexpr u64 MOST_TICKS = 30; // longer than the dash lasts
    constexpr core::Vec2 RIGHT{ .x = 200.0F };
    const std::unique_ptr<game::Host> host = WalkingArena();
    TickRange(*host, 1, WALKED_LEFT, HELD_LEFT);
    const core::Instance before = PlayerDrawn(*host);
    REQUIRE(Mirrored(before));
    REQUIRE(Draws(before, SpriteId::CultivatorWalk1));
    const f64 walked = host->PlayerWalk().distance;
    const core::Vec2 from = FootOf(*host, host->Player());
    const std::array<core::Action, 1> dash{
        { { .kind = core::ActionKind::Cast, .slot = core::Slot::Movement, .point = from + RIGHT } }
    };
    std::vector<core::Event> events;
    // Held left all through: the dash, not the stick, says which way it goes.
    u64 tick = WALKED_LEFT + 1;
    host->Tick(At(tick), { .actions = dash, .held = HELD_LEFT }, events);
    REQUIRE(Dashes(*host));
    for (;;) {
        CAPTURE(tick);
        const core::Instance drawn = PlayerDrawn(*host);
        CHECK_FALSE(Mirrored(drawn));
        CHECK(Draws(drawn, SpriteId::CultivatorWalk1));
        CHECK(host->PlayerWalk().distance == walked);
        if (!Dashes(*host) || tick == MOST_TICKS) {
            break;
        }
        ++tick;
        host->Tick(At(tick), { .actions = {}, .held = HELD_LEFT }, events);
    }
    REQUIRE_FALSE(Dashes(*host));
    CHECK(FootOf(*host, host->Player()).x == doctest::Approx(from.x + RIGHT.x));
    CHECK_FALSE(host->Requested().has_value());
}

// The ticks the cultivator walks east onto the small map's second tile's centre at CULTIVATOR_SPEED.
constexpr u64 EAST_TICKS = static_cast<u64>(test::small::TILE / CULTIVATOR_SPEED);

/// A world whose cultivator, drawn by CultivatorWalks(), has walked east from the home city's tile onto the next tile's
/// centre, held, then set out back west on a walk-to at tick EAST_TICKS + 1.
TravelWorld WalkingWest() {
    TravelWorld world = TravelWorldOf({}, true, TRAVEL_CLOCK, CULTIVATOR_SPEED);
    world.host->SetAnimations(CultivatorWalks());
    TickRange(*world.host, 1, EAST_TICKS, HELD_RIGHT);
    REQUIRE(SamePoint(FootOf(*world.host, world.player), world.map->TileCentre(1)));
    REQUIRE_FALSE(Mirrored(PlayerDrawn(*world.host)));
    WalkTo(*world.host, EAST_TICKS + 1, world.map->TileCentre(0));
    REQUIRE(world.host->PlayerRoute().has_value());
    return world;
}

TEST_CASE("on the world map it walks a route, and holds its frame while the game is paused") {
    constexpr u64 ROUTE_WALK = 10; // ticks: 40 units, about three frames on
    const TravelSave save = TravelSaveOf({}, true, TRAVEL_CLOCK, CULTIVATOR_SPEED);
    const core::WorldMap& map = *save.map;
    const Folder folder{ "walk_frame" };
    test::Session session(folder.Path(), save.bytes, save.data);
    REQUIRE(session.started);
    const std::shared_ptr<const core::Animations> walks = CultivatorWalks();
    const core::WalkClip* const clip = walks->WalkOf(SpriteId::Cultivator);
    REQUIRE(clip != nullptr);
    session.keepSnapshot = true;
    session.ShowView(test::MapArea(map), walks);
    // As WalkingWest(): east onto the next tile's centre, held, then a walk-to back west.
    session.Hold(HELD_RIGHT.move);
    session.Burst(EAST_TICKS);
    REQUIRE(SamePoint(FootOf(session.host, save.player), map.TileCentre(1)));
    session.Hold({});
    session.WalkTo(map.TileCentre(0));
    session.Burst(1);
    REQUIRE(session.host.PlayerRoute().has_value());
    CHECK(Mirrored(InstanceOf(session.snapshot, save.player)));
    const core::Walked setOut = session.host.PlayerWalk();
    const core::Vec2 from = FootOf(session.host, save.player);
    session.Burst(ROUTE_WALK);
    REQUIRE(session.host.PlayerRoute().has_value());
    const core::Walked walked = session.host.PlayerWalk();
    CHECK(walked.moving);
    // Straight along the row, so the way its foot went is how far it walked.
    CHECK(walked.distance - setOut.distance == doctest::Approx(from.x - FootOf(session.host, save.player).x));
    const SpriteId frame = core::PoseSprite(clip, SpriteId::Cultivator, walked.distance, true);
    CHECK(frame != core::PoseSprite(clip, SpriteId::Cultivator, setOut.distance, true));
    const core::Instance drawn = InstanceOf(session.snapshot, save.player);
    CHECK(Draws(drawn, frame));
    CHECK(Mirrored(drawn));

    // Paused, the paused ticks walk it no further: the same frame, facing and place.
    session.Send(core::ActionKind::TogglePause);
    session.Burst(PAUSED_TICKS);
    REQUIRE(session.paused);
    CHECK(SameInstance(InstanceOf(session.snapshot, save.player), drawn));
    CHECK(session.host.PlayerWalk().distance == walked.distance);
}

TEST_CASE("M's jump stands the cultivator, keeping its walk and facing") {
    const TravelWorld world = WalkingWest();
    game::Host& host = *world.host;
    TickRange(host, EAST_TICKS + 2, EAST_TICKS + 3);
    const core::Walked before = host.PlayerWalk();
    REQUIRE(before.moving);
    REQUIRE(before.facesLeft);
    StepMonthFrozen(host, EAST_TICKS + 4);
    const core::Instance jumped = PlayerDrawn(host);
    CHECK(Draws(jumped, SpriteId::Cultivator));
    CHECK(Mirrored(jumped));
    CHECK_FALSE(host.PlayerWalk().moving);
    CHECK(host.PlayerWalk().distance == before.distance);
}

TEST_CASE("held movement taking over a route walks on from the route's walk") {
    const TravelWorld world = WalkingWest();
    game::Host& host = *world.host;
    TickRange(host, EAST_TICKS + 2, EAST_TICKS + 3);
    const core::Walked onRoute = host.PlayerWalk();
    REQUIRE(onRoute.facesLeft);
    // Straight up, which ends the route and gives no step left or right to turn it by.
    TickRange(host, EAST_TICKS + 4, EAST_TICKS + 4, HELD_UP);
    REQUIRE_FALSE(host.PlayerRoute().has_value());
    const core::Walked held = host.PlayerWalk();
    CHECK(held.distance - onRoute.distance == doctest::Approx(CULTIVATOR_SPEED));
    CHECK(held.facesLeft);
    const std::shared_ptr<const core::Animations> walks = CultivatorWalks();
    const core::Instance drawn = PlayerDrawn(host);
    CHECK(Draws(drawn, core::PoseSprite(walks->WalkOf(SpriteId::Cultivator), SpriteId::Cultivator, held.distance, true)));
    CHECK(Mirrored(drawn));
}

TEST_CASE("a load starts the walk afresh") {
    constexpr u64 WALKED_LEFT = 5;
    const std::unique_ptr<game::Host> host = WalkingArena();
    TickRange(*host, 1, WALKED_LEFT, HELD_LEFT);
    REQUIRE(Mirrored(PlayerDrawn(*host)));
    const std::vector<std::byte> bytes = test::Saved(*host);
    core::Reader reader{ bytes };
    REQUIRE(host->Load(reader, WALKED_LEFT));
    host->EnterScene();
    const core::Instance loaded = PlayerDrawn(*host);
    CHECK(Draws(loaded, SpriteId::Cultivator));
    CHECK_FALSE(Mirrored(loaded));
    CHECK(host->PlayerWalk().distance == 0.0);

    TickRange(*host, WALKED_LEFT + 1, WALKED_LEFT + 1);
    const core::Instance still = PlayerDrawn(*host);
    CHECK(Draws(still, SpriteId::Cultivator));
    CHECK_FALSE(Mirrored(still));
}

TEST_CASE("the cultivator's walk changes no hash") {
    constexpr u64 TICKS = 20;
    const std::unique_ptr<game::Host> drawn = WalkingArena();
    const std::unique_ptr<game::Host> plain = WalkingArena(nullptr);
    for (u64 tick = 1; tick <= TICKS; ++tick) {
        TickRange(*drawn, tick, tick, HELD_RIGHT);
        TickRange(*plain, tick, tick, HELD_RIGHT);
        REQUIRE_FALSE(Draws(PlayerDrawn(*drawn), SpriteId::Cultivator));
        REQUIRE(Draws(PlayerDrawn(*plain), SpriteId::Cultivator));
    }
    CHECK(drawn->StateHash() == plain->StateHash());
}

// A host in the world scene on the small test map, its cultivator standing at `foot`.
std::unique_ptr<game::Host> HostStandingAt(core::Vec2 foot) {
    core::State state{ game::DOMAINS, 1 };
    const auto [player, entity] = state.Create(game::ACTIVE, core::IdRange::Scene);
    state[game::ACTIVE].Entities().emplace<game::Body>(entity, foot, foot);
    const std::vector<std::byte> bytes = test::ArenaSave(
        state, player, std::nullopt, std::nullopt, std::nullopt, game::WORLD_SCENE, game::WORLD_VERSION, game::ACTIVE_VERSION
    );
    auto host = std::make_unique<game::Host>(test::TestManifest(), game::ARENA_SCENE, test::SmallData());
    core::Reader reader{ bytes };
    REQUIRE(host->Load(reader, 1));
    host->EnterScene();
    return host;
}

// Where the cultivator stands after `held` for ten ticks from `foot` on the world scene.
core::Vec2 HeldTenTicksFrom(core::Vec2 foot, core::Vec2 held) {
    constexpr u64 TICKS = 10;
    const std::unique_ptr<game::Host> host = HostStandingAt(foot);
    for (u64 tick = 1; tick <= TICKS; ++tick) {
        Tick(*host, tick, { .actions = {}, .held = { .move = held } });
    }
    return FootOf(*host, host->Player());
}

TEST_CASE("held movement stops at each edge of the world map") {
    const core::Rect area = test::MapArea(*test::SmallWorld());
    const f32 half = game::BuiltInData().cultivator.walkSpeed / 2.0F; // inside by less than a step
    const core::Vec2 middle{ .x = area.max.x / 2.0F, .y = area.max.y / 2.0F };
    const core::Vec2 west = HeldTenTicksFrom({ .x = area.min.x + half, .y = middle.y }, { .x = -1.0F, .y = 0.0F });
    const core::Vec2 east = HeldTenTicksFrom({ .x = area.max.x - half, .y = middle.y }, { .x = 1.0F, .y = 0.0F });
    const core::Vec2 north = HeldTenTicksFrom({ .x = middle.x, .y = area.min.y + half }, { .x = 0.0F, .y = -1.0F });
    const core::Vec2 south = HeldTenTicksFrom({ .x = middle.x, .y = area.max.y - half }, { .x = 0.0F, .y = 1.0F });
    CHECK(west.x == area.min.x);
    CHECK(east.x == area.max.x);
    CHECK(north.y == area.min.y);
    CHECK(south.y == area.max.y);
    CHECK(core::Contains(area, west));
    CHECK(core::Contains(area, east));
    CHECK(core::Contains(area, north));
    CHECK(core::Contains(area, south));
}

TEST_CASE("held movement into a corner stops at the corner") {
    const core::Rect area = test::MapArea(*test::SmallWorld());
    const f32 half = game::BuiltInData().cultivator.walkSpeed / 2.0F;
    const core::Vec2 foot = HeldTenTicksFrom({ .x = area.max.x - half, .y = area.max.y - half }, { .x = 1.0F, .y = 1.0F });
    CHECK(SamePoint(foot, area.max));
}

TEST_CASE("held movement on the arena isn't clamped to the world map") {
    const core::Rect area = test::MapArea(*test::SmallWorld());
    core::GameData data = test::SmallData();
    data.cultivator.walkSpeed = area.max.x; // one step crosses the whole map
    game::Host host(test::TestManifest(), game::ARENA_SCENE, data);
    const core::Vec2 before = FootOf(host, host.Player());
    Tick(host, 1, { .actions = {}, .held = HELD_RIGHT });
    CHECK(FootOf(host, host.Player()).x == doctest::Approx(before.x + area.max.x));
    CHECK_FALSE(core::Contains(area, FootOf(host, host.Player())));
}

TEST_CASE("reloaded game data with another sight changes the sight radius") {
    core::GameData data = test::SmallData();
    data.cultivator.sight = 3;
    game::Host host(test::TestManifest(), game::WORLD_SCENE, data);
    REQUIRE(host.SightRadius() == 3);
    data.cultivator.sight = 5;
    host.SetData(data);
    CHECK(host.SightRadius() == 5);
    Tick(host, At(1), {});
    const core::WorldMap& map = *data.world;
    const std::vector<u32> start{ map.TileAt(map.StartCentre()) };
    CHECK(ExploredOf(host) == test::Diamonds(map, start, 5));
}

TEST_CASE("reloaded data with a sight past the farthest any sight reaches is held to it") {
    core::GameData data = test::SmallData();
    game::Host host(test::TestManifest(), game::WORLD_SCENE, data);
    data.cultivator.sight = core::MAX_SIGHT + 1;
    host.SetData(data);
    CHECK(host.SightRadius() == core::MAX_SIGHT);
}

TEST_CASE("on a map too small for the portal's offset the portal is held on the map and held walking reaches it") {
    const core::GameData data = SmallDataSeeing(1);
    game::Host host(test::TestManifest(), game::WORLD_SCENE, data);
    const std::optional<core::Vec2> portal = host.Portal();
    REQUIRE(portal.has_value());
    const core::Vec2 point = portal.value_or(core::Vec2{});
    REQUIRE(core::Contains(test::MapArea(*data.world), point));
    constexpr u64 MOST_TICKS = 400; // from the start city at 4 units a tick: far more than the walk takes
    for (u64 tick = 1; tick <= MOST_TICKS && !host.Requested().has_value(); ++tick) {
        const core::Vec2 away = point - FootOf(host, host.Player());
        const f32 distance = std::hypot(away.x, away.y);
        Tick(host, At(tick), { .actions = {}, .held = { .move = away * (1.0F / std::max(distance, 1.0F)) } });
    }
    CHECK(host.Requested().has_value());
}

TEST_CASE("reloaded data that changes nothing of the sight keeps a loaded radius") {
    core::GameData data = test::SmallData();
    data.cultivator.sight = 3;
    game::Host host(test::TestManifest(), game::WORLD_SCENE, data);
    host.SetSightRadius(2); // what a save written under another sight leaves
    data.fox.health -= 1;
    host.SetData(data);
    CHECK(host.SightRadius() == 2);
}

TEST_CASE("reloaded data without the map zeroes the radius") {
    core::GameData data = test::SmallData();
    game::Host host(test::TestManifest(), game::ARENA_SCENE, data);
    REQUIRE(host.SightRadius() == data.cultivator.sight);
    data.world = nullptr;
    host.SetData(data);
    CHECK(host.SightRadius() == 0);
}

TEST_CASE("reloaded data leaves the sight radius alone on a world without a map") {
    core::GameData data = game::BuiltInData();
    REQUIRE(data.world == nullptr);
    game::Host host(test::TestManifest(), game::ARENA_SCENE, data);
    REQUIRE(host.SightRadius() == 0);
    data.cultivator.sight = 5;
    host.SetData(data);
    CHECK(host.SightRadius() == 0);
}

} // namespace
