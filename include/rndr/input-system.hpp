#pragma once

#include <functional>
#include <variant>

#include "opal/clonable-base.h"
#include "opal/container/array-view.h"
#include "opal/container/dynamic-array.h"
#include "opal/container/expected.h"
#include "opal/container/optional.h"
#include "opal/container/scope-ptr.h"
#include "opal/container/string-view.h"
#include "opal/container/string.h"
#include "opal/enum-flags.h"

#include "rndr/error-codes.hpp"
#include "rndr/export.h"
#include "rndr/math.hpp"
#include "rndr/system-message-handler.hpp"
#include "rndr/types.hpp"

OPAL_START_EXPORTED_TYPES

namespace Rndr
{

class GenericWindow;
class InputContext;
class InputSystem;
class InputActionBuilder;

// Input Primitive Enums ///////////////////////////////////////////////////////////////////////////

enum class Key : u16
{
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
    Backslash = 0xDC,
    CloseBracket = 0xDD,
    Apostrophe = 0xDE,
};

enum class MouseButton : u8
{
    Left,
    Right,
    Middle,
    X1,
    X2,
};

enum class MouseAxis : u8
{
    X,
    Y,
    WheelX,
    WheelY,
};

// Trigger ////////////////////////////////////////////////////////////////////////////////////////

enum class Trigger : u8
{
    Pressed,
    Released,
};

// Modifier Flags /////////////////////////////////////////////////////////////////////////////////

enum class Modifiers : u8
{
    None = 0,
    Ctrl = 1 << 0,
    Shift = 1 << 1,
    Alt = 1 << 2,
};
OPAL_ENUM_CLASS_FLAGS(Modifiers);

enum class InputDevices : u8
{
    None = 0,
    KeyboardMouse = 1 << 0,
    Gamepad0 = 1 << 1,
    Gamepad1 = 1 << 2,
    Gamepad2 = 1 << 3,
    Gamepad3 = 1 << 4,
    AllGamepads = Gamepad0 | Gamepad1 | Gamepad2 | Gamepad3,
    All = KeyboardMouse | AllGamepads,
};
OPAL_ENUM_CLASS_FLAGS(InputDevices);

constexpr InputDevices GetGamepadDevice(u8 gamepad_index)
{
    return gamepad_index < k_max_gamepads ? static_cast<InputDevices>(static_cast<u8>(InputDevices::Gamepad0) << gamepad_index)
                                          : InputDevices::None;
}

constexpr u8 k_max_input_users = 8;
constexpr u8 k_any_input_user = 0xFF;

}  // namespace Rndr

namespace Rndr
{

enum class InputValueKind : u8
{
    Held,
    Delta,
};

enum class InputSourceKind : u8
{
    Key,
    MouseButton,
    MouseAxis,
    GamepadButton,
    GamepadAxis,
};

struct InputSource
{
    InputSourceKind kind = InputSourceKind::Key;
    u16 code = 0;

    constexpr InputSource() = default;
    constexpr InputSource(Key key) : kind(InputSourceKind::Key), code(static_cast<u16>(key)) {}
    constexpr InputSource(MouseButton button) : kind(InputSourceKind::MouseButton), code(static_cast<u16>(button)) {}
    constexpr InputSource(MouseAxis axis) : kind(InputSourceKind::MouseAxis), code(static_cast<u16>(axis)) {}
    constexpr InputSource(GamepadButton button) : kind(InputSourceKind::GamepadButton), code(static_cast<u16>(button)) {}
    constexpr InputSource(GamepadAxis axis) : kind(InputSourceKind::GamepadAxis), code(static_cast<u16>(axis)) {}

