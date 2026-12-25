#include <utility>

#include "opal/container/ref.h"
#include "opal/math-base.h"

#include "rndr/input-system.hpp"
#include "rndr/log.hpp"

// InputAction::Binding ///////////////////////////////////////////////////////////////////////////

Rndr::InputAction::Binding::Binding() : type(BindingType::Key), key{} {}

Rndr::InputAction::Binding::Binding(const Binding& other) : type(other.type), is_down(other.is_down), scale(other.scale)
{
    switch (type)
    {
        case BindingType::Key:
            key = other.key;
            break;
        case BindingType::MouseButton:
            mouse_button = other.mouse_button;
            break;
        case BindingType::MouseAxis:
            mouse_axis = other.mouse_axis;
            break;
        case BindingType::GamepadButton:
            gamepad_button = other.gamepad_button;
            break;
        case BindingType::GamepadAxis:
            gamepad_axis = other.gamepad_axis;
            break;
        case BindingType::Hold:
            hold = other.hold;
            break;
        case BindingType::Combo:
            new (&combo) ComboBinding(other.combo.Clone().GetValue());
            break;
        case BindingType::Text:
            break;
        case BindingType::AnyKey:
            any_key = other.any_key;
            break;
    }
}

Rndr::InputAction::Binding& Rndr::InputAction::Binding::operator=(const Binding& other)
{
    if (this == &other)
    {
        return *this;
    }
    // Destroy current combo if active.
    if (type == BindingType::Combo)
    {
        combo.~ComboBinding();
    }
    type = other.type;
    is_down = other.is_down;
    scale = other.scale;
    switch (type)
    {
        case BindingType::Key:
            key = other.key;
            break;
        case BindingType::MouseButton:
            mouse_button = other.mouse_button;
            break;
        case BindingType::MouseAxis:
            mouse_axis = other.mouse_axis;
            break;
        case BindingType::GamepadButton:
            gamepad_button = other.gamepad_button;
            break;
        case BindingType::GamepadAxis:
            gamepad_axis = other.gamepad_axis;
            break;
        case BindingType::Hold:
            hold = other.hold;
            break;
        case BindingType::Combo:
            new (&combo) ComboBinding(other.combo.Clone().GetValue());
            break;
        case BindingType::Text:
            break;
        case BindingType::AnyKey:
            any_key = other.any_key;
            break;
    }
    return *this;
}

Rndr::InputAction::Binding::Binding(Binding&& other) noexcept : type(other.type), is_down(other.is_down), scale(other.scale)
{
    switch (type)
    {
        case BindingType::Key:
            key = other.key;
            break;
        case BindingType::MouseButton:
            mouse_button = other.mouse_button;
            break;
        case BindingType::MouseAxis:
            mouse_axis = other.mouse_axis;
            break;
        case BindingType::GamepadButton:
            gamepad_button = other.gamepad_button;
            break;
        case BindingType::GamepadAxis:
            gamepad_axis = other.gamepad_axis;
            break;
        case BindingType::Hold:
            hold = other.hold;
            break;
        case BindingType::Combo:
            new (&combo) ComboBinding(std::move(other.combo));
            break;
        case BindingType::Text:
            break;
        case BindingType::AnyKey:
            any_key = other.any_key;
            break;
    }
}

Rndr::InputAction::Binding& Rndr::InputAction::Binding::operator=(Binding&& other) noexcept
{
    if (this == &other)
    {
        return *this;
    }
    if (type == BindingType::Combo)
    {
        combo.~ComboBinding();
    }
    type = other.type;
    is_down = other.is_down;
    scale = other.scale;
    switch (type)
    {
        case BindingType::Key:
            key = other.key;
            break;
        case BindingType::MouseButton:
            mouse_button = other.mouse_button;
            break;
        case BindingType::MouseAxis:
            mouse_axis = other.mouse_axis;
            break;
        case BindingType::GamepadButton:
            gamepad_button = other.gamepad_button;
            break;
        case BindingType::GamepadAxis:
            gamepad_axis = other.gamepad_axis;
            break;
        case BindingType::Hold:
            hold = other.hold;
            break;
        case BindingType::Combo:
            new (&combo) ComboBinding(std::move(other.combo));
            break;
        case BindingType::Text:
            break;
        case BindingType::AnyKey:
            any_key = other.any_key;
            break;
    }
    return *this;
}

Rndr::InputAction::Binding::~Binding()
{
    if (type == BindingType::Combo)
    {
        combo.~ComboBinding();
    }
}

// InputAction ////////////////////////////////////////////////////////////////////////////////////

Rndr::InputAction::InputAction(InputAction&& other) noexcept
    : m_name(std::move(other.m_name)),
      m_window(other.m_window),
      m_callback_flags(other.m_callback_flags),
      m_bindings(std::move(other.m_bindings)),
      m_is_down(other.m_is_down),
      m_was_pressed(other.m_was_pressed),
      m_was_released(other.m_was_released),
      m_is_release_pending(other.m_is_release_pending),
      m_axis(other.m_axis),
      m_value_kind(other.m_value_kind),
      m_delta_seconds(other.m_delta_seconds),
      m_button_callback(std::move(other.m_button_callback)),
      m_key_callback(std::move(other.m_key_callback)),
      m_mouse_button_callback(std::move(other.m_mouse_button_callback)),
      m_mouse_position_callback(std::move(other.m_mouse_position_callback)),
      m_mouse_wheel_callback(std::move(other.m_mouse_wheel_callback)),
      m_gamepad_button_callback(std::move(other.m_gamepad_button_callback)),
      m_gamepad_axis_callback(std::move(other.m_gamepad_axis_callback)),
      m_text_callback(std::move(other.m_text_callback))
{
    other.m_window = nullptr;
    other.m_callback_flags = CallbackFlags::None;
}

Rndr::InputAction& Rndr::InputAction::operator=(InputAction&& other) noexcept
{
    if (this == &other)
    {
        return *this;
    }
    m_name = std::move(other.m_name);
    m_window = other.m_window;
    m_callback_flags = other.m_callback_flags;
    m_bindings = std::move(other.m_bindings);
    m_is_down = other.m_is_down;
    m_was_pressed = other.m_was_pressed;
    m_was_released = other.m_was_released;
    m_is_release_pending = other.m_is_release_pending;
    m_axis = other.m_axis;
    m_value_kind = other.m_value_kind;
    m_delta_seconds = other.m_delta_seconds;
    m_button_callback = std::move(other.m_button_callback);
    m_key_callback = std::move(other.m_key_callback);
    m_mouse_button_callback = std::move(other.m_mouse_button_callback);
    m_mouse_position_callback = std::move(other.m_mouse_position_callback);
    m_mouse_wheel_callback = std::move(other.m_mouse_wheel_callback);
    m_gamepad_button_callback = std::move(other.m_gamepad_button_callback);
    m_gamepad_axis_callback = std::move(other.m_gamepad_axis_callback);
    m_text_callback = std::move(other.m_text_callback);
    other.m_window = nullptr;
    other.m_callback_flags = CallbackFlags::None;
    return *this;
}

const Opal::StringUtf8& Rndr::InputAction::GetName() const
{
    return m_name;
}

const Rndr::GenericWindow* Rndr::InputAction::GetWindow() const
{
    return m_window;
}

