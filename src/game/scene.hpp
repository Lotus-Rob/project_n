#pragma once

/// @file
/// @ingroup game
/// What a scene is to the host that runs it: its traits, the context the host hands it, and the hooks it implements.
/// A scene keeps no state of its own (everything lives in the host's saved state), so one instance of each serves
/// every game. Adding a scene is its class in game/scenes/, and in game/scenes.cpp an instance and its place in the list,
/// with its key constant in game/scenes.hpp.

#include "core/draw_list.hpp"
#include "core/ecs.hpp"
#include "core/frame.hpp"
#include "core/game_data.hpp"
#include "core/glow.hpp"
#include "core/manifest.hpp"
#include "core/seal.hpp"
#include "core/seals.hpp"
#include "core/state.hpp"
#include "core/tick_clock.hpp"
#include "core/types.hpp"
#include "core/vec2.hpp"
#include "game/components.hpp"

#include <optional>
#include <span>
#include <string_view>
#include <vector>

namespace game {

/// The painted ground a scene draws under it unless it draws its own (Scene::PublishGround(); core::atlas::SpriteId::Ground
/// at the origin), 1920 by 1080 world units: what the camera shows whole in a still scene.
inline constexpr core::Rect GROUND{ .min = {}, .max = { .x = 1'920.0F, .y = 1'080.0F } };

/// How far a name label stands from the head it names (core::TextItem::offset), in world units, so it scales with the
/// zoom as the text does: clear of the head, with room between them for a health bar.
inline constexpr core::Vec2 LABEL_OFFSET{ .x = 0.0F, .y = -12.0F };

/// How far across from a portal's point (SceneTraits::portal) the cultivator's foot steps through it, in world units: about
/// the width of the cultivator's body (its sprite is 72 across). Up and down it reaches PORTAL_RADIUS × PORTAL_DEPTH_RATIO,
/// so the step area is an ellipse on the ground, the inner half of the portal's drawn seal (twice this size) on every axis:
/// walking onto the seal's middle takes the cultivator through, and brushing its rim, from any side, doesn't.
inline constexpr f32 PORTAL_RADIUS = 48.0F;

/// How much flatter than wide a portal's step area is: the shipped seals' view ratio (core::shipped::SEAL_VIEW_RATIO), at
/// which its ground seal is drawn. A constant of the game's, never the hot-reloaded table's, so presentation stays out of
/// the simulation.
inline constexpr f32 PORTAL_DEPTH_RATIO = core::shipped::SEAL_VIEW_RATIO;

/// Whether `point` lies in the step area round `portal`: an ellipse PORTAL_RADIUS across and PORTAL_DEPTH_RATIO as deep,
/// as the portal's seal is drawn, its rim included.
[[nodiscard]] bool InStepArea(core::Vec2 point, core::Vec2 portal);

/// The look a portal wears: the `portal` seal of `assets/data/seals.yaml`.
inline constexpr std::string_view PORTAL_SEAL_NAME = "portal";

/// The key of that look (PORTAL_SEAL_NAME).
inline constexpr core::SealKey PORTAL_SEAL = core::SealKeyOf(PORTAL_SEAL_NAME);

/// A seal a scene raises of its own: its name in seals.yaml, which refusals give, and its key.
struct SceneSeal {
    /// Its name.
    std::string_view name;
    /// Its key (core::SealKeyOf() of `name`).
    core::SealKey key = 0;
};

/// A sprite that wears a demo glow (DemoGlow()) in a scene, and which.
struct DemoGlowSprite {
    /// The sprite.
    core::atlas::SpriteId sprite = core::atlas::SpriteId{};
    /// The glow it wears.
    core::GlowRole role = core::GlowRole::None;
};

/// What the host reads of a scene: plain facts, the same every time.
struct SceneTraits {
    /// Its name, which is also its manifest scene's (art/scenes.toml) and its command line flag's (`--<name>`).
    std::string_view name;
    /// With no player to follow, the area round whose centre a publish sent no view yet culls, as widely as a window shows
    /// (core::WIDEST_HALF_VIEW). App's camera starts a scene that follows nothing at gfx::REFERENCE_CENTRE, which this
    /// must centre on (app's camera tests check every such scene). Empty for a scene whose view follows the game data
    /// (`viewFromMap`).
    core::Rect view{};
    /// Where orbits return when the game data stops them circling the player.
    core::Vec2 home{};
    /// Whether it is a combat scene: casts act, and its foxes show health bars.
    bool combat = false;
    /// Whether it has creatures, which draw the game data's sprites (CheckScenes()).
    bool creatures = false;
    /// The sprites that wear the demo glows (DemoGlow()) and which each wears; empty for a scene without them.
    // NOLINTNEXTLINE(readability-redundant-member-init): designated initializers omit it; Clang warns without one
    std::span<const DemoGlowSprite> demoGlows{};
    /// How the camera moves over it.
    core::CameraKind camera = core::CameraKind::Pan;
    /// Whether it shows the world map, which the renderer draws from the map and the look (core::Snapshot::worldMap), so
    /// it publishes no ground of its own: neither tiles nor the painted ground.
    bool worldMap = false;
    /// Whether it is a dev scene, run on a scratch world of its own built afresh on each entry (its own NPCs, its own
    /// calendar from the start), the game's world set aside untouched meanwhile; a game scene (false) runs on the game's
    /// world, which outlives every scene change.
    bool devScene = false;
    /// How many world NPCs the host spawns into a dev scene's scratch world after it builds.
    u32 worldNpcs = 0;
    /// Where its portal stands, the foot point the cultivator steps onto to walk to the next walkable scene
    /// (NextWalkableScene()); none for a scene without a cultivator to walk.
    std::optional<core::Vec2> portal = std::nullopt;
    /// Whether it has a portal that Scene::Portal() places from the game data, rather than `portal`: the world's, which
    /// follows the map's start. Such a scene leaves `portal` empty and is walkable all the same (NextWalkableScene()).
    bool portalFromMap = false;
    /// Whether Scene::View() takes its view from the game data, rather than `view`: the world's, which is the map's size.
    /// Such a scene leaves `view` empty.
    bool viewFromMap = false;
    /// The seals it raises of its own, whichever the game's play adds (the arena's showcases): CheckSeals() checks that it
    /// loads their sprites. Empty for a scene without any.
    // NOLINTNEXTLINE(readability-redundant-member-init): designated initializers omit it; Clang warns without one
    std::span<const SceneSeal> seals{};
};

/// The host as a scene sees it: the state, what it draws with, and the spawns every scene shares.
class SceneContext {
public:
    SceneContext() = default;
    SceneContext(const SceneContext&) = delete;
    SceneContext& operator=(const SceneContext&) = delete;
    SceneContext(SceneContext&&) = delete;
    SceneContext& operator=(SceneContext&&) = delete;
    virtual ~SceneContext();