    constexpr bool operator==(const InputSource& other) const = default;
};

[[nodiscard]] RNDR_API Opal::Optional<InputSource> FindInputSource(Opal::StringViewUtf8 name);
[[nodiscard]] RNDR_API Opal::StringViewUtf8 GetInputSourceName(InputSource source);

// Callback Types /////////////////////////////////////////////////////////////////////////////////

using ButtonCallback = std::function<void(Trigger trigger, bool is_repeat)>;
using KeyCallback = std::function<void(Key key, Trigger trigger, bool is_repeat)>;
using MouseButtonCallback = std::function<void(MouseButton button, Trigger trigger, const Vector2i& cursor_position)>;
using MousePositionCallback = std::function<void(MouseAxis axis, f32 delta)>;
using MouseWheelCallback = std::function<void(f32 delta_x, f32 delta_y)>;
using GamepadButtonCallback = std::function<void(GamepadButton button, Trigger trigger, u8 gamepad_index)>;
using GamepadAxisCallback = std::function<void(GamepadAxis axis, f32 value, u8 gamepad_index)>;
using TextCallback = std::function<void(uchar32 character)>;

// InputAction ////////////////////////////////////////////////////////////////////////////////////

/**
 * Represents a named input action that groups related bindings.
 *
 * Actions are created via the fluent builder returned by InputContext::AddAction(). Each action
 * has exactly one callback (set via the builder's On*() method) and one or more bindings.
 */
class RNDR_API InputAction
{
public:
    InputAction() = default;

    InputAction(const InputAction&) = delete;
    InputAction& operator=(const InputAction&) = delete;

    InputAction(InputAction&& other) noexcept;
    InputAction& operator=(InputAction&& other) noexcept;

    [[nodiscard]] const Opal::StringUtf8& GetName() const;
    [[nodiscard]] const GenericWindow* GetWindow() const;
    void SetWindow(const GenericWindow* window);

    [[nodiscard]] bool IsDown() const;
    [[nodiscard]] bool WasPressed() const;
    [[nodiscard]] bool WasReleased() const;
    [[nodiscard]] f32 GetAxis() const;
    [[nodiscard]] f32 GetValue() const;
    [[nodiscard]] InputValueKind GetValueKind() const;

    enum class CallbackFlags : u8
    {
        None = 0,
        Button = 1 << 0,
        MouseButton = 1 << 1,
        MousePosition = 1 << 2,
        MouseWheel = 1 << 3,
        GamepadButton = 1 << 4,
        GamepadAxis = 1 << 5,
        Text = 1 << 6,
        Key = 1 << 7,
    };

private:
    friend class InputActionBuilder;
    friend class InputContext;
    friend class InputSystem;

    enum class BindingType : u8
    {
        Key,
        MouseButton,
        MouseAxis,
        GamepadButton,
        GamepadAxis,
        Hold,
        Combo,
        Text,
        AnyKey,
    };

    struct KeyBinding
    {
        Key key;
        Trigger trigger;
        Modifiers modifiers = Modifiers::None;
    };

    struct MouseButtonBinding
    {
        MouseButton button;
        Trigger trigger;
    };

    struct MouseAxisBinding
    {
        MouseAxis axis;
        f32 movement = 0.0f;
    };

    struct GamepadButtonBinding
    {
        GamepadButton button;
        Trigger trigger;
        u8 gamepad_index = k_any_gamepad;
        u8 held_gamepads = 0;
    };

    struct GamepadAxisBinding
    {
        GamepadAxis axis;
        f32 dead_zone = -1.0f;
        u8 gamepad_index = k_any_gamepad;

        // Last value handed to the callback for each gamepad. A stick returning to center lands inside the dead zone,
        // which would otherwise dispatch nothing and leave the callback stuck on the last non-zero
        // value. Tracking it lets the binding fire exactly one zero on the way in, then stay quiet.
        f32 last_dispatched_values[k_max_gamepads] = {};
        f32 position = 0.0f;
    };

    struct HoldBinding
    {
        Key key;
        f32 duration_seconds;
        f32 elapsed_seconds = 0.0f;
        bool is_held = false;
        bool has_fired = false;
    };

    struct ComboBinding : Opal::ClonableBase<ComboBinding>
    {
        Opal::DynamicArray<Key> keys;
        f32 timeout_seconds;
        i32 current_step = 0;
        f32 elapsed_since_last_step = 0.0f;

