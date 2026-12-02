// The game paused through the real logic: a paused world map and a paused fight hold everything that moves, held movement
// and casts change nothing, a walk-to plans a route the cultivator walks once resumed, a paused press counts a state change
// only when it changes something, and a replay across all of it plays back with every hash matching.
#include "core/cxx23.hpp" // IWYU pragma: keep
#include "core/frame.hpp"
#include "core/replay.hpp"
#include "core/seal.hpp"
#include "core/world_map.hpp"
#include "game/combat.hpp"
#include "game/components.hpp"
#include "game/host.hpp"
#include "support/host.hpp"
#include "support/same.hpp"
#include "support/saves.hpp"
#include "support/session.hpp"
#include "support/world.hpp"

#include <doctest/doctest.h>

namespace {

using test::FootOf;
using test::LivingFoxes;
using test::SamePoint;

constexpr u64 PAUSED = 20; // how long each case holds the pause

constexpr core::Vec2 RIGHT{ .x = 1.0F, .y = 0.0F };

using test::Session;

/// The folder of this suite's case `name`.
struct Folder : test::TempFolder {
    explicit Folder(std::string_view name)
      : TempFolder("pause_tests", name) {
    }
};

/// The tile under `point` on `data`'s map.
u32 TileOf(const core::GameData& data, core::Vec2 point) {
    return data.world->TileAt(point);
}

/// The tile the route `route` ends on.
u32 EndTile(const core::Journey& route) {
    return route.parts.back().leg.tiles.back();
}

TEST_CASE("a paused world map holds its orbits, spins, seals and clocks") {
    constexpr game::Orbit ORBIT{ .centre = {}, .radius = 100.0F, .wobble = 0.0F, .phase = 0.0F, .speed = 0.05F };
    constexpr game::Spin SPIN{ .previous = 0.0F, .current = 0.0F, .speed = 0.1F };
    constexpr u64 RUN = 5;
    const core::GameData data = test::SmallData();
    const core::Vec2 start = data.world->StartCentre();
    core::State state{ game::DOMAINS, test::EMPTY_SAVE_SEED };
    const auto [player, playerEntity] = state.Create(game::ACTIVE, core::IdRange::Scene);
    const auto [orbiter, orbiterEntity] = state.Create(game::ACTIVE, core::IdRange::Scene);
    const auto [spinner, spinnerEntity] = state.Create(game::ACTIVE, core::IdRange::Scene);
    core::Registry& entities = state[game::ACTIVE].Entities();
    entities.emplace<game::Body>(playerEntity, start, start);
    entities.emplace<game::Body>(orbiterEntity, start, start);
    game::Orbit orbit = ORBIT;
    orbit.centre = start;
    entities.emplace<game::Orbit>(orbiterEntity, orbit);
    entities.emplace<game::Body>(spinnerEntity, start, start);
    entities.emplace<game::Spin>(spinnerEntity, SPIN);
    const core::Seal seal{
        .key = core::SealKeyOf("sword_formation"), .point = start, .size = 100.0F, .startTick = 0, .endTick = core::NEVER_ENDS
    };
    const std::vector<std::byte> save = test::ArenaSave(
        state,
        player,
        std::nullopt,
        std::nullopt,
        seal,
        game::WORLD_SCENE,
        game::WORLD_VERSION,
        game::ACTIVE_VERSION,
        {},
        game::Travel{},
        std::nullopt,
        game::Relationships{},
        {},
        &data
    );
    const Folder folder{ "world" };
    Session game(folder.Path(), save, data);
    REQUIRE(game.started);
    REQUIRE(game.host.Current().key == game::WORLD_SCENE);
    const core::Vec2 orbitedFrom = FootOf(game.host, orbiter);
    game.Burst(RUN); // running, everything moves
    game.Send(core::ActionKind::TogglePause);
    game.Burst(1);
    REQUIRE(game.paused);
    REQUIRE_FALSE(SamePoint(FootOf(game.host, orbiter), orbitedFrom)); // it ran up to the pause
    const game::Body orbiting = test::BodyOf(game.host, orbiter);
    const game::Spin spinning = game.Entities().get<game::Spin>(game.EntityOf(spinner));
    const std::vector<core::Seal> raised = test::RaisedSeals(test::PublishedSnapshot(game.host));
    REQUIRE(raised.size() == 1);
    const u64 worldTicks = game.host.WorldTicks();
    const u64 simulation = game.logic.Counters().simulation;

    for (u64 tick = 0; tick < PAUSED; ++tick) {
        game.Burst(1);
    }

    const game::Body held = test::BodyOf(game.host, orbiter);
    CHECK(SamePoint(held.previous, orbiting.previous));
    CHECK(SamePoint(held.current, orbiting.current));
    const game::Spin spun = game.Entities().get<game::Spin>(game.EntityOf(spinner));
    CHECK(std::bit_cast<u32>(spun.previous) == std::bit_cast<u32>(spinning.previous));
    CHECK(std::bit_cast<u32>(spun.current) == std::bit_cast<u32>(spinning.current));
    const std::vector<core::Seal> still = test::RaisedSeals(test::PublishedSnapshot(game.host));
    REQUIRE(still.size() == raised.size());
    CHECK(still.front().startTick == raised.front().startTick);
    CHECK(still.front().endTick == raised.front().endTick);
    CHECK(game.host.WorldTicks() == worldTicks);
    CHECK(game.logic.Counters().simulation == simulation);   // the render clock, which the seals play on, holds
    CHECK(game.logic.Counters().wall > simulation + PAUSED); // the wall clock ran on
}

TEST_CASE("a paused fight holds strikes, respawns, cooldowns and dying, and goes on where it stood") {
    // Foxes weak enough for a lance to kill: one has died and its respawn waits, a second is dissolving, and the flying
    // swords are striking when the pause comes, three ticks before the respawn is due, so the five ticks after the
    // resume take in the respawn and strikes.
    constexpr i64 WEAK_FOX = 300; // below one lance's hit
    constexpr i64 QI = 1'000;     // enough for every cast here
    constexpr u64 BEFORE_DUE = 3;
    constexpr u64 SECOND_DEATH = 20; // before the respawn is due: still dissolving at the pause
    constexpr u64 SWORDS = 140;      // before the respawn is due: their first strikes come about two seconds on
    constexpr u64 MOST_TICKS_TO_DIE = 60;
    constexpr u64 RESUMED = 5;
    core::GameData data = game::BuiltInData();
    data.fox.health = WEAK_FOX;
    data.abilities.qiMax = QI;
    data.abilities.qiStart = QI;
    const u64 dyingTicks = data.combat.dyingTicks;
    const u64 respawnTicks = data.combat.respawnTicks;
    REQUIRE(SECOND_DEATH + 1 < dyingTicks); // the second fox is still dying at the pause

    /// Kills a living fox with a lance, ticking one at a time until it is dying; returns the tick its health ran out.
    const auto kill = [](Session& game) -> u64 {
        const core::StableId fox = LivingFoxes(game.host).front();
        game.Cast(core::Slot::Spender, FootOf(game.host, fox));
        std::optional<u64> died = std::nullopt;
        for (u64 tick = 0; tick < MOST_TICKS_TO_DIE && !died; ++tick) {
            game.Burst(1);
            const core::Entity entity = game.EntityOf(fox);
            if (game.Entities().all_of<game::Dying>(entity)) {
                died = game.Entities().get<game::Dying>(entity).startTick;
            }
        }
        REQUIRE_MESSAGE(died.has_value(), "the lance never killed the fox");
        return died.value_or(0);
    };
    /// Ticks `game` on to simulation tick `simulation`, which lies ahead.
    const auto ticksTo = [](Session& game, u64 simulation) {
        REQUIRE(game.logic.Counters().simulation < simulation);
        game.Burst(simulation - game.logic.Counters().simulation);
        REQUIRE(game.logic.Counters().simulation == simulation);
    };
    /// Plays the fight up to the pause; returns the tick the first fox's respawn is due.
    const auto fight = [&](Session& game) -> u64 {
        const u64 due = kill(game) + dyingTicks + respawnTicks;
        ticksTo(game, due - SWORDS);
        game.Cast(core::Slot::Special1, FootOf(game.host, LivingFoxes(game.host).back()));
        ticksTo(game, due - SECOND_DEATH);
        static_cast<void>(kill(game));
        ticksTo(game, due - BEFORE_DUE);
        return due;
    };
    const Folder pausedFolder{ "fight_paused" };
    const Folder runningFolder{ "fight_running" };
    Session paused(pausedFolder.Path(), game::ARENA_SCENE, data);
    Session running(runningFolder.Path(), game::ARENA_SCENE, data);
    const u64 due = fight(paused);
    REQUIRE(fight(running) == due);
    REQUIRE(paused.host.StateHash() == running.host.StateHash());

    // The game as it stood, unpaused, for the ticks the pause holds.
    std::vector<u64> hashes;
    std::vector<std::vector<core::Event>> hits;
    std::size_t struck = 0;
    for (u64 tick = 0; tick < PAUSED; ++tick) {
        running.Burst(1);
        hashes.push_back(running.host.StateHash());
        hits.push_back(running.Hits());
        struck += running.Hits().size();
    }
    REQUIRE(struck > 0); // the swords strike in those ticks unless paused

    const core::Entity player = paused.EntityOf(paused.host.Player());
    const game::Caster caster = paused.Entities().get<game::Caster>(player);
    std::vector<std::pair<core::StableId, game::Health>> health;
    std::vector<std::pair<core::StableId, u64>> dying;
    for (const core::StableId fox : test::Foxes(paused.host)) {
        const core::Entity entity = paused.EntityOf(fox);
        health.emplace_back(fox, paused.Entities().get<game::Health>(entity));
        if (paused.Entities().all_of<game::Dying>(entity)) {
            dying.emplace_back(fox, paused.Entities().get<game::Dying>(entity).startTick);
        }
    }
    REQUIRE_FALSE(dying.empty());
    const std::size_t foxes = test::Foxes(paused.host).size();
    const u64 hash = paused.host.StateHash();
    const u64 simulation = paused.logic.Counters().simulation;

    paused.Send(core::ActionKind::TogglePause);
    std::size_t pausedHits = 0;
    for (u64 tick = 0; tick < PAUSED; ++tick) {
        paused.Burst(1);
        pausedHits += paused.Hits().size();
    }
    REQUIRE(paused.paused);
    CHECK(pausedHits == 0);
    CHECK(paused.logic.Counters().simulation == simulation);
    CHECK(paused.host.StateHash() == hash);
    CHECK(test::Foxes(paused.host).size() == foxes); // no respawn, no dissolve ended
    for (const auto& [fox, was] : health) {
        CAPTURE(std::to_underlying(fox));
        const game::Health now = paused.Entities().get<game::Health>(paused.EntityOf(fox));
        CHECK(now.current == was.current);
    }
    for (const auto& [fox, startTick] : dying) {
        CHECK(paused.Entities().get<game::Dying>(paused.EntityOf(fox)).startTick == startTick);
    }
    const game::Caster cooling = paused.Entities().get<game::Caster>(player);
    CHECK(cooling.qi == caster.qi);
    CHECK(cooling.readyTick == caster.readyTick);

    paused.Send(core::ActionKind::TogglePause);
    for (u64 tick = 0; tick < RESUMED; ++tick) {
        CAPTURE(tick);
        paused.Burst(1);
        CHECK_FALSE(paused.paused);
        CHECK(paused.host.StateHash() == hashes[tick]);
        CHECK(test::SameEvents(paused.Hits(), hits[tick]));
    }
    CHECK(test::Foxes(paused.host).size() > foxes); // the respawn came in those ticks
}

TEST_CASE("a walk-to while paused plans a route and walks it on resume") {
    constexpr core::Vec2 EAST{ .x = 4.0F, .y = 0.0F };  // in tiles from the start city's
    constexpr core::Vec2 SOUTH{ .x = 0.0F, .y = 2.0F }; // straight down from it, off the road
    constexpr u64 WALK = 20;
    const core::GameData data = test::SmallData();
    const f32 tile = data.world->TileSize();
    const core::Vec2 start = data.world->StartCentre();
    const Folder folder{ "walk_to" };
    Session game(folder.Path(), test::LoneCultivatorSave(data, start), data);
    REQUIRE(game.started);
    game.Send(core::ActionKind::TogglePause);
    game.Burst(1);
    REQUIRE(game.paused);
    const u64 worldTicks = game.host.WorldTicks();
    game.Send(core::ActionKind::Select, game.host.Player());
    game.Burst(1);
    CHECK(game.host.Selected() == game.host.Player()); // a paused tick still selects

    game.WalkTo(start + (EAST * tile));
    game.Burst(1);
    REQUIRE(game.host.PlayerRoute().has_value());
    CHECK(EndTile(*game.host.PlayerRoute()) == TileOf(data, start + (EAST * tile)));
    CHECK(game.host.Selected() == core::StableId{}); // the walk-to let go of it, as running
    REQUIRE_FALSE(game.route.empty());
    CHECK(SamePoint(game.route.back(), data.world->TileCentre(TileOf(data, start + (EAST * tile)))));
    for (u64 tick = 0; tick < PAUSED; ++tick) {
        game.Burst(1);
        CHECK(SamePoint(FootOf(game.host, game.host.Player()), start));
    }
    CHECK(game.host.WorldTicks() == worldTicks);

    game.WalkTo(start + (SOUTH * tile));
    game.Burst(1);
    REQUIRE(game.host.PlayerRoute().has_value());
    CHECK(EndTile(*game.host.PlayerRoute()) == TileOf(data, start + (SOUTH * tile)));
    REQUIRE_FALSE(game.route.empty());
    CHECK(SamePoint(game.route.back(), data.world->TileCentre(TileOf(data, start + (SOUTH * tile)))));
    CHECK(SamePoint(FootOf(game.host, game.host.Player()), start));

    game.Send(core::ActionKind::TogglePause);
    game.Burst(WALK);
    CHECK_FALSE(game.paused);
    CHECK(game.host.WorldTicks() == worldTicks + WALK);
    const core::Vec2 walked = FootOf(game.host, game.host.Player());
    CHECK(walked.y > start.y);                   // south, along the second route
    CHECK(walked.x == doctest::Approx(start.x)); // not east, along the first
}

TEST_CASE("a paused press counts a state change only when it changes the selection or the route") {
    constexpr core::Vec2 EAST{ .x = 4.0F, .y = 0.0F }; // in tiles from the start city's
    const core::GameData data = test::SmallData();
    const core::Vec2 start = data.world->StartCentre();
    const core::Vec2 east = start + (EAST * data.world->TileSize());
    const Folder folder{ "state_count" };
    Session game(folder.Path(), test::LoneCultivatorSave(data, start), data);
    REQUIRE(game.started);
    game.Send(core::ActionKind::TogglePause);
    game.Burst(1);
    REQUIRE(game.paused);
    /// Sends `action` alone in a burst of one tick; returns the state changes the logic counted for it.
    const auto countsOf = [&game](core::Action action) {
        const u64 before = game.logic.Counters().state;
        game.handover.SendInput(action);
        game.Burst(1);
        return game.logic.Counters().state - before;
    };
    const core::StableId player = game.host.Player();
    const u64 simulation = game.logic.Counters().simulation;

    CHECK(countsOf({ .kind = core::ActionKind::Select, .target = player }) == 1); // selects it
    CHECK(countsOf({ .kind = core::ActionKind::Select, .target = player }) == 0); // already selected
    CHECK(countsOf({ .kind = core::ActionKind::WalkTo, .point = east }) == 1);    // a route, and lets go of it
    CHECK(countsOf({ .kind = core::ActionKind::WalkTo, .point = east }) == 0);    // the same route again
    CHECK(countsOf({ .kind = core::ActionKind::Select, .target = {} }) == 0);     // nothing, as nothing is
    CHECK(countsOf({ .kind = core::ActionKind::WalkTo, .point = start }) == 1);   // its own tile: the route ends
    CHECK(countsOf({ .kind = core::ActionKind::WalkTo, .point = start }) == 0);   // no route to end
    CHECK(game.logic.Counters().simulation == simulation);                        // none of them ran the game
}

TEST_CASE("held movement and casts while paused change nothing") {
    // In a fight the cast and the step are what would change it; on the world map the step would end the route.
    constexpr core::Vec2 EAST{ .x = 4.0F, .y = 0.0F }; // in tiles from the start city's
    const Folder arenaFolder{ "held_arena" };
    Session arena(arenaFolder.Path(), game::ARENA_SCENE, game::BuiltInData());
    arena.Send(core::ActionKind::TogglePause);
    arena.Burst(1);
    REQUIRE(arena.paused);
    const u64 arenaHash = arena.host.StateHash();
    arena.Hold(RIGHT);
    arena.Cast(core::Slot::Spender, FootOf(arena.host, LivingFoxes(arena.host).front()));
    for (u64 tick = 0; tick < PAUSED; ++tick) {
        arena.Burst(1);
        CHECK(arena.events.empty());
    }
    CHECK(arena.host.StateHash() == arenaHash);

    const core::GameData data = test::SmallData();
    const core::Vec2 start = data.world->StartCentre();
    const Folder worldFolder{ "held_world" };
    Session world(worldFolder.Path(), test::LoneCultivatorSave(data, start), data);
    REQUIRE(world.started);
    world.WalkTo(start + (EAST * data.world->TileSize()));
    world.Burst(1);
    world.Send(core::ActionKind::TogglePause);
    world.Burst(1);
    REQUIRE(world.paused);
    REQUIRE(world.host.PlayerRoute().has_value());
    const u64 worldHash = world.host.StateHash();
    world.Hold(RIGHT);
    world.Burst(PAUSED);
    CHECK(world.host.PlayerRoute().has_value()); // the step would have ended it
    CHECK(world.host.StateHash() == worldHash);
}

TEST_CASE("a replay across a pause, a paused walk-to and a resume plays back to the same hashes") {
    constexpr core::Vec2 EAST{ .x = 4.0F, .y = 0.0F };  // in tiles from the start city's
    constexpr core::Vec2 SOUTH{ .x = 0.0F, .y = 2.0F }; // straight down from it
    constexpr u64 WALK = 20;
    constexpr u32 MAX_BURSTS = 100;
    constexpr std::size_t HASHES = 2; // the last on the recording's final tick
    const core::GameData data = test::SmallData();
    const f32 tile = data.world->TileSize();
    const core::Vec2 start = data.world->StartCentre();
    const std::vector<std::byte> begin = test::LoneCultivatorSave(data, start);
    const Folder folder{ "replay" };
    {
        Session recording(folder.Path(), begin, data);
        REQUIRE(recording.started);
        recording.Send(core::ActionKind::ToggleRecording);
        recording.Burst(1);
        recording.WalkTo(start + (EAST * tile));
        recording.Burst(WALK);
        recording.Send(core::ActionKind::TogglePause);
        recording.Burst(PAUSED);
        REQUIRE(recording.paused);
        recording.WalkTo(FootOf(recording.host, recording.host.Player()) + (SOUTH * tile));
        recording.Burst(PAUSED);
        REQUIRE(recording.host.PlayerRoute().has_value());
        REQUIRE(
            EndTile(*recording.host.PlayerRoute()) ==
            TileOf(data, FootOf(recording.host, recording.host.Player()) + (SOUTH * tile))
        );
        recording.Send(core::ActionKind::TogglePause);
        recording.Burst(WALK);
        REQUIRE_FALSE(recording.paused);
        // To a hash tick, so the recording's last state is checked.
        recording.Burst(core::REPLAY_HASH_TICKS - (recording.logic.Counters().wall % core::REPLAY_HASH_TICKS));
        REQUIRE(recording.logic.Counters().wall % core::REPLAY_HASH_TICKS == 0);
        recording.Send(core::ActionKind::ToggleRecording);
        recording.Burst(1);
    } // its job system finishes writing the replay

    Session playing(folder.Path(), begin, data);
    REQUIRE(playing.started);
    playing.Send(core::ActionKind::PlayReplay);
    playing.Burst(1);
    REQUIRE(playing.replay.Playing());
    for (u32 bursts = 0; bursts < MAX_BURSTS && playing.replay.Playing(); ++bursts) {
        playing.Burst(core::REPLAY_HASH_TICKS);
    }
    CHECK(playing.replay.AtEnd());
    CHECK(playing.replay.HashCount() == HASHES);
    CHECK(playing.replay.Matched() == playing.replay.HashCount());
}

} // namespace