void Rndr::InputAction::SetWindow(const GenericWindow* window)
{
    m_window = window;
}

bool Rndr::InputAction::IsDown() const
{
    return m_is_down;
}

bool Rndr::InputAction::WasPressed() const
{
    return m_was_pressed;
}

bool Rndr::InputAction::WasReleased() const
{
    return m_was_released;
}

Rndr::f32 Rndr::InputAction::GetAxis() const
{
    return m_axis;
}

Rndr::f32 Rndr::InputAction::GetValue() const
{
    const bool is_delta = m_value_kind == InputValueKind::Delta;
    f32 held = 0.0f;
    f32 moved = 0.0f;
    for (const Binding& binding : m_bindings)
    {
        if (binding.type == BindingType::MouseAxis)
        {
            moved += binding.mouse_axis.movement * binding.scale;
        }
        else if (binding.type == BindingType::GamepadAxis)
        {
            held += binding.gamepad_axis.position * binding.scale;
        }
        else if (binding.is_down)
        {
            held += binding.scale;
        }
    }
    return is_delta ? moved + held * m_delta_seconds : Opal::Clamp(held, -1.0f, 1.0f);
}

Rndr::InputValueKind Rndr::InputAction::GetValueKind() const
{
    return m_value_kind;
}

bool Rndr::InputAction::IsPolledOnly() const
{
    return m_callback_flags == CallbackFlags::None;
}

void Rndr::InputAction::BeginFrame(f32 delta_seconds)
{
    m_delta_seconds = delta_seconds;
    for (Binding& binding : m_bindings)
    {
        if (binding.type == BindingType::MouseAxis)
        {
            binding.mouse_axis.movement = 0.0f;
        }
    }
    m_was_pressed = false;
    m_was_released = m_is_release_pending;
    m_is_release_pending = false;
}

void Rndr::InputAction::SetBindingDown(Binding& binding, bool is_down)
{
    binding.is_down = is_down;

    bool is_any_down = false;
    for (const Binding& other : m_bindings)
    {
        is_any_down = is_any_down || other.is_down;
    }
    if (is_any_down == m_is_down)
    {
        return;
    }
    m_is_down = is_any_down;
    if (is_any_down)
    {
        m_was_pressed = true;
    }
    else
    {
        m_was_released = true;
    }
}

void Rndr::InputAction::PressBinding(Binding& binding)
{
    if (binding.is_down)
    {
        SetBindingDown(binding, false);
    }
    SetBindingDown(binding, true);
}

void Rndr::InputAction::PressAnyKeyBinding(Binding& binding, Key key)
{
    ReleaseAnyKeyBinding(binding, key);
    const u16 index = static_cast<u16>(key);
    binding.any_key.held_keys[index / 64] |= 1ull << (index % 64);
    SetBindingDown(binding, true);
}

void Rndr::InputAction::ReleaseAnyKeyBinding(Binding& binding, Key key)
{
    const u16 index = static_cast<u16>(key);
    u64(&held_keys)[4] = binding.any_key.held_keys;
    held_keys[index / 64] &= ~(1ull << (index % 64));
    SetBindingDown(binding, (held_keys[0] | held_keys[1] | held_keys[2] | held_keys[3]) != 0);
}

void Rndr::InputAction::PressGamepadButtonBinding(Binding& binding, u8 gamepad_index)
{
    if (gamepad_index >= k_max_gamepads)
    {
        return;
    }
    binding.gamepad_button.held_gamepads |= static_cast<u8>(1u << gamepad_index);
    SetBindingDown(binding, true);
}

void Rndr::InputAction::ReleaseKey(Key key)
{
    for (Binding& binding : m_bindings)
    {
        if (binding.type == BindingType::Key && binding.key.key == key)
        {
            SetBindingDown(binding, false);
        }
        else if (binding.type == BindingType::AnyKey)
        {
            ReleaseAnyKeyBinding(binding, key);
        }
        else if (binding.type == BindingType::Hold && binding.hold.key == key)
        {
            ResetHold(binding.hold);
            SetBindingDown(binding, false);
        }
        else if (binding.type == BindingType::Combo && !binding.combo.keys.IsEmpty() && binding.combo.keys.Back().GetValue() == key)
        {
            SetBindingDown(binding, false);
        }
    }
}

void Rndr::InputAction::ReleaseMouseButton(MouseButton button)
{
    for (Binding& binding : m_bindings)
    {
        if (binding.type == BindingType::MouseButton && binding.mouse_button.button == button)
        {
            SetBindingDown(binding, false);
        }
    }
}

void Rndr::InputAction::ReleaseGamepadButton(GamepadButton button, u8 gamepad_index)
{
    if (gamepad_index >= k_max_gamepads)
    {
        return;
    }
    for (Binding& binding : m_bindings)
    {
        if (binding.type == BindingType::GamepadButton && binding.gamepad_button.button == button)
        {
            binding.gamepad_button.held_gamepads &= static_cast<u8>(~(1u << gamepad_index));
            SetBindingDown(binding, binding.gamepad_button.held_gamepads != 0);
        }
    }
}

void Rndr::InputAction::ReleaseKeysAndMouseButtons()
{
    for (Binding& binding : m_bindings)
    {
        if (binding.type != BindingType::GamepadButton && binding.type != BindingType::GamepadAxis)
        {
            ResetBinding(binding);
            SetBindingDown(binding, false);
        }
    }
}

void Rndr::InputAction::ReleaseDevices(InputDevices devices)
{
    const bool was_down = m_is_down;
    const bool was_released = m_was_released;
    if (!!(devices & InputDevices::KeyboardMouse))
    {
        ReleaseKeysAndMouseButtons();
    }
    for (u8 gamepad_index = 0; gamepad_index < k_max_gamepads; ++gamepad_index)
    {
        if (!(devices & GetGamepadDevice(gamepad_index)))
        {
            continue;
        }
        for (Binding& binding : m_bindings)
        {
            if (binding.type == BindingType::GamepadButton)
            {
                binding.gamepad_button.held_gamepads &= static_cast<u8>(~(1u << gamepad_index));
                SetBindingDown(binding, binding.gamepad_button.held_gamepads != 0);
            }
        }
    }
    m_was_released = was_released;
    if (was_down && !m_is_down)
    {
        m_was_pressed = false;
        m_is_release_pending = true;
    }
}

void Rndr::InputAction::ReleaseOnDisable()
{
    const bool was_released = m_was_released;
    const bool is_release_pending = m_is_release_pending || m_is_down;
    ResetState();
    m_was_released = was_released;
    m_is_release_pending = is_release_pending;
}

void Rndr::InputAction::ResetState()
{
    for (Binding& binding : m_bindings)
    {
        ResetBinding(binding);
        binding.is_down = false;
    }
    m_is_down = false;
    m_was_pressed = false;
    m_was_released = false;
    m_is_release_pending = false;
    m_axis = 0.0f;
}

void Rndr::InputAction::ResetBinding(Binding& binding)
{
    if (binding.type == BindingType::Hold)
    {
        ResetHold(binding.hold);
    }
    else if (binding.type == BindingType::AnyKey)
    {
        binding.any_key = AnyKeyBinding{};
    }
    else if (binding.type == BindingType::GamepadButton)
    {
        binding.gamepad_button.held_gamepads = 0;
    }
    else if (binding.type == BindingType::MouseAxis)
    {
        binding.mouse_axis.movement = 0.0f;
    }
    else if (binding.type == BindingType::GamepadAxis)
    {
        binding.gamepad_axis.position = 0.0f;
    }
}