        OPAL_CLONE_FIELDS(keys, timeout_seconds, current_step, elapsed_since_last_step);
    };

    struct AnyKeyBinding
    {
        u64 held_keys[4] = {};
    };

    struct Binding
    {
        BindingType type;
        bool is_down = false;
        f32 scale = 1.0f;
        union
        {
            KeyBinding key;
            MouseButtonBinding mouse_button;
            MouseAxisBinding mouse_axis;
            GamepadButtonBinding gamepad_button;
            GamepadAxisBinding gamepad_axis;
            HoldBinding hold;
            ComboBinding combo;
            AnyKeyBinding any_key;
        };

        Binding();
        Binding(const Binding& other);
        Binding& operator=(const Binding& other);
        Binding(Binding&& other) noexcept;
        Binding& operator=(Binding&& other) noexcept;
        ~Binding();
    };

    [[nodiscard]] bool IsPolledOnly() const;

    void BeginFrame(f32 delta_seconds);
    void SetBindingDown(Binding& binding, bool is_down);
    void PressBinding(Binding& binding);
    void PressAnyKeyBinding(Binding& binding, Key key);
    void ReleaseAnyKeyBinding(Binding& binding, Key key);
    void PressGamepadButtonBinding(Binding& binding, u8 gamepad_index);
    void ReleaseKey(Key key);
    void ReleaseMouseButton(MouseButton button);
    void ReleaseGamepadButton(GamepadButton button, u8 gamepad_index);
    void ReleaseKeysAndMouseButtons();
    void ReleaseDevices(InputDevices devices);
    void ReleaseOnDisable();
    void ResetState();
    static void ResetBinding(Binding& binding);
    static void ResetHold(HoldBinding& hold);

    Opal::StringUtf8 m_name;
    const GenericWindow* m_window = nullptr;
    CallbackFlags m_callback_flags = CallbackFlags::None;
    Opal::DynamicArray<Binding> m_bindings;
    bool m_is_down = false;
    bool m_was_pressed = false;
    bool m_was_released = false;
    bool m_is_release_pending = false;
    f32 m_axis = 0.0f;
    InputValueKind m_value_kind = InputValueKind::Held;
    f32 m_delta_seconds = 0.0f;

    ButtonCallback m_button_callback;
    KeyCallback m_key_callback;
    MouseButtonCallback m_mouse_button_callback;
    MousePositionCallback m_mouse_position_callback;
    MouseWheelCallback m_mouse_wheel_callback;
    GamepadButtonCallback m_gamepad_button_callback;
    GamepadAxisCallback m_gamepad_axis_callback;
    TextCallback m_text_callback;
};

OPAL_ENUM_CLASS_FLAGS(InputAction::CallbackFlags);

// InputActionBuilder /////////////////////////////////////////////////////////////////////////////

/**
 * Fluent builder for configuring an InputAction.
 *
 * Returned by InputContext::AddAction(). Allows chaining callback and binding configuration:
 *   context.AddAction("MoveForward")
 *       .OnButton(callback)
 *       .Bind(Key::W, Trigger::Pressed)
 *       .Bind(Key::Up, Trigger::Pressed);
 */
class RNDR_API InputActionBuilder
{
public:
    InputActionBuilder(InputAction& action);

    // Callback setters. Only one callback type per action.
    InputActionBuilder& OnButton(ButtonCallback callback);
    InputActionBuilder& OnKey(KeyCallback callback);
    InputActionBuilder& OnMouseButton(MouseButtonCallback callback);
    InputActionBuilder& OnMousePosition(MousePositionCallback callback);
    InputActionBuilder& OnMouseWheel(MouseWheelCallback callback);
    InputActionBuilder& OnGamepadButton(GamepadButtonCallback callback);
    InputActionBuilder& OnGamepadAxis(GamepadAxisCallback callback);
    InputActionBuilder& OnText(TextCallback callback);

