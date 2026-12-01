#include "game/scenes.hpp"

#include "core/assert.hpp"
#include "core/cxx23.hpp" // IWYU pragma: keep
#include "game/scenes/arena.hpp"
#include "game/scenes/cells.hpp"
#include "game/scenes/painted.hpp"
#include "game/scenes/stress.hpp"
#include "game/scenes/world.hpp"

namespace game {

namespace {

constexpr ArenaScene ARENA_INSTANCE{};
constexpr StressScene STRESS_INSTANCE{};
constexpr PaintedScene PAINTED_INSTANCE{};
constexpr CellsScene CELLS_INSTANCE{};
constexpr WorldScene WORLD_INSTANCE{};

// F2's order, each at its key's place.
constexpr auto SCENE_LIST =
    std::to_array<const Scene*>({ &ARENA_INSTANCE, &STRESS_INSTANCE, &PAINTED_INSTANCE, &CELLS_INSTANCE, &WORLD_INSTANCE });

/// Each key constant names its scene's place, and every listed scene has one.
constexpr bool KeyedAt(core::SceneKey key, const Scene* scene) {
    return std::to_underlying(key) < SCENE_LIST.size() && SCENE_LIST.at(std::to_underlying(key)) == scene;
}
static_assert(KeyedAt(ARENA_SCENE, &ARENA_INSTANCE));
static_assert(KeyedAt(STRESS_SCENE, &STRESS_INSTANCE));
static_assert(KeyedAt(PAINTED_SCENE, &PAINTED_INSTANCE));
static_assert(KeyedAt(CELLS_SCENE, &CELLS_INSTANCE));
static_assert(KeyedAt(WORLD_SCENE, &WORLD_INSTANCE));
static_assert(
    SCENE_LIST.size() == std::to_underlying(WORLD_SCENE) + 1U,
    "a listed scene without its key constant in game/scenes.hpp"
);
static_assert(SCENE_LIST.size() <= std::numeric_limits<u8>::max() + 1U, "a save stores the scene's key in one byte");

} // namespace

std::span<const Scene* const> Scenes() {
    return SCENE_LIST;
}

const Scene& SceneOf(core::SceneKey key) {
    const std::size_t index = std::to_underlying(key);
    PN_ASSERT(index < SCENE_LIST.size(), "a scene key that is no listed scene's");
    return *Scenes()[index < SCENE_LIST.size() ? index : 0];
}

std::optional<core::SceneKey> SceneNamed(std::string_view name) {
    const std::span<const Scene* const> scenes = Scenes();
    const auto found = std::ranges::find(scenes, name, [](const Scene* scene) { return scene->Traits().name; });
    if (found == scenes.end()) {
        return std::nullopt;
    }
    return core::SceneKey{ static_cast<u16>(found - scenes.begin()) };
}

std::string_view SceneName(core::SceneKey key) {
    return SceneOf(key).Traits().name;
}

core::SceneKey NextScene(core::SceneKey key) {
    return core::SceneKey{ static_cast<u16>((std::to_underlying(key) + 1U) % SCENE_LIST.size()) };
}

core::SceneKey NextWalkableScene(core::SceneKey key) {
    core::SceneKey next = NextScene(key);
    while (next != key && !SceneOf(next).Traits().portal && !SceneOf(next).Traits().portalFromMap) {
        next = NextScene(next);
    }
    return next;
}

std::expected<void, core::Error> CheckScenes(const core::Manifest& manifest, const core::GameData& data) {
    if (data.world != nullptr) {
        const core::Vec2 portal = WorldPortal(*data.world);
        for (const core::Place& place : data.world->Places()) {
            if (InStepArea(data.world->TileCentre(data.world->TileIndex(place.tile)), portal)) {
                return std::unexpected{ core::Error{ std::format(
                    "the world map's portal, held on the map, stands on the place {}: use bigger tiles", place.key
                ) } };
            }
        }
        // A walk onto the portal's tile stops on its centre, and a step through from inside the step area comes back there:
        // standing in the step area, the next held step would take the cultivator straight through again.
        const core::Vec2 centre = data.world->TileCentre(data.world->TileAt(portal));
        if (InStepArea(centre, portal)) {
            return std::unexpected{ core::Error{ std::format(
                "the world map's portal at ({}, {}) takes in its tile's centre ({}, {}), where a walk onto the tile stops: "
                "use another tile size",
                portal.x,
                portal.y,
                centre.x,
                centre.y
            ) } };
        }
    }
    // A held step longer than a tile would leave the tiles it crosses unexplored: exploring is round the foot it ends on.
    if (data.world != nullptr && data.cultivator.walkSpeed > data.world->TileSize()) {
        return std::unexpected{ core::Error{ std::format(
            "the cultivator's walk speed {} is above the world map's tile size {}: a step would skip tiles",
            data.cultivator.walkSpeed,
            data.world->TileSize()
        ) } };
    }
    for (const Scene* const entry : Scenes()) {
        const SceneTraits& traits = entry->Traits();
        const std::optional<core::SceneId> scene = manifest.SceneNamed(traits.name);
        if (!scene) {
            return std::unexpected{ core::Error{ std::format("the atlas has no scene {}: run `./dev atlas`", traits.name) } };
        }
        const std::vector<core::atlas::SpriteId>& sprites = manifest.Scene(*scene).sprites;
        if (traits.worldMap && data.world == nullptr) {
            return std::unexpected{ core::Error{ std::format(
                "the scene {} needs the world map (assets/data/world.yaml), which the game data lacks", traits.name
            ) } };
        }
        for (const core::atlas::SpriteId sprite : { data.cultivator.sprite, data.fox.sprite }) {
            if (traits.creatures && !std::ranges::contains(sprites, sprite)) {
                return std::unexpected{ core::Error{ std::format(
                    "the scene {} doesn't load {}, which the creatures data draws: add it to art/scenes.toml and run "
                    "`./dev atlas`",
                    traits.name,
                    core::atlas::SPRITE_NAMES.at(std::to_underlying(sprite))
                ) } };
            }
        }
    }
    return {};
}

namespace {

/// The first sprite `look` draws itself (its emblem, flourishes and scripts' glyphs) that `loaded` lacks, if any.
std::optional<core::atlas::SpriteId> FirstUnloaded(
    const core::SealLook& look,
    const core::Seals& seals,
    std::span<const core::atlas::SpriteId> loaded
) {
    const auto unloaded = [&](std::span<const core::atlas::SpriteId> drawn) -> std::optional<core::atlas::SpriteId> {
        const auto found = std::ranges::find_if_not(drawn, [&](core::atlas::SpriteId sprite) {
            return std::ranges::contains(loaded, sprite);
        });
        return found == drawn.end() ? std::nullopt : std::optional{ *found };
    };
    if (look.emblem) {
        const core::atlas::SpriteId emblem = look.emblem->sprite;
        if (const std::optional<core::atlas::SpriteId> missing = unloaded({ &emblem, 1 })) {
            return missing;
        }
    }
    for (const core::SealLayer& layer : look.layers) {
        for (const core::SealPart& part : layer.parts) {
            std::optional<core::atlas::SpriteId> missing;
            if (part.kind == core::SealPartKind::Flourish) {
                missing = unloaded(part.sprites);
            }
            else if (part.kind == core::SealPartKind::Script && part.glyphSet < seals.glyphSets.size()) {
                missing = unloaded(seals.glyphSets[part.glyphSet]);
            }
            if (missing) {
                return missing;
            }
        }
    }
    return std::nullopt;
}

/// A seal still to check: its look, and how a refusal words it ("the seal portal", "a satellite on layer 1 of ...").
struct SealToCheck {
    const core::SealLook* look = nullptr;
    std::string subject;
    /// How many satellites it sits in, which LoadSeals() bounds.
    u32 depth = 0;
};

/// Whether the seal `key` of `seals` and the satellites on its rings draw only sprites `loaded` has, if `seals` has a look
/// of it; else the refusal naming the first that isn't, which `subject` words as the seal drawing it.
std::expected<void, core::Error> CheckSealSprites(
    std::string_view scene,
    std::span<const core::atlas::SpriteId> loaded,
    const core::Seals& seals,
    core::SealKey key,
    std::string subject
) {
    std::vector<SealToCheck> pending;
    if (const core::SealLook* const look = seals.Find(key)) {
        pending.push_back({ .look = look, .subject = std::move(subject) });
    }
    while (!pending.empty()) {
        const SealToCheck next = std::move(pending.back());
        pending.pop_back();
        if (const std::optional<core::atlas::SpriteId> missing = FirstUnloaded(*next.look, seals, loaded)) {
            return std::unexpected{ core::Error{ std::format(
                "the scene {} doesn't load {}, which {} draws: add it to art/scenes.toml and run `./dev atlas`",
                scene,
                core::atlas::SPRITE_NAMES.at(std::to_underlying(*missing)),
                next.subject
            ) } };
        }
        if (next.depth >= core::MAX_SATELLITE_DEPTH) {
            continue;
        }
        for (const core::SealSatellite& satellite : next.look->satellites) {
            const core::SealLook* const look = seals.Find(satellite.seal);
            if (look == nullptr || satellite.layer >= next.look->layers.size()) {
                continue; // drawing skips it
            }
            pending.push_back(
                { .look = look,
                  .subject = std::format("a satellite on layer {} of {}", satellite.layer, next.subject),
                  .depth = next.depth + 1 }
            );
        }
    }
    return {};
}

} // namespace

std::expected<void, core::Error> CheckSeals(
    const core::Manifest& manifest,
    const core::GameData& data,
    const core::Seals& seals
) {
    for (const Scene* const entry : Scenes()) {
        const SceneTraits& traits = entry->Traits();
        const std::optional<core::SceneId> scene = manifest.SceneNamed(traits.name);
        if (!scene) {
            continue; // CheckScenes() refuses a manifest without it
        }
        const std::vector<core::atlas::SpriteId>& sprites = manifest.Scene(*scene).sprites;
        for (const SceneSeal& own : traits.seals) {
            if (auto checked = CheckSealSprites(traits.name, sprites, seals, own.key, std::format("the seal {}", own.name));
                !checked) {
                return checked;
            }
        }
        if (traits.portal || traits.portalFromMap) {
            if (auto checked =
                    CheckSealSprites(traits.name, sprites, seals, PORTAL_SEAL, std::format("the seal {}", PORTAL_SEAL_NAME));
                !checked) {
                return checked;
            }
        }
        if (!traits.combat) {
            continue;
        }
        for (const auto [name, ability] : std::views::zip(core::ABILITY_NAMES, data.abilities.table)) {
            if (!ability.seal) {
                continue;
            }
            if (auto checked = CheckSealSprites(
                    traits.name, sprites, seals, ability.seal->key, std::format("the seal of the ability {}", name)
                );
                !checked) {
                return checked;
            }
        }
    }
    return {};
}

} // namespace game
