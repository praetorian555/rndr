#include "rndr/input-system.hpp"

namespace
{

struct NamedInputSource
{
    const char* name;
    Rndr::InputSource source;
};

constexpr NamedInputSource k_named_input_sources[] = {
    {"Keyboard.Backspace", Rndr::Key::Backspace},
    {"Keyboard.Tab", Rndr::Key::Tab},
    {"Keyboard.Clear", Rndr::Key::Clear},
    {"Keyboard.Return", Rndr::Key::Return},
    {"Keyboard.Shift", Rndr::Key::Shift},
    {"Keyboard.Control", Rndr::Key::Control},
    {"Keyboard.Alt", Rndr::Key::Alt},
    {"Keyboard.Pause", Rndr::Key::Pause},
    {"Keyboard.CapsLock", Rndr::Key::CapsLock},
    {"Keyboard.Escape", Rndr::Key::Escape},
    {"Keyboard.Space", Rndr::Key::Space},
    {"Keyboard.PageUp", Rndr::Key::PageUp},
    {"Keyboard.PageDown", Rndr::Key::PageDown},
    {"Keyboard.End", Rndr::Key::End},
    {"Keyboard.Home", Rndr::Key::Home},
    {"Keyboard.LeftArrow", Rndr::Key::LeftArrow},
    {"Keyboard.UpArrow", Rndr::Key::UpArrow},
    {"Keyboard.RightArrow", Rndr::Key::RightArrow},
    {"Keyboard.DownArrow", Rndr::Key::DownArrow},
    {"Keyboard.Insert", Rndr::Key::Insert},
    {"Keyboard.Delete", Rndr::Key::Delete},
    {"Keyboard.Digit_0", Rndr::Key::Digit_0},
    {"Keyboard.Digit_1", Rndr::Key::Digit_1},
    {"Keyboard.Digit_2", Rndr::Key::Digit_2},
    {"Keyboard.Digit_3", Rndr::Key::Digit_3},
    {"Keyboard.Digit_4", Rndr::Key::Digit_4},
    {"Keyboard.Digit_5", Rndr::Key::Digit_5},
    {"Keyboard.Digit_6", Rndr::Key::Digit_6},
    {"Keyboard.Digit_7", Rndr::Key::Digit_7},
    {"Keyboard.Digit_8", Rndr::Key::Digit_8},
    {"Keyboard.Digit_9", Rndr::Key::Digit_9},
    {"Keyboard.A", Rndr::Key::A},
    {"Keyboard.B", Rndr::Key::B},
    {"Keyboard.C", Rndr::Key::C},
    {"Keyboard.D", Rndr::Key::D},
    {"Keyboard.E", Rndr::Key::E},
    {"Keyboard.F", Rndr::Key::F},
    {"Keyboard.G", Rndr::Key::G},
    {"Keyboard.H", Rndr::Key::H},
    {"Keyboard.I", Rndr::Key::I},
    {"Keyboard.J", Rndr::Key::J},
    {"Keyboard.K", Rndr::Key::K},
    {"Keyboard.L", Rndr::Key::L},
    {"Keyboard.M", Rndr::Key::M},
    {"Keyboard.N", Rndr::Key::N},
    {"Keyboard.O", Rndr::Key::O},
    {"Keyboard.P", Rndr::Key::P},
    {"Keyboard.Q", Rndr::Key::Q},
    {"Keyboard.R", Rndr::Key::R},
    {"Keyboard.S", Rndr::Key::S},
    {"Keyboard.T", Rndr::Key::T},
    {"Keyboard.U", Rndr::Key::U},
    {"Keyboard.V", Rndr::Key::V},
    {"Keyboard.W", Rndr::Key::W},
    {"Keyboard.X", Rndr::Key::X},
    {"Keyboard.Y", Rndr::Key::Y},
    {"Keyboard.Z", Rndr::Key::Z},
    {"Keyboard.LeftLogo", Rndr::Key::LeftLogo},
    {"Keyboard.RightLogo", Rndr::Key::RightLogo},
    {"Keyboard.Numpad_0", Rndr::Key::Numpad_0},
    {"Keyboard.Numpad_1", Rndr::Key::Numpad_1},
    {"Keyboard.Numpad_2", Rndr::Key::Numpad_2},
    {"Keyboard.Numpad_3", Rndr::Key::Numpad_3},
    {"Keyboard.Numpad_4", Rndr::Key::Numpad_4},
    {"Keyboard.Numpad_5", Rndr::Key::Numpad_5},
    {"Keyboard.Numpad_6", Rndr::Key::Numpad_6},
    {"Keyboard.Numpad_7", Rndr::Key::Numpad_7},
    {"Keyboard.Numpad_8", Rndr::Key::Numpad_8},
    {"Keyboard.Numpad_9", Rndr::Key::Numpad_9},
    {"Keyboard.Multiply", Rndr::Key::Multiply},
    {"Keyboard.Add", Rndr::Key::Add},
    {"Keyboard.Separator", Rndr::Key::Separator},
    {"Keyboard.Subtract", Rndr::Key::Subtract},
    {"Keyboard.Decimal", Rndr::Key::Decimal},
    {"Keyboard.Divide", Rndr::Key::Divide},
    {"Keyboard.F1", Rndr::Key::F1},
    {"Keyboard.F2", Rndr::Key::F2},
    {"Keyboard.F3", Rndr::Key::F3},
    {"Keyboard.F4", Rndr::Key::F4},
    {"Keyboard.F5", Rndr::Key::F5},
    {"Keyboard.F6", Rndr::Key::F6},
    {"Keyboard.F7", Rndr::Key::F7},
    {"Keyboard.F8", Rndr::Key::F8},
    {"Keyboard.F9", Rndr::Key::F9},
    {"Keyboard.F10", Rndr::Key::F10},
    {"Keyboard.F11", Rndr::Key::F11},
    {"Keyboard.F12", Rndr::Key::F12},
    {"Keyboard.F13", Rndr::Key::F13},
    {"Keyboard.F14", Rndr::Key::F14},
    {"Keyboard.F15", Rndr::Key::F15},
    {"Keyboard.F16", Rndr::Key::F16},
    {"Keyboard.F17", Rndr::Key::F17},
    {"Keyboard.F18", Rndr::Key::F18},
    {"Keyboard.F19", Rndr::Key::F19},
    {"Keyboard.F20", Rndr::Key::F20},
    {"Keyboard.F21", Rndr::Key::F21},
    {"Keyboard.F22", Rndr::Key::F22},
    {"Keyboard.F23", Rndr::Key::F23},
    {"Keyboard.F24", Rndr::Key::F24},
    {"Keyboard.NumLock", Rndr::Key::NumLock},
    {"Keyboard.ScrollLock", Rndr::Key::ScrollLock},
    {"Keyboard.LeftShift", Rndr::Key::LeftShift},
    {"Keyboard.RightShift", Rndr::Key::RightShift},
    {"Keyboard.LeftCtrl", Rndr::Key::LeftCtrl},
    {"Keyboard.RightCtrl", Rndr::Key::RightCtrl},
    {"Keyboard.LeftAlt", Rndr::Key::LeftAlt},
    {"Keyboard.RightAlt", Rndr::Key::RightAlt},
    {"Keyboard.Semicolon", Rndr::Key::Semicolon},
    {"Keyboard.Plus", Rndr::Key::Plus},
    {"Keyboard.Comma", Rndr::Key::Comma},
    {"Keyboard.Minus", Rndr::Key::Minus},
    {"Keyboard.Period", Rndr::Key::Period},
    {"Keyboard.Slash", Rndr::Key::Slash},
    {"Keyboard.Tilde", Rndr::Key::Tilde},
    {"Keyboard.OpenBracket", Rndr::Key::OpenBracket},
    {"Keyboard.Backslash", Rndr::Key::Backslash},
    {"Keyboard.CloseBracket", Rndr::Key::CloseBracket},
    {"Keyboard.Apostrophe", Rndr::Key::Apostrophe},
    {"Mouse.Left", Rndr::MouseButton::Left},
    {"Mouse.Right", Rndr::MouseButton::Right},
    {"Mouse.Middle", Rndr::MouseButton::Middle},
    {"Mouse.X1", Rndr::MouseButton::X1},
    {"Mouse.X2", Rndr::MouseButton::X2},
    {"Mouse.X", Rndr::MouseAxis::X},
    {"Mouse.Y", Rndr::MouseAxis::Y},
    {"Mouse.WheelY", Rndr::MouseAxis::WheelY},
    {"Gamepad.A", Rndr::GamepadButton::A},
    {"Gamepad.B", Rndr::GamepadButton::B},
    {"Gamepad.X", Rndr::GamepadButton::X},
    {"Gamepad.Y", Rndr::GamepadButton::Y},
    {"Gamepad.LeftBumper", Rndr::GamepadButton::LeftBumper},
    {"Gamepad.RightBumper", Rndr::GamepadButton::RightBumper},
    {"Gamepad.Back", Rndr::GamepadButton::Back},
    {"Gamepad.Start", Rndr::GamepadButton::Start},
    {"Gamepad.LeftThumb", Rndr::GamepadButton::LeftThumb},
    {"Gamepad.RightThumb", Rndr::GamepadButton::RightThumb},
    {"Gamepad.DPadUp", Rndr::GamepadButton::DPadUp},
    {"Gamepad.DPadDown", Rndr::GamepadButton::DPadDown},
    {"Gamepad.DPadLeft", Rndr::GamepadButton::DPadLeft},
    {"Gamepad.DPadRight", Rndr::GamepadButton::DPadRight},
    {"Gamepad.LeftTriggerButton", Rndr::GamepadButton::LeftTrigger},
    {"Gamepad.RightTriggerButton", Rndr::GamepadButton::RightTrigger},
    {"Gamepad.LeftStickX", Rndr::GamepadAxis::LeftStickX},
    {"Gamepad.LeftStickY", Rndr::GamepadAxis::LeftStickY},
    {"Gamepad.RightStickX", Rndr::GamepadAxis::RightStickX},
    {"Gamepad.RightStickY", Rndr::GamepadAxis::RightStickY},
    {"Gamepad.LeftTrigger", Rndr::GamepadAxis::LeftTrigger},
    {"Gamepad.RightTrigger", Rndr::GamepadAxis::RightTrigger},
};

}  // namespace

Opal::Optional<Rndr::InputSource> Rndr::FindInputSource(Opal::StringViewUtf8 name)
{
    for (const NamedInputSource& named : k_named_input_sources)
    {
        if (name == named.name)
        {
            return Opal::Optional<InputSource>(named.source);
        }
    }
    return {};
}

Opal::StringViewUtf8 Rndr::GetInputSourceName(InputSource source)
{
    for (const NamedInputSource& named : k_named_input_sources)
    {
        if (named.source == source)
        {
            return named.name;
        }
    }
    return {};
}
