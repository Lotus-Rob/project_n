#pragma once

/// @file
/// @ingroup app
/// When the main loop draws a frame and how long it waits for events: a running game draws every frame, a paused one
/// only when something it shows changed, at most once a cap period. Pure.

#include "core/error.hpp"
#include "core/tick_clock.hpp"
#include "core/types.hpp"

#include <expected>
#include <optional>
#include <span>

namespace app {

/// The most frames a second a paused game draws with the window focused, unless `--paused-cap-hz` says otherwise.
inline constexpr u64 PAUSED_CAP_HZ = 60;
/// The most frames a second a paused game draws with the window unfocused, unless `--unfocused-cap-hz` says otherwise.
inline constexpr u64 UNFOCUSED_CAP_HZ = 10;
/// Whether a paused game draws its held snapshot again once a cap period without `--paused-redraw`: only on macOS, where
/// nobody has checked that a window that presents nothing for seconds keeps its picture. Wayland and X11 were seen to
/// keep it, and Windows' compositor holds the last frame presented.
#ifdef __APPLE__
inline constexpr bool REDRAW_HELD = true;
#else
inline constexpr bool REDRAW_HELD = false;
#endif
/// The highest cap the flags accept, in hertz.
inline constexpr u64 MOST_CAP_HZ = 1'000;
/// How long the loop waits for an event while the window can't be seen: about a tick, so it still adopts snapshots and
/// plays their events while it draws nothing.
inline constexpr u64 HIDDEN_WAIT_NS = core::TICK_NS;

/// How often a paused game draws at most, and whether it draws a picture that didn't change.
struct Caps {
    /// The shortest time between two frames of a paused game with the window focused, in nanoseconds.
    u64 pausedNs = core::NS_PER_SECOND / PAUSED_CAP_HZ;
    /// The same with the window unfocused.
    u64 unfocusedNs = core::NS_PER_SECOND / UNFOCUSED_CAP_HZ;
    /// Whether a paused game draws its held snapshot again once a cap period even when nothing changed
    /// (`--paused-redraw`, or REDRAW_HELD): for a platform that loses a window's picture while nothing is presented.
    bool redrawHeld = REDRAW_HELD;
};

/// What the main loop knows when it decides whether to draw: the game's and the window's state, and each thing that
/// changes the picture since the last frame drawn.
struct PacingInputs {
    /// The snapshot drawn says the game is paused (core::Snapshot::paused).
    bool paused = false;
    /// The window has the keyboard focus.
    bool focused = true;
    /// The window can be seen (platform::WindowState::visible).
    bool visible = true;
    /// The player's input arrived since the last frame drawn: any window event, the pointer's moves included.
    bool inputArrived = false;
    /// The camera moved in the last frame drawn, so the next one may move it on.
    bool cameraMoving = false;
    /// A snapshot not yet drawn was adopted.
    bool newSnapshot = false;
    /// Something drawn on wall or frame time is still on its way: a label or caption fading, a notice or prompt run out.
    bool fading = false;
    /// The window was resized, exposed, shown or moved to another display since the last frame drawn.
    bool redraw = false;
    /// A scene is loading: its uploads go on frame by frame.
    bool loading = false;
    /// Wall time now (platform::NowNs()).
    u64 nowNs = 0;
    /// Wall time at the last frame drawn; 0 before the first.
    u64 lastDrawNs = 0;
};

/// Whether this pass of the loop draws a frame: never while the window can't be seen; always while the game runs, focused
/// or not (a replay plays on unfocused); while paused, once its cap period (`caps.pausedNs` focused, `caps.unfocusedNs`
/// unfocused) has passed since the last frame drawn and something in `inputs` changed the picture, or `caps.redrawHeld`.
[[nodiscard]] bool DrawDue(const PacingInputs& inputs, const Caps& caps);

/// How long the loop may wait for an event before its next pass: 0 while the game runs and the window can be seen;
/// HIDDEN_WAIT_NS while it can't, no longer than the cap period while paused; while paused, until the cap period allows
/// the next frame when something changed (or `caps.redrawHeld`), else a whole cap period, so a new snapshot is seen
/// within one. An event ends the wait early.
[[nodiscard]] u64 WaitFor(const PacingInputs& inputs, const Caps& caps);

/// The caps the command line `args` asks for: `--paused-cap-hz N` and `--unfocused-cap-hz N` (whole frames a second, 1
/// to MOST_CAP_HZ) and `--paused-redraw` (on top of REDRAW_HELD); the defaults for those it lacks. An error naming the flag
/// ("--paused-cap-hz:
/// ...") for a missing value or one that isn't such a rate.
[[nodiscard]] std::expected<Caps, core::Error> CapsOf(std::span<const char* const> args);

/// What the last frame drawn did, as DrawLatch notes it.
struct DrawnFrame {
    /// Wall time when it was drawn (platform::NowNs()).
    u64 nowNs = 0;
    /// The snapshot it drew (core::Snapshot::sequence).
    u64 sequence = 0;
    /// It moved the camera.
    bool cameraMoved = false;
    /// It showed the quit prompt.
    bool promptShown = false;
    /// It reached the screen (gfx::Renderer::Presented()): a failed acquire or a missing swapchain texture show nothing.
    bool presented = false;
};

/// What changed the picture since the last frame that reached the screen. The loop notes each reason as it comes; a reason
/// stays over passes that draw nothing and over a drawn frame that never reached the screen, and only a frame that did
/// clears it, so a paused game always ends up showing what changed.
class DrawLatch {
public:
    /// The player's input, a pointer move or a window event arrived.
    void Input() {
        m_input = true;
    }

