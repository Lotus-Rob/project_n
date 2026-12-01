#include "app/quit_guard.hpp"
#include "core/cxx23.hpp" // IWYU pragma: keep
#include "platform/window.hpp"

#include <doctest/doctest.h>

namespace {

using platform::GamepadFamily;
using platform::InputCode;

constexpr u64 START = 40 * core::NS_PER_SECOND;

TEST_CASE("a first quit press arms the guard and does not quit") {
    app::QuitGuard guard;
    CHECK_FALSE(guard.ArmedAt(START).has_value());
    CHECK_FALSE(guard.Press(InputCode::KeyEscape, GamepadFamily::Other, START));
    CHECK(guard.ArmedAt(START).has_value());
}

TEST_CASE("a second press just inside the window quits") {
    app::QuitGuard guard;
    CHECK_FALSE(guard.Press(InputCode::KeyEscape, GamepadFamily::Other, START));
    CHECK(guard.Press(InputCode::KeyEscape, GamepadFamily::Other, START + app::QUIT_CONFIRM_NS - 1));
}

TEST_CASE("a press at the window's end arms again instead of quitting") {
    app::QuitGuard guard;
    CHECK_FALSE(guard.Press(InputCode::KeyEscape, GamepadFamily::Other, START));
    CHECK_FALSE(guard.Press(InputCode::KeyEscape, GamepadFamily::Other, START + app::QUIT_CONFIRM_NS));
    CHECK(guard.Press(InputCode::KeyEscape, GamepadFamily::Other, START + app::QUIT_CONFIRM_NS + 1));
}

TEST_CASE("Escape then Start quits: any quit input confirms") {
    app::QuitGuard guard;
    CHECK_FALSE(guard.Press(InputCode::KeyEscape, GamepadFamily::Other, START));
    CHECK(guard.Press(InputCode::PadStart, GamepadFamily::PlayStation, START + core::NS_PER_SECOND));
}

TEST_CASE("the prompt names the arming input and its pad's family while the window is open") {
    app::QuitGuard guard;
    CHECK_FALSE(guard.Press(InputCode::KeyEscape, GamepadFamily::Other, START));
    const std::optional<app::QuitGuard::Armed> open = guard.ArmedAt(START + core::NS_PER_SECOND);
    REQUIRE(open.has_value());
    CHECK(open.value_or(app::QuitGuard::Armed{}).code == InputCode::KeyEscape);
    CHECK_FALSE(guard.ArmedAt(START + app::QUIT_CONFIRM_NS).has_value());

    CHECK_FALSE(guard.Press(InputCode::PadStart, GamepadFamily::Nintendo, START + (10 * core::NS_PER_SECOND)));
    const std::optional<app::QuitGuard::Armed> pad = guard.ArmedAt(START + (11 * core::NS_PER_SECOND));
    REQUIRE(pad.has_value());
    CHECK(pad.value_or(app::QuitGuard::Armed{}).code == InputCode::PadStart);
    CHECK(pad.value_or(app::QuitGuard::Armed{}).family == GamepadFamily::Nintendo);
}

TEST_CASE("a confirmed quit leaves nothing armed") {
    app::QuitGuard guard;
    CHECK_FALSE(guard.Press(InputCode::KeyEscape, GamepadFamily::Other, START));
    CHECK(guard.Press(InputCode::KeyEscape, GamepadFamily::Other, START + 1));
    CHECK_FALSE(guard.ArmedAt(START + 2).has_value());
}

TEST_CASE("a gamepad's removal disarms a guard a gamepad armed, not a key's") {
    app::QuitGuard pad;
    CHECK_FALSE(pad.Press(InputCode::PadStart, GamepadFamily::Nintendo, START));
    pad.DropGamepad();
    CHECK_FALSE(pad.ArmedAt(START).has_value());
    app::QuitGuard key;
    CHECK_FALSE(key.Press(InputCode::KeyEscape, GamepadFamily::Other, START));
    key.DropGamepad();
    CHECK(key.ArmedAt(START).has_value());
}

} // namespace
