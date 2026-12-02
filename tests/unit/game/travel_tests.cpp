#include "core/archive.hpp"
#include "core/calendar.hpp"
#include "core/cxx23.hpp" // IWYU pragma: keep
#include "core/game_data.hpp"
#include "core/jobs.hpp"
#include "core/journey.hpp"
#include "core/paths.hpp"
#include "core/random.hpp"
#include "core/state.hpp"
#include "core/world_map.hpp"
#include "game/npcs.hpp"
#include "game/travel.hpp"
#include "support/journeys.hpp"
#include "support/same.hpp"
#include "support/world.hpp"

#include <doctest/doctest.h>

namespace {

using test::SamePoint;
using test::small::DESTINATION;
using test::small::FORD_COST;
using test::small::HOME;
using test::small::MEADOW;
using test::small::MEADOW_COST;
using test::small::PEOPLE;
using test::small::ROAD_COST;
using test::small::TILE;
using test::small::TILES;

constexpr u64 STATE_SEED = 7;
// Stands in for the game's journey draws: a stay's seed is keyed on the game's seed, as every draw is.
constexpr u64 GAME_SEED = 0x5eed;
constexpr u32 STAY_PURPOSE = 0x7e57;
constexpr u32 STAY_DAYS = 2;
constexpr i64 DAY = static_cast<i64>(core::TICKS_PER_DAY);
constexpr i64 THIRD_DAY = 3 * DAY;
// A visit along the test map's road, home to the destination, two days there and back: 1,384 ticks, from day 3's start
// to tick 1,924, in day 10.
constexpr u8 DAYS_AWAY = 7;
// Days between the departures of journeys one NPC makes in turn: each is over before the next sets out.
constexpr i64 DAYS_APART = 10;

// The small test map (test::SmallWorldMap()): city 0 (the home) at tile 0, a road over tiles 1 to 5 of the top row, and
// city 1 (the destination) at tile 6, its right end. Its profile is the default on_foot at pace 16.
core::WorldMap TestMap() {
    return test::SmallWorldMap();
}

// The top row from the home's tile to the destination's.
constexpr std::array<u32, 7> ROAD_ROUTE{ { 0, 1, 2, 3, 4, 5, 6 } };

/// `member`'s visit from the home to the destination and back along the road, leaving on `departTick`, staying `stayDays`.
core::Journey VisitOf(const core::WorldMap& map, core::StableId member, i64 departTick, u32 stayDays = STAY_DAYS) {
    const auto seed =
        static_cast<u32>(core::Random(GAME_SEED, static_cast<u64>(departTick), std::to_underlying(member), STAY_PURPOSE, 0));
    return test::MadeVisit(map, ROAD_ROUTE, core::WALKING, member, HOME, DESTINATION, departTick, stayDays, seed);
}

/// A world NPC homed in the home city, on its tile, travelling.
core::StableId Traveller(core::State& state) {
    const core::StableId npc = game::SpawnNpc(state, 0, HOME);
    state[game::WORLD].Entities().get<game::Npc>(state[game::WORLD].Find(npc)).action = game::Action::Travel;
    return npc;
}

game::Action ActionOf(const core::State& state, core::StableId npc) {
    return state[game::WORLD].Entities().get<game::Npc>(state[game::WORLD].Find(npc)).action;
}

/// `travel`'s journeys and journals as Save() writes them.
std::vector<std::byte> Bytes(const game::Travel& travel) {
    std::vector<std::byte> bytes;
    core::Writer writer{ bytes };
    travel.Save(writer);
    return bytes;
}

u64 Hash(const game::Travel& travel) {
    core::Hasher hasher;
    travel.Save(hasher);
    return hasher.Value();
}

/// Whether `travel` takes the table `bytes` (journeys and journals laid out as Save() writes them) as its difference
/// from no journeys at all, every journey written whole, checked against `state` and `map`; the reader fails exactly when
/// it doesn't.
bool LoadInto(game::Travel& travel, const std::vector<std::byte>& bytes, const core::State& state, const core::WorldMap* map) {
    std::vector<std::byte> delta;
    core::Writer writer{ delta };
    writer(std::vector<u64>{}, std::vector<core::VisitPlan>{}); // no base journey gone, none written as its plan
    delta.insert(delta.end(), bytes.begin(), bytes.end());
    core::Reader reader{ delta };
    const bool loaded = travel.LoadDelta(reader, game::Travel{}, state, map, nullptr);
    CHECK(loaded != reader.Failed());
    CHECK((!loaded || reader.Remaining() == 0));
    return loaded;
}

/// Whether a fresh table loads `bytes` as LoadInto() does.
bool Loads(const std::vector<std::byte>& bytes, const core::State& state, const core::WorldMap* map) {
    game::Travel travel;
    return LoadInto(travel, bytes, state, map);
}

/// A table holding just `journey`.
std::vector<std::byte> BytesOf(core::Journey journey) {
    game::Travel travel;
    travel.Start(std::move(journey));
    return Bytes(travel);
}

TEST_CASE("an ended journey adds a journal entry and ends") {
    const core::WorldMap map = TestMap();
    core::State state{ game::DOMAINS, STATE_SEED };
    const core::StableId npc = Traveller(state);
    const core::Journey journey = VisitOf(map, npc, THIRD_DAY);
    game::Travel travel;
    travel.Start(journey);
    CHECK(travel.Travelling(npc));

    travel.Finish(core::EndTick(journey), state);
    CHECK(travel.Journeys().empty());
    CHECK_FALSE(travel.Travelling(npc));
    CHECK(ActionOf(state, npc) == game::Action::Rest);
    REQUIRE(travel.JournalOf(npc).size() == 1);
    const game::JournalEntry& entry = travel.JournalOf(npc).front();
    CHECK(entry.destination == DESTINATION);
    CHECK(entry.departureDay == 3);
    CHECK(entry.daysAway == DAYS_AWAY);
    CHECK(entry.profile == core::WALKING);
}

TEST_CASE("a journey that left before tick 0 counts its departure day back from it") {
    constexpr i64 BEFORE_ZERO = -200; // in day -2, which runs from tick -360 to -181
    const core::WorldMap map = TestMap();
    core::State state{ game::DOMAINS, STATE_SEED };
    const core::StableId npc = Traveller(state);
    const core::Journey journey = VisitOf(map, npc, BEFORE_ZERO);
    game::Travel travel;
    travel.Start(journey);
    travel.Finish(core::EndTick(journey), state);
    REQUIRE(travel.JournalOf(npc).size() == 1);
    CHECK(travel.JournalOf(npc).front().departureDay == -2);
    constexpr u8 DAYS_FROM_BEFORE_ZERO = 8; // ends on tick 1,184, in day 6
    CHECK(travel.JournalOf(npc).front().daysAway == DAYS_FROM_BEFORE_ZERO);
}

TEST_CASE("a journey away longer than a journal counts is written as the most days away") {
    constexpr u32 LONG_STAY_DAYS = 300;
    const core::WorldMap map = TestMap();
    core::State state{ game::DOMAINS, STATE_SEED };
    const core::StableId npc = Traveller(state);
    const core::Journey journey = VisitOf(map, npc, 0, LONG_STAY_DAYS);
    game::Travel travel;
    travel.Start(journey);
    travel.Finish(core::EndTick(journey), state);
    REQUIRE(travel.JournalOf(npc).size() == 1);
    CHECK(travel.JournalOf(npc).front().daysAway == std::numeric_limits<u8>::max());
}

/// Sends `npc` on `count` visits in turn, the first leaving on day 0, the next ones DAYS_APART days after each other, and
/// ends each.
void Journeys(game::Travel& travel, core::State& state, const core::WorldMap& map, core::StableId npc, i64 count) {
    for (i64 visit = 0; visit < count; ++visit) {
        const core::Journey journey = VisitOf(map, npc, visit * DAYS_APART * DAY);
        travel.Start(journey);
        travel.Finish(core::EndTick(journey), state);
    }
}

TEST_CASE("the eleventh journey drops the oldest") {
    const core::WorldMap map = TestMap();
    core::State state{ game::DOMAINS, STATE_SEED };
    const core::StableId npc = Traveller(state);
    game::Travel travel;
    Journeys(travel, state, map, npc, game::JOURNAL_LENGTH);
    CHECK(travel.JournalOf(npc).size() == game::JOURNAL_LENGTH);
    CHECK(travel.JournalOf(npc).front().departureDay == 0);

    Journeys(travel, state, map, npc, game::JOURNAL_LENGTH + 1);
    REQUIRE(travel.JournalOf(npc).size() == game::JOURNAL_LENGTH);
    CHECK(travel.JournalOf(npc).front().departureDay == DAYS_APART); // the second of the last run's eleven
    CHECK(travel.JournalOf(npc).back().departureDay == game::JOURNAL_LENGTH * DAYS_APART);
}

TEST_CASE("an NPC the player has met keeps fifty") {
    const core::WorldMap map = TestMap();
    core::State state{ game::DOMAINS, STATE_SEED };
    const core::StableId met = Traveller(state);
    state[game::WORLD].Entities().emplace<game::Met>(state[game::WORLD].Find(met));
    game::Travel travel;
    Journeys(travel, state, map, met, game::MET_JOURNAL_LENGTH + 1);
    REQUIRE(travel.JournalOf(met).size() == game::MET_JOURNAL_LENGTH);
    CHECK(travel.JournalOf(met).front().departureDay == DAYS_APART);
    CHECK(travel.JournalOf(met).back().departureDay == game::MET_JOURNAL_LENGTH * DAYS_APART);
}

TEST_CASE("a journey not yet over stays") {
    const core::WorldMap map = TestMap();
    core::State state{ game::DOMAINS, STATE_SEED };
    const core::StableId first = Traveller(state);
    const core::StableId later = Traveller(state);
    const core::Journey early = VisitOf(map, first, 0);
    game::Travel travel;
    travel.Start(early);
    travel.Start(VisitOf(map, later, DAY));

    travel.Finish(core::EndTick(early) - 1, state);
    CHECK(travel.Journeys().size() == 2);
    CHECK(travel.JournalOf(first).empty());
    CHECK(ActionOf(state, first) == game::Action::Travel);

    travel.Finish(core::EndTick(early), state);
    REQUIRE(travel.Journeys().size() == 1);
    CHECK(travel.Journeys().front().members.front() == later);
    CHECK(travel.Travelling(later));
    CHECK_FALSE(travel.Travelling(first));
    CHECK(travel.JournalOf(later).empty());
    CHECK(ActionOf(state, later) == game::Action::Travel);
}

TEST_CASE("journeys are kept in their first members' order") {
    const core::WorldMap map = TestMap();
    core::State state{ game::DOMAINS, STATE_SEED };
    const core::StableId lower = Traveller(state);
    const core::StableId higher = Traveller(state);
    game::Travel travel;
    travel.Start(VisitOf(map, higher, 0));
    travel.Start(VisitOf(map, lower, DAY));
    REQUIRE(travel.Journeys().size() == 2);
    CHECK(travel.Journeys()[0].members.front() == lower);
    CHECK(travel.Journeys()[1].members.front() == higher);
}

TEST_CASE("a forgotten NPC leaves its journey and its journal") {
    const core::WorldMap map = TestMap();
    core::State state{ game::DOMAINS, STATE_SEED };
    const core::StableId alone = Traveller(state);
    const core::StableId leader = Traveller(state);
    const core::StableId middle = Traveller(state);
    const core::StableId between = Traveller(state);
    const core::StableId last = Traveller(state);
    game::Travel travel;
    Journeys(travel, state, map, alone, 1);
    travel.Start(VisitOf(map, alone, DAYS_APART * DAY));
    core::Journey group = VisitOf(map, leader, 0);
    group.members.push_back(middle);
    group.members.push_back(last);
    travel.Start(group);
    travel.Start(VisitOf(map, between, DAY));

    travel.Forget(alone);
    CHECK(travel.JournalOf(alone).empty());
    CHECK_FALSE(travel.Travelling(alone));
    REQUIRE(travel.Journeys().size() == 2);

    // A member who doesn't lead leaves the journey as it is.
    travel.Forget(middle);
    CHECK_FALSE(travel.Travelling(middle));
    const bool middleLeft = travel.Journeys().front().members == std::vector{ leader, last };
    CHECK(middleLeft);

    // Without its leader a journey goes on, led by the next member and in that member's place among the journeys.
    travel.Forget(leader);
    CHECK_FALSE(travel.Travelling(leader));
    REQUIRE(travel.Journeys().size() == 2);
    CHECK(travel.Journeys()[0].members.front() == between);
    const bool lastLeads = travel.Journeys()[1].members == std::vector{ last };
    CHECK(lastLeads);
    CHECK(travel.Travelling(last));

    // A journey left without members is dropped.
    travel.Forget(last);
    REQUIRE(travel.Journeys().size() == 1);
    CHECK(travel.Journeys().front().members.front() == between);
}

TEST_CASE("an ended journey of two writes both members' journals") {
    const core::WorldMap map = TestMap();
    core::State state{ game::DOMAINS, STATE_SEED };
    const core::StableId leader = Traveller(state);
    const core::StableId follower = Traveller(state);
    core::Journey pair = VisitOf(map, leader, THIRD_DAY);
    pair.members.push_back(follower);
    game::Travel travel;
    travel.Start(pair);
    travel.Finish(core::EndTick(pair), state);
    CHECK(travel.Journeys().empty());
    for (const core::StableId member : { leader, follower }) {
        CAPTURE(std::to_underlying(member));
        CHECK_FALSE(travel.Travelling(member));
        CHECK(ActionOf(state, member) == game::Action::Rest);
        REQUIRE(travel.JournalOf(member).size() == 1);
        CHECK(travel.JournalOf(member).front().departureDay == 3);
        CHECK(travel.JournalOf(member).front().daysAway == DAYS_AWAY);
    }
}

TEST_CASE("travel and the journal are saved, loaded and hashed") {
    const core::WorldMap map = TestMap();
    core::State state{ game::DOMAINS, STATE_SEED };
    const core::StableId home = Traveller(state);
    const core::StableId away = Traveller(state);
    game::Travel travel;
    Journeys(travel, state, map, home, 2);
    travel.Start(VisitOf(map, away, DAY));
    const std::vector<std::byte> bytes = Bytes(travel);

    game::Travel loaded;
    REQUIRE(LoadInto(loaded, bytes, state, &map));
    const bool sameBytes = Bytes(loaded) == bytes;
    CHECK(sameBytes);
    CHECK(Hash(loaded) == Hash(travel));
    CHECK(loaded.JournalOf(home).size() == 2);
    CHECK(loaded.Travelling(away));
    CHECK_FALSE(loaded.Travelling(home));

    // The journal is hashed: one more entry changes the hash.
    Journeys(loaded, state, map, home, 1);
    CHECK(Hash(loaded) != Hash(travel));

    // Without the world map, only an empty table loads, and only where nobody is travelling.
    CHECK_FALSE(Loads(bytes, state, nullptr));
    const core::State resting{ game::DOMAINS, STATE_SEED };
    CHECK(Loads(Bytes(game::Travel{}), resting, nullptr));
}

TEST_CASE("a plan naming a profile the map lacks is refused on load") {
    const auto map = std::make_shared<const core::WorldMap>(TestMap());
    REQUIRE(map->Profiles().size() == 1);
    core::Paths paths{ map };
    core::State state{ game::DOMAINS, STATE_SEED };
    const core::StableId npc = Traveller(state);
    // A table without a base holding only the visit made by `profile`, and no journals.
    const auto loads = [&](core::ProfileIndex profile) {
        const core::VisitPlan plan{ .members = { npc },
                                    .home = HOME,
                                    .destination = DESTINATION,
                                    .from = 0,
                                    .departTick = 0,
                                    .stayDays = STAY_DAYS,
                                    .seed = 1,
                                    .profile = profile };
        std::vector<std::byte> bytes;
        core::Writer writer{ bytes };
        writer(std::vector<u64>{}, std::vector<core::VisitPlan>{ plan }, std::vector<core::Journey>{}, u64{ 0 });
        game::Travel travel;
        core::Reader reader{ bytes };
        const bool loaded = travel.LoadDelta(reader, game::Travel{}, state, map.get(), &paths);
        CHECK(loaded != reader.Failed());
        return loaded;
    };
    CHECK(loads(core::WALKING));
    CHECK_FALSE(loads(1)); // the first past the map's one profile
    CHECK_FALSE(loads(static_cast<core::ProfileIndex>(core::MOST_PROFILES)));
    CHECK_FALSE(loads(std::numeric_limits<core::ProfileIndex>::max()));
}

TEST_CASE("a save naming a traveller who isn't there is refused") {
    const core::WorldMap map = TestMap();
    core::State state{ game::DOMAINS, STATE_SEED };
    const core::StableId npc = Traveller(state);
    const std::vector<std::byte> bytes = BytesOf(VisitOf(map, npc, 0));
    CHECK(Loads(bytes, state, &map));

    const core::State empty{ game::DOMAINS, STATE_SEED };
    game::Travel kept;
    kept.Start(VisitOf(map, npc, 0));
    const std::vector<std::byte> before = Bytes(kept);
    CHECK_FALSE(LoadInto(kept, bytes, empty, &map));
    const bool unchanged = Bytes(kept) == before;
    CHECK(unchanged);

    // A traveller in the active tier isn't a world NPC.
    core::State activated{ game::DOMAINS, STATE_SEED };
    const core::StableId homeless = game::SpawnNpc(activated, 0);
    game::Activate(activated, homeless);
    const bool homelessLoads = Loads(BytesOf(VisitOf(map, homeless, 0)), activated, &map);
    CHECK_FALSE(homelessLoads);
}

TEST_CASE("a travel table with a city off the map, a tile off it, or arrive ticks not rising is refused") {
    const core::WorldMap map = TestMap();
    core::State state{ game::DOMAINS, STATE_SEED };
    const core::StableId npc = Traveller(state);
    const core::Journey sound = VisitOf(map, npc, 0);
    REQUIRE(sound.parts.size() == 3);
    REQUIRE_FALSE(sound.parts[0].stay);
    const auto refused = [&](auto change) {
        core::Journey journey = sound;
        change(journey);
        return !Loads(BytesOf(std::move(journey)), state, &map);
    };
    const auto pastPlaces = static_cast<u16>(map.Places().size());
    CHECK(refused([&](core::Journey& journey) { journey.destination = pastPlaces; }));
    CHECK(refused([&](core::Journey& journey) { journey.home = pastPlaces; }));
    CHECK(refused([&](core::Journey& journey) { journey.parts[1].rest.city = pastPlaces; }));
    CHECK(refused([](core::Journey& journey) { journey.parts[0].leg.tiles.back() = TILES; }));
    CHECK(refused([](core::Journey& journey) { journey.parts[0].leg.arrive[2] = journey.parts[0].leg.arrive[1]; }));
    CHECK(refused([](core::Journey& journey) { journey.parts[0].leg.arrive.pop_back(); }));  // one short of the tiles
    CHECK(refused([](core::Journey& journey) { journey.parts[0].leg.arrive.front() = 1; })); // not from 0
    CHECK(refused([](core::Journey& journey) { journey.parts[1].rest.startTick += 1; }));    // not where the leg ends
    CHECK(refused([](core::Journey& journey) { journey.parts[0].leg.origin.x = std::numeric_limits<f32>::quiet_NaN(); }));
    CHECK(refused([](core::Journey& journey) { journey.parts[0].leg.profile = 1; })); // the map has one profile
    CHECK(refused([](core::Journey& journey) { journey.members.push_back(journey.members.front()); })); // twice
    CHECK(refused([](core::Journey& journey) { journey.parts[0].leg.shape = std::bit_cast<core::LegShape>(u8{ 1 }); }));

    // Two journeys of one NPC, then no journals, as Save() lays a table out.
    constexpr u64 NO_JOURNALS = 0;
    std::vector<std::byte> twice;
    core::Writer writer{ twice };
    writer(std::vector{ sound, sound }, NO_JOURNALS);
    CHECK_FALSE(Loads(twice, state, &map));
}

TEST_CASE("a stay ending before it starts, longer than a leg can be, or within a day of the last tick is refused") {
    const core::WorldMap map = TestMap();
    core::State state{ game::DOMAINS, STATE_SEED };
    const core::StableId npc = Traveller(state);
    // A journey of one stay in the destination, from `start` to `end`.
    const auto loads = [&](i64 start, i64 end) {
        core::Journey journey{ .members = { npc }, .home = HOME, .destination = DESTINATION, .parts = {} };
        journey.parts.push_back(
            { .stay = true, .leg = {}, .rest = { .city = DESTINATION, .startTick = start, .endTick = end, .seed = 0 } }
        );
        return Loads(BytesOf(std::move(journey)), state, &map);
    };
    constexpr i64 LONGEST = std::numeric_limits<u32>::max();
    constexpr i64 LATEST_END = std::numeric_limits<i64>::max() - DAY;
    CHECK(loads(DAY, DAY)); // no ticks long
    CHECK_FALSE(loads(DAY, DAY - 1));
    CHECK(loads(0, LONGEST));
    CHECK_FALSE(loads(0, LONGEST + 1));
    CHECK_FALSE(loads(std::numeric_limits<i64>::min(), 0)); // the earliest start: far too long
    CHECK(loads(LATEST_END - DAY, LATEST_END));
    CHECK_FALSE(loads(LATEST_END - DAY + 1, LATEST_END + 1));
}

TEST_CASE("a journal out of order, empty, of an NPC not there, too long, or naming what the map lacks is refused") {
    const core::WorldMap map = TestMap();
    core::State state{ game::DOMAINS, STATE_SEED };
    const core::StableId first = game::SpawnNpc(state, 0, HOME);
    const core::StableId second = game::SpawnNpc(state, 0, HOME);
    const core::StableId met = game::SpawnNpc(state, 0, HOME);
    state[game::WORLD].Entities().emplace<game::Met>(state[game::WORLD].Find(met));
    constexpr core::StableId NOBODY{ 999 };
    using Entries = std::vector<game::JournalEntry>;
    // A table of no journeys and `table`'s journals, as Save() lays one out.
    const auto loads = [&](const std::vector<std::pair<core::StableId, Entries>>& table) {
        constexpr u64 NO_JOURNEYS = 0;
        std::vector<std::byte> bytes;
        core::Writer writer{ bytes };
        writer(NO_JOURNEYS, static_cast<u64>(table.size()));
        for (const auto& [npc, entries] : table) {
            writer(npc, entries);
        }
        return Loads(bytes, state, &map);
    };
    const game::JournalEntry entry{ .destination = DESTINATION, .departureDay = 0, .daysAway = 1, .profile = core::WALKING };
    const Entries one{ entry };
    const auto pastPlaces = static_cast<u16>(map.Places().size());
    CHECK(loads({ { first, one }, { second, one } }));
    CHECK_FALSE(loads({ { second, one }, { first, one } }));
    CHECK_FALSE(loads({ { first, one }, { first, one } })); // repeated
    CHECK_FALSE(loads({ { first, {} } }));
    CHECK_FALSE(loads({ { NOBODY, one } }));
    CHECK(loads({ { first, Entries(game::JOURNAL_LENGTH, entry) } }));
    CHECK_FALSE(loads({ { first, Entries(game::JOURNAL_LENGTH + 1, entry) } }));
    CHECK(loads({ { met, Entries(game::MET_JOURNAL_LENGTH, entry) } }));
    CHECK_FALSE(loads({ { met, Entries(game::MET_JOURNAL_LENGTH + 1, entry) } }));
    CHECK_FALSE(
        loads({ { first, { { .destination = pastPlaces, .departureDay = 0, .daysAway = 1, .profile = core::WALKING } } } })
    );
    CHECK_FALSE(loads({ { first, { { .destination = DESTINATION, .departureDay = 0, .daysAway = 1, .profile = 1 } } } }));
}

TEST_CASE("a loaded journey's members travel, and nobody else does") {
    const core::WorldMap map = TestMap();
    core::State state{ game::DOMAINS, STATE_SEED };
    const core::StableId npc = Traveller(state);
    const std::vector<std::byte> bytes = BytesOf(VisitOf(map, npc, 0));
    REQUIRE(Loads(bytes, state, &map));
    game::Npc& person = state[game::WORLD].Entities().get<game::Npc>(state[game::WORLD].Find(npc));

    // A member resting would take a month's action while away.
    person.action = game::Action::Rest;
    CHECK_FALSE(Loads(bytes, state, &map));

    // Someone travelling on no journey would never come back to the month's actions.
    person.action = game::Action::Travel;
    static_cast<void>(Traveller(state));
    CHECK_FALSE(Loads(bytes, state, &map));
    CHECK_FALSE(Loads(Bytes(game::Travel{}), state, nullptr));
}

// The visit map, 21 by 3 tiles of meadow under a road along the top row: the home city at its left end (tile 0), the near
// city 5 road tiles along (a walk costing 20 from the home's tile) and the far city at the row's right end (costing 80);
// the isle city stands in the bottom right corner behind shallows on both its sides and its corner, which a boat could
// cross but walking can't, so nobody walks to or from it.
constexpr u32 VISIT_COLUMNS = 21;
constexpr u32 VISIT_ROWS = 3;
constexpr u8 SHALLOWS = 1;
constexpr u16 SHALLOWS_COST = 30;
constexpr u16 NEAR = 1;
constexpr u16 FAR = 2;
constexpr u16 ISLE = 3;
constexpr u32 NEAR_COLUMN = 5;
constexpr u32 NEAR_COST = 20;
constexpr u32 FAR_COST = 80;
constexpr u32 NEAR_PEOPLE = 100;
constexpr u32 FAR_PEOPLE = 400;
constexpr u32 ISLE_PEOPLE = 5'000;
constexpr u16 NO_SUCH_CITY = 40;
constexpr u32 OFF_MAP = 100'000;
constexpr u32 SHALLOWS_TILE = (2 * VISIT_COLUMNS) - 2;
constexpr u32 ISLE_TILE = (VISIT_COLUMNS * VISIT_ROWS) - 1;
constexpr std::array<u16, core::VISITOR_KINDS> EVERYONE{ { 1, 1 } };
// Draws by core::VisitorKind: cultivators, then traders.
constexpr std::array<u16, core::VISITOR_KINDS> SECT_DRAWS{ { 6, 0 } };
constexpr u8 STAY_MIN = 2;
constexpr u8 STAY_MAX = 5;
// Everyone sets out, and the reach covers the whole road whatever the power.
constexpr core::TravelRules ALL_GO{ .sharePerMille = 1'000,
                                    .stayMinDays = STAY_MIN,
                                    .stayMaxDays = STAY_MAX,
                                    .reachBase = 1'000,
                                    .reachPerPower = 0,
                                    .cultivatorPower = 5.0F,
                                    .bands = {} };
// A mortal's reach ends between the near city and the far one; each whole point of power adds 10.
constexpr core::TravelRules SHORT_REACH{ .sharePerMille = 1'000,
                                         .stayMinDays = STAY_MIN,
                                         .stayMaxDays = STAY_MAX,
                                         .reachBase = 50,
                                         .reachPerPower = 10,
                                         .cultivatorPower = 5.0F,
                                         .bands = {} };
constexpr f32 MORTAL = 0.0F;
// Either side of the reach's next whole point, and of the cultivator's threshold.
constexpr f32 JUST_BELOW_FOUR = 3.9F;
constexpr f32 FOUR = 4.0F;
constexpr f32 STRONGEST_TRADER = 4.9F;
constexpr f32 WEAKEST_CULTIVATOR = 5.0F;
constexpr f32 CULTIVATOR = 10.0F;
constexpr f32 STRONG = 100.0F;
constexpr u32 VISITORS = 200;
constexpr u64 VISIT_COUNTER = 1;
constexpr i64 MONTH = static_cast<i64>(core::TICKS_PER_MONTH);

/// A city of the visit map.
core::Place City(const std::string& key, core::TilePoint tile, u32 people, std::array<u16, core::VISITOR_KINDS> draws) {
    return { .key = key,
             .kind = core::PlaceKind::City,
             .sort = "",
             .tile = tile,
             .nameKey = key,
             .name = {},
             .people = people,
             .start = key == "home",
             .draws = draws };
}

/// The visit map under `rules`, its far city drawing visitors by `farDraws`.
std::shared_ptr<const core::WorldMap> VisitMap(
    const core::TravelRules& rules = ALL_GO,
    std::array<u16, core::VISITOR_KINDS> farDraws = EVERYONE
) {
    core::WorldMapSource source;
    source.columns = VISIT_COLUMNS;
    source.rows = VISIT_ROWS;
    source.tileSize = TILE;
    source.roadCost = ROAD_COST;
    source.fordCost = FORD_COST;
    source.kinds = { { .name = "meadow", .symbol = '.', .cost = MEADOW_COST },
                     { .name = "shallows", .symbol = '-', .cost = SHALLOWS_COST } };
    source.grid.assign(static_cast<std::size_t>(VISIT_COLUMNS) * VISIT_ROWS, MEADOW);
    for (const u32 water : { (VISIT_COLUMNS * 2) - 2, (VISIT_COLUMNS * 2) - 1, ISLE_TILE - 1 }) {
        source.grid[water] = SHALLOWS;
    }
    source.profiles = { { .key = "on_foot",
                          .ticksPerCost = core::DEFAULT_TICKS_PER_COST,
                          .kindCosts = { MEADOW_COST, core::IMPASSABLE_COST },
                          .features = {} } };
    source.roads = { { { .column = 0, .row = 0 }, { .column = VISIT_COLUMNS - 1, .row = 0 } } };
    source.places = {
        City("home", { .column = 0, .row = 0 }, PEOPLE, EVERYONE),
        City("near", { .column = NEAR_COLUMN, .row = 0 }, NEAR_PEOPLE, EVERYONE),
        City("far", { .column = VISIT_COLUMNS - 1, .row = 0 }, FAR_PEOPLE, farDraws),
        City("isle", { .column = VISIT_COLUMNS - 1, .row = VISIT_ROWS - 1 }, ISLE_PEOPLE, EVERYONE),
    };
    source.travel = rules;
    auto built = core::WorldMap::Build(std::move(source));
    INFO((built ? std::string{} : built.error().message));
    REQUIRE(built.has_value());
    return std::make_shared<const core::WorldMap>(*std::move(built));
}

/// `count` world NPCs of `home` standing on `tile`, each with `power`.
std::vector<core::StableId> Residents(core::State& state, u32 count, u32 tile, u16 home, f32 power) {
    std::vector<core::StableId> npcs;
    npcs.reserve(count);
    for (u32 npc = 0; npc < count; ++npc) {
        npcs.push_back(game::SpawnNpc(state, tile, home, power));
    }
    return npcs;
}

/// The month of visits from `monthStart`, on one worker.
void VisitMonth(game::Travel& travel, core::State& state, const core::WorldMap& map, core::Paths& paths, i64 monthStart) {
    core::Jobs jobs{ 1 };
    travel.Month(state, map, paths, jobs, GAME_SEED, VISIT_COUNTER, monthStart);
}

/// How many of `travel`'s journeys go to `city`, counting only those whose first member is one of `members` (sorted).
std::size_t JourneysTo(const game::Travel& travel, u16 city, std::span<const core::StableId> members) {
    return static_cast<std::size_t>(std::ranges::count_if(travel.Journeys(), [&](const core::Journey& journey) {
        return journey.destination == city && std::ranges::binary_search(members, journey.members.front());
    }));
}

TEST_CASE("bigger and nearer cities draw more visitors") {
    const std::shared_ptr<const core::WorldMap> map = VisitMap();
    // Pull is the people times 1,000,000 over the cost squared, reach (1,000 - cost) * 1,000 / 1,000, every draw 1.
    CHECK(game::DestinationWeight(*map, ALL_GO, MORTAL, NEAR_COST, NEAR) == 245'000'000);    // 250,000 * 980
    CHECK(game::DestinationWeight(*map, ALL_GO, MORTAL, 2 * NEAR_COST, NEAR) == 60'000'000); // 62,500 * 960
    CHECK(game::DestinationWeight(*map, ALL_GO, MORTAL, NEAR_COST, FAR) == 980'000'000);     // 1,000,000 * 980
    CHECK(game::DestinationWeight(*map, ALL_GO, MORTAL, FAR_COST, FAR) == 57'500'000);       // 62,500 * 920
    CHECK(game::DestinationWeight(*map, ALL_GO, MORTAL, 0, NEAR) == 100'000'000'000);        // a cost of 0 counts as 1

    core::State state{ game::DOMAINS, STATE_SEED };
    const std::vector<core::StableId> visitors = Residents(state, VISITORS, 0, HOME, MORTAL);
    core::Paths paths{ map };
    game::Travel travel;
    VisitMonth(travel, state, *map, paths, 0);
    CHECK(travel.Journeys().size() == VISITORS);
    const std::size_t near = JourneysTo(travel, NEAR, visitors);
    const std::size_t far = JourneysTo(travel, FAR, visitors);
    CAPTURE(near);
    CAPTURE(far);
    CHECK(near > far * 2); // its weight is over four times the far city's
    CHECK(far > 0);
}

TEST_CASE("the strong reach far cities that mortals don't") {
    const std::shared_ptr<const core::WorldMap> map = VisitMap(SHORT_REACH);
    // The reach is 50 plus 10 for each whole point of power, and the far city costs 80.
    CHECK(game::DestinationWeight(*map, SHORT_REACH, MORTAL, NEAR_COST, NEAR) == 150'000'000); // 250,000 * 600
    CHECK(game::DestinationWeight(*map, SHORT_REACH, MORTAL, FAR_COST, FAR) == 0);
    CHECK(game::DestinationWeight(*map, SHORT_REACH, JUST_BELOW_FOUR, FAR_COST, FAR) == 0); // reach 80: none left at cost 80
    CHECK(game::DestinationWeight(*map, SHORT_REACH, FOUR, FAR_COST, FAR) == 6'937'500);    // 62,500 * 111
    CHECK(game::DestinationWeight(*map, SHORT_REACH, STRONG, FAR_COST, FAR) == 57'687'500); // 62,500 * 923

    core::State state{ game::DOMAINS, STATE_SEED };
    const std::vector<core::StableId> mortals = Residents(state, VISITORS / 2, 0, HOME, MORTAL);
    const std::vector<core::StableId> strong = Residents(state, VISITORS / 2, 0, HOME, STRONG);
    core::Paths paths{ map };
    game::Travel travel;
    VisitMonth(travel, state, *map, paths, 0);
    const std::size_t mortalsNear = JourneysTo(travel, NEAR, mortals);
    const std::size_t mortalsFar = JourneysTo(travel, FAR, mortals);
    const std::size_t strongFar = JourneysTo(travel, FAR, strong);
    CHECK(mortalsNear == mortals.size());
    CHECK(mortalsFar == 0);
    CHECK(strongFar > 0);
}

TEST_CASE("a city's draw follows the visitor's kind") {
    const std::shared_ptr<const core::WorldMap> map = VisitMap(ALL_GO, SECT_DRAWS);
    CHECK(game::DestinationWeight(*map, ALL_GO, STRONGEST_TRADER, NEAR_COST, FAR) == 0); // a trader
    CHECK(
        game::DestinationWeight(*map, ALL_GO, WEAKEST_CULTIVATOR, NEAR_COST, FAR) == 5'880'000'000
    ); // a cultivator: 6 * 980,000,000

    core::State state{ game::DOMAINS, STATE_SEED };
    const std::vector<core::StableId> traders = Residents(state, VISITORS / 2, 0, HOME, MORTAL);
    const std::vector<core::StableId> cultivators = Residents(state, VISITORS / 2, 0, HOME, CULTIVATOR);
    core::Paths paths{ map };
    game::Travel travel;
    VisitMonth(travel, state, *map, paths, 0);
    const std::size_t tradersFar = JourneysTo(travel, FAR, traders);
    const std::size_t cultivatorsFar = JourneysTo(travel, FAR, cultivators);
    CHECK(tradersFar == 0);
    CHECK(cultivatorsFar > 0);
}

TEST_CASE("nobody sets out twice at once") {
    const std::shared_ptr<const core::WorldMap> map = VisitMap();
    core::State state{ game::DOMAINS, STATE_SEED };
    const std::vector<core::StableId> visitors = Residents(state, VISITORS, 0, HOME, MORTAL);
    core::Paths paths{ map };
    game::Travel travel;
    VisitMonth(travel, state, *map, paths, 0);
    REQUIRE(travel.Journeys().size() == VISITORS);
    // Without the journeys ended, everyone is still away at the next month, though some are back by then.
    VisitMonth(travel, state, *map, paths, MONTH);
    CHECK(travel.Journeys().size() == VISITORS);
    std::vector<core::StableId> members;
    for (const core::Journey& journey : travel.Journeys()) {
        members.insert(members.end(), journey.members.begin(), journey.members.end());
    }
    std::ranges::sort(members);
    CHECK(std::ranges::adjacent_find(members) == members.end());
    const bool allTravel = std::ranges::all_of(visitors, [&](core::StableId npc) {
        return ActionOf(state, npc) == game::Action::Travel && travel.Travelling(npc);
    });
    CHECK(allTravel);
}

TEST_CASE("every visitor comes home") {
    const std::shared_ptr<const core::WorldMap> map = VisitMap();
    core::State state{ game::DOMAINS, STATE_SEED };
    // On the home city's tile, and on tiles round it off the road.
    constexpr std::array<u32, 4> TILES_LIVED_ON{ { 0, VISIT_COLUMNS + 1, 2 * VISIT_COLUMNS, (2 * VISIT_COLUMNS) + 3 } };
    constexpr auto PER_TILE = static_cast<u32>(VISITORS / TILES_LIVED_ON.size());
    for (const u32 tile : TILES_LIVED_ON) {
        static_cast<void>(Residents(state, PER_TILE, tile, HOME, MORTAL));
    }
    core::Paths paths{ map };
    game::Travel travel;
    VisitMonth(travel, state, *map, paths, 0);
    REQUIRE(travel.Journeys().size() == VISITORS);
    bool home = true;
    for (const core::Journey& journey : travel.Journeys()) {
        const u32 tile = state[game::WORLD].Entities().get<game::Npc>(state[game::WORLD].Find(journey.members.front())).cell;
        const core::Vec2 centre = map->TileCentre(tile);
        home = home && journey.home == HOME && journey.parts.back().leg.tiles.back() == tile &&
               SamePoint(core::Where(*map, journey, core::StartTick(journey)), centre) &&
               SamePoint(core::Where(*map, journey, core::EndTick(journey)), centre);
    }
    CHECK(home);
}

TEST_CASE("the journeys' stamp changes with them, and a copy keeps it") {
    const core::WorldMap map = TestMap();
    core::State state{ game::DOMAINS, STATE_SEED };
    const core::StableId first = Traveller(state);
    const core::StableId second = Traveller(state);
    const core::StableId atHome = game::SpawnNpc(state, 0, HOME);
    game::Travel travel;
    // Two tables made apart are stamped apart, empty and alike as they are.
    CHECK(travel.JourneysStamp() != game::Travel{}.JourneysStamp());

    u64 stamp = travel.JourneysStamp();
    const auto changed = [&] {
        const bool fresh = travel.JourneysStamp() != stamp;
        stamp = travel.JourneysStamp();
        return fresh;
    };
    const core::Journey ending = VisitOf(map, first, THIRD_DAY);
    travel.Start(ending);
    CHECK(changed());
    travel.Start(VisitOf(map, second, THIRD_DAY + DAY));
    CHECK(changed());
    // A copy holds the same journeys.
    game::Travel copy = travel;
    CHECK(copy.JourneysStamp() == travel.JourneysStamp());

    // A load replaces the journeys, even with the same ones.
    const u64 copied = copy.JourneysStamp();
    REQUIRE(LoadInto(copy, Bytes(copy), state, &map));
    CHECK(copy.JourneysStamp() != copied);
    // A table moved into takes the stamp; the one moved from, its journeys unknown, takes a fresh one.
    const u64 loaded = copy.JourneysStamp();
    const game::Travel moved = std::move(copy);
    CHECK(moved.JourneysStamp() == loaded);
    // NOLINTNEXTLINE(bugprone-use-after-move,clang-analyzer-cplusplus.Move): a table moved from is valid; its stamp is checked
    CHECK(copy.JourneysStamp() != loaded);

    // Nothing ended, nobody travelling forgotten: the journeys are as they were.
    travel.Finish(THIRD_DAY, state);
    CHECK_FALSE(changed());
    travel.Forget(atHome);
    CHECK_FALSE(changed());
    // One ended, then a member forgotten.
    travel.Finish(core::EndTick(ending), state);
    REQUIRE(travel.Journeys().size() == 1);
    CHECK(changed());
    travel.Forget(second);
    REQUIRE(travel.Journeys().empty());
    CHECK(changed());

    // A month's departures.
    const std::shared_ptr<const core::WorldMap> visitMap = VisitMap();
    core::State visitState{ game::DOMAINS, STATE_SEED };
    static_cast<void>(Residents(visitState, VISITORS, 0, HOME, MORTAL));
    core::Paths paths{ visitMap };
    game::Travel visits;
    const u64 before = visits.JourneysStamp();
    VisitMonth(visits, visitState, *visitMap, paths, 0);
    REQUIRE_FALSE(visits.Journeys().empty());
    CHECK(visits.JourneysStamp() != before);
}

TEST_CASE("a visit across a month step continues") {
    const std::shared_ptr<const core::WorldMap> map = VisitMap();
    core::State state{ game::DOMAINS, STATE_SEED };
    static_cast<void>(Residents(state, VISITORS, 0, HOME, MORTAL));
    core::Paths paths{ map };
    game::Travel travel;
    VisitMonth(travel, state, *map, paths, 0);
    std::vector<core::Journey> over;
    std::ranges::copy_if(travel.Journeys(), std::back_inserter(over), [](const core::Journey& journey) {
        return core::EndTick(journey) > MONTH;
    });
    REQUIRE_FALSE(over.empty());

    travel.Finish(MONTH, state);
    VisitMonth(travel, state, *map, paths, MONTH);
    bool continued = true;
    for (const core::Journey& journey : over) {
        const core::StableId npc = journey.members.front();
        const auto led =
            std::ranges::count(travel.Journeys(), npc, [](const core::Journey& kept) { return kept.members.front(); });
        const auto kept =
            std::ranges::find(travel.Journeys(), npc, [](const core::Journey& found) { return found.members.front(); });
        continued = continued && led == 1 && core::StartTick(*kept) == core::StartTick(journey) &&
                    core::EndTick(*kept) == core::EndTick(journey) && ActionOf(state, npc) == game::Action::Travel;
    }
    CHECK(continued);
}

TEST_CASE("departures spread over the month") {
    const std::shared_ptr<const core::WorldMap> map = VisitMap();
    core::State state{ game::DOMAINS, STATE_SEED };
    static_cast<void>(Residents(state, VISITORS, 0, HOME, MORTAL));
    core::Paths paths{ map };
    game::Travel travel;
    VisitMonth(travel, state, *map, paths, MONTH);
    REQUIRE(travel.Journeys().size() == VISITORS);
    const auto [first, last] = std::ranges::minmax_element(travel.Journeys(), {}, [](const core::Journey& journey) {
        return core::StartTick(journey);
    });
    const i64 earliest = core::StartTick(*first);
    const i64 latest = core::StartTick(*last);
    // The month from tick 5,400 runs from day 30 to day 59.
    CHECK(earliest / DAY == 30);
    CHECK(latest / DAY == 59);
    CHECK(latest < 2 * MONTH);
}

TEST_CASE("an unreachable city is never chosen") {
    const std::shared_ptr<const core::WorldMap> map = VisitMap();
    core::Paths paths{ map };
    REQUIRE(paths.To(ISLE, core::WALKING).CostFrom(0) == core::UNREACHABLE);
    CHECK(game::DestinationWeight(*map, ALL_GO, STRONG, core::UNREACHABLE, ISLE) == 0);

    core::State state{ game::DOMAINS, STATE_SEED };
    const std::vector<core::StableId> visitors = Residents(state, VISITORS, 0, HOME, STRONG);
    const std::vector<core::StableId> islanders = Residents(state, VISITORS / 4, ISLE_TILE, ISLE, STRONG);
    const game::Npc islander = state[game::WORLD].Entities().get<game::Npc>(state[game::WORLD].Find(islanders.front()));
    constexpr u64 ANY_DRAW = 0x1234'5678'9abc'def0ULL;
    CHECK_FALSE(game::ChooseDestination(*map, ALL_GO, paths, islander, ANY_DRAW).has_value());

    game::Travel travel;
    VisitMonth(travel, state, *map, paths, 0);
    CHECK(travel.Journeys().size() == VISITORS); // the islanders, who reach nowhere, stay
    const std::size_t toTheIsle = JourneysTo(travel, ISLE, visitors);
    CHECK(toTheIsle == 0);
    CHECK_FALSE(travel.Travelling(islanders.front()));
}

TEST_CASE("an NPC standing where walkers can't step stays home") {
    const std::shared_ptr<const core::WorldMap> map = VisitMap();
    // Shallows, which the base costs cross and walkers can't: its way out is open, its way back would end entering it.
    REQUIRE(map->CostAt(SHALLOWS_TILE) != core::IMPASSABLE_COST);
    REQUIRE(map->CostAt(SHALLOWS_TILE, core::WALKING) == core::IMPASSABLE_COST);

    core::State state{ game::DOMAINS, STATE_SEED };
    static_cast<void>(Residents(state, VISITORS / 2, 0, HOME, MORTAL));
    const std::vector<core::StableId> stranded = Residents(state, VISITORS / 2, SHALLOWS_TILE, HOME, MORTAL);
    core::Paths paths{ map };
    game::Travel travel;
    VisitMonth(travel, state, *map, paths, 0);
    CHECK(travel.Journeys().size() == VISITORS / 2);
    CHECK_FALSE(travel.Travelling(stranded.front()));
    CHECK_FALSE(travel.Travelling(stranded.back()));
}

// A row of the dearest meadow walked at the slowest pace, a step 1,000 * 65,535 ticks: 65 steps fit a leg's 32-bit ticks,
// and the far city lies 66 steps from the home.
constexpr u32 SLOW_STEPS_THAT_FIT = 65;
constexpr u32 SLOW_COLUMNS = SLOW_STEPS_THAT_FIT + 2;
constexpr u16 SLOWEST_PACE = std::numeric_limits<u16>::max();
// Enough people that the far city still pulls across a cost of 66,000, and a reach past it.
constexpr u32 SLOW_PEOPLE = 50'000;
constexpr core::TravelRules SLOW_REACH{ .sharePerMille = 1'000,
                                        .stayMinDays = STAY_MIN,
                                        .stayMaxDays = STAY_MAX,
                                        .reachBase = 100'000,
                                        .reachPerPower = 0,
                                        .cultivatorPower = 5.0F,
                                        .bands = {} };

/// The slow row: SLOW_COLUMNS tiles of meadow costing core::MAX_WALK_COST at SLOWEST_PACE, the home city at its left end
/// and the far one (place 1) at its right.
std::shared_ptr<const core::WorldMap> SlowRow() {
    core::WorldMapSource source;
    source.columns = SLOW_COLUMNS;
    source.rows = 1;
    source.tileSize = TILE;
    source.kinds = { { .name = "meadow", .symbol = '.', .cost = core::MAX_WALK_COST } };
    source.grid.assign(SLOW_COLUMNS, MEADOW);
    source.profiles = { { .key = "slow", .ticksPerCost = SLOWEST_PACE, .kindCosts = { core::MAX_WALK_COST }, .features = {} } };
    source.places = { City("home", { .column = 0, .row = 0 }, SLOW_PEOPLE, EVERYONE),
                      City("far", { .column = SLOW_COLUMNS - 1, .row = 0 }, SLOW_PEOPLE, EVERYONE) };
    source.travel = SLOW_REACH;
    auto built = core::WorldMap::Build(std::move(source));
    INFO((built ? std::string{} : built.error().message));
    REQUIRE(built.has_value());
    return std::make_shared<const core::WorldMap>(*std::move(built));
}

TEST_CASE("an NPC whose visit takes more ticks than a leg counts stays home") {
    const std::shared_ptr<const core::WorldMap> map = SlowRow();
    core::Paths paths{ map };
    const game::Npc resident{ .cell = 0, .home = HOME, .action = game::Action::Rest, .power = MORTAL };
    REQUIRE(game::ChooseDestination(*map, SLOW_REACH, paths, resident, 0) == u16{ 1 });

    core::State state{ game::DOMAINS, STATE_SEED };
    const std::vector<core::StableId> residents = Residents(state, 2, 0, HOME, MORTAL);
    game::Travel travel;
    VisitMonth(travel, state, *map, paths, 0);
    CHECK(travel.Journeys().empty());
    CHECK_FALSE(travel.Travelling(residents.front()));
    CHECK(ActionOf(state, residents.front()) != game::Action::Travel);
}

TEST_CASE("a plan whose leg takes more ticks than a leg counts is refused on load") {
    const std::shared_ptr<const core::WorldMap> map = SlowRow();
    core::Paths paths{ map };
    core::State state{ game::DOMAINS, STATE_SEED };
    const core::StableId npc = Traveller(state);
    const core::VisitPlan plan{
        .members = { npc }, .home = HOME, .destination = 1, .from = 0, .departTick = 0, .stayDays = STAY_DAYS, .seed = 1
    };
    game::Travel travel;
    std::vector<std::byte> bytes;
    core::Writer writer{ bytes };
    writer(std::vector<u64>{}, std::vector<core::VisitPlan>{ plan }, std::vector<core::Journey>{}, u64{ 0 });
    core::Reader reader{ bytes };
    CHECK_FALSE(travel.LoadDelta(reader, game::Travel{}, state, map.get(), &paths));
    CHECK(reader.Failed());
}

TEST_CASE("the draw falls on the first city its share reaches") {
    const std::shared_ptr<const core::WorldMap> map = VisitMap();
    core::Paths paths{ map };
    const game::Npc resident{ .cell = 0, .home = HOME, .action = game::Action::Rest, .power = MORTAL };
    // Near weighs 245 million, far 57.5 million and the isle nothing: the lowest draw picks near, the highest far.
    CHECK(game::ChooseDestination(*map, ALL_GO, paths, resident, 0) == NEAR);
    CHECK(game::ChooseDestination(*map, ALL_GO, paths, resident, std::numeric_limits<u64>::max()) == FAR);
}

TEST_CASE("a visit to the next tile over goes there and comes back") {
    core::WorldMapSource source;
    source.columns = 2;
    source.rows = 1;
    source.tileSize = TILE;
    source.kinds = { { .name = "meadow", .symbol = '.', .cost = MEADOW_COST } };
    source.grid.assign(2, MEADOW);
    source.places = { City("home", { .column = 0, .row = 0 }, PEOPLE, EVERYONE),
                      City("next", { .column = 1, .row = 0 }, PEOPLE, EVERYONE) };
    source.travel = ALL_GO;
    auto built = core::WorldMap::Build(std::move(source));
    REQUIRE(built.has_value());
    const auto map = std::make_shared<const core::WorldMap>(*std::move(built));
    core::State state{ game::DOMAINS, STATE_SEED };
    static_cast<void>(Residents(state, 1, 0, HOME, MORTAL));
    core::Paths paths{ map };
    game::Travel travel;
    VisitMonth(travel, state, *map, paths, 0);
    REQUIRE(travel.Journeys().size() == 1);
    const core::Journey& journey = travel.Journeys().front();
    REQUIRE(journey.parts.size() == 3);
    const bool there = journey.parts[0].leg.tiles == std::vector<u32>{ 0, 1 };
    const bool back = journey.parts[2].leg.tiles == std::vector<u32>{ 1, 0 };
    CHECK(there);
    CHECK(back);
    // One meadow step at the default pace of 16 ticks a cost unit.
    CHECK(core::EndTick(journey.parts[0].leg) - core::StartTick(journey) == MEADOW_COST * 16);
    CHECK(SamePoint(core::Where(*map, journey, core::EndTick(journey)), map->TileCentre(0)));
}

TEST_CASE("a traveller's power picks the last band it reaches") {
    constexpr core::ProfileIndex BAND_ZERO = 1;
    core::TravelRules rules;
    rules.bands = { { .fromPower = 0.0F, .profile = BAND_ZERO }, { .fromPower = 5.0F, .profile = core::WALKING } };
    CHECK(game::ProfileFor(rules, 0.0F) == BAND_ZERO);
    CHECK(game::ProfileFor(rules, 4.99F) == BAND_ZERO); // just short of the second band
    CHECK(game::ProfileFor(rules, 5.0F) == core::WALKING);
    CHECK(game::ProfileFor(rules, 1e30F) == core::WALKING);
    CHECK(game::ProfileFor(rules, std::numeric_limits<f32>::infinity()) == core::WALKING);
    // What no band reaches takes the first, and never reads past the list.
    CHECK(game::ProfileFor(rules, std::numeric_limits<f32>::quiet_NaN()) == BAND_ZERO);
    CHECK(game::ProfileFor(rules, -3.0F) == BAND_ZERO);
    CHECK(game::ProfileFor(rules, -0.0F) == BAND_ZERO);
    CHECK(game::ProfileFor(rules, -std::numeric_limits<f32>::infinity()) == BAND_ZERO);

    // A middle band holds from its own start up to the next one's.
    constexpr core::ProfileIndex MIDDLE = 2;
    rules.bands.insert(rules.bands.begin() + 1, { .fromPower = 1.0F, .profile = MIDDLE });
    CHECK(game::ProfileFor(rules, 0.99F) == BAND_ZERO);
    CHECK(game::ProfileFor(rules, 1.0F) == MIDDLE);
    CHECK(game::ProfileFor(rules, 4.99F) == MIDDLE);
    CHECK(game::ProfileFor(rules, 5.0F) == core::WALKING);

    rules.bands.clear();
    for (const f32 power : { 0.0F, 5.0F, 1e30F, std::numeric_limits<f32>::quiet_NaN(), -3.0F }) {
        CAPTURE(power);
        CHECK(game::ProfileFor(rules, power) == core::WALKING);
    }
}

// The danger map, 9 by 3 tiles of meadow without roads but for a bog in the bottom left corner: the home city at the
// middle row's left end, the destination at its right end, and a danger in the top row's middle, whose reach of 1 flags
// its own tile, the two beside it and the middle row's middle tile. Walking the middle row is the shortest way (8 steps,
// cost 80) but crosses that tile; stepping round it, three steps along the middle row, a diagonal down into the bottom row
// below it and one back up, then three more along the middle row, costs 88. Wary walkers pay 50 more on a flagged tile
// and can't enter the bog, which walkers cross at a price.
constexpr u32 DANGER_COLUMNS = 9;
constexpr u32 DANGER_ROWS = 3;
constexpr u32 DANGER_HOME_TILE = DANGER_COLUMNS;
constexpr u32 BOG_TILE = 2 * DANGER_COLUMNS;
constexpr u8 BOG = 1;
constexpr u16 BOG_COST = 20;
constexpr core::ProfileIndex WARY = 1;
constexpr u16 WARY_DANGER_COST = 50;
constexpr u32 STRAIGHT_COST = 80;
constexpr u32 ROUND_COST = 88;
constexpr f32 WEAK = 1.0F;  // in the wary band
constexpr f32 BOLD = 10.0F; // in the band from 5, which walks
constexpr u32 DANGER_VISITORS = 10;

/// Everyone sets out, reaching `reachBase`; power 0 up to 5 moves WARY, from 5 WALKING.
core::TravelRules DangerRules(u32 reachBase = 1'000) {
    core::TravelRules rules = ALL_GO;
    rules.reachBase = reachBase;
    rules.bands = { { .fromPower = 0.0F, .profile = WARY }, { .fromPower = 5.0F, .profile = core::WALKING } };
    return rules;
}

/// The danger map under `rules`.
std::shared_ptr<const core::WorldMap> DangerMap(const core::TravelRules& rules = DangerRules()) {
    core::WorldMapSource source;
    source.columns = DANGER_COLUMNS;
    source.rows = DANGER_ROWS;
    source.tileSize = TILE;
    source.kinds = { { .name = "meadow", .symbol = '.', .cost = MEADOW_COST },
                     { .name = "bog", .symbol = '~', .cost = BOG_COST } };
    source.grid.assign(static_cast<std::size_t>(DANGER_COLUMNS) * DANGER_ROWS, MEADOW);
    source.grid[BOG_TILE] = BOG;
    source.dangerReach = 1;
    const core::MovementProfile walking{
        .key = "on_foot", .ticksPerCost = core::DEFAULT_TICKS_PER_COST, .kindCosts = { MEADOW_COST, BOG_COST }, .features = {}
    };
    core::MovementProfile wary = walking;
    wary.key = "wary";
    wary.kindCosts[BOG] = core::IMPASSABLE_COST;
    wary.features.danger = WARY_DANGER_COST;
    source.profiles = { walking, wary };
    source.places = {
        City("home", { .column = 0, .row = 1 }, PEOPLE, EVERYONE),
        City("there", { .column = DANGER_COLUMNS - 1, .row = 1 }, PEOPLE, EVERYONE),
        { .key = "cave",
          .kind = core::PlaceKind::Danger,
          .sort = "cave",
          .tile = { .column = DANGER_COLUMNS / 2, .row = 0 },
          .nameKey = "cave",
          .name = {},
          .people = 0,
          .start = false },
    };
    source.travel = rules;
    auto built = core::WorldMap::Build(std::move(source));
    INFO((built ? std::string{} : built.error().message));
    REQUIRE(built.has_value());
    return std::make_shared<const core::WorldMap>(*std::move(built));
}

/// Whether `leg` steps on a tile flagged core::TileFlag::Danger.
bool CrossesDanger(const core::WorldMap& map, const core::Leg& leg) {
    return std::ranges::any_of(leg.tiles, [&map](u32 tile) {
        return (map.FlagsAt(tile) & std::to_underlying(core::TileFlag::Danger)) != 0;
    });
}

/// A month of visits on the danger map from DANGER_VISITORS weak NPCs, then as many bold ones, all on the home's tile;
/// gives the weak, in order.
std::vector<core::StableId> DangerMonth(
    core::State& state,
    game::Travel& travel,
    const core::WorldMap& map,
    core::Paths& paths
) {
    std::vector<core::StableId> weak = Residents(state, DANGER_VISITORS, DANGER_HOME_TILE, HOME, WEAK);
    static_cast<void>(Residents(state, DANGER_VISITORS, DANGER_HOME_TILE, HOME, BOLD));
    VisitMonth(travel, state, map, paths, 0);
    return weak;
}

TEST_CASE("a wary traveller goes round a danger a strong one goes through") {
    const std::shared_ptr<const core::WorldMap> map = DangerMap();
    core::Paths paths{ map };
    REQUIRE(paths.To(DESTINATION, core::WALKING).CostFrom(DANGER_HOME_TILE) == STRAIGHT_COST);
    REQUIRE(paths.To(DESTINATION, WARY).CostFrom(DANGER_HOME_TILE) == ROUND_COST);
    core::State state{ game::DOMAINS, STATE_SEED };
    game::Travel travel;
    const std::vector<core::StableId> weak = DangerMonth(state, travel, *map, paths);
    REQUIRE(travel.Journeys().size() == 2 * DANGER_VISITORS);
    std::size_t round = 0;
    std::size_t through = 0;
    bool carried = true;
    for (const core::Journey& journey : travel.Journeys()) {
        REQUIRE(journey.parts.size() == 3);
        const bool wary = std::ranges::binary_search(weak, journey.members.front());
        const core::ProfileIndex profile = wary ? WARY : core::WALKING;
        carried = carried && journey.parts[0].leg.profile == profile && journey.parts[2].leg.profile == profile;
        const bool crosses = CrossesDanger(*map, journey.parts[0].leg);
        round += wary && !crosses ? 1 : 0;
        through += !wary && crosses ? 1 : 0;
    }
    CHECK(carried);
    CHECK(round == DANGER_VISITORS);
    CHECK(through == DANGER_VISITORS);
}

TEST_CASE("a wary traveller's reach counts its own way's cost") {
    // Reach 85: past the straight way's 80, short of the way round's 88.
    const std::shared_ptr<const core::WorldMap> map = DangerMap(DangerRules(85));
    core::Paths paths{ map };
    paths.Warm(WARY);
    const game::Npc weak{ .cell = DANGER_HOME_TILE, .home = HOME, .action = game::Action::Rest, .power = WEAK };
    const game::Npc bold{ .cell = DANGER_HOME_TILE, .home = HOME, .action = game::Action::Rest, .power = BOLD };
    CHECK_FALSE(game::ChooseDestination(*map, map->Travel(), paths, weak, 0).has_value());
    CHECK(game::ChooseDestination(*map, map->Travel(), paths, bold, 0) == DESTINATION);
}

TEST_CASE("a traveller standing where its own profile can't step stays home, though walkers could") {
    const std::shared_ptr<const core::WorldMap> map = DangerMap();
    REQUIRE(map->CostAt(BOG_TILE, core::WALKING) == BOG_COST);
    REQUIRE(map->CostAt(BOG_TILE, WARY) == core::IMPASSABLE_COST);
    core::State state{ game::DOMAINS, STATE_SEED };
    const std::vector<core::StableId> weak = Residents(state, DANGER_VISITORS, BOG_TILE, HOME, WEAK);
    const std::vector<core::StableId> bold = Residents(state, DANGER_VISITORS, BOG_TILE, HOME, BOLD);
    core::Paths paths{ map };
    game::Travel travel;
    VisitMonth(travel, state, *map, paths, 0);
    CHECK(travel.Journeys().size() == DANGER_VISITORS);
    const bool weakStay = std::ranges::none_of(weak, [&](core::StableId npc) { return travel.Travelling(npc); });
    const bool boldGo = std::ranges::all_of(bold, [&](core::StableId npc) { return travel.Travelling(npc); });
    CHECK(weakStay);
    CHECK(boldGo);
}

TEST_CASE("the month's visits by several profiles are the same on 1 and 4 workers") {
    constexpr u32 MANY_WORKERS = 4;
    // Over two chunks of NPCs, wary and bold in turn, so every chunk routes by both profiles at once.
    constexpr u32 CROWD = (2 * game::MonthStep::CHUNK) + 100;
    const std::shared_ptr<const core::WorldMap> map = DangerMap();
    const auto month = [&map](u32 workers) {
        core::State state{ game::DOMAINS, STATE_SEED };
        for (u32 npc = 0; npc < CROWD; ++npc) {
            static_cast<void>(game::SpawnNpc(state, DANGER_HOME_TILE, HOME, npc % 2 == 0 ? WEAK : BOLD));
        }
        // Fresh paths, so the month itself must build every band's maps before it forks.
        core::Paths paths{ map };
        core::Jobs jobs{ workers };
        game::Travel travel;
        travel.Month(state, *map, paths, jobs, GAME_SEED, VISIT_COUNTER, 0);
        return travel;
    };
    const game::Travel one = month(1);
    const game::Travel many = month(MANY_WORKERS);
    REQUIRE(one.Journeys().size() == CROWD);
    const auto wary = std::ranges::count_if(one.Journeys(), [](const core::Journey& journey) {
        return journey.parts.front().leg.profile == WARY;
    });
    CHECK(wary == CROWD / 2);
    const bool same = Bytes(one) == Bytes(many);
    CHECK(same);
}

TEST_CASE("a raised travel share replaces the map's and the data's hash; data without a map is refused") {
    constexpr u16 RAISED_SHARE = 200;
    core::GameData data{};
    data.world = std::make_shared<const core::WorldMap>(TestMap());
    const std::shared_ptr<const core::WorldMap> before = data.world;
    const u64 hashBefore = data.Hash();
    const std::expected<void, core::Error> raised = game::SetTravelShare(data, RAISED_SHARE);
    REQUIRE(raised.has_value());
    REQUIRE(data.world != nullptr);
    CHECK(data.world->Travel().sharePerMille == RAISED_SHARE);
    CHECK(data.world->Travel().stayMinDays == before->Travel().stayMinDays);
    CHECK(before->Travel().sharePerMille == core::DEFAULT_SHARE_PER_MILLE); // the map read stays as it was
    const u64 hashAfter = data.Hash();
    CHECK(hashAfter != hashBefore);
    core::GameData noMap{};
    const std::expected<void, core::Error> refused = game::SetTravelShare(noMap, RAISED_SHARE);
    REQUIRE_FALSE(refused.has_value());
    CHECK(refused.error().message.contains("world map"));
}

/// `travel` written as its difference from `base`, its journeys rebuilt over `map` and `paths`.
std::vector<std::byte> DeltaBytes(
    const game::Travel& travel,
    const game::Travel& base,
    const core::WorldMap& map,
    core::Paths& paths
) {
    std::vector<std::byte> bytes;
    core::Writer writer{ bytes };
    travel.SaveDelta(writer, base, &map, &paths);
    return bytes;
}

/// A visit from `from` to `destination` along the walking route, `member` alone, leaving on `departTick`.
core::Journey RoutedVisit(
    const core::WorldMap& map,
    core::Paths& paths,
    core::StableId member,
    u32 from,
    u16 destination,
    i64 departTick
) {
    const std::vector<u32> route = core::RouteDown(map, paths.To(destination, core::WALKING), from);
    return test::MadeVisit(map, route, core::WALKING, member, HOME, destination, departTick, STAY_DAYS, 99);
}

TEST_CASE("travel round-trips as its difference from a base, a journey its plan doesn't rebuild written whole") {
    const auto map = std::make_shared<const core::WorldMap>(TestMap());
    core::Paths paths{ map };
    core::State state{ game::DOMAINS, STATE_SEED };
    const core::StableId ended = Traveller(state);
    const core::StableId kept = Traveller(state);
    const core::StableId planned = Traveller(state);
    const core::StableId moved = Traveller(state);
    const core::StableId second = Traveller(state);
    const core::Journey endedVisit = RoutedVisit(*map, paths, ended, 0, DESTINATION, 0);
    const core::Journey keptVisit = RoutedVisit(*map, paths, kept, 0, DESTINATION, 5 * DAY);
    game::Travel base;
    base.Start(endedVisit);
    base.Start(keptVisit);
    game::Travel travel = base;
    travel.Finish(core::EndTick(endedVisit), state); // the base's first journey is over, its second under way
    core::Journey pair = RoutedVisit(*map, paths, planned, 0, DESTINATION, DAY);
    pair.members.push_back(second);
    travel.Start(std::move(pair));
    // Its plan can't see where its first leg sets out from, so its plan rebuilds another journey.
    core::Journey off = RoutedVisit(*map, paths, moved, 0, DESTINATION, 2 * DAY);
    off.parts.front().leg.origin.x += 1.0F;
    REQUIRE(core::PlanOf(off).has_value());
    travel.Start(off);
    const std::vector<std::byte> bytes = DeltaBytes(travel, base, *map, paths);

    std::vector<u64> gone;
    std::vector<core::VisitPlan> plans;
    std::vector<core::Journey> whole;
    core::Reader parts{ bytes };
    parts(gone, plans, whole);
    REQUIRE_FALSE(parts.Failed());
    CHECK(gone == std::vector<u64>{ 0 });
    REQUIRE(plans.size() == 1);
    CHECK(plans.front().members == std::vector<core::StableId>{ planned, second });
    REQUIRE(whole.size() == 1);
    CHECK(whole.front().members.front() == moved);

    game::Travel loaded;
    core::Reader reader{ bytes };
    REQUIRE(loaded.LoadDelta(reader, base, state, map.get(), &paths));
    CHECK(reader.Remaining() == 0);
    const bool sameBytes = Bytes(loaded) == Bytes(travel);
    CHECK(sameBytes);
    CHECK(Hash(loaded) == Hash(travel));
    CHECK(loaded.JournalOf(ended).size() == 1);

    // A table equal to its base writes nothing but empty lists.
    const bool nothing = DeltaBytes(base, base, *map, paths) == std::vector<std::byte>(4 * sizeof(u64));
    CHECK(nothing);

    // The members' months must still match the journeys.
    const core::State resting{ game::DOMAINS, STATE_SEED };
    game::Travel refused;
    refused.Start(RoutedVisit(*map, paths, kept, 0, DESTINATION, 3 * DAY));
    const std::vector<std::byte> before = Bytes(refused);
    core::Reader again{ bytes };
    CHECK_FALSE(refused.LoadDelta(again, base, resting, map.get(), &paths));
    CHECK(again.Failed());
    const bool unchanged = Bytes(refused) == before;
    CHECK(unchanged);
}

TEST_CASE("a difference naming a base journey past the base's, out of order or twice is refused") {
    const auto map = std::make_shared<const core::WorldMap>(TestMap());
    core::Paths paths{ map };
    core::State state{ game::DOMAINS, STATE_SEED };
    const core::StableId first = game::SpawnNpc(state, 0, HOME);
    const core::StableId second = game::SpawnNpc(state, 0, HOME);
    game::Travel base;
    base.Start(RoutedVisit(*map, paths, first, 0, DESTINATION, 0));
    base.Start(RoutedVisit(*map, paths, second, 0, DESTINATION, DAY));
    // Both base journeys gone, as their members are at home: the places named and nothing else.
    const auto loads = [&](const std::vector<u64>& gone) {
        std::vector<std::byte> bytes;
        core::Writer writer{ bytes };
        writer(gone, std::vector<core::VisitPlan>{}, std::vector<core::Journey>{}, u64{ 0 });
        game::Travel travel;
        core::Reader reader{ bytes };
        const bool loaded = travel.LoadDelta(reader, base, state, map.get(), &paths);
        CHECK(loaded != reader.Failed());
        return loaded;
    };
    CHECK(loads({ 0, 1 }));
    CHECK_FALSE(loads({ 0 })); // the second's member would be at home on a journey
    CHECK_FALSE(loads({ 0, 1, 2 }));
    CHECK_FALSE(loads({ 1, 0 }));
    CHECK_FALSE(loads({ 0, 0, 1 }));
}

TEST_CASE("a plan to an unreachable city is refused") {
    const std::shared_ptr<const core::WorldMap> map = VisitMap();
    core::Paths paths{ map };
    REQUIRE(paths.To(ISLE, core::WALKING).CostFrom(0) == core::UNREACHABLE);
    core::State state{ game::DOMAINS, STATE_SEED };
    const core::StableId npc = game::SpawnNpc(state, 0, HOME);
    state[game::WORLD].Entities().get<game::Npc>(state[game::WORLD].Find(npc)).action = game::Action::Travel;

    const core::VisitPlan reachable{
        .members = { npc }, .home = HOME, .destination = NEAR, .from = 0, .departTick = 0, .stayDays = STAY_DAYS, .seed = 1
    };
    // A table without a base holding only the visit `plan` makes, and no journals.
    const auto loads = [&](const core::VisitPlan& plan, core::Paths* routes) {
        game::Travel travel;
        std::vector<std::byte> bytes;
        core::Writer writer{ bytes };
        writer(std::vector<u64>{}, std::vector<core::VisitPlan>{ plan }, std::vector<core::Journey>{}, u64{ 0 });
        core::Reader reader{ bytes };
        const bool loaded = travel.LoadDelta(reader, game::Travel{}, state, map.get(), routes);
        CHECK(loaded != reader.Failed());
        return loaded;
    };
    CHECK(loads(reachable, &paths));
    CHECK_FALSE(loads(reachable, nullptr)); // nothing to route it over

    core::VisitPlan toTheIsle = reachable;
    toTheIsle.destination = ISLE;
    CHECK_FALSE(loads(toTheIsle, &paths));
    core::VisitPlan fromTheIsle = reachable;
    fromTheIsle.from = ISLE_TILE;
    CHECK_FALSE(loads(fromTheIsle, &paths));
    core::VisitPlan wadingIn = reachable;
    wadingIn.from = SHALLOWS_TILE;
    CHECK_FALSE(loads(wadingIn, &paths));
    core::VisitPlan nowhere = reachable;
    nowhere.destination = NO_SUCH_CITY;
    CHECK_FALSE(loads(nowhere, &paths));
    core::VisitPlan offMap = reachable;
    offMap.from = OFF_MAP;
    CHECK_FALSE(loads(offMap, &paths));
    core::VisitPlan nobody = reachable;
    nobody.members.clear();
    CHECK_FALSE(loads(nobody, &paths));
    core::VisitPlan farFuture = reachable;
    farFuture.departTick = std::numeric_limits<i64>::max() - 1;
    CHECK_FALSE(loads(farFuture, &paths));
}

// The world's NPCs of `state` spawned and sent travelling, and a visit plan for each of the first `count`.
struct Travellers {
    core::State state{ game::DOMAINS, STATE_SEED };
    std::vector<core::StableId> npcs;

    explicit Travellers(std::size_t count) {
        for (std::size_t made = 0; made < count; ++made) {
            const core::StableId npc = game::SpawnNpc(state, 0, HOME);
            state[game::WORLD].Entities().get<game::Npc>(state[game::WORLD].Find(npc)).action = game::Action::Travel;
            npcs.push_back(npc);
        }
    }

    [[nodiscard]] static core::VisitPlan PlanFor(core::StableId npc) {
        return {
            .members = { npc }, .home = HOME, .destination = NEAR, .from = 0, .departTick = 0, .stayDays = STAY_DAYS, .seed = 1
        };
    }

    // Whether a delta without a base holding `plans` loads, over `map` and its `paths`; a load that fails fails its reader.
    bool Loads(const std::vector<core::VisitPlan>& plans, const core::WorldMap& map, core::Paths& paths) const {
        game::Travel travel;
        std::vector<std::byte> bytes;
        core::Writer writer{ bytes };
        writer(std::vector<u64>{}, plans, std::vector<core::Journey>{}, u64{ 0 });
        core::Reader reader{ bytes };
        const bool loaded = travel.LoadDelta(reader, game::Travel{}, state, &map, &paths);
        CHECK(loaded != reader.Failed());
        return loaded;
    }
};

TEST_CASE("journeys naming an NPC that isn't there are refused, and one naming an NPC that is there loads") {
    const std::shared_ptr<const core::WorldMap> map = VisitMap();
    core::Paths paths{ map };
    Travellers world(2);
    const core::StableId gone = world.npcs.back();
    world.state.Destroy(gone);
    const std::vector<core::VisitPlan> missing{ Travellers::PlanFor(gone) };
    const bool fits = game::PlansFit(missing, {}, world.state);
    CHECK_FALSE(fits);
    CHECK_FALSE(world.Loads(missing, *map, paths));
    const std::vector<core::VisitPlan> present{ Travellers::PlanFor(world.npcs.front()) };
    const bool presentFits = game::PlansFit(present, {}, world.state);
    CHECK(presentFits);
    CHECK(world.Loads(present, *map, paths));
}

TEST_CASE("more journeys than NPCs are refused") {
    const std::shared_ptr<const core::WorldMap> map = VisitMap();
    core::Paths paths{ map };
    Travellers world(1);
    const core::StableId only = world.npcs.front();
    const std::vector<core::VisitPlan> twice{ Travellers::PlanFor(only), Travellers::PlanFor(only) };
    const bool fits = game::PlansFit(twice, {}, world.state);
    CHECK_FALSE(fits);
    CHECK_FALSE(world.Loads(twice, *map, paths));
    // Nobody named at all, so only the count can refuse them.
    const std::vector<core::VisitPlan> nobody(2);
    const bool nobodyFits = game::PlansFit(nobody, {}, world.state);
    CHECK_FALSE(nobodyFits);
    const std::vector<core::Journey> nobodyWhole(2);
    const bool wholeFits = game::PlansFit({}, nobodyWhole, world.state);
    CHECK_FALSE(wholeFits);
}

TEST_CASE("whole journeys are held to the same fit as plans") {
    Travellers world(2);
    const core::StableId first = world.npcs.front();
    const core::StableId second = world.npcs.back();
    core::Journey journey;
    journey.members = { second };
    const std::vector<core::Journey> whole{ journey };
    const std::vector<core::VisitPlan> plans{ Travellers::PlanFor(first) };
    const bool fits = game::PlansFit(plans, whole, world.state);
    CHECK(fits);

    // A member who is no longer there.
    core::Journey absent;
    absent.members = { core::StableId{ 999'999 } };
    const std::vector<core::Journey> absentWhole{ absent };
    const bool absentFits = game::PlansFit({}, absentWhole, world.state);
    CHECK_FALSE(absentFits);

    // A member a plan already has.
    core::Journey sharing;
    sharing.members = { first };
    const std::vector<core::Journey> sharingWhole{ sharing };
    const bool sharedFits = game::PlansFit(plans, sharingWhole, world.state);
    CHECK_FALSE(sharedFits);
}

TEST_CASE("an NPC in two journeys is refused") {
    const std::shared_ptr<const core::WorldMap> map = VisitMap();
    core::Paths paths{ map };
    Travellers world(2);
    const std::vector<core::VisitPlan> shared{ Travellers::PlanFor(world.npcs.front()),
                                               Travellers::PlanFor(world.npcs.front()) };
    const bool fits = game::PlansFit(shared, {}, world.state);
    CHECK_FALSE(fits);
    CHECK_FALSE(world.Loads(shared, *map, paths));
    const std::vector<core::VisitPlan> apart{ Travellers::PlanFor(world.npcs.front()), Travellers::PlanFor(world.npcs.back()) };
    const bool apartFit = game::PlansFit(apart, {}, world.state);
    CHECK(apartFit);
}

TEST_CASE("journeys naming an NPC that stays home are refused") {
    Travellers world(1);
    world.state[game::WORLD].Entities().get<game::Npc>(world.state[game::WORLD].Find(world.npcs.front())).action =
        game::Action::Rest;
    const std::vector<core::VisitPlan> resting{ Travellers::PlanFor(world.npcs.front()) };
    const bool fits = game::PlansFit(resting, {}, world.state);
    CHECK_FALSE(fits);
}

TEST_CASE("a wary traveller's journey saves as its plan and loads by the same profile") {
    const std::shared_ptr<const core::WorldMap> map = DangerMap();
    core::Paths paths{ map };
    core::State state{ game::DOMAINS, STATE_SEED };
    game::Travel travel;
    static_cast<void>(DangerMonth(state, travel, *map, paths));
    const std::vector<std::byte> bytes = DeltaBytes(travel, game::Travel{}, *map, paths);

    std::vector<u64> gone;
    std::vector<core::VisitPlan> plans;
    std::vector<core::Journey> whole;
    core::Reader parts{ bytes };
    parts(gone, plans, whole);
    REQUIRE_FALSE(parts.Failed());
    CHECK(plans.size() == 2 * DANGER_VISITORS);
    CHECK(whole.empty());
    const auto wary = std::ranges::count(plans, WARY, &core::VisitPlan::profile);
    CHECK(wary == DANGER_VISITORS);

    // Loaded with fresh paths, as a new session's are.
    core::Paths fresh{ map };
    game::Travel loaded;
    core::Reader reader{ bytes };
    REQUIRE(loaded.LoadDelta(reader, game::Travel{}, state, map.get(), &fresh));
    CHECK(reader.Remaining() == 0);
    const bool sameBytes = Bytes(loaded) == Bytes(travel);
    CHECK(sameBytes);
}

} // namespace
