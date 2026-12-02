#include "platform/window.hpp"

#include "core/cxx23.hpp" // IWYU pragma: keep
#include "core/log.hpp"
#include "core/path_text.hpp"
#include "core/profile.hpp"
#include "core/tick_clock.hpp"

#include <SDL3/SDL.h>

namespace platform {

namespace {

/// Keys by their place on the keyboard (scancodes), not their label: WASD stays under the left hand on AZERTY or Dvorak.
struct KeyCode {
    SDL_Scancode key = SDL_SCANCODE_UNKNOWN;
    InputCode code = InputCode::KeyW;
};

constexpr std::array KEYS{
    KeyCode{ .key = SDL_SCANCODE_W, .code = InputCode::KeyW },
    KeyCode{ .key = SDL_SCANCODE_A, .code = InputCode::KeyA },
    KeyCode{ .key = SDL_SCANCODE_S, .code = InputCode::KeyS },
    KeyCode{ .key = SDL_SCANCODE_D, .code = InputCode::KeyD },
    KeyCode{ .key = SDL_SCANCODE_UP, .code = InputCode::KeyUp },
    KeyCode{ .key = SDL_SCANCODE_LEFT, .code = InputCode::KeyLeft },
    KeyCode{ .key = SDL_SCANCODE_DOWN, .code = InputCode::KeyDown },
    KeyCode{ .key = SDL_SCANCODE_RIGHT, .code = InputCode::KeyRight },
    KeyCode{ .key = SDL_SCANCODE_ESCAPE, .code = InputCode::KeyEscape },
    KeyCode{ .key = SDL_SCANCODE_M, .code = InputCode::KeyM },
    KeyCode{ .key = SDL_SCANCODE_F2, .code = InputCode::KeyF2 },
    KeyCode{ .key = SDL_SCANCODE_F3, .code = InputCode::KeyF3 },
    KeyCode{ .key = SDL_SCANCODE_F5, .code = InputCode::KeyF5 },
    KeyCode{ .key = SDL_SCANCODE_F6, .code = InputCode::KeyF6 },
    KeyCode{ .key = SDL_SCANCODE_F7, .code = InputCode::KeyF7 },
    KeyCode{ .key = SDL_SCANCODE_F8, .code = InputCode::KeyF8 },
    KeyCode{ .key = SDL_SCANCODE_F9, .code = InputCode::KeyF9 },
    KeyCode{ .key = SDL_SCANCODE_F10, .code = InputCode::KeyF10 },
    KeyCode{ .key = SDL_SCANCODE_SPACE, .code = InputCode::KeySpace },
    KeyCode{ .key = SDL_SCANCODE_1, .code = InputCode::Key1 },
    KeyCode{ .key = SDL_SCANCODE_2, .code = InputCode::Key2 },
    KeyCode{ .key = SDL_SCANCODE_3, .code = InputCode::Key3 },
    KeyCode{ .key = SDL_SCANCODE_4, .code = InputCode::Key4 },
    KeyCode{ .key = SDL_SCANCODE_5, .code = InputCode::Key5 },
    KeyCode{ .key = SDL_SCANCODE_I, .code = InputCode::KeyI },
    KeyCode{ .key = SDL_SCANCODE_J, .code = InputCode::KeyJ },
    KeyCode{ .key = SDL_SCANCODE_K, .code = InputCode::KeyK },
    KeyCode{ .key = SDL_SCANCODE_L, .code = InputCode::KeyL },
    KeyCode{ .key = SDL_SCANCODE_C, .code = InputCode::KeyC },
    KeyCode{ .key = SDL_SCANCODE_P, .code = InputCode::KeyP },
    KeyCode{ .key = SDL_SCANCODE_T, .code = InputCode::KeyT },
    KeyCode{ .key = SDL_SCANCODE_RETURN, .code = InputCode::KeyEnter },
    KeyCode{ .key = SDL_SCANCODE_KP_ENTER, .code = InputCode::KeyEnter },
    KeyCode{ .key = SDL_SCANCODE_MINUS, .code = InputCode::KeyMinus },
    KeyCode{ .key = SDL_SCANCODE_EQUALS, .code = InputCode::KeyEquals },
};

GamepadFamily FamilyOf(SDL_JoystickID gamepad) {
    const SDL_GamepadType type = SDL_GetGamepadTypeForID(gamepad);
    if (type == SDL_GAMEPAD_TYPE_XBOX360 || type == SDL_GAMEPAD_TYPE_XBOXONE) {
        return GamepadFamily::Xbox;
    }
    if (type == SDL_GAMEPAD_TYPE_PS3 || type == SDL_GAMEPAD_TYPE_PS4 || type == SDL_GAMEPAD_TYPE_PS5) {
        return GamepadFamily::PlayStation;
    }
    if (type == SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_PRO || type == SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_LEFT ||
        type == SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_RIGHT || type == SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_PAIR) {
        return GamepadFamily::Nintendo;
    }
    return GamepadFamily::Other;
}

std::optional<InputEvent> KeyInput(const SDL_KeyboardEvent& key) {
    const std::span keys{ KEYS }; // a span's iterator is a class everywhere, unlike std::array's
    const auto found = std::ranges::find(keys, key.scancode, &KeyCode::key);
    if (key.repeat || found == keys.end()) {
        return std::nullopt;
    }
    return InputEvent{ .code = found->code, .pressed = key.down, .value = key.down ? 1.0F : 0.0F };
}

std::optional<InputEvent> MouseButtonInput(const SDL_MouseButtonEvent& button) {
    InputCode code = InputCode::MouseLeft;
    if (button.button == SDL_BUTTON_RIGHT) {
        code = InputCode::MouseRight;
    }
    else if (button.button == SDL_BUTTON_MIDDLE) {
        code = InputCode::MouseMiddle;
    }
    else if (button.button != SDL_BUTTON_LEFT) {
        return std::nullopt;
    }
    return InputEvent{ .device = Device::Mouse,
                       .code = code,
                       .pressed = button.down,
                       .value = button.down ? 1.0F : 0.0F,
                       .position = { .x = button.x, .y = button.y },
                       .alt = (SDL_GetModState() & SDL_KMOD_ALT) != 0 };
}

InputEvent WheelInput(const SDL_MouseWheelEvent& wheel) {
    const f32 notches = wheel.direction == SDL_MOUSEWHEEL_FLIPPED ? -wheel.y : wheel.y;
    return InputEvent{ .device = Device::Mouse,
                       .code = InputCode::MouseWheel,
                       .value = notches,
                       .position = { .x = wheel.mouse_x, .y = wheel.mouse_y } };
}

std::optional<InputEvent> AxisInput(const SDL_GamepadAxisEvent& axis) {
    constexpr f32 AXIS_MAX = 32'767.0F;
    InputCode code = InputCode::PadLeftX;
    if (axis.axis == SDL_GAMEPAD_AXIS_LEFT_TRIGGER || axis.axis == SDL_GAMEPAD_AXIS_RIGHT_TRIGGER) {
        return InputEvent{ .device = Device::Gamepad,
                           .family = FamilyOf(axis.which),
                           .code = axis.axis == SDL_GAMEPAD_AXIS_LEFT_TRIGGER ? InputCode::PadLeftTrigger
                                                                              : InputCode::PadRightTrigger,
                           .value = std::clamp(static_cast<f32>(axis.value) / AXIS_MAX, 0.0F, 1.0F) };
    }
    if (axis.axis == SDL_GAMEPAD_AXIS_LEFTY) {
        code = InputCode::PadLeftY;
    }
    else if (axis.axis == SDL_GAMEPAD_AXIS_RIGHTX) {
        code = InputCode::PadRightX;
    }
    else if (axis.axis == SDL_GAMEPAD_AXIS_RIGHTY) {
        code = InputCode::PadRightY;
    }
    else if (axis.axis != SDL_GAMEPAD_AXIS_LEFTX) {
        return std::nullopt;
    }
    return InputEvent{ .device = Device::Gamepad,
                       .family = FamilyOf(axis.which),
                       .code = code,
                       .value = std::clamp(static_cast<f32>(axis.value) / AXIS_MAX, -1.0F, 1.0F) };
}

std::optional<InputEvent> PadButtonInput(const SDL_GamepadButtonEvent& button) {
    struct PadButton {
        SDL_GamepadButton button = SDL_GAMEPAD_BUTTON_INVALID;
        InputCode code = InputCode::PadLeftShoulder;
    };
    constexpr std::array BUTTONS{
        PadButton{ .button = SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, .code = InputCode::PadLeftShoulder },
        PadButton{ .button = SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER, .code = InputCode::PadRightShoulder },
        PadButton{ .button = SDL_GAMEPAD_BUTTON_RIGHT_STICK, .code = InputCode::PadRightStick },
        PadButton{ .button = SDL_GAMEPAD_BUTTON_BACK, .code = InputCode::PadBack },
        PadButton{ .button = SDL_GAMEPAD_BUTTON_SOUTH, .code = InputCode::PadSouth },
        PadButton{ .button = SDL_GAMEPAD_BUTTON_NORTH, .code = InputCode::PadNorth },
        PadButton{ .button = SDL_GAMEPAD_BUTTON_DPAD_UP, .code = InputCode::PadDpadUp },
        PadButton{ .button = SDL_GAMEPAD_BUTTON_DPAD_DOWN, .code = InputCode::PadDpadDown },
        PadButton{ .button = SDL_GAMEPAD_BUTTON_DPAD_LEFT, .code = InputCode::PadDpadLeft },
        PadButton{ .button = SDL_GAMEPAD_BUTTON_DPAD_RIGHT, .code = InputCode::PadDpadRight },
        PadButton{ .button = SDL_GAMEPAD_BUTTON_START, .code = InputCode::PadStart },
        PadButton{ .button = SDL_GAMEPAD_BUTTON_EAST, .code = InputCode::PadEast },
        PadButton{ .button = SDL_GAMEPAD_BUTTON_WEST, .code = InputCode::PadWest },
    };
    // DeviceOf lists the gamepad codes by hand: a button code added above but not there would count as a key.
    static_assert(
        std::ranges::all_of(
            std::span{ BUTTONS }, [](const PadButton& entry) { return DeviceOf(entry.code) == Device::Gamepad; }
        ),
        "every gamepad button's code must be in DeviceOf's gamepad list"
    );
    const std::span buttons{ BUTTONS }; // a span's iterator is a class everywhere, unlike std::array's
    const auto found = std::ranges::find(buttons, static_cast<SDL_GamepadButton>(button.button), &PadButton::button);
    if (found == buttons.end()) {
        return std::nullopt;
    }
    const InputCode code = found->code;
    return InputEvent{ .device = Device::Gamepad,
                       .family = FamilyOf(button.which),
                       .code = code,
                       .pressed = button.down,
                       .value = button.down ? 1.0F : 0.0F };
}

/// The player's input in `event`, if it is one the game knows.
std::optional<InputEvent> InputOf(const SDL_Event& event) {
    if (event.type == SDL_EVENT_KEY_DOWN || event.type == SDL_EVENT_KEY_UP) {
        return KeyInput(event.key);
    }
    if (event.type == SDL_EVENT_MOUSE_BUTTON_DOWN || event.type == SDL_EVENT_MOUSE_BUTTON_UP) {
        return MouseButtonInput(event.button);
    }
    if (event.type == SDL_EVENT_MOUSE_WHEEL) {
        return WheelInput(event.wheel);
    }
    if (event.type == SDL_EVENT_GAMEPAD_AXIS_MOTION) {
        return AxisInput(event.gaxis);
    }
    if (event.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN || event.type == SDL_EVENT_GAMEPAD_BUTTON_UP) {
        return PadButtonInput(event.gbutton);
    }
    return std::nullopt;
}

/// Whether an event of `type` may change what the window shows without being a player's input: the pointer's moves
/// (hover, drag) and the window's and the displays' own events.
bool ChangesPicture(u32 type) {
    return type == SDL_EVENT_MOUSE_MOTION || (type >= SDL_EVENT_WINDOW_FIRST && type <= SDL_EVENT_WINDOW_LAST) ||
           (type >= SDL_EVENT_DISPLAY_FIRST && type <= SDL_EVENT_DISPLAY_LAST);
}

/// The mode of the display `window` is on, or why it couldn't be read.
std::expected<DisplayMode, core::Error> DisplayOf(SDL_Window* window) {
    const SDL_DisplayID display = SDL_GetDisplayForWindow(window);
    const SDL_DisplayMode* mode = SDL_GetCurrentDisplayMode(display);
    if (mode == nullptr) {
        return std::unexpected{ core::Error{ SDL_GetError() } };
    }
    const char* name = SDL_GetDisplayName(display);
    return DisplayMode{
        .id = display,
        .name = name != nullptr ? name : "",
        .width = mode->w,
        .height = mode->h,
        .refreshNumerator = mode->refresh_rate_numerator,
        .refreshDenominator = mode->refresh_rate_denominator,
    };
}

} // namespace

std::string DisplayLine(const DisplayMode& mode) {
    return std::format(
        "display: {}x{} at {:.4g} Hz ({})", mode.width, mode.height, mode.RefreshHz(), mode.name.empty() ? "unnamed" : mode.name
    );
}

bool MoveToDisplay(WindowState& state, const DisplayMode& now) {
    if (now == state.display) {
        return false;
    }
    state.display = now;
    return true;
}

struct Window::Impl {
    Impl() = default;
    Impl(const Impl&) = delete;
    Impl& operator=(const Impl&) = delete;
    Impl(Impl&&) = delete;
    Impl& operator=(Impl&&) = delete;
    ~Impl() {
        for (SDL_Gamepad* gamepad : gamepads) {
            SDL_CloseGamepad(gamepad);
        }
        if (window != nullptr) {
            SDL_DestroyWindow(window);
        }
        SDL_Quit();
        PN_LOG_INFO("{}SDL stopped", window != nullptr ? "window closed, " : "");
    }

