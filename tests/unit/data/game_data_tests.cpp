#include "core/cxx23.hpp" // IWYU pragma: keep
#include "data/game_data.hpp"

#include <doctest/doctest.h>

namespace {

constexpr std::string_view ABILITIES = "qi: { max: 100, start: 50 }\n";

constexpr std::string_view CREATURES = R"(cultivator:
  sprite: cultivator
  health: 1000
  walk_speed: 4.0
fox:
  sprite: fox
  health: 1200
  walk_speed: 0.5
  orbit: { radius: 300.0, wobble: 40.0, speed: -0.006 }
)";

// CREATURES with `from` replaced by `to`.
std::string With(std::string_view from, std::string_view replacement) {
    std::string text{ CREATURES };
    const std::size_t where = text.find(from);
    REQUIRE(where != std::string::npos);
    return text.replace(where, from.size(), replacement);
}

core::Error ErrorFor(const std::string& creatures) {
    const std::expected<core::GameData, core::Error> data = data::ParseGameData(creatures, ABILITIES);
    REQUIRE_FALSE(data.has_value());
    return data.error();
}

TEST_CASE("an unknown key in the creatures is reported with its line, and the rest still parse") {
    std::vector<std::string> warnings;
    const std::expected<core::GameData, core::Error> data =
        data::ParseGameData(With("walk_speed: 0.5", "walk_speed: 0.5\n  walk_sped: 9.0"), ABILITIES, &warnings);
    REQUIRE(data.has_value());
    REQUIRE(warnings.size() == 1);
    CHECK(warnings[0] == "creatures line 9: fox has no key walk_sped; it is ignored");
}

TEST_CASE("creatures that use only known keys report nothing") {
    std::vector<std::string> warnings;
    const std::expected<core::GameData, core::Error> data = data::ParseGameData(CREATURES, ABILITIES, &warnings);
    REQUIRE(data.has_value());
    CHECK(warnings.empty());
}

// What CREATURES holds.
constexpr core::CreatureData PARSED_CULTIVATOR{ .sprite = core::atlas::SpriteId::Cultivator,
                                                .health = 1000,
                                                .walkSpeed = 4.0F };
constexpr core::CreatureData PARSED_FOX{ .sprite = core::atlas::SpriteId::Fox,
                                         .health = 1200,
                                         .walkSpeed = 0.5F,
                                         .orbitRadius = 300.0F,
                                         .orbitWobble = 40.0F,
                                         .orbitSpeed = -0.006F };

TEST_CASE("the creatures parse") {
    const std::expected<core::GameData, core::Error> data = data::ParseGameData(CREATURES, ABILITIES);
    REQUIRE(data.has_value());
    CHECK(data->cultivator.sprite == PARSED_CULTIVATOR.sprite);
    CHECK(data->cultivator.walkSpeed == PARSED_CULTIVATOR.walkSpeed);
    CHECK(data->cultivator.orbitRadius == PARSED_CULTIVATOR.orbitRadius);
    CHECK(data->fox.sprite == PARSED_FOX.sprite);
    CHECK(data->fox.walkSpeed == PARSED_FOX.walkSpeed);
    CHECK(data->fox.orbitRadius == PARSED_FOX.orbitRadius);
    CHECK(data->fox.orbitWobble == PARSED_FOX.orbitWobble);
    CHECK(data->fox.orbitSpeed == PARSED_FOX.orbitSpeed);
    CHECK_FALSE(data->fox.orbitsPlayer); // around the start unless it says otherwise
}

TEST_CASE("an orbit goes around the player when it says so") {
    const std::expected<core::GameData, core::Error> data =
        data::ParseGameData(With("speed: -0.006 }", "speed: -0.006, around: player }"), ABILITIES);
    REQUIRE(data.has_value());
    CHECK(data->fox.orbitsPlayer);
}

TEST_CASE("game data that differs hashes differently") {
    const std::expected<core::GameData, core::Error> data = data::ParseGameData(CREATURES, ABILITIES);
    const std::expected<core::GameData, core::Error> again = data::ParseGameData(CREATURES, ABILITIES);
    const std::expected<core::GameData, core::Error> faster =
        data::ParseGameData(With("walk_speed: 4.0", "walk_speed: 5.0"), ABILITIES);
    REQUIRE(data.has_value());
    REQUIRE(again.has_value());
    REQUIRE(faster.has_value());
    CHECK(data->Hash() == again->Hash());
    CHECK(data->Hash() != faster->Hash());
}