    /// The game state: the scene's entities in the active domain, NPCs in the world domain.
    [[nodiscard]] virtual core::State& State() = 0;

    /// The game state, read-only.
    [[nodiscard]] virtual const core::State& State() const = 0;

    /// The atlas manifest the scene draws with.
    [[nodiscard]] virtual const core::Manifest& Manifest() const = 0;

    /// The game data in use.
    [[nodiscard]] virtual const core::GameData& Data() const = 0;

    /// Creates an entity in the active domain standing at `foot`, drawn as `look`.
    virtual core::Entity Spawn(core::Vec2 foot, const Look& look) = 0;

    /// Creates a fox of the game data standing at `foot`, on `orbit`, with its kind's sprite and full health.
    virtual core::Entity SpawnFox(const Orbit& orbit, core::Vec2 foot) = 0;

    /// Creates the game data's cultivator standing at `foot`, with full health and its starting Qi, and makes it the
    /// player's.
    virtual core::Entity SpawnPlayer(core::Vec2 foot) = 0;

    /// The cultivator the player walks, or zero when there is none.
    [[nodiscard]] virtual core::StableId Player() const = 0;

    /// Deals `amount` to `target` at simulation tick `tick` (Combat::Damage()): a negative amount heals.
    virtual void Damage(core::StableId target, i64 amount, u64 tick) = 0;