    /// The window (a resize, an expose, a restore) or a reloaded look asks for a frame.
    void Redraw() {
        m_redraw = true;
    }

    /// Notes whether a scene is loading now: a load that ended since the last call asks for a frame, as the loaded scene
    /// may come with no new snapshot.
    void Loading(bool loading) {
        m_redraw = m_redraw || (m_loading && !loading);
        m_loading = loading;
    }

    /// Notes a frame drawn as `frame` says: every frame drawn spaces the next by the cap and says whether the camera moved;
    /// one that reached the screen also clears the input and redraw reasons and shows its snapshot, and one that didn't
    /// asks for a redraw.
    void Drawn(const DrawnFrame& frame);

    /// Sets `inputs`' inputArrived, redraw, cameraMoving (the last frame moved the camera, or `cameraWantsToMove`),
    /// newSnapshot (`drawnSequence`, the snapshot adopted, none before the first, isn't the one last shown) and lastDrawNs.
    void Fill(PacingInputs& inputs, std::optional<u64> drawnSequence, bool cameraWantsToMove) const;

    /// Whether a pass that `drew` nothing finds the camera at rest: the last frame didn't move it and nothing
    /// (`wantsToMove`) is about to. The time until the next frame is then no panning time.
    [[nodiscard]] bool CameraRests(bool drew, bool wantsToMove) const {
        return !drew && !m_cameraMoved && !wantsToMove;
    }

    /// Whether the last frame drawn showed the quit prompt.
    [[nodiscard]] bool PromptShown() const {
        return m_promptShown;
    }

private:
    u64 m_lastDrawNs = 0;
    std::optional<u64> m_shownSequence = std::nullopt; // the snapshot the last frame that reached the screen drew
    bool m_input = false;
    bool m_redraw = false;
    bool m_loading = false;
    bool m_cameraMoved = false;
    bool m_promptShown = false;
};

/// Counts the frames a paused game draws each second, for the debug log: at rest, a paused game draws none.
class PausedDraws {
public:
    /// Notes a pass of the loop at wall time `nowNs` in which the game was `paused` and a frame was `drawn` or not. The
    /// first paused pass starts a second; the first pass a second or more after its start ends it and starts the next,
    /// counting its own frame there. Returns the frames of a second that ended when that count differs from the last
    /// returned, so a long rest says 0 once; none otherwise. A running pass returns none and starts the count afresh.
    [[nodiscard]] std::optional<u32> Note(bool paused, bool drawn, u64 nowNs);

private:
    std::optional<u64> m_startNs = std::nullopt; // when the second being counted started
    u32 m_count = 0;                             // the frames drawn in it so far
    std::optional<u32> m_given = std::nullopt;   // the count last returned
};

} // namespace app
