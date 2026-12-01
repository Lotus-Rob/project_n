#include "app/bindings.hpp"
#include "app/control_names.hpp"
#include "app/quit_guard.hpp"
#include "core/cxx23.hpp" // IWYU pragma: keep
#include "core/strings.hpp"
#include "platform/window.hpp"

#include <doctest/doctest.h>

namespace {

using core::StringId;
using platform::GamepadFamily;
using platform::InputCode;

using SlotNames = app::SlotControlNames;

constexpr SlotNames KEYBOARD_AND_MOUSE{ { StringId::KeyLeftClick,
                                          StringId::KeyRightClick,
                                          StringId::KeySpace,
                                          StringId::Key1,
                                          StringId::Key2,
                                          StringId::Key3,
                                          StringId::Key4,
                                          StringId::Key5 } };

TEST_CASE("the keyboard's slots are named by the mouse buttons, Space and the digits") {
    const app::Bindings bindings;
    CHECK(app::SlotControls(bindings, platform::Device::Keyboard, GamepadFamily::Other) == KEYBOARD_AND_MOUSE);
    CHECK(app::SlotControls(bindings, platform::Device::Mouse, GamepadFamily::Other) == KEYBOARD_AND_MOUSE);
}

TEST_CASE("a pad's slots fall back to the keyboard's names while no pad button casts") {
    const app::Bindings bindings;
    CHECK(app::SlotControls(bindings, platform::Device::Gamepad, GamepadFamily::Xbox) == KEYBOARD_AND_MOUSE);
    CHECK(app::SlotControls(bindings, platform::Device::Gamepad, GamepadFamily::PlayStation) == KEYBOARD_AND_MOUSE);
}

TEST_CASE("keyboard and mouse inputs have names, and an unshown one has none") {
    CHECK(app::InputName(InputCode::MouseLeft, GamepadFamily::Other) == StringId::KeyLeftClick);
    CHECK(app::InputName(InputCode::MouseRight, GamepadFamily::Other) == StringId::KeyRightClick);
    CHECK(app::InputName(InputCode::KeySpace, GamepadFamily::Other) == StringId::KeySpace);
    CHECK(app::InputName(InputCode::Key1, GamepadFamily::Other) == StringId::Key1);
    CHECK(app::InputName(InputCode::Key5, GamepadFamily::Other) == StringId::Key5);
    CHECK(app::InputName(InputCode::KeyEscape, GamepadFamily::Other) == StringId::KeyEscape);
    CHECK_FALSE(app::InputName(InputCode::KeyW, GamepadFamily::Other).has_value());
}

TEST_CASE("the gamepad's Start button is named by its family's layout") {
    CHECK(app::InputName(InputCode::PadStart, GamepadFamily::Other) == StringId::PadStartXbox);
    CHECK(app::InputName(InputCode::PadStart, GamepadFamily::Xbox) == StringId::PadStartXbox);
    CHECK(app::InputName(InputCode::PadStart, GamepadFamily::PlayStation) == StringId::PadStartPlayStation);
    CHECK(app::InputName(InputCode::PadStart, GamepadFamily::Nintendo) == StringId::PadStartNintendo);
    CHECK_FALSE(app::InputName(InputCode::PadEast, GamepadFamily::Xbox).has_value());
}

TEST_CASE("the first binding on the device in use is the one a control is found by") {
    const app::Bindings bindings;
    CHECK(bindings.InputFor(app::Control::Primary, platform::Device::Mouse) == InputCode::MouseLeft);
    CHECK(bindings.InputFor(app::Control::Movement, platform::Device::Keyboard) == InputCode::KeySpace);
    CHECK(bindings.InputFor(app::Control::Confirm, platform::Device::Keyboard) == InputCode::KeyEnter);
    CHECK(bindings.InputFor(app::Control::Confirm, platform::Device::Gamepad) == InputCode::PadSouth);
    CHECK(bindings.InputFor(app::Control::PauseWorld, platform::Device::Gamepad) == InputCode::PadBack);
    CHECK_FALSE(bindings.InputFor(app::Control::Primary, platform::Device::Gamepad).has_value());
}

TEST_CASE("the quit prompt names the input that armed the guard while its window is open") {
    app::QuitGuard guard;
    constexpr u64 START = 10 * core::NS_PER_SECOND;
    CHECK_FALSE(app::QuitPromptControl(guard, START).has_value());
    CHECK_FALSE(guard.Press(InputCode::KeyEscape, GamepadFamily::Other, START));
    CHECK(app::QuitPromptControl(guard, START + core::NS_PER_SECOND) == StringId::KeyEscape);
    CHECK_FALSE(app::QuitPromptControl(guard, START + app::QUIT_CONFIRM_NS).has_value());
    CHECK_FALSE(guard.Press(InputCode::PadStart, GamepadFamily::PlayStation, START + (10 * core::NS_PER_SECOND)));
    CHECK(app::QuitPromptControl(guard, START + (11 * core::NS_PER_SECOND)) == StringId::PadStartPlayStation);
}

} // namespace
