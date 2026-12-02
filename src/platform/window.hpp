#pragma once

/// @file
/// @ingroup platform
/// The game's window and its events.

#include "core/error.hpp"
#include "core/types.hpp"
#include "core/vec2.hpp"

#include <expected>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace platform {

/// A display and its current mode, as the log names it.
struct DisplayMode {
    /// SDL's ID for the display; 0 for none.
    u32 id = 0;
    /// The name the system gives it (a connector such as `DP-2` on Linux); empty when it has none.
    // NOLINTNEXTLINE(readability-redundant-member-init): designated initializers omit it; Clang warns without one
    std::string name{};
    /// Its width in pixels.
    i32 width = 0;
    /// Its height in pixels.
    i32 height = 0;
    /// Its refresh rate exactly, in hertz, as this over refreshDenominator; 0 when unknown.
    i32 refreshNumerator = 0;
    /// The refresh rate's denominator; 0 when unknown.
    i32 refreshDenominator = 0;

    /// Its refresh rate in hertz; 0 when unknown.
    [[nodiscard]] f64 RefreshHz() const {
        return refreshDenominator == 0 ? 0.0 : static_cast<f64>(refreshNumerator) / refreshDenominator;
    }

    /// Whether both are the same display in the same mode, exactly.
    bool operator==(const DisplayMode&) const = default;
};

/// What the window's events have said so far.
struct WindowState {
    /// The player asked to quit (closed the window).
    bool quitRequested = false;
    /// The window can be seen: neither hidden nor minimised. Nothing is drawn while it can't.
    bool visible = true;
    /// The window has the keyboard focus.
    bool focused = true;
    /// The window lost the keyboard focus during the last Poll, though it may have it again (`focused`).
    bool focusLost = false;
    /// The window is minimised (unlike `visible`, not merely covered by another window).
    bool minimised = false;
    /// The last Poll saw the window resized, exposed, shown or restored, or put on another display or mode: what it
    /// showed may be gone, so the next frame draws it again.
    bool redraw = false;
    /// How many of the last Poll's events were the pointer's moves or the window's and the displays' events: those that may
    /// change the picture without being one of the player's inputs (which `inputs` holds). A gamepad's or joystick's own
    /// events never count, so a resting stick's noise is no event.
    u32 events = 0;
    /// The window's width in window coordinates, the ones InputEvent::position uses.
    i32 width = 0;
    /// Its height, likewise.
    i32 height = 0;
    /// The display the window is on, read when it opens and again whenever SDL says it was shown, went fullscreen,
    /// moved to another display or that display's mode changed: a compositor may place a new window on another display
    /// than the one SDL opened it on.
    DisplayMode display{};
};

/// The log line naming `mode`, `display: WxH at N Hz (name)`, which `project_n measure` reads to judge whether a run's
/// frames were paced by the display.
[[nodiscard]] std::string DisplayLine(const DisplayMode& mode);

/// Records that the window is now on `now`, as Window::Open and Poll do: returns whether that differs from
/// `state.display` (another display, or the same one's mode changed), which is when the log names it again.
bool MoveToDisplay(WindowState& state, const DisplayMode& now);

/// The kind of device an input came from.
enum class Device : u8 {
    Keyboard, ///< A key.
    Mouse,    ///< A mouse button or the wheel.
    Gamepad,  ///< A gamepad's button or stick.
};

/// The family a gamepad belongs to, which decides how its buttons are drawn in prompts.
enum class GamepadFamily : u8 {
    Other,       ///< Not a gamepad, or one of no known family: the Xbox layout's names.
    Xbox,        ///< Xbox controllers and their copies.
    PlayStation, ///< PlayStation controllers.
    Nintendo,    ///< Nintendo controllers.
};

