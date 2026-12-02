#pragma once

/// @file
/// @ingroup game
/// The host every scene runs in (game/scene.hpp, listed in game/scenes.cpp): as the core::Simulation it owns the game's
/// world (game/world_state.hpp: the state's domains, the world NPCs, their journeys and travel journals (game/travel.hpp),
/// the calendar: the world clock, the month steps, the world pause, and what the player has explored of the world map
/// and how far its cultivator sees), made once and kept across scene changes, with
/// that world as it was made, which saves are written against, and a dev scene's scratch world while one runs; the player's
/// cultivator, the selection, combat, the game data, saving, loading and hashing, and the publishing every scene shares, and it
/// knows no scene by name.

#include "core/animations.hpp"
#include "core/calendar.hpp"
#include "core/draw_list.hpp"
#include "core/ecs.hpp"
#include "core/frame.hpp"
#include "core/game_data.hpp"
#include "core/glow.hpp"
#include "core/journey.hpp"
#include "core/leg_walk_cache.hpp"
#include "core/logic.hpp"
#include "core/manifest.hpp"
#include "core/rect.hpp"
#include "core/road_curve.hpp"
#include "core/save_outcome.hpp"
#include "core/state.hpp"
#include "core/tick_clock.hpp"
#include "core/types.hpp"
#include "core/vec2.hpp"
#include "game/combat.hpp"
#include "game/components.hpp"
#include "game/npcs.hpp"
#include "game/scene.hpp"
#include "game/scenes.hpp"
#include "game/travel.hpp"
#include "game/world_state.hpp"

#include <expected>
#include <memory>
#include <optional>
#include <span>
#include <stop_token>
#include <string>
#include <utility>
#include <vector>