    // Key binding.
    InputActionBuilder& Bind(Key key, Trigger trigger, Modifiers modifiers = Modifiers::None);
    InputActionBuilder& BindAnyKey();

    // Mouse button binding.
    InputActionBuilder& Bind(MouseButton button, Trigger trigger);

    // Mouse axis binding.
    InputActionBuilder& Bind(MouseAxis axis);

    // Gamepad button binding. Defaults to matching any gamepad.
    InputActionBuilder& Bind(GamepadButton button, Trigger trigger, u8 gamepad_index = k_any_gamepad);

    // Gamepad axis binding. A dead zone of -1 means "use the InputSystem default".
    InputActionBuilder& Bind(GamepadAxis axis, f32 dead_zone = -1.0f, u8 gamepad_index = k_any_gamepad);

    InputActionBuilder& BindValue(Key key, f32 scale = 1.0f, Modifiers modifiers = Modifiers::None);
    InputActionBuilder& BindValue(MouseButton button, f32 scale = 1.0f);
    InputActionBuilder& BindValue(MouseAxis axis, f32 scale = 1.0f);
    InputActionBuilder& BindValue(GamepadButton button, f32 scale = 1.0f, u8 gamepad_index = k_any_gamepad);
    InputActionBuilder& BindValue(GamepadAxis axis, f32 scale = 1.0f, f32 dead_zone = -1.0f, u8 gamepad_index = k_any_gamepad);
    InputActionBuilder& BindValue(InputSource source, f32 scale = 1.0f, f32 dead_zone = -1.0f, Modifiers modifiers = Modifiers::None);

    // Hold binding. Fires a single callback after key is held for duration_seconds.
    InputActionBuilder& BindHold(Key key, f32 duration_seconds);

    // Combo binding. If timeout_seconds > 0, sequential combo. If timeout_seconds == 0, simultaneous chord.
    InputActionBuilder& BindCombo(Opal::ArrayView<Key> keys, f32 timeout_seconds);

    // Text binding. Receives character events.
    InputActionBuilder& BindText();

    // Set the window filter for this action.
    InputActionBuilder& ForWindow(const GenericWindow* window);

private:
    void SetLastScale(f32 scale);

    Opal::Ref<InputAction> m_action;
};

// InputContext ////////////////////////////////////////////////////////////////////////////////////

/**
 * Represents a collection of named input actions.
 *
 * Contexts are pushed/popped on the InputSystem stack. The top context gets first chance to
 * handle events and can block propagation to lower contexts.
 */
class RNDR_API InputContext
{
public:
    InputContext() = default;
    explicit InputContext(Opal::StringUtf8 name);
    ~InputContext();

    InputContext(const InputContext&) = delete;
    InputContext& operator=(const InputContext&) = delete;

    InputContext(InputContext&& other) noexcept;
    InputContext& operator=(InputContext&& other) noexcept;

    [[nodiscard]] const Opal::StringUtf8& GetName() const;

    /**
     * Adds a new action and returns a builder for configuring it.
     * @param name Unique name for the action within this context.
     * @return Builder for chaining callback and binding configuration, or ErrorCode::InvalidArgument when the
     * context already contains an action with this name.
     */
    Opal::Expected<InputActionBuilder, ErrorCode> AddAction(Opal::StringViewUtf8 name, InputValueKind value_kind = InputValueKind::Held);

    /**
     * Removes an action by name.
     * @param name The action name to remove.
     * @return True if the action was found and removed.
     */
    bool RemoveAction(Opal::StringViewUtf8 name);

    [[nodiscard]] bool ContainsAction(Opal::StringViewUtf8 name) const;

    [[nodiscard]] InputAction* GetAction(Opal::StringViewUtf8 name);
    [[nodiscard]] const InputAction* GetAction(Opal::StringViewUtf8 name) const;

    [[nodiscard]] bool IsEnabled() const;
    void SetEnabled(bool enabled);

