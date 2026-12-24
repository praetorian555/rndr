#pragma once

#include "rndr/types.hpp"

namespace Rndr
{

/**
 * Input primitives we can detect on different input devices.
 */
enum class InputPrimitive : u16
{
    Mouse_LeftButton = 0x01,
    Mouse_RightButton = 0x02,
    Mouse_MiddleButton = 0x04,
    Mouse_XButton1 = 0x05,
    Mouse_XButton2 = 0x06,

    Backspace = 0x08,
    Tab = 0x09,
    Clear = 0x0C,
    Return = 0x0D,
    Shift = 0x10,
    Control = 0x11,
    Alt = 0x12,
    Pause = 0x13,
    CapsLock = 0x14,
    Escape = 0x1B,
    Space = 0x20,
    PageUp = 0x21,
    PageDown = 0x22,
    End = 0x23,
    Home = 0x24,
    LeftArrow = 0x25,
    UpArrow = 0x26,
    RightArrow = 0x27,
    DownArrow = 0x28,
    Insert = 0x2D,
    Delete = 0x2E,
    Digit_0 = 0x30,
    Digit_1 = 0x31,
    Digit_2 = 0x32,
    Digit_3 = 0x33,
    Digit_4 = 0x34,
    Digit_5 = 0x35,
    Digit_6 = 0x36,
    Digit_7 = 0x37,
    Digit_8 = 0x38,
    Digit_9 = 0x39,
    A = 0x41,
    B = 0x42,
    C = 0x43,
    D = 0x44,
    E = 0x45,
    F = 0x46,
    G = 0x47,
    H = 0x48,
    I = 0x49,
    J = 0x4A,
    K = 0x4B,
    L = 0x4C,
    M = 0x4D,
    N = 0x4E,
    O = 0x4F,
    P = 0x50,
    Q = 0x51,
    R = 0x52,
    S = 0x53,
    T = 0x54,
    U = 0x55,
    V = 0x56,
    W = 0x57,
    X = 0x58,
    Y = 0x59,
    Z = 0x5A,
    LeftLogo = 0x5B,
    RightLogo = 0x5C,
    Numpad_0 = 0x60,
    Numpad_1 = 0x61,
    Numpad_2 = 0x62,
    Numpad_3 = 0x63,
    Numpad_4 = 0x64,
    Numpad_5 = 0x65,
    Numpad_6 = 0x66,
    Numpad_7 = 0x67,
    Numpad_8 = 0x68,
    Numpad_9 = 0x69,
    Multiply = 0x6A,
    Add = 0x6B,
    Separator = 0x6C,
    Subtract = 0x6D,
    Decimal = 0x6E,
    Divide = 0x6F,
    F1 = 0x70,
    F2 = 0x71,
    F3 = 0x72,
    F4 = 0x73,
    F5 = 0x74,
    F6 = 0x75,
    F7 = 0x76,
    F8 = 0x77,
    F9 = 0x78,
    F10 = 0x79,
    F11 = 0x7A,
    F12 = 0x7B,
    F13 = 0x7C,
    F14 = 0x7D,
    F15 = 0x7E,
    F16 = 0x7F,
    F17 = 0x80,
    F18 = 0x81,
    F19 = 0x82,
    F20 = 0x83,
    F21 = 0x84,
    F22 = 0x85,
    F23 = 0x86,
    F24 = 0x87,
    NumLock = 0x90,
    ScrollLock = 0x91,
    LeftShift = 0xA0,
    RightShift = 0xA1,
    LeftCtrl = 0xA2,
    RightCtrl = 0xA3,
    LeftAlt = 0xA4,
    RightAlt = 0xA5,
    Semicolon = 0xBA,
    Plus = 0xBB,
    Comma = 0xBC,
    Minus = 0xBD,
    Period = 0xBE,
    Slash = 0xBF,
    Tilde = 0xC0,
    OpenBracket = 0xDB,
    CloseBracket = 0xDD,
    Backslash = 0xDC,
    Apostrophe = 0xDE,
    Divider = 0xE2,

    Mouse_AxisX = 0xE0,
    Mouse_AxisY = 0xE1,
    Mouse_AxisWheel = 0xE2,

    Invalid = 0xFFFF
};

enum class InputTrigger : u8
{
    ButtonPressed,
    ButtonReleased,
    ButtonDoubleClick,
    AxisChangedRelative,
    TextCharacter
};

/**
 * Buttons on a gamepad. LeftTrigger and RightTrigger are synthesized from the analog trigger value
 * crossing a threshold, so a trigger can be bound either as a button or as a GamepadAxis.
 */
enum class GamepadButton : u8
{
    A,
    B,
    X,
    Y,
    LeftBumper,
    RightBumper,
    Back,
    Start,
    LeftThumb,
    RightThumb,
    DPadUp,
    DPadDown,
    DPadLeft,
    DPadRight,
    LeftTrigger,
    RightTrigger,
};

/**
 * Analog axes on a gamepad. Stick axes report [-1, 1] with up and right positive. Trigger axes
 * report [0, 1].
 */
enum class GamepadAxis : u8
{
    LeftStickX,
    LeftStickY,
    RightStickX,
    RightStickY,
    LeftTrigger,
    RightTrigger,
};

/** Number of entries in the GamepadButton enum. */
constexpr u8 k_gamepad_button_count = static_cast<u8>(GamepadButton::RightTrigger) + 1;

constexpr u8 k_gamepad_axis_count = static_cast<u8>(GamepadAxis::RightTrigger) + 1;

/** Number of gamepads the platform layer polls. */
constexpr u8 k_max_gamepads = 4;

/**
 * Gamepad index that matches an event from any gamepad. This is the default for gamepad bindings,
 * so a single-player game keeps working no matter which slot the pad connects on.
 */
constexpr u8 k_any_gamepad = 0xFF;

}  // namespace Rndr