void Rndr::InputAction::ResetHold(HoldBinding& hold)
{
    hold.is_held = false;
    hold.elapsed_seconds = 0.0f;
    hold.has_fired = false;
}

// InputActionBuilder /////////////////////////////////////////////////////////////////////////////

Rndr::InputActionBuilder::InputActionBuilder(InputAction& action) : m_action(action) {}

Rndr::InputActionBuilder& Rndr::InputActionBuilder::OnButton(ButtonCallback callback)
{
    m_action->m_callback_flags |= InputAction::CallbackFlags::Button;
    m_action->m_button_callback = std::move(callback);
    return *this;
}

Rndr::InputActionBuilder& Rndr::InputActionBuilder::OnKey(KeyCallback callback)
{
    m_action->m_callback_flags |= InputAction::CallbackFlags::Key;
    m_action->m_key_callback = std::move(callback);
    return *this;
}

Rndr::InputActionBuilder& Rndr::InputActionBuilder::OnMouseButton(MouseButtonCallback callback)
{
    m_action->m_callback_flags |= InputAction::CallbackFlags::MouseButton;
    m_action->m_mouse_button_callback = std::move(callback);
    return *this;
}

Rndr::InputActionBuilder& Rndr::InputActionBuilder::OnMousePosition(MousePositionCallback callback)
{
    m_action->m_callback_flags |= InputAction::CallbackFlags::MousePosition;
    m_action->m_mouse_position_callback = std::move(callback);
    return *this;
}

Rndr::InputActionBuilder& Rndr::InputActionBuilder::OnMouseWheel(MouseWheelCallback callback)
{
    m_action->m_callback_flags |= InputAction::CallbackFlags::MouseWheel;
    m_action->m_mouse_wheel_callback = std::move(callback);
    return *this;
}

Rndr::InputActionBuilder& Rndr::InputActionBuilder::OnGamepadButton(GamepadButtonCallback callback)
{
    m_action->m_callback_flags |= InputAction::CallbackFlags::GamepadButton;
    m_action->m_gamepad_button_callback = std::move(callback);
    return *this;
}

Rndr::InputActionBuilder& Rndr::InputActionBuilder::OnGamepadAxis(GamepadAxisCallback callback)
{
    m_action->m_callback_flags |= InputAction::CallbackFlags::GamepadAxis;
    m_action->m_gamepad_axis_callback = std::move(callback);
    return *this;
}

Rndr::InputActionBuilder& Rndr::InputActionBuilder::OnText(TextCallback callback)
{
    m_action->m_callback_flags |= InputAction::CallbackFlags::Text;
    m_action->m_text_callback = std::move(callback);
    return *this;
}

Rndr::InputActionBuilder& Rndr::InputActionBuilder::Bind(Key key, Trigger trigger, Modifiers modifiers)
{
    InputAction::Binding binding;
    binding.type = InputAction::BindingType::Key;
    binding.key = InputAction::KeyBinding{.key = key, .trigger = trigger, .modifiers = modifiers};
    RNDR_LOG_IF_FAILED(m_action->m_bindings.PushBack(std::move(binding)));
    return *this;
}

Rndr::InputActionBuilder& Rndr::InputActionBuilder::BindAnyKey()
{
    InputAction::Binding binding;
    binding.type = InputAction::BindingType::AnyKey;
    binding.any_key = InputAction::AnyKeyBinding{};
    RNDR_LOG_IF_FAILED(m_action->m_bindings.PushBack(std::move(binding)));
    return *this;
}

Rndr::InputActionBuilder& Rndr::InputActionBuilder::Bind(MouseButton button, Trigger trigger)
{
    InputAction::Binding binding;
    binding.type = InputAction::BindingType::MouseButton;
    binding.mouse_button = InputAction::MouseButtonBinding{.button = button, .trigger = trigger};
    RNDR_LOG_IF_FAILED(m_action->m_bindings.PushBack(std::move(binding)));
    return *this;
}

Rndr::InputActionBuilder& Rndr::InputActionBuilder::Bind(MouseAxis axis)
{
    InputAction::Binding binding;
    binding.type = InputAction::BindingType::MouseAxis;
    binding.mouse_axis = InputAction::MouseAxisBinding{.axis = axis};
    RNDR_LOG_IF_FAILED(m_action->m_bindings.PushBack(std::move(binding)));
    return *this;
}

Rndr::InputActionBuilder& Rndr::InputActionBuilder::Bind(GamepadButton button, Trigger trigger, u8 gamepad_index)
{
    InputAction::Binding binding;
    binding.type = InputAction::BindingType::GamepadButton;
    binding.gamepad_button = InputAction::GamepadButtonBinding{.button = button, .trigger = trigger, .gamepad_index = gamepad_index};
    RNDR_LOG_IF_FAILED(m_action->m_bindings.PushBack(std::move(binding)));
    return *this;
}

Rndr::InputActionBuilder& Rndr::InputActionBuilder::Bind(GamepadAxis axis, f32 dead_zone, u8 gamepad_index)
{
    InputAction::Binding binding;
    binding.type = InputAction::BindingType::GamepadAxis;
    binding.gamepad_axis = InputAction::GamepadAxisBinding{.axis = axis, .dead_zone = dead_zone, .gamepad_index = gamepad_index};
    RNDR_LOG_IF_FAILED(m_action->m_bindings.PushBack(std::move(binding)));
    return *this;
}

Rndr::InputActionBuilder& Rndr::InputActionBuilder::BindValue(Key key, f32 scale, Modifiers modifiers)
{
    Bind(key, Trigger::Pressed, modifiers);
    SetLastScale(scale);
    return *this;
}

Rndr::InputActionBuilder& Rndr::InputActionBuilder::BindValue(MouseButton button, f32 scale)
{
    Bind(button, Trigger::Pressed);
    SetLastScale(scale);
    return *this;
}

Rndr::InputActionBuilder& Rndr::InputActionBuilder::BindValue(MouseAxis axis, f32 scale)
{
    if (m_action->m_value_kind != InputValueKind::Delta)
    {
        RNDR_LOG_ERROR("Input action '{}' has a held value, which mouse movement cannot give; add it with InputValueKind::Delta",
                       m_action->m_name);
        return *this;
    }
    Bind(axis);
    SetLastScale(scale);
    return *this;
}

Rndr::InputActionBuilder& Rndr::InputActionBuilder::BindValue(GamepadButton button, f32 scale, u8 gamepad_index)
{
    Bind(button, Trigger::Pressed, gamepad_index);
    SetLastScale(scale);
    return *this;
}

Rndr::InputActionBuilder& Rndr::InputActionBuilder::BindValue(GamepadAxis axis, f32 scale, f32 dead_zone, u8 gamepad_index)
{
    Bind(axis, dead_zone, gamepad_index);
    SetLastScale(scale);
    return *this;
}

