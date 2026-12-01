#pragma once

/// @file
/// @ingroup app
/// When a loss of the window's focus must let go of the held input. Pure.

#include "core/types.hpp"

namespace app {

/// Tells each frame whether the window lost the focus since the last one.
class FocusWatch {
public:
    /// True once per loss: when `focused` is false after it was true, or when `lostDuringPoll` says the focus went and
    /// came back within one poll (WindowState::focusLost), which `focused` alone can't show.
    [[nodiscard]] bool Take(bool focused, bool lostDuringPoll);

private:
    bool m_focused = true;
};

} // namespace app
