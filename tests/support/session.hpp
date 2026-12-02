#pragma once

/// @file
/// A game as app::Game holds one, run through the real core::Logic over a game::Host without its clock, for tests that
/// drive the logic (replays, the pause): the session, the clean build its replays are recorded by and a temp folder for
/// its saves and replays. Its target copies assets/ next to it, as support/manifest.hpp's does.

#include "core/animations.hpp"
#include "core/archive.hpp"
#include "core/ecs.hpp"
#include "core/frame.hpp"
#include "core/game_data.hpp"
#include "core/handover.hpp"
#include "core/jobs.hpp"
#include "core/logic.hpp"
#include "core/rect.hpp"
#include "core/replay.hpp"
#include "core/saves.hpp"
#include "core/scene_reports.hpp"
#include "core/seal.hpp"
#include "core/stable_id.hpp"
#include "core/types.hpp"
#include "core/vec2.hpp"
#include "game/host.hpp"
#include "game/scenes.hpp"
#include "support/manifest.hpp"
#include "support/seals.hpp"
#include "support/world.hpp"

#include <algorithm>
#include <cstddef>
#include <filesystem>
#include <format>
#include <functional>
#include <iterator>
#include <memory>
#include <optional>
#include <span>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

namespace test {

/// The workers a Session runs on unless told otherwise.
inline constexpr u32 SESSION_WORKERS = 2;

/// The most one-tick bursts Session::Settle() runs: a scene change takes four (leaving, loading, entering, running).
inline constexpr u32 SETTLE_BURSTS = 10;

/// The build a Session's replays are recorded and played by: clean, so a dirty tree logs nothing in the tests.
[[nodiscard]] inline core::BuildId CleanBuild() {
    return { .version = "1.2.3", .commit = "0123456789ab", .build = "test-arch cc debug" };
}

/// A clock that never moves: a Session's tests choose the bursts.
[[nodiscard]] inline u64 NoClock() {
    return 0;
}

/// A folder of its own in the temp directory, `project_n_<suite>_<name>`: emptied when made, removed when it goes. Each
/// suite passes its own `suite`, as the suites of one executable may run at once.
class TempFolder {
public:
    /// Makes the folder's path for `suite`'s case `name`, removing anything left there.
    TempFolder(std::string_view suite, std::string_view name)
      : m_path{ std::filesystem::temp_directory_path() / std::format("project_n_{}_{}", suite, name) } {
        std::filesystem::remove_all(m_path);
    }
    TempFolder(const TempFolder&) = delete;
    TempFolder& operator=(const TempFolder&) = delete;
    TempFolder(TempFolder&&) = delete;
    TempFolder& operator=(TempFolder&&) = delete;
    /// Removes the folder and everything in it, ignoring a failure.
    ~TempFolder() {
        std::error_code ignored;
        std::filesystem::remove_all(m_path, ignored);
    }

    /// The folder's path.
    [[nodiscard]] const std::filesystem::path& Path() const {
        return m_path;
    }

private:
    std::filesystem::path m_path;
};

/// Has `host` load and enter `start`, a host save, as the logic does at a load's swap; returns whether it loaded.
[[nodiscard]] inline bool StartFrom(game::Host& host, std::span<const std::byte> start) {
    core::Reader reader{ start };
    if (!host.Load(reader, 0)) {
        return false;
    }
    host.EnterScene();
    return true;
}

/// A game as app::Game holds one, without its clock: the tests choose the bursts. As App does, it reports each scene a
/// snapshot needs resident and each scene change's way out and way in played: at once, or `late` bursts after the stage
/// first shows, as a slow main thread would. It keeps what the last snapshot published showed (a burst that publishes
/// none leaves it standing) and the events published during the last Burst().
struct Session {
    /// A game built as `scene` on `data`, its saves and replays in `folder`, on `workers` workers, run through its start.
    explicit Session(
        const std::filesystem::path& folder,
        core::SceneKey scene = game::ARENA_SCENE,
        const core::GameData& data = SmallData(),
        u32 workers = SESSION_WORKERS
    )
      : jobs{ workers }
      , saves(folder / "slot.pns", jobs)
      , replays(folder / "replay.pnr", jobs)
      , host(TestManifest(), scene, data) { // parentheses: MSVC C4868
        Start();
    }

    /// A game whose host starts from `start`, a host save it loads and enters before the logic is built (on `data`, which
    /// the save was made for), as if its scene had been built so: a state no run reaches cheaply.
    Session(const std::filesystem::path& folder, std::span<const std::byte> start, core::GameData data = SmallData())
      : saves(folder / "slot.pns", jobs)
      , replays(folder / "replay.pnr", jobs)
      , host(TestManifest(), game::ARENA_SCENE, std::move(data)) // parentheses: MSVC C4868
      , started(StartFrom(host, start)) {
        Start();
    }

    /// A game whose host, built as `scene` on `data`, `prepare` readies itself before the logic is built (ticking the host
    /// alone, say) into a start state no run through the logic reaches cheaply; `started` is what `prepare` returns. The
    /// logic's counters start at 0 whatever ticks `prepare` ran.
    Session(
        const std::filesystem::path& folder,
        core::SceneKey scene,
        const core::GameData& data,
        const std::function<bool(game::Host&)>& prepare
    )
      : saves(folder / "slot.pns", jobs)
      , replays(folder / "replay.pnr", jobs)
      , host(TestManifest(), scene, data) // parentheses: MSVC C4868
      , started(prepare(host)) {
        Start();
    }

