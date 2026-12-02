#include "core/archive.hpp"
#include "core/cxx23.hpp" // IWYU pragma: keep
#include "core/replay.hpp"

#include <doctest/doctest.h>

namespace {

// The build every replay here is recorded and played by: clean, so a dirty tree logs nothing in these tests.
core::BuildId CleanBuild() {
    return { .version = "1.2.3", .commit = "0123456789ab", .build = "test-arch cc debug" };
}

constexpr u64 FIRST_HASH = 0xabc;
constexpr u64 SECOND_HASH = 0xdef;
constexpr u64 SECOND_HASH_TICK = 2 * core::REPLAY_HASH_TICKS;

std::vector<std::byte> Start() {
    constexpr u32 STATE = 42;
    std::vector<std::byte> start;
    core::Writer writer{ start };
    writer(STATE);
    return start;
}

// A recording of three ticks (a pause, nothing, a resume and a save) with hashes at two ticks.
std::vector<std::byte> Recorded() {
    core::Replay replay{ CleanBuild() };
    replay.StartRecording(Start());
    const std::array<core::Action, 1> pause{ { { .kind = core::ActionKind::Pause } } };
    const std::array<core::Action, 2> resumeAndSave{ { { .kind = core::ActionKind::TogglePause },
                                                       { .kind = core::ActionKind::Save } } };
    replay.Record({ .actions = pause });
    replay.Record({});
    replay.Record({ .actions = resumeAndSave });
    replay.RecordHash(core::REPLAY_HASH_TICKS, FIRST_HASH);
    replay.RecordHash(SECOND_HASH_TICK, SECOND_HASH);
    return replay.FinishRecording();
}

std::vector<core::ActionKind> Kinds(std::span<const core::Action> actions) {
    std::vector<core::ActionKind> kinds;
    for (const core::Action& action : actions) {
        kinds.push_back(action.kind);
    }
    return kinds;
}

TEST_CASE("a replay plays back its start state and each tick's actions in order") {
    core::Replay replay{ CleanBuild() };
    const auto start = replay.StartPlaying(Recorded());
    REQUIRE(start.has_value());
    CHECK(replay.Playing());
    const std::vector<std::byte> expected = Start();
    const bool sameStart = std::ranges::equal(*start, expected);
    CHECK(sameStart);
    CHECK(Kinds(replay.Next().actions) == std::vector{ core::ActionKind::Pause });
    CHECK(replay.Next().actions.empty());
    CHECK(Kinds(replay.Next().actions) == std::vector{ core::ActionKind::TogglePause, core::ActionKind::Save });
    CHECK(replay.AtEnd());
}

TEST_CASE("a replay's hashes match, mismatch, or aren't there") {
    core::Replay replay{ CleanBuild() };
    const auto started = replay.StartPlaying(Recorded());
    REQUIRE(started.has_value());
    CHECK(replay.HashCount() == 2);
    CHECK(replay.CheckHash(1, FIRST_HASH) == core::HashCheck::None);
    CHECK(replay.CheckHash(core::REPLAY_HASH_TICKS, FIRST_HASH) == core::HashCheck::Match);
    CHECK(replay.CheckHash(SECOND_HASH_TICK, FIRST_HASH) == core::HashCheck::Diverged);
    CHECK(replay.Matched() == 1);
}

TEST_CASE("a truncated replay is refused, and nothing plays") {
    constexpr std::size_t CUT = 3;
    std::vector<std::byte> replay = Recorded();
    replay.resize(replay.size() - CUT);
    core::Replay player{ CleanBuild() };
    const auto started = player.StartPlaying(std::move(replay));
    CHECK_FALSE(started.has_value());
    CHECK_FALSE(player.Playing());
}

TEST_CASE("a replay from another version of the game is refused") {
    constexpr std::size_t VERSION_START = sizeof(u32) + sizeof(u8); // after the format and the version's length
    std::vector<std::byte> replay = Recorded();
    replay[VERSION_START] = std::byte{ '9' };
    core::Replay player{ CleanBuild() };
    const auto started = player.StartPlaying(std::move(replay));
    REQUIRE_FALSE(started.has_value());
    CHECK(started.error().message.find("version") != std::string::npos);
}

// How many bytes a replay's header takes: the format and the three build strings, each a length byte and its letters.
std::size_t HeaderSize(std::span<const std::byte> replay) {
    std::size_t size = sizeof(u32);
    for (u8 part = 0; part < 3; ++part) {
        size += sizeof(u8) + std::to_integer<std::size_t>(replay[size]);
    }
    return size;
}

// Where the first tick's first action's kind byte is in `replay`, one that Start() began: after the format, the
// version, commit and build (each a length byte and its letters), the data hash (u64), the start state's size (u64) and bytes,
// the tick count (u64) and the tick's action count (u8).
std::size_t FirstKindAt(const std::vector<std::byte>& replay) {
    return HeaderSize(replay) + sizeof(u64) + sizeof(u64) + Start().size() + sizeof(u64) + sizeof(u8);
}

TEST_CASE("a replay recorded by another commit is refused, naming the commit") {
    core::Replay recording{ core::BuildId{
        .version = CleanBuild().version, .commit = "aaaaaaaaaaaa", .build = CleanBuild().build } };
    recording.StartRecording(Start());
    core::Replay player{ CleanBuild() };
    const auto started = player.StartPlaying(recording.FinishRecording());
    REQUIRE_FALSE(started.has_value());
    CHECK(started.error().message == "recorded by commit aaaaaaaaaaaa, and this game is 0123456789ab");
    CHECK_FALSE(player.Playing());
}

TEST_CASE("a replay recorded by another build string is refused, naming the build") {
    core::Replay recording{ core::BuildId{
        .version = CleanBuild().version, .commit = CleanBuild().commit, .build = "other-arch gcc debug" } };
    recording.StartRecording(Start());
    core::Replay player{ CleanBuild() };
    const auto started = player.StartPlaying(recording.FinishRecording());
    REQUIRE_FALSE(started.has_value());
    CHECK(started.error().message == "recorded by build other-arch gcc debug, and this game is test-arch cc debug");
}

// Whether a replay recorded and played by `build` plays, and whether the player calls it unverified.
struct PlaysAs {
    bool plays = false;
    bool unverified = false;
};

PlaysAs PlayOwnBuild(const core::BuildId& build) {
    core::Replay recording{ build };
    recording.StartRecording(Start());
    core::Replay player{ build };
    PlaysAs result;
    result.plays = player.StartPlaying(recording.FinishRecording()).has_value();
    result.unverified = player.Unverified();
    return result;
}

TEST_CASE("a replay of a clean build plays, a dirty or unknown commit's too but unverified") {
    const PlaysAs clean = PlayOwnBuild(CleanBuild());
    CHECK(clean.plays);
    CHECK_FALSE(clean.unverified);
    const PlaysAs dirty = PlayOwnBuild({ .version = CleanBuild().version, .commit = "x-dirty", .build = CleanBuild().build });
    CHECK(dirty.plays);
    CHECK(dirty.unverified);
    const PlaysAs unknown = PlayOwnBuild({ .version = CleanBuild().version, .commit = "unknown", .build = CleanBuild().build });
    CHECK(unknown.plays);
    CHECK(unknown.unverified);
}

TEST_CASE("a replay recorded under a build stamp longer than a header string holds plays under the same build") {
    constexpr std::size_t LONG_COMMIT = 300;
    const core::BuildId build{ .version = CleanBuild().version,
                               .commit = std::string(LONG_COMMIT, 'c'),
                               .build = CleanBuild().build };
    CHECK(PlayOwnBuild(build).plays);
}

TEST_CASE("a refused replay of a dirty build is not called unverified") {
    const core::BuildId dirty{ .version = CleanBuild().version, .commit = "x-dirty", .build = CleanBuild().build };
    core::Replay recording{ dirty };
    recording.StartRecording(Start(), 1);
    core::Replay player{ dirty };
    const auto started = player.StartPlaying(recording.FinishRecording(), 2); // other game data
    CHECK_FALSE(started.has_value());
    CHECK_FALSE(player.Unverified());
}

TEST_CASE("a replay naming an action that doesn't exist is refused") {
    std::vector<std::byte> replay = Recorded();
    const std::size_t firstKindAt = FirstKindAt(replay);
    REQUIRE(replay.at(firstKindAt) == std::byte{ std::to_underlying(core::ActionKind::Pause) });
    replay.at(firstKindAt) = std::byte{ core::ACTION_KINDS };
    core::Replay player{ CleanBuild() };
    const auto started = player.StartPlaying(std::move(replay));
    CHECK_FALSE(started.has_value());
}

TEST_CASE("a replay records at most 255 actions a tick") {
    constexpr std::size_t SENT = 300;
    constexpr std::size_t KEPT = 255;
    core::Replay recording{ CleanBuild() };
    recording.StartRecording(Start());
    const std::vector<core::Action> many(SENT, core::Action{ .kind = core::ActionKind::Pause });
    recording.Record({ .actions = many });
    core::Replay player{ CleanBuild() };
    const auto started = player.StartPlaying(recording.FinishRecording());
    REQUIRE(started.has_value());
    CHECK(player.Next().actions.size() == KEPT);
}

constexpr core::HeldInput HELD_RIGHT{ .move = { .x = 1.0F, .y = 0.0F } };
constexpr core::HeldInput HELD_UP{ .move = { .x = 0.0F, .y = -0.5F } };

// A recording of held input over four ticks (right, right, up, nothing) and a select in the second.
std::vector<std::byte> RecordedHeld() {
    constexpr core::StableId TARGET{ 7 };
    core::Replay replay{ CleanBuild() };
    replay.StartRecording(Start());
    const std::array<core::Action, 1> select{ { { .kind = core::ActionKind::Select, .target = TARGET } } };
    replay.Record({ .actions = {}, .held = HELD_RIGHT });
    replay.Record({ .actions = select, .held = HELD_RIGHT });
    replay.Record({ .actions = {}, .held = HELD_UP });
    replay.Record({});
    return replay.FinishRecording();
}

TEST_CASE("a replay plays back each tick's held input and a select's target") {
    constexpr core::StableId TARGET{ 7 };
    core::Replay replay{ CleanBuild() };
    const bool started = replay.StartPlaying(RecordedHeld()).has_value();
    REQUIRE(started);
    CHECK(replay.Next().held == HELD_RIGHT);
    const core::TickInput second = replay.Next();
    CHECK(second.held == HELD_RIGHT);
    REQUIRE(second.actions.size() == 1);
    CHECK(second.actions[0].target == TARGET);
    CHECK(replay.Next().held == HELD_UP);
    CHECK(replay.Next().held == core::HeldInput{});
}

TEST_CASE("a replay writes held input only on the ticks it changes") {
    constexpr std::size_t CHANGES = 3; // right, up, nothing
    constexpr std::size_t HELD_BYTES = sizeof(core::HeldInput);
    core::Replay unchanged{ CleanBuild() };
    unchanged.StartRecording(Start());
    for (u32 tick = 0; tick < 4; ++tick) {
        unchanged.Record({});
    }
    constexpr std::size_t SELECT_BYTES = sizeof(u8) + sizeof(core::StableId);
    CHECK(RecordedHeld().size() == unchanged.FinishRecording().size() + (CHANGES * HELD_BYTES) + SELECT_BYTES);
}

// Recorded() with its first action's kind changed to `kind`.
std::vector<std::byte> RecordedWithFirstKind(core::ActionKind kind) {
    std::vector<std::byte> replay = Recorded();
    const std::size_t firstKindAt = FirstKindAt(replay);
    REQUIRE(replay.at(firstKindAt) == std::byte{ std::to_underlying(core::ActionKind::Pause) });
    replay.at(firstKindAt) = std::byte{ std::to_underlying(kind) };
    return replay;
}

TEST_CASE("a replay holding a load, new game data, a resident scene or a scene report, which are never recorded, is refused") {
    for (const core::ActionKind kind : { core::ActionKind::Load,
                                         core::ActionKind::ReloadData,
                                         core::ActionKind::SceneResident,
                                         core::ActionKind::SceneLeft,
                                         core::ActionKind::SceneEntered }) {
        core::Replay player{ CleanBuild() };
        const auto started = player.StartPlaying(RecordedWithFirstKind(kind));
        CHECK_FALSE(started.has_value());
    }
}

TEST_CASE("a replay plays only under the game data it was recorded with") {
    constexpr u64 DATA_HASH = 0x1234;
    core::Replay recording{ CleanBuild() };
    recording.StartRecording(Start(), DATA_HASH);
    recording.Record({});
    const std::vector<std::byte> replay = recording.FinishRecording();
    core::Replay other{ CleanBuild() };
    const auto underOtherData = other.StartPlaying(replay, DATA_HASH + 1);
    REQUIRE_FALSE(underOtherData.has_value());
    CHECK(underOtherData.error().message.contains("other game data"));
    core::Replay same{ CleanBuild() };
    const auto underSameData = same.StartPlaying(replay, DATA_HASH);
    CHECK(underSameData.has_value());
}

// Where Recorded()'s fields lie in its bytes.
struct Layout {
    std::size_t startSize = 0; // the start state's byte count
    std::size_t tickCount = 0;
    std::size_t hashCount = 0;
    std::size_t secondHashTick = 0;
};

Layout Locate(std::span<const std::byte> replay) {
    constexpr std::size_t TICK_BYTES = 9; // Recorded()'s ticks: 1 + 1 action + 1, 1 + 0 + 1, 1 + 2 + 1
    constexpr std::size_t HASH_BYTES = 2 * sizeof(u64);
    Layout layout;
    layout.startSize = HeaderSize(replay) + sizeof(u64); // after the data hash
    layout.tickCount = layout.startSize + sizeof(u64) + Start().size();
    layout.hashCount = layout.tickCount + sizeof(u64) + TICK_BYTES;
    layout.secondHashTick = layout.hashCount + sizeof(u64) + HASH_BYTES;
    return layout;
}

void Put(std::vector<std::byte>& bytes, std::size_t offset, u64 value) {
    const auto raw = std::bit_cast<std::array<std::byte, sizeof(u64)>>(value);
    std::ranges::copy(raw, bytes.begin() + static_cast<std::ptrdiff_t>(offset));
}

// Whether a replay player refuses `replay` and stays stopped.
bool Refused(std::vector<std::byte> replay) {
    core::Replay player{ CleanBuild() };
    const auto started = player.StartPlaying(std::move(replay));
    return !started.has_value() && !player.Playing();
}

constexpr u64 HUGE_COUNT = 1'000'000'000;

TEST_CASE("a replay whose start state runs past its end is refused") {
    std::vector<std::byte> replay = Recorded();
    Put(replay, Locate(replay).startSize, HUGE_COUNT);
    const bool refused = Refused(std::move(replay));
    CHECK(refused);
}

TEST_CASE("a replay claiming more ticks than it holds is refused") {
    std::vector<std::byte> replay = Recorded();
    Put(replay, Locate(replay).tickCount, HUGE_COUNT);
    const bool refused = Refused(std::move(replay));
    CHECK(refused);
}

TEST_CASE("a replay claiming more ticks than its bytes hold is refused") {
    constexpr u64 TICKS = 1'000'000'000;
    std::vector<std::byte> replay = Recorded();
    Put(replay, Locate(replay).tickCount, TICKS);
    // Padded so that there are bytes after the count, but far fewer than the ticks claimed.
    replay.resize(replay.size() + 4096);
    const bool refused = Refused(std::move(replay));
    CHECK(refused);
}

// A well-formed replay of `ticks` ticks holding `actions` Pause actions between them, 255 to a tick as far as they go,
// with no hashes: what a recording that long would write.
std::vector<std::byte> Forged(u64 ticks, u64 actions) {
    constexpr u64 PER_TICK = 255;
    core::Replay empty{ CleanBuild() };
    empty.StartRecording(Start());
    const std::vector<std::byte> bare = empty.FinishRecording();
    std::vector<std::byte> replay(bare.begin(), bare.begin() + static_cast<std::ptrdiff_t>(Locate(bare).tickCount));
    core::Writer writer{ replay };
    writer(ticks);
    for (u64 tick = 0; tick < ticks; ++tick) {
        const u64 count = std::min(PER_TICK, actions);
        actions -= count;
        writer(static_cast<u8>(count));
        for (u64 action = 0; action < count; ++action) {
            writer(core::ActionKind::Pause);
        }
        writer(u8{ 0 }); // the held input is unchanged
    }
    writer(u64{ 0 });
    return replay;
}

// Whether a player plays `replay`.
bool Plays(std::vector<std::byte> replay) {
    core::Replay player{ CleanBuild() };
    return player.StartPlaying(std::move(replay)).has_value();
}

TEST_CASE("a replay of the most ticks plays, and one tick more is refused") {
    const bool atLimit = Plays(Forged(core::MAX_REPLAY_TICKS, 0));
    CHECK(atLimit);
    const bool pastLimit = Plays(Forged(core::MAX_REPLAY_TICKS + 1, 0));
    CHECK_FALSE(pastLimit);
}

TEST_CASE("a replay of the most actions plays, and one action more is refused") {
    constexpr u64 PER_TICK = 255;
    constexpr u64 TICKS = (core::MAX_REPLAY_ACTIONS / PER_TICK) + 1; // the last tick holds the rest
    const bool atLimit = Plays(Forged(TICKS, core::MAX_REPLAY_ACTIONS));
    CHECK(atLimit);
    const bool pastLimit = Plays(Forged(TICKS, core::MAX_REPLAY_ACTIONS + 1));
    CHECK_FALSE(pastLimit);
}

TEST_CASE("a recording is full at its tick limit, or when a tick could pass its action limit") {
    core::Replay byTicks{ CleanBuild(), { .ticks = 2 } };
    byTicks.StartRecording(Start());
    byTicks.Record({});
    CHECK_FALSE(byTicks.Full());
    byTicks.Record({});
    CHECK(byTicks.Full());
    CHECK(byTicks.FullBy() == "tick");
    core::Replay byActions{ CleanBuild(), { .actions = 400 } };
    byActions.StartRecording(Start());
    const std::vector<core::Action> many(100, core::Action{ .kind = core::ActionKind::Pause });
    byActions.Record({ .actions = many });
    CHECK_FALSE(byActions.Full());
    byActions.Record({ .actions = many });
    CHECK(byActions.FullBy() == "action");
}

TEST_CASE("a replay claiming more hashes than it holds is refused") {
    std::vector<std::byte> replay = Recorded();
    Put(replay, Locate(replay).hashCount, HUGE_COUNT);
    const bool refused = Refused(std::move(replay));
    CHECK(refused);
}

TEST_CASE("a replay whose hashes don't go forward in wall ticks is refused") {
    std::vector<std::byte> replay = Recorded();
    Put(replay, Locate(replay).secondHashTick, core::REPLAY_HASH_TICKS);
    const bool refused = Refused(std::move(replay));
    CHECK(refused);
}

TEST_CASE("a replay with bytes after its hashes is refused") {
    constexpr std::byte EXTRA{ 1 };
    std::vector<std::byte> replay = Recorded();
    replay.push_back(EXTRA);
    const bool refused = Refused(std::move(replay));
    CHECK(refused);
}

TEST_CASE("a replay holding held input out of range is refused") {
    std::vector<std::byte> replay = RecordedHeld();
    // After the data hash and the start state, the first tick: no actions, the change flag, then x.
    const std::size_t firstX = FirstKindAt(replay) + sizeof(u8);
    const auto raw = std::bit_cast<std::array<std::byte, sizeof(f32)>>(std::numeric_limits<f32>::quiet_NaN());
    f32 recordedX = 0.0F;
    core::Reader reader{ std::span{ replay }.subspan(firstX) };
    reader(recordedX);
    REQUIRE(recordedX == HELD_RIGHT.move.x);
    std::ranges::copy(raw, replay.begin() + static_cast<std::ptrdiff_t>(firstX));
    const bool refused = Refused(std::move(replay));
    CHECK(refused);
}

TEST_CASE("a replay holding a move longer than 1 is refused") {
    constexpr core::HeldInput DIAGONAL{ .move = { .x = 1.0F, .y = 1.0F } }; // each component in range, 1.41 long
    core::Replay recorder{ CleanBuild() };
    recorder.StartRecording(Start());
    recorder.Record({ .actions = {}, .held = DIAGONAL });
    const bool refused = Refused(recorder.FinishRecording());
    CHECK(refused);
}

TEST_CASE("the layout these tests edit is Recorded()'s") {
    const std::vector<std::byte> replay = Recorded();
    const Layout layout = Locate(replay);
    core::Reader reader{ std::span{ replay }.subspan(layout.secondHashTick) };
    u64 secondTick = 0;
    reader(secondTick);
    CHECK(secondTick == SECOND_HASH_TICK);
}

// A recording of one tick holding a cast of `slot` at `point`.
std::vector<std::byte> RecordedCast(core::Slot slot, core::Vec2 point) {
    core::Replay replay{ CleanBuild() };
    replay.StartRecording(Start());
    const std::array<core::Action, 1> cast{ { { .kind = core::ActionKind::Cast, .slot = slot, .point = point } } };
    replay.Record({ .actions = cast });
    return replay.FinishRecording();
}

TEST_CASE("a cast's slot and point play back bit for bit") {
    constexpr core::Vec2 POINT{ .x = -123.456F, .y = 0.1F };
    core::Replay player{ CleanBuild() };
    const auto started = player.StartPlaying(RecordedCast(core::Slot::Special3, POINT));
    REQUIRE(started.has_value());
    const core::TickInput tick = player.Next();
    REQUIRE(tick.actions.size() == 1);
    CHECK(tick.actions[0].kind == core::ActionKind::Cast);
    CHECK(tick.actions[0].slot == core::Slot::Special3);
    CHECK(std::bit_cast<u64>(tick.actions[0].point) == std::bit_cast<u64>(POINT));
}

TEST_CASE("a replay with a cast in a slot past the last, or at a non-finite point, is refused") {
    constexpr core::Vec2 POINT{ .x = 1.0F, .y = 2.0F };
    // The slot byte follows the cast's kind, which is the first tick's first action.
    std::vector<std::byte> past = RecordedCast(core::Slot::Generator, POINT);
    const std::size_t kindAt = FirstKindAt(past);
    REQUIRE(past.at(kindAt) == std::byte{ std::to_underlying(core::ActionKind::Cast) });
    past.at(kindAt + 1) = std::byte{ core::SLOTS };
    core::Replay pastPlayer{ CleanBuild() };
    const bool pastPlays = pastPlayer.StartPlaying(std::move(past)).has_value(); // named: MSVC's C4866
    CHECK_FALSE(pastPlays);
    core::Replay nanPlayer{ CleanBuild() };
    const f32 nan = std::numeric_limits<f32>::quiet_NaN();
    const bool nanPlays = nanPlayer.StartPlaying(RecordedCast(core::Slot::Generator, { .x = nan, .y = 0.0F })).has_value();
    CHECK_FALSE(nanPlays);
    core::Replay infinitePlayer{ CleanBuild() };
    const f32 infinity = std::numeric_limits<f32>::infinity();
    const bool infinitePlays =
        infinitePlayer.StartPlaying(RecordedCast(core::Slot::Generator, { .x = 0.0F, .y = infinity })).has_value();
    CHECK_FALSE(infinitePlays);
    core::Replay lastPlayer{ CleanBuild() };
    const bool lastPlays = lastPlayer.StartPlaying(RecordedCast(core::Slot::Ultimate, POINT)).has_value();
    CHECK(lastPlays);
}

// A recording of one tick holding a walk-to towards `point`.
std::vector<std::byte> RecordedWalkTo(core::Vec2 point) {
    core::Replay replay{ CleanBuild() };
    replay.StartRecording(Start());
    const std::array<core::Action, 1> walk{ { { .kind = core::ActionKind::WalkTo, .point = point } } };
    replay.Record({ .actions = walk });
    return replay.FinishRecording();
}

TEST_CASE("a walk-to's point plays back bit for bit, and one at a non-finite point is refused") {
    constexpr core::Vec2 POINT{ .x = 12'345.678F, .y = -0.25F };
    core::Replay player{ CleanBuild() };
    const auto started = player.StartPlaying(RecordedWalkTo(POINT));
    REQUIRE(started.has_value());
    const core::TickInput tick = player.Next();
    REQUIRE(tick.actions.size() == 1);
    CHECK(tick.actions[0].kind == core::ActionKind::WalkTo);
    CHECK(std::bit_cast<u64>(tick.actions[0].point) == std::bit_cast<u64>(POINT));
    core::Replay nanPlayer{ CleanBuild() };
    const f32 nan = std::numeric_limits<f32>::quiet_NaN();
    const bool nanPlays = nanPlayer.StartPlaying(RecordedWalkTo({ .x = 0.0F, .y = nan })).has_value(); // named: MSVC's C4866
    CHECK_FALSE(nanPlays);
    core::Replay infinitePlayer{ CleanBuild() };
    const f32 infinity = std::numeric_limits<f32>::infinity();
    const bool infinitePlays = infinitePlayer.StartPlaying(RecordedWalkTo({ .x = -infinity, .y = 0.0F })).has_value();
    CHECK_FALSE(infinitePlays);
}

} // namespace