TEST_CASE("game data hashes differently when an ability's seal changes its name") {
    constexpr std::string_view SEALED = R"(qi: { max: 100, start: 50 }
abilities:
  flying_swords: { slot: special, cooldown: 6, swords: { count: 1, waves: 1, ring_step: 0, scatter: 0, angle_jitter: 0,
                   stagger: 0, wave_gap: 0, out: 0, hold: 0, depart_jitter: 0, flight: 1, sweep_jitter: 0, fade: 0 },
                   seal: { name: sword_formation, size: 420 } }
)";
    constexpr std::string_view NAME = "sword_formation";
    const std::string renamed = std::string{ SEALED }.replace(SEALED.find(NAME), NAME.size(), "other_formation");
    const std::expected<core::GameData, core::Error> data = data::ParseGameData(CREATURES, SEALED);
    const std::expected<core::GameData, core::Error> other = data::ParseGameData(CREATURES, renamed);
    REQUIRE(data.has_value());
    REQUIRE(other.has_value());
    CHECK(data->Hash() != other->Hash());
}

TEST_CASE("game data with a seal on the fire bolt is refused") {
    // A data reload parses through ParseGameData, so it refuses this too.
    constexpr std::string_view SEALED_BOLT = R"(qi: { max: 100, start: 50 }
abilities:
  fire_bolt: { slot: generator, cooldown: 0.25, damage: 140, radius: 120, speed: 1500,
               seal: { name: sword_formation, size: 420 } }
)";
    const std::expected<core::GameData, core::Error> data = data::ParseGameData(CREATURES, SEALED_BOLT);
    REQUIRE_FALSE(data.has_value());
    CHECK(data.error().message.contains("abilities line 4"));
    CHECK(data.error().message.contains("fire_bolt has the key seal, which a fire_bolt never uses"));
}

// A change to CREATURES that breaks it, and what the error must say.
struct Broken {
    std::string_view from;
    std::string_view replacement;
    std::string_view says;
};

TEST_CASE("malformed creatures are errors naming the line") {
    constexpr std::array<Broken, 12> CASES{ {
        Broken{ .from = "walk_speed: 4.0", .replacement = "walk_speed: [4.0", .says = "line" },
        Broken{ .from = "  walk_speed: 4.0\n", .replacement = "", .says = "creatures line 2: cultivator has no walk_speed" },
        Broken{ .from = "walk_speed: 0.5", .replacement = "walk_speed: fast", .says = "line 8" },
        Broken{ .from = "walk_speed: 0.5",
                .replacement = "walk_speed: .inf",
                .says = "line 8: fox's walk_speed isn't a number from 0 to 64" },
        Broken{ .from = "sprite: fox",
                .replacement = "sprite: dragon",
                .says = "creatures line 6: fox's sprite dragon isn't in the atlas" },
        Broken{ .from = "radius: 300.0, ", .replacement = "", .says = "fox's orbit has no radius" },
        Broken{ .from = "  health: 1200\n", .replacement = "", .says = "fox has no health" },
        Broken{ .from = "health: 1000", .replacement = "health: -5", .says = "cultivator's health isn't a whole number" },
        Broken{ .from = "health: 1200", .replacement = "health: 12.5", .says = "fox's health isn't a whole number" },
        Broken{ .from = "health: 1200", .replacement = "health: 0", .says = "creatures line 7: fox's health is below 1" },
        Broken{ .from = "fox:", .replacement = "wolf:", .says = "no creature fox" },
        Broken{ .from = "speed: -0.006 }",
                .replacement = "speed: -0.006, around: moon }",
                .says = "line 9: fox's orbit goes around moon, not the player or the start" },
    } };
    for (const Broken& broken : CASES) {
        CAPTURE(broken.says);
        const core::Error error = ErrorFor(With(broken.from, broken.replacement));
        CHECK(error.message.contains(broken.says));
    }
    const core::Error notAMap = ErrorFor("- cultivator\n");
    CHECK(notAMap.message.contains("not a map"));
}

