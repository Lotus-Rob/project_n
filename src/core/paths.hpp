#pragma once

/// @file
/// @ingroup core
/// Routes over the world map: a distance map gives, from every tile, what walking to one goal costs
/// by a movement profile; a route follows it down, or A* finds one tile to tile. Cost is whole numbers with fixed
/// tie-breaks (the lower tile index, after the shortest route's nearness to its straight line), so every route is the
/// same on every machine.

#include "core/types.hpp"
#include "core/world_map.hpp"

#include <limits>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

namespace core {

/// The cheapest cost of entering any tile by `profile`: every tile's cost is one of its kinds' or features' costs, or a
/// cap of the terrain's by one, so none is lower. 0 when nothing is passable.
[[nodiscard]] u32 CheapestEntry(const MovementProfile& profile);

/// The cost of crossing `dColumn` by `dRow` tiles at best, with `cheapest` the least a step may cost: straight steps for
/// the difference, diagonals (seven fifths, rounded down as StepCost does) for the rest. It never exceeds a route's cost.
[[nodiscard]] u64 StepEstimate(u32 cheapest, i64 dColumn, i64 dRow);

/// The cost of a tile that can't reach the goal.
inline constexpr u32 UNREACHABLE = std::numeric_limits<u32>::max();

/// What walking from each tile to one goal costs by one profile. It searches backwards from the goal, relaxing a
/// neighbour n by StepCost(n, current): the cost of stepping from n into current, which differs from the way back
/// (entering costs differ each way).
class DistanceMap {
public:
    /// The costs to `goal` by `profile`; a goal no step can enter has only itself (cost 0) reaching it.
    [[nodiscard]] static DistanceMap Build(const WorldMap& map, u32 goal, ProfileIndex profile);

    /// What walking from `tile` to the goal costs, or UNREACHABLE.
    [[nodiscard]] u32 CostFrom(u32 tile) const {
        return m_cost.at(tile);
    }
    /// The goal's tile.
    [[nodiscard]] u32 Goal() const {
        return m_goal;
    }
    /// The profile the costs are by.
    [[nodiscard]] ProfileIndex Profile() const {
        return m_profile;
    }

private:
    DistanceMap(std::vector<u32> cost, u32 goal, ProfileIndex profile)
      : m_cost{ std::move(cost) }
      , m_goal{ goal }
      , m_profile{ profile } {
    }

    std::vector<u32> m_cost;
    u32 m_goal;
    ProfileIndex m_profile;
};

/// The tiles from `from` down `distances` to its goal, both included: from each tile it steps to the neighbour n with
/// StepCost(tile, n) + CostFrom(n) == CostFrom(tile), the lowest tile index on a tie. `{from}` when `from` is the goal;
/// empty when the goal is unreachable from it. It always ends on the goal: a descent that doesn't gives an empty route.
[[nodiscard]] std::vector<u32> RouteDown(const WorldMap& map, const DistanceMap& distances, u32 from);

/// The cheapest route from `from` to `target` by `profile` (A*, ties by lower tile index), with RouteDown's contract: its
/// steps cost what the distance map to `target` says. Empty when `target` is impassable or unreachable, or when the
/// cheapest route would cost UNREACHABLE or more, as costs are counted in 32 bits (no map the game makes holds one).
/// The game's travellers route through Paths (distance maps and RouteDown) and the player's click through
/// FindShortestRoute; this gives the same cheapest routes for one pair of tiles without building a map, for tests and
/// tools.
[[nodiscard]] std::vector<u32> FindRoute(const WorldMap& map, ProfileIndex profile, u32 from, u32 target);

/// The shortest route from `from` to `target` over the tiles `WALKING` can step onto: every step costs its length (a
/// diagonal DIAGONAL_NUMERATOR / DIAGONAL_DENOMINATOR of a straight one) whatever the ground, so roads and terrain
/// don't bend it. A* with FindRoute's neighbour and corner rules. Of the many routes equally short on an eight-way grid it
/// takes the one keeping closest to the straight line from `from`'s tile to `target`'s: the least sum, over the tiles it
/// enters, of each one's distance off that line (in whole numbers), then the lower tile index; so it walks a staircase
/// along the line rather than all its straight steps and then all its diagonals. An `avoid` tile other than `from` and
/// `target` counts as impassable: the route neither steps onto it nor cuts a diagonal past its corner. `{from}` when `from`
/// is `target`, empty when `target` is impassable or unreachable.
[[nodiscard]] std::vector<u32> FindShortestRoute(
    const WorldMap& map,
    u32 from,
    u32 target,
    std::optional<u32> avoid = std::nullopt
);

/// FindShortestRoute() round `avoid`, or over it when no other way leads to `target`: the route avoiding it when there is
/// one, else the route FindShortestRoute() takes without avoiding anything. The search over it runs only when the avoided
/// tile turned the first back, so a target out of reach either way costs one search.
[[nodiscard]] std::vector<u32> FindShortestRouteAround(const WorldMap& map, u32 from, u32 target, u32 avoid);

/// The distance maps to the map's cities, each built on first use and kept. Not thread-safe: Warm before any parallel
/// reads.
class Paths {
public:
    /// Routes over `map`.
    explicit Paths(std::shared_ptr<const WorldMap> map);

    /// The distance map to the city with place index `city` by `profile`, built on first use; `city` must be a city.
    [[nodiscard]] const DistanceMap& To(u16 city, ProfileIndex profile);
    /// Builds every city's map by `profile`.
    void Warm(ProfileIndex profile);

private:
    std::shared_ptr<const WorldMap> m_map;
    // One slot per (profile, place); slots never move, so a returned reference stays valid.
    std::vector<std::vector<std::optional<DistanceMap>>> m_maps;
};

} // namespace core
