#pragma once

/// @file
/// @ingroup game
/// The game's scenes, in F2's order: a scene's key (core::SceneKey) is its place in the list (game/scenes.cpp), which is
/// also what a save stores of it. Adding a scene is its class in game/scenes/, an instance and its place in the list in
/// game/scenes.cpp, and its key constant here, which game/scenes.cpp checks against its place.

#include "core/error.hpp"
#include "core/frame.hpp"
#include "core/game_data.hpp"
#include "core/manifest.hpp"
#include "core/seals.hpp"
#include "game/scene.hpp"

#include <expected>
#include <optional>
#include <span>
#include <string_view>

namespace game {

/// The demonstration arena (game/scenes/arena.hpp).
inline constexpr core::SceneKey ARENA_SCENE{ 0 };
/// The arena with a crowd, a bullet spiral and a large world, for profiling (game/scenes/stress.hpp).
inline constexpr core::SceneKey STRESS_SCENE{ 1 };
/// A still scene of painted sprites and overlapping glows (game/scenes/painted.hpp).
inline constexpr core::SceneKey PAINTED_SCENE{ 2 };
/// A still grid of map cells (game/scenes/cells.hpp).
inline constexpr core::SceneKey CELLS_SCENE{ 3 };
/// The world map: terrain tiles and the travellers on them (game/scenes/world.hpp).
inline constexpr core::SceneKey WORLD_SCENE{ 4 };

/// Every scene, in F2's order: a scene's index is its key.
[[nodiscard]] std::span<const Scene* const> Scenes();

/// The scene of `key`, which must be listed.
[[nodiscard]] const Scene& SceneOf(core::SceneKey key);

/// The scene called `name` (SceneTraits::name), if one is listed.
[[nodiscard]] std::optional<core::SceneKey> SceneNamed(std::string_view name);

/// The name of the scene of `key` (SceneTraits::name), also its manifest scene's: `arena`, `stress`, `painted`, `cells`,
/// `world`.
[[nodiscard]] std::string_view SceneName(core::SceneKey key);

/// The scene after `key` in F2's order, the first again after the last.
[[nodiscard]] core::SceneKey NextScene(core::SceneKey key);

/// The scene a portal in `key` leads to: the next after it in F2's order whose traits have a portal (SceneTraits::portal),
/// wrapping round, so the walkable scenes lead round arena, stress and world and skip the still ones.
[[nodiscard]] core::SceneKey NextWalkableScene(core::SceneKey key);

/// Whether every scene can run from `manifest` with `data`: the manifest names each,
/// and the scenes with creatures load the sprites `data` gives them, without which they would be invisible; and the
/// cultivator walks no faster than the world map's tile size a tick, so a held step never skips a tile, and the world's
/// portal, held on the map, has neither a place of the map nor its own tile's centre in its step area.
/// Otherwise, which scene is short of what, the walk speed that is too fast, or what the portal stands on.
[[nodiscard]] std::expected<void, core::Error> CheckScenes(const core::Manifest& manifest, const core::GameData& data);

/// Whether every scene loads the sprites of the seals it raises, drawn by `seals`: the seals of its own (SceneTraits::seals),
/// the portal's when it has a portal, and every ability's when it is a combat scene (`data`'s abilities). A seal `seals`
/// has no look of is skipped, as drawing skips it. Otherwise, which scene is short of which sprite, for which seal.
[[nodiscard]] std::expected<void, core::Error> CheckSeals(
    const core::Manifest& manifest,
    const core::GameData& data,
    const core::Seals& seals
);

} // namespace game