    SDL_Window* window = nullptr;
    WindowState state{};
    std::vector<SDL_Gamepad*> gamepads;

    void OpenGamepad(SDL_JoystickID which) {
        SDL_Gamepad* gamepad = SDL_OpenGamepad(which);
        if (gamepad == nullptr) {
            PN_LOG_WARNING("a gamepad was connected but couldn't be opened: {}", SDL_GetError());
            return;
        }
        gamepads.push_back(gamepad);
        const char* name = SDL_GetGamepadName(gamepad);
        PN_LOG_INFO("gamepad connected: {}", name != nullptr ? name : "unnamed");
    }

    /// Reads the display the window is on and logs it when it differs from the one last logged.
    void ReadDisplay() {
        const std::expected<DisplayMode, core::Error> now = DisplayOf(window);
        if (!now) {
            PN_LOG_WARNING("the display's mode couldn't be read: {}", now.error().message);
            return;
        }
        if (MoveToDisplay(state, *now)) {
            PN_LOG_INFO("{}", DisplayLine(state.display));
        }
    }

    void CloseGamepad(SDL_JoystickID which) {
        SDL_Gamepad* gamepad = SDL_GetGamepadFromID(which);
        if (std::erase(gamepads, gamepad) > 0) {
            SDL_CloseGamepad(gamepad);
            PN_LOG_INFO("gamepad disconnected");
        }
    }
};

std::expected<Window, core::Error> Window::Open(std::string_view title, i32 width, i32 height, bool fullscreen) {
    const i32 version = SDL_GetVersion();
    PN_LOG_INFO(
        "SDL {}.{}.{} on {}",
        SDL_VERSIONNUM_MAJOR(version),
        SDL_VERSIONNUM_MINOR(version),
        SDL_VERSIONNUM_MICRO(version),
        SDL_GetPlatform()
    );
#ifdef SDL_PLATFORM_LINUX
    // SDL silently picks XWayland over Wayland when the compositor lacks fifo-v1 (niri, for one), even with the Wayland
    // driver compiled in.
    // A normal-priority hint, so SDL_VIDEO_DRIVER in the environment still overrides it.
    SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "wayland,x11");
#endif
    if (!SDL_Init(SDL_INIT_VIDEO)) {
        return std::unexpected{ core::Error{ std::format("SDL_Init failed: {}", SDL_GetError()) } };
    }
    auto impl = std::make_unique<Impl>(); // from here on, its destructor calls SDL_Quit
    if (!SDL_InitSubSystem(SDL_INIT_GAMEPAD)) {
        PN_LOG_WARNING("no gamepads: SDL's gamepad support didn't start: {}", SDL_GetError());
    }
    const std::string name{ title };
    impl->window =
        SDL_CreateWindow(name.c_str(), width, height, SDL_WINDOW_RESIZABLE | (fullscreen ? SDL_WINDOW_FULLSCREEN : 0));
    if (impl->window == nullptr) {
        return std::unexpected{ core::Error{ std::format("SDL_CreateWindow failed: {}", SDL_GetError()) } };
    }
    PN_LOG_INFO(
        "window {}x{}{}, video driver: {}", width, height, fullscreen ? " (fullscreen)" : "", SDL_GetCurrentVideoDriver()
    );
    impl->ReadDisplay(); // where SDL opened it; the compositor may yet place it elsewhere, which Poll logs
    // Fullscreen takes the screen's size, not the one asked for.
    SDL_GetWindowSize(impl->window, &impl->state.width, &impl->state.height);
    return Window{ std::move(impl) };
}

