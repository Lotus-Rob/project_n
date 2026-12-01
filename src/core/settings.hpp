#pragma once

/// @file
/// @ingroup core
/// The player's settings: what `settings.yaml` in the per-user data folder holds.

#include "core/strings.hpp"
#include "core/types.hpp"
#include "core/ui_colours.hpp"

#include <array>
#include <cstddef>
#include <string_view>

namespace core {

/// The window's width when no settings say otherwise.
inline constexpr i32 DEFAULT_WINDOW_WIDTH = 1280;
/// The window's height when no settings say otherwise.
inline constexpr i32 DEFAULT_WINDOW_HEIGHT = 720;

/// The stick dead zone when no settings say otherwise.
inline constexpr f32 DEFAULT_DEAD_ZONE = 0.2F;
/// The smallest dead zone a setting may hold.
inline constexpr f32 MIN_DEAD_ZONE = 0.05F;
/// The largest dead zone a setting may hold.
inline constexpr f32 MAX_DEAD_ZONE = 0.9F;
/// The smallest text scale a setting may hold.
inline constexpr f32 MIN_TEXT_SCALE = 0.75F;
/// The largest text scale a setting may hold.
inline constexpr f32 MAX_TEXT_SCALE = 2.0F;

/// How much of each gamepad stick's full travel counts as at rest: a stick pushed less far than this is not pushed.
struct StickDeadZones {
    /// The left stick's dead zone, from MIN_DEAD_ZONE to MAX_DEAD_ZONE.
    f32 left = DEFAULT_DEAD_ZONE;
    /// The right stick's dead zone, from MIN_DEAD_ZONE to MAX_DEAD_ZONE.
    f32 right = DEFAULT_DEAD_ZONE;

    /// Whether both zones are at least 0 and under 1, so a stick keeps some travel past them (what is left of 1 is divided by).
    [[nodiscard]] constexpr bool LeavesTravel() const {
        return left >= 0.0F && left < 1.0F && right >= 0.0F && right < 1.0F;
    }
};

/// How a damage number moves after it appears.
enum class NumberMotion : u8 {
    Bounce, ///< It hops up and settles back.
    Rise,   ///< It drifts steadily upward.
};
/// How many motions NumberMotion names.
inline constexpr std::size_t NUMBER_MOTIONS = 2;
/// Each NumberMotion's name in settings.yaml, in NumberMotion's order.
inline constexpr std::array<std::string_view, NUMBER_MOTIONS> NUMBER_MOTION_NAMES{ { "bounce", "rise" } };

/// The player's settings; a default-built one holds the defaults.
struct Settings {
    /// The window's width in pixels when not fullscreen.
    i32 windowWidth = DEFAULT_WINDOW_WIDTH;
    /// The window's height in pixels when not fullscreen.
    i32 windowHeight = DEFAULT_WINDOW_HEIGHT;
    /// Whether the window covers the whole screen.
    bool fullscreen = false;
    /// The language the game's strings show in.
    Language language = Language::English;
    /// Whether the hits on one creature in a moment show as one summed number instead of one each.
    bool combinedDamageNumbers = false;
    /// How damage numbers move.
    NumberMotion damageNumberMotion = NumberMotion::Bounce;
    /// Whether game text has an outline.
    bool textOutline = true;
    /// Whether game text has a shadow.
    bool textShadow = true;
    /// Whether the pointer at the window's edge pans the roaming camera.
    bool edgePan = true;
    /// Every colour of the interface (`settings.yaml` doesn't read it until the accessibility menu exists).
    UiColours uiColours{};
    /// How much larger game text is drawn, from MIN_TEXT_SCALE to MAX_TEXT_SCALE.
    f32 textScale = 1.0F;
    /// Whether the game's decorative motion is reduced.
    bool reduceMotion = false;
    /// Whether flashes and flickers are reduced.
    bool reduceFlashing = false;
    /// How far each gamepad stick moves before it counts.
    StickDeadZones deadZones{};
};

} // namespace core
