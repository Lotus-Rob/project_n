#include "core/replay.hpp"

#include "build_info.hpp"
#include "core/archive.hpp"
#include "core/assert.hpp"
#include "core/cxx23.hpp" // IWYU pragma: keep
#include "core/log.hpp"
#include "core/profile.hpp"

namespace core {

namespace {

// 2: actions carry their target, ticks their held input; 3: the game data's hash; 4: casts; 5: walk-tos;
// 6: the commit and build beside the version
constexpr u32 REPLAY_FORMAT = 6;
constexpr std::size_t MAX_ACTIONS_PER_TICK = 255; // a tick's count is a byte
constexpr std::size_t MAX_STRING = 255;           // a header string's length is a byte
constexpr std::string_view DIRTY = "-dirty";
constexpr std::string_view UNKNOWN_COMMIT = "unknown"; // what a build without git stamps: any two such builds match

/// Writes `text` as its length (a byte) and characters, cut at the most a length holds.
void WriteString(Writer& archive, std::string_view text) {
    text = text.substr(0, MAX_STRING);
    archive(static_cast<u8>(text.size()));
    for (const char letter : text) {
        archive(letter);
    }
}

/// Reads a string WriteString() wrote.
std::string ReadString(Reader& archive) {
    u8 length = 0;
    archive(length);
    std::string text(length, ' ');
    for (char& letter : text) {
        archive(letter);
    }
    return text;
}

/// What differs between the build that recorded a replay and this one, one clause for each part, or nothing.
std::string Differences(const BuildId& recorded, const BuildId& now) {
    std::string said;
    const auto note = [&said](std::string_view part, const std::string& before, const std::string& after) {
        if (before != after) {
            said += std::format("{}recorded by {} {}, and this game is {}", said.empty() ? "" : "; ", part, before, after);
        }
    };
    note("version", recorded.version, now.version);
    note("commit", recorded.commit, now.commit);
    note("build", recorded.build, now.build);
    return said;
}

/// Actions that end or replace a recording's timeline, and the main thread's news, so none is ever recorded.
bool NeverRecorded(ActionKind kind) {
    return kind == ActionKind::Load || kind == ActionKind::ToggleRecording || kind == ActionKind::PlayReplay ||
           kind == ActionKind::ReloadData || kind == ActionKind::SceneResident || kind == ActionKind::SceneLeft ||
           kind == ActionKind::SceneEntered;
}

/// Whether held input read from a replay could have been sent: finite, each axis within [-1, 1], at most 1 long
/// (with room for live input's rounding).
bool Valid(const HeldInput& held) {
    constexpr f32 MAX_LENGTH_SQUARED = 1.0F + 1e-5F;
    const Vec2 move = held.move;
    return IsFinite(move) && std::abs(move.x) <= 1.0F && std::abs(move.y) <= 1.0F &&
           (move.x * move.x) + (move.y * move.y) <= MAX_LENGTH_SQUARED;
}

/// A tick's held input is written only when it changed since the tick before: a flag byte, then the input.
enum class HeldChange : u8 {
    Same,
    Changed,
};

/// Reads the fields `action`'s kind carries (a select's target, a cast's slot and point, a walk-to's point) into it;
/// fails `archive` on a slot past the last or a point that isn't finite.
void ReadFields(Reader& archive, Action& action) {
    if (action.kind == ActionKind::Select) {
        archive(action.target);
    }
    else if (action.kind == ActionKind::Cast) {
        archive(action.slot, action.point);
        if (std::to_underlying(action.slot) >= SLOTS || !IsFinite(action.point)) {
            archive.Fail();
        }
    }
    else if (action.kind == ActionKind::WalkTo) {
        archive(action.point);
        if (!IsFinite(action.point)) {
            archive.Fail();
        }
    }
}

/// Writes the fields `action`'s kind carries, as ReadFields() reads them.
void WriteFields(Writer& archive, const Action& action) {
    if (action.kind == ActionKind::Select) {
        archive(action.target);
    }
    else if (action.kind == ActionKind::Cast) {
        archive(action.slot, action.point);
    }
    else if (action.kind == ActionKind::WalkTo) {
        archive(action.point);
    }
}

/// Reads the recorded ticks into `actions`, one after another, each tick's first action's index into
/// `tickStarts` and its held input into `held`; fails `archive` on a tick that doesn't fit, more ticks or actions
/// than a replay may hold, an action that can't be in a replay or held input that couldn't be sent. Nothing is
/// reserved from the count read: it is the file's claim, and only the bytes that are there add up.
void ReadTicks(
    Reader& archive,
    std::vector<Action>& actions,
    std::vector<std::size_t>& tickStarts,
    std::vector<HeldInput>& held
) {
    u64 ticks = 0;
    archive(ticks);
    constexpr std::size_t MIN_TICK_BYTES = 2; // its action count and its held-change flag
    if (ticks > archive.Remaining() / MIN_TICK_BYTES || ticks > MAX_REPLAY_TICKS) {
        archive.Fail();
    }
    HeldInput last{};
    for (u64 tick = 0; tick < ticks && !archive.Failed(); ++tick) {
        tickStarts.push_back(actions.size());
        u8 count = 0;
        archive(count);
        for (u8 action = 0; action < count && !archive.Failed(); ++action) {
            u8 kind = 0;
            archive(kind);
            if (kind >= ACTION_KINDS || NeverRecorded(static_cast<ActionKind>(kind))) {
                archive.Fail();
                break;
            }
            if (actions.size() >= MAX_REPLAY_ACTIONS) {
                archive.Fail();
                break;
            }
            Action read{ .kind = static_cast<ActionKind>(kind) };
            ReadFields(archive, read);
            actions.push_back(read);
        }
        HeldChange change = HeldChange::Same;
        archive(change);
        if (change == HeldChange::Changed) {
            archive(last.move);
        }
        if (change > HeldChange::Changed || !Valid(last)) {
            archive.Fail();
        }
        held.push_back(last);
    }
}

} // namespace

Replay::Replay(BuildId build, ReplayLimits limits)
  : m_build(std::move(build))
  , m_limits(limits) {
    // A longer part would be cut when written, and then never equal itself when read: the build would refuse its own replays.
    PN_ASSERT(
        m_build.version.size() <= MAX_STRING && m_build.commit.size() <= MAX_STRING && m_build.build.size() <= MAX_STRING,
        "a build stamp part too long for a replay's header"
    );
}

BuildId ThisBuild() {
    return { .version = PN_GAME_VERSION, .commit = PN_GAME_COMMIT, .build = PN_BUILD };
}

void Replay::StartRecording(std::vector<std::byte> start, u64 dataHash) {
    m_mode = Mode::Recording;
    m_bytes = std::move(start);
    m_dataHash = dataHash;
    m_actions.clear();
    m_tickStarts.clear();
    m_held.clear();
    m_hashes.clear();
}

void Replay::Record(const TickInput& input) {
    PN_PROFILE_ZONE();
    const std::span<const Action> actions = input.actions;
    PN_ASSERT(Recording(), "a tick recorded with no recording under way");
    PN_ASSERT(
        std::ranges::none_of(actions, [](const Action& action) { return NeverRecorded(action.kind); }),
        "a replay control or a load recorded"
    );
    m_tickStarts.push_back(m_actions.size());
    const std::size_t count = std::min(actions.size(), MAX_ACTIONS_PER_TICK);
    if (count < actions.size()) {
        // Playback will diverge from here; the log says why.
        PN_LOG_WARNING(
            "a replay records at most {} actions a tick; {} were dropped", MAX_ACTIONS_PER_TICK, actions.size() - count
        );
    }
    m_actions.insert(m_actions.end(), actions.begin(), actions.begin() + static_cast<std::ptrdiff_t>(count));
    m_held.push_back(input.held);
}

std::string_view Replay::FullBy() const {
    if (m_tickStarts.size() >= m_limits.ticks) {
        return "tick";
    }
    // A tick may add up to MAX_ACTIONS_PER_TICK, and the recording must still read back within the limit.
    if (m_actions.size() + MAX_ACTIONS_PER_TICK > m_limits.actions) {
        return "action";
    }
    return {};
}

void Replay::RecordHash(u64 wallTick, u64 hash) {
    PN_ASSERT(Recording(), "a hash recorded with no recording under way");
    PN_ASSERT(m_hashes.empty() || m_hashes.back().first < wallTick, "replay hashes recorded out of order");
    m_hashes.emplace_back(wallTick, hash);
}

std::vector<std::byte> Replay::FinishRecording() {
    PN_ASSERT(Recording(), "a recording finished with none under way");
    std::vector<std::byte> replay;
    Writer archive{ replay };
    archive(REPLAY_FORMAT);
    WriteString(archive, m_build.version);
    WriteString(archive, m_build.commit);
    WriteString(archive, m_build.build);
    archive(m_dataHash, u64{ m_bytes.size() });
    replay.insert(replay.end(), m_bytes.begin(), m_bytes.end());
    archive(u64{ m_tickStarts.size() });
    HeldInput last{};
    for (std::size_t tick = 0; tick < m_tickStarts.size(); ++tick) {
        const std::size_t end = tick + 1 < m_tickStarts.size() ? m_tickStarts[tick + 1] : m_actions.size();
        archive(static_cast<u8>(end - m_tickStarts[tick]));
        for (std::size_t action = m_tickStarts[tick]; action < end; ++action) {
            archive(m_actions[action].kind);
            WriteFields(archive, m_actions[action]);
        }
        if (m_held[tick] == last) {
            archive(HeldChange::Same);
        }
        else {
            last = m_held[tick];
            archive(HeldChange::Changed, last.move);
        }
    }
    archive(u64{ m_hashes.size() });
    for (const auto& [wallTick, hash] : m_hashes) {
        archive(wallTick, hash);
    }
    m_mode = Mode::Off;
    return replay;
}

std::expected<std::span<const std::byte>, Error> Replay::StartPlaying(std::vector<std::byte> replay, u64 dataHash) {
    Reader archive{ replay };
    u32 format = 0;
    archive(format);
    if (archive.Failed() || format != REPLAY_FORMAT) {
        return std::unexpected{ Error{ .message = std::format("not a replay of format {}", REPLAY_FORMAT) } };
    }
    BuildId recorded;
    recorded.version = ReadString(archive);
    recorded.commit = ReadString(archive);
    recorded.build = ReadString(archive);
    if (archive.Failed()) {
        return std::unexpected{ Error{ .message = "a broken replay: its header is cut short" } };
    }
    if (const std::string differs = Differences(recorded, m_build); !differs.empty()) {
        return std::unexpected{ Error{ .message = differs } };
    }
    u64 recordedDataHash = 0;
    archive(recordedDataHash);
    if (!archive.Failed() && recordedDataHash != dataHash) {
        return std::unexpected{ Error{ .message = "recorded under other game data (assets/data/ changed since)" } };
    }
    u64 startBytes = 0;
    archive(startBytes);
    if (archive.Failed() || startBytes > archive.Remaining()) {
        return std::unexpected{ Error{ .message = "a broken replay: its start state is cut short" } };
    }
    const std::size_t startOffset = replay.size() - archive.Remaining();
    archive.Skip(static_cast<std::size_t>(startBytes));

    std::vector<Action> actions;
    std::vector<std::size_t> tickStarts;
    std::vector<HeldInput> held;
    ReadTicks(archive, actions, tickStarts, held);
    std::vector<std::pair<u64, u64>> hashes;
    u64 hashCount = 0;
    archive(hashCount);
    if (hashCount > archive.Remaining() / (2 * sizeof(u64))) {
        archive.Fail();
    }
    for (u64 i = 0; i < hashCount && !archive.Failed(); ++i) {
        u64 wallTick = 0;
        u64 hash = 0;
        archive(wallTick, hash);
        if (!hashes.empty() && hashes.back().first >= wallTick) {
            archive.Fail();
        }
        hashes.emplace_back(wallTick, hash);
    }
    if (archive.Failed() || archive.Remaining() != 0) {
        return std::unexpected{ Error{ .message = "a broken replay: its ticks or hashes don't add up" } };
    }

    m_unverified = recorded.commit.ends_with(DIRTY) || recorded.commit == UNKNOWN_COMMIT;
    if (m_unverified) {
        PN_LOG_WARNING(
            "this replay's build ({}) doesn't name its code exactly, so it may diverge though it matches", recorded.commit
        );
    }
    m_mode = Mode::Playing;
    m_bytes = std::move(replay);
    m_start = std::span<const std::byte>{ m_bytes }.subspan(startOffset, static_cast<std::size_t>(startBytes));
    m_actions = std::move(actions);
    m_tickStarts = std::move(tickStarts);
    m_held = std::move(held);
    m_hashes = std::move(hashes);
    m_next = 0;
    m_nextHash = 0;
    m_matched = 0;
    return m_start;
}

TickInput Replay::Next() {
    PN_PROFILE_ZONE();
    PN_ASSERT(Playing() && !AtEnd(), "a replay tick fed with none left");
    const std::size_t begin = m_tickStarts[m_next];
    const std::size_t end = m_next + 1 < m_tickStarts.size() ? m_tickStarts[m_next + 1] : m_actions.size();
    return { .actions = std::span<const Action>{ m_actions }.subspan(begin, end - begin), .held = m_held[m_next++] };
}

HashCheck Replay::CheckHash(u64 wallTick, u64 hash) {
    PN_PROFILE_ZONE();
    while (m_nextHash < m_hashes.size() && m_hashes[m_nextHash].first < wallTick) {
        ++m_nextHash; // a hash recorded at a tick playback didn't check; can't happen with the same timeline
    }
    if (m_nextHash == m_hashes.size() || m_hashes[m_nextHash].first != wallTick) {
        return HashCheck::None;
    }
    const bool matches = m_hashes[m_nextHash++].second == hash;
    m_matched += matches ? 1 : 0;
    return matches ? HashCheck::Match : HashCheck::Diverged;
}

void Replay::StopPlaying() {
    m_mode = Mode::Off;
    m_unverified = false;
    m_start = {};
}

} // namespace core