namespace game {

/// The test bed's game data as built in: what `assets/data/creatures.yaml` ships, for runs that read
/// no data files (tests, tools).
[[nodiscard]] core::GameData BuiltInData();

/// How many simulation ticks a day of world time lasts (3 s at 60 Hz): core's, which journeys count their stays by.
inline constexpr u64 TICKS_PER_DAY = core::TICKS_PER_DAY;
/// How many days a month lasts: core's, over whose days a month's visits set out.
inline constexpr u64 DAYS_PER_MONTH = core::DAYS_PER_MONTH;
/// How many simulation ticks a month of world time lasts: its last ends in the month step (Host::MonthDue()).
inline constexpr u64 TICKS_PER_MONTH = core::TICKS_PER_MONTH;
/// The last month the world clock reaches, the last whose first tick a u64 holds: at that tick the calendar ends, the clock
/// standing still and the month steps no longer counted, so neither ever wraps.
inline constexpr u64 LAST_MONTH = ~u64{ 0 } / TICKS_PER_MONTH;

/// The input of the demo glow `role` at simulation `tick` (the shrine's pulse, the stele's charge on a 3.2 s loop that rises,
/// holds and releases, the crystal's progress on a 5 s loop that fills and then shows a result): pure and presentation only.
/// Its previous value is the one at `tick - 1` in the same loop, 0 at a loop's first tick. Any other role gives no glow.
[[nodiscard]] core::GlowInput DemoGlow(core::GlowRole role, u64 tick);

/// The host's save format, the first thing a save holds: changed with the save's layout outside the domains' versions.
/// 2: the player and the selection; 3: the respawns waiting, the volleys and the flashes; 4: the seals; 5: the world clock,
/// the month steps run and the world pause in place of the months passed; 6: the player's route; 7: the scene's own stable-ID
/// counter; 8: the game's world, a dev scene's scratch world and the scene in sections of their own, and the place on the
/// world map the cultivator comes back to; 9: the game's world as its difference from the world its seed makes; 10: every
/// storage in the order it ran in, never sorted for a save, and a dev scene's scratch world as its difference from its
/// entry build.
inline constexpr u32 ARENA_FORMAT = 10;
/// The version of the active domain's part of a save, changed with what its components save.
/// 2: creatures; 3: spin; 4: health, dying, arriving, caster, dashing, afflictions; 5: the NPCs' homes; 6: the active
/// domain's layout (ActiveLayout()) after the version.
inline constexpr u32 ACTIVE_VERSION = 6;
/// The version of a world's part of a save (the game's world and a dev scene's scratch world), changed with what its
/// components and travel save.
/// 2: the NPCs' homes; 3: the travelling action, the journeys and the journals; 4: the game's world as its difference from
/// its base, a dev scene's journeys as their difference from none; 5: the world domain's order beside its difference, and a
/// dev scene's world as its difference from its entry build; 6: each relationship's last-met month; 7: the explored tiles and
/// the sight radius; 8: each journey's plan names the profile it moves by; 9: the world domain's layout (WorldLayout()) and
/// the hash of the world the section is written against (BaseWorldHash()) after the version.
inline constexpr u32 WORLD_VERSION = 9;

/// The seed a new game's world is made from, and every dev scene's scratch world: a save holds the game's world's own, and
/// a scratch world's base is made from this one.
inline constexpr u64 NEW_GAME_SEED = 0x5eed;

/// The fingerprint of how a world section lays out its world domain's components (core::LayoutHash()), which a save holds
/// after WORLD_VERSION: a save of another layout is refused rather than read as garbage.
[[nodiscard]] u64 WorldLayout();

/// The fingerprint of how the scene section lays out its active domain's components (core::LayoutHash()), which a save
/// holds after ACTIVE_VERSION.
[[nodiscard]] u64 ActiveLayout();

/// A hash of `world` whole: its seed, world stable-ID counter, calendar, pause, place on the world map, sight radius,
/// explored tiles, WORLD_VERSION, world domain (in its storage order), relationships and travel; its active domain is left
/// out. A save holds its base's (the world as it was made), so a game that makes another base from the same identity
/// refuses it.
[[nodiscard]] u64 BaseWorldHash(const WorldState& world);

/// The section of a save a refusal is in, in the order a save holds them.
enum class SaveSection : u8 {
    Header,  ///< The format, the scene and the session's scene-ID counter.
    World,   ///< The game's world.
    Scratch, ///< A dev scene's scratch world.
    Scene,   ///< The player, the selection, the active domain, the player's route and the fight.
};

/// The check a save failed, the first of those Host::Read() makes, in its section (SaveSection).
enum class Refused : u8 {
    Truncated,            ///< The section ends early, or a value in it can't be read, before any named check failed.
    Format,               ///< The save's format isn't ARENA_FORMAT.
    UnknownScene,         ///< It names a scene this game doesn't have.
    NeedsWorldMap,        ///< Its scene shows the world map, and this game's data has none.
    GeneratorVersion,     ///< Its world was made by another GENERATOR_VERSION.
    WorldData,            ///< Its world was made from other world data (core::GameData::BaseHash()).
    BaseWorld,            ///< Its world's base differs from the one this game makes.
    Version,              ///< The section's version isn't this game's (WORLD_VERSION, ACTIVE_VERSION).
    Layout,               ///< Its components are laid out otherwise than this game's.
    Counters,             ///< Its ID counters leave their ranges (core::State::CountersFit()).
    IdsBehind,            ///< Its world-ID counter is behind the one its base hands out.
    Delta,                ///< Its world domain's difference from its base is malformed (core::LoadDomainDelta()).
    Order,                ///< Its world domain's order is malformed (core::LoadDomainOrder()).
    Relationships,        ///< Its relationships are malformed, or one was last met after its calendar (Relationships::Load()).
    Journeys,             ///< Its journeys are malformed or don't fit its world (Travel::LoadDelta()).
    SceneDomain,          ///< Its active domain is malformed (core::LoadDomain()).
    Route,                ///< The player's route is malformed.
    Combat,               ///< The fight is malformed (Combat::Load()).
    TrailingBytes,        ///< Bytes follow the end of the state.
    Inconsistent,         ///< Its entities' components don't fit together.
    OffMap,               ///< Its NPCs, clock, pause, place, explored tiles or sight don't fit its map.
    RelationshipsOutside, ///< A relationship names an NPC in neither domain (Relationships::Within()).
    OnPortal,             ///< The place the cultivator comes back to on the world map lies in its portal's step area.
    PlayerMissing,        ///< The player names no entity of the scene with a body.
    RouteDoesntFit,       ///< The player's route isn't one the player could walk.
    AimsAtMissing,        ///< A volley aims at a living target that is no creature there.
    FlashesStartLate,     ///< A flash starts after the tick the save was made at.
    SealsStartLate,       ///< A seal starts after the tick the save was made at.
    PlayerOffMap,         ///< The scene shows the world map and its player stands off it.
};
/// How many reasons Refused names (PlayerOffMap is the last): FailureOf() and Describe() hold an entry for each, so a
/// reason appended moves the last named here.
inline constexpr u8 REFUSED_REASONS = static_cast<u8>(std::to_underlying(Refused::PlayerOffMap) + 1U);

/// Why Host::Read() refused a save: the section, the first check it failed there and what the check found, in words.
struct HostRefusal {
    SaveSection section = SaveSection::Header; ///< The section the check is in.
    Refused reason = Refused::Truncated;       ///< The check failed.
    std::string detail;                        ///< What the check found (the values it compared), or empty.
};

/// What the player is told of a refusal for `reason`: another version of the game for Format, GeneratorVersion, Version
/// and Layout; another world for NeedsWorldMap, WorldData and BaseWorld; malformed for the rest.
[[nodiscard]] core::LoadFailure FailureOf(Refused reason);

/// The log's sentence for `refusal`: its section ("the save's header", "the save's world", "the save's scratch world",
/// "the save's scene"), what failed in words, then its detail after a colon when it has one.
[[nodiscard]] std::string Describe(const HostRefusal& refusal);

/// The host as a simulation: it runs the scene it is (listed in game/scenes.cpp), moves its creatures each tick and publishes
/// every sprite.
class Host final : public core::Simulation {
public:
    /// Makes the game's world from the seed and `data` (GenerateWorld()), keeping it as it was made, the base its saves are
    /// written against, and running a copy of it. Then builds `scene` with `data`'s creatures: the
    /// same entities, in the same places, every time. It draws its sprites where `manifest` puts them; `manifest` and `data`
    /// must pass CheckScenes(): the world scene needs `data.world`, which the default BuiltInData() lacks (build it with a map,
    /// and Load() refuses a save of it without).
    explicit Host(
        std::shared_ptr<const core::Manifest> manifest,
        core::SceneKey scene = ARENA_SCENE,
        core::GameData data = BuiltInData()
    );

