#pragma once

/// @file
/// @ingroup core
/// Replays: a recording is a start state and then, for every wall
/// tick, the actions that tick took, with a hash of the state every REPLAY_HASH_TICKS wall ticks;
/// playing it back feeds those actions in again and checks the hashes, so a divergence shows
/// within a second of where it starts. Bytes in memory only: reading and writing the file is
/// core::Saves's job, and deciding when is core::Logic's.

#include "core/error.hpp"
#include "core/frame.hpp"
#include "core/types.hpp"

#include <cstddef>
#include <expected>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace core {

/// A hash of the state is recorded and checked on every wall tick divisible by this: once a second.
inline constexpr u64 REPLAY_HASH_TICKS = 60;

/// The longest recording: eight hours of wall ticks.
inline constexpr u64 MAX_REPLAY_TICKS = 8ULL * 60 * 60 * TICKS_PER_SECOND;

/// The most actions a recording holds, and a replay may claim.
inline constexpr u64 MAX_REPLAY_ACTIONS = MAX_REPLAY_TICKS;

/// The build a replay was recorded by: it plays only under the same one, since another may simulate differently.
struct BuildId {
    std::string version; ///< The game's version (xmake.lua's set_version).
    std::string commit;  ///< The commit it was built at, "-dirty" after local changes.
    std::string build;   ///< Platform, architecture, toolchain and mode.
};

/// The build this code is.
[[nodiscard]] BuildId ThisBuild();

/// How long a recording may grow; the defaults are the format's limits, smaller ones are for tests.
struct ReplayLimits {
    u64 ticks = MAX_REPLAY_TICKS;     ///< Wall ticks a recording holds.
    u64 actions = MAX_REPLAY_ACTIONS; ///< Actions a recording holds.
};

/// What a hash check during playback found.
enum class HashCheck : u8 {
    None,     ///< Nothing was recorded at this tick.
    Match,    ///< The state hashes as it did when recorded.
    Diverged, ///< It doesn't: the game has left the recorded timeline.
};

/// One replay, being recorded, being played, or neither.
class Replay {
public:
    /// A replay that stamps recordings with `build` (each of its parts at most 255 characters, the most a header
    /// holds) and plays only replays of that same build, and counts a recording full at `limits`.
    explicit Replay(BuildId build = ThisBuild(), ReplayLimits limits = {});

    /// Whether a recording is under way.
    [[nodiscard]] bool Recording() const {
        return m_mode == Mode::Recording;
    }

    /// Whether a replay is being played.
    [[nodiscard]] bool Playing() const {
        return m_mode == Mode::Playing;
    }

    /// Starts a recording from `start`, the state as its owner serialised it at this tick (core::Logic
    /// writes its own state, the tick counters and the simulation's); the next Record() is the
    /// following wall tick, under game data hashing to `dataHash` (GameData::Hash). Drops a
    /// recording or playback under way.
    void StartRecording(std::vector<std::byte> start, u64 dataHash = 0);

    /// Records the input of the next wall tick: its actions, in order, at most 255 (any more are
    /// dropped with a warning, and playback diverges from there), and its held input. Never a Load,
    /// ToggleRecording, PlayReplay or ReloadData, which end or replace the recorded timeline, nor a
    /// SceneResident, SceneLeft or SceneEntered, which are the main thread's and no tick's.
    void Record(const TickInput& input);

    /// Whether the recording can take no more ticks: it holds its limit of ticks, or too few actions are left
    /// for a tick of the most there are. Its owner then finishes it, since a replay past the limits is refused.
    [[nodiscard]] bool Full() const {
        return !FullBy().empty();
    }

    /// What made Full() true, "tick" or "action", or nothing while it isn't.
    [[nodiscard]] std::string_view FullBy() const;

    /// Records `hash`, the state's hash after wall tick `wallTick`, which must be after the last one recorded.
    void RecordHash(u64 wallTick, u64 hash);

    /// Ends the recording and returns it as bytes for the replay file, stamped with the game's build.
    [[nodiscard]] std::vector<std::byte> FinishRecording();

    /// Starts playing `replay` (bytes FinishRecording() made) and returns its start state, valid
    /// until playback stops. Fails, changing nothing, on bytes that are malformed (an action that is
    /// never recorded, or held input out of range, included), of another format, from another
    /// build of the game (each of version, commit and build named that differs), claiming more ticks than its
    /// bytes hold or more ticks or actions than the limits, or recorded under game data that doesn't hash to `dataHash`.
    [[nodiscard]] std::expected<std::span<const std::byte>, Error> StartPlaying(
        std::vector<std::byte> replay,
        u64 dataHash = 0
    );

    /// Whether playback has fed every recorded tick.
    [[nodiscard]] bool AtEnd() const {
        return m_next >= m_tickStarts.size();
    }

    /// The next recorded tick's input; only while playing and not AtEnd(). Its actions stay valid
    /// until the next call.
    [[nodiscard]] TickInput Next();

    /// Compares `hash`, the state's hash after wall tick `wallTick`, with the one recorded there,
    /// if any. Wall ticks checked must increase.
    [[nodiscard]] HashCheck CheckHash(u64 wallTick, u64 hash);

    /// How many hashes the replay being played holds, or the last recording held.
    [[nodiscard]] std::size_t HashCount() const {
        return m_hashes.size();
    }

    /// How many hashes have matched since playback started.
    [[nodiscard]] u64 Matched() const {
        return m_matched;
    }

    /// Whether the replay being played came from a build that names its code only loosely (local changes, or no
    /// commit known), so it may diverge though the stamps match. Playback already logs the same as a warning; this
    /// is for callers that check, the tests.
    [[nodiscard]] bool Unverified() const {
        return m_unverified;
    }

    /// Stops playback.
    void StopPlaying();

private:
    enum class Mode : u8 {
        Off,
        Recording,
        Playing,
    };

    BuildId m_build;
    ReplayLimits m_limits;
    Mode m_mode = Mode::Off;
    std::vector<std::byte> m_bytes;            // playing: the whole replay; recording: the start state
    std::vector<Action> m_actions;             // every tick's actions, one after another
    std::vector<std::size_t> m_tickStarts;     // each tick's first action in m_actions
    std::vector<HeldInput> m_held;             // each tick's held input
    std::vector<std::pair<u64, u64>> m_hashes; // (wall tick, hash), by wall tick
    std::span<const std::byte> m_start;        // playing: the start state, inside m_bytes
    u64 m_dataHash = 0;                        // recording: the game data's hash
    std::size_t m_next = 0;                    // playing: the next tick to feed
    std::size_t m_nextHash = 0;                // playing: the next hash to check
    u64 m_matched = 0;
    bool m_unverified = false; // playing: the build stamp matched but can't vouch for the code
};

} // namespace core
