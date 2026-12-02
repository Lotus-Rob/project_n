// The arena's showcase seals as drawn: the arena places them, seals.yaml gives their looks and gfx lays them out, so
// only a test that has all three can check where they reach.
#include "core/cxx23.hpp" // IWYU pragma: keep
#include "core/frame.hpp"
#include "core/game_data.hpp"
#include "core/generated/atlas.hpp"
#include "core/jobs.hpp"
#include "core/manifest.hpp"
#include "core/rect.hpp"
#include "core/seal.hpp"
#include "core/seals.hpp"
#include "core/tick_clock.hpp"
#include "core/ui_colours.hpp"
#include "game/components.hpp"
#include "game/host.hpp"
#include "gfx/seal_draw.hpp"
#include "support/manifest.hpp"
#include "support/seals.hpp"
#include "support/world.hpp"

#include <doctest/doctest.h>

namespace {

// Where a seal reaches in the world: a box round everything it draws.
struct Box {
    core::Vec2 min{ .x = std::numeric_limits<f32>::max(), .y = std::numeric_limits<f32>::max() };
    core::Vec2 max{ .x = std::numeric_limits<f32>::lowest(), .y = std::numeric_limits<f32>::lowest() };

    void Add(core::Vec2 point) {
        min = { .x = std::min(min.x, point.x), .y = std::min(min.y, point.y) };
        max = { .x = std::max(max.x, point.x), .y = std::max(max.y, point.y) };
    }

    void Add(core::Vec2 point, f32 reach) {
        Add(point - core::Vec2{ .x = reach, .y = reach });
        Add(point + core::Vec2{ .x = reach, .y = reach });
    }

