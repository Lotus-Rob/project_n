#pragma once

/// @file
/// @ingroup app
/// The names the game shows for the player's controls: what each input is called, and which input each HUD slot
/// is cast by on the device in use. Pure.

#include "app/bindings.hpp"
#include "app/quit_guard.hpp"
#include "core/abilities.hpp"
#include "core/strings.hpp"
#include "platform/window.hpp"

#include <array>
#include <optional>

namespace app {

/// The string naming each slot's control, in core::Slot's order.
using SlotControlNames = std::array<core::StringId, core::SLOTS>;
static_assert(sizeof(SlotControlNames) == core::SLOTS * sizeof(core::StringId), "named so MSVC takes it as a return type");

/// The string naming `code` for a player on a gamepad of `family`: the mouse buttons, Space, the digit keys 1 to 5,
/// Escape, and the gamepad's Start button (by the family's layout; Other has Xbox's). None for an input nothing shows yet.
[[nodiscard]] std::optional<core::StringId> InputName(platform::InputCode code, platform::GamepadFamily family);

/// The string naming the input that armed `guard`, for the quit prompt, while its window is open at `nowNs`; none otherwise
/// (or for an input nothing names).
[[nodiscard]] std::optional<core::StringId> QuitPromptControl(const QuitGuard& guard, u64 nowNs);

/// Each slot's control named for `device` in use (and `family`, the gamepad's): its first binding on that device's inputs
/// (Bindings::InputFor()), else its keyboard-or-mouse binding where the gamepad has none or has no name for it.
[[nodiscard]] SlotControlNames SlotControls(const Bindings& bindings, platform::Device device, platform::GamepadFamily family);

} // namespace app