    /// When `input` holds a CycleScene, asks for the next scene in the list's order (NextScene(): arena, stress, painted,
    /// cells, world, then the arena again; Requested()), ending every use still open (Combat::EndUses()) and, on the world
    /// map, keeping where the player's cultivator stands as the place it comes back to (none, so the start city, when that
    /// lies in the portal's step area), and does nothing else. Otherwise
    /// selects what its Select actions name (nothing for a dying one), ignores Cast actions outside a combat scene (in one a
    /// Cast is Combat::Cast(): Qi, cooldown, the ability's effect; a dash moves the player in place of held movement), pauses
    /// or resumes the world for a TogglePause in a scene showing the world map (ignored elsewhere), and for a WalkTo there
    /// (ignored elsewhere) lets go of the selection, wherever the point lies, and sets the player's cultivator on a route: the
    /// shortest way on foot (core::FindShortestRouteAround()), round the tile of the scene's portal unless it starts or ends
    /// there or no other way leads there, from the tile under its foot to the tile under the action's point, as a journey of
    /// its own (PlayerRoute()) whose leg sets out from the foot itself on the world clock's tick, timed by distance at the
    /// cultivator's walk speed (core::MakePacedLeg()). A WalkTo off the map, to a tile it can't reach, from a cultivator whose
    /// walk speed is not above 0, or whose walk would end past the ticks a route can be timed in changes nothing; one to the
    /// tile it stands on ends its route, leaving it where it stands. Then held movement ends its route and, unless the world is
    /// paused (when the cultivator stands, any route held), walks it where it points (on a scene showing the world map, held
    /// within the map's area per axis, terrain walked over), and a route places it where core::Where() puts it at the tick the
    /// world clock reaches this tick, ending once the clock reaches the route's end, on its last tile's centre. On a tick with
    /// held movement or a dash, while the world is not paused, when the player's foot on its way this tick touches the step
    /// area of the scene's portal (Scene::Portal(): an ellipse PORTAL_RADIUS across and PORTAL_DEPTH_RATIO as deep, as its seal
    /// is drawn), it asks for the scene the portal leads to (NextWalkableScene(); Requested()), ending every use still open
    /// and, on the world map, keeping the point its foot stood on before this tick as the place it comes back to, or the centre
    /// of the portal's tile when that point lay in the step area (where a route or a month step's jump can stand it), and does
    /// nothing more; any other tick, a route's included, never goes through the portal. Before that check, on the world map,
    /// the player's cultivator explores every tile within the sight radius (SightRadius()) of each tile its route reached this
    /// tick and of the tile under its foot (ExploredTiles()). Otherwise the world clock moves a tick in a scene showing the
    /// world map, unless the world is paused, a month is due (MonthDue()) or the calendar has ended (LAST_MONTH); it moves
    /// every entity on an Orbit to where it is at `counters.simulation`, advances combat (Combat::Tick(): arrivals, removing
    /// the dead, which clears their selection, and the foxes due back, which the scene respawns: Scene::Respawn()), and walks
    /// the active NPCs, whose decisions draw random numbers keyed on `counters.state`. Then the scene takes its own part of
    /// the tick (Scene::Tick(): in the arena, the crystal's aura); a DebugBurst action appends 4,000 hits round the foxes,
    /// which change nothing. Last, the volleys and afflictions strike (Combat::Strike()), appending their hits. Each use ends
    /// with a UseEnded event. The events themselves change nothing in the state.
    void Tick(const core::TickCounters& counters, const core::TickInput& input, std::vector<core::Event>& events) override;

    /// On a paused tick, applies `actions` in order as a tick does, moving nothing: a Select selects what it names
    /// (nothing for a dying one), and a WalkTo in a scene showing the world map plans the cultivator's route from where its
    /// foot stands at the held world clock, letting go of the selection, as on a running tick, its walk starting once the
    /// game resumes; a WalkTo elsewhere is ignored, letting go of nothing. Ignores every other kind. Returns whether the
    /// selection or the route changed.
    bool Decide(const core::TickCounters& counters, std::span<const core::Action> actions) override;

    /// Lets a month pass for the running world's NPCs and counts it (Months()): a dev scene's scratch world while one
    /// runs, never the game's world set aside meanwhile. A step asked for before the month is due (M, a debug
    /// key) first moves the world clock on to the next month's first tick, and the player's cultivator on its route to where
    /// the new tick puts it, standing there for the tick (its route ending if the tick is past its end) and exploring round
    /// every tile of the route it reached on the way and the one under its foot, as a tick does; the world pause holds
    /// either way. Once the
    /// calendar has ended (LAST_MONTH) the step runs uncounted, the clock standing still. In a scene showing the world map
    /// the journeys over by the clock's tick end (Travel::Finish()) and the new month's visits set out (Travel::Month(),
    /// keyed on `counters.state`), unless the clock is past half an i64's range, where journeys' ticks would run out; then
    /// the NPCs at home take their month (MonthStep), the travellers sitting it out.
    void AdvanceCalendar(const core::TickCounters& counters, core::Jobs& jobs, const std::stop_token& stop) override;

    /// Whether the world clock has reached the end of the month after the last step run (TICKS_PER_MONTH a month): the
    /// clock stands still until AdvanceCalendar() runs.
    [[nodiscard]] bool MonthDue() const override;

    /// Writes into `archive` a header (the scene and the session's scene-ID counter), then the game's world as its
    /// difference from the world as it was made: the base's identity (the seed, GENERATOR_VERSION and the hash of the data
    /// it was made from, core::GameData::BaseHash()), the world-ID counter, the world clock, the month steps run, the
    /// world pause, the place on the map, the sight radius and the explored tiles whole, WORLD_VERSION, the layout
    /// (WorldLayout()) and the base's own hash (BaseWorldHash(), made at the first save), the world domain's difference
    /// (core::SaveDomainDelta()) and order (core::SaveDomainOrder()), the relationships whole and the travel's difference
    /// (Travel::SaveDelta(): its journeys rebuilt over the map to choose between a plan and a whole journey); then, while a dev
    /// scene runs, its scratch world as its difference from the world the scene's entry build made (its world-ID counter,
    /// clock, month steps, pause, place, WORLD_VERSION, the layout and that build's hash, its world domain's difference and
    /// order, its relationships, and its travel as its difference from none); then the scene (the player, the selection,
    /// ACTIVE_VERSION, the layout (ActiveLayout()), the active domain in storage order, the player's route and the fight).
    /// It changes nothing, the order of every storage included, so a game that saves runs on as one that never did.
    void Save(core::Writer& archive) override;

