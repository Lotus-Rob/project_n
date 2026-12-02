#pragma once

/// @file
/// Legs and visits for tests whose ticks fit a leg's 32 bits: core::MakeTileLeg() and core::Visit() that REQUIRE what
/// they make.

#include "core/journey.hpp"
#include "core/stable_id.hpp"
#include "core/types.hpp"
#include "core/vec2.hpp"
#include "core/world_map.hpp"

#include <doctest/doctest.h>

#include <optional>
#include <span>
#include <utility>

namespace test {

/// core::MakeTileLeg() of these; REQUIREs a leg.
[[nodiscard]] inline core::Leg MadeTileLeg(
    const core::WorldMap& map,
    core::ProfileIndex profile,
    i64 startTick,
    core::Vec2 origin,
    std::span<const u32> tiles
) {
    std::optional<core::Leg> leg = core::MakeTileLeg(map, profile, startTick, origin, tiles);
    REQUIRE(leg.has_value());
    return std::move(leg).value_or(core::Leg{});
}

/// core::Visit() of these; REQUIREs a journey.
[[nodiscard]] inline core::Journey MadeVisit(
    const core::WorldMap& map,
    std::span<const u32> out,
    core::ProfileIndex profile,
    core::StableId member,
    u16 home,
    u16 destination,
    i64 departTick,
    u32 stayDays,
    u32 seed
) {
    std::optional<core::Journey> visit = core::Visit(map, out, profile, member, home, destination, departTick, stayDays, seed);
    REQUIRE(visit.has_value());
    return std::move(visit).value_or(core::Journey{});
}

} // namespace test