/// A physical input the game knows. SDL's standard gamepad layout gives every controller the same
/// buttons and sticks. Only the inputs the default bindings use; rebinding adds the rest.
enum class InputCode : u8 {
    KeyW,
    KeyA,
    KeyS,
    KeyD,
    KeyUp,
    KeyLeft,
    KeyDown,
    KeyRight,
    KeyEscape,
    KeyM,
    KeyF2,
    KeyF3,
    KeyF5,
    KeyF6,
    KeyF7,
    KeyF8,
    KeyF9,
    KeyF10,
    MouseLeft,
    MouseWheel,       ///< `value`: notches turned, positive away from the player.
    PadLeftX,         ///< `value`: -1 (left) to 1 (right).
    PadLeftY,         ///< `value`: -1 (up) to 1 (down).
    PadLeftShoulder,  ///< The left bumper.
    PadRightShoulder, ///< The right bumper.
    MouseRight,
    KeySpace,
    Key1,
    Key2,
    Key3,
    Key4,
    Key5,
    MouseMiddle,   ///< The middle button (the wheel's click).
    PadRightX,     ///< `value`: -1 (left) to 1 (right).
    PadRightY,     ///< `value`: -1 (up) to 1 (down).
    PadRightStick, ///< The right stick's click.
    KeyI,
    KeyJ,
    KeyK,
    KeyL,
    KeyC,
    KeyMinus,  ///< The key right of 0 on a US keyboard, by its place.
    KeyEquals, ///< The key right of KeyMinus, by its place.
    KeyP,
    PadBack, ///< SDL's Back button: Xbox's View, PlayStation's Share or Create, Switch's Minus.
    KeyT,
    KeyEnter,     ///< Return, and the keypad's Enter.
    PadSouth,     ///< The face button at the bottom: Xbox's A, PlayStation's Cross, Switch's B.
    PadNorth,     ///< The face button at the top: Xbox's Y, PlayStation's Triangle, Switch's X.
    PadDpadUp,    ///< The d-pad's up.
    PadDpadDown,  ///< The d-pad's down.
    PadDpadLeft,  ///< The d-pad's left.
    PadDpadRight, ///< The d-pad's right.
    PadStart,     ///< SDL's Start button: Xbox's Menu, PlayStation's Options, Switch's Plus.
    PadEast,      ///< The face button at the right: Xbox's B, PlayStation's Circle, Switch's A.
    PadWest,      ///< The face button at the left: Xbox's X, PlayStation's Square, Switch's Y.
    /// The left trigger. `value`: 0 (at rest) to 1 (pulled). An axis, not a button: whoever binds it picks the press point.
    PadLeftTrigger,
    /// The right trigger; as PadLeftTrigger.
    PadRightTrigger,
    /// Not an input: a gamepad was disconnected. `family` is the removed pad's as SDL still reports it.
    PadRemoved,
};

/// The device `code` is read from. A switch over every code can't satisfy both -Wswitch-default and
/// -Wcovered-switch-default, so a new Pad code is added to the gamepad list here; a static_assert on PadButtonInput's button
/// table (window.cpp) backs it.
[[nodiscard]] constexpr Device DeviceOf(InputCode code) {
    if (code == InputCode::MouseLeft || code == InputCode::MouseRight || code == InputCode::MouseMiddle ||
        code == InputCode::MouseWheel) {
        return Device::Mouse;
    }
    const bool pad = code == InputCode::PadLeftX || code == InputCode::PadLeftY || code == InputCode::PadLeftShoulder ||
                     code == InputCode::PadRightShoulder || code == InputCode::PadRightX || code == InputCode::PadRightY ||
                     code == InputCode::PadRightStick || code == InputCode::PadBack || code == InputCode::PadSouth ||
                     code == InputCode::PadNorth || code == InputCode::PadDpadUp || code == InputCode::PadDpadDown ||
                     code == InputCode::PadDpadLeft || code == InputCode::PadDpadRight || code == InputCode::PadStart ||
                     code == InputCode::PadEast || code == InputCode::PadWest || code == InputCode::PadLeftTrigger ||
                     code == InputCode::PadRightTrigger || code == InputCode::PadRemoved;
    return pad ? Device::Gamepad : Device::Keyboard;
}

