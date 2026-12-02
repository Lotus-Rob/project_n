#include "game/npcs.hpp"

#include "core/assert.hpp"
#include "core/cxx23.hpp" // IWYU pragma: keep
#include "core/log.hpp"
#include "core/profile.hpp"
#include "core/random.hpp"
#include "core/schedule.hpp"
#include "game/components.hpp"
#include "game/random_purposes.hpp"
#include "game/travel.hpp"

namespace game {

namespace {

constexpr f32 WALK_SPEED = 1.5F;  // world units per tick
constexpr f32 WANDER_SPAN = 0.8F; // of a cell: active NPCs pick points this far across their cell
constexpr f32 JITTER = 0.1F;      // how much chance weighs against need in a choice
constexpr f32 MONTHLY_FATIGUE = 0.1F;
constexpr f32 MONTHLY_LONELINESS = 0.1F;
constexpr f32 CULTIVATION_FATIGUE = 0.3F;
constexpr f32 CULTIVATION_DRIVE = 0.6F;
constexpr f32 COMPANY_FROM_MEETING = 0.2F;
constexpr f32 HALF = 0.5F;

f32 Unit(u64 random) {
    return static_cast<f32>(core::ToUnit(random));
}

/// The starting power's bands: each is a share of 100 draws and a range [low, high).
struct PowerBand {
    u32 share;
    f64 low;
    f64 high;
};
constexpr u32 POWER_DRAWS = 100;
constexpr std::array<PowerBand, 3> POWER_BANDS{ {
    { .share = 80, .low = 0.0, .high = 5.0 },
    { .share = 18, .low = 5.0, .high = 50.0 },
    { .share = 2, .low = 50.0, .high = 500.0 },
} };
constexpr u32 BAND_SHARES = std::accumulate(POWER_BANDS.begin(), POWER_BANDS.end(), 0U, [](u32 sum, const PowerBand& band) {
    return sum + band.share;
});
static_assert(BAND_SHARES == POWER_DRAWS, "the bands' shares cover every draw");

f32 Clamped(f32 need) {
    return std::clamp(need, 0.0F, 1.0F);
}

struct Month {
    u64 seed = 0;
    u64 stateCounter = 0;
    std::span<const std::pair<u32, core::StableId>> byCell; // every world NPC by (cell, stable ID)
};

/// One NPC's month: it scores its actions, takes the best and changes itself; a meeting it starts goes into `met` as
/// (met, by).
void LiveMonth(
    Npc& person,
    Needs& want,
    core::StableId self,
    const Month& month,
    std::vector<std::pair<core::StableId, core::StableId>>& met
) {
    const u64 key = std::to_underlying(self);
    const auto chance = [&](Action action) {
        return JITTER * Unit(core::Random(month.seed, month.stateCounter, key, PURPOSE_CHOICE, std::to_underlying(action)));
    };
    const std::array<std::pair<f32, Action>, 3> scores{ {
        { want.rest + chance(Action::Rest), Action::Rest },
        { (CULTIVATION_DRIVE * (1.0F - want.rest)) + chance(Action::Cultivate), Action::Cultivate },
        { want.company + chance(Action::Socialise), Action::Socialise },
    } };
    person.action = std::ranges::max(scores, {}, &std::pair<f32, Action>::first).second;

    if (person.action == Action::Socialise) {
        // Everyone else in its cell: the cell's range of month.byCell without itself.
        const auto [first, last] =
            std::ranges::equal_range(month.byCell, person.cell, {}, &std::pair<u32, core::StableId>::first);
        const auto others = static_cast<u32>(last - first) - 1;
        if (others == 0) {
            person.action = Action::Rest;
        }
        else {
            auto partner = first + core::ToBelow(core::Random(month.seed, month.stateCounter, key, PURPOSE_PARTNER, 0), others);
            if (partner->second >= self) {
                ++partner; // skips itself: the range is sorted by stable ID within the cell
            }
            met.emplace_back(partner->second, self);
            want.company = 0.0F;
        }
    }
    if (person.action == Action::Rest) {
        want.rest = 0.0F;
    }
    if (person.action == Action::Cultivate) {
        person.power += 1.0F;
        want.rest += CULTIVATION_FATIGUE;
    }
    want.rest = Clamped(want.rest + MONTHLY_FATIGUE);
    want.company = Clamped(want.company + MONTHLY_LONELINESS);
}

} // namespace

f32 StartingPower(u64 seed, core::StableId identity) {
    const u64 key = std::to_underlying(identity);
    u32 pick = core::ToBelow(core::Random(seed, 0, key, PURPOSE_STARTING_POWER, 0), POWER_DRAWS);
    for (const PowerBand& band : POWER_BANDS) {
        if (pick < band.share) {
            const f64 unit = core::ToUnit(core::Random(seed, 0, key, PURPOSE_STARTING_POWER, 1));
            const f32 power = static_cast<f32>(band.low + ((band.high - band.low) * unit));
            return std::min(power, std::nextafter(static_cast<f32>(band.high), 0.0F)); // rounding never reaches the top
        }
        pick -= band.share;
    }
    return 0.0F; // not reached: the shares cover every draw
}

core::Vec2 CellCentre(u32 cell) {
    const u32 column = cell % MAP_COLUMNS;
    const u32 row = cell / MAP_COLUMNS;
    return {
        .x = (static_cast<f32>(column) + HALF) * CELL_SIZE,
        .y = (static_cast<f32>(row) + HALF) * CELL_SIZE,
    };
}

u32 CellAt(core::Vec2 point) {
    // fmin and fmax rather than clamp, which passes a NaN on to a conversion it overflows; fmin takes the last for one.
    const auto column = static_cast<u32>(std::fmax(std::fmin(point.x / CELL_SIZE, static_cast<f32>(MAP_COLUMNS - 1)), 0.0F));
    // In f64, which holds LAST_CELL_ROW exactly: a far point's row must not overflow the conversion to u32.
    const auto row =
        static_cast<u32>(std::fmax(std::fmin(static_cast<f64>(point.y / CELL_SIZE), static_cast<f64>(LAST_CELL_ROW)), 0.0));
    return (row * MAP_COLUMNS) + column;
}

core::Rect WanderArea(u32 cell) {
    const core::Vec2 centre = CellCentre(cell);
    const f32 reach = WANDER_SPAN * CELL_SIZE * HALF;
    return { .min = { .x = centre.x - reach, .y = centre.y - reach }, .max = { .x = centre.x + reach, .y = centre.y + reach } };
}

std::span<const Relationship> Relationships::Of(core::StableId holder) const {
    const auto [first, last] = std::ranges::equal_range(m_edges, holder, {}, &Relationship::holder);
    return std::span{ m_edges }.subspan(
        static_cast<std::size_t>(first - m_edges.begin()), static_cast<std::size_t>(last - first)
    );
}

void Relationships::Merge(std::span<const std::pair<core::StableId, core::StableId>> changes, u64 month) {
    m_merged.clear();
    auto edge = m_edges.begin();
    for (const auto& [holder, subject] : changes) {
        const auto key = [](const Relationship& relationship) {
            return std::pair{ relationship.holder, relationship.subject };
        };
        while (edge != m_edges.end() && key(*edge) < std::pair{ holder, subject }) {
            m_merged.push_back(*edge++);
        }
        if (m_merged.empty() || key(m_merged.back()) != std::pair{ holder, subject }) {
            m_merged.push_back(
                edge != m_edges.end() && key(*edge) == std::pair{ holder, subject }
                    ? *edge++
                    : Relationship{ .holder = holder, .subject = subject }
            );
        }
        m_merged.back().opinion += 1.0F;
        m_merged.back().lastMet = month;
    }
    m_merged.insert(m_merged.end(), edge, m_edges.end());
    std::swap(m_edges, m_merged);
}

bool IsMet(const core::State& state, core::StableId npc) {
    const std::optional<core::DomainIndex> domain = state.DomainOf(npc);
    return domain && state[*domain].Entities().all_of<Met>(state[*domain].Find(npc));
}

void Relationships::Trim(const core::State& state, RelationshipLimits limits) {
    PN_ASSERT(limits.keptOnceMet >= limits.kept, "a met NPC keeps fewer relationships than one never met");
    m_merged.clear();
    /// Whether `lhs` is kept before `rhs`: met latest, then the stronger tie, then the lower ID.
    const auto better = [](const Relationship& lhs, const Relationship& rhs) {
        return std::tie(rhs.lastMet, rhs.opinion, lhs.subject) < std::tie(lhs.lastMet, lhs.opinion, rhs.subject);
    };
    auto first = m_edges.begin();
    while (first != m_edges.end()) {
        const auto last =
            std::find_if(first, m_edges.end(), [&](const Relationship& edge) { return edge.holder != first->holder; });
        const auto length = static_cast<std::size_t>(last - first);
        if (length <= limits.kept) {
            m_merged.insert(m_merged.end(), first, last);
        }
        else {
            const std::size_t keep = std::min(length, IsMet(state, first->holder) ? limits.keptOnceMet : limits.kept);
            const auto out = m_merged.size();
            m_merged.insert(m_merged.end(), first, last);
            const auto begin = m_merged.begin() + static_cast<std::ptrdiff_t>(out);
            std::ranges::nth_element(begin, begin + static_cast<std::ptrdiff_t>(keep), m_merged.end(), better);
            m_merged.erase(begin + static_cast<std::ptrdiff_t>(keep), m_merged.end());
            std::ranges::sort(begin, m_merged.end(), {}, &Relationship::subject);
        }
        first = last;
    }
    std::swap(m_edges, m_merged);
}

void Relationships::Forget(core::StableId npc) {
    std::erase_if(m_edges, [npc](const Relationship& edge) { return edge.holder == npc || edge.subject == npc; });
}

void Relationships::Load(core::Reader& archive, u64 months) {
    constexpr std::size_t EDGE_BYTES = (2 * sizeof(core::StableId)) + sizeof(f32) + sizeof(u64);
    u64 count = 0;
    archive(count);
    if (count > archive.Remaining() / EDGE_BYTES) {
        archive.Fail();
    }
    std::vector<Relationship> edges;
    edges.reserve(archive.Failed() ? 0 : static_cast<std::size_t>(count));
    for (u64 i = 0; i < count && !archive.Failed(); ++i) {
        Relationship edge;
        archive(edge);
        const bool ordered =
            edges.empty() || std::pair{ edges.back().holder, edges.back().subject } < std::pair{ edge.holder, edge.subject };
        if (!ordered || edge.holder == edge.subject || !std::isfinite(edge.opinion) || edge.lastMet > months) {
            archive.Fail();
        }
        edges.push_back(edge);
    }
    if (!archive.Failed()) {
        m_edges = std::move(edges);
    }
}

bool Relationships::Within(const core::State& state) const {
    return std::ranges::all_of(m_edges, [&state](const Relationship& edge) {
        const auto isNpcId = [&state](core::StableId npc) {
            return std::to_underlying(npc) < core::SCENE_ID_BASE && state.DomainOf(npc).has_value();
        };
        return isNpcId(edge.holder) && isNpcId(edge.subject);
    });
}

core::StableId SpawnNpc(core::State& state, u32 cell, u16 home, f32 power) {
    const auto [stableId, entity] = state.Create(WORLD, core::IdRange::World);
    state[WORLD].Entities().emplace<Npc>(entity, cell, home, Action::Rest, power);
    state[WORLD].Entities().emplace<Needs>(entity);
    return stableId;
}

core::StableId SpawnGroup(core::State& state, u32 cell, u32 members) {
    const auto [stableId, entity] = state.Create(WORLD, core::IdRange::World);
    state[WORLD].Entities().emplace<Group>(entity, cell, members);
    return stableId;
}

void Activate(core::State& state, core::StableId npc) {
    state.Move(npc, ACTIVE, [](const core::Registry& from, core::Entity old, core::Registry& into, core::Entity moved) {
        const Npc& person = into.emplace<Npc>(moved, from.get<Npc>(old));
        PN_ASSERT(person.home == NO_HOME, "an NPC activated in a scene with the world map, whose cell isn't a grid cell");
        into.emplace<Needs>(moved, from.get<Needs>(old));
        if (from.all_of<Met>(old)) {
            into.emplace<Met>(moved);
        }
        const core::Vec2 foot = CellCentre(person.cell);
        into.emplace<Body>(moved, foot, foot);
        into.emplace<Look>(moved, Look{ .sprite = core::atlas::SpriteId::Villager, .shadow = true });
        into.emplace<Wander>(moved, foot);
    });
}

void Deactivate(core::State& state, core::StableId npc) {
    state.Move(npc, WORLD, [](const core::Registry& from, core::Entity old, core::Registry& into, core::Entity moved) {
        Npc& person = into.emplace<Npc>(moved, from.get<Npc>(old));
        // A homed NPC's cell is a tile of the world map, which no scene's ground is laid out on, so it keeps the one it had.
        if (person.home == NO_HOME) {
            person.cell = CellAt(from.get<Body>(old).current);
        }
        into.emplace<Needs>(moved, from.get<Needs>(old));
        if (from.all_of<Met>(old)) {
            into.emplace<Met>(moved);
        }
    });
}

std::vector<core::StableId> Materialise(core::State& state, core::StableId group) {
    const Group people = state[WORLD].Entities().get<Group>(state[WORLD].Find(group));
    state.Destroy(group);
    std::vector<core::StableId> npcs;
    npcs.reserve(people.members);
    for (u32 member = 0; member < people.members; ++member) {
        npcs.push_back(SpawnNpc(state, people.cell));
    }
    return npcs;
}

void Fold(core::State& state, Relationships& relationships, Travel& travel, core::StableId npc, core::StableId group) {
    core::Registry& world = state[WORLD].Entities();
    PN_ASSERT(!world.all_of<Met>(state[WORLD].Find(npc)), "an NPC the player has met folded into a group");
    ++world.get<Group>(state[WORLD].Find(group)).members;
    relationships.Forget(npc);
    travel.Forget(npc);
    state.Destroy(npc);
}

void DecideActive(core::Domain& active, u64 seed, u64 stateCounter, u64 simulationTick) {
    PN_PROFILE_ZONE();
    for (auto [entity, stableId, person, wander] : active.Entities().view<const core::StableId, const Npc, Wander>().each()) {
        if (!core::InSlice(DECISION_TICKS, simulationTick, stableId)) {
            continue;
        }
        const u64 key = std::to_underlying(stableId);
        const core::Vec2 offset{
            .x = Unit(core::Random(seed, stateCounter, key, PURPOSE_WANDER, 0)) - HALF,
            .y = Unit(core::Random(seed, stateCounter, key, PURPOSE_WANDER, 1)) - HALF,
        };
        wander.target = CellCentre(person.cell) + (offset * (WANDER_SPAN * CELL_SIZE));
    }
}

void WalkActive(core::Domain& active) {
    PN_PROFILE_ZONE();
    for (auto [entity, body, wander] : active.Entities().view<Body, const Wander>().each()) {
        body.previous = body.current;
        const core::Vec2 way = wander.target - body.current;
        const f32 distance = std::sqrt((way.x * way.x) + (way.y * way.y));
        body.current = distance <= WALK_SPEED ? wander.target : body.current + (way * (WALK_SPEED / distance));
    }
}

void MonthStep::Run(
    core::State& state,
    Relationships& relationships,
    core::Jobs& jobs,
    u64 stateCounter,
    u64 month,
    const std::stop_token& stop
) {
    PN_PROFILE_ZONE();
    core::Registry& world = state[WORLD].Entities();
    auto& npcs = world.storage<Npc>();
    auto& needs = world.storage<Needs>();
    const auto& ids = world.storage<core::StableId>();
    const u64 seed = state.Seed();

    m_byCell.clear();
    for (const auto [entity, person] : npcs.each()) {
        if (person.action != Action::Travel) { // away, a traveller is nobody's partner
            m_byCell.emplace_back(person.cell, ids.get(entity));
        }
    }
    std::ranges::sort(m_byCell);

    const u32 chunks = core::ChunkCount(npcs.size(), CHUNK);
    m_met.resize(std::max<std::size_t>(m_met.size(), chunks));
    jobs.ParallelFor(chunks, [&](u32 chunk) {
        std::vector<std::pair<core::StableId, core::StableId>>& met = m_met[chunk];
        met.clear();
        if (stop.stop_requested()) {
            return;
        }
        const std::size_t begin = std::size_t{ chunk } * CHUNK;
        const std::size_t end = std::min(npcs.size(), begin + CHUNK);
        for (std::size_t i = begin; i < end; ++i) {
            const core::Entity entity = npcs[i];
            if (npcs.get(entity).action == Action::Travel) {
                continue; // its month is the journey's until it ends
            }
            LiveMonth(
                npcs.get(entity),
                needs.get(entity),
                ids.get(entity),
                { .seed = seed, .stateCounter = stateCounter, .byCell = m_byCell },
                met
            );
        }
    });

    if (stop.stop_requested()) {
        PN_LOG_INFO("month step cut short: the game is closing");
        return;
    }
    // Chunks in order, then a stable sort by target and source: emission order breaks ties.
    m_merged.clear();
    for (u32 chunk = 0; chunk < chunks; ++chunk) {
        m_merged.insert(m_merged.end(), m_met[chunk].begin(), m_met[chunk].end());
    }
    std::ranges::stable_sort(m_merged);
    for (const auto& [target, source] : m_merged) {
        Needs& want = needs.get(state[WORLD].Find(target));
        want.company = Clamped(want.company - COMPANY_FROM_MEETING);
    }
    relationships.Merge(m_merged, month);
    relationships.Trim(state);
    PN_LOG_DEBUG("Month step: {} world NPCs, {} meetings", npcs.size(), m_merged.size());
}

} // namespace game