Rndr::InputActionBuilder& Rndr::InputActionBuilder::BindValue(InputSource source, f32 scale, f32 dead_zone, Modifiers modifiers)
{
    switch (source.kind)
    {
        case InputSourceKind::Key:
            return BindValue(static_cast<Key>(source.code), scale, modifiers);
        case InputSourceKind::MouseButton:
            return BindValue(static_cast<MouseButton>(source.code), scale);
        case InputSourceKind::MouseAxis:
            return BindValue(static_cast<MouseAxis>(source.code), scale);
        case InputSourceKind::GamepadButton:
            return BindValue(static_cast<GamepadButton>(source.code), scale);
        case InputSourceKind::GamepadAxis:
            return BindValue(static_cast<GamepadAxis>(source.code), scale, dead_zone);
    }
    return *this;
}

void Rndr::InputActionBuilder::SetLastScale(f32 scale)
{
    if (!m_action->m_bindings.IsEmpty())
    {
        m_action->m_bindings.Back().GetValue().scale = scale;
    }
}

Rndr::InputActionBuilder& Rndr::InputActionBuilder::BindHold(Key key, f32 duration_seconds)
{
    RNDR_ASSERT(duration_seconds > 0.0f, "Hold duration must be positive");
    InputAction::Binding binding;
    binding.type = InputAction::BindingType::Hold;
    binding.hold = InputAction::HoldBinding{.key = key, .duration_seconds = duration_seconds};
    RNDR_LOG_IF_FAILED(m_action->m_bindings.PushBack(std::move(binding)));
    return *this;
}

Rndr::InputActionBuilder& Rndr::InputActionBuilder::BindCombo(Opal::ArrayView<Key> keys, f32 timeout_seconds)
{
    RNDR_ASSERT(keys.GetSize() >= 2, "Combo must have at least 2 keys");
    RNDR_ASSERT(timeout_seconds >= 0.0f, "Combo timeout must be non-negative");

    InputAction::Binding binding;
    binding.type = InputAction::BindingType::Combo;
    new (&binding.combo) InputAction::ComboBinding();
    for (const Key& k : keys)
    {
        RNDR_LOG_IF_FAILED(binding.combo.keys.PushBack(k));
    }
    binding.combo.timeout_seconds = timeout_seconds;
    RNDR_LOG_IF_FAILED(m_action->m_bindings.PushBack(std::move(binding)));
    return *this;
}

Rndr::InputActionBuilder& Rndr::InputActionBuilder::BindText()
{
    InputAction::Binding binding;
    binding.type = InputAction::BindingType::Text;
    RNDR_LOG_IF_FAILED(m_action->m_bindings.PushBack(std::move(binding)));
    return *this;
}

Rndr::InputActionBuilder& Rndr::InputActionBuilder::ForWindow(const GenericWindow* window)
{
    m_action->m_window = window;
    return *this;
}

// InputContext ///////////////////////////////////////////////////////////////////////////////////

Rndr::InputContext::InputContext(Opal::StringUtf8 name) : m_name(std::move(name)) {}

Rndr::InputContext::~InputContext() = default;

Rndr::InputContext::InputContext(InputContext&& other) noexcept
    : m_name(std::move(other.m_name)), m_actions(std::move(other.m_actions)), m_enabled(other.m_enabled), m_user(other.m_user)
{
}

Rndr::InputContext& Rndr::InputContext::operator=(InputContext&& other) noexcept
{
    if (this == &other)
    {
        return *this;
    }
    m_name = std::move(other.m_name);
    m_actions = std::move(other.m_actions);
    m_enabled = other.m_enabled;
    m_user = other.m_user;
    return *this;
}

const Opal::StringUtf8& Rndr::InputContext::GetName() const
{
    return m_name;
}

Opal::Expected<Rndr::InputActionBuilder, Rndr::ErrorCode> Rndr::InputContext::AddAction(Opal::StringViewUtf8 name,
                                                                                        InputValueKind value_kind)
{
    using ResultType = Opal::Expected<InputActionBuilder, ErrorCode>;
    if (ContainsAction(name))
    {
        RNDR_LOG_ERROR("Input context already contains an action named '{}'", name);
        return ResultType(ErrorCode::InvalidArgument);
    }
    InputAction action;
    OPAL_TRY_LET(action.m_name, name.ToString());
    action.m_value_kind = value_kind;
    if (m_actions.PushBack(std::move(action)) != Opal::ErrorCode::Success)
    {
        return ResultType(ErrorCode::OutOfMemory);
    }
    return ResultType(InputActionBuilder(m_actions.Back().GetValue()));
}

bool Rndr::InputContext::RemoveAction(Opal::StringViewUtf8 name)
{
    for (auto it = m_actions.begin(); it != m_actions.end(); ++it)
    {
        if (it->GetName() == name)
        {
            if (!m_actions.Erase(it).HasValue())
            {
                return false;
            }
            return true;
        }
    }
    return false;
}

bool Rndr::InputContext::ContainsAction(Opal::StringViewUtf8 name) const
{
    for (const InputAction& action : m_actions)
    {
        if (action.GetName() == name)
        {
            return true;
        }
    }
    return false;
}

Rndr::InputAction* Rndr::InputContext::GetAction(Opal::StringViewUtf8 name)
{
    for (InputAction& action : m_actions)
    {
        if (action.GetName() == name)
        {
            return &action;
        }
    }
    return nullptr;
}

const Rndr::InputAction* Rndr::InputContext::GetAction(Opal::StringViewUtf8 name) const
{
    for (const InputAction& action : m_actions)
    {
        if (action.GetName() == name)
        {
            return &action;
        }
    }
    return nullptr;
}

bool Rndr::InputContext::IsEnabled() const
{
    return m_enabled;
}

void Rndr::InputContext::SetEnabled(bool enabled)
{
    if (m_enabled && !enabled)
    {
        for (InputAction& action : m_actions)
        {
            action.ReleaseOnDisable();
        }
    }
    m_enabled = enabled;
}

Rndr::u8 Rndr::InputContext::GetUser() const
{
    return m_user;
}

bool Rndr::InputContext::SetUser(u8 user)
{
    if (user >= k_max_input_users && user != k_any_input_user)
    {
        RNDR_LOG_ERROR("Input user {} is not below {}", static_cast<i32>(user), static_cast<i32>(k_max_input_users));
        return false;
    }
    if (m_user != user)
    {
        for (InputAction& action : m_actions)
        {
            action.ReleaseOnDisable();
        }
    }
    m_user = user;
    return true;
}

// InputSystem ////////////////////////////////////////////////////////////////////////////////////

Rndr::InputSystem::InputSystem()
    : m_default_context(Opal::StringUtf8("Default"))
{
    RNDR_LOG_IF_FAILED(m_contexts.PushBack(Opal::Ref<InputContext>(m_default_context)));
}

Rndr::InputSystem::~InputSystem() = default;

void Rndr::InputSystem::SetDefaultDeadZone(f32 dead_zone)
{
    m_default_dead_zone = dead_zone;
}

Rndr::f32 Rndr::InputSystem::GetDefaultDeadZone() const
{
    return m_default_dead_zone;
}

bool Rndr::InputSystem::SetUserDevices(u8 user, InputDevices devices)
{
    if (user >= k_max_input_users)
    {
        RNDR_LOG_ERROR("Input user {} is not below {}", static_cast<i32>(user), static_cast<i32>(k_max_input_users));
        return false;
    }

    const InputDevices removed_devices = m_user_devices[user] & ~devices;
    m_user_devices[user] = devices;
    for (auto& context : m_contexts)
    {
        if (context->m_user != user)
        {
            continue;
        }
        for (InputAction& action : context->m_actions)
        {
            action.ReleaseDevices(removed_devices);
        }
    }
    UpdateAxes();
    return true;
}