    /// Reads and checks the state Save() wrote at simulation tick `simulationTick` and holds it, changing nothing else:
    /// Requested() names its scene until EnterScene() makes it current, its creatures taking the game data in use then.
    /// The game's world is made again from the save's seed and the game data in use (the base, kept as it was made), and
    /// the save's difference applied to a copy of it, the world to run; a dev scene's scratch world likewise from the
    /// scene's entry build (BuildScratch()). Each storage comes back in the order it was saved in.
    /// Refused, holding nothing new and logging nothing, when the bytes are malformed, of another version or layout, from
    /// another GENERATOR_VERSION or world data (core::GameData::BaseHash()), written against a base that hashes otherwise
    /// than the one this game makes (BaseWorldHash()), with a game's world or a scratch world that
    /// differs from its base as no game could (core::LoadDomainDelta(), core::LoadDomainOrder() or Travel::LoadDelta()
    /// refusing it, or a world-ID counter behind the base's), don't end where the state does, hold a
    /// flash or a seal that starts after `simulationTick`, a world clock outside the month after the month steps run (its
    /// end included) or past the calendar's end (LAST_MONTH's first tick), relationships naming an NPC in neither domain or
    /// last met after their world's calendar, an NPC whose home or tile doesn't suit its world (a scratch world's are
    /// homeless), a place kept on the map that isn't a finite point or lies in its portal's step
    /// area, explored tiles that don't fit the map (core::FogBitsFit(): the wrong number of words, or a bit past its last
    /// tile), a sight radius past core::MAX_SIGHT, a world paused, keeping a place on the map, exploring or seeing any
    /// distance where it can't have shown the map (a dev scene's scratch world, or any in a game without the map), travel
    /// that Travel::LoadDelta() refuses (any at all in a scratch world or a game without the map), or a player's route
    /// that isn't a journey of the player alone with one tile route leg by core::WALKING of a step at least that
    /// LegSound() accepts, on the world map with its clock no further than journeys' ticks reach. The refusal is the first
    /// check failed, as Read() names it: its kind FailureOf() the reason, its message Describe() the refusal.
    [[nodiscard]] std::expected<void, core::LoadRefusal> Load(core::Reader& archive, u64 simulationTick) override;

    /// Load(), refusing with the section and the first check of it the save failed (an archive that ends or holds a value
    /// that can't be read is the section's Refused::Truncated, unless a named check of what it read failed first).
    [[nodiscard]] std::expected<void, HostRefusal> Read(core::Reader& archive, u64 simulationTick);

    /// A hash of everything Save() writes but the game's world while a dev scene runs, set aside where nothing changes it:
    /// the running world and the scene, in the state's current order.
    [[nodiscard]] u64 StateHash() const override;

    /// Takes `data` for the cultivator's walk speed from the next tick, and gives every creature its
    /// kind's sprite, orbit (radius, wobble, speed) and most health (its health kept, but never above it) at once; a fox
    /// may jump to its new orbit. Without a map the sight radius becomes 0. With one it becomes the data's
    /// cultivator sight (held to core::MAX_SIGHT) when the map or that sight changed, and the next tick explores round the
    /// cultivator by it; otherwise it keeps its value, so a loaded save's radius survives an unrelated reload.
    void SetData(const core::GameData& data) override;

    /// A hash of the game's world alone, whole (its seed, world-ID counter, calendar, pause, place on the map, sight
    /// radius, explored tiles, world domain, relationships and travel, in the state's current order), whichever scene runs:
    /// unchanged by a dev scene, which runs on its own.
    [[nodiscard]] u64 WorldHash() const;

    /// The world the last dev scene's entry build made (BuildScratch()), kept for saves of its scratch world written
    /// against it and after the scene is left; null before any dev scene ran.
    [[nodiscard]] const WorldState* KeptScratchBase() const {
        return m_scratchBase.get();
    }

    /// The hash of the game data in use.
    [[nodiscard]] u64 DataHash() const override {
        return m_data.Hash();
    }

    /// The manifest's scene for the scene it is: the one it was built as, or the one a load brought.
    [[nodiscard]] core::SceneId Scene() const override {
        return m_sceneId;
    }

    /// The scene it is: its key in the list (game/scenes.cpp), its manifest scene, and whether it is a combat scene.
    [[nodiscard]] core::SceneFacts Current() const override {
        return FactsOf(m_scene);
    }

    /// The scene of the state a load holds, or else the scene the last CycleScene asked for, until EnterScene(); none
    /// otherwise.
    [[nodiscard]] std::optional<core::SceneFacts> Requested() const override;

    /// Makes the scene Requested() names current: the worlds (the game's base among them) and the scene a load holds, its
    /// creatures taking the game data in use, or else the scene asked for, built with the selection, the fight and the
    /// player's route cleared, the last scene's entities gone and the world NPCs it brought in back in the world. A dev
    /// scene runs on a scratch world made afresh (its own NPCs and calendar), a game scene on the game's world, kept as it
    /// was (its NPCs, travel, calendar and pause), the world scene placing the cultivator where it last stood there. It
    /// forgets both.
    void EnterScene() override;

