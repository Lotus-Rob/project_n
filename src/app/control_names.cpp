#include "app/control_names.hpp"

#include "app/cast.hpp"
#include "core/cxx23.hpp" // IWYU pragma: keep

namespace app {

namespace {

/// An input and the string naming it, whatever the gamepad's family.
struct Named {
    platform::InputCode code;
    core::StringId name;
};

constexpr std::array<Named, 9> NAMES{ Named{ .code = platform::InputCode::MouseLeft, .name = core::StringId::KeyLeftClick },
                                      Named{ .code = platform::InputCode::MouseRight, .name = core::StringId::KeyRightClick },
                                      Named{ .code = platform::InputCode::KeySpace, .name = core::StringId::KeySpace },
                                      Named{ .code = platform::InputCode::Key1, .name = core::StringId::Key1 },
                                      Named{ .code = platform::InputCode::Key2, .name = core::StringId::Key2 },
                                      Named{ .code = platform::InputCode::Key3, .name = core::StringId::Key3 },
                                      Named{ .code = platform::InputCode::Key4, .name = core::StringId::Key4 },
                                      Named{ .code = platform::InputCode::Key5, .name = core::StringId::Key5 },
                                      Named{ .code = platform::InputCode::KeyEscape, .name = core::StringId::KeyEscape } };

} // namespace

std::optional<core::StringId> QuitPromptControl(const QuitGuard& guard, u64 nowNs) {
    const std::optional<QuitGuard::Armed> armed = guard.ArmedAt(nowNs);
    return armed ? InputName(armed->code, armed->family) : std::nullopt;
}

std::optional<core::StringId> InputName(platform::InputCode code, platform::GamepadFamily family) {
    if (code == platform::InputCode::PadStart) {
        if (family == platform::GamepadFamily::PlayStation) {
            return core::StringId::PadStartPlayStation;
        }
        if (family == platform::GamepadFamily::Nintendo) {
            return core::StringId::PadStartNintendo;
        }
        return core::StringId::PadStartXbox; // Xbox, and Other, whose names are Xbox's
    }
    const std::span names{ NAMES }; // a span's iterator is a class everywhere, unlike std::array's
    const auto found = std::ranges::find(names, code, &Named::code);
    if (found == names.end()) {
        return std::nullopt;
    }
    return found->name;
}

SlotControlNames SlotControls(const Bindings& bindings, platform::Device device, platform::GamepadFamily family) {
    SlotControlNames names{};
    for (std::size_t slot = 0; slot < core::SLOTS; ++slot) {
        const Control control = ControlOf(static_cast<core::Slot>(slot));
        std::optional<core::StringId> name;
        if (const std::optional<platform::InputCode> code = bindings.InputFor(control, device)) {
            name = InputName(*code, family);
        }
        if (!name && device == platform::Device::Gamepad) {
            if (const std::optional<platform::InputCode> code = bindings.InputFor(control, platform::Device::Keyboard)) {
                name = InputName(*code, family);
            }
        }
        names.at(slot) = name.value_or(core::StringId::SlotEmpty);
    }
    return names;
}

} // namespace app