Rndr::InputDevices Rndr::InputSystem::GetUserDevices(u8 user) const
{
    return user < k_max_input_users ? m_user_devices[user] : InputDevices::None;
}

Rndr::InputContext& Rndr::InputSystem::GetCurrentContext()
{
    return m_contexts.Back().GetValue().Get();
}

const Rndr::InputContext& Rndr::InputSystem::GetCurrentContext() const
{
    return m_contexts.Back().GetValue().Get();
}

Opal::Expected<Rndr::InputContext&, Rndr::ErrorCode> Rndr::InputSystem::GetContextByName(const Opal::StringUtf8& name)
{
    using ResultType = Opal::Expected<InputContext&, ErrorCode>;
    for (auto& context : m_contexts)
    {
        if (context->GetName() == name)
        {
            return ResultType(*context);
        }
    }
    RNDR_LOG_ERROR("No input context named '{}'", name.GetData());
    return ResultType(ErrorCode::InvalidArgument);
}

Opal::Expected<const Rndr::InputContext&, Rndr::ErrorCode> Rndr::InputSystem::GetContextByName(const Opal::StringUtf8& name) const
{
    using ResultType = Opal::Expected<const InputContext&, ErrorCode>;
    for (const auto& context : m_contexts)
    {
        if (context->GetName() == name)
        {
            return ResultType(*context);
        }
    }
    RNDR_LOG_ERROR("No input context named '{}'", name.GetData());
    return ResultType(ErrorCode::InvalidArgument);
}

void Rndr::InputSystem::PushContext(InputContext& context)
{
    RNDR_LOG_IF_FAILED(m_contexts.PushBack(Opal::Ref<InputContext>(context)));
}

bool Rndr::InputSystem::PopContext()
{
    if (m_contexts.GetSize() <= 1)
    {
        RNDR_LOG_ERROR("Cannot pop default context");
        return false;
    }
    for (InputAction& action : GetCurrentContext().m_actions)
    {
        action.ResetState();
    }
    if (m_contexts.PopBack() != Opal::ErrorCode::Success)
    {
        return false;
    }
    return true;
}

void Rndr::InputSystem::ProcessSystemEvents(f32 delta_seconds)
{
    BeginFrame(delta_seconds);
    DispatchEvents();
    UpdateTimers(delta_seconds);
}

// SystemMessageHandler overrides /////////////////////////////////////////////////////////////////

bool Rndr::InputSystem::OnWindowClose(GenericWindow& /*window*/)
{
    return false;
}

void Rndr::InputSystem::OnWindowSizeChanged(const GenericWindow& /*window*/, i32 /*width*/, i32 /*height*/)
{
}

bool Rndr::InputSystem::OnButtonDown(const GenericWindow& window, InputPrimitive key_code, bool is_repeated)
{
    if (!IsKeyboardPrimitive(key_code))
    {
        return false;
    }
    const Key key = InputPrimitiveToKey(key_code);

    // Track modifier state.
    if (key == Key::LeftCtrl || key == Key::RightCtrl || key == Key::Control)
    {
        m_current_modifiers |= Modifiers::Ctrl;
    }
    if (key == Key::LeftShift || key == Key::RightShift || key == Key::Shift)
    {
        m_current_modifiers |= Modifiers::Shift;
    }
    if (key == Key::LeftAlt || key == Key::RightAlt || key == Key::Alt)
    {
        m_current_modifiers |= Modifiers::Alt;
    }

    RNDR_LOG_IF_FAILED(m_event_queue.PushBack(KeyEvent{
        .window = &window,
        .key = key,
        .trigger = Trigger::Pressed,
        .is_repeated = is_repeated,
    }));
    return true;
}

bool Rndr::InputSystem::OnButtonUp(const GenericWindow& window, InputPrimitive key_code, bool is_repeated)
{
    if (!IsKeyboardPrimitive(key_code))
    {
        return false;
    }
    const Key key = InputPrimitiveToKey(key_code);

    // Track modifier state.
    if (key == Key::LeftCtrl || key == Key::RightCtrl || key == Key::Control)
    {
        m_current_modifiers &= ~Modifiers::Ctrl;
    }
    if (key == Key::LeftShift || key == Key::RightShift || key == Key::Shift)
    {
        m_current_modifiers &= ~Modifiers::Shift;
    }
    if (key == Key::LeftAlt || key == Key::RightAlt || key == Key::Alt)
    {
        m_current_modifiers &= ~Modifiers::Alt;
    }

    RNDR_LOG_IF_FAILED(m_event_queue.PushBack(KeyEvent{
        .window = &window,
        .key = key,
        .trigger = Trigger::Released,
        .is_repeated = is_repeated,
    }));
    return true;
}

bool Rndr::InputSystem::OnCharacter(const GenericWindow& window, uchar32 character, bool /*is_repeated*/)
{
    RNDR_LOG_IF_FAILED(m_event_queue.PushBack(CharacterEvent{
        .window = &window,
        .character = character,
    }));
    return true;
}

bool Rndr::InputSystem::OnMouseButtonDown(const GenericWindow& window, InputPrimitive primitive, const Vector2i& cursor_position)
{
    if (!IsMouseButtonPrimitive(primitive))
    {
        return false;
    }
    RNDR_LOG_IF_FAILED(m_event_queue.PushBack(MouseButtonEvent{
        .window = &window,
        .button = InputPrimitiveToMouseButton(primitive),
        .trigger = Trigger::Pressed,
        .cursor_position = cursor_position,
    }));
    return true;
}

bool Rndr::InputSystem::OnMouseButtonUp(const GenericWindow& window, InputPrimitive primitive, const Vector2i& cursor_position)
{
    if (!IsMouseButtonPrimitive(primitive))
    {
        return false;
    }
    RNDR_LOG_IF_FAILED(m_event_queue.PushBack(MouseButtonEvent{
        .window = &window,
        .button = InputPrimitiveToMouseButton(primitive),
        .trigger = Trigger::Released,
        .cursor_position = cursor_position,
    }));
    return true;
}

bool Rndr::InputSystem::OnMouseDoubleClick(const GenericWindow& window, InputPrimitive primitive, const Vector2i& cursor_position)
{
    // Treat double click as a press event. Actions that care about double-click can be added later.
    return OnMouseButtonDown(window, primitive, cursor_position);
}

bool Rndr::InputSystem::OnMouseWheel(const GenericWindow& window, f32 wheel_delta, const Vector2i& cursor_position)
{
    RNDR_LOG_IF_FAILED(m_event_queue.PushBack(MouseWheelEvent{
        .window = &window,
        .delta_wheel = wheel_delta,
        .cursor_position = cursor_position,
    }));
    return true;
}

bool Rndr::InputSystem::OnMouseMove(const GenericWindow& window, f32 delta_x, f32 delta_y, const Vector2i& cursor_position)
{
    RNDR_LOG_IF_FAILED(m_event_queue.PushBack(MouseMoveEvent{
        .window = &window,
        .delta_x = delta_x,
        .delta_y = delta_y,
        .cursor_position = cursor_position,
    }));
    return true;
}