    /// How many month steps have run in the running world (a dev scene's own calendar while one runs).
    [[nodiscard]] u64 Months() const {
        return Live().months;
    }

    /// The world clock: the simulation ticks that ran in scenes showing the world map while the world wasn't paused and no
    /// month was due, plus those a month step asked for early skipped. The calendar (core::CalendarView) derives from it.
    /// The running world's (a dev scene's own while one runs).
    [[nodiscard]] u64 WorldTicks() const {
        return Live().worldTicks;
    }

    /// Whether the player has paused the running world (core::ActionKind::TogglePause): only in a scene showing the
    /// world map. The game's world keeps its pause while other scenes run; a dev scene's world is never paused.
    [[nodiscard]] bool WorldPaused() const {
        return Live().paused;
    }

    /// The running world's state (a dev scene's scratch world while one runs): the scene's entities in the active domain,
    /// NPCs in the world domain.
    [[nodiscard]] const core::State& State() const {
        return Live().state;
    }

    /// Where the running scene's portal stands in this game (Scene::Portal()), or none when it has none.
    [[nodiscard]] std::optional<core::Vec2> Portal();

    /// The running scene's view in this game (Scene::View()): the map's size on the world map.
    [[nodiscard]] core::Rect View();

    /// Whether the scene is a combat scene, where fights happen and casts act (SceneTraits::combat): the arena only.
    [[nodiscard]] bool IsCombatScene() const;

    /// The cultivator the player walks, or zero in a scene without one (the painted scene, the cells).
    [[nodiscard]] core::StableId Player() const {
        return m_player;
    }

    /// The entity the player selected last, or zero for none.
    [[nodiscard]] core::StableId Selected() const {
        return m_selected;
    }

    /// Deals `amount` to `target` at simulation tick `tick` (Combat::Damage()): a negative amount heals.
    void Damage(core::StableId target, i64 amount, u64 tick) {
        Combat::Damage(Live().state, target, amount, tick);
    }

    /// What the NPCs think of each other.
    [[nodiscard]] const Relationships& NpcRelationships() const {
        return Live().relationships;
    }

    /// The world NPCs' journeys under way and their travel journals.
    [[nodiscard]] const Travel& NpcTravel() const {
        return Live().travel;
    }

    /// The tiles of the world map the player has explored, one bit each, row by row (core/fog.hpp): the game's world's,
    /// whichever scene runs (as many words as the map's tiles need; none in a game without the map).
    [[nodiscard]] std::span<const u64> ExploredTiles() const {
        return m_world.explored;
    }

    /// How far the player's cultivator sees over the world map, in tiles: the game's world's, the game data's cultivator's
    /// (core::CreatureData::sight) in a new game and after SetData(), 0 in a game without the map.
    [[nodiscard]] u32 SightRadius() const {
        return m_world.sightRadius;
    }

    /// Sets how far the player's cultivator sees over the world map: on the map, the next tick explores round its foot
    /// by it. A `radius` past core::MAX_SIGHT is a bug (asserted); with assertions off it is held to core::MAX_SIGHT.
    void SetSightRadius(u32 radius);

    /// Explores every tile of the world map under `area`, its edges included, in the game's world: nothing for an area
    /// wholly off the map or with a NaN corner, or in a game without the map. For harnesses; the game explores only round
    /// the cultivator (Tick()).
    void Explore(const core::Rect& area);

    /// Changes whenever the explored tiles do and at each EnterScene(), never otherwise, so a publish can tell when to hand
    /// them on. Never saved or hashed.
    [[nodiscard]] u64 FogVersion() const {
        return m_fogVersion;
    }

    /// Sets whether the debug sight is on: every traveller in view is published as if in sight, and the fog's snapshot says
    /// so. It changes what is published only, never exploring or the state, so it is never recorded, saved or hashed.
    void SetDebugSight(bool enabled) override {
        m_debugSight = enabled;
    }

    /// Keeps the figures' animations, whose villager walk clip steps each traveller through its frames and whose clip for
    /// the player's sprite steps its cultivator: null, or a table without a figure's clip, draws that figure standing. It
    /// changes what is published only, so it is never recorded, saved or hashed.
    void SetAnimations(const std::shared_ptr<const core::Animations>& animations) override {
        m_animations = animations;
    }

    /// How many leg walk tables (core::LegWalkCache) the travellers drawn walking have needed since the journeys last
    /// changed (a month step or a load) or the world map did: one per distinct leg drawn, however many travellers walk
    /// it. None without a map.
    [[nodiscard]] std::size_t LegWalkTables() const {
        return m_legWalks ? m_legWalks->Size() : 0;
    }

    /// How many journeys keep their walk between publishes (core::KeptWalk: their own legs' walk tables, each asked of the
    /// walk-table cache (core::LegWalkCache) once, and how far their finished parts walked): those drawn walking since the
    /// journeys last changed (a month step, a load) or the world map did.
    [[nodiscard]] std::size_t KeptWalks() const;

    /// How far the player's cultivator has walked, whether it moved this tick and which way it faces, as its walk clip
    /// draws it: its body's step each tick, a dash turning it but taking no step; a month step's jump stands a cultivator
    /// on a route, keeping the rest, and a scene's build or a load starts it afresh, standing and facing right. Kept with
    /// or without a walk clip, so one that arrives later steps on from it. Presentation only: never saved, hashed or read
    /// by the simulation.
    [[nodiscard]] const core::Walked& PlayerWalk() const {
        return m_playerWalk;
    }

