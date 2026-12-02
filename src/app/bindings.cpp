#include "app/bindings.hpp"

#include "core/assert.hpp"
#include "core/cxx23.hpp" // IWYU pragma: keep
#include "core/profile.hpp"

namespace app {

namespace {

using platform::InputCode;

constexpr core::Vec2 MOVE_UP{ .x = 0.0F, .y = -1.0F };
constexpr core::Vec2 MOVE_DOWN{ .x = 0.0F, .y = 1.0F };
constexpr core::Vec2 MOVE_LEFT{ .x = -1.0F, .y = 0.0F };
constexpr core::Vec2 MOVE_RIGHT{ .x = 1.0F, .y = 0.0F };

// PadRemoved is the last code: a code added after it goes here instead.
static_assert(
    std::to_underlying(InputCode::PadRemoved) < std::numeric_limits<u64>::digits,
    "Bit() gives each input code a bit of a u64"
);

constexpr u64 Bit(InputCode code) {
    return u64{ 1 } << std::to_underlying(code);
}

/// The held bits of every gamepad code.
constexpr u64 GAMEPAD_BITS = [] {
    u64 bits = 0;
    for (u8 code = 0; code <= std::to_underlying(InputCode::PadRemoved); ++code) {
        if (platform::DeviceOf(static_cast<InputCode>(code)) == platform::Device::Gamepad) {
            bits |= Bit(static_cast<InputCode>(code));
        }
    }
    return bits;
}();

f32 Length(core::Vec2 vec) {
    return std::hypot(vec.x, vec.y);
}

/// The held direction of `control`'s keys, else its stick past `deadZone`, at most 1 long.
core::Vec2 Held(const std::vector<Binding>& table, u64 heldKeys, Control control, core::Vec2 stick, f32 deadZone) {
    core::Vec2 keys{};
    for (const Binding& binding : table) {
        if (binding.control == control && (heldKeys & Bit(binding.code)) != 0) {
            keys = keys + binding.direction;
        }
    }
    if (const f32 length = Length(keys); length > 0.0F) {
        return keys * (1.0F / length);
    }
    const f32 length = Length(stick);
    if (length <= deadZone) {
        return {};
    }
    // Rescaled so movement starts from zero at the dead zone's edge.
    const f32 travel = std::min((length - deadZone) / (1.0F - deadZone), 1.0F);
    return stick * (travel / length);
}

} // namespace

Bindings::Bindings(core::StickDeadZones deadZones)
  : m_deadZones{ deadZones }
  , m_table{
      { .code = InputCode::KeyW, .control = Control::Move, .direction = MOVE_UP },
      { .code = InputCode::KeyA, .control = Control::Move, .direction = MOVE_LEFT },
      { .code = InputCode::KeyS, .control = Control::Move, .direction = MOVE_DOWN },
      { .code = InputCode::KeyD, .control = Control::Move, .direction = MOVE_RIGHT },
      { .code = InputCode::KeyUp, .control = Control::Move, .direction = MOVE_UP },
      { .code = InputCode::KeyLeft, .control = Control::Move, .direction = MOVE_LEFT },
      { .code = InputCode::KeyDown, .control = Control::Move, .direction = MOVE_DOWN },
      { .code = InputCode::KeyRight, .control = Control::Move, .direction = MOVE_RIGHT },
      { .code = InputCode::PadDpadUp, .control = Control::Move, .direction = MOVE_UP },
      { .code = InputCode::PadDpadLeft, .control = Control::Move, .direction = MOVE_LEFT },
      { .code = InputCode::PadDpadDown, .control = Control::Move, .direction = MOVE_DOWN },
      { .code = InputCode::PadDpadRight, .control = Control::Move, .direction = MOVE_RIGHT },
      { .code = InputCode::PadLeftX, .control = Control::Move, .direction = MOVE_RIGHT },
      { .code = InputCode::PadLeftY, .control = Control::Move, .direction = MOVE_DOWN },
      { .code = InputCode::KeyI, .control = Control::PanCamera, .direction = MOVE_UP },
      { .code = InputCode::KeyJ, .control = Control::PanCamera, .direction = MOVE_LEFT },
      { .code = InputCode::KeyK, .control = Control::PanCamera, .direction = MOVE_DOWN },
      { .code = InputCode::KeyL, .control = Control::PanCamera, .direction = MOVE_RIGHT },
      { .code = InputCode::PadRightX, .control = Control::PanCamera, .direction = MOVE_RIGHT },
      { .code = InputCode::PadRightY, .control = Control::PanCamera, .direction = MOVE_DOWN },
      { .code = InputCode::MouseMiddle, .control = Control::DragCamera },
      { .code = InputCode::KeyC, .control = Control::SnapBack },
      { .code = InputCode::PadRightStick, .control = Control::SnapBack },
      { .code = InputCode::MouseLeft, .control = Control::Primary },
      { .code = InputCode::MouseRight, .control = Control::Secondary },
      { .code = InputCode::KeySpace, .control = Control::Movement },
      { .code = InputCode::Key1, .control = Control::Special1 },
      { .code = InputCode::Key2, .control = Control::Special2 },
      { .code = InputCode::Key3, .control = Control::Special3 },
      { .code = InputCode::Key4, .control = Control::Special4 },
      { .code = InputCode::Key5, .control = Control::Ultimate },
      { .code = InputCode::MouseWheel, .control = Control::Zoom },
      { .code = InputCode::PadLeftShoulder, .control = Control::Zoom, .direction = MOVE_LEFT },
      { .code = InputCode::PadRightShoulder, .control = Control::Zoom, .direction = MOVE_RIGHT },
      { .code = InputCode::KeyMinus, .control = Control::Zoom, .direction = MOVE_LEFT },
      { .code = InputCode::KeyEquals, .control = Control::Zoom, .direction = MOVE_RIGHT },
      { .code = InputCode::KeyEscape, .control = Control::Quit },
      { .code = InputCode::PadStart, .control = Control::Quit },
      { .code = InputCode::KeyP, .control = Control::Pause },
      { .code = InputCode::PadBack, .control = Control::Pause },
      { .code = InputCode::KeyT, .control = Control::TargetCursor },
      { .code = InputCode::PadNorth, .control = Control::TargetCursor },
      { .code = InputCode::KeyEnter, .control = Control::Confirm },
      { .code = InputCode::PadSouth, .control = Control::Confirm },
      { .code = InputCode::KeyM, .control = Control::AdvanceCalendar },
      { .code = InputCode::KeyF2, .control = Control::CycleScene },
      { .code = InputCode::KeyF3, .control = Control::ToggleDebugSight },
      { .code = InputCode::KeyF5, .control = Control::Save },
      { .code = InputCode::KeyF9, .control = Control::Load },
      { .code = InputCode::KeyF6, .control = Control::ToggleRecording },
      { .code = InputCode::KeyF7, .control = Control::DebugBurst },
      { .code = InputCode::KeyF8, .control = Control::ToggleShowcase },
      { .code = InputCode::KeyF10, .control = Control::PlayReplay },
  } {
    PN_ASSERT(deadZones.LeavesTravel(), "a dead zone is at least 0 and under 1");
}

std::optional<ControlEvent> Bindings::Handle(const platform::InputEvent& input) {
    PN_PROFILE_ZONE();
    const core::Vec2 move = Move();
    const core::Vec2 pan = Pan();
    std::optional<ControlEvent> control = Take(input);
    m_acted = control.has_value() || Move() != move || Pan() != pan;
    return control;
}

std::optional<ControlEvent> Bindings::Take(const platform::InputEvent& input) {
    if (input.code == InputCode::PadRemoved) {
        m_heldKeys &= ~GAMEPAD_BITS;
        m_stick = {};
        m_panStick = {};
        return std::nullopt;
    }
    const auto found = std::ranges::find(m_table, input.code, &Binding::code);
    if (found == m_table.end()) {
        return std::nullopt;
    }
    if (found->control == Control::Move) {
        if (input.code == InputCode::PadLeftX) {
            m_stick.x = input.value;
        }
        else if (input.code == InputCode::PadLeftY) {
            m_stick.y = input.value;
        }
        else if (input.pressed) {
            m_heldKeys |= Bit(input.code);
        }
        else {
            m_heldKeys &= ~Bit(input.code);
        }
        return std::nullopt;
    }
    if (found->control == Control::PanCamera) {
        if (input.code == InputCode::PadRightX) {
            m_panStick.x = input.value;
        }
        else if (input.code == InputCode::PadRightY) {
            m_panStick.y = input.value;
        }
        else if (input.pressed) {
            m_heldKeys |= Bit(input.code);
        }
        else {
            m_heldKeys &= ~Bit(input.code);
        }
        return std::nullopt;
    }
    if (found->control == Control::Zoom) {
        if (input.code == InputCode::MouseWheel) {
            return ControlEvent{ .control = Control::Zoom, .pressed = true, .value = input.value };
        }
        if (!input.pressed) {
            return std::nullopt;
        }
        return ControlEvent{ .control = Control::Zoom, .pressed = true, .value = found->direction.x };
    }
    return ControlEvent{
        .control = found->control, .pressed = input.pressed, .value = input.value, .position = input.position, .alt = input.alt
    };
}

DeviceInUse::DeviceInUse(core::StickDeadZones deadZones)
  : m_deadZones{ deadZones } {
    PN_ASSERT(deadZones.LeavesTravel(), "a dead zone is at least 0 and under 1");
}

bool DeviceInUse::Take(const platform::InputEvent& input) {
    PN_PROFILE_ZONE();
    if (input.code == InputCode::PadRemoved) {
        ReleaseSticks();
        return false;
    }
    if ((input.code == InputCode::PadLeftTrigger || input.code == InputCode::PadRightTrigger) &&
        input.value <= TRIGGER_IN_USE) {
        return false; // a trigger at rest: its noise isn't the player's hand
    }
    const bool left = input.code == InputCode::PadLeftX || input.code == InputCode::PadLeftY;
    const bool right = input.code == InputCode::PadRightX || input.code == InputCode::PadRightY;
    if (left || right) {
        core::Vec2& stick = left ? m_stick : m_rightStick;
        (input.code == InputCode::PadLeftX || input.code == InputCode::PadRightX ? stick.x : stick.y) = input.value;
        if (Length(stick) <= (left ? m_deadZones.left : m_deadZones.right)) {
            return false; // a stick at rest, or drifting: not the player's hand
        }
    }
    const bool keyboardOrMouse = input.device != platform::Device::Gamepad;
    const bool same =
        keyboardOrMouse == (m_device != platform::Device::Gamepad) && (keyboardOrMouse || input.family == m_family);
    m_device = input.device;
    m_family = input.family;
    return !same;
}

void DeviceInUse::ReleaseSticks() {
    m_stick = {};
    m_rightStick = {};
}

bool DeviceInUse::TakeCursor(std::optional<core::Vec2> cursor) {
    PN_PROFILE_ZONE();
    // Bit for bit, as HeldInput compares: any change of position is a move (-Wfloat-equal rules out ==).
    const bool moved = cursor && (!m_cursor || std::bit_cast<u64>(*cursor) != std::bit_cast<u64>(*m_cursor));
    m_cursor = cursor;
    return moved && Take({ .device = platform::Device::Mouse });
}

void Bindings::ReleaseAll() {
    m_heldKeys = 0;
    m_stick = {};
    m_panStick = {};
}

std::optional<platform::InputCode> Bindings::InputFor(Control control, platform::Device device) const {
    const bool gamepad = device == platform::Device::Gamepad;
    const auto found = std::ranges::find_if(m_table, [&](const Binding& binding) {
        return binding.control == control && (platform::DeviceOf(binding.code) == platform::Device::Gamepad) == gamepad;
    });
    if (found == m_table.end()) {
        return std::nullopt;
    }
    return found->code;
}

core::Vec2 Bindings::Move() const {
    PN_PROFILE_ZONE();
    return Held(m_table, m_heldKeys, Control::Move, m_stick, m_deadZones.left);
}

core::Vec2 Bindings::Pan() const {
    PN_PROFILE_ZONE();
    return Held(m_table, m_heldKeys, Control::PanCamera, m_panStick, m_deadZones.right);
}

} // namespace app
