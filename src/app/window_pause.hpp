#pragma once

/// @file
/// @ingroup app
/// What the app sends the logic when the window turns unfocused or minimised, and back. Pure.

#include "core/frame.hpp"
#include "core/types.hpp"

#include <optional>

namespace app {

/// Follows the game's pause as the app's own actions make it, so that a run nobody watches resumes by itself what a
/// focus loss paused, and nothing the player paused. It can't see a replay's playback, which drops a toggle: in a run
/// nobody watches a replay starts only when someone presses its key, and `measure` rejects a run that paused.
class WindowPause {
public:
    /// Notes a TogglePause the player sent (a key, a button, the date line): it ends a pause a focus loss made.
    void Toggled();

    /// The action to send as the window turns `paused` (unfocused or minimised) or back: Pause on a loss; on the return,
    /// TogglePause only when the run is `unattended` (`--camera-path`, `--quit-after`) and the game wasn't paused before
    /// the loss, else none.
    [[nodiscard]] std::optional<core::ActionKind> Take(bool paused, bool unattended);

private:
    bool m_paused = false;  // the game's pause as the actions sent left it
    bool m_byFocus = false; // whether the pause is one a focus loss made in a run nobody watches
};

} // namespace app