bool Rndr::InputSystem::OnGamepadButtonDown(u8 gamepad_index, GamepadButton button)
{
    RNDR_LOG_IF_FAILED(m_event_queue.PushBack(GamepadButtonEvent{
        .gamepad_index = gamepad_index,
        .button = button,
        .trigger = Trigger::Pressed,
    }));
    return true;
}

bool Rndr::InputSystem::OnGamepadButtonUp(u8 gamepad_index, GamepadButton button)
{
    RNDR_LOG_IF_FAILED(m_event_queue.PushBack(GamepadButtonEvent{
        .gamepad_index = gamepad_index,
        .button = button,
        .trigger = Trigger::Released,
    }));
    return true;
}

bool Rndr::InputSystem::OnGamepadAxis(u8 gamepad_index, GamepadAxis axis, f32 value)
{
    RNDR_LOG_IF_FAILED(m_event_queue.PushBack(GamepadAxisEvent{
        .gamepad_index = gamepad_index,
        .axis = axis,
        .raw_value = value,
    }));
    return true;
}

void Rndr::InputSystem::OnWindowFocusLost(const GenericWindow& /*window*/)
{
    m_current_modifiers = Modifiers::None;
    RNDR_LOG_IF_FAILED(m_event_queue.PushBack(FocusLostEvent{}));
}

// Event dispatching //////////////////////////////////////////////////////////////////////////////

void Rndr::InputSystem::BeginFrame(f32 delta_seconds)
{
    for (auto& context : m_contexts)
    {
        for (InputAction& action : context->m_actions)
        {
            action.BeginFrame(delta_seconds);
        }
    }
}

void Rndr::InputSystem::ReleaseHeldInputs(const InputEvent& event)
{
    const KeyEvent* key_event = std::get_if<KeyEvent>(&event);
    const MouseButtonEvent* mouse_event = std::get_if<MouseButtonEvent>(&event);
    const GamepadButtonEvent* gamepad_event = std::get_if<GamepadButtonEvent>(&event);
    const bool is_focus_lost = std::holds_alternative<FocusLostEvent>(event);

    for (auto& context : m_contexts)
    {
        for (InputAction& action : context->m_actions)
        {
            if (key_event != nullptr && key_event->trigger == Trigger::Released)
            {
                action.ReleaseKey(key_event->key);
            }
            else if (mouse_event != nullptr && mouse_event->trigger == Trigger::Released)
            {
                action.ReleaseMouseButton(mouse_event->button);
            }
            else if (gamepad_event != nullptr && gamepad_event->trigger == Trigger::Released)
            {
                action.ReleaseGamepadButton(gamepad_event->button, gamepad_event->gamepad_index);
            }
            else if (is_focus_lost)
            {
                action.ReleaseKeysAndMouseButtons();
            }
        }
    }
}

void Rndr::InputSystem::DispatchEvents()
{
    for (InputEvent& event : m_event_queue)
    {
        ReleaseHeldInputs(event);

        const GamepadAxisEvent* axis_event = std::get_if<GamepadAxisEvent>(&event);
        if (axis_event != nullptr && axis_event->gamepad_index < k_max_gamepads)
        {
            m_raw_gamepad_axes[axis_event->gamepad_index][static_cast<u8>(axis_event->axis)] = axis_event->raw_value;
            UpdateAxes();
        }

        const InputDevices device = GetEventDevice(event);

        // Walk contexts from top to bottom.
        for (auto it = m_contexts.end() - 1; it >= m_contexts.begin(); --it)
        {
            InputContext& context = it->Get();
            if (!context.IsEnabled() || !HearsDevice(context, device))
            {
                continue;
            }

            bool consumed = false;

            for (InputAction& action : context.m_actions)
            {
                if (std::holds_alternative<KeyEvent>(event))
                {
                    consumed = DispatchKeyEvent(std::get<KeyEvent>(event), action);
                }
                else if (std::holds_alternative<MouseButtonEvent>(event))
                {
                    consumed = DispatchMouseButtonEvent(std::get<MouseButtonEvent>(event), action);
                }
                else if (std::holds_alternative<MouseMoveEvent>(event))
                {
                    consumed = DispatchMouseMoveEvent(std::get<MouseMoveEvent>(event), action);
                }
                else if (std::holds_alternative<MouseWheelEvent>(event))
                {
                    consumed = DispatchMouseWheelEvent(std::get<MouseWheelEvent>(event), action);
                }
                else if (std::holds_alternative<CharacterEvent>(event))
                {
                    consumed = DispatchCharacterEvent(std::get<CharacterEvent>(event), action);
                }
                else if (std::holds_alternative<GamepadButtonEvent>(event))
                {
                    consumed = DispatchGamepadButtonEvent(std::get<GamepadButtonEvent>(event), action);
                }
                else if (std::holds_alternative<GamepadAxisEvent>(event))
                {
                    consumed = DispatchGamepadAxisEvent(std::get<GamepadAxisEvent>(event), action);
                }

                if (consumed)
                {
                    break;
                }
            }

            if (consumed)
            {
                break;
            }
        }
    }
    m_event_queue.Clear();
    UpdateAxes();
}

void Rndr::InputSystem::UpdateAxes()
{
    for (auto& context : m_contexts)
    {
        for (InputAction& action : context->m_actions)
        {
            action.m_axis = 0.0f;
            for (InputAction::Binding& binding : action.m_bindings)
            {
                if (binding.type == InputAction::BindingType::GamepadAxis)
                {
                    binding.gamepad_axis.position = 0.0f;
                }
            }
        }
    }

    bool is_consumed[k_max_gamepads][k_gamepad_axis_count] = {};
    for (auto it = m_contexts.end() - 1; it >= m_contexts.begin(); --it)
    {
        InputContext& context = it->Get();
        if (!context.IsEnabled())
        {
            continue;
        }

        for (InputAction& action : context.m_actions)
        {
            const bool has_axis_callback =
                !!(action.m_callback_flags & InputAction::CallbackFlags::GamepadAxis) && action.m_gamepad_axis_callback;
            for (InputAction::Binding& binding : action.m_bindings)
            {
                if (binding.type != InputAction::BindingType::GamepadAxis)
                {
                    continue;
                }

                InputAction::GamepadAxisBinding& ga = binding.gamepad_axis;
                const u8 axis_index = static_cast<u8>(ga.axis);
                for (u8 gamepad_index = 0; gamepad_index < k_max_gamepads; ++gamepad_index)
                {
                    if (is_consumed[gamepad_index][axis_index] || !MatchesGamepadIndex(ga.gamepad_index, gamepad_index) ||
                        !HearsDevice(context, GetGamepadDevice(gamepad_index)))
                    {
                        continue;
                    }
                    const f32 value = ApplyDeadZone(m_raw_gamepad_axes[gamepad_index][axis_index], ResolveDeadZone(ga.dead_zone));
                    if (value == 0.0f)
                    {
                        continue;
                    }
                    if (value * value > action.m_axis * action.m_axis)
                    {
                        action.m_axis = value;
                    }
                    if (value * value > ga.position * ga.position)
                    {
                        ga.position = value;
                    }
                    is_consumed[gamepad_index][axis_index] = action.IsPolledOnly() || has_axis_callback;
                }
            }
        }
    }
}