    /// Where the player's cultivator is to stand when it comes back to the world map: where it stood when it left it (by a
    /// portal, the point it stood on just before it stepped onto the portal), kept until it is back; none when it hasn't
    /// left it since the game began.
    [[nodiscard]] virtual std::optional<core::Vec2> MapPlace() const = 0;

    /// Whether the player has explored tile `tile` of the world map: true unless the world keeps explored tiles and that one
    /// isn't among them.
    [[nodiscard]] virtual bool Explored(u32 tile) const;
};

/// One scene: its traits, how it builds, and its own behaviour through hooks the host calls. It holds no state, so its
/// hooks are const and everything they change goes through the context into the host's state.
class Scene {
public:
    /// Its traits, the same every call.
    [[nodiscard]] virtual const SceneTraits& Traits() const = 0;

    /// Spawns its own entities through `context` into the world it runs on (a dev scene's fresh scratch world, or the
    /// game's world with the last scene cleared out of it): the same entities, in the same order, every time, and in the
    /// same places but where the world keeps one (SceneContext::MapPlace()).
    virtual void Build(SceneContext& context) const = 0;

    /// Its own part of each tick at `counters`, after the active NPCs walk, appending any events it starts to `events`.
    /// Nothing by default.
    virtual void Tick(SceneContext& context, const core::TickCounters& counters, std::vector<core::Event>& events) const;

    /// Brings back a fox that died, the `index`th of those due at `counters`. Nothing by default: a scene without foxes
    /// never has one due.
    virtual void Respawn(SceneContext& context, const core::TickCounters& counters, u32 index) const;

    /// Where its portal stands in this game, or none for a scene without one: SceneTraits::portal by default; a scene with
    /// SceneTraits::portalFromMap overrides it to follow the game data.
    [[nodiscard]] virtual std::optional<core::Vec2> Portal(const SceneContext& context) const;

    /// Its view in this game (what SceneTraits::view stands for): SceneTraits::view by default; a scene with
    /// SceneTraits::viewFromMap overrides it to follow the game data.
    [[nodiscard]] virtual core::Rect View(const SceneContext& context) const;

    /// Adds its ground-layer content (core::Layer::Ground) to part `part` of `drawList`, just after the host began it for
    /// `view` (the area the publish culls to), so it draws under every entity. By default the painted ground (GROUND),
    /// whole; a scene that overrides it draws its own ground instead; one that shows the world map (SceneTraits::worldMap)
    /// draws none, as the renderer draws the map.
    virtual void PublishGround(const SceneContext& context, core::Rect view, core::DrawList& drawList, u32 part) const;

    /// Adds its own content to `snapshot` after the host has published the entities, their texts and the caster, and
    /// before the seals raised in play; `view` is the area the host culled to. Nothing by default.
    virtual void Publish(const SceneContext& context, core::Rect view, core::Snapshot& snapshot) const;

protected:
    /// A scene; only the scenes themselves make one.
    Scene() = default;
    /// Copies a scene, which has nothing to copy.
    Scene(const Scene&) = default;
    /// Copies a scene, which has nothing to copy.
    Scene& operator=(const Scene&) = default;
    /// Moves a scene, which has nothing to move.
    Scene(Scene&&) = default;
    /// Moves a scene, which has nothing to move.
    Scene& operator=(Scene&&) = default;
    /// Never deleted through the interface (the scenes are constants of game/scenes.cpp), so not virtual: each scene stays
    /// a constant with nothing to destroy.
    ~Scene() = default;
};

} // namespace game
