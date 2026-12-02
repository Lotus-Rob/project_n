#include "game/host.hpp"

#include "core/assert.hpp"
#include "core/cxx23.hpp" // IWYU pragma: keep
#include "core/delta.hpp"
#include "core/fog.hpp"
#include "core/instances.hpp"
#include "core/layout.hpp"
#include "core/log.hpp"
#include "core/profile.hpp"
#include "core/random.hpp"
#include "core/rect.hpp"
#include "core/seal.hpp"
#include "core/view_limits.hpp"
#include "core/world_map.hpp"
#include "game/random_purposes.hpp"
#include "game/scenes/world.hpp"

namespace game {

namespace {

using core::atlas::SpriteId;

// The demo glows' loops, in ticks (60 a second).
constexpr u64 CHARGE_LOOP = 192;    // 3.2 s
constexpr u64 CHARGE_RISE = 108;    // the value climbs from 0 to 1 over these, then holds
constexpr u64 CHARGE_RELEASE = 144; // and is released here
constexpr u64 PROGRESS_LOOP = 300;  // 5 s
constexpr u64 PROGRESS_FILL = 180;  // the value climbs over these, then the result shows
constexpr u64 PROGRESS_RESULTS = 4;

/// The demo glow `sprite` wears in a scene whose traits list `glows`: none for the rest. The role isn't stored on the
/// entity: that would change what saves hold and the state hash, and a glow is presentation only.
core::GlowRole DemoRoleOf(std::span<const DemoGlowSprite> glows, SpriteId sprite) {
    const auto found = std::ranges::find(glows, sprite, &DemoGlowSprite::sprite);
    return found == glows.end() ? core::GlowRole::None : found->role;
}

/// A value rising linearly from 0 to 1 over `rise` ticks, then held.
f32 Rise(u64 age, u64 rise) {
    return std::min(static_cast<f32>(age) / static_cast<f32>(rise), 1.0F);
}

// The debug burst: DEBUG_BURST_HITS hits round the foxes, values from 1 to DEBUG_BURST_MAX.
constexpr u32 DEBUG_BURST_HITS = 4'000;
constexpr u32 DEBUG_BURST_MAX = 99;
constexpr u32 USE_DEBUG_BURST = 2; // the burst's ability use source (core::AbilityUse); the arena's aura is 1

// The portal as drawn: a ground seal twice its step area (PORTAL_RADIUS), so the step lands on its inner rings, and its
// caption PORTAL_RADIUS over its point, just past the far rim of the seal's squashed ellipse (PORTAL_DEPTH_RATIO of its
// size).
constexpr f32 PORTAL_SEAL_SIZE = 2.0F * PORTAL_RADIUS;
constexpr core::Vec2 PORTAL_LABEL_RISE{ .x = 0.0F, .y = -PORTAL_RADIUS };

// A foot y past any view's bottom: what is added with it sorts after everything else in the world layer.
constexpr f32 ABOVE_THE_WORLD = std::numeric_limits<f32>::max();

/// The foot y `entity`, whose foot stands at `footY`, sorts by: ABOVE_THE_WORLD for `onTop`, its own for the rest.
f32 SortingFootY(core::StableId entity, core::StableId onTop, f32 footY) {
    return entity == onTop ? ABOVE_THE_WORLD : footY;
}

/// How far `body` moved this tick: its step's length.
f32 StepLength(const Body& body) {
    const core::Vec2 step = body.current - body.previous;
    return std::sqrt((step.x * step.x) + (step.y * step.y));
}

/// Where `entity`, whose body is `body`, is drawn: `drawnPlayer` (Host::DrawnPlayer()) for `player`, its body for the rest.
Body DrawnBodyOf(core::StableId entity, const Body& body, core::StableId player, const Body& drawnPlayer) {
    return entity == player ? drawnPlayer : body;
}

// Halfway across a scene's view, where a still camera starts: what a publish culls round before the window's view arrives.
constexpr f32 MIDDLE = 0.5F;

using ActiveComponents = core::ComponentList<
    Body,
    Look,
    Orbit,
    Spin,
    Creature,
    Npc,
    Needs,
    Met,
    Wander,
    Health,
    Dying,
    Arriving,
    Caster,
    Dashing,
    Afflictions>;
using WorldComponents = core::ComponentList<Npc, Needs, Met, Group>;

constexpr u32 PUBLISH_CHUNK = 4'096; // entities, or journeys, packed per job chunk

/// Writes `world`'s calendar, pause, place on the world map, sight radius and explored tiles (their word count, then the
/// words) into `archive` (a Writer or a Hasher).
template<typename Archive>
void WriteClock(Archive& archive, const WorldState& world) {
    archive(world.worldTicks, world.months, world.paused, world.mapPlace.has_value());
    if (world.mapPlace) {
        archive(*world.mapPlace);
    }
    archive(world.sightRadius, world.explored);
}

/// Hashes `world` whole into `hasher`: its seed, its world stable-ID counter, its calendar, its pause, its place on the
/// world map, its sight radius and its explored tiles, then its world domain, its relationships and its travel. Its active
/// domain is the running scene's, hashed with the scene.
void HashWorld(core::Hasher& hasher, const WorldState& world) {
    hasher(world.state.Seed(), world.state.Ids().next);
    WriteClock(hasher, world);
    hasher(WORLD_VERSION);
    core::SaveDomain(hasher, world.state[WORLD], WorldComponents{});
    world.relationships.Save(hasher);
    world.travel.Save(hasher);
}

/// Writes a dev scene's scratch world's section of a save into `archive` as its difference from `base`, the world the
/// scene's entry build made (BuildScratch()), whose seed it shares: the world stable-ID counter, the calendar, the pause,
/// the place on the world map, the sight radius and the explored tiles, then WORLD_VERSION, the layout (WorldLayout()) and
/// `base`'s hash (BaseWorldHash(), made here, as a scratch world is small), the world domain's difference
/// (core::SaveDomainDelta()) and order (core::SaveDomainOrder()), the relationships whole and the travel as its difference from
/// none (Travel::SaveDelta()), as no dev scene shows the world map.
void WriteScratch(core::Writer& archive, const WorldState& world, const WorldState& base) {
    archive(world.state.Ids().next);
    WriteClock(archive, world);
    archive(WORLD_VERSION, WorldLayout(), BaseWorldHash(base));
    core::SaveDomainDelta(archive, base.state[WORLD], world.state[WORLD], WorldComponents{});
    core::SaveDomainOrder(archive, base.state[WORLD], world.state[WORLD], WorldComponents{});
    world.relationships.Save(archive);
    world.travel.SaveDelta(archive, Travel{}, nullptr, nullptr);
}

/// Writes the game's world's section of a save into `archive` as its difference from `base`, the world as it was made
/// from data of base hash `baseHash`, which hashes to `baseWorldHash` (BaseWorldHash()): the seed, GENERATOR_VERSION,
/// `baseHash`, the world stable-ID counter, the calendar, the pause, the place on the world map, the sight radius and the
/// explored tiles whole, then WORLD_VERSION, the layout (WorldLayout()) and `baseWorldHash`, the world domain's difference
/// and order, the relationships whole and the travel's difference, its journeys rebuilt over `map` and `paths` (null
/// without a map) to tell a plan from a whole one.
void WriteGameWorld(
    core::Writer& archive,
    const WorldState& world,
    const WorldState& base,
    u64 baseHash,
    u64 baseWorldHash,
    const core::WorldMap* map,
    core::Paths* paths
) {
    archive(world.state.Seed(), GENERATOR_VERSION, baseHash, world.state.Ids().next);
    WriteClock(archive, world);
    archive(WORLD_VERSION, WorldLayout(), baseWorldHash);
    core::SaveDomainDelta(archive, base.state[WORLD], world.state[WORLD], WorldComponents{});
    core::SaveDomainOrder(archive, base.state[WORLD], world.state[WORLD], WorldComponents{});
    world.relationships.Save(archive);
    world.travel.SaveDelta(archive, base.travel, map, paths);
}

/// A world's calendar, pause, place on the world map, sight radius and explored tiles, as a save holds them.
struct Clock {
    u64 worldTicks = 0;
    u64 months = 0;
    bool paused = false;
    std::optional<core::Vec2> place = std::nullopt;
    u32 sightRadius = 0;
    std::vector<u64> explored;
};

/// Reads what WriteClock() wrote.
Clock ReadClock(core::Reader& archive) {
    Clock clock;
    bool placed = false;
    archive(clock.worldTicks, clock.months, clock.paused, placed);
    if (placed) {
        archive(clock.place.emplace());
    }
    archive(clock.sightRadius, clock.explored);
    return clock;
}

/// Gives `world` the calendar, pause, place, sight radius and explored tiles of `clock`.
void SetClock(WorldState& world, Clock clock) {
    world.worldTicks = clock.worldTicks;
    world.months = clock.months;
    world.paused = clock.paused;
    world.mapPlace = clock.place;
    world.sightRadius = clock.sightRadius;
    world.explored = std::move(clock.explored);
}

/// Gives each entity of `into` that `from` has `Component` on (every one of them, by stable ID) a copy of it, in `from`'s
/// storage order, so the copy iterates as the original does.
template<typename Component>
void CopyStorage(const core::Domain& from, core::Domain& into) {
    const auto* storage = from.Entities().storage<Component>();
    if (storage == nullptr) {
        return;
    }
    core::Registry& target = into.Entities();
    for (std::size_t index = 0; index < storage->size(); ++index) {
        const core::Entity entity = (*storage)[index];
        const core::Entity copied = into.Find(from.Entities().get<core::StableId>(entity));
        if constexpr (std::is_empty_v<Component>) {
            target.emplace<Component>(copied);
        }
        else {
            target.emplace<Component>(copied, storage->get(entity));
        }
    }
}

/// CopyStorage() of each of `Components`, in their order.
template<typename... Components>
void CopyStorages(const core::Domain& from, core::Domain& into, core::ComponentList<Components...> /*components*/) {
    (CopyStorage<Components>(from, into), ...);
}

/// A copy of `made`, a world as GenerateWorld() or BuildScratch() made it, without its scene: its world domain's entities
/// and components (those a save holds) in the same storage order, its travel, relationships, calendar, place on the
/// world map, explored tiles, sight radius and world-ID counter, its active domain empty and its scene-ID counter at its
/// range's start. Far cheaper than making it again, which routes every journey, and the same world, as making it is a pure
/// function of the seed and the data.
WorldState CopyOf(const WorldState& made) {
    WorldState copy{ core::State{
        DOMAINS, made.state.Seed(), made.state.Ids(), core::StableIdCounter{ .next = core::SCENE_ID_BASE } } };
    const core::Domain& from = made.state[WORLD];
    const auto* ids = from.Entities().storage<core::StableId>();
    for (std::size_t index = 0; ids != nullptr && index < ids->size(); ++index) {
        const bool restored = copy.state.Restore(WORLD, ids->get((*ids)[index]));
        PN_ASSERT(restored, "a world's entity copied twice");
    }
    CopyStorages(from, copy.state[WORLD], WorldComponents{});
    copy.relationships = made.relationships;
    copy.travel = made.travel;
    copy.worldTicks = made.worldTicks;
    copy.months = made.months;
    copy.paused = made.paused;
    copy.mapPlace = made.mapPlace;
    copy.explored = made.explored;
    copy.sightRadius = made.sightRadius;
    return copy;
}

/// A refusal of a save in `section` for `reason`, saying what the check found in `detail`.
std::unexpected<HostRefusal> Refuse(SaveSection section, Refused reason, std::string detail = {}) {
    return std::unexpected{ HostRefusal{ .section = section, .reason = reason, .detail = std::move(detail) } };
}

/// Reads into `world`, a copy of its section's base, the section's difference from it: its world domain's difference and
/// order, then its relationships, by a calendar of `months` months. Refuses, in `section`, with the first of those
/// `archive` fails on.
std::expected<void, HostRefusal> ReadWorldDifference(
    core::Reader& archive,
    WorldState& world,
    SaveSection section,
    u64 months
) {
    core::LoadDomainDelta(archive, world.state, WORLD, WorldComponents{});
    if (archive.Failed()) {
        return Refuse(section, Refused::Delta);
    }
    // In the order the saved world ran in, so the loaded one iterates as it did.
    core::LoadDomainOrder(archive, world.state[WORLD], WorldComponents{});
    if (archive.Failed()) {
        return Refuse(section, Refused::Order);
    }
    world.relationships.Load(archive, months); // checked against the state once the scene's domain is read too (Within())
    if (archive.Failed()) {
        return Refuse(section, Refused::Relationships);
    }
    return {};
}

/// Reads what a world section holds after its clock up to its difference: WORLD_VERSION, the layout and the hash of the
/// base it was written against, which it gives. Refuses, in `section`, with another WORLD_VERSION or layout (WorldLayout()),
/// or the section cut short; the version is checked before anything after it is read, as an older version lays that out
/// otherwise.
std::expected<u64, HostRefusal> ReadWorldIdentity(core::Reader& archive, SaveSection section) {
    u32 version = 0;
    archive(version);
    if (archive.Failed()) {
        return Refuse(section, Refused::Truncated);
    }
    if (version != WORLD_VERSION) {
        return Refuse(section, Refused::Version, std::format("version {}, and this game's is {}", version, WORLD_VERSION));
    }
    u64 layout = 0;
    u64 baseWorldHash = 0;
    archive(layout, baseWorldHash);
    if (archive.Failed()) {
        return Refuse(section, Refused::Truncated);
    }
    if (layout != WorldLayout()) {
        return Refuse(
            section, Refused::Layout, std::format("its layout hashes to {:016x}, this game's to {:016x}", layout, WorldLayout())
        );
    }
    return baseWorldHash;
}

/// Refuses, in `section`, a save whose base hashes to `saved` when the one this game made, `base`, hashes otherwise
/// (BaseWorldHash()).
std::expected<void, HostRefusal> CheckBaseWorld(u64 saved, const WorldState& base, SaveSection section) {
    const u64 made = BaseWorldHash(base);
    if (saved != made) {
        return Refuse(
            section,
            Refused::BaseWorld,
            std::format("its base hashes to {:016x}, the one this game makes to {:016x}", saved, made)
        );
    }
    return {};
}

/// A save's game's world, the base it was written against, as this game made it again, and the hash of that base
/// (BaseWorldHash()). A constructor, not an aggregate: WorldState has no default, and MSVC warns (C4623) where an
/// aggregate's default constructor is implicitly deleted.
struct ReadWorld {
    ReadWorld(WorldState readWorld, WorldState readBase, u64 readBaseWorldHash)
      : world(std::move(readWorld))
      , base(std::move(readBase))
      , baseWorldHash(readBaseWorldHash) {
    }

