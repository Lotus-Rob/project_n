#include "core/logic.hpp"

#include "core/assert.hpp"
#include "core/cxx23.hpp" // IWYU pragma: keep
#include "core/log.hpp"
#include "core/math.hpp"
#include "core/path_text.hpp"
#include "core/profile.hpp"
#include "core/save_file.hpp"

namespace core {

namespace {

constexpr u32 SAVE_FORMAT = 1; // a save's start: this, the tick counters, then the simulation's state

constexpr u32 Bit(ActionKind kind) {
    return 1U << std::to_underlying(kind);
}

/// Whether `action` is one of the logic's own pause actions, which the simulation never sees.
bool Pausing(const Action& action) {
    return action.kind == ActionKind::Pause || action.kind == ActionKind::TogglePause;
}

/// The pause after a Pause or TogglePause `kind` is taken with the game `paused` or not.
constexpr bool PausedAfter(ActionKind kind, bool paused) {
    return kind == ActionKind::Pause || !paused;
}

/// A gameplay or debug press a paused tick drops, as the log names it.
struct DroppedWhilePaused {
    ActionKind kind = ActionKind::Cast;
    std::string_view name;
};

/// Every press a paused tick drops: gameplay and debug presses, as a pause is a full stop.
constexpr std::array DROPPED_WHILE_PAUSED{
    DroppedWhilePaused{ .kind = ActionKind::Cast, .name = "Cast" },
    DroppedWhilePaused{ .kind = ActionKind::DebugBurst, .name = "DebugBurst" },
    DroppedWhilePaused{ .kind = ActionKind::CycleScene, .name = "CycleScene" },
    DroppedWhilePaused{ .kind = ActionKind::AdvanceCalendar, .name = "AdvanceCalendar" },
};

} // namespace

Simulation::~Simulation() = default;

bool Logic::RunBurst(const TickBurst& burst, const std::stop_token& stop) {
    PN_PROFILE_ZONE();
    TickEnd end = TickEnd::Continue;
    if (burst.ticks > 0 && Waiting()) {
        end = Wait() ? TickEnd::Stall : TickEnd::EndBurst;
    }
    bool idle = true; // whether every tick was paused and decided nothing
    for (u64 tick = 0; tick < burst.ticks && end == TickEnd::Continue; ++tick) {
        end = RunTick(stop);
        idle = idle && end == TickEnd::Continue && m_idleTick;
        if (end == TickEnd::Continue && Waiting()) {
            end = TickEnd::EndBurst; // the next burst waits for the new scene
        }
        CheckReplay();
        PN_ASSERT(math::FloatingPointEnvironmentIsSet(), "a library changed the floating-point environment");
    }
    if (m_calendar == Calendar::Requested) {
        m_calendar = Calendar::Published;
    }
    TakeSaveOutcome();
    const std::optional<ViewReport> view = m_handover->ReadView();
    if (idle && !Waiting() && m_paused && m_lastPublished && m_lastPublished->paused && m_lastPublished->view == view &&
        m_lastPublished->noticeSerial == m_notice.serial && m_lastPublished->stage == m_change.stage &&
        m_lastPublished->change == m_change.change && !m_dataReloaded) {
        return end == TickEnd::Stall; // nothing the main thread would draw differs: it keeps the snapshot it holds
    }
    m_dataReloaded = false;
    m_lastPublished = Published{
        .view = view,
        .noticeSerial = m_notice.serial,
        .stage = m_change.stage,
        .change = m_change.change,
        .paused = m_paused,
    };
    // Field by field: assigning a whole Snapshot would free the instance and batch buffers' capacity.
    Snapshot& snapshot = m_handover->Writing();
    snapshot.wallTick = m_counters.wall;
    snapshot.simulationTick = m_counters.simulation;
    snapshot.epoch = m_epoch;
    snapshot.sequence = ++m_publishes;
    snapshot.scheduledNs = burst.scheduledNs;
    snapshot.advanced = m_advanced;
    snapshot.transition = m_calendar == Calendar::Published;
    snapshot.paused = m_paused;
    snapshot.scene = m_simulation->Scene();
    snapshot.sceneChange = m_change;
    snapshot.notice = m_notice;
    if (m_change.stage == SceneStage::Running) {
        snapshot.sceneChange.from = m_simulation->Current();
        snapshot.sceneChange.to = snapshot.sceneChange.from;
    }
    snapshot.instances.clear();
    snapshot.batches.clear();
    snapshot.groundBatches = 0;
    snapshot.worldMap = false;
    snapshot.ids.clear();
    snapshot.texts.clear();
    snapshot.healthBars.clear();
    snapshot.volleys.clear();
    snapshot.volleyTargets.clear();
    snapshot.flashes.clear();
    snapshot.seals.clear();
    snapshot.route.clear();
    snapshot.fog.on = false;
    snapshot.caster.reset();
    snapshot.calendar.reset();
    snapshot.follow.reset();
    snapshot.camera = CameraKind::Pan;
    snapshot.selected.reset();
    // A view of the old scene, taken before the swap, would cull the new one round where the old camera was.
    std::optional<Rect> culled = std::nullopt;
    if (view && view->change == ShownChange(snapshot.sceneChange)) {
        culled = view->area;
    }
    m_simulation->SetDebugSight(view && view->debugSight);
    m_simulation->SetAnimations(view ? view->animations : nullptr);
    m_simulation->Publish(snapshot, *m_jobs, culled);
    snapshot.publishedNs = m_now();
    m_handover->Publish(m_events);
    return end == TickEnd::Stall;
}

Logic::TickEnd Logic::RunTick(const std::stop_token& stop) {
    PN_PROFILE_ZONE();
    m_advanced = false;
    m_idleTick = false;
    if (m_calendar == Calendar::Published) {
        m_counters.Count(true, true);
        m_simulation->AdvanceCalendar(m_counters, *m_jobs, stop);
        m_calendar = Calendar::None;
        return TickEnd::Stall;
    }
    const ActionSet asked = TakeInput();
    if ((asked & Bit(ActionKind::ReloadData)) != 0) {
        ReloadData(); // first: whatever else this tick does, it does under the new data
    }
    if ((asked & Bit(ActionKind::PlayReplay)) != 0) {
        if (!TogglePlayback()) {
            m_counters.Count(true, false);
        }
        return TickEnd::Stall;
    }
    if ((asked & Bit(ActionKind::Load)) != 0) {
        if (!Load()) {
            m_counters.Count(true, false);
        }
        return TickEnd::Stall;
    }
    if ((asked & (Bit(ActionKind::ToggleRecording) | Bit(ActionKind::Save))) != 0) {
        m_counters.Count(true, false);
        if ((asked & Bit(ActionKind::Save)) != 0) {
            Save(); // first: a recording starting here begins after it
        }
        if ((asked & Bit(ActionKind::ToggleRecording)) != 0) {
            ToggleRecording();
        }
        return TickEnd::Stall;
    }
    if ((asked & Bit(ActionKind::ReloadData)) != 0) {
        m_counters.Count(true, false);
        return TickEnd::EndBurst;
    }
    m_advanced = !m_paused && m_calendar == Calendar::None;
    if (m_paused) {
        const bool changed = DecidePaused(asked);
        m_counters.Count(true, changed);
        m_idleTick = !changed;
    }
    else {
        m_counters.Count(!m_advanced, false);
    }
    if (m_advanced) {
        const std::size_t before = m_events.size();
        m_simulation->Tick(m_counters, { .actions = m_input, .held = m_held }, m_events);
        for (Event& event : std::span{ m_events }.subspan(before)) {
            event.tick = m_counters.simulation;
            event.epoch = m_epoch;
        }
        if (m_simulation->MonthDue()) {
            m_calendar = Calendar::Requested; // as an AdvanceCalendar press asks: the transition, then the step
        }
    }
    if (const std::optional<SceneFacts> requested = m_simulation->Requested()) {
        // The simulation is still due (MonthDue()), so the scene that made it due asks again when it next runs.
        // An AdvanceCalendar press can't reach this line: it freezes the tick, and a frozen tick asks for no scene.
        m_calendar = Calendar::None;
        StartChange(*requested);
        return TickEnd::EndBurst;
    }
    return m_calendar == Calendar::Requested ? TickEnd::EndBurst : TickEnd::Continue;
}

/// Hands the paused tick's Select and WalkTo actions to the simulation, logs the presses it drops, and returns whether
/// the decision changed the state.
bool Logic::DecidePaused(ActionSet asked) {
    TickCounters counters = m_counters;
    counters.Count(true, true);
    for (const DroppedWhilePaused& dropped : DROPPED_WHILE_PAUSED) {
        if ((asked & Bit(dropped.kind)) != 0) {
            PN_LOG_DEBUG("dropped while paused: {} at tick {}", dropped.name, counters.wall);
        }
    }
    std::erase_if(m_input, [](const Action& action) {
        return action.kind != ActionKind::Select && action.kind != ActionKind::WalkTo;
    });
    return !m_input.empty() && m_simulation->Decide(counters, m_input);
}

void Logic::StartChange(const SceneFacts& next) {
    m_change = {
        .stage = SceneStage::Leaving,
        .from = m_simulation->Current(),
        .to = next,
        .change = m_change.change + 1,
    };
    PN_LOG_DEBUG(
        "scene change {} at tick {}: leaving scene {} for scene {}",
        m_change.change,
        m_counters.wall,
        std::to_underlying(m_change.from.key),
        std::to_underlying(m_change.to.key)
    );
}

bool Logic::Wait() {
    PN_PROFILE_ZONE();
    m_advanced = false;
    m_handover->TakeInput(m_input);
    // New game data isn't the tick's to wait for: the edit would be lost until the next one.
    if (std::ranges::contains(m_input, ActionKind::ReloadData, &Action::kind)) {
        if (m_replay->Playing()) {
            StopPlaying("the game data changed");
        }
        ReloadData();
    }
    std::size_t dropped = 0;
    for (const Action& action : m_input) {
        if (action.kind == ActionKind::SceneResident) {
            m_resident = action.scene;
        }
        else if (Pausing(action)) {
            if (!TakeWaitingPausing(action.kind)) {
                ++dropped;
            }
        }
        else if (action.kind == ActionKind::SceneLeft || action.kind == ActionKind::SceneEntered) {
            if (!TakeReport(action)) {
                ++dropped;
            }
        }
        else if (action.kind != ActionKind::ReloadData) {
            ++dropped;
        }
    }
    if (m_change.stage == SceneStage::Loading && m_simulation->Scene() == m_resident) {
        m_change.stage = SceneStage::Entering;
        PN_LOG_DEBUG("scene change {} at tick {}: the new scene is resident, entering", m_change.change, m_counters.wall);
    }
    if (dropped > 0) {
        PN_LOG_DEBUG("{} actions dropped at tick {}: the scene is changing or loading", dropped, m_counters.wall);
    }
    return !Waiting();
}

/// Takes a Pause or TogglePause sent while waiting, holding what it did for the next tick to record; returns false for a
/// toggle dropped as a replay plays, whose pauses rule until it stops.
bool Logic::TakeWaitingPausing(ActionKind kind) {
    if (m_replay->Playing()) {
        m_windowPaused = m_windowPaused || kind == ActionKind::Pause;
        return kind == ActionKind::Pause;
    }
    const bool before = m_paused;
    m_paused = PausedAfter(kind, m_paused);
    m_windowPaused = m_paused;
    if (m_paused != before) { // a second change undoes the first, leaving nothing to record
        m_heldPausing = m_heldPausing ? std::nullopt : std::optional{ m_paused ? ActionKind::Pause : ActionKind::TogglePause };
    }
    return true;
}

bool Logic::Waiting() const {
    return m_change.stage != SceneStage::Running || m_simulation->Scene() != m_resident;
}

/// Moves the scene change on when `report` answers the stage it is in; returns false for a stale report.
bool Logic::TakeReport(const Action& report) {
    if (report.change != m_change.change) {
        return false;
    }
    if (report.kind == ActionKind::SceneLeft && m_change.stage == SceneStage::Leaving) {
        m_simulation->EnterScene();
        if (const std::optional<Restored> restored = std::exchange(m_restored, std::nullopt)) {
            TakeRestored(*restored);
        }
        m_change.stage = SceneStage::Loading;
        PN_LOG_DEBUG("scene change {} at tick {}: the old scene is left, the new one built", m_change.change, m_counters.wall);
        return true;
    }
    if (report.kind == ActionKind::SceneEntered && m_change.stage == SceneStage::Entering) {
        m_change.stage = SceneStage::Running;
        PN_LOG_DEBUG("scene change {} at tick {}: entered, the scene runs", m_change.change, m_counters.wall);
        return true;
    }
    return false;
}

Logic::ActionSet Logic::TakeInput() {
    PN_PROFILE_ZONE();
    m_handover->TakeInput(m_input);
    for (const Action& action : m_input) {
        if (action.kind == ActionKind::SceneResident) {
            m_resident = action.scene;
        }
    }
    // The main thread's news, never the tick's input, so never recorded; a scene report here is stale, as no change is
    // under way.
    std::erase_if(m_input, [](const Action& action) {
        return action.kind == ActionKind::SceneResident || action.kind == ActionKind::SceneLeft ||
               action.kind == ActionKind::SceneEntered;
    });
    const std::optional<ActionKind> heldPausing = std::exchange(m_heldPausing, std::nullopt);
    m_held = m_handover->ReadHeld();
    if (m_replay->Playing() && std::ranges::contains(m_input, ActionKind::Pause, &Action::kind)) {
        m_windowPaused = true; // the window's, kept aside while the replay's input rules
    }
    bool live = true;
    if (m_replay->Playing()) {
        // Live input is dropped while a replay plays, but for new game data, which stops it, and the request to stop it.
        if (std::ranges::any_of(m_input, [](const Action& action) { return action.kind == ActionKind::ReloadData; })) {
            StopPlaying("the game data changed");
        }
        else if (std::ranges::any_of(m_input, [](const Action& action) { return action.kind == ActionKind::PlayReplay; })) {
            return Bit(ActionKind::PlayReplay);
        }
        else if (m_replay->AtEnd()) {
            StopPlaying("it finished");
        }
        else {
            const TickInput played = m_replay->Next();
            m_input.assign(played.actions.begin(), played.actions.end());
            m_held = played.held;
            live = false;
        }
    }
    ActionSet asked = 0;
    for (const Action& action : m_input) {
        asked |= Bit(action.kind);
        if (Pausing(action)) {
            m_paused = PausedAfter(action.kind, m_paused);
        }
    }
    if (live) {
        m_windowPaused = m_paused;
    }
    // A recording takes only running ticks' input: this tick records the pausing taken while the scene changed, which a
    // replay would otherwise never see. It was taken then, so only a replay takes it again.
    if (heldPausing) {
        m_input.insert(m_input.begin(), Action{ .kind = *heldPausing });
    }
    if ((asked & Bit(ActionKind::AdvanceCalendar)) != 0 && !m_paused) {
        m_calendar = Calendar::Requested;
    }
    constexpr ActionSet ENDS_TIMELINE =
        Bit(ActionKind::ToggleRecording) | Bit(ActionKind::PlayReplay) | Bit(ActionKind::Load) | Bit(ActionKind::ReloadData);
    if (m_replay->Recording() && (asked & ENDS_TIMELINE) == 0) {
        m_replay->Record({ .actions = m_input, .held = m_held });
        if (m_replay->Full()) {
            PN_LOG_INFO("the replay reached its {} limit and was finished", m_replay->FullBy());
            FinishRecording();
        }
    }
    std::erase_if(m_input, Pausing);
    return asked;
}

u64 Logic::Hash() const {
    Hasher hasher;
    hasher(m_counters.wall, m_counters.simulation, m_counters.state, m_paused, m_calendar, m_simulation->StateHash());
    return hasher.Value();
}

void Logic::CheckReplay() {
    PN_PROFILE_ZONE();
    // While a load or a replay's start is held, the counters aren't its yet: the swap checks it, once they are.
    if (m_restored || m_counters.wall % REPLAY_HASH_TICKS != 0) {
        return;
    }
    if (m_replay->Recording()) {
        m_replay->RecordHash(m_counters.wall, Hash());
    }
    else if (m_replay->Playing() && m_replay->CheckHash(m_counters.wall, Hash()) == HashCheck::Diverged) {
        PN_LOG_ERROR("the replay diverged from its recording at wall tick {}", m_counters.wall);
        StopPlaying("it diverged");
    }
}

std::vector<std::byte> Logic::Serialise(bool withLogicState) {
    std::vector<std::byte> state;
    Writer archive{ state };
    if (withLogicState) {
        archive(m_paused, m_calendar);
    }
    archive(SAVE_FORMAT, m_counters.wall, m_counters.simulation, m_counters.state);
    m_simulation->Save(archive);
    return state;
}

std::expected<void, LoadRefusal> Logic::Restore(std::span<const std::byte> state, bool withLogicState) {
    Reader archive{ state };
    bool paused = m_paused;
    Calendar calendar = Calendar::None;
    if (withLogicState) {
        archive(paused, calendar);
        if (archive.Failed() || calendar > Calendar::Published) {
            return std::unexpected{ LoadRefusal{
                .kind = LoadFailure::Malformed, .message = "the save's pausing or calendar phase is cut short or malformed" } };
        }
    }
    u32 format = 0;
    TickCounters counters;
    archive(format, counters.wall, counters.simulation, counters.state);
    if (archive.Failed()) {
        return std::unexpected{ LoadRefusal{ .kind = LoadFailure::Malformed,
                                             .message = "the save's tick counters are cut short" } };
    }
    if (format != SAVE_FORMAT) {
        return std::unexpected{ LoadRefusal{
            .kind = LoadFailure::OtherVersion,
            .message = std::format("the save's format is version {}, not {}", format, SAVE_FORMAT) } };
    }
    if (std::expected<void, LoadRefusal> loaded = m_simulation->Load(archive, counters.simulation); !loaded) {
        return loaded;
    }
    m_restored = Restored{
        .counters = counters,
        .paused = withLogicState ? std::optional{ paused } : std::nullopt,
        .calendar = calendar,
    };
    m_calendar = Calendar::None; // a step asked for on this tick goes with the state it would have stepped
    const std::optional<SceneFacts> next = m_simulation->Requested();
    PN_ASSERT(next.has_value(), "a state loaded that names no scene to enter");
    StartChange(next.value_or(m_simulation->Current()));
    return {};
}

void Logic::TakeRestored(const Restored& restored) {
    m_counters = restored.counters;
    if (restored.paused && m_replay->Playing()) { // a replay stopped since leaves the live pause
        m_paused = *restored.paused;
    }
    m_calendar = restored.calendar;
    ++m_epoch;
    PN_LOG_DEBUG("scene change {}: timeline {} begins at tick {}", m_change.change, m_epoch, m_counters.wall);
    CheckReplay(); // a replay's start, as it was checked when recorded
}

void Logic::Save() {
    PN_PROFILE_ZONE();
    if (m_replay->Playing()) {
        PN_LOG_DEBUG("a replayed save at tick {}: no file written", m_counters.wall);
        return;
    }
    std::vector<std::byte> state = Serialise(false);
    PN_LOG_INFO("saving the game at tick {}: {} bytes of state", m_counters.wall, state.size());
    m_saves->Write(std::move(state));
}

void Logic::TakeSaveOutcome() {
    if (const std::optional<std::expected<void, SaveFailure>> written = m_saves->TakeWritten(); written) {
        if (written->has_value()) {
            Announce({ .kind = NoticeKind::Saved });
        }
        else {
            Announce({ .kind = NoticeKind::SaveFailed, .saveFailure = written->error() });
        }
    }
}

void Logic::Announce(const Notice& notice) {
    const u64 serial = m_notice.serial + 1;
    m_notice = notice;
    m_notice.serial = serial;
}

bool Logic::Load() {
    PN_PROFILE_ZONE();
    if (m_replay->Recording()) {
        FinishRecording(); // a load starts a new timeline
    }
    PN_ASSERT(!m_replay->Playing(), "a load during playback: live input is dropped, and replays hold no loads");
    const std::expected<SavedState, LoadRefusal> state = m_saves->Read();
    TakeSaveOutcome(); // the read waited for a write in progress: its notice comes before the load's
    if (!state) {
        PN_LOG_WARNING("save not loaded: {}", state.error().message);
        Announce({ .kind = NoticeKind::LoadRefused, .loadFailure = state.error().kind });
        return false;
    }
    const std::filesystem::path read = state->fromBackup ? BackupOf(m_saves->Slot()) : m_saves->Slot();
    if (const std::expected<void, LoadRefusal> restored = Restore(state->bytes, false); !restored) {
        PN_LOG_WARNING("save not loaded: {}: {}", PathText(read), restored.error().message);
        Announce({ .kind = NoticeKind::LoadRefused, .loadFailure = restored.error().kind });
        return false;
    }
    if (state->fromBackup) {
        Announce({ .kind = NoticeKind::LoadedBackup });
    }
    PN_LOG_INFO(
        "loaded the game from {} at tick {}; timeline {} begins once the scene shown is left",
        PathText(read),
        m_counters.wall,
        m_epoch + 1
    );
    return true;
}

void Logic::ToggleRecording() {
    PN_PROFILE_ZONE();
    if (m_replay->Recording()) {
        FinishRecording();
        return;
    }
    m_replay->StartRecording(Serialise(true), m_simulation->DataHash());
    PN_LOG_INFO("recording a replay from tick {}", m_counters.wall);
}

void Logic::FinishRecording() {
    std::vector<std::byte> replay = m_replay->FinishRecording();
    PN_LOG_INFO("finished recording a replay at tick {}: {} bytes", m_counters.wall, replay.size());
    m_replays->Write(std::move(replay));
}

bool Logic::TogglePlayback() {
    PN_PROFILE_ZONE();
    if (m_replay->Playing()) {
        StopPlaying("the player stopped it");
        return false;
    }
    if (m_replay->Recording()) {
        FinishRecording(); // the replay just recorded is the one to play
    }
    std::expected<SavedState, LoadRefusal> replay = m_replays->Read();
    if (!replay) {
        PN_LOG_ERROR("no replay played: {}", replay.error().message);
        return false;
    }
    const std::expected<std::span<const std::byte>, Error> start =
        m_replay->StartPlaying(std::move(replay->bytes), m_simulation->DataHash());
    if (!start) {
        PN_LOG_ERROR("no replay played: {}", start.error().message);
        return false;
    }
    if (const std::expected<void, LoadRefusal> restored = Restore(*start, true); !restored) {
        m_replay->StopPlaying();
        PN_LOG_ERROR("no replay played: {}", restored.error().message);
        return false;
    }
    PN_LOG_INFO("playing the replay at tick {}; timeline {} begins once the scene shown is left", m_counters.wall, m_epoch + 1);
    return true;
}

void Logic::ReloadData() {
    PN_PROFILE_ZONE();
    const auto last = std::ranges::find_last(m_input, ActionKind::ReloadData, &Action::kind).begin();
    PN_ASSERT(last != m_input.end() && last->data != nullptr, "ReloadData sent without its data");
    m_dataReloaded = true;
    if (m_replay->Recording()) {
        PN_LOG_INFO("the game data changed: the replay being recorded ends here");
        FinishRecording();
    }
    m_simulation->SetData(*last->data);
    PN_LOG_INFO("new game data at tick {}", m_counters.wall);
}

void Logic::StopPlaying(std::string_view why) {
    PN_LOG_INFO("replay stopped at tick {} because {}; {} hash checks matched", m_counters.wall, why, m_replay->Matched());
    m_replay->StopPlaying();
    m_paused = m_windowPaused; // the window's focus may have been lost while the replay's input ruled
}

} // namespace core