    [[nodiscard]] u8 GetUser() const;
    bool SetUser(u8 user);

private:
    friend class InputSystem;

    Opal::StringUtf8 m_name;
    Opal::DynamicArray<InputAction> m_actions;
    bool m_enabled = true;
    u8 m_user = k_any_input_user;
};

// InputSystem ////////////////////////////////////////////////////////////////////////////////////

/**
 * Manages input event processing via a stack of InputContexts.
 *
 * Owned by Application (no global singletons). Events arrive through the SystemMessageHandler
 * interface and are dispatched immediately to the matching actions in the context stack.
 * Contexts are processed top-to-bottom; the first context that handles an event blocks
 * propagation to lower contexts.
 *
 * Supports keyboard, mouse, gamepad (up to 4 via XInput), hold events, and combo sequences.
 * The system is not thread-safe.
 */
class RNDR_API InputSystem : public SystemMessageHandler
{
public:
    InputSystem();
    ~InputSystem() override;

    InputSystem(const InputSystem&) = delete;
    InputSystem& operator=(const InputSystem&) = delete;

    /**
     * Sets the default dead zone for analog inputs.
     * @param dead_zone Dead zone value in [0, 1] range.
     */
    void SetDefaultDeadZone(f32 dead_zone);
    [[nodiscard]] f32 GetDefaultDeadZone() const;

    bool SetUserDevices(u8 user, InputDevices devices);
    [[nodiscard]] InputDevices GetUserDevices(u8 user) const;

    /**
     * Returns the currently active input context (top of stack).
     */
    [[nodiscard]] InputContext& GetCurrentContext();
    [[nodiscard]] const InputContext& GetCurrentContext() const;

    /** Looks a context up by name, reporting ErrorCode::InvalidArgument when no context has it. */
    [[nodiscard]] Opal::Expected<InputContext&, ErrorCode> GetContextByName(const Opal::StringUtf8& name);
    [[nodiscard]] Opal::Expected<const InputContext&, ErrorCode> GetContextByName(const Opal::StringUtf8& name) const;

    /**
     * Pushes a context to the top of the stack.
     * @param context Reference to the context. The InputSystem does not manage the context lifetime.
     */
    void PushContext(InputContext& context);

    /**
     * Pops the top context from the stack.
     * @return True if a context was popped. False if only the default context remains.
     */
    bool PopContext();

    /**
     * Processes time-dependent input state such as hold timers and combo timeouts.
     * Should be called once per frame.
     * @param delta_seconds Time elapsed since the last frame.
     */
    void ProcessSystemEvents(f32 delta_seconds);

    // SystemMessageHandler overrides.
    bool OnWindowClose(GenericWindow&) override;
    void OnWindowSizeChanged(const GenericWindow&, i32, i32) override;
    bool OnButtonDown(const GenericWindow& window, InputPrimitive key_code, bool is_repeated) override;
    bool OnButtonUp(const GenericWindow& window, InputPrimitive key_code, bool is_repeated) override;
    bool OnCharacter(const GenericWindow& window, uchar32 character, bool is_repeated) override;
    bool OnMouseButtonDown(const GenericWindow& window, InputPrimitive primitive, const Vector2i& cursor_position) override;
    bool OnMouseButtonUp(const GenericWindow& window, InputPrimitive primitive, const Vector2i& cursor_position) override;
    bool OnMouseDoubleClick(const GenericWindow& window, InputPrimitive primitive, const Vector2i& cursor_position) override;
    bool OnMouseWheel(const GenericWindow& window, f32 wheel_delta, const Vector2i& cursor_position) override;
    bool OnMouseMove(const GenericWindow& window, f32 delta_x, f32 delta_y, const Vector2i& cursor_position) override;
    bool OnGamepadButtonDown(u8 gamepad_index, GamepadButton button) override;
    bool OnGamepadButtonUp(u8 gamepad_index, GamepadButton button) override;
    bool OnGamepadAxis(u8 gamepad_index, GamepadAxis axis, f32 value) override;
    void OnWindowFocusLost(const GenericWindow& window) override;

private:
    struct KeyEvent
    {
        const GenericWindow* window;
        Key key;
        Trigger trigger;
        bool is_repeated;
    };