    WorldState world;
    WorldState base;
    u64 baseWorldHash;
};

/// The game's world as the section WriteGameWorld() wrote holds it, its state handing out scene IDs from `sceneIds`, and
/// the base it was written against, the base made again (GenerateWorld()) from the section's seed and `data`, routed over
/// `paths` (null without a map), and the world a copy of it. Refuses, in the world section, with the first check failed:
/// another generator version, other world data (core::GameData::BaseHash()), another WORLD_VERSION or layout, ID counters
/// out of their ranges, a base that hashes otherwise than the one made again, a world-ID counter behind the base's, a
/// world domain's difference core::LoadDomainDelta() or order core::LoadDomainOrder() refuses, relationships that can't be
/// read, or journeys Travel::LoadDelta() refuses; or the section cut short. Nothing is made for a section refused before
/// its base is compared.
std::expected<ReadWorld, HostRefusal> ReadGameWorld(
    core::Reader& archive,
    core::StableIdCounter sceneIds,
    const core::GameData& data,
    core::Paths* paths
) {
    constexpr SaveSection SECTION = SaveSection::World;
    u64 seed = 0;
    u32 generator = 0;
    u64 baseHash = 0;
    u64 next = 0;
    archive(seed, generator, baseHash, next);
    if (archive.Failed()) {
        return Refuse(SECTION, Refused::Truncated);
    }
    if (generator != GENERATOR_VERSION) {
        return Refuse(
            SECTION,
            Refused::GeneratorVersion,
            std::format("world generator version {}, and this game's is {}", generator, GENERATOR_VERSION)
        );
    }
    if (baseHash != data.BaseHash()) {
        return Refuse(
            SECTION,
            Refused::WorldData,
            std::format("its world map and names hash to {:016x}, this game's to {:016x}", baseHash, data.BaseHash())
        );
    }
    Clock clock = ReadClock(archive);
    const std::expected<u64, HostRefusal> baseWorldHash = ReadWorldIdentity(archive, SECTION);
    if (!baseWorldHash) {
        return std::unexpected{ baseWorldHash.error() };
    }
    const core::StableIdCounter ids{ .next = next };
    if (!core::State::CountersFit(ids, sceneIds)) {
        return Refuse(SECTION, Refused::Counters, std::format("next world ID {}, next scene ID {}", ids.next, sceneIds.next));
    }
    WorldState base{ core::State{ DOMAINS, seed } };
    GenerateWorld(base, data, paths);
    if (std::expected<void, HostRefusal> same = CheckBaseWorld(*baseWorldHash, base, SECTION); !same) {
        return std::unexpected{ std::move(same.error()) };
    }
    WorldState copy = CopyOf(base);
    ReadWorld made(std::move(copy), std::move(base), *baseWorldHash);
    WorldState& world = made.world;
    const WorldState& generated = made.base;
    world.state.SetSceneIds(sceneIds);
    if (ids.next < world.state.Ids().next) {
        return Refuse(
            SECTION,
            Refused::IdsBehind,
            std::format("its next ID, {}, is behind the {} its base hands out", ids.next, world.state.Ids().next)
        );
    }
    world.state.SetIds(ids);
    if (std::expected<void, HostRefusal> read = ReadWorldDifference(archive, world, SECTION, clock.months); !read) {
        return std::unexpected{ std::move(read.error()) };
    }
    if (!world.travel.LoadDelta(archive, generated.travel, world.state, data.world.get(), paths)) {
        return Refuse(SECTION, Refused::Journeys);
    }
    SetClock(world, std::move(clock));
    return made;
}

/// A dev scene's scratch world as the section WriteScratch() wrote holds it, its state handing out scene IDs from
/// `sceneIds`, and the base it was written against (in that order), which `makeBase()` gives (the scene's entry build,
/// BuildScratch()), and the world a copy of it. Refuses, in the scratch section, with the first check failed: another
/// WORLD_VERSION or layout, ID counters out of their ranges, a base that hashes otherwise than the one `makeBase()` gives,
/// a world-ID counter behind the base's, a world domain's difference or order that core::LoadDomainDelta() or
/// core::LoadDomainOrder() refuses, relationships that can't be read, or any travel, as a dev scene never shows the world
/// map; or the section cut short. No base is asked for when the section is refused before its base is compared.
template<typename MakeBase>
std::expected<std::pair<WorldState, std::shared_ptr<const WorldState>>, HostRefusal> ReadScratch(
    core::Reader& archive,
    core::StableIdCounter sceneIds,
    const MakeBase& makeBase
) {
    constexpr SaveSection SECTION = SaveSection::Scratch;
    u64 next = 0;
    archive(next);
    Clock clock = ReadClock(archive);
    const std::expected<u64, HostRefusal> baseWorldHash = ReadWorldIdentity(archive, SECTION);
    if (!baseWorldHash) {
        return std::unexpected{ baseWorldHash.error() };
    }
    const core::StableIdCounter ids{ .next = next };
    if (!core::State::CountersFit(ids, sceneIds)) {
        return Refuse(SECTION, Refused::Counters, std::format("next world ID {}, next scene ID {}", ids.next, sceneIds.next));
    }
    std::shared_ptr<const WorldState> base = makeBase();
    if (std::expected<void, HostRefusal> same = CheckBaseWorld(*baseWorldHash, *base, SECTION); !same) {
        return std::unexpected{ std::move(same.error()) };
    }
    std::pair<WorldState, std::shared_ptr<const WorldState>> made(CopyOf(*base), std::move(base));
    WorldState& world = made.first;
    world.state.SetSceneIds(sceneIds);
    if (ids.next < world.state.Ids().next) {
        return Refuse(
            SECTION,
            Refused::IdsBehind,
            std::format("its next ID, {}, is behind the {} its scene's build hands out", ids.next, world.state.Ids().next)
        );
    }
    world.state.SetIds(ids);
    if (std::expected<void, HostRefusal> read = ReadWorldDifference(archive, world, SECTION, clock.months); !read) {
        return std::unexpected{ std::move(read.error()) };
    }
    if (!world.travel.LoadDelta(archive, Travel{}, world.state, nullptr, nullptr)) {
        return Refuse(SECTION, Refused::Journeys);
    }
    SetClock(world, std::move(clock));
    return made;
}

/// `point` in the units of the step area round `portal`, where the step area is the unit circle.
core::Vec2 StepAreaUnits(core::Vec2 point, core::Vec2 portal) {
    const core::Vec2 away = point - portal;
    return { .x = away.x / PORTAL_RADIUS, .y = away.y / (PORTAL_RADIUS * PORTAL_DEPTH_RATIO) };
}

/// Clears the running scene out of `state`: each world NPC it brought in goes back to the world domain under its stable
/// ID (Deactivate()), and the scene's own entities are destroyed.
void ClearScene(core::State& state) {
    const auto* ids = std::as_const(state)[ACTIVE].Entities().storage<core::StableId>();
    if (ids == nullptr) {
        return;
    }
    std::vector<core::StableId> present;
    present.reserve(ids->size());
    for (std::size_t index = 0; index < ids->size(); ++index) {
        present.push_back(ids->get((*ids)[index]));
    }
    for (const core::StableId entity : present) {
        if (std::to_underlying(entity) >= core::SCENE_ID_BASE) {
            state.Destroy(entity);
            continue;
        }
        PN_ASSERT(
            state[ACTIVE].Entities().all_of<Npc>(state[ACTIVE].Find(entity)), "a world entity in a scene that isn't an NPC"
        );
        Deactivate(state, entity);
    }
}

/// Whether the active domain's combat components come as combat reads them: every creature has health and only
/// creatures do, a creature is dying exactly when its health is out, an arriving one has the body and orbit it
/// eases between, and only something with health is afflicted.
bool CombatConsistent(const core::Registry& entities) {
    const auto hasHealth = [&entities](core::Entity entity) { return entities.all_of<Health>(entity); };
    const auto livesOrDies = [&entities](core::Entity entity) {
        return entities.all_of<Creature>(entity) &&
               (entities.get<Health>(entity).current == 0) == entities.all_of<Dying>(entity);
    };
    const auto hasBody = [&entities](core::Entity entity) { return entities.all_of<Body>(entity); };
    const auto bodyAndOrbit = [&entities](core::Entity entity) { return entities.all_of<Body, Orbit>(entity); };
    return std::ranges::all_of(entities.view<const Creature>(), hasHealth) &&
           std::ranges::all_of(entities.view<const Health>(), livesOrDies) &&
           std::ranges::all_of(entities.view<const Dying>(), hasHealth) &&
           std::ranges::all_of(entities.view<const Arriving>(), bodyAndOrbit) &&
           std::ranges::all_of(entities.view<const Caster>(), hasHealth) &&
           std::ranges::all_of(entities.view<const Dashing>(), hasBody) &&
           std::ranges::all_of(entities.view<const Afflictions>(), hasHealth);
}

/// Whether every NPC's cell and home suit the scene: with a world map, a tile on it and a city's place index; without,
/// no home.
bool NpcsPlaced(const core::State& state, const core::WorldMap* map) {
    const auto placed = [map](const Npc& person) {
        if (map == nullptr) {
            return person.home == NO_HOME;
        }
        return person.cell < map->Columns() * map->Rows() && person.home < map->Places().size() &&
               map->Places()[person.home].kind == core::PlaceKind::City;
    };
    return std::ranges::all_of(std::to_array({ ACTIVE, WORLD }), [&](core::DomainIndex domain) {
        const auto npcs = state[domain].Entities().view<const Npc>();
        return std::ranges::all_of(npcs, [&](core::Entity entity) { return placed(npcs.get<const Npc>(entity)); });
    });
}

/// Whether every ID in `entities`, the registry of domain `domain`, is in the range its domain holds: only world-range
/// IDs in the world domain, and in the active domain a world-range ID only on an NPC.
bool IdsSuitDomain(const core::Registry& entities, core::DomainIndex domain) {
    return std::ranges::all_of(entities.view<const core::StableId>().each(), [&](const auto& row) {
        const bool worldRange = std::to_underlying(std::get<1>(row)) < core::SCENE_ID_BASE;
        if (domain == WORLD) {
            return worldRange;
        }
        return !worldRange || entities.all_of<Npc>(std::get<0>(row));
    });
}

/// Whether every entity has the components that code reads together with the ones it has: a save can
/// hold any mix, and a missing partner would be read anyway (the month step reads an Npc's Needs,
/// publishing a Look's Body, applying the game data a Creature's Look, deactivating an active Npc's Body).
bool Consistent(const core::State& state) {
    for (const core::DomainIndex domain : { ACTIVE, WORLD }) {
        const core::Registry& entities = state[domain].Entities();
        if (!IdsSuitDomain(entities, domain)) {
            return false;
        }
        for (const core::Entity entity : entities.view<const Npc>()) {
            if (!entities.all_of<Needs>(entity) || (domain == ACTIVE && !entities.all_of<Body>(entity))) {
                return false;
            }
        }
        for (const core::Entity entity : entities.view<const Look>()) {
            if (!entities.all_of<Body>(entity)) {
                return false;
            }
        }
        for (const core::Entity entity : entities.view<const Creature>()) {
            if (!entities.all_of<Look>(entity)) {
                return false;
            }
        }
    }
    return CombatConsistent(state[ACTIVE].Entities()); // the world domain saves no combat components
}

// The world clock's last tick: the first of the last month (LAST_MONTH), where the calendar ends.
constexpr u64 CALENDAR_END = LAST_MONTH * TICKS_PER_MONTH;
// The world clock past which nobody sets out: journeys count signed ticks, and this leaves far more room than any visit
// lasts past its month.
constexpr u64 TRAVEL_END = static_cast<u64>(std::numeric_limits<i64>::max() / 2);

/// Whether a saved world clock fits the month steps run: within the month after the last step, or at its end, the next
/// step due, and never past the calendar's end.
bool ClockFits(u64 worldTicks, u64 months) {
    const u64 month = worldTicks / TICKS_PER_MONTH;
    return worldTicks <= CALENDAR_END &&
           (month == months || (month > months && month - months == 1 && worldTicks % TICKS_PER_MONTH == 0));
}

/// The world `map` covers, in world units, from its top-left tile's corner to its bottom-right tile's.
core::Rect MapArea(const core::WorldMap& map) {
    return WorldMapArea(map);
}

/// Whether `world`, read from a save, holds together for `map` (null for a world that never shows the world map: a dev
/// scene's, or the game's in a game without the map): every NPC placed for it (NpcsPlaced()), its clock within its month
/// steps (ClockFits()), its explored tiles the map's (core::FogBitsFit(): none without one), its sight no farther than
/// core::MAX_SIGHT, and neither paused, keeping a place on the map nor seeing any distance without one; a place kept is
/// a point on the map (core::Contains() of MapArea(): a NaN or infinite one is off it).
bool WorldFits(const WorldState& world, const core::WorldMap* map) {
    const bool placeFits = !world.mapPlace || (map != nullptr && core::Contains(MapArea(*map), *world.mapPlace));
    const std::size_t tiles = map != nullptr ? static_cast<std::size_t>(map->Columns()) * map->Rows() : 0;
    const bool fogFits = core::FogBitsFit(world.explored, tiles) && world.sightRadius <= core::MAX_SIGHT &&
                         (world.sightRadius == 0 || map != nullptr);
    return NpcsPlaced(world.state, map) && ClockFits(world.worldTicks, world.months) && (!world.paused || map != nullptr) &&
           placeFits && fogFits;
}

/// Whether the player's route read from a save can be walked: none, or, on `map` (null where the scene shows none) with
/// the world clock at `worldTicks` within journeys' ticks, a journey of `player` alone with one tile route leg by
/// core::WALKING of a step at least that LegSound() accepts.
bool RouteFits(const std::optional<core::Journey>& route, core::StableId player, const core::WorldMap* map, u64 worldTicks) {
    if (!route) {
        return true;
    }
    if (map == nullptr || player == core::StableId{} || worldTicks > TRAVEL_END || route->members.size() != 1 ||
        route->members.front() != player || route->parts.size() != 1 || route->parts.front().stay) {
        return false;
    }
    const core::Leg& leg = route->parts.front().leg;
    return leg.profile == core::WALKING && leg.tiles.size() >= 2 && LegSound(leg, *map);
}

core::SceneId SceneIdOf(const core::Manifest& manifest, core::SceneKey scene) {
    const std::optional<core::SceneId> found = manifest.SceneNamed(SceneName(scene));
    PN_ASSERT(found.has_value(), "the manifest lacks a scene: main checks it at start");
    return found.value_or(core::SceneId{});
}

// What assets/data/creatures.yaml and abilities.yaml ship. Parts rather than one GameData, which holds the world map's
// pointer and so is neither a constant expression nor free to destroy at exit.
constexpr core::CreatureData BUILT_IN_CULTIVATOR{ .sprite = SpriteId::Cultivator,
                                                  .health = 1'000,
                                                  .walkSpeed = 4.0F, // 240 world units a second at full stick
                                                  .sight = 3 };
// A lap in about 17 seconds.
constexpr core::CreatureData BUILT_IN_FOX{ .sprite = SpriteId::Fox,
                                           .health = 1'200,
                                           .orbitRadius = 300.0F,
                                           .orbitWobble = 40.0F,
                                           .orbitSpeed = 0.006F,
                                           .orbitsPlayer = true };
constexpr core::Abilities BUILT_IN_ABILITIES{
    .qiMax = 100,
    .qiStart = 50,
    .table = { {
        {},
        { .slot = core::SlotKind::Generator,
          .cooldownTicks = 15,
          .qiGain = 10,
          .damage = 140,
          .hit = core::HitKind::Burn,
          .radius = 120.0F,
          .affliction = { .ticks = 3, .damage = 40 },
          .speed = 25.0F },
        { .slot = core::SlotKind::Spender,
          .cooldownTicks = 30,
          .qiCost = 25,
          .damage = 360,
          .hit = core::HitKind::Poison,
          .radius = 90.0F,
          .affliction = { .ticks = 4, .damage = 60 } },
        { .slot = core::SlotKind::Movement, .cooldownTicks = 60, .distance = 260.0F, .durationTicks = 9 },
        { .slot = core::SlotKind::Special,
          .cooldownTicks = 360,
          .qiCost = 60,
          .damage = 20,
          .radius = 260.0F,
          .volley = { .count = 1'000,
                      .waves = 10,
                      .ringRadius = 160.0F,
                      .ringStep = 38.0F,
                      .scatter = 0.0F,
                      .angleJitter = 0.0F,
                      .staggerTicks = 3,
                      .waveGapTicks = 9,
                      .outTicks = 7,
                      .holdTicks = 18,
                      .departJitterTicks = 15,
                      .flightTicks = 102,
                      .sweep = 420.0F,
                      .sweepJitter = 0.6F,
                      .fadeTicks = 18 },
          .seal = core::SealCast{ .key = core::SealKeyOf("sword_formation"), .size = 420.0F } },
    } },
    .loadout = { {
        core::AbilityKind::FireBolt,
        core::AbilityKind::PoisonLance,
        core::AbilityKind::Dash,
        core::AbilityKind::FlyingSwords,
        core::AbilityKind::None,
        core::AbilityKind::None,
        core::AbilityKind::None,
        core::AbilityKind::None,
    } },
};

/// How a walker is drawn: its sprite, and the width scale that turns it the way it faces.
struct Pose {
    SpriteId sprite = SpriteId{};
    f32 widthScale = 1.0F;
};

/// How a figure standing in `standing` is drawn by its walk clip `clip` having walked as `walked` says: the frame
/// core::PoseSprite() picks, mirrored while it faces left.
Pose PoseOf(const core::WalkClip& clip, SpriteId standing, const core::Walked& walked) {
    return { .sprite = core::PoseSprite(&clip, standing, walked.distance, walked.moving),
             .widthScale = walked.facesLeft ? -1.0F : 1.0F };
}

/// How `entity`, which looks as `look` says, is drawn: `player`, whose walk is `walked`, by PoseOf() with its sprite's walk
/// clip in `animations`; every other entity, and the player without a clip, in its own sprite, unmirrored (only the
/// cultivator's walk is kept, so the crowds stand in their sprite whatever clip it has).
Pose DrawnPoseOf(
    core::StableId entity,
    const Look& look,
    core::StableId player,
    const core::Animations* animations,
    const core::Walked& walked
) {
    if (entity != player || animations == nullptr) {
        return { .sprite = look.sprite };
    }
    const core::WalkClip* const clip = animations->WalkOf(look.sprite);
    return clip != nullptr ? PoseOf(*clip, look.sprite, walked) : Pose{ .sprite = look.sprite };
}

/// How member 0 of `journey` on `map` is drawn at `tick` by `clip`, the walk clip of the figure standing in `standing`:
/// PoseOf() how far it has walked, from what the journey keeps of its walk, `kept[index]`, and the walk tables in `walks`;
/// with no clip, standing unmirrored, as a figure without one has no side-on frames to step through or turn (`kept` may
/// then be empty).
Pose PoseOn(
    const core::WorldMap& map,
    const core::Journey& journey,
    i64 tick,
    const core::WalkClip* clip,
    SpriteId standing,
    std::span<core::KeptWalk> kept,
    std::size_t index,
    core::LegWalks& walks
) {
    if (clip == nullptr) {
        return { .sprite = standing, .widthScale = 1.0F };
    }
    return PoseOf(*clip, standing, core::WalkedAt(map, journey, tick, kept[index], walks));
}

/// A save's header: its scene and the session's scene-ID counter.
struct SavedHeader {
    u8 scene = 0;
    core::StableIdCounter sceneIds{};
};

/// The header Host::Save() wrote, read from `archive` by a game with the world map when `hasMap`. Refuses, in the header,
/// with the first check failed: another ARENA_FORMAT, a scene this game doesn't have, or one showing the world map in a
/// game without it; or the header cut short.
std::expected<SavedHeader, HostRefusal> ReadHeader(core::Reader& archive, bool hasMap) {
    constexpr SaveSection SECTION = SaveSection::Header;
    u32 format = 0;
    SavedHeader header;
    u64 sceneNext = 0;
    archive(format, header.scene, sceneNext);
    if (archive.Failed()) {
        return Refuse(SECTION, Refused::Truncated);
    }
    if (format != ARENA_FORMAT) {
        return Refuse(SECTION, Refused::Format, std::format("format {}, and this game's is {}", format, ARENA_FORMAT));
    }
    if (header.scene >= Scenes().size()) {
        return Refuse(SECTION, Refused::UnknownScene, std::format("scene {}, of {} there are", header.scene, Scenes().size()));
    }
    // A scene that shows the world map can't run without it, so a save of one is refused by a game that lacks the map.
    const SceneTraits& traits = SceneOf(core::SceneKey{ header.scene }).Traits();
    if (traits.worldMap && !hasMap) {
        return Refuse(SECTION, Refused::NeedsWorldMap, std::format("the {} scene", traits.name));
    }
    header.sceneIds = { .next = sceneNext };
    return header;
}

/// A save's scene section: the player, the selection, the player's route and the fight.
struct SavedScene {
    core::StableId player{};
    core::StableId selected{};
    std::optional<core::Journey> route = std::nullopt;
    Combat combat;
};

/// The scene section Host::Save() wrote, read from `archive` to its end, its active domain into `running`'s state.
/// Refuses, in the scene section, with the first check failed: another ACTIVE_VERSION or layout (ActiveLayout()), an
/// active domain, a route or a fight that can't be read, or bytes after it; or the section cut short. What it read is
/// checked by CheckScene().
std::expected<SavedScene, HostRefusal> ReadScene(core::Reader& archive, WorldState& running) {
    constexpr SaveSection SECTION = SaveSection::Scene;
    SavedScene scene;
    u32 version = 0;
    archive(scene.player, scene.selected, version);
    if (archive.Failed()) {
        return Refuse(SECTION, Refused::Truncated);
    }
    if (version != ACTIVE_VERSION) {
        return Refuse(SECTION, Refused::Version, std::format("version {}, and this game's is {}", version, ACTIVE_VERSION));
    }
    // Read only once the version is this game's, as an older version holds no layout here.
    u64 layout = 0;
    archive(layout);
    if (archive.Failed()) {
        return Refuse(SECTION, Refused::Truncated);
    }
    if (layout != ActiveLayout()) {
        return Refuse(
            SECTION,
            Refused::Layout,
            std::format("its layout hashes to {:016x}, this game's to {:016x}", layout, ActiveLayout())
        );
    }
    core::LoadDomain(archive, running.state, ACTIVE, ActiveComponents{});
    if (archive.Failed()) {
        return Refuse(SECTION, Refused::SceneDomain);
    }
    bool walking = false;
    archive(walking);
    if (archive.Failed()) {
        return Refuse(SECTION, Refused::Truncated);
    }
    if (walking) {
        archive(scene.route.emplace());
        if (archive.Failed()) {
            return Refuse(SECTION, Refused::Route);
        }
    }
    scene.combat.Load(archive);
    if (archive.Failed()) {
        return Refuse(SECTION, Refused::Combat);
    }
    if (archive.Remaining() != 0) {
        const std::size_t extra = archive.Remaining();
        return Refuse(SECTION, Refused::TrailingBytes, std::format("{} {}", extra, extra == 1 ? "byte" : "bytes"));
    }
    return scene;
}

/// Checks `world`, read whole as the save's section `section`, against `map` (none for a world that can't show it).
/// Refuses with the first check failed: components that don't fit together, a world that doesn't fit the map
/// (WorldFits()), or relationships naming an NPC outside it.
std::expected<void, HostRefusal> CheckWorld(const WorldState& world, const core::WorldMap* map, SaveSection section) {
    if (!Consistent(world.state)) {
        return Refuse(section, Refused::Inconsistent);
    }
    if (!WorldFits(world, map)) {
        return Refuse(section, Refused::OffMap);
    }
    if (!world.relationships.Within(world.state)) {
        return Refuse(section, Refused::RelationshipsOutside);
    }
    return {};
}

/// Checks `scene`, read as the save's scene section, against `running`, the world it runs in, whose clock a route is timed
/// by over `routeMap` (none in a scene without the world map), the save made at simulation tick `simulationTick`. Refuses,
/// in the scene section, with the first check failed: a player with no body there, a route the player couldn't walk
/// (RouteFits()), a player standing off the world map, a volley aiming at a living target that is no creature there, or a flash
/// or a seal that starts after `simulationTick`.
std::expected<void, HostRefusal> CheckScene(
    const SavedScene& scene,
    const WorldState& running,
    const core::WorldMap* routeMap,
    u64 simulationTick
) {
    constexpr SaveSection SECTION = SaveSection::Scene;
    const core::State& state = running.state;
    const bool playerFound =
        scene.player == core::StableId{} ||
        (state.DomainOf(scene.player) == ACTIVE && state[ACTIVE].Entities().all_of<Body>(state[ACTIVE].Find(scene.player)));
    if (!playerFound) {
        return Refuse(SECTION, Refused::PlayerMissing, std::format("player {}", std::to_underlying(scene.player)));
    }
    if (routeMap != nullptr && scene.player != core::StableId{} &&
        !core::Contains(MapArea(*routeMap), state[ACTIVE].Entities().get<Body>(state[ACTIVE].Find(scene.player)).current)) {
        return Refuse(
            SECTION, Refused::PlayerOffMap, std::format("player {} stands off the map", std::to_underlying(scene.player))
        );
    }
    if (!RouteFits(scene.route, scene.player, routeMap, running.worldTicks)) {
        return Refuse(SECTION, Refused::RouteDoesntFit);
    }
    if (!scene.combat.AimsAtCreatures(state)) {
        return Refuse(SECTION, Refused::AimsAtMissing);
    }
    if (!scene.combat.FlashesStartBy(simulationTick)) {
        return Refuse(SECTION, Refused::FlashesStartLate, std::format("saved at tick {}", simulationTick));
    }
    if (!scene.combat.SealsStartBy(simulationTick)) {
        return Refuse(SECTION, Refused::SealsStartLate, std::format("saved at tick {}", simulationTick));
    }
    return {};
}

/// The sprite a traveller on the world map stands in.
constexpr SpriteId TRAVELLER_SPRITE = SpriteId::Villager;

/// The walk clip of TRAVELLER_SPRITE in `animations`, if any.
const core::WalkClip* TravellerClip(const core::Animations* animations) {
    return animations != nullptr ? animations->WalkOf(TRAVELLER_SPRITE) : nullptr;
}

/// A hash of `route`, none included: equal before and after a decision exactly when it left the route as it was.
u64 RouteHash(const std::optional<core::Journey>& route) {
    core::Hasher hasher;
    hasher(route.has_value());
    if (route) {
        hasher(*route);
    }
    return hasher.Value();
}

} // namespace

bool InStepArea(core::Vec2 point, core::Vec2 portal) {
    const core::Vec2 units = StepAreaUnits(point, portal);
    return (units.x * units.x) + (units.y * units.y) <= 1.0F;
}

// Hashed once each: core::LayoutHash() isn't constexpr, and the scene section's writer runs on every state hash.
u64 WorldLayout() {
    static const u64 layout = core::LayoutHash(WorldComponents{});
    return layout;
}

u64 ActiveLayout() {
    static const u64 layout = core::LayoutHash(ActiveComponents{});
    return layout;
}

u64 BaseWorldHash(const WorldState& world) {
    core::Hasher hasher;
    HashWorld(hasher, world);
    return hasher.Value();
}

core::GameData BuiltInData() {
    return core::GameData{
        .cultivator = BUILT_IN_CULTIVATOR,
        .fox = BUILT_IN_FOX,
        .abilities = BUILT_IN_ABILITIES,
        .combat = core::CombatRules{}, // the shipped rules; a test checks that abilities.yaml says the same
        .world = nullptr,
    };
}

bool Host::IsCombatScene() const {
    return Running().Traits().combat;
}

core::SceneFacts Host::FactsOf(core::SceneKey scene) const {
    return {
        .key = scene,
        .sprites = SceneIdOf(*m_manifest, scene),
        .combat = SceneOf(scene).Traits().combat,
    };
}

std::optional<core::SceneFacts> Host::Requested() const {
    if (m_loaded) {
        return FactsOf(m_loaded->scene);
    }
    return m_requested.transform([this](core::SceneKey scene) { return FactsOf(scene); });
}

WorldContext Host::LiveContext() {
    return WorldContext{ Live(), *m_manifest, m_data, m_player };
}

std::shared_ptr<const WorldState> Host::ScratchBase(core::SceneKey scene) const {
    if (m_scratchBase && scene == m_scratchBaseScene) {
        return m_scratchBase;
    }
    auto built = std::make_shared<WorldState>(core::State{ DOMAINS, NEW_GAME_SEED });
    core::StableId player{}; // the base's own, never the running scene's
    WorldContext context{ *built, *m_manifest, m_data, player };
    BuildScratch(*built, SceneOf(scene), context);
    return built;
}

void Host::EnterScene() {
    ++m_fogVersion; // a scene entered, or a load, hands the fog on afresh
    if (m_loaded) {
        m_world = std::move(m_loaded->world);
        if (m_legWalks) {
            m_legWalks->Clear(); // the journeys loaded replace those its tables were made for
        }
        m_base = std::move(m_loaded->base);
        m_baseHash = m_loaded->baseHash;
        m_baseWorldHash = m_loaded->baseWorldHash;
        m_scratch = std::move(m_loaded->scratch);
        if (m_loaded->scratchBase) { // a game scene's save keeps the last dev scene's base
            m_scratchBase = std::move(m_loaded->scratchBase);
            m_scratchBaseScene = m_loaded->scene;
        }
        m_combat = std::move(m_loaded->combat);
        m_scene = m_loaded->scene;
        m_sceneId = SceneIdOf(*m_manifest, m_scene);
        m_player = m_loaded->player;
        m_selected = m_loaded->selected;
        m_route = std::move(m_loaded->route);
        m_loaded.reset();
        DropKeptWalks(); // kept for the journeys the load replaced, in the tables cleared above
        m_worldTicksBefore = Live().worldTicks;
        m_requested.reset(); // the load replaces the scene a CycleScene asked for
        ApplyData();
        RestartDrawnShift();
        m_playerWalk = {};
        return;
    }
    PN_ASSERT(m_requested.has_value(), "a scene entered that nothing asked for");
    if (!m_requested) {
        return; // with assertions off, the scene and its fight stay as they are
    }
    Build(*m_requested);
}

Host::Host(std::shared_ptr<const core::Manifest> manifest, core::SceneKey scene, core::GameData data)
  : m_manifest{ std::move(manifest) }
  , m_world{ core::State{ DOMAINS, NEW_GAME_SEED } }
  , m_base{ core::State{ DOMAINS, NEW_GAME_SEED } }
  , m_data{ std::move(data) }
  , m_scene{ scene }
  , m_sceneId{ SceneIdOf(*m_manifest, m_scene) } {
    if (m_data.world != nullptr) {
        m_paths.emplace(m_data.world);
        m_roadCurves.emplace(*m_data.world);
        m_legWalks.emplace(*m_data.world);
    }
    GenerateWorld(m_base, m_data, m_paths ? &*m_paths : nullptr);
    m_world = CopyOf(m_base);
    m_baseHash = m_data.BaseHash();
    Build(m_scene);
}

/// The running scene's fight, selection, player and route go, and so do its entities, the world NPCs it brought in going
/// back to the game's world; a dev scene's scratch world goes whole. Then a dev scene gets a scratch world made afresh
/// (BuildScratch()), its calendar at the start, kept as it was made for its saves to be written against (the one kept from
/// an earlier visit, which is the same world, when it was this scene), and a game scene
/// runs on the game's world, which keeps its calendar, its pause, its travel and its NPCs. The scene IDs carry on from the
/// last scene's, so none is handed out twice in a session.
void Host::Build(core::SceneKey scene) {
    const core::StableIdCounter sceneIds = Live().state.SceneIds();
    if (!m_scratch) {
        ClearScene(m_world.state);
    }
    m_combat = Combat{};
    m_combat.SetRules(m_data.combat);
    m_scene = scene;
    m_sceneId = SceneIdOf(*m_manifest, scene);
    m_requested.reset();
    m_player = {};
    m_selected = {};
    m_route.reset();
    m_drawnShift = {};
    m_playerWalk = {};
    const SceneTraits& traits = Running().Traits();
    if (traits.devScene) {
        m_scratch.emplace(core::State{ DOMAINS, NEW_GAME_SEED });
    }
    else {
        m_scratch.reset();
    }
    WorldState& world = Live();
    world.state.SetSceneIds(sceneIds);
    m_worldTicksBefore = world.worldTicks;
    PN_ASSERT(!traits.worldMap || m_data.world != nullptr, "a world scene built without the world map: CheckScenes()");
    PN_ASSERT(traits.devScene || traits.worldNpcs == 0, "a game scene spawning a crowd into the game's world");
    WorldContext context = LiveContext();
    if (traits.devScene) {
        BuildScratch(world, Running(), context);
        if (!m_scratchBase || m_scratchBaseScene != scene) {
            m_scratchBase = std::make_shared<const WorldState>(CopyOf(world));
            m_scratchBaseScene = scene;
        }
    }
    else {
        Running().Build(context);
    }
    if (traits.worldMap) {
        world.mapPlace.reset(); // the cultivator stands there again, so its foot is where it is
        ExploreRoundFoot();
    }
}

void Host::CastAction(const core::Action& action, const core::TickCounters& counters, std::vector<core::Event>& events) {
    if (IsCombatScene()) {
        m_combat.Cast(Live().state, *m_manifest, m_data.abilities, m_player, action, counters, events);
        return;
    }
    PN_LOG_DEBUG("tick {}: a cast is ignored: the scene {} is no combat scene", counters.simulation, Running().Traits().name);
}

void Host::Tick(const core::TickCounters& counters, const core::TickInput& input, std::vector<core::Event>& events) {
    PN_PROFILE_ZONE();
    WorldState& world = Live();
    m_worldTicksBefore = world.worldTicks;
    if (std::ranges::contains(input.actions, core::ActionKind::CycleScene, &core::Action::kind)) {
        const core::SceneKey next = NextScene(m_scene);
        PN_LOG_INFO("tick {}: the scene changes to {}", counters.simulation, SceneName(next));
        Leave(next, false, counters.simulation, events);
        return;
    }
    TakeActions(input.actions, counters, events);
    const bool clockRuns = Running().Traits().worldMap && !world.paused && !MonthDue() && world.worldTicks < CALENDAR_END;
    const bool dashing = Combat::Dash(world.state, m_player, counters.simulation);
    const bool held = input.held.move.x != 0.0F || input.held.move.y != 0.0F;
    if (!dashing) {
        // A route walks to where the clock is by the end of the tick, so the portal sees the step it takes.
        Move(input.held.move, clockRuns ? world.worldTicks + 1 : world.worldTicks, counters.simulation);
    }
    StepPlayerWalk(dashing);
    ExploreRoundFoot();
    // A route may cross the step area or stop in it (an ended route, a click on the tile it stands on, the pause), so only
    // the player's own step or dash, while the world runs, goes through.
    if ((dashing || held) && !world.paused && OnPortal()) {
        const core::SceneKey next = NextWalkableScene(m_scene);
        PN_LOG_INFO("tick {}: the cultivator steps through the portal to {}", counters.simulation, SceneName(next));
        Leave(next, true, counters.simulation, events);
        return;
    }
    if (clockRuns) {
        ++world.worldTicks;
    }
    core::Domain& active = world.state[ACTIVE];
    if (m_player != core::StableId{}) {
        const core::Vec2 player = PlayerBody().current;
        for (auto [entity, creature, orbit] : active.Entities().view<const Creature, Orbit>().each()) {
            if (DataOf(creature.kind).orbitsPlayer) {
                orbit.centre = player;
            }
        }
    }
    for (auto [entity, body, orbit] : active.Entities().view<Body, const Orbit>().each()) {
        body.previous = body.current;
        body.current = OrbitPoint(orbit, counters.simulation);
    }
    for (auto [entity, spin] : active.Entities().view<Spin>().each()) {
        spin.previous = spin.current;
        spin.current = std::remainder(spin.current + spin.speed, TURN); // stays precise however long it turns
    }
    const u32 respawns = m_combat.Tick(world.state, counters.simulation);
    // Before the respawns, which circle the player if there still is one.
    if (m_selected != core::StableId{} && !world.state.DomainOf(m_selected)) {
        PN_LOG_INFO("tick {}: the selected entity {} is gone", counters.simulation, std::to_underlying(m_selected));
        m_selected = {};
    }
    if (m_player != core::StableId{} && !world.state.DomainOf(m_player)) {
        PN_LOG_INFO("tick {}: the player's cultivator died and is gone", counters.simulation);
        m_player = {};
        m_route.reset(); // a route belongs to the cultivator that walks it
        RestartDrawnShift();
    }
    WorldContext context = LiveContext();
    for (u32 index = 0; index < respawns; ++index) {
        Running().Respawn(context, counters, index);
    }
    DecideActive(active, world.state.Seed(), counters.state, counters.simulation);
    WalkActive(active);
    Running().Tick(context, counters, events);
    if (std::ranges::contains(input.actions, core::ActionKind::DebugBurst, &core::Action::kind)) {
        DebugBurst(counters, events);
    }
    // Last, once everything that moves or kills this tick has.
    m_combat.Strike(world.state, *m_manifest, counters.simulation, events);
}

bool Host::Decide(const core::TickCounters& counters, std::span<const core::Action> actions) {
    const core::StableId selected = m_selected;
    // A walk-to may plan the very route it replaces (the same tile clicked twice), which changes nothing.
    const u64 route = RouteHash(m_route);
    for (const core::Action& action : actions) {
        if (action.kind == core::ActionKind::Select) {
            Select(action.target);
        }
        else if (action.kind == core::ActionKind::WalkTo) {
            WalkTo(action.point, counters.simulation);
        }
    }
    return m_selected != selected || RouteHash(m_route) != route;
}

void Host::TakeActions(
    std::span<const core::Action> actions,
    const core::TickCounters& counters,
    std::vector<core::Event>& events
) {
    for (const core::Action& action : actions) {
        if (action.kind == core::ActionKind::Select) {
            Select(action.target);
        }
        else if (action.kind == core::ActionKind::Cast) {
            CastAction(action, counters, events);
        }
        else if (action.kind == core::ActionKind::TogglePause) {
            ToggleWorldPause(counters.simulation);
        }
        else if (action.kind == core::ActionKind::WalkTo) {
            WalkTo(action.point, counters.simulation);
        }
    }
}

void Host::ToggleWorldPause(u64 tick) {
    if (!Running().Traits().worldMap) {
        PN_LOG_DEBUG("tick {}: the world pause is ignored: the scene {} shows no world map", tick, Running().Traits().name);
        return;
    }
    bool& paused = Live().paused;
    paused = !paused;
    PN_LOG_INFO("tick {}: the world is {}", tick, paused ? "paused" : "resumed");
}

void Host::WalkTo(core::Vec2 point, u64 tick) {
    if (!Running().Traits().worldMap) {
        PN_LOG_DEBUG("tick {}: a walk-to is ignored: the scene {} shows no world map", tick, Running().Traits().name);
        return;
    }
    // On the map a press on open ground walks rather than selecting nothing, so it must also be what lets a selection go.
    if (m_selected != core::StableId{}) {
        PN_LOG_INFO("tick {}: a walk-to lets go of the selected entity {}", tick, std::to_underlying(m_selected));
        m_selected = {};
    }
    if (m_player == core::StableId{}) {
        PN_LOG_DEBUG("tick {}: a walk-to is ignored: there is no cultivator to walk", tick);
        return;
    }
    if (Live().worldTicks > TRAVEL_END) {
        PN_LOG_DEBUG("tick {}: a walk-to is ignored: the world clock is past where journeys can be timed", tick);
        return;
    }
    if (m_data.cultivator.walkSpeed <= 0.0F) {
        PN_LOG_DEBUG("tick {}: a walk-to is ignored: the cultivator has no walk speed", tick);
        return;
    }
    const core::WorldMap& map = *m_data.world;
    if (!core::Contains(MapArea(map), point)) {
        PN_LOG_DEBUG("tick {}: a walk-to ({}, {}) off the map is ignored", tick, point.x, point.y);
        return;
    }
    const core::Vec2 foot = PlayerBody().current;
    const u32 target = map.TileAt(point);
    const u32 from = map.TileAt(foot);
    const std::optional<core::Vec2> portal = Portal();
    // The portal's tile may be the only way there; Tick keeps a route from entering the portal all the same.
    const std::vector<u32> tiles = portal ? core::FindShortestRouteAround(map, from, target, map.TileAt(*portal))
                                          : core::FindShortestRoute(map, from, target);
    if (tiles.empty()) {
        PN_LOG_DEBUG("tick {}: a walk-to tile {} is ignored: no way there on foot", tick, target);
        return;
    }
    if (tiles.size() == 1) {
        // A route of the one tile would jump the foot to its centre, or be a step of no ticks that never ends.
        m_route.reset();
        PN_LOG_DEBUG("tick {}: the cultivator already stands on tile {} and stops there", tick, target);
        return;
    }
    std::optional<core::Leg> leg =
        core::MakePacedLeg(map, static_cast<i64>(Live().worldTicks), foot, tiles, m_data.cultivator.walkSpeed);
    if (!leg || core::EndTick(*leg) > static_cast<i64>(TRAVEL_END)) {
        PN_LOG_DEBUG(
            "tick {}: a walk-to tile {} is ignored: the walk there takes longer than a route can be timed", tick, target
        );
        return;
    }
    core::Journey route;
    route.members = { m_player };
    route.parts.push_back({ .stay = false, .leg = std::move(*leg) });
    PN_LOG_INFO(
        "tick {}: the cultivator sets out for tile {}, {} tiles on, arriving at world tick {}",
        tick,
        target,
        tiles.size() - 1,
        core::EndTick(route)
    );
    m_route = std::move(route);
}

void Host::Move(core::Vec2 move, u64 worldTick, u64 tick) {
    if (m_route && (move.x != 0.0F || move.y != 0.0F)) {
        m_route.reset();
        PN_LOG_DEBUG("tick {}: held movement ends the cultivator's route", tick);
    }
    const u64 fromTick = Live().worldTicks;
    if (Live().paused) {
        Walk({}); // the cultivator stands, any route held
        ShiftDrawnPlayer(fromTick, worldTick);
        return;
    }
    if (m_route) {
        FollowRoute(fromTick, worldTick, tick);
        return;
    }
    Walk(move);
    ShiftDrawnPlayer(fromTick, worldTick);
}

void Host::FollowRoute(u64 fromTick, u64 worldTick, u64 tick) {
    if (!m_route || m_player == core::StableId{}) {
        return;
    }
    const core::Journey& route = *m_route;
    Body& body = PlayerBody();
    const auto clock = static_cast<i64>(worldTick);
    body.previous = body.current;
    body.current = core::Where(*m_data.world, route, clock);
    ExploreRoute(route, static_cast<i64>(fromTick), clock);
    ShiftDrawnPlayer(fromTick, worldTick); // by the route it walked, which may end here
    if (clock >= core::EndTick(route)) {
        PN_LOG_DEBUG("tick {}: the cultivator reaches the end of its route", tick);
        m_route.reset();
    }
}

Body& Host::PlayerBody() {
    core::Domain& active = Live().state[ACTIVE];
    return active.Entities().get<Body>(active.Find(m_player));
}

const Body& Host::PlayerBody() const {
    const core::Domain& active = Live().state[ACTIVE];
    return active.Entities().get<Body>(active.Find(m_player));
}

Body Host::DrawnPlayer(const Body& body) const {
    return { .previous = body.previous + m_drawnShift.previous, .current = body.current + m_drawnShift.current };
}

core::Vec2 Host::RouteShift(u64 clock) const {
    if (!m_route || !m_roadCurves) {
        return {};
    }
    const auto tick = static_cast<i64>(clock);
    return core::DrawnWhere(*m_data.world, *m_roadCurves, *m_route, tick) - core::Where(*m_data.world, *m_route, tick);
}

void Host::ShiftDrawnPlayer(u64 fromTick, u64 toTick) {
    if (m_player == core::StableId{}) {
        return;
    }
    const core::Vec2 before = RouteShift(fromTick);
    // What the route gives no longer meets what was drawn when it isn't the route the last tick drew by: the difference
    // is left over, and fades from here.
    core::Vec2 leftover = m_drawnShift.current - before;
    if (std::bit_cast<u64>(before) != std::bit_cast<u64>(m_drawnShift.fromRoute) && m_data.world != nullptr) {
        m_drawnShift.fadeLeft = m_data.world->TileSize();
    }
    // By distance walked, never by time, so a cultivator standing still never slides.
    const f32 moved = StepLength(PlayerBody());
    if (moved >= m_drawnShift.fadeLeft) {
        leftover = {};
        m_drawnShift.fadeLeft = 0.0F;
    }
    else {
        leftover = leftover * ((m_drawnShift.fadeLeft - moved) / m_drawnShift.fadeLeft);
        m_drawnShift.fadeLeft -= moved;
    }
    const core::Vec2 after = RouteShift(toTick);
    m_drawnShift.previous = m_drawnShift.current;
    m_drawnShift.current = after + leftover;
    m_drawnShift.fromRoute = after;
}

void Host::RestartDrawnShift() {
    const core::Vec2 shift = RouteShift(Live().worldTicks);
    m_drawnShift = { .previous = shift, .current = shift, .fromRoute = shift, .fadeLeft = 0.0F };
}

void Host::StepPlayerWalk(bool dashing) {
    if (m_player == core::StableId{}) {
        return;
    }
    const Body& body = PlayerBody();
    const f32 length = StepLength(body);
    m_playerWalk.moving = length > 0.0F;
    if (!dashing) {
        m_playerWalk.distance += static_cast<f64>(length);
    }
    const f32 across = body.current.x - body.previous.x;
    if (across != 0.0F) {
        m_playerWalk.facesLeft = across < 0.0F;
    }
}

void Host::Leave(core::SceneKey next, bool throughPortal, u64 tick, std::vector<core::Event>& events) {
    m_combat.EndUses(Live().state, tick, events); // nothing of this scene's goes on to hit
    if (Running().Traits().worldMap && m_player != core::StableId{}) {
        // Where it stood before it touched the portal, so it never comes back onto the portal and straight out again.
        const Body& body = PlayerBody();
        core::Vec2 place = throughPortal ? body.previous : body.current;
        // A step from inside the step area (where a route or a month step's jump stood it) would come back onto the portal
        // and straight out again; the centre of the portal's tile lies beside it, off its step area (CheckScenes()).
        const std::optional<core::Vec2> portal = Portal();
        if (portal && OnMapPortal(place)) {
            place = m_data.world->TileCentre(m_data.world->TileAt(*portal));
        }
        if (OnMapPortal(place)) {
            Live().mapPlace.reset();
            PN_LOG_DEBUG("the cultivator left the world map from its portal, so it will come back to the start city");
        }
        else {
            Live().mapPlace = place;
            PN_LOG_DEBUG("the cultivator will come back to the world map at ({}, {})", place.x, place.y);
        }
    }
    m_requested = next; // the logic has it built after this tick
}

std::optional<core::Vec2> Host::Portal() {
    const WorldContext context = LiveContext();
    return Running().Portal(context);
}

core::Rect Host::View() {
    const WorldContext context = LiveContext();
    return Running().View(context);
}

bool Host::OnPortal() {
    const std::optional<core::Vec2> portal = Portal();
    if (!portal || m_player == core::StableId{}) {
        return false;
    }
    // The foot's whole path this tick, not only where it ends: a dash moves farther in a tick than the step area is deep.
    // Its nearest point to the portal is found in the step area's own units, where the area is the unit circle.
    const Body& body = PlayerBody();
    const core::Vec2 from = StepAreaUnits(body.previous, *portal);
    const core::Vec2 path = StepAreaUnits(body.current, *portal) - from;
    const f32 length = (path.x * path.x) + (path.y * path.y);
    const f32 along = length > 0.0F ? std::clamp(-((from.x * path.x) + (from.y * path.y)) / length, 0.0F, 1.0F) : 0.0F;
    return InStepArea(body.previous + ((body.current - body.previous) * along), *portal);
}

bool Host::OnMapPortal(core::Vec2 point) {
    const WorldContext context = LiveContext();
    return std::ranges::any_of(Scenes(), [&](const game::Scene* scene) {
        const std::optional<core::Vec2> portal = scene->Traits().worldMap ? scene->Portal(context) : std::nullopt;
        return portal.has_value() && InStepArea(point, *portal);
    });
}

void Host::PublishPortal(core::Snapshot& snapshot) {
    PN_PROFILE_ZONE();
    const std::optional<core::Vec2> portal = Portal();
    if (!portal) {
        return;
    }
    snapshot.seals.push_back(
        { .key = PORTAL_SEAL, .point = *portal, .size = PORTAL_SEAL_SIZE, .startTick = 0, .endTick = core::NEVER_ENDS }
    );
    const core::Vec2 over = *portal + PORTAL_LABEL_RISE;
    snapshot.texts.push_back(
        {
            .kind = core::TextKind::Caption,
            .string = core::StringId::PortalLabel,
            .previous = over,
            .current = over,
            .align = core::TextAlign::BottomCentre,
        }
    );
}

void Host::PublishOverhead(core::Snapshot& snapshot) const {
    PN_PROFILE_ZONE();
    if (m_player == core::StableId{}) {
        return;
    }
    const core::Registry& entities = Live().state[ACTIVE].Entities();
    const bool combat = IsCombatScene();
    for (auto [entity, creature, body, look, stableId, health] :
         entities.view<const Creature, const Body, const Look, const core::StableId, const Health>().each()) {
        const bool player = stableId == m_player;
        if ((!player && creature.kind != CreatureKind::Fox) || entities.all_of<Dying>(entity)) {
            continue;
        }
        const core::StringId name = player ? core::StringId::CultivatorName : core::StringId::FoxName;
        const f32 height = static_cast<f32>(m_manifest->Sprite(look.sprite).footY) * look.scale;
        const core::Vec2 head{ .x = 0.0F, .y = -height };
        const Body drawn = player ? DrawnPlayer(body) : body;
        if (combat && !player) {
            snapshot.healthBars.push_back(
                {
                    .entity = stableId,
                    .previous = body.previous + head,
                    .current = body.current + head,
                    .fraction = static_cast<f32>(static_cast<f64>(health.current) / static_cast<f64>(health.max)),
                }
            );
        }
        snapshot.texts.push_back(
            {
                .kind = core::TextKind::Label,
                .string = name,
                .previous = drawn.previous + head,
                .current = drawn.current + head,
                .offset = LABEL_OFFSET,
                .entity = stableId,
                .height = height,
                .nameKey = std::to_underlying(name),
                .priority = player ? core::LabelPriority::Player : core::LabelPriority::Rest,
            }
        );
    }
}

u32 Host::JourneyChunks() const {
    // Past TRAVEL_END the clock no longer fits the journeys' signed ticks.
    if (!Running().Traits().worldMap || m_data.world == nullptr || Live().worldTicks > TRAVEL_END) {
        return 0;
    }
    return core::ChunkCount(Live().travel.Journeys().size(), PUBLISH_CHUNK);
}

void Host::DropKeptWalks() {
    m_keptWalks.clear();
    m_keptWalksStamp.reset();
}

void Host::SizeKeptWalks(u32 journeyChunks) {
    if (journeyChunks == 0 || TravellerClip(m_animations.get()) == nullptr) {
        return; // no traveller walks
    }
    const Travel& travel = Live().travel;
    // Kept by journey index, so they hold only for the journeys they were kept for.
    if (m_keptWalksStamp != travel.JourneysStamp()) {
        m_keptWalks.assign(travel.Journeys().size(), core::KeptWalk{});
        m_keptWalksStamp = travel.JourneysStamp();
    }
}

std::size_t Host::KeptWalks() const {
    return static_cast<std::size_t>(std::ranges::count_if(m_keptWalks, [](const core::KeptWalk& kept) {
        return kept.finished > 0 ||
               std::ranges::any_of(kept.tables, [](const core::LegWalk* table) { return table != nullptr; });
    }));
}

void Host::PublishJourneys(u32 chunk, u32 part, const core::Rect& area, std::optional<u32> playerTile) {
    if (!m_debugSight && !playerTile) {
        return; // no one to see them
    }
    if (!m_roadCurves || !m_legWalks) {
        return; // no map, so no journeys under way on it
    }
    const core::WorldMap& map = *m_data.world;
    const core::RoadCurveIndex& roads = *m_roadCurves;
    core::LegWalkCache& walks = *m_legWalks;
    // One tile past sight too, so a walker on a tile that has just left sight fades out with it rather than vanishing.
    const u32 shown = m_world.sightRadius + 1;
    const WorldState& world = Live();
    const std::span<const core::Journey> journeys = world.travel.Journeys();
    const auto now = static_cast<i64>(world.worldTicks);
    const auto before = static_cast<i64>(m_worldTicksBefore);
    const Look look{ .sprite = TRAVELLER_SPRITE, .shadow = true };
    const core::WalkClip* const clip = TravellerClip(m_animations.get());
    PN_ASSERT(clip == nullptr || m_keptWalks.size() == journeys.size(), "each journey drawn walking keeps its walk");
    const f32 height = static_cast<f32>(m_manifest->Sprite(look.sprite).footY) * look.scale;
    const core::Vec2 head{ .x = 0.0F, .y = -height };
    const core::Names* const names = m_data.names.get();
    std::vector<core::TextItem>& labels = m_travellerLabels[chunk];
    const std::size_t begin = std::size_t{ chunk } * PUBLISH_CHUNK;
    const std::size_t end = std::min(journeys.size(), begin + PUBLISH_CHUNK);
    for (std::size_t index = begin; index < end; ++index) {
        const core::Journey& journey = journeys[index];
        if (!core::Underway(journey, now)) {
            continue;
        }
        // The members keep fixed places round the first, so they all step and face as it does: worked out once, at the
        // first member drawn, as most journeys draw none.
        std::optional<Pose> pose;
        for (std::size_t member = 0; member < journey.members.size(); ++member) {
            const core::Vec2 foot = core::Where(map, journey, now, member);
            if (!core::Contains(area, foot) ||
                (!m_debugSight && !core::InSight(map, playerTile.value_or(0), map.TileAt(foot), shown))) {
                continue;
            }
            if (!pose) {
                pose = PoseOn(map, journey, now, clip, look.sprite, m_keptWalks, index, walks);
            }
            const core::Vec2 current = core::DrawnWhere(map, roads, journey, now, member);
            const core::Vec2 previous = core::DrawnWhere(map, roads, journey, before, member);
            const core::StableId traveller = journey.members[member];
            m_drawList.Add(
                part,
                core::Layer::Decals,
                core::Pipeline::Normal,
                core::MakeInstance(
                    *m_manifest,
                    { .sprite = SpriteId::Shadow, .previous = previous, .current = current, .flags = core::INSTANCE_SIGHT_FADE }
                )
            );
            m_drawList.Add(
                part,
                look.layer,
                look.pipeline,
                core::MakeInstance(
                    *m_manifest,
                    { .sprite = pose->sprite,
                      .previous = previous,
                      .current = current,
                      .scale = look.scale,
                      .widthScale = pose->widthScale,
                      .flags = core::INSTANCE_SIGHT_FADE }
                ),
                current.y,
                traveller
            );
            if (names == nullptr) {
                continue; // a game without names has nothing to call them
            }
            const core::NpcName name = core::NameOf(*names, world.state.Seed(), traveller);
            labels.push_back(
                {
                    .kind = core::TextKind::Label,
                    .npcName = name,
                    .previous = previous + head,
                    .current = current + head,
                    .offset = LABEL_OFFSET,
                    .entity = traveller,
                    .height = height,
                    .nameKey = core::NameKey(name),
                    .priority = traveller == m_selected ? core::LabelPriority::Selected : core::LabelPriority::Named,
                    .fog = core::TextFog::Sight,
                }
            );
        }
    }
}

void Host::PublishCaster(core::Snapshot& snapshot) const {
    if (m_player == core::StableId{} || !IsCombatScene()) {
        return;
    }
    const core::Domain& active = Live().state[ACTIVE];
    const core::Registry& entities = active.Entities();
    const core::Entity player = active.Find(m_player);
    const Caster* const caster = entities.try_get<Caster>(player);
    const Health* const health = entities.try_get<Health>(player);
    if (caster == nullptr || health == nullptr) {
        return;
    }
    snapshot.caster = core::CasterView{
        .qi = caster->qi,
        .qiMax = m_data.abilities.qiMax,
        .health = health->current,
        .healthMax = health->max,
        .readyTick = caster->readyTick,
        .loadout = m_data.abilities.loadout,
    };
}

void Host::PublishRoute(core::Snapshot& snapshot) const {
    PN_PROFILE_ZONE();
    if (!m_route || m_player == core::StableId{}) {
        return;
    }
    const auto now = static_cast<i64>(Live().worldTicks);
    snapshot.route.push_back(DrawnPlayer(PlayerBody()).current);
    for (std::size_t index = 0; index < m_route->parts.size(); ++index) {
        const core::JourneyPart& part = m_route->parts[index];
        const bool lastPart = index + 1 == m_route->parts.size();
        for (std::size_t tile = 0; !part.stay && tile < part.leg.tiles.size(); ++tile) {
            if (part.leg.startTick + i64{ part.leg.arrive[tile] } > now) {
                const u32 where = part.leg.tiles[tile];
                // The line runs where the cultivator will be drawn, so on a road it follows the curve; the clicked end is
                // drawn where it stands, as DrawnWhere leaves a journey's last point.
                const bool end = lastPart && tile + 1 == part.leg.tiles.size();
                core::Vec2 point = m_data.world->TileCentre(where);
                if (const std::optional<core::Vec2> onRoad =
                        end || !m_roadCurves ? std::nullopt : m_roadCurves->OnRoad(where)) {
                    point = *onRoad;
                }
                snapshot.route.push_back(point);
            }
        }
    }
    if (snapshot.route.size() == 1) {
        snapshot.route.clear(); // nothing left to walk, so no line and no end to mark
    }
}

void Host::PublishFog(core::Snapshot& snapshot, std::optional<u32> playerTile) const {
    snapshot.fog.on = true;
    snapshot.fog.version = m_fogVersion;
    snapshot.fog.explored.assign(m_world.explored.begin(), m_world.explored.end());
    snapshot.fog.playerTile = playerTile;
    snapshot.fog.sightRadius = m_world.sightRadius;
    snapshot.fog.debugSight = m_debugSight;
}

void Host::DebugBurst(const core::TickCounters& counters, std::vector<core::Event>& events) const {
    PN_PROFILE_ZONE();
    const u64 use = core::AbilityUse(counters.simulation, USE_DEBUG_BURST);
    const core::Registry& entities = Live().state[ACTIVE].Entities();
    std::vector<core::Entity> foxes;
    for (auto [entity, creature] : entities.view<const Creature>().each()) {
        if (creature.kind == CreatureKind::Fox) {
            foxes.push_back(entity);
        }
    }
    if (foxes.empty()) {
        PN_LOG_INFO("tick {}: the debug burst has no foxes to hit in this scene", counters.simulation);
    }
    else {
        events.reserve(events.size() + DEBUG_BURST_HITS + 1);
    }
    for (u32 index = 0; !foxes.empty() && index < DEBUG_BURST_HITS; ++index) {
        const core::Entity fox = foxes.at(index % foxes.size());
        const core::StableId target = entities.get<core::StableId>(fox);
        const u64 random = core::Random(Live().state.Seed(), counters.state, std::to_underlying(target), PURPOSE_BURST, index);
        events.push_back(
            {
                .kind = core::EventKind::Hit,
                // The kinds take turns by round over the foxes, so each fox gets every kind whatever their number.
                .hit = static_cast<core::HitKind>((index / foxes.size()) % core::HIT_KINDS),
                .use = use,
                .target = target,
                .position = HeadOf(entities, *m_manifest, fox),
                .value = 1 + static_cast<i64>(core::ToBelow(random, DEBUG_BURST_MAX)),
            }
        );
    }
    events.push_back({ .kind = core::EventKind::UseEnded, .use = use });
}

void Host::Walk(core::Vec2 move) {
    if (m_player == core::StableId{}) {
        return;
    }
    core::Domain& active = Live().state[ACTIVE];
    Body& body = active.Entities().get<Body>(active.Find(m_player));
    body.previous = body.current; // every tick, so a cultivator standing still draws still
    body.current = body.current + (move * m_data.cultivator.walkSpeed);
    if (Running().Traits().worldMap && m_data.world != nullptr) {
        const core::Rect area = MapArea(*m_data.world);
        body.current.x = std::clamp(body.current.x, area.min.x, area.max.x); // the map's edge only: terrain is walked over
        body.current.y = std::clamp(body.current.y, area.min.y, area.max.y);
    }
}

void Host::SetSightRadius(u32 radius) {
    PN_ASSERT(radius <= core::MAX_SIGHT, "a sight radius past the farthest any sight reaches");
    m_world.sightRadius = std::min(radius, core::MAX_SIGHT); // with assertions off, held to what a load accepts
}

void Host::Explore(const core::Rect& area) {
    if (m_data.world == nullptr) {
        return;
    }
    const core::WorldMap& map = *m_data.world;
    const core::Rect covered = MapArea(map);
    // Written so that a NaN corner fails it too.
    const bool onMap = area.max.x >= covered.min.x && area.max.y >= covered.min.y && area.min.x <= covered.max.x &&
                       area.min.y <= covered.max.y;
    if (!onMap || !FogFits()) {
        return;
    }
    const core::TilePoint first = map.PointOf(map.TileAt(area.min));
    const core::TilePoint last = map.PointOf(map.TileAt(area.max));
    u32 added = 0;
    for (u32 row = first.row; row <= last.row; ++row) {
        for (u32 column = first.column; column <= last.column; ++column) {
            added += core::ExploreAround(m_world.explored, map, map.TileIndex({ .column = column, .row = row }), 0);
        }
    }
    if (added > 0) {
        ++m_fogVersion;
        PN_LOG_DEBUG("{} tiles explored by hand", added);
    }
}

bool Host::FogFits() const {
    const core::WorldMap* const map = m_data.world.get();
    const bool fits =
        map != nullptr && m_world.explored.size() == core::FogWords(static_cast<std::size_t>(map->Columns()) * map->Rows());
    PN_ASSERT(fits, "the game's world explores a map its explored tiles weren't sized for");
    return fits;
}

void Host::ExploreRound(u32 tile) {
    if (FogFits() && core::ExploreAround(m_world.explored, *m_data.world, tile, m_world.sightRadius) > 0) {
        ++m_fogVersion;
    }
}

void Host::ExploreRoundFoot() {
    if (const std::optional<u32> tile = PlayerTile()) {
        ExploreRound(*tile);
    }
}

std::optional<u32> Host::PlayerTile() const {
    if (!Running().Traits().worldMap || m_player == core::StableId{}) {
        return std::nullopt;
    }
    return m_data.world->TileAt(PlayerBody().current);
}

void Host::ExploreRoute(const core::Journey& route, i64 fromTick, i64 toTick) {
    for (const core::JourneyPart& part : route.parts) {
        if (part.stay) {
            continue;
        }
        const core::Leg& leg = part.leg;
        for (std::size_t index = 0; index < leg.tiles.size() && index < leg.arrive.size(); ++index) {
            const i64 reached = leg.startTick + i64{ leg.arrive[index] };
            if (reached > toTick) {
                break; // the rest lie further on, as arrivals only rise
            }
            if (reached > fromTick) {
                ExploreRound(leg.tiles[index]);
            }
        }
    }
}

void Host::Select(core::StableId target) {
    // A dying creature can't be picked, as its instance names none.
    const core::State& state = Live().state;
    const bool dying = state.DomainOf(target) == ACTIVE && state[ACTIVE].Entities().all_of<Dying>(state[ACTIVE].Find(target));
    m_selected = state.DomainOf(target) && !dying ? target : core::StableId{};
    PN_LOG_INFO(
        "selected {}", m_selected == core::StableId{} ? "nothing" : std::format("entity {}", std::to_underlying(target))
    );
}

void Host::AdvanceCalendar(const core::TickCounters& counters, core::Jobs& jobs, const std::stop_token& stop) {
    WorldState& world = Live();
    if (world.months < LAST_MONTH) {
        // A step asked for early (M) moves the clock on to the next month's first tick, so the calendar keeps up with the
        // steps.
        const u64 nextMonth = (world.months + 1) * TICKS_PER_MONTH;
        if (world.worldTicks < nextMonth) {
            const u64 jumpedFrom = world.worldTicks;
            world.worldTicks = nextMonth;
            m_worldTicksBefore = world.worldTicks; // rather than draw travellers streaking across the skipped days
            if (m_route) {
                FollowRoute(jumpedFrom, world.worldTicks, counters.simulation);
                PlayerBody().previous = PlayerBody().current; // it stands there a frame, as the travellers do
                RestartDrawnShift();
                m_playerWalk.moving = false; // it keeps its walk and facing, as the travellers do
                ExploreRoundFoot();
            }
        }
        ++world.months;
        PN_LOG_INFO("month {} begins at world tick {}", world.months + 1, world.worldTicks);
    }
    // Journeys end and begin before the month's actions, so those back act again and those leaving sit the month out.
    if (Running().Traits().worldMap && m_paths && world.worldTicks <= TRAVEL_END && !stop.stop_requested()) {
        world.travel.Finish(static_cast<i64>(world.worldTicks), world.state);
        world.travel.Month(
            world.state,
            *m_data.world,
            *m_paths,
            jobs,
            world.state.Seed(),
            counters.state,
            static_cast<i64>(world.months * TICKS_PER_MONTH)
        );
    }
    // The month's journeys replace the last's, so the tables of legs no one walks any more go, rather than piling up
    // month after month: the routes start on each traveller's own tile, so there are ever more of them.
    DropKeptWalks();
    if (m_legWalks) {
        m_legWalks->Clear();
    }
    m_monthStep.Run(world.state, world.relationships, jobs, counters.state, world.months, stop);
}

bool Host::MonthDue() const {
    const WorldState& world = Live();
    return world.worldTicks / TICKS_PER_MONTH > world.months;
}

template<typename Archive>
void Host::WriteScene(Archive& archive) const {
    archive(m_player, m_selected, ACTIVE_VERSION, ActiveLayout());
    core::SaveDomain(archive, Live().state[ACTIVE], ActiveComponents{});
    archive(m_route.has_value());
    if (m_route) {
        archive(*m_route);
    }
    m_combat.Save(archive);
}

void Host::Save(core::Writer& archive) {
    PN_PROFILE_ZONE();
    // The scene stays one byte, as the scene enum was.
    archive(ARENA_FORMAT, static_cast<u8>(std::to_underlying(m_scene)), Live().state.SceneIds().next);
    if (!m_baseWorldHash) {
        m_baseWorldHash = BaseWorldHash(m_base);
    }
    WriteGameWorld(archive, m_world, m_base, m_baseHash, *m_baseWorldHash, m_data.world.get(), m_paths ? &*m_paths : nullptr);
    PN_ASSERT(
        !m_scratch || (m_scratchBase && m_scratchBaseScene == m_scene), "a scratch world without the build it was made as"
    );
    if (m_scratch && m_scratchBase) {
        WriteScratch(archive, *m_scratch, *m_scratchBase);
    }
    WriteScene(archive);
}

u64 Host::StateHash() const {
    PN_PROFILE_ZONE();
    core::Hasher hasher;
    hasher(ARENA_FORMAT, static_cast<u8>(std::to_underlying(m_scene)), Live().state.SceneIds().next);
    HashWorld(hasher, Live());
    WriteScene(hasher);
    return hasher.Value();
}

u64 Host::WorldHash() const {
    return BaseWorldHash(m_world);
}

std::expected<void, core::LoadRefusal> Host::Load(core::Reader& archive, u64 simulationTick) {
    std::expected<void, HostRefusal> read = Read(archive, simulationTick);
    if (!read) {
        return std::unexpected{ core::LoadRefusal{ .kind = FailureOf(read.error().reason),
                                                   .message = Describe(read.error()) } };
    }
    return {};
}

std::expected<void, HostRefusal> Host::Read(core::Reader& archive, u64 simulationTick) {
    PN_PROFILE_ZONE();
    const core::WorldMap* const map = m_data.world.get();
    const std::expected<SavedHeader, HostRefusal> header = ReadHeader(archive, map != nullptr);
    if (!header) {
        return std::unexpected{ header.error() };
    }
    const core::SceneKey scene{ header->scene };
    const SceneTraits& traits = SceneOf(scene).Traits();
    std::expected<ReadWorld, HostRefusal> game =
        ReadGameWorld(archive, header->sceneIds, m_data, m_paths ? &*m_paths : nullptr);
    if (!game) {
        return std::unexpected{ std::move(game.error()) };
    }
    auto& [world, base, baseWorldHash] = *game;
    std::optional<WorldState> scratch = std::nullopt;
    std::shared_ptr<const WorldState> scratchBase;
    if (traits.devScene) {
        auto read = ReadScratch(archive, header->sceneIds, [this, scene] { return ScratchBase(scene); });
        if (!read) {
            return std::unexpected{ std::move(read.error()) };
        }
        scratch.emplace(std::move(read->first));
        scratchBase = std::move(read->second);
    }
    WorldState& running = scratch ? *scratch : world;
    std::expected<SavedScene, HostRefusal> saved = ReadScene(archive, running);
    if (!saved) {
        return std::unexpected{ std::move(saved.error()) };
    }
    // Checked only now the scene's domain is read too, as a relationship may name a world NPC the scene brought in.
    std::expected<void, HostRefusal> fits = CheckWorld(world, map, SaveSection::World);
    if (fits && world.mapPlace && OnMapPortal(*world.mapPlace)) {
        fits = Refuse(SaveSection::World, Refused::OnPortal, std::format("({}, {})", world.mapPlace->x, world.mapPlace->y));
    }
    if (fits && scratch) {
        fits = CheckWorld(*scratch, nullptr, SaveSection::Scratch);
    }
    if (fits) {
        fits = CheckScene(*saved, running, traits.worldMap ? map : nullptr, simulationTick);
    }
    if (!fits) {
        return std::unexpected{ std::move(fits.error()) };
    }
    m_loaded.emplace(
        std::move(world),
        std::move(base),
        m_data.BaseHash(),
        baseWorldHash,
        std::move(scratch),
        std::move(scratchBase),
        std::move(saved->combat),
        scene,
        saved->player,
        saved->selected,
        std::move(saved->route)
    );
    return {};
}

core::LoadFailure FailureOf(Refused reason) {
    using enum core::LoadFailure;
    // A table rather than a switch, which Clang's warnings reject either way: sized by its entries, it fails the size
    // check against REFUSED_REASONS when a reason is added without its kind.
    static constexpr auto KINDS = std::to_array<core::LoadFailure>({
        Malformed,    // Truncated
        OtherVersion, // Format
        Malformed,    // UnknownScene
        OtherWorld,   // NeedsWorldMap
        OtherVersion, // GeneratorVersion
        OtherWorld,   // WorldData
        OtherWorld,   // BaseWorld
        OtherVersion, // Version
        OtherVersion, // Layout
        Malformed,    // Counters
        Malformed,    // IdsBehind
        Malformed,    // Delta
        Malformed,    // Order
        Malformed,    // Relationships
        Malformed,    // Journeys
        Malformed,    // SceneDomain
        Malformed,    // Route
        Malformed,    // Combat
        Malformed,    // TrailingBytes
        Malformed,    // Inconsistent
        Malformed,    // OffMap
        Malformed,    // RelationshipsOutside
        Malformed,    // OnPortal
        Malformed,    // PlayerMissing
        Malformed,    // RouteDoesntFit
        Malformed,    // AimsAtMissing
        Malformed,    // FlashesStartLate
        Malformed,    // SealsStartLate
        Malformed,    // PlayerOffMap
    });
    static_assert(KINDS.size() == REFUSED_REASONS, "a kind for every check");
    return KINDS.at(std::to_underlying(reason));
}

std::string Describe(const HostRefusal& refusal) {
    static constexpr auto SECTIONS = std::to_array<std::string_view>({
        "the save's header",
        "the save's world",
        "the save's scratch world",
        "the save's scene",
    });
    static_assert(SECTIONS.size() == std::size_t{ std::to_underlying(SaveSection::Scene) } + 1, "a name per section");
    // Each follows its section's name.
    static constexpr auto FAILED = std::to_array<std::string_view>({
        "is cut short or holds a value that can't be read",
        "is in another format",
        "names a scene this game doesn't have",
        "shows the world map, and this game's data has none",
        "was made by another world generator",
        "was made from other world data",
        "was made from another base world than this game makes",
        "is of another version",
        "lays its components out otherwise than this game",
        "has ID counters outside their ranges",
        "hands out world IDs behind those its base hands out",
        "differs from its base as no game could",
        "holds a malformed order",
        "holds malformed relationships",
        "holds journeys that are malformed or don't fit it",
        "holds a malformed active domain",
        "holds a malformed route for the player",
        "holds a malformed fight",
        "is followed by bytes after the state",
        "holds entities whose components don't fit together",
        "holds NPCs, a clock, a pause, a place, explored tiles or a sight radius that don't fit its map",
        "holds relationships naming an NPC that isn't there",
        "keeps a place on the world map in its portal's step area",
        "names a player with no body in the scene",
        "holds a route the player couldn't walk",
        "holds a volley aiming at a living target that is no creature there",
        "holds a flash that starts after the save was made",
        "holds a seal that starts after the save was made",
        "has the player standing off its map",
    });
    static_assert(FAILED.size() == REFUSED_REASONS, "words for every check");
    std::string text =
        std::format("{} {}", SECTIONS.at(std::to_underlying(refusal.section)), FAILED.at(std::to_underlying(refusal.reason)));
    if (!refusal.detail.empty()) {
        text += std::format(": {}", refusal.detail);
    }
    return text;
}

void Host::SetData(const core::GameData& data) {
    const bool mapChanged = data.world != m_data.world;
    if (mapChanged) {
        m_paths.reset();
        m_roadCurves.reset();
        // Its tables hold the old map's tile centres.
        DropKeptWalks();
        m_legWalks.reset();
        if (data.world != nullptr) {
            m_paths.emplace(data.world);
            m_roadCurves.emplace(*data.world);
            m_legWalks.emplace(*data.world);
        }
    }
    const u32 sightBefore = m_data.cultivator.sight;
    m_data = data;
    if (m_data.world == nullptr) { // a world without a map sees no distance (WorldFits())
        m_world.sightRadius = 0;
    }
    else if (mapChanged || m_data.cultivator.sight != sightBefore) { // else a loaded save's radius survives the reload
        m_world.sightRadius = std::min(m_data.cultivator.sight, core::MAX_SIGHT);
    }
    ApplyData();
}

void Host::ApplyData() {
    m_combat.SetRules(m_data.combat);
    core::Registry& entities = Live().state[ACTIVE].Entities();
    for (auto [entity, creature, look] : entities.view<const Creature, Look>().each()) {
        const core::CreatureData& kind = DataOf(creature.kind);
        look.sprite = kind.sprite;
        if (Health* const health = entities.try_get<Health>(entity); health != nullptr && health->current > 0) {
            health->max = kind.health;
            health->current = std::min(health->current, kind.health);
        }
        if (Caster* const caster = entities.try_get<Caster>(entity)) {
            caster->qi = std::min(caster->qi, m_data.abilities.qiMax);
        }
        if (Orbit* const orbit = entities.try_get<Orbit>(entity)) {
            if (!kind.orbitsPlayer) {
                orbit->centre = Running().Traits().home; // back from wherever the player led it
            }
            orbit->radius = kind.orbitRadius;
            orbit->wobble = kind.orbitWobble;
            orbit->speed = kind.orbitSpeed;
        }
    }
}

core::GlowInput DemoGlow(core::GlowRole role, u64 tick) {
    if (role == core::GlowRole::DemoPulse) {
        return { .role = role };
    }
    if (role == core::GlowRole::DemoCharge) {
        const u64 age = tick % CHARGE_LOOP;
        const bool released = age >= CHARGE_RELEASE;
        return { .role = role,
                 .previousValue = age == 0 ? 0.0F : Rise(age - 1, CHARGE_RISE),
                 .currentValue = Rise(age, CHARGE_RISE),
                 .startTick = released ? tick - age + CHARGE_RELEASE : 0,
                 .released = released };
    }
    if (role == core::GlowRole::DemoProgress) {
        const u64 age = tick % PROGRESS_LOOP;
        const u8 result = age >= PROGRESS_FILL ? static_cast<u8>(1 + ((tick / PROGRESS_LOOP) % PROGRESS_RESULTS)) : u8{ 0 };
        return { .role = role,
                 .previousValue = age == 0 ? 0.0F : Rise(age - 1, PROGRESS_FILL),
                 .currentValue = Rise(age, PROGRESS_FILL),
                 .result = result };
    }
    return {};
}

void Host::Publish(core::Snapshot& snapshot, core::Jobs& jobs, const std::optional<core::Rect>& view) {
    PN_PROFILE_ZONE();
    // Fetched before the fork: a storage asked for the first time is made, which chunks mustn't race to do.
    WorldState& world = Live();
    core::Domain& active = world.state[ACTIVE];
    const auto& bodies = active.Entities().storage<Body>();
    const auto& looks = active.Entities().storage<Look>();
    const auto& ids = active.Entities().storage<core::StableId>();
    const auto& spins = active.Entities().storage<Spin>();
    const auto& dyings = active.Entities().storage<Dying>();
    const u64 tick = snapshot.simulationTick;
    const SceneTraits& traits = Running().Traits();
    const std::span<const DemoGlowSprite> demoGlows = traits.demoGlows;
    // On the map, crowds stand on the cities' tiles where the cultivator starts: the player never loses sight of it.
    const core::StableId onTop = traits.worldMap ? m_player : core::StableId{};
    snapshot.combat = traits.combat;
    snapshot.camera = traits.camera;
    snapshot.worldMap = traits.worldMap;
    const std::optional<u32> playerTile = PlayerTile();
    if (traits.worldMap) {
        snapshot.calendar = core::CalendarView{
            .month = world.worldTicks / TICKS_PER_MONTH,
            .day = static_cast<u32>((world.worldTicks % TICKS_PER_MONTH) / TICKS_PER_DAY),
            .paused = world.paused,
        };
        PublishRoute(snapshot);
        PublishFog(snapshot, playerTile);
    }
    const u32 chunks = core::ChunkCount(looks.size(), PUBLISH_CHUNK);
    const WorldContext context = LiveContext();
    const core::Rect sceneView = Running().View(context);
    core::Vec2 start = (sceneView.min + sceneView.max) * MIDDLE;
    Body drawnPlayer;
    if (m_player != core::StableId{}) {
        const Body& body = bodies.get(active.Find(m_player));
        snapshot.follow = core::Follow{ .previous = body.previous, .current = body.current };
        start = body.current;
        drawnPlayer = DrawnPlayer(body);
    }
    // Before the main thread's view arrives the camera's zoom and window are unknown, so cull as widely as any shows.
    const core::Rect area =
        view.value_or(core::Rect{ .min = start - core::WIDEST_HALF_VIEW, .max = start + core::WIDEST_HALF_VIEW });
    // The ground takes the first part whether or not there are entities; the journeys' parts follow the entities'.
    const u32 entityParts = std::max(chunks, 1U);
    const u32 journeyChunks = JourneyChunks();
    SizeKeptWalks(journeyChunks);
    m_travellerLabels.resize(journeyChunks);
    for (std::vector<core::TextItem>& labels : m_travellerLabels) {
        labels.clear();
    }
    m_drawList.Begin(area, entityParts + journeyChunks);
    Running().PublishGround(context, area, m_drawList, 0);
    jobs.ParallelFor(chunks + journeyChunks, [&](u32 chunk) {
        if (chunk >= chunks) {
            PublishJourneys(chunk - chunks, entityParts + (chunk - chunks), area, playerTile);
            return;
        }
        const std::size_t begin = std::size_t{ chunk } * PUBLISH_CHUNK;
        const std::size_t end = std::min(looks.size(), begin + PUBLISH_CHUNK);
        for (std::size_t i = begin; i < end; ++i) {
            const core::Entity entity = looks[i];
            const Look& look = looks.get(entity);
            const core::StableId stableId = ids.get(entity);
            const Body body = DrawnBodyOf(stableId, bodies.get(entity), m_player, drawnPlayer);
            const Pose pose = DrawnPoseOf(stableId, look, m_player, m_animations.get(), m_playerWalk);
            const Spin spin = spins.contains(entity) ? spins.get(entity) : Spin{};
            // A dying entity can't be picked, hovered or outlined: its instance names none.
            const bool dying = dyings.contains(entity);
            const f32 dissolve = dying ? DissolveAt(dyings.get(entity), tick, m_data.combat.dyingTicks) : 0.0F;
            if (look.shadow) {
                m_drawList.Add(
                    chunk,
                    core::Layer::Decals,
                    core::Pipeline::Normal,
                    core::MakeInstance(
                        *m_manifest,
                        { .sprite = SpriteId::Shadow, .previous = body.previous, .current = body.current, .dissolve = dissolve }
                    )
                );
            }
            m_drawList.Add(
                chunk,
                look.layer,
                look.pipeline,
                core::MakeInstance(
                    *m_manifest,
                    { .sprite = pose.sprite,
                      .previous = body.previous,
                      .current = body.current,
                      .scale = look.scale,
                      .previousRotation = spin.previous,
                      .currentRotation = spin.current,
                      .dissolve = dissolve,
                      .widthScale = pose.widthScale,
                      .glow = DemoGlow(DemoRoleOf(demoGlows, look.sprite), tick) }
                ),
                SortingFootY(stableId, onTop, body.current.y),
                dying ? core::StableId{} : stableId
            );
        }
    });
    m_drawList.Publish(snapshot, jobs);
    PublishOverhead(snapshot);
    for (const std::vector<core::TextItem>& labels : m_travellerLabels) {
        snapshot.texts.insert(snapshot.texts.end(), labels.begin(), labels.end());
    }
    PublishCaster(snapshot);
    // Before the seals raised in play, which draw over the scene's own.
    Running().Publish(context, area, snapshot);
    PublishPortal(snapshot);
    m_combat.Publish(snapshot);
    if (m_selected != core::StableId{}) {
        if (const auto drawn = std::ranges::find(snapshot.ids, m_selected); drawn != snapshot.ids.end()) {
            snapshot.selected = static_cast<u32>(drawn - snapshot.ids.begin());
        }
    }
}

} // namespace game