Window::Window(std::unique_ptr<Impl> impl)
  : m_impl{ std::move(impl) } {
}
Window::Window(Window&& other) noexcept = default;
Window::~Window() = default;

const WindowState& Window::Poll(u64 waitNs, std::vector<InputEvent>& inputs) {
    PN_PROFILE_ZONE();
    WindowState& state = m_impl->state;
    inputs.clear();
    state.focusLost = false;
    state.redraw = false;
    state.events = 0;
    SDL_Event event;
    // Rounded up: a wait under a millisecond rounded down would return at once and spin until it ran out.
    constexpr u64 MOST_WAIT_MS = static_cast<u64>(std::numeric_limits<i32>::max()); // SDL_WaitEventTimeout's i32
    const u64 waitMs = std::min((waitNs + core::NS_PER_MS - 1) / core::NS_PER_MS, MOST_WAIT_MS);
    bool pending = waitMs == 0 ? SDL_PollEvent(&event) : SDL_WaitEventTimeout(&event, static_cast<i32>(waitMs));
    for (; pending; pending = SDL_PollEvent(&event)) {
        if (ChangesPicture(event.type)) {
            ++state.events;
        }
        if (const std::optional<InputEvent> input = InputOf(event)) {
            inputs.push_back(*input);
            continue;
        }
        switch (event.type) {
            case SDL_EVENT_QUIT:
                state.quitRequested = true;
                break;
            case SDL_EVENT_GAMEPAD_ADDED:
                m_impl->OpenGamepad(event.gdevice.which);
                break;
            case SDL_EVENT_GAMEPAD_REMOVED:
                inputs.push_back(
                    InputEvent{
                        .device = Device::Gamepad, .family = FamilyOf(event.gdevice.which), .code = InputCode::PadRemoved }
                );
                m_impl->CloseGamepad(event.gdevice.which);
                break;
            case SDL_EVENT_WINDOW_RESIZED:
                state.width = event.window.data1;
                state.height = event.window.data2;
                state.redraw = true;
                break;
            case SDL_EVENT_WINDOW_MINIMIZED:
                state.minimised = true;
                state.visible = false;
                break;
            case SDL_EVENT_WINDOW_RESTORED:
                state.minimised = false;
                state.visible = true;
                state.redraw = true;
                break;
            case SDL_EVENT_WINDOW_HIDDEN:
            case SDL_EVENT_WINDOW_OCCLUDED:
                state.visible = false;
                break;
            case SDL_EVENT_WINDOW_SHOWN:
                state.visible = true;
                state.redraw = true;
                m_impl->ReadDisplay(); // placed now
                break;
            case SDL_EVENT_WINDOW_EXPOSED:
                state.visible = true;
                state.redraw = true;
                break;
            case SDL_EVENT_WINDOW_FOCUS_GAINED:
                state.focused = true;
                break;
            case SDL_EVENT_WINDOW_FOCUS_LOST:
                state.focused = false;
                state.focusLost = true;
                break;
            case SDL_EVENT_WINDOW_DISPLAY_CHANGED:
            case SDL_EVENT_WINDOW_ENTER_FULLSCREEN:
            case SDL_EVENT_DISPLAY_CURRENT_MODE_CHANGED:
                state.redraw = true;
                m_impl->ReadDisplay();
                break;
            default:
                break;
        }
    }
    return state;
}