    /// The route the player's cultivator walks on the world map (core::ActionKind::WalkTo): a journey of the cultivator alone
    /// with one tile route leg by core::WALKING, from the foot it set out from to the tile walked to; none while it walks
    /// freely. Drawn moved onto the road like a traveller (core::DrawnWhere()), and what was drawn never jumps: when the route
    /// is replaced, dropped, taken over by held movement or ends, the shift it no longer gives fades out over the body's next
    /// tile of movement, never while it stands.
    [[nodiscard]] const std::optional<core::Journey>& PlayerRoute() const {
        return m_route;
    }

    /// Publishes the scene's ground (Scene::PublishGround(): the painted ground, or the world's tiles), then a shadow under
    /// each entity that casts one, then the world's entities in foot-y order, then the effects, packed in fixed chunks on
    /// `jobs`: the bytes are the same whatever its worker count. Each entity's instance carries its ID, but a dying one's
    /// carries none and dissolves (core::SpriteDraw::dissolve, DissolveAt() at `snapshot.simulationTick`), its shadow with
    /// it; the sprites a scene's traits list (SceneTraits::demoGlows) wear their demo glows (DemoGlow()). What is drawn is
    /// culled to `view` (the main thread's window and its margin) or, with none yet, to the widest view a window shows
    /// (core::WIDEST_HALF_VIEW) round where the camera starts: the player's cultivator, which is the one to follow, or else
    /// the centre of the scene's view (SceneTraits::view); the painted ground is drawn whole either way, and the scene's
    /// hooks get the same area. The snapshot names the scene's camera (SceneTraits::camera) and, in a scene showing the
    /// world map, the calendar (core::CalendarView: the months and the day of the month the world clock has reached, and
    /// the world pause) and, while the player's cultivator walks a route, the route (core::Snapshot::route: its foot as
    /// drawn, then the centres of the route's tiles it hasn't reached by the world clock) and the fog (core::FogView: the
    /// explored tiles with FogVersion(), the tile under the player's foot when there is a player, the sight radius and the
    /// debug sight; off elsewhere). With a walk clip for its sprite (SetAnimations()) the player's cultivator shows the frame
    /// core::PoseSprite() picks for PlayerWalk(), mirrored while it faces left, its shadow never; every other entity draws
    /// its own sprite. A scene with a player adds the player's and each living fox's name label over its head
    /// (while the player's cultivator walks a route on the world map, it and its label are drawn moved onto the road as a
    /// traveller is, below); a combat scene adds each living fox's health bar at its head and the player's casting state
    /// (core::Snapshot::caster).
    /// In a scene showing the world map each member of each journey under way at the world clock (core::Underway()) whose
    /// foot lies in the area and on a tile within one more than the sight radius of the player's (any tile with the debug
    /// sight on; none without either) is drawn as a villager with its shadow, both flagged to fade with sight
    /// (core::INSTANCE_SIGHT_FADE), its instance carrying its ID (so it can be picked and selected); with a villager walk
    /// clip (SetAnimations()) it shows the frame core::PoseSprite() picks for how far its journey has walked by the clock
    /// (core::WalkedAt(), from walk tables made the first time a traveller on each leg is drawn walking, then shared:
    /// LegWalkTables(); each journey drawn keeps its own legs' tables and its finished parts' walk, KeptWalks(), so its
    /// next walk finds them without a lock and works out only the part under way), mirrored while it faces left, its
    /// shadow never; it is drawn on the road
    /// it walks by core::DrawnWhere() at the clock when the last tick began and at the clock now (the same point while
    /// the clock stood still), packed in further chunks of the same size after the entities', and the player's
    /// cultivator draws over them and everything else in the world layer, so a crowd never hides it; with the game data's names
    /// (GameData::names) it carries a name label over its head (core::NameOf() of the state's seed and its ID, stacked by
    /// core::NameKey(): LabelPriority::Selected when selected, LabelPriority::Named otherwise; hidden with sight,
    /// core::TextFog::Sight, its height the villager's foot height, so its anchor and height reach its foot), the labels
    /// following the player's in chunk order. A selected traveller out of sight stays selected, undrawn. Then the scene adds
    /// its own (Scene::Publish(): the tablet's caption, the arena's showcase seals, the world's place names), then a scene with
    /// a portal adds its seal (PORTAL_SEAL at SceneTraits::portal, twice PORTAL_RADIUS in size, from tick 0 and never ending,
    /// no showcase seal, so F8 never hides it) and its "Portal" caption over it, both whatever the view, as the seals are:
    /// one record each, whose look reaches past its point. After them come the volleys in flight with their targets and the
    /// seals raised in play (Combat::Publish()).
    void Publish(core::Snapshot& snapshot, core::Jobs& jobs, const std::optional<core::Rect>& view) override;

private:
    // Writes the scene's section of a save (or of the state's hash): the player, the selection, the active domain, the
    // player's route and the fight.
    template<typename Archive>
    void WriteScene(Archive& archive) const;