    struct MouseButtonEvent
    {
        const GenericWindow* window;
        MouseButton button;
        Trigger trigger;
        Vector2i cursor_position;
    };

    struct MouseMoveEvent
    {
        const GenericWindow* window;
        f32 delta_x;
        f32 delta_y;
        Vector2i cursor_position;
    };

    struct MouseWheelEvent
    {
        const GenericWindow* window;
        f32 delta_wheel;
        Vector2i cursor_position;
    };

    struct CharacterEvent
    {
        const GenericWindow* window;
        uchar32 character;
    };

    // Gamepad events carry no window, so window-filtered actions still receive them.
    struct GamepadButtonEvent
    {
        u8 gamepad_index;
        GamepadButton button;
        Trigger trigger;
    };

    // `raw_value` has no dead zone applied yet. The dead zone is resolved per binding at dispatch.
    struct GamepadAxisEvent
    {
        u8 gamepad_index;
        GamepadAxis axis;
        f32 raw_value;
    };

    struct FocusLostEvent
    {
    };

    using InputEvent = std::variant<KeyEvent, MouseButtonEvent, MouseMoveEvent, MouseWheelEvent, CharacterEvent, GamepadButtonEvent,
                                    GamepadAxisEvent, FocusLostEvent>;

    void BeginFrame(f32 delta_seconds);
    void ReleaseHeldInputs(const InputEvent& event);
    void DispatchEvents();
    void UpdateAxes();
    void UpdateTimers(f32 delta_seconds);

    bool DispatchKeyEvent(const KeyEvent& event, InputAction& action);
    bool DispatchMouseButtonEvent(const MouseButtonEvent& event, InputAction& action);
    bool DispatchMouseMoveEvent(MouseMoveEvent& event, InputAction& action);
    bool DispatchMouseWheelEvent(const MouseWheelEvent& event, InputAction& action);
    bool DispatchCharacterEvent(const CharacterEvent& event, InputAction& action);
    bool DispatchGamepadButtonEvent(const GamepadButtonEvent& event, InputAction& action);
    bool DispatchGamepadAxisEvent(const GamepadAxisEvent& event, InputAction& action);

    /**
     * Applies a dead zone to a raw axis value, rescaling the remaining range back onto [0, 1] so
     * the value moves continuously away from zero instead of jumping to the dead zone edge.
     * @return The rescaled value, or 0 if the raw value is inside the dead zone.
     */
    static f32 ApplyDeadZone(f32 raw_value, f32 dead_zone);

    /** Resolves a binding's dead zone, substituting the system default when the binding has none. */
    [[nodiscard]] f32 ResolveDeadZone(f32 binding_dead_zone) const;

    static bool MatchesGamepadIndex(u8 binding_index, u8 event_index);

    static InputDevices GetEventDevice(const InputEvent& event);
    [[nodiscard]] bool HearsDevice(const InputContext& context, InputDevices device) const;

    static Key InputPrimitiveToKey(InputPrimitive primitive);
    static MouseButton InputPrimitiveToMouseButton(InputPrimitive primitive);
    static bool IsKeyboardPrimitive(InputPrimitive primitive);
    static bool IsMouseButtonPrimitive(InputPrimitive primitive);

    InputContext m_default_context;
    Opal::DynamicArray<Opal::Ref<InputContext>> m_contexts;
    Opal::DynamicArray<InputEvent> m_event_queue;
    Modifiers m_current_modifiers = Modifiers::None;
    f32 m_default_dead_zone = 0.2f;
    f32 m_raw_gamepad_axes[k_max_gamepads][k_gamepad_axis_count] = {};
    InputDevices m_user_devices[k_max_input_users] = {InputDevices::All};
};

}  // namespace Rndr

OPAL_END_EXPORTED_TYPES
