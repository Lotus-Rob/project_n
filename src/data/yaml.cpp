#include "data/internal/yaml.hpp"
#include "core/cxx23.hpp" // IWYU pragma: keep
#include "core/path_text.hpp"
#include "core/tick_clock.hpp"

namespace data::internal {

std::expected<std::string, core::Error> ReadText(const std::filesystem::path& path) {
    std::ifstream input{ path, std::ios::binary };
    if (!input) {
        return std::unexpected{ core::Error{ std::format("couldn't open {}", core::PathText(path)) } };
    }
    std::string text{ std::istreambuf_iterator<char>{ input }, std::istreambuf_iterator<char>{} };
    if (input.bad()) {
        return std::unexpected{ core::Error{ std::format("couldn't read {}", core::PathText(path)) } };
    }
    return text;
}

std::expected<void, core::Error> WriteText(const std::filesystem::path& path, std::string_view text) {
    std::ofstream output{ path, std::ios::binary | std::ios::trunc };
    output.write(text.data(), static_cast<std::streamsize>(text.size()));
    output.flush();
    if (!output) {
        return std::unexpected{ core::Error{ std::format("couldn't write {}", core::PathText(path)) } };
    }
    return {};
}

core::Error ErrorOf(std::string_view what, const YAML::Exception& error) {
    if (error.mark.is_null()) {
        return { std::format("{}: {}", what, error.msg) };
    }
    return { std::format("{} line {}: {}", what, error.mark.line + 1, error.msg) };
}

namespace {

std::unexpected<core::Error> Refuse(std::string_view what, const YAML::Node& node, std::string_view why) {
    return std::unexpected{ RefusalAt(what, node, why) };
}

// The most seconds a time may be: well within a u32's ticks.
constexpr f64 MOST_SECONDS = 1'000'000.0;

} // namespace

std::string DescribeRange(const Range& range) {
    if (range.low <= ANY.low && !range.lowOpen && std::isinf(range.high)) {
        return "a finite number";
    }
    const bool bounded = std::isfinite(range.high);
    if (range.lowOpen) {
        return bounded ? std::format("a number above {} and up to {}", range.low, range.high)
                       : std::format("a number above {}", range.low);
    }
    return bounded ? std::format("a number from {} to {}", range.low, range.high)
                   : std::format("a number of {} or more", range.low);
}

std::expected<i64, core::Error> WholeNumber(
    std::string_view what,
    const YAML::Node& map,
    std::string_view name,
    const char* key,
    bool required,
    i64 limit
) {
    const YAML::Node node = map[key];
    if (!node) {
        if (required) {
            return Refuse(what, map, std::format("{} has no {}", name, key));
        }
        return 0;
    }
    f64 value = 0.0;
    try {
        value = node.as<f64>();
    }
    catch (const YAML::Exception&) {
        return Refuse(what, node, std::format("{}'s {} isn't a number", name, key));
    }
    // An f64 holds every whole number up to 2^53 exactly; `limit` is below it.
    if (!std::isfinite(value) || value < 0.0 || value != std::floor(value) || value > static_cast<f64>(limit)) {
        return Refuse(what, node, std::format("{}'s {} isn't a whole number from 0 to {}", name, key, limit));
    }
    return static_cast<i64>(value);
}

std::expected<f64, core::Error> TunedNumber(
    std::string_view what,
    const YAML::Node& map,
    std::string_view name,
    const char* key,
    f64 fallback,
    const Range& range
) {
    const YAML::Node node = map[key];
    if (!node) {
        return fallback;
    }
    f64 value = 0.0;
    try {
        value = node.as<f64>();
    }
    catch (const YAML::Exception&) {
        return Refuse(what, node, std::format("{}'s {} isn't a number", name, key));
    }
    const bool low = range.lowOpen ? value > range.low : value >= range.low;
    if (!std::isfinite(value) || !low || value > range.high) {
        return Refuse(what, node, std::format("{}'s {} isn't {}", name, key, DescribeRange(range)));
    }
    return value;
}

std::expected<f64, core::Error> RequiredNumber(
    std::string_view what,
    const YAML::Node& map,
    std::string_view name,
    const char* key,
    const Range& range
) {
    if (!map[key]) {
        return Refuse(what, map, std::format("{} has no {}", name, key));
    }
    return TunedNumber(what, map, name, key, 0.0, range);
}

std::expected<f32, core::Error> NarrowedF32(
    std::string_view what,
    const YAML::Node& map,
    std::string_view name,
    const char* key,
    f64 value,
    f64 scale,
    bool lowOpen
) {
    const f64 scaled = value * scale;
    if (std::abs(scaled) > static_cast<f64>(std::numeric_limits<f32>::max())) {
        return Refuse(what, map[key], std::format("{}'s {} is too large for an f32", name, key));
    }
    const auto narrowed = static_cast<f32>(scaled);
    // 1e-50 is above 0 in the file, but an f32 holds it as 0, and 1e-40 as a denormal.
    const bool lost = value != 0.0 ? !std::isnormal(narrowed) : lowOpen;
    if (lost) {
        return Refuse(what, map[key], std::format("{}'s {} is too small for an f32", name, key));
    }
    return narrowed;
}

std::expected<f64, core::Error> TunedNormalNumber(
    std::string_view what,
    const YAML::Node& map,
    std::string_view name,
    const char* key,
    f64 fallback,
    const Range& range
) {
    if (!map[key]) {
        return fallback;
    }
    return TunedNumber(what, map, name, key, 0.0, range).and_then([&](f64 value) -> std::expected<f64, core::Error> {
        const std::expected<f32, core::Error> narrowed = NarrowedF32(what, map, name, key, value, 1.0, range.lowOpen);
        if (!narrowed) {
            return std::unexpected{ narrowed.error() };
        }
        return value;
    });
}

std::expected<f32, core::Error> TunedF32(
    std::string_view what,
    const YAML::Node& map,
    std::string_view name,
    const char* key,
    f32 fallback,
    const Range& range,
    f64 scale
) {
    if (!map[key]) {
        return fallback;
    }
    return TunedNumber(what, map, name, key, 0.0, range).and_then([&](f64 value) {
        return NarrowedF32(what, map, name, key, value, scale, range.lowOpen);
    });
}

std::expected<f32, core::Error> RequiredF32(
    std::string_view what,
    const YAML::Node& map,
    std::string_view name,
    const char* key,
    const Range& range,
    f64 scale
) {
    if (!map[key]) {
        return Refuse(what, map, std::format("{} has no {}", name, key));
    }
    return TunedF32(what, map, name, key, 0.0F, range, scale);
}

std::expected<i64, core::Error> TunedWhole(
    std::string_view what,
    const YAML::Node& map,
    std::string_view name,
    const char* key,
    i64 fallback,
    i64 limit
) {
    if (!map[key]) {
        return fallback;
    }
    return WholeNumber(what, map, name, key, false, limit);
}

std::expected<u32, core::Error> TunedTicks(
    std::string_view what,
    const YAML::Node& map,
    std::string_view name,
    const char* key,
    u32 fallback,
    u32 least
) {
    if (!map[key]) {
        return fallback;
    }
    return TunedNormalNumber(what, map, name, key, 0.0, { .low = 0.0, .lowOpen = false, .high = MOST_SECONDS })
        .and_then([&](f64 seconds) -> std::expected<u32, core::Error> {
            const u32 ticks =
                seconds > 0.0 ? static_cast<u32>(std::max(1.0, std::round(seconds * static_cast<f64>(core::TICKS_PER_SECOND))))
                              : 0U;
            if (ticks < least) {
                return Refuse(
                    what, map[key], std::format("{}'s {} is under {} tick{}", name, key, least, least == 1 ? "" : "s")
                );
            }
            return ticks;
        });
}

std::expected<u32, core::Error> RequiredTicks(
    std::string_view what,
    const YAML::Node& map,
    std::string_view name,
    const char* key,
    u32 least
) {
    if (!map[key]) {
        return Refuse(what, map, std::format("{} has no {}", name, key));
    }
    return TunedTicks(what, map, name, key, 0, least);
}

core::Error RefusalAt(std::string_view what, const YAML::Node& node, std::string_view why) {
    return { std::format("{} line {}: {}", what, node.Mark().line + 1, why) };
}

std::expected<core::atlas::SpriteId, core::Error> ReadSprite(
    std::string_view what,
    const YAML::Node& node,
    std::string_view owner,
    const core::Manifest& manifest
) {
    const std::string name = node.IsScalar() ? node.Scalar() : std::string{};
    const std::optional<core::atlas::SpriteId> sprite = core::SpriteNamed(name);
    if (!sprite || std::to_underlying(*sprite) >= manifest.sprites.size()) {
        return std::unexpected{
            RefusalAt(what, node, std::format("{} names the sprite \"{}\", which isn't in the atlas", owner, name))
        };
    }
    return *sprite;
}

std::optional<core::UiColour> PaletteColour(std::string_view name) {
    for (std::size_t colour = 0; colour < core::UI_COLOURS; ++colour) {
        const core::UiColourInfo& info = core::UI_COLOUR_INFO.at(colour);
        const std::string_view area = core::COLOUR_AREA_INFO.at(std::to_underlying(info.area)).key;
        if (name.size() == area.size() + 1 + info.key.size() && name.starts_with(area) && name[area.size()] == '.' &&
            name.ends_with(info.key)) {
            return static_cast<core::UiColour>(colour);
        }
    }
    return std::nullopt;
}

std::expected<core::UiColour, core::Error> ReadPalette(std::string_view what, const YAML::Node& node, std::string_view owner) {
    const std::string name = node.IsScalar() ? node.Scalar() : std::string{};
    if (const std::optional<core::UiColour> colour = PaletteColour(name)) {
        return *colour;
    }
    return std::unexpected{
        RefusalAt(what, node, std::format("{} has the colour \"{}\", which isn't a palette colour (area.key)", owner, name))
    };
}

std::expected<core::GlowColour, core::Error> ReadGlowColour(
    std::string_view what,
    const YAML::Node& node,
    std::string_view owner
) {
    if (node.IsScalar() && node.Scalar() == "element") {
        return core::GlowColour{ .element = true };
    }
    return ReadPalette(what, node, owner).transform([](core::UiColour colour) {
        return core::GlowColour{ .element = false, .colour = colour };
    });
}

void NoteUnknownKeys(
    std::string_view what,
    const YAML::Node& map,
    std::string_view owner,
    std::string_view kind,
    std::initializer_list<std::string_view> known,
    std::vector<std::string>* warnings
) {
    if (warnings == nullptr || !map.IsMap()) {
        return;
    }
    for (const auto& entry : map) {
        const auto key = entry.first.as<std::string>();
        if (std::ranges::contains(known, std::string_view{ key })) {
            continue;
        }
        // An alias repeats a map under other owners, so the place is the line and the key, not the whole text.
        const std::string prefix = std::format("{} line {}: ", what, entry.first.Mark().line + 1);
        const std::string ignored = std::format(" {} {}; it is ignored", kind, key);
        const bool seen = std::ranges::any_of(*warnings, [&](const std::string& warning) {
            return warning.starts_with(prefix) && warning.ends_with(ignored);
        });
        if (seen) {
            continue;
        }
        if (warnings->size() >= MOST_WARNINGS) {
            // The summary is added once, even when other warnings took the vector past the cap before it.
            const std::string summary = std::format("{}: more unknown keys; only the first {} are listed", what, MOST_WARNINGS);
            if (!std::ranges::contains(*warnings, summary)) {
                warnings->push_back(summary);
            }
            return;
        }
        const std::string where =
            owner.empty() ? std::format("there is no {} {}", kind, key) : std::format("{} has no {} {}", owner, kind, key);
        warnings->push_back(std::format("{}{}; it is ignored", prefix, where));
    }
}

} // namespace data::internal
