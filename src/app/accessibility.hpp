#pragma once

/// @file
/// @ingroup app
/// What the accessibility settings change in the pieces they drive: the text options and the seals' table.

#include "core/seals.hpp"
#include "core/settings.hpp"
#include "core/types.hpp"
#include "gfx/renderer.hpp"

namespace app {

/// How much reduce motion slows the seals: their spins, their particles' motion and life, and (as the clock runs faster) their
/// appear and fade, which it shortens.
inline constexpr f32 REDUCED_MOTION_SPIN = 0.5F;

/// The text options `settings` ask for: the language, the outline and shadow, and the text scale.
[[nodiscard]] gfx::TextOptions TextOptionsOf(const core::Settings& settings);

/// `seals` as `settings` have them drawn: spins slowed under reduce motion, lights dimmed under reduce flashing, and
/// unchanged with both off.
[[nodiscard]] core::Seals AccessibleSeals(core::Seals seals, const core::Settings& settings);

} // namespace app