/// One input from the player: a button pressed or released, a stick moved, the wheel turned. Key
/// repeats are dropped.
struct InputEvent {
    /// The device it came from.
    Device device = Device::Keyboard;
    /// For a gamepad, its family; Other for the rest.
    GamepadFamily family = GamepadFamily::Other;
    /// Which input.
    InputCode code = InputCode::KeyW;
    /// Whether a button went down (false: up). Unused for sticks and the wheel.
    bool pressed = false;
    /// A stick's position or the wheel's notches; 1 for a pressed button, 0 for a released one.
    f32 value = 0.0F;
    /// For a mouse event, the pointer in window coordinates (WindowState's width and height).
    core::Vec2 position{};
    /// For a mouse button, whether Alt was held as it was pressed or released.
    bool alt = false;
};

/// Whether the window's state pauses the game: it lost the focus or was minimised.
[[nodiscard]] constexpr bool PausesGame(const WindowState& state) {
    return !state.focused || state.minimised;
}

/// Shows `message` in a message box titled `title` and returns once the player closes it: for a
/// failure a player who started the game from the desktop would otherwise never see. Logs why if
/// it can't be shown (with no display, say).
void ShowError(std::string_view title, std::string_view message);

/// Reports that the game stops because `what` failed for `error`: logs it at Critical and shows it with `show` (a title,
/// then the message, which names `logFolder` under the failure unless it is empty), since a player who started the game
/// from the desktop sees no console.
void ReportFailure(
    std::string_view title,
    std::string_view what,
    const core::Error& error,
    const std::filesystem::path& logFolder,
    const std::function<void(std::string_view, std::string_view)>& show = ShowError
);

/// Reports that the game can't start because `what` failed for `error`: ReportFailure() titled "project_n can't start".
void ReportStartFailure(
    std::string_view what,
    const core::Error& error,
    const std::filesystem::path& logFolder,
    const std::function<void(std::string_view, std::string_view)>& show = ShowError
);

/// The game's one window. Opening it starts SDL's video; closing it (destruction) stops SDL.
class Window {
public:
    /// Opens a resizable window of `width` by `height` titled `title`, covering the screen when
    /// `fullscreen`, or says why it couldn't.
    [[nodiscard]] static std::expected<Window, core::Error> Open(
        std::string_view title,
        i32 width,
        i32 height,
        bool fullscreen = false
    );

    Window(const Window&) = delete;
    Window& operator=(const Window&) = delete;
    /// Takes over `other`'s window, leaving `other` empty.
    Window(Window&& other) noexcept;
    // No move assignment: closing the replaced window would stop SDL under the one moved in.
    Window& operator=(Window&& other) = delete;
    ~Window();

    /// Handles the events that arrived since the last call, replacing `inputs` with the player's
    /// input among them, in order. Waits up to `waitNs` (rounded up to a millisecond) for the first one when none is
    /// there yet, returning at once for 0: the caller waits while nothing is drawn (a hidden window, a paused game at
    /// rest), so the loop doesn't spin. Returns the window's state from every event so far, not only this call's
    /// (`quitRequested` stays set; `focusLost`, `redraw` and `events` are this call's); the reference stays valid while
    /// this Window exists, and the next Poll() updates it in place. Gamepads open as they are connected and close as
    /// they go.
    const WindowState& Poll(u64 waitNs, std::vector<InputEvent>& inputs);

    /// Where the mouse cursor is over the window, in the coordinates of WindowState's size and of
    /// InputEvent::position; empty while the cursor is elsewhere.
    [[nodiscard]] std::optional<core::Vec2> Cursor() const;

    /// The window's SDL_Window, for gfx to present to; opaque so SDL stays out of headers.
    [[nodiscard]] void* Handle() const;

private:
    struct Impl;
    explicit Window(std::unique_ptr<Impl> impl);

    std::unique_ptr<Impl> m_impl;
};

} // namespace platform
