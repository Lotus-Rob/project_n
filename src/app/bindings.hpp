#pragma once

/// @file
/// @ingroup app
/// Bindings: the table from the player's physical inputs to the game's
/// controls, and the held movement they add up to. Pure: tested with constructed input events.

#include "core/settings.hpp"
#include "core/types.hpp"
#include "core/vec2.hpp"
#include "platform/window.hpp"

#include <optional>
#include <vector>

namespace app {

/// What the player can ask for, whatever the device.
enum class Control : u8 {
    Move,             ///< Walk, or pan without a follow target: an axis pair, held.
    PanCamera,        ///< Pan the roaming camera: an axis pair, held (Bindings::Pan()).
    DragCamera,       ///< Drag the roaming camera by the pointer: a button.
    SnapBack,         ///< Bring the camera back to the player: a button.
    Primary,          ///< The left button: casts the generator, or selects what is under the pointer.
    Secondary,        ///< The right button: casts the spender, or outside combat drags the camera (DragsCamera()).
    Movement,         ///< Space: casts the movement ability.
    Special1,         ///< Key 1.
    Special2,         ///< Key 2.
    Special3,         ///< Key 3.
    Special4,         ///< Key 4.
    Ultimate,         ///< Key 5.
    Zoom,             ///< Zoom the camera by `value` notches.
    Quit,             ///< Leave the game.
    Pause,            ///< Pause or resume the game in every scene: P and the gamepad's Back.
    AdvanceCalendar,  ///< Let a month pass (a debug key).
    Save,             ///< Save the game (a debug key).
    Load,             ///< Load the save (a debug key).
    ToggleRecording,  ///< Start or finish recording a replay (a debug key).
    PlayReplay,       ///< Play the replay or stop it (a debug key).
    CycleScene,       ///< Switch to the next scene (a debug key).
    DebugBurst,       ///< Hit every fox thousands of times (a debug key).
    TargetCursor,     ///< Show the target cursor, or hide it: T and the gamepad's Y.
    Confirm,          ///< Walk to the target cursor's tile: Enter and the gamepad's A.
    ToggleShowcase,   ///< Hide or show the arena's showcase seals (a debug key).
    ToggleDebugSight, ///< See the whole world map through the fog, or stop (a debug key).
};

/// A control pressed or released.
struct ControlEvent {
    /// Which control.
    Control control = Control::Quit;
    /// Whether it went down (false: up). Zoom only ever goes down.
    bool pressed = false;
    /// Zoom's notches; 1 for a pressed button, 0 for a released one.
    f32 value = 0.0F;
    /// For a mouse button, the pointer in window coordinates.
    core::Vec2 position{};
    /// For a mouse button, whether Alt was held.
    bool alt = false;
};

/// One entry of the table.
struct Binding {
    /// The physical input.
    platform::InputCode code = platform::InputCode::KeyW;
    /// The control it drives.
    Control control = Control::Quit;
    /// For a Move key, the way it points; for a Zoom button, its notches in `x`.
    core::Vec2 direction{};
};

/// How far a trigger is pulled, of its full travel, before it counts as the player's hand: half a pull, so a resting
/// trigger's noise never switches the prompts.
inline constexpr f32 TRIGGER_IN_USE = 0.5F;

/// The device the player used last: what prompts will show, and whether the mouse cursor hovers.
class DeviceInUse {
public:
    /// A device in use judging each stick by its own dead zone.
    explicit DeviceInUse(core::StickDeadZones deadZones = {});

    /// Notes the device `input` came from; true when what prompts show changed (a gamepad after the
    /// keyboard or mouse, or the other way, or a gamepad of another family). A stick counts as
    /// used only past its dead zone (either stick), judged on both axes as Bindings::Move() and Pan() judge them, each by its
    /// own dead zone, and a trigger only past TRIGGER_IN_USE. A gamepad's removal zeroes the sticks and changes nothing else.
    [[nodiscard]] bool Take(const platform::InputEvent& input);