    /// Runs the game's start: its scene loaded, entered and running.
    void Start() {
        Burst(1); // loading: reports the scene resident
        Burst(1); // entering: reports the way in played
        Burst(1); // takes that report
    }

    /// Runs `ticks` ticks as one burst, takes what it published and answers the scene change it shows.
    void Burst(u64 ticks) {
        events.clear();
        static_cast<void>(logic.RunBurst({ .ticks = ticks }));
        core::Snapshot* published = handover.TakeState();
        handover.AppendEvents(events);
        if (published != nullptr) {
            volleys = published->volleys.size();
            transition = published->transition;
            paused = published->paused;
            route = published->route;
            seals = RaisedSeals(*published);
            if (keepSnapshot) {
                snapshot = *published;
            }
            const core::SceneChange& change = published->sceneChange;
            waited = change.change == shown.change && change.stage == shown.stage ? waited + 1 : 0;
            shown = change;
            shownScene = published->scene;
            handover.ReturnState(published);
        }
        else {
            ++waited; // the stage shown stands
        }
        if (waited >= late) {
            if (shownScene != reported) {
                reported = shownScene;
                handover.SendInput({ .kind = core::ActionKind::SceneResident, .scene = shownScene });
            }
            if (const std::optional<core::Action> report = reports.Answer(shown)) {
                handover.SendInput(*report);
            }
        }
    }

    /// Runs one-tick bursts until the last snapshot shows the scene running, through any scene change under way, at most
    /// `most` of them; returns whether the scene runs.
    [[nodiscard]] bool Settle(u32 most = SETTLE_BURSTS) {
        for (u32 burst = 0; burst < most && shown.stage != core::SceneStage::Running; ++burst) {
            Burst(1);
        }
        return shown.stage == core::SceneStage::Running;
    }

    /// Sends a press of `kind` naming `target`.
    void Send(core::ActionKind kind, core::StableId target = {}) {
        handover.SendInput({ .kind = kind, .target = target });
    }

    /// Holds movement towards `move` until held otherwise.
    void Hold(core::Vec2 move) {
        handover.SendHeld({ .move = move });
    }

    /// Sends a cast of `slot` at `point`.
    void Cast(core::Slot slot, core::Vec2 point) {
        handover.SendInput({ .kind = core::ActionKind::Cast, .slot = slot, .point = point });
    }

    /// Has the window show `area` of the scene shown now, with the debug sight `debugSight` and the walk clips
    /// `animations`, as App reports its view: the logic culls, sees and picks walk frames by it from the next burst on.
    void ShowView(core::Rect area, std::shared_ptr<const core::Animations> animations, bool debugSight = false) {
        handover.SendView(
            { .area = area, .change = core::ShownChange(shown), .debugSight = debugSight, .animations = std::move(animations) }
        );
    }

    /// Sends a walk-to `point`.
    void WalkTo(core::Vec2 point) {
        handover.SendInput({ .kind = core::ActionKind::WalkTo, .point = point });
    }

    /// The hits among the events published during the last Burst().
    [[nodiscard]] std::vector<core::Event> Hits() const {
        std::vector<core::Event> hits;
        std::ranges::copy_if(events, std::back_inserter(hits), [](const core::Event& event) {
            return event.kind == core::EventKind::Hit;
        });
        return hits;
    }

    /// The host's active domain's entities.
    [[nodiscard]] const core::Registry& Entities() const {
        return host.State()[game::ACTIVE].Entities();
    }

    /// The active entity `id` names.
    [[nodiscard]] core::Entity EntityOf(core::StableId id) const {
        return host.State()[game::ACTIVE].Find(id);
    }

    /// Carries the snapshots, input and events between the session and its logic.
    core::GameHandover handover;
    /// The workers the logic and the host run on.
    core::Jobs jobs{ SESSION_WORKERS };
    /// The save slot, in the session's folder.
    core::Saves saves;
    /// The replay file, in the session's folder.
    core::Saves replays;
    /// The replay recorder and player.
    core::Replay replay{ CleanBuild() };
    /// The game.
    game::Host host;
    /// Whether the host loaded the start state it was given.
    bool started = false;
    /// The logic running the game.
    core::Logic logic{ handover, host, jobs, saves, replays, replay, NoClock };
    /// The scene changes' reports answered so far.
    core::SceneReports reports{};
    /// The scene last reported resident.
    std::optional<core::SceneId> reported = std::nullopt;
    /// How many bursts after a stage shows it is answered.
    u32 late = 0;
    /// The stage the last snapshot showed.
    core::SceneChange shown{};
    /// The scene the last snapshot needed.
    core::SceneId shownScene{};
    /// Bursts since the stage shown first showed.
    u32 waited = 0;
    /// The events published during the last Burst().
    std::vector<core::Event> events;
    /// The volleys in flight in the last snapshot published.
    std::size_t volleys = 0;
    /// Whether the last snapshot published showed a calendar step's transition.
    bool transition = false;
    /// Whether the last snapshot published showed the game paused.
    bool paused = false;
    /// The route the last snapshot published drew.
    std::vector<core::Vec2> route;
    /// The seals raised in play in the last snapshot published.
    std::vector<core::Seal> seals;
    /// Whether Burst() keeps a copy of each snapshot published (`snapshot`), for cases that compare what was drawn.
    bool keepSnapshot = false;
    /// The last snapshot published while `keepSnapshot` was on.
    core::Snapshot snapshot;
};

} // namespace test
