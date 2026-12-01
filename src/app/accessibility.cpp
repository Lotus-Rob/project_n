#include "app/accessibility.hpp"

#include "core/cxx23.hpp" // IWYU pragma: keep
#include "core/glow.hpp"

namespace app {

gfx::TextOptions TextOptionsOf(const core::Settings& settings) {
    return {
        .language = settings.language,
        .outline = settings.textOutline,
        .shadow = settings.textShadow,
        .scale = settings.textScale,
    };
}

core::Seals AccessibleSeals(core::Seals seals, const core::Settings& settings) {
    if (settings.reduceMotion) {
        seals.spinScale *= REDUCED_MOTION_SPIN;
    }
    if (settings.reduceFlashing) {
        seals.brightness *= core::REDUCED_LIGHT_OPACITY;
    }
    return seals;
}

} // namespace app