    /// Forgets where the sticks were, as a removed gamepad does: a window that lost the focus never hears them return to rest.
    void ReleaseSticks();

    /// Notes where the mouse cursor is over the window (none when it isn't): its moving is the mouse
    /// in use, though no input event says so. True when what prompts show changed, as Take().
    [[nodiscard]] bool TakeCursor(std::optional<core::Vec2> cursor);

    /// The device used last: the keyboard at the start.
    [[nodiscard]] platform::Device Used() const {
        return m_device;
    }

    /// The family of the gamepad used last; Other while the keyboard or mouse is in use.
    [[nodiscard]] platform::GamepadFamily Family() const {
        return m_family;
    }

private:
    core::StickDeadZones m_deadZones;
    platform::Device m_device = platform::Device::Keyboard;
    platform::GamepadFamily m_family = platform::GamepadFamily::Other;
    core::Vec2 m_stick{};                              // the left stick's position as its axis events last put it
    core::Vec2 m_rightStick{};                         // the right stick's, likewise
    std::optional<core::Vec2> m_cursor = std::nullopt; // where TakeCursor() saw the cursor last
};

/// The bindings in use, and the held state of the inputs that drive Move.
class Bindings {
public:
    /// The default bindings: WASD, the arrow keys, the d-pad and the left stick move; I, J, K, L and the right stick pan the
    /// camera, the middle button drags it, C, the right stick's click and a middle click that drags nothing (Drag::Release())
    /// snap it back; the left button casts or selects, the right casts, Space and 1 to 5 cast; the wheel, the shoulder buttons
    /// and `-` and `=` zoom (every camera action by mouse, keyboard and gamepad); Escape and the gamepad's Start ask to quit (a
    /// second press confirms); P and the gamepad's Back pause the world; T and the gamepad's Y show or hide the target cursor,
    /// Enter and the gamepad's A walk to its tile; M, F2, F3, F5, F9, F6 and F10 are the debug keys. Code, not data; bindings
    /// become data (a YAML table the player's rebinds save over) when rebinding lands with the settings screen.
    ///
    /// The left stick's dead zone judges Move() and the right stick's judges Pan().
    explicit Bindings(core::StickDeadZones deadZones = {});

    /// The control `input` presses or releases, if any. Any gamepad's removal lets go of all gamepad input, the
    /// removed pad's or not: held buttons and both sticks, and gives none. Movement inputs update Move() instead and
    /// give none, so a key pressed and released between two frames still gives both events but
    /// leaves Move() as it was.
    [[nodiscard]] std::optional<ControlEvent> Handle(const platform::InputEvent& input);

    /// Whether the last Handle() acted: gave a control, or changed Move() or Pan(). A stick moving inside its dead zone, or an
    /// input no binding uses, didn't, so it changes nothing drawn.
    [[nodiscard]] bool Acted() const {
        return m_acted;
    }

    /// The first binding of `control` on the device's inputs: a gamepad's when `device` is the gamepad, else the keyboard's
    /// or the mouse's. None when it has none there.
    [[nodiscard]] std::optional<platform::InputCode> InputFor(Control control, platform::Device device) const;

    /// Where the held movement points: the keys held, else the stick past its dead zone, at most 1 long.
    [[nodiscard]] core::Vec2 Move() const;

    /// Where the held camera pan points: I, J, K and L held, else the right stick past its dead zone, at most 1 long.
    [[nodiscard]] core::Vec2 Pan() const;

    /// Lets go of every held key and puts both sticks at rest: Move() and Pan() are zero until the next press.
    void ReleaseAll();

private:
    core::StickDeadZones m_deadZones;
    std::vector<Binding> m_table;
    u64 m_heldKeys = 0; // a bit per InputCode of a Move or PanCamera key held down
    core::Vec2 m_stick{};
    core::Vec2 m_panStick{};
    bool m_acted = false; // Acted()

    // Handle() before it notes whether it acted.
    [[nodiscard]] std::optional<ControlEvent> Take(const platform::InputEvent& input);
};

} // namespace app
