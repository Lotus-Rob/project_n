#include "app/window_pause.hpp"
#include "core/cxx23.hpp" // IWYU pragma: keep

#include <doctest/doctest.h>

namespace {

constexpr bool UNATTENDED = true;
constexpr bool ATTENDED = false;

TEST_CASE("a focus loss pauses the game") {
    for (const bool unattended : { ATTENDED, UNATTENDED }) {
        CAPTURE(unattended);
        app::WindowPause pause;
        CHECK(pause.Take(true, unattended) == core::ActionKind::Pause);
    }
}

TEST_CASE("a watched run's focus return sends nothing: only the player resumes") {
    app::WindowPause pause;
    REQUIRE(pause.Take(true, ATTENDED) == core::ActionKind::Pause);
    CHECK_FALSE(pause.Take(false, ATTENDED).has_value());
}

TEST_CASE("an unattended run's focus return resumes the pause the loss made") {
    app::WindowPause pause;
    REQUIRE(pause.Take(true, UNATTENDED) == core::ActionKind::Pause);
    CHECK(pause.Take(false, UNATTENDED) == core::ActionKind::TogglePause);
}

TEST_CASE("a second loss before the game shows itself resumed is resumed again on its return") {
    app::WindowPause pause;
    REQUIRE(pause.Take(true, UNATTENDED) == core::ActionKind::Pause);
    REQUIRE(pause.Take(false, UNATTENDED) == core::ActionKind::TogglePause);
    CHECK(pause.Take(true, UNATTENDED) == core::ActionKind::Pause);
    CHECK(pause.Take(false, UNATTENDED) == core::ActionKind::TogglePause);
}

TEST_CASE("an unattended run's focus return keeps a pause the player made before the loss") {
    app::WindowPause pause;
    pause.Toggled(); // the player paused
    REQUIRE(pause.Take(true, UNATTENDED) == core::ActionKind::Pause);
    CHECK_FALSE(pause.Take(false, UNATTENDED).has_value());
}

TEST_CASE("a toggle while unfocused ends the focus's pause, so the return sends nothing") {
    app::WindowPause pause;
    REQUIRE(pause.Take(true, UNATTENDED) == core::ActionKind::Pause);
    pause.Toggled(); // the player resumed by the date line or a button
    CHECK_FALSE(pause.Take(false, UNATTENDED).has_value());
}

TEST_CASE("a pause the player made and ended leaves the next loss to be resumed") {
    app::WindowPause pause;
    pause.Toggled();
    pause.Toggled();
    REQUIRE(pause.Take(true, UNATTENDED) == core::ActionKind::Pause);
    CHECK(pause.Take(false, UNATTENDED) == core::ActionKind::TogglePause);
}

} // namespace
