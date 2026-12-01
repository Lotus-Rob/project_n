#include "app/focus_watch.hpp"

#include "core/cxx23.hpp" // IWYU pragma: keep

namespace app {

bool FocusWatch::Take(bool focused, bool lostDuringPoll) {
    const bool lost = lostDuringPoll || (!focused && m_focused);
    m_focused = focused;
    return lost;
}

} // namespace app