    [[nodiscard]] bool Overlaps(const Box& other) const {
        return min.x < other.max.x && other.min.x < max.x && min.y < other.max.y && other.min.y < max.y;
    }
};

// Where `light`'s particles can reach: its disc, out to twice its size where its shards fade out, its pillars their length
// from its plane, its sparks their rise over a life; each grown by its particle's size.
void AddLight(Box& box, const gfx::SealGpuParticles& light) {
    const auto disc = [&light](f32 reach, core::Vec2 shift, f32 grow, Box& into) {
        for (const f32 across : { -reach, reach }) {
            for (const f32 depth : { -reach, reach }) {
                into.Add(light.centre + (light.axisX * across) + (light.axisDepth * depth) + shift, grow);
            }
        }
    };
    constexpr f32 SHARDS_REACH = 2.0F; // born on the disc, they drift one seal size out over their cycle
    if (light.pillars > 0) {
        disc(1.0F, { .y = light.pillarFall * light.pillarHeight }, light.pillarWidth, box);
    }
    if (light.sparks > 0) {
        disc(1.0F, { .y = -light.sparkRise * light.sparkLife }, light.sparkSize, box);
    }
    if (light.shards > 0) {
        disc(SHARDS_REACH, {}, light.shardSize, box);
    }
}

// Where `seal` reaches as drawn by `looks` at `seconds`, its satellites with it: its washes', shadows' and bands' quads as
// laid out, and its light's reach.
Box Footprint(const core::Seal& seal, const core::Seals& looks, const gfx::SealPack& pack, f64 seconds) {
    gfx::SealDrawing drawn;
    const auto tick = static_cast<u64>(seconds * static_cast<f64>(core::TICKS_PER_SECOND));
    gfx::DrawSeals(std::span{ &seal, 1 }, looks, pack, core::UiColours{}, seconds, tick, true, drawn);
    Box box;
    for (const std::vector<gfx::SealVertex>* quads :
         { &drawn.groundWash, &drawn.groundLines, &drawn.aboveWash, &drawn.aboveLines }) {
        for (const gfx::SealVertex& vertex : *quads) {
            box.Add(vertex.position);
        }
    }
    for (const std::vector<gfx::SealGpuParticles>* lights : { &drawn.groundParticles, &drawn.aboveParticles }) {
        for (const gfx::SealGpuParticles& light : *lights) {
            AddLight(box, light);
        }
    }
    return box;
}

// Where `seal` reaches over half a minute (a turn of its slowest orbiting satellite), from ten seconds on, when every look
// has appeared whole.
Box FootprintOverTime(const core::Seal& seal, const core::Seals& looks, const gfx::SealPack& pack) {
    constexpr f64 FROM = 10.0;
    constexpr f64 STEP = 2.5;
    constexpr u32 STEPS = 12;
    Box box;
    for (u32 step = 0; step <= STEPS; ++step) {
        const Box then = Footprint(seal, looks, pack, FROM + (STEP * static_cast<f64>(step)));
        box.Add(then.min);
        box.Add(then.max);
    }
    return box;
}

TEST_CASE(
    "the showcase seals and the portal keep apart and clear of the swords' seal at the player's start, so none hides another"
) {
    core::Jobs jobs{ 1 };
    game::Host host(test::TestManifest());
    core::Snapshot snapshot;
    host.Publish(snapshot, jobs, std::nullopt);
    REQUIRE(snapshot.follow.has_value());
    REQUIRE(std::ranges::contains(snapshot.seals, game::PORTAL_SEAL, &core::Seal::key)); // the arena's portal is among them
    const core::Seals looks = test::ShippedSeals();
    const gfx::SealPack pack = gfx::PackSeals(looks, *test::TestManifest());

    // The swords' seal as a cast at the player's start raises it, in the game data's size.
    const std::optional<core::SealCast> cast = game::BuiltInData().abilities.Of(core::AbilityKind::FlyingSwords).seal;
    REQUIRE(cast.has_value());
    const core::SealCast swords = cast.value_or(core::SealCast{});
    const core::Seal start{ .key = swords.key,
                            .point = snapshot.follow.value_or(core::Follow{}).current,
                            .size = swords.size,
                            .endTick = core::NEVER_ENDS,
                            .hasElement = true };
    const Box startArea = FootprintOverTime(start, looks, pack);

    std::vector<Box> boxes;
    boxes.reserve(snapshot.seals.size());
    for (const core::Seal& seal : snapshot.seals) {
        boxes.push_back(FootprintOverTime(seal, looks, pack));
    }
    REQUIRE(boxes.size() > 1);
    std::size_t overlaps = 0;
    std::string report = std::format(
        "the swords' seal at the start reaches ({}, {}) to ({}, {})\n",
        startArea.min.x,
        startArea.min.y,
        startArea.max.x,
        startArea.max.y
    );
    for (std::size_t first = 0; first < boxes.size(); ++first) {
        const Box& box = boxes[first];
        report += std::format("seal {} reaches ({}, {}) to ({}, {})\n", first, box.min.x, box.min.y, box.max.x, box.max.y);
        if (box.Overlaps(startArea)) {
            report += std::format("  it reaches the player's start\n");
            ++overlaps;
        }
        for (std::size_t second = first + 1; second < boxes.size(); ++second) {
            if (box.Overlaps(boxes[second])) {
                report += std::format("  it overlaps seal {}\n", second);
                ++overlaps;
            }
        }
    }
    INFO(report);
    CHECK(overlaps == 0);
}

/// Where `sprite`, drawn `scale` times its size with its foot anywhere in `area` (as the host draws a Look), reaches.
Box DrawnOver(const core::Rect& area, const core::SpriteInfo& sprite, f32 scale) {
    const core::Vec2 foot{ .x = static_cast<f32>(sprite.footX), .y = static_cast<f32>(sprite.footY) };
    const core::Vec2 size{ .x = static_cast<f32>(sprite.width), .y = static_cast<f32>(sprite.height) };
    Box box;
    box.Add(area.min - (foot * scale));
    box.Add(area.max + ((size - foot) * scale));
    return box;
}

TEST_CASE("the arena's wandering NPCs keep off every seal, the portal's included") {
    core::Jobs jobs{ 1 };
    const core::Seals looks = test::ShippedSeals();
    const core::Manifest& manifest = *test::TestManifest();
    const gfx::SealPack pack = gfx::PackSeals(looks, manifest);
    for (const core::SceneKey scene : { game::ARENA_SCENE, game::STRESS_SCENE }) {
        CAPTURE(game::SceneName(scene));
        game::Host host(test::TestManifest(), scene);
        core::Snapshot snapshot;
        host.Publish(snapshot, jobs, std::nullopt);
        // The arena shows its showcase seals and the portal's; the stress arena only the portal's.
        REQUIRE(snapshot.seals.size() > (scene == game::ARENA_SCENE ? 1U : 0U));
        std::vector<std::pair<core::SealKey, Box>> seals;
        for (const core::Seal& seal : snapshot.seals) {
            seals.emplace_back(seal.key, FootprintOverTime(seal, looks, pack));
        }
        std::size_t overlaps = 0;
        std::string report;
        const core::Registry& active = host.State()[game::ACTIVE].Entities();
        for (const auto [entity, person, wander, look] :
             active.view<const game::Npc, const game::Wander, const game::Look>().each()) {
            // Its body as drawn, and the shadow under it, wherever in its wander area it walks.
            const core::Rect area = game::WanderArea(person.cell);
            std::vector<Box> drawn{ DrawnOver(area, manifest.Sprite(look.sprite), look.scale) };
            if (look.shadow) {
                drawn.push_back(DrawnOver(area, manifest.Sprite(core::atlas::SpriteId::Shadow), 1.0F));
            }
            for (const auto& [key, reach] : seals) {
                if (std::ranges::any_of(drawn, [&reach](const Box& box) { return box.Overlaps(reach); })) {
                    report += std::format(
                        "the NPCs of cell {} wander over seal {}, reaching ({}, {}) to ({}, {})\n",
                        person.cell,
                        key,
                        reach.min.x,
                        reach.min.y,
                        reach.max.x,
                        reach.max.y
                    );
                    ++overlaps;
                }
            }
        }
        INFO(report);
        CHECK(overlaps == 0);
    }
}

TEST_CASE("the portal publishes its seal and label in every walkable scene, the showcase hidden or not") {
    constexpr f64 SHOWN_WHOLE = 10.0;     // seconds: long past its appearing
    constexpr f32 SIZE_PER_RADIUS = 2.0F; // the seal twice its step area
    const core::Seals looks = test::ShippedSeals();
    // The step area is as flat as the shipped table draws the ground seal, so what the player sees predicts the step.
    CHECK(looks.viewRatio == game::PORTAL_DEPTH_RATIO);
    const gfx::SealPack pack = gfx::PackSeals(looks, *test::TestManifest());
    core::Jobs jobs{ 1 };
    const core::GameData shipped = test::ShippedData();
    for (const core::SceneKey scene : { game::ARENA_SCENE, game::STRESS_SCENE, game::WORLD_SCENE }) {
        CAPTURE(game::SceneName(scene));
        game::Host host(test::TestManifest(), scene, shipped);
        core::Snapshot snapshot;
        host.Publish(snapshot, jobs, std::nullopt);
        const std::optional<core::Vec2> portal = host.Portal();
        REQUIRE(portal.has_value());
        const core::Vec2 point = portal.value_or(core::Vec2{});
        const auto seal = std::ranges::find(snapshot.seals, game::PORTAL_SEAL, &core::Seal::key);
        REQUIRE(seal != snapshot.seals.end());
        CHECK(seal->point.x == point.x);
        CHECK(seal->point.y == point.y);
        CHECK(seal->size == SIZE_PER_RADIUS * game::PORTAL_RADIUS);
        CHECK(seal->startTick == 0);
        CHECK(seal->endTick == core::NEVER_ENDS);
        CHECK_FALSE(seal->showcase);
        const auto label = std::ranges::find(snapshot.texts, core::StringId::PortalLabel, &core::TextItem::string);
        REQUIRE(label != snapshot.texts.end());
        CHECK(label->current.x == point.x);
        CHECK(label->current.y < point.y); // over it
        // F8 hides the showcase, never the portal.
        for (const bool showcase : { true, false }) {
            CAPTURE(showcase);
            gfx::SealDrawing drawn;
            const auto tick = static_cast<u64>(SHOWN_WHOLE * static_cast<f64>(core::TICKS_PER_SECOND));
            gfx::DrawSeals(std::span{ &*seal, 1 }, looks, pack, core::UiColours{}, SHOWN_WHOLE, tick, showcase, drawn);
            CHECK_FALSE(drawn.groundLines.empty());
        }
    }
    // The still scenes have none.
    for (const core::SceneKey scene : { game::PAINTED_SCENE, game::CELLS_SCENE }) {
        game::Host host(test::TestManifest(), scene);
        core::Snapshot snapshot;
        host.Publish(snapshot, jobs, std::nullopt);
        CHECK_FALSE(std::ranges::contains(snapshot.seals, game::PORTAL_SEAL, &core::Seal::key));
    }
}

} // namespace