    [[nodiscard]] const game::Scene& Running() const {
        return SceneOf(m_scene);
    }
    // The world the running scene plays on: the scratch one while there is one, the game's otherwise.
    [[nodiscard]] WorldState& Live() {
        return m_scratch ? *m_scratch : m_world;
    }
    [[nodiscard]] const WorldState& Live() const {
        return m_scratch ? *m_scratch : m_world;
    }
    void Build(core::SceneKey scene);
    [[nodiscard]] core::SceneFacts FactsOf(core::SceneKey scene) const;
    // The way the running scene's hooks reach the running world, its player the host's.
    [[nodiscard]] WorldContext LiveContext();
    // The world dev scene `scene`'s entry build makes (BuildScratch()): what a save of its scratch world is written
    // against. The one kept from the last dev scene when it was that scene, else built afresh (its scene's entities left
    // in it, unread).
    [[nodiscard]] std::shared_ptr<const WorldState> ScratchBase(core::SceneKey scene) const;
    void Walk(core::Vec2 move);
    void Select(core::StableId target);
    void TakeActions(
        std::span<const core::Action> actions,
        const core::TickCounters& counters,
        std::vector<core::Event>& events
    );
    void ToggleWorldPause(u64 tick);
    void WalkTo(core::Vec2 point, u64 tick);
    void Move(core::Vec2 move, u64 worldTick, u64 tick);
    // Places the player on its route at world tick `worldTick`, exploring round each of its tiles reached after
    // `fromTick` (ExploreRoute()).
    void FollowRoute(u64 fromTick, u64 worldTick, u64 tick);
    // Whether the game's world's explored tiles are the size its map's fog takes, so exploring can write them.
    [[nodiscard]] bool FogFits() const;
    // Explores every tile within the sight radius of `tile` in the game's world, a new fog version when that uncovers any.
    void ExploreRound(u32 tile);
    // ExploreRound() of the tile under the player's foot, in a scene showing the world map with a player; nothing else.
    void ExploreRoundFoot();
    // The tile under the player's foot, the centre of its sight, in a scene showing the world map; none elsewhere or
    // without a player.
    [[nodiscard]] std::optional<u32> PlayerTile() const;
    // ExploreRound() of each tile `route`'s legs reach after world tick `fromTick` and by `toTick`.
    void ExploreRoute(const core::Journey& route, i64 fromTick, i64 toTick);
    [[nodiscard]] Body& PlayerBody();
    [[nodiscard]] const Body& PlayerBody() const;
    // Where the player's cultivator is drawn when the last tick began and now, from its `body`: moved by m_drawnShift.
    // Presentation only: the body itself never moves for it.
    [[nodiscard]] Body DrawnPlayer(const Body& body) const;
    // How far the player's route draws its cultivator from its body at world tick `clock`: core::DrawnWhere() less
    // core::Where(); nothing without a route.
    [[nodiscard]] core::Vec2 RouteShift(u64 clock) const;
    // Moves m_drawnShift on by this tick's move of the player's cultivator from world tick `fromTick` to `toTick`, by the
    // route it walked: what was drawn stays where it was, so the cultivator never jumps when its route is replaced,
    // dropped or ends, and what the route no longer gives fades out over the body's next tile of movement.
    void ShiftDrawnPlayer(u64 fromTick, u64 toTick);
    // Starts m_drawnShift afresh at the clock, with nothing left over: drawn where the route puts it, standing still.
    void RestartDrawnShift();
    // Moves m_playerWalk on by this tick's step of the player's body, which the dash, when `dashing`, turns but doesn't
    // walk: so its frame holds rather than racing through the dash.
    void StepPlayerWalk(bool dashing);
    void CastAction(const core::Action& action, const core::TickCounters& counters, std::vector<core::Event>& events);
    void DebugBurst(const core::TickCounters& counters, std::vector<core::Event>& events) const;
    void Leave(core::SceneKey next, bool throughPortal, u64 tick, std::vector<core::Event>& events);
    [[nodiscard]] bool OnPortal();
    // Whether `point` lies in the step area of a scene showing the world map: no place the cultivator comes back to may.
    [[nodiscard]] bool OnMapPortal(core::Vec2 point);
    void PublishPortal(core::Snapshot& snapshot);
    void PublishOverhead(core::Snapshot& snapshot) const;
    void PublishCaster(core::Snapshot& snapshot) const;
    void PublishRoute(core::Snapshot& snapshot) const;
    // The fog of a scene showing the world map, its sight centred on `playerTile`.
    void PublishFog(core::Snapshot& snapshot, std::optional<u32> playerTile) const;
    // One job chunk of a publish: PUBLISH_CHUNK journeys' travellers in `area` and in sight of `playerTile` into draw-list
    // part `part` and their labels into m_travellerLabels[chunk], sharing nothing else with the other chunks, so they run
    // at once.
    void PublishJourneys(u32 chunk, u32 part, const core::Rect& area, std::optional<u32> playerTile);
    // How many PUBLISH_CHUNK chunks of journeys a publish draws: none off the world map.
    [[nodiscard]] u32 JourneyChunks() const;
    // Drops what each journey kept of its walk, for the journeys or the map it was kept for have gone, or the walk tables
    // it points into are going.
    void DropKeptWalks();
    // Sizes m_keptWalks to the running world's journeys, afresh when they have changed since, before a publish forks its
    // `journeyChunks` chunks of journeys (each fills only its own journeys'): only when travellers walk.
    void SizeKeptWalks(u32 journeyChunks);
    void ApplyData();
    [[nodiscard]] const core::CreatureData& DataOf(CreatureKind kind) const {
        return kind == CreatureKind::Fox ? m_data.fox : m_data.cultivator;
    }