void Rndr::InputSystem::UpdateTimers(f32 delta_seconds)
{
    // Walk contexts from top to bottom.
    for (auto it = m_contexts.end() - 1; it >= m_contexts.begin(); --it)
    {
        InputContext& context = it->Get();
        if (!context.IsEnabled())
        {
            continue;
        }

        for (InputAction& action : context.m_actions)
        {
            for (InputAction::Binding& binding : action.m_bindings)
            {

                if (binding.type == InputAction::BindingType::Hold)
                {
                    InputAction::HoldBinding& hold = binding.hold;
                    if (hold.is_held && !hold.has_fired)
                    {
                        hold.elapsed_seconds += delta_seconds;
                        if (hold.elapsed_seconds >= hold.duration_seconds)
                        {
                            hold.has_fired = true;
                            action.SetBindingDown(binding, true);
                            if (!!(action.m_callback_flags & InputAction::CallbackFlags::Button) && action.m_button_callback)
                            {
                                action.m_button_callback(Trigger::Pressed, false);
                            }
                        }
                    }
                }
                else if (binding.type == InputAction::BindingType::Combo)
                {
                    InputAction::ComboBinding& combo = binding.combo;
                    if (combo.current_step > 0 && combo.timeout_seconds > 0.0f)
                    {
                        combo.elapsed_since_last_step += delta_seconds;
                        if (combo.elapsed_since_last_step > combo.timeout_seconds)
                        {
                            // Combo timed out, reset.
                            combo.current_step = 0;
                            combo.elapsed_since_last_step = 0.0f;
                        }
                    }
                }
            }
        }
    }
}

// Per-event-type dispatch helpers /////////////////////////////////////////////////////////////////

bool Rndr::InputSystem::DispatchKeyEvent(const KeyEvent& event, InputAction& action)
{
    if (action.m_window != nullptr && action.m_window != event.window)
    {
        return false;
    }

    const bool is_new_press = event.trigger == Trigger::Pressed && !event.is_repeated;
    const auto consume = [&action, &event]() -> bool
    {
        if (action.IsPolledOnly())
        {
            return true;
        }
        bool is_called = false;
        if (!!(action.m_callback_flags & InputAction::CallbackFlags::Button) && action.m_button_callback)
        {
            action.m_button_callback(event.trigger, event.is_repeated);
            is_called = true;
        }
        if (!!(action.m_callback_flags & InputAction::CallbackFlags::Key) && action.m_key_callback)
        {
            action.m_key_callback(event.key, event.trigger, event.is_repeated);
            is_called = true;
        }
        return is_called;
    };

    for (InputAction::Binding& binding : action.m_bindings)
    {

        if (binding.type == InputAction::BindingType::Key)
        {
            const InputAction::KeyBinding& kb = binding.key;
            if (kb.key == event.key && kb.modifiers == (m_current_modifiers & kb.modifiers))
            {
                if (is_new_press)
                {
                    action.PressBinding(binding);
                }
                if ((action.IsPolledOnly() || kb.trigger == event.trigger) && consume())
                {
                    return true;
                }
            }
        }
        else if (binding.type == InputAction::BindingType::AnyKey)
        {
            if (is_new_press)
            {
                action.PressAnyKeyBinding(binding, event.key);
            }
            if (consume())
            {
                return true;
            }
        }
        else if (binding.type == InputAction::BindingType::Hold)
        {
            InputAction::HoldBinding& hold = binding.hold;
            if (hold.key == event.key && event.trigger == Trigger::Pressed && !hold.is_held)
            {
                hold.is_held = true;
                hold.elapsed_seconds = 0.0f;
                hold.has_fired = false;
            }
        }
        else if (binding.type == InputAction::BindingType::Combo)
        {
            InputAction::ComboBinding& combo = binding.combo;
            if (event.trigger == Trigger::Pressed && combo.keys.GetSize() > 0)
            {
                const i32 step = combo.current_step;
                if (*combo.keys[step] == event.key)
                {
                    combo.current_step++;
                    combo.elapsed_since_last_step = 0.0f;

                    if (combo.current_step >= static_cast<i32>(combo.keys.GetSize()))
                    {
                        // Combo completed.
                        combo.current_step = 0;
                        combo.elapsed_since_last_step = 0.0f;
                        action.PressBinding(binding);
                        if (action.IsPolledOnly())
                        {
                            return true;
                        }
                        if (!!(action.m_callback_flags & InputAction::CallbackFlags::Button) && action.m_button_callback)
                        {
                            action.m_button_callback(Trigger::Pressed, false);
                            return true;
                        }
                    }
                }
                else
                {
                    // Wrong key, reset combo.
                    combo.current_step = 0;
                    combo.elapsed_since_last_step = 0.0f;
                }
            }
        }
    }
    return false;
}

bool Rndr::InputSystem::DispatchMouseButtonEvent(const MouseButtonEvent& event, InputAction& action)
{
    if (action.m_window != nullptr && action.m_window != event.window)
    {
        return false;
    }

    for (InputAction::Binding& binding : action.m_bindings)
    {
        if (binding.type == InputAction::BindingType::MouseButton)
        {
            const InputAction::MouseButtonBinding& mb = binding.mouse_button;
            if (mb.button != event.button)
            {
                continue;
            }
            if (event.trigger == Trigger::Pressed)
            {
                action.PressBinding(binding);
            }
            if (action.IsPolledOnly())
            {
                return true;
            }
            if (mb.trigger == event.trigger)
            {
                if (!!(action.m_callback_flags & InputAction::CallbackFlags::MouseButton) && action.m_mouse_button_callback)
                {
                    action.m_mouse_button_callback(event.button, event.trigger, event.cursor_position);
                    return true;
                }
            }
        }
    }
    return false;
}

bool Rndr::InputSystem::DispatchMouseMoveEvent(MouseMoveEvent& event, InputAction& action)
{
    if (action.m_window != nullptr && action.m_window != event.window)
    {
        return false;
    }

    const bool is_delta = action.m_value_kind == InputValueKind::Delta;
    const bool has_callback = !!(action.m_callback_flags & InputAction::CallbackFlags::MousePosition) && action.m_mouse_position_callback;
    bool is_consumed = false;

    for (InputAction::Binding& binding : action.m_bindings)
    {
        if (binding.type != InputAction::BindingType::MouseAxis ||
            (binding.mouse_axis.axis != MouseAxis::X && binding.mouse_axis.axis != MouseAxis::Y))
        {
            continue;
        }
        const MouseAxis axis = binding.mouse_axis.axis;
        f32& delta = axis == MouseAxis::X ? event.delta_x : event.delta_y;
        if (delta == 0.0f)
        {
            continue;
        }
        if (is_delta)
        {
            binding.mouse_axis.movement += delta;
        }
        if (has_callback)
        {
            action.m_mouse_position_callback(axis, delta);
            is_consumed = true;
        }
        else if (is_delta && action.IsPolledOnly())
        {
            delta = 0.0f;
            is_consumed = event.delta_x == 0.0f && event.delta_y == 0.0f;
        }
    }
    return is_consumed;
}

