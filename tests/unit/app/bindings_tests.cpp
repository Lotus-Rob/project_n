#include "app/bindings.hpp"
#include "core/cxx23.hpp" // IWYU pragma: keep
#include "core/settings.hpp"
#include "platform/window.hpp"

#include <doctest/doctest.h>

namespace {

using platform::InputCode;

platform::InputEvent Key(InputCode code, bool pressed) {
    return { .code = code, .pressed = pressed, .value = pressed ? 1.0F : 0.0F };
}

platform::InputEvent Stick(InputCode axis, f32 value) {
    return { .device = platform::Device::Gamepad, .code = axis, .value = value };
}

TEST_CASE("a debug key gives its control, pressed and then released") {
    app::Bindings bindings;
    const std::optional<app::ControlEvent> down = bindings.Handle(Key(InputCode::KeyF5, true));
    const std::optional<app::ControlEvent> released = bindings.Handle(Key(InputCode::KeyF5, false));
    REQUIRE(down.has_value());
    REQUIRE(released.has_value());
    CHECK(down.value_or(app::ControlEvent{}).control == app::Control::Save);
    CHECK(down.value_or(app::ControlEvent{}).pressed);
    CHECK_FALSE(released.value_or(app::ControlEvent{ .pressed = true }).pressed);
}

TEST_CASE("a held movement key moves until released") {
    app::Bindings bindings;
    static_cast<void>(bindings.Handle(Key(InputCode::KeyD, true)));
    CHECK(bindings.Move().x == doctest::Approx(1.0F));
    static_cast<void>(bindings.Handle(Key(InputCode::KeyD, false)));
    CHECK(bindings.Move().x == 0.0F);
}

TEST_CASE("two movement keys held move diagonally, no faster than one") {
    app::Bindings bindings;
    static_cast<void>(bindings.Handle(Key(InputCode::KeyD, true)));
    static_cast<void>(bindings.Handle(Key(InputCode::KeyW, true)));
    const core::Vec2 move = bindings.Move();
    CHECK(std::hypot(move.x, move.y) == doctest::Approx(1.0F));
    CHECK(move.x > 0.0F);
    CHECK(move.y < 0.0F);
}

TEST_CASE("a movement key pressed and released in one frame leaves movement at rest") {
    app::Bindings bindings;
    CHECK_FALSE(bindings.Handle(Key(InputCode::KeyLeft, true)).has_value());
    CHECK_FALSE(bindings.Handle(Key(InputCode::KeyLeft, false)).has_value());
    CHECK(bindings.Move().x == 0.0F);
}

TEST_CASE("the stick inside its dead zone is at rest") {
    constexpr f32 INSIDE = core::DEFAULT_DEAD_ZONE * 0.9F;
    app::Bindings bindings;
    static_cast<void>(bindings.Handle(Stick(InputCode::PadLeftX, INSIDE)));
    CHECK(bindings.Move().x == 0.0F);
}

TEST_CASE("the stick just past its dead zone moves slowly, from zero") {
    constexpr f32 JUST_PAST = core::DEFAULT_DEAD_ZONE + 0.01F;
    app::Bindings bindings;
    static_cast<void>(bindings.Handle(Stick(InputCode::PadLeftX, JUST_PAST)));
    CHECK(bindings.Move().x > 0.0F);
    CHECK(bindings.Move().x < JUST_PAST);
}

TEST_CASE("the stick pushed all the way moves at full speed") {
    app::Bindings bindings;
    static_cast<void>(bindings.Handle(Stick(InputCode::PadLeftX, 1.0F)));
    CHECK(bindings.Move().x == doctest::Approx(1.0F));
}

TEST_CASE("I, J, K and L pan the camera, and the right stick past its dead zone") {
    app::Bindings bindings;
    static_cast<void>(bindings.Handle(Key(InputCode::KeyL, true)));
    CHECK(bindings.Pan().x == doctest::Approx(1.0F));
    static_cast<void>(bindings.Handle(Key(InputCode::KeyJ, true)));
    CHECK(bindings.Pan().x == 0.0F);
    static_cast<void>(bindings.Handle(Key(InputCode::KeyJ, false)));
    static_cast<void>(bindings.Handle(Key(InputCode::KeyL, false)));
    static_cast<void>(bindings.Handle(Key(InputCode::KeyI, true)));
    CHECK(bindings.Pan().y == doctest::Approx(-1.0F));
    static_cast<void>(bindings.Handle(Key(InputCode::KeyI, false)));
    static_cast<void>(bindings.Handle(Key(InputCode::KeyK, true)));
    CHECK(bindings.Pan().y == doctest::Approx(1.0F));
    static_cast<void>(bindings.Handle(Key(InputCode::KeyK, false)));
    CHECK(bindings.Pan().y == 0.0F);
    static_cast<void>(bindings.Handle(Stick(InputCode::PadRightX, 1.0F)));
    CHECK(bindings.Pan().x == doctest::Approx(1.0F));
    CHECK(bindings.Move().x == 0.0F);
}

TEST_CASE("pan keys and the right stick together add up to at most 1, and the right stick never moves") {
    app::Bindings bindings;
    static_cast<void>(bindings.Handle(Key(InputCode::KeyL, true)));
    static_cast<void>(bindings.Handle(Key(InputCode::KeyK, true)));
    static_cast<void>(bindings.Handle(Stick(InputCode::PadRightX, -1.0F)));
    static_cast<void>(bindings.Handle(Stick(InputCode::PadRightY, -1.0F)));
    const core::Vec2 pan = bindings.Pan();
    CHECK(std::hypot(pan.x, pan.y) == doctest::Approx(1.0F));
    CHECK(pan.x > 0.0F); // the held keys win over the stick, as Move()'s do
    CHECK(pan.y > 0.0F);
    static_cast<void>(bindings.Handle(Key(InputCode::KeyL, false)));
    static_cast<void>(bindings.Handle(Key(InputCode::KeyK, false)));
    CHECK(bindings.Pan().x < 0.0F); // the stick again once the keys are up
    CHECK(bindings.Move().x == 0.0F);
    CHECK(bindings.Move().y == 0.0F);
    static_cast<void>(bindings.Handle(Key(InputCode::KeyD, true)));
    CHECK(bindings.Move().x == doctest::Approx(1.0F));
    CHECK(bindings.Move().y == 0.0F);
}

TEST_CASE("the right stick inside its dead zone doesn't pan") {
    constexpr f32 ONE_AXIS = core::DEFAULT_DEAD_ZONE * 0.75F;
    constexpr f32 BOTH_AXES = core::DEFAULT_DEAD_ZONE * 0.5F;
    app::Bindings bindings;
    // The dead zone is radial, as Move()'s: 0.15 on one axis, or 0.1 on both (length 0.14), is inside it.
    static_cast<void>(bindings.Handle(Stick(InputCode::PadRightX, ONE_AXIS)));
    CHECK(bindings.Pan().x == 0.0F);
    static_cast<void>(bindings.Handle(Stick(InputCode::PadRightX, BOTH_AXES)));
    static_cast<void>(bindings.Handle(Stick(InputCode::PadRightY, BOTH_AXES)));
    CHECK(bindings.Pan().x == 0.0F);
    CHECK(bindings.Pan().y == 0.0F);
}

TEST_CASE("the middle button drags the camera, C and the right stick's click snap it back") {
    app::Bindings bindings;
    const std::optional<app::ControlEvent> drag =
        bindings.Handle({ .device = platform::Device::Mouse, .code = InputCode::MouseMiddle, .pressed = true });
    CHECK(drag.value_or(app::ControlEvent{}).control == app::Control::DragCamera);
    CHECK(drag.value_or(app::ControlEvent{}).pressed);
    const std::optional<app::ControlEvent> dropped =
        bindings.Handle({ .device = platform::Device::Mouse, .code = InputCode::MouseMiddle });
    CHECK(dropped.value_or(app::ControlEvent{ .pressed = true }).control == app::Control::DragCamera);
    CHECK_FALSE(dropped.value_or(app::ControlEvent{ .pressed = true }).pressed);
    const std::optional<app::ControlEvent> key = bindings.Handle(Key(InputCode::KeyC, true));
    CHECK(key.value_or(app::ControlEvent{}).control == app::Control::SnapBack);
    const std::optional<app::ControlEvent> click = bindings.Handle(
        { .device = platform::Device::Gamepad, .code = InputCode::PadRightStick, .pressed = true, .value = 1.0F }
    );
    CHECK(click.value_or(app::ControlEvent{}).control == app::Control::SnapBack);
}

TEST_CASE("WASD and the arrows still move") {
    constexpr auto KEYS = std::to_array(
        { InputCode::KeyW,
          InputCode::KeyA,
          InputCode::KeyS,
          InputCode::KeyD,
          InputCode::KeyUp,
          InputCode::KeyLeft,
          InputCode::KeyDown,
          InputCode::KeyRight }
    );
    for (const InputCode code : KEYS) {
        app::Bindings bindings;
        static_cast<void>(bindings.Handle(Key(code, true)));
        const core::Vec2 move = bindings.Move();
        CHECK(std::hypot(move.x, move.y) == doctest::Approx(1.0F));
        CHECK(bindings.Pan().x == 0.0F);
        CHECK(bindings.Pan().y == 0.0F);
    }
}

TEST_CASE("the wheel zooms by its notches") {
    constexpr f32 NOTCHES = 2.0F;
    app::Bindings bindings;
    const app::ControlEvent wheel =
        bindings.Handle({ .device = platform::Device::Mouse, .code = InputCode::MouseWheel, .value = NOTCHES })
            .value_or(app::ControlEvent{});
    CHECK(wheel.control == app::Control::Zoom);
    CHECK(wheel.value == NOTCHES);
}

TEST_CASE("the left shoulder button zooms out") {
    app::Bindings bindings;
    const app::ControlEvent shoulder = bindings.Handle(Key(InputCode::PadLeftShoulder, true)).value_or(app::ControlEvent{});
    CHECK(shoulder.control == app::Control::Zoom);
    CHECK(shoulder.value < 0.0F);
}

TEST_CASE("minus zooms out and equals zooms in, one notch a press") {
    app::Bindings bindings;
    const app::ControlEvent zoomOut = bindings.Handle(Key(InputCode::KeyMinus, true)).value_or(app::ControlEvent{});
    const app::ControlEvent zoomIn = bindings.Handle(Key(InputCode::KeyEquals, true)).value_or(app::ControlEvent{});
    const std::optional<app::ControlEvent> released = bindings.Handle(Key(InputCode::KeyEquals, false));
    CHECK(zoomOut.control == app::Control::Zoom);
    CHECK(zoomOut.value == -1.0F);
    CHECK(zoomIn.control == app::Control::Zoom);
    CHECK(zoomIn.value == 1.0F);
    CHECK_FALSE(released.has_value());
}

TEST_CASE("the left button is Primary and carries Alt") {
    constexpr core::Vec2 WHERE{ .x = 10.0F, .y = 20.0F };
    app::Bindings bindings;
    const app::ControlEvent click = bindings
                                        .Handle(
                                            { .device = platform::Device::Mouse,
                                              .code = InputCode::MouseLeft,
                                              .pressed = true,
                                              .value = 1.0F,
                                              .position = WHERE,
                                              .alt = true }
                                        )
                                        .value_or(app::ControlEvent{});
    CHECK(click.control == app::Control::Primary);
    CHECK(click.position.x == WHERE.x);
    CHECK(click.position.y == WHERE.y);
    CHECK(click.alt);
}

TEST_CASE("the right button, Space and 1 to 5 drive their controls") {
    struct Pair {
        InputCode code;
        app::Control control;
    };
    constexpr std::array PAIRS{
        Pair{ .code = InputCode::MouseRight, .control = app::Control::Secondary },
        Pair{ .code = InputCode::KeySpace, .control = app::Control::Movement },
        Pair{ .code = InputCode::Key1, .control = app::Control::Special1 },
        Pair{ .code = InputCode::Key2, .control = app::Control::Special2 },
        Pair{ .code = InputCode::Key3, .control = app::Control::Special3 },
        Pair{ .code = InputCode::Key4, .control = app::Control::Special4 },
        Pair{ .code = InputCode::Key5, .control = app::Control::Ultimate },
    };
    app::Bindings bindings;
    for (const Pair& pair : PAIRS) {
        const std::optional<app::ControlEvent> down = bindings.Handle(Key(pair.code, true));
        const std::optional<app::ControlEvent> released = bindings.Handle(Key(pair.code, false));
        REQUIRE(down.has_value());
        REQUIRE(released.has_value());
        CHECK(down.value_or(app::ControlEvent{}).control == pair.control);
        CHECK(down.value_or(app::ControlEvent{}).pressed);
        CHECK_FALSE(released.value_or(app::ControlEvent{ .pressed = true }).pressed);
    }
}

TEST_CASE("a stick drifting inside its dead zone leaves the keyboard and mouse in use") {
    constexpr f32 DRIFT = 0.05F;
    app::DeviceInUse device;
    static_cast<void>(device.Take({ .device = platform::Device::Mouse, .code = InputCode::MouseLeft, .pressed = true }));
    const bool changed = device.Take(Stick(InputCode::PadLeftX, DRIFT));
    CHECK_FALSE(changed);
    CHECK(device.Used() == platform::Device::Mouse);
}

TEST_CASE("a stick held diagonally past its dead zone with each axis inside it puts the gamepad in use") {
    constexpr f32 DIAGONAL = 0.19F; // each axis under 0.2; the pair's length about 0.27, past it
    app::DeviceInUse device;
    static_cast<void>(device.Take({ .device = platform::Device::Mouse, .code = InputCode::MouseLeft, .pressed = true }));
    static_cast<void>(device.Take(Stick(InputCode::PadLeftX, DIAGONAL)));
    static_cast<void>(device.Take(Stick(InputCode::PadLeftY, DIAGONAL)));
    CHECK(device.Used() == platform::Device::Gamepad);
}

TEST_CASE("a right stick inside its dead zone leaves the keyboard and mouse in use, and one pushed over takes the pad") {
    constexpr f32 DRIFT = 0.15F;
    app::DeviceInUse device;
    static_cast<void>(device.Take({ .device = platform::Device::Mouse, .code = InputCode::MouseLeft, .pressed = true }));
    CHECK_FALSE(device.Take(Stick(InputCode::PadRightX, DRIFT)));
    CHECK(device.Used() == platform::Device::Mouse);
    CHECK(device.Take(Stick(InputCode::PadRightX, 1.0F)));
    CHECK(device.Used() == platform::Device::Gamepad);
}

TEST_CASE("the cursor moving after a gamepad press puts the mouse in use") {
    constexpr core::Vec2 HERE{ .x = 10.0F, .y = 20.0F };
    constexpr core::Vec2 THERE{ .x = 11.0F, .y = 20.0F };
    app::DeviceInUse device;
    static_cast<void>(device.TakeCursor(HERE));
    static_cast<void>(
        device.Take({ .device = platform::Device::Gamepad, .code = InputCode::PadLeftShoulder, .pressed = true })
    );
    const bool changed = device.TakeCursor(THERE);
    CHECK(changed);
    CHECK(device.Used() == platform::Device::Mouse);
}

TEST_CASE("the cursor standing still leaves the gamepad in use") {
    constexpr core::Vec2 HERE{ .x = 10.0F, .y = 20.0F };
    app::DeviceInUse device;
    static_cast<void>(device.TakeCursor(HERE));
    static_cast<void>(
        device.Take({ .device = platform::Device::Gamepad, .code = InputCode::PadLeftShoulder, .pressed = true })
    );
    const bool changed = device.TakeCursor(HERE);
    CHECK_FALSE(changed);
    CHECK(device.Used() == platform::Device::Gamepad);
}

TEST_CASE("F7 sends the debug burst") {
    app::Bindings bindings;
    const std::optional<app::ControlEvent> down = bindings.Handle(Key(InputCode::KeyF7, true));
    REQUIRE(down.has_value());
    CHECK(down.value_or(app::ControlEvent{}).control == app::Control::DebugBurst);
    CHECK(down.value_or(app::ControlEvent{}).pressed);
}

TEST_CASE("F8 shows or hides the arena's showcase seals") {
    app::Bindings bindings;
    const std::optional<app::ControlEvent> down = bindings.Handle(Key(InputCode::KeyF8, true));
    REQUIRE(down.has_value());
    CHECK(down.value_or(app::ControlEvent{}).control == app::Control::ToggleShowcase);
    CHECK(down.value_or(app::ControlEvent{}).pressed);
}

TEST_CASE("F3 toggles the debug sight") {
    app::Bindings bindings;
    const std::optional<app::ControlEvent> down = bindings.Handle(Key(InputCode::KeyF3, true));
    REQUIRE(down.has_value());
    CHECK(down.value_or(app::ControlEvent{}).control == app::Control::ToggleDebugSight);
    CHECK(down.value_or(app::ControlEvent{}).pressed);
}

TEST_CASE("P and the gamepad's Back pause in every scene") {
    app::Bindings bindings;
    const std::optional<app::ControlEvent> key = bindings.Handle(Key(InputCode::KeyP, true));
    REQUIRE(key.has_value());
    CHECK(key.value_or(app::ControlEvent{}).control == app::Control::Pause);
    const std::optional<app::ControlEvent> pad =
        bindings.Handle({ .device = platform::Device::Gamepad, .code = InputCode::PadBack, .pressed = true, .value = 1.0F });
    REQUIRE(pad.has_value());
    CHECK(pad.value_or(app::ControlEvent{}).control == app::Control::Pause);
}

TEST_CASE("the gamepad's Start asks to quit") {
    app::Bindings bindings;
    const std::optional<app::ControlEvent> pad =
        bindings.Handle({ .device = platform::Device::Gamepad, .code = InputCode::PadStart, .pressed = true, .value = 1.0F });
    REQUIRE(pad.has_value());
    CHECK(pad.value_or(app::ControlEvent{}).control == app::Control::Quit);
    CHECK(pad.value_or(app::ControlEvent{}).pressed);
}

platform::InputEvent Pad(InputCode code, bool pressed) {
    return { .device = platform::Device::Gamepad, .code = code, .pressed = pressed, .value = pressed ? 1.0F : 0.0F };
}

platform::InputEvent Removed() {
    return { .device = platform::Device::Gamepad, .code = InputCode::PadRemoved };
}

TEST_CASE("T and the gamepad's Y show the target cursor, Enter and A confirm it") {
    app::Bindings bindings;
    const auto control = [&bindings](const platform::InputEvent& input) {
        return bindings.Handle(input).value_or(app::ControlEvent{}).control;
    };
    CHECK(control(Key(InputCode::KeyT, true)) == app::Control::TargetCursor);
    CHECK(control(Pad(InputCode::PadNorth, true)) == app::Control::TargetCursor);
    CHECK(control(Key(InputCode::KeyEnter, true)) == app::Control::Confirm);
    CHECK(control(Pad(InputCode::PadSouth, true)) == app::Control::Confirm);
}

TEST_CASE("the d-pad moves like the arrow keys") {
    app::Bindings bindings;
    CHECK_FALSE(bindings.Handle(Pad(InputCode::PadDpadLeft, true)).has_value());
    CHECK(bindings.Move().x == doctest::Approx(-1.0F));
    static_cast<void>(bindings.Handle(Pad(InputCode::PadDpadLeft, false)));
    static_cast<void>(bindings.Handle(Pad(InputCode::PadDpadDown, true)));
    CHECK(bindings.Move().y == doctest::Approx(1.0F));
    static_cast<void>(bindings.Handle(Pad(InputCode::PadDpadDown, false)));
    CHECK(bindings.Move().y == 0.0F);
}

TEST_CASE("a gamepad's removal lets go of its sticks and d-pad, and keeps the keyboard's keys") {
    app::Bindings bindings;
    static_cast<void>(bindings.Handle(Stick(InputCode::PadLeftX, 0.9F)));
    static_cast<void>(bindings.Handle(Stick(InputCode::PadRightY, 0.9F)));
    static_cast<void>(bindings.Handle(Pad(InputCode::PadDpadUp, true)));
    static_cast<void>(bindings.Handle(Key(InputCode::KeyW, true)));
    const std::optional<app::ControlEvent> removed = bindings.Handle(Removed());
    CHECK_FALSE(removed.has_value());
    CHECK(bindings.Pan().y == 0.0F);
    CHECK(bindings.Pan().x == 0.0F);
    CHECK(bindings.Move().x == doctest::Approx(0.0F));
    CHECK(bindings.Move().y == doctest::Approx(-1.0F));
    static_cast<void>(bindings.Handle(Key(InputCode::KeyW, false)));
    CHECK(bindings.Move().x == 0.0F);
    CHECK(bindings.Move().y == 0.0F);
}

TEST_CASE("letting go of everything stops the walk and the pan") {
    app::Bindings bindings;
    static_cast<void>(bindings.Handle(Key(InputCode::KeyW, true)));
    static_cast<void>(bindings.Handle(Key(InputCode::KeyI, true)));
    static_cast<void>(bindings.Handle(Stick(InputCode::PadLeftX, 0.9F)));
    static_cast<void>(bindings.Handle(Stick(InputCode::PadRightX, 0.9F)));
    bindings.ReleaseAll();
    CHECK(bindings.Move().x == 0.0F);
    CHECK(bindings.Move().y == 0.0F);
    CHECK(bindings.Pan().x == 0.0F);
    CHECK(bindings.Pan().y == 0.0F);
    static_cast<void>(bindings.Handle(Key(InputCode::KeyW, false)));
    CHECK(bindings.Move().y == 0.0F);
    CHECK(bindings.Pan().y == 0.0F);
}

TEST_CASE("a gamepad's removal never puts the gamepad in use") {
    app::DeviceInUse device;
    static_cast<void>(device.Take({ .device = platform::Device::Mouse, .code = InputCode::MouseLeft, .pressed = true }));
    CHECK_FALSE(device.Take(Removed()));
    CHECK(device.Used() == platform::Device::Mouse);
}

TEST_CASE("a removal zeroes the sticks the device in use remembers") {
    app::DeviceInUse device;
    static_cast<void>(device.Take(Stick(InputCode::PadLeftX, 0.15F)));
    static_cast<void>(device.Take(Removed()));
    static_cast<void>(device.Take({ .device = platform::Device::Mouse, .code = InputCode::MouseLeft, .pressed = true }));
    CHECK_FALSE(device.Take(Stick(InputCode::PadLeftY, 0.15F))); // 0.15 alone is inside the zone; a kept 0.15 x would not be
    CHECK(device.Used() == platform::Device::Mouse);
}

TEST_CASE("releasing the device in use zeroes the sticks it remembers") {
    app::DeviceInUse device;
    static_cast<void>(device.Take(Stick(InputCode::PadLeftX, 0.9F)));
    device.ReleaseSticks();
    static_cast<void>(device.Take({ .device = platform::Device::Mouse, .code = InputCode::MouseLeft, .pressed = true }));
    CHECK_FALSE(device.Take(Stick(InputCode::PadLeftY, 0.15F))); // a kept 0.9 x would put the gamepad back in use
    CHECK(device.Used() == platform::Device::Mouse);
}

TEST_CASE("each stick's dead zone is the settings'") {
    app::Bindings bindings{ core::StickDeadZones{ .left = 0.4F, .right = 0.1F } };
    static_cast<void>(bindings.Handle(Stick(InputCode::PadLeftX, 0.35F)));
    CHECK(bindings.Move().x == 0.0F);
    static_cast<void>(bindings.Handle(Stick(InputCode::PadLeftX, 0.45F)));
    CHECK(bindings.Move().x > 0.0F);
    static_cast<void>(bindings.Handle(Stick(InputCode::PadRightX, 0.15F)));
    CHECK(bindings.Pan().x > 0.0F);
    app::DeviceInUse device{ core::StickDeadZones{ .left = 0.4F, .right = 0.1F } };
    static_cast<void>(device.Take({ .device = platform::Device::Mouse, .code = InputCode::MouseLeft, .pressed = true }));
    CHECK_FALSE(device.Take(Stick(InputCode::PadLeftX, 0.35F)));
    CHECK(device.Take(Stick(InputCode::PadRightX, 0.15F)));
}

TEST_CASE("a trigger past half a pull puts the gamepad in use, one resting doesn't") {
    app::DeviceInUse device;
    static_cast<void>(device.Take({ .device = platform::Device::Mouse, .code = InputCode::MouseLeft, .pressed = true }));
    CHECK_FALSE(device.Take(Stick(InputCode::PadLeftTrigger, 0.1F)));
    CHECK(device.Used() == platform::Device::Mouse);
    CHECK(device.Take(Stick(InputCode::PadRightTrigger, 0.6F)));
    CHECK(device.Used() == platform::Device::Gamepad);
}

TEST_CASE("an input acts only when it gives a control or moves the walk or the pan") {
    struct Case {
        const char* why;
        platform::InputEvent input;
        bool acted;
    };
    constexpr f32 INSIDE = core::DEFAULT_DEAD_ZONE * 0.9F;
    const std::array cases{
        Case{
            .why = "a left stick drifting inside its dead zone", .input = Stick(InputCode::PadLeftX, INSIDE), .acted = false },
        Case{ .why = "a right stick drifting inside its dead zone",
              .input = Stick(InputCode::PadRightY, -INSIDE),
              .acted = false },
        Case{ .why = "a left stick pushed past it", .input = Stick(InputCode::PadLeftX, 0.9F), .acted = true },
        Case{ .why = "a right stick pushed past it", .input = Stick(InputCode::PadRightX, 0.9F), .acted = true },
        Case{ .why = "a movement key", .input = Key(InputCode::KeyD, true), .acted = true },
        Case{ .why = "a pan key", .input = Key(InputCode::KeyJ, true), .acted = true },
        Case{ .why = "a control's key", .input = Key(InputCode::KeyP, true), .acted = true },
        Case{ .why = "the wheel",
              .input = { .device = platform::Device::Mouse, .code = InputCode::MouseWheel, .value = 1.0F },
              .acted = true },
    };
    for (const Case& sample : cases) {
        INFO(sample.why);
        app::Bindings bindings;
        static_cast<void>(bindings.Handle(sample.input));
        CHECK(bindings.Acted() == sample.acted);
    }
    app::Bindings bindings;
    static_cast<void>(bindings.Handle(Stick(InputCode::PadLeftX, 0.9F)));
    static_cast<void>(bindings.Handle(Stick(InputCode::PadLeftX, INSIDE)));
    CHECK(bindings.Acted()); // back into the dead zone: the walk stops
    static_cast<void>(bindings.Handle(Stick(InputCode::PadLeftX, -INSIDE)));
    CHECK_FALSE(bindings.Acted()); // still at rest
}

} // namespace