    core::DrawList m_drawList;
    MonthStep m_monthStep;
    Combat m_combat;
    std::vector<std::vector<core::TextItem>> m_travellerLabels; // per publish chunk, kept for their capacity
    std::optional<core::Paths> m_paths = std::nullopt; // the world map's distance maps, kept for the run; none without one
    // Where walkers on the world map's road tiles are drawn, kept for the run; none without a map.
    std::optional<core::RoadCurveIndex> m_roadCurves = std::nullopt;
    // The walk tables of the legs travellers are drawn walking on the world map, shared by every journey over the same
    // leg and kept until the journeys change (a month step, a load) or the map does; none without a map. Presentation
    // only, so never saved, hashed or read by the simulation.
    std::optional<core::LegWalkCache> m_legWalks = std::nullopt;
    // What each journey of the running world drawn walking keeps of its walk, by its index, and the journeys' stamp
    // (Travel::JourneysStamp()) they are kept for: sized before a publish forks its chunks, each chunk filling only its
    // own journeys', so no two threads touch one. Presentation only, so never saved, hashed or read by the simulation.
    std::vector<core::KeptWalk> m_keptWalks;
    std::optional<u64> m_keptWalksStamp = std::nullopt;
    std::shared_ptr<const core::Manifest> m_manifest;
    WorldState m_world; // the game's world
    WorldState m_base;  // the game's world as it was made, never ticked: what a save of it is written against
    u64 m_baseHash = 0; // the base hash of the data m_base was made from, which a save records
    // BaseWorldHash() of m_base, which a save records: made at the first save, or taken from the check of a load, so a game
    // that never saves never hashes its base.
    std::optional<u64> m_baseWorldHash = std::nullopt;
    std::optional<WorldState> m_scratch = std::nullopt; // the world a scene runs on in the game's place, if any
    // The last dev scene's scratch world as its entry build made it (m_scratch's while one runs): what a save of it is
    // written against. Never changed, and kept after the scene is left, so entering that scene again or loading a save
    // of it shares it rather than building it again.
    std::shared_ptr<const WorldState> m_scratchBase;
    core::SceneKey m_scratchBaseScene = ARENA_SCENE; // the dev scene m_scratchBase was built as, when there is one
    core::GameData m_data;
    core::SceneKey m_scene;
    core::SceneId m_sceneId; // m_scene's in the manifest
    // The world clock when the last tick began, where travellers are drawn moving from. Presentation only, so never saved
    // or hashed: a load or a jump of the clock sets it to the clock, and travellers stand still for a frame.
    u64 m_worldTicksBefore = 0;
    // Counts the changes of the game's world's explored tiles and the scenes entered, for the publish to tell when to hand
    // the fog on. Presentation only, so never saved or hashed.
    u64 m_fogVersion = 0;
    // Whether every traveller in view is published as if in sight. Presentation only, so never saved, hashed or recorded.
    bool m_debugSight = false;
    // The figures' animations, which pick a traveller's frame. Presentation only, so never saved, hashed or recorded.
    std::shared_ptr<const core::Animations> m_animations;
    // How far the player's cultivator is drawn from its body (onto the road it walks) when the last tick began and now,
    // the part of that its route gives now (the rest is left over from a route replaced, dropped or taken over by held
    // movement), and how far its body has still to move before that leftover is gone. Presentation only, so never saved,
    // hashed or read by the simulation: a scene entry, a load or the clock's jump starts it afresh.
    struct DrawnShift {
        core::Vec2 previous{};
        core::Vec2 current{};
        core::Vec2 fromRoute{};
        f32 fadeLeft = 0.0F;
    };
    DrawnShift m_drawnShift;
    // How far the player's cultivator has walked and which way it faces, which pick its frame. Presentation only, so never
    // saved, hashed or read by the simulation: a scene build or a load starts it afresh, and the clock's jump stands it
    // when it walks a route.
    core::Walked m_playerWalk;
    std::optional<core::Journey> m_route = std::nullopt; // the player's route; none while it walks freely
    core::StableId m_player{};                           // the cultivator the player walks; zero for none
    core::StableId m_selected{};                         // zero for none

    // The scene a CycleScene asked for, until it is entered.
    std::optional<core::SceneKey> m_requested = std::nullopt;

    // A sound load's state, held until EnterScene() makes it current. A constructor, not an aggregate: WorldState has no
    // default, and MSVC warns (C4623) where an aggregate's default constructor is implicitly deleted.
    struct Loaded {
        Loaded(
            WorldState loadedWorld,
            WorldState loadedBase,
            u64 loadedBaseHash,
            u64 loadedBaseWorldHash,
            std::optional<WorldState> loadedScratch,
            std::shared_ptr<const WorldState> loadedScratchBase,
            Combat loadedCombat,
            core::SceneKey loadedScene,
            core::StableId loadedPlayer,
            core::StableId loadedSelected,
            std::optional<core::Journey> loadedRoute
        )
          : world(std::move(loadedWorld))
          , base(std::move(loadedBase))
          , baseHash(loadedBaseHash)
          , baseWorldHash(loadedBaseWorldHash)
          , scratch(std::move(loadedScratch))
          , scratchBase(std::move(loadedScratchBase))
          , combat(std::move(loadedCombat))
          , scene(loadedScene)
          , player(loadedPlayer)
          , selected(loadedSelected)
          , route(std::move(loadedRoute)) {
        }

        WorldState world;
        WorldState base;
        u64 baseHash;
        u64 baseWorldHash;
        std::optional<WorldState> scratch;
        std::shared_ptr<const WorldState> scratchBase;
        Combat combat;
        core::SceneKey scene;
        core::StableId player;
        core::StableId selected;
        std::optional<core::Journey> route;
    };
    std::optional<Loaded> m_loaded = std::nullopt;
};

} // namespace game