bool Rndr::InputSystem::DispatchMouseWheelEvent(const MouseWheelEvent& event, InputAction& action)
{
    if (action.m_window != nullptr && action.m_window != event.window)
    {
        return false;
    }

    const bool is_delta = action.m_value_kind == InputValueKind::Delta;
    for (InputAction::Binding& binding : action.m_bindings)
    {
        if (binding.type == InputAction::BindingType::MouseAxis)
        {
            if (binding.mouse_axis.axis == MouseAxis::WheelY)
            {
                if (is_delta)
                {
                    binding.mouse_axis.movement += event.delta_wheel;
                }
                if (is_delta && action.IsPolledOnly())
                {
                    return true;
                }
                if (!!(action.m_callback_flags & InputAction::CallbackFlags::MouseWheel) && action.m_mouse_wheel_callback)
                {
                    action.m_mouse_wheel_callback(0.0f, event.delta_wheel);
                    return true;
                }
            }
        }
    }
    return false;
}

bool Rndr::InputSystem::DispatchCharacterEvent(const CharacterEvent& event, InputAction& action)
{
    if (action.m_window != nullptr && action.m_window != event.window)
    {
        return false;
    }

    for (const InputAction::Binding& binding : action.m_bindings)
    {
        if (binding.type == InputAction::BindingType::Text)
        {
            if (!!(action.m_callback_flags & InputAction::CallbackFlags::Text) && action.m_text_callback)
            {
                action.m_text_callback(event.character);
                return true;
            }
        }
    }
    return false;
}

bool Rndr::InputSystem::DispatchGamepadButtonEvent(const GamepadButtonEvent& event, InputAction& action)
{
    // No window check here. Gamepad events are not tied to a window, so an action with a window
    // filter still receives them.
    for (InputAction::Binding& binding : action.m_bindings)
    {
        if (binding.type == InputAction::BindingType::GamepadButton)
        {
            const InputAction::GamepadButtonBinding& gb = binding.gamepad_button;
            if (gb.button != event.button || !MatchesGamepadIndex(gb.gamepad_index, event.gamepad_index))
            {
                continue;
            }
            if (event.trigger == Trigger::Pressed)
            {
                action.PressGamepadButtonBinding(binding, event.gamepad_index);
            }
            if (action.IsPolledOnly())
            {
                return true;
            }
            if (gb.trigger == event.trigger)
            {
                if (!!(action.m_callback_flags & InputAction::CallbackFlags::GamepadButton) && action.m_gamepad_button_callback)
                {
                    action.m_gamepad_button_callback(event.button, event.trigger, event.gamepad_index);
                    return true;
                }
            }
        }
    }
    return false;
}

bool Rndr::InputSystem::DispatchGamepadAxisEvent(const GamepadAxisEvent& event, InputAction& action)
{
    if (event.gamepad_index >= k_max_gamepads)
    {
        return false;
    }

    for (InputAction::Binding& binding : action.m_bindings)
    {
        if (binding.type == InputAction::BindingType::GamepadAxis)
        {
            InputAction::GamepadAxisBinding& ga = binding.gamepad_axis;
            if (ga.axis != event.axis || !MatchesGamepadIndex(ga.gamepad_index, event.gamepad_index))
            {
                continue;
            }

            const f32 value = ApplyDeadZone(event.raw_value, ResolveDeadZone(ga.dead_zone));
            if (action.IsPolledOnly())
            {
                if (value != 0.0f)
                {
                    return true;
                }
                continue;
            }
            f32& last_dispatched_value = ga.last_dispatched_values[event.gamepad_index];
            if (value == 0.0f && last_dispatched_value == 0.0f)
            {
                // Inside the dead zone and already reported as centered. Leave the event unconsumed
                // so a lower context with a smaller dead zone still gets a chance at it.
                continue;
            }

            if (!!(action.m_callback_flags & InputAction::CallbackFlags::GamepadAxis) && action.m_gamepad_axis_callback)
            {
                // A value of 0 here is the one-shot "returned to center" report.
                last_dispatched_value = value;
                action.m_gamepad_axis_callback(event.axis, value, event.gamepad_index);
                return true;
            }
        }
    }
    return false;
}

// Conversion helpers /////////////////////////////////////////////////////////////////////////////

Rndr::f32 Rndr::InputSystem::ApplyDeadZone(f32 raw_value, f32 dead_zone)
{
    const f32 magnitude = raw_value < 0.0f ? -raw_value : raw_value;
    if (magnitude <= dead_zone)
    {
        return 0.0f;
    }
    if (dead_zone >= 1.0f)
    {
        // Degenerate dead zone, nothing left to rescale onto.
        return 0.0f;
    }

    // Rescale [dead_zone, 1] onto [0, 1] so the value ramps up from zero instead of stepping to the
    // dead zone edge the moment the stick crosses it.
    const f32 scaled = (magnitude - dead_zone) / (1.0f - dead_zone);
    return raw_value < 0.0f ? -scaled : scaled;
}

Rndr::f32 Rndr::InputSystem::ResolveDeadZone(f32 binding_dead_zone) const
{
    return binding_dead_zone < 0.0f ? m_default_dead_zone : binding_dead_zone;
}

Rndr::InputDevices Rndr::InputSystem::GetEventDevice(const InputEvent& event)
{
    if (const GamepadButtonEvent* button_event = std::get_if<GamepadButtonEvent>(&event))
    {
        return GetGamepadDevice(button_event->gamepad_index);
    }
    if (const GamepadAxisEvent* axis_event = std::get_if<GamepadAxisEvent>(&event))
    {
        return GetGamepadDevice(axis_event->gamepad_index);
    }
    return InputDevices::KeyboardMouse;
}

bool Rndr::InputSystem::HearsDevice(const InputContext& context, InputDevices device) const
{
    return context.m_user == k_any_input_user || !!(m_user_devices[context.m_user] & device);
}

bool Rndr::InputSystem::MatchesGamepadIndex(u8 binding_index, u8 event_index)
{
    return binding_index == k_any_gamepad || binding_index == event_index;
}

Rndr::Key Rndr::InputSystem::InputPrimitiveToKey(InputPrimitive primitive)
{
    return static_cast<Key>(static_cast<u16>(primitive));
}

Rndr::MouseButton Rndr::InputSystem::InputPrimitiveToMouseButton(InputPrimitive primitive)
{
    switch (primitive)
    {
        case InputPrimitive::Mouse_LeftButton:
            return MouseButton::Left;
        case InputPrimitive::Mouse_RightButton:
            return MouseButton::Right;
        case InputPrimitive::Mouse_MiddleButton:
            return MouseButton::Middle;
        case InputPrimitive::Mouse_XButton1:
            return MouseButton::X1;
        case InputPrimitive::Mouse_XButton2:
            return MouseButton::X2;
        default:
            RNDR_ASSERT(false, "Invalid mouse button primitive");
            return MouseButton::Left;
    }
}

bool Rndr::InputSystem::IsKeyboardPrimitive(InputPrimitive primitive)
{
    const auto value = static_cast<u16>(primitive);
    return value >= static_cast<u16>(InputPrimitive::Backspace) && value <= static_cast<u16>(InputPrimitive::Apostrophe);
}

bool Rndr::InputSystem::IsMouseButtonPrimitive(InputPrimitive primitive)
{
    return primitive == InputPrimitive::Mouse_LeftButton || primitive == InputPrimitive::Mouse_RightButton ||
           primitive == InputPrimitive::Mouse_MiddleButton || primitive == InputPrimitive::Mouse_XButton1 ||
           primitive == InputPrimitive::Mouse_XButton2;
}
