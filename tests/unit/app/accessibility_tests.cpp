#include "app/accessibility.hpp"
#include "core/cxx23.hpp" // IWYU pragma: keep
#include "core/glow.hpp"
#include "core/seals.hpp"
#include "core/settings.hpp"

#include <doctest/doctest.h>

namespace {

core::Seals Table() {
    core::Seals seals;
    seals.spinScale = 0.8F;
    seals.brightness = 0.9F;
    return seals;
}

TEST_CASE("the text options carry the text scale with the language and edges") {
    core::Settings settings;
    settings.textScale = 1.5F;
    settings.language = core::Language::Chinese;
    settings.textOutline = false;
    settings.textShadow = true;
    const gfx::TextOptions text = app::TextOptionsOf(settings);
    CHECK(text.scale == 1.5F);
    CHECK(text.language == core::Language::Chinese);
    CHECK_FALSE(text.outline);
    CHECK(text.shadow);
}

TEST_CASE("reduce motion halves the seals' spin and leaves their brightness") {
    core::Settings settings;
    settings.reduceMotion = true;
    const core::Seals seals = app::AccessibleSeals(Table(), settings);
    CHECK(seals.spinScale == 0.4F);
    CHECK(seals.brightness == 0.9F);
}

TEST_CASE("reduce flashing dims the seals' light as it dims glows, and leaves their spin") {
    core::Settings settings;
    settings.reduceFlashing = true;
    const core::Seals seals = app::AccessibleSeals(Table(), settings);
    CHECK(seals.brightness == doctest::Approx(0.9F * core::REDUCED_LIGHT_OPACITY));
    CHECK(seals.spinScale == 0.8F);
}

TEST_CASE("reduce motion and reduce flashing together slow and dim the seals") {
    core::Settings settings;
    settings.reduceMotion = true;
    settings.reduceFlashing = true;
    const core::Seals seals = app::AccessibleSeals(Table(), settings);
    CHECK(seals.spinScale == 0.4F);
    CHECK(seals.brightness == 0.45F);
}

TEST_CASE("with both off the seals are as the data has them") {
    const core::Seals seals = app::AccessibleSeals(Table(), core::Settings{});
    CHECK(seals.spinScale == 0.8F);
    CHECK(seals.brightness == 0.9F);
}

} // namespace
