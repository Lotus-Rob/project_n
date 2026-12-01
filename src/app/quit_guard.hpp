#pragma once

/// @file
/// @ingroup app
/// The guard on quitting: a stray Escape or Start must not end the game. Pure.

#include "core/tick_clock.hpp"
#include "core/types.hpp"
#include "platform/window.hpp"

#include <optional>

namespace app {

/// How long a first quit press stays armed, in nanoseconds.
inline constexpr u64 QUIT_CONFIRM_NS = 3 * core::NS_PER_SECOND;

/// The quit's guard: a first press arms it, a second within QUIT_CONFIRM_NS quits.
class QuitGuard {
public:
    /// What the prompt names: the input that armed it, and its pad's family.
    struct Armed {
        /// The input that armed the guard.
        platform::InputCode code = platform::InputCode::KeyEscape;
        /// The family of the pad it came from; Other for a key.
        platform::GamepadFamily family = platform::GamepadFamily::Other;
    };

    /// True when this press confirms (any quit input, `nowNs` within [armed, armed + QUIT_CONFIRM_NS)); else arms it.
    [[nodiscard]] bool Press(platform::InputCode code, platform::GamepadFamily family, u64 nowNs);

    /// Disarms a guard a gamepad's input armed (its prompt names a button of hardware that is gone); a key's stays.
    void DropGamepad();

    /// The arming press while the window is open at `nowNs`.
    [[nodiscard]] std::optional<Armed> ArmedAt(u64 nowNs) const;

private:
    std::optional<Armed> m_armed = std::nullopt;
    u64 m_armedNs = 0;
};

} // namespace app
