#include "app/quit_guard.hpp"

#include "core/cxx23.hpp" // IWYU pragma: keep

namespace app {

bool QuitGuard::Press(platform::InputCode code, platform::GamepadFamily family, u64 nowNs) {
    if (ArmedAt(nowNs).has_value()) {
        m_armed.reset();
        return true;
    }
    m_armed = Armed{ .code = code, .family = family };
    m_armedNs = nowNs;
    return false;
}

void QuitGuard::DropGamepad() {
    if (m_armed && platform::DeviceOf(m_armed->code) == platform::Device::Gamepad) {
        m_armed.reset();
    }
}

std::optional<QuitGuard::Armed> QuitGuard::ArmedAt(u64 nowNs) const {
    if (m_armed && nowNs >= m_armedNs && nowNs - m_armedNs < QUIT_CONFIRM_NS) {
        return m_armed;
    }
    return std::nullopt;
}

} // namespace app
