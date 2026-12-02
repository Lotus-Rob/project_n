#include "app/window_pause.hpp"

#include "core/cxx23.hpp" // IWYU pragma: keep

namespace app {

void WindowPause::Toggled() {
    m_paused = !m_paused;
    m_byFocus = false;
}

std::optional<core::ActionKind> WindowPause::Take(bool paused, bool unattended) {
    if (paused) {
        m_byFocus = m_byFocus || (unattended && !m_paused);
        m_paused = true;
        return core::ActionKind::Pause;
    }
    if (!std::exchange(m_byFocus, false)) {
        return std::nullopt;
    }
    m_paused = false;
    return core::ActionKind::TogglePause;
}

} // namespace app