void ShowError(std::string_view title, std::string_view message) {
    const std::string titleText{ title };
    const std::string messageText{ message };
    if (!SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, titleText.c_str(), messageText.c_str(), nullptr)) {
        PN_LOG_WARNING("the error couldn't be shown in a message box: {}", SDL_GetError());
    }
}

void ReportFailure(
    std::string_view title,
    std::string_view what,
    const core::Error& error,
    const std::filesystem::path& logFolder,
    const std::function<void(std::string_view, std::string_view)>& show
) {
    PN_LOG_CRITICAL("{}: {}", what, error.message);
    std::string message = std::format("{}:\n{}", what, error.message);
    if (!logFolder.empty()) {
        message += std::format("\n\nThe log is in:\n{}", core::PathText(logFolder));
    }
    show(title, message);
}

void ReportStartFailure(
    std::string_view what,
    const core::Error& error,
    const std::filesystem::path& logFolder,
    const std::function<void(std::string_view, std::string_view)>& show
) {
    ReportFailure("project_n can't start", what, error, logFolder, show);
}

std::optional<core::Vec2> Window::Cursor() const {
    PN_PROFILE_ZONE();
    if (SDL_GetMouseFocus() != m_impl->window) {
        return std::nullopt;
    }
    core::Vec2 cursor{};
    static_cast<void>(SDL_GetMouseState(&cursor.x, &cursor.y));
    return cursor;
}

void* Window::Handle() const {
    return m_impl->window;
}

} // namespace platform