TEST_CASE("a creature's sight is read, absent is 0, and a negative one refused") {
    const std::expected<core::GameData, core::Error> none = data::ParseGameData(CREATURES, ABILITIES);
    REQUIRE(none.has_value());
    CHECK(none->cultivator.sight == 0);
    const std::expected<core::GameData, core::Error> seen =
        data::ParseGameData(With("walk_speed: 4.0", "walk_speed: 4.0\n  sight: 3"), ABILITIES);
    REQUIRE(seen.has_value());
    CHECK(seen->cultivator.sight == 3);
    CHECK(seen->fox.sight == 0);
    CHECK(seen->Hash() != none->Hash());
    const std::expected<core::GameData, core::Error> widest =
        data::ParseGameData(With("walk_speed: 4.0", "walk_speed: 4.0\n  sight: 64"), ABILITIES);
    REQUIRE(widest.has_value());
    CHECK(widest->cultivator.sight == 64);
    CHECK(ErrorFor(With("walk_speed: 4.0", "walk_speed: 4.0\n  sight: -1")).message.contains("cultivator's sight"));
    CHECK(ErrorFor(With("walk_speed: 4.0", "walk_speed: 4.0\n  sight: 65")).message.contains("cultivator's sight"));
    CHECK(ErrorFor(With("walk_speed: 4.0", "walk_speed: 4.0\n  sight: 2.5")).message.contains("cultivator's sight"));
}

TEST_CASE("a creature's walk speed is 0 or at least the slowest walk") {
    const std::expected<core::GameData, core::Error> standing =
        data::ParseGameData(With("walk_speed: 4.0", "walk_speed: 0.0"), ABILITIES);
    REQUIRE(standing.has_value());
    CHECK(standing->cultivator.walkSpeed == 0.0F);
    const std::expected<core::GameData, core::Error> slowest =
        data::ParseGameData(With("walk_speed: 4.0", "walk_speed: 0.01"), ABILITIES);
    REQUIRE(slowest.has_value());
    CHECK(slowest->cultivator.walkSpeed == 0.01F);
    CHECK(
        ErrorFor(With("walk_speed: 4.0", "walk_speed: 0.0099")).message ==
        "creatures line 4: cultivator's walk_speed is neither 0 nor at least 0.01"
    );
    CHECK(
        ErrorFor(With("walk_speed: 0.5", "walk_speed: -0.5")).message ==
        "creatures line 8: fox's walk_speed isn't a number from 0 to 64"
    );
}

TEST_CASE("a walk_speed above the most is refused") {
    CHECK(
        ErrorFor(With("walk_speed: 4.0", "walk_speed: 64.5")).message ==
        "creatures line 4: cultivator's walk_speed isn't a number from 0 to 64"
    );
}

TEST_CASE("the most walk_speed loads") {
    const std::expected<core::GameData, core::Error> fastest =
        data::ParseGameData(With("walk_speed: 4.0", "walk_speed: 64"), ABILITIES);
    REQUIRE(fastest.has_value());
    CHECK(fastest->cultivator.walkSpeed == core::MAX_WALK_SPEED);
}

TEST_CASE("a walk_speed far beyond the most is refused by the range, not by the f32 narrowing") {
    CHECK(
        ErrorFor(With("walk_speed: 4.0", "walk_speed: 1e300")).message ==
        "creatures line 4: cultivator's walk_speed isn't a number from 0 to 64"
    );
}

TEST_CASE("an orbit's negative radius or wobble is refused") {
    CHECK(
        ErrorFor(With("radius: 300.0", "radius: -1")).message ==
        "creatures line 9: fox's orbit's radius isn't a number of 0 or more"
    );
    CHECK(
        ErrorFor(With("wobble: 40.0", "wobble: -1")).message ==
        "creatures line 9: fox's orbit's wobble isn't a number of 0 or more"
    );
}

TEST_CASE("an orbit's speed may be any finite number, however fast the other way, but not infinite or NaN") {
    const std::expected<core::GameData, core::Error> backwards =
        data::ParseGameData(With("speed: -0.006", "speed: -3.5"), ABILITIES);
    REQUIRE(backwards.has_value());
    CHECK(backwards->fox.orbitSpeed == -3.5F);
    CHECK(
        ErrorFor(With("speed: -0.006", "speed: .inf")).message == "creatures line 9: fox's orbit's speed isn't a finite number"
    );
    CHECK(
        ErrorFor(With("speed: -0.006", "speed: .nan")).message == "creatures line 9: fox's orbit's speed isn't a finite number"
    );
}

TEST_CASE("a missing data folder is an error") {
    const std::expected<core::GameData, core::Error> data =
        data::LoadGameData(std::filesystem::temp_directory_path() / "project_n_no_such_data_folder");
    CHECK_FALSE(data.has_value());
}

} // namespace
