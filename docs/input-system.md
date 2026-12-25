# Input System

The input system handles keyboard, mouse, gamepad, and text input through a stack-based context model. It is defined in `include/rndr/input-system.hpp` and implemented in `src/input-system.cpp`, with the names of inputs in `src/input-source.cpp`.

## Core Concepts

### InputSystem

The central class that receives raw platform events via the `SystemMessageHandler` interface, queues them, and dispatches them to the context stack. It is owned by the application (no global singletons).

```cpp
Rndr::InputSystem input_system;

// Call once per frame to process hold timers, combo timeouts, and dispatch queued events.
input_system.ProcessSystemEvents(delta_seconds);
```

### InputContext

A named collection of input actions. Contexts are pushed and popped on the `InputSystem` stack. The topmost context gets the first chance to handle each event. If it consumes the event, lower contexts do not see it. If it does not handle the event, the event propagates downward.

```cpp
// A default context is always present.
Rndr::InputContext& default_ctx = input_system.GetCurrentContext();

// Push a new context for a specific game state.
Rndr::InputContext menu_context(Opal::StringUtf8("Menu"));
input_system.PushContext(menu_context);

// Pop when leaving that state.
input_system.PopContext();
```

Contexts can be enabled or disabled. A disabled context is skipped during dispatch.

```cpp
menu_context.SetEnabled(false);  // Temporarily bypass this context.
menu_context.SetEnabled(true);   // Re-enable it.
```

Contexts can be retrieved by name from the `InputSystem`. This reports `ErrorCode::InvalidArgument` if no
context with the given name exists; the snippets below unwrap with `.GetValue()` for brevity, real code
checks `HasValue()` first.

```cpp
Rndr::InputContext& ctx = input_system.GetContextByName(Opal::StringUtf8("Menu")).GetValue();
```

### InputAction

A named action that groups one or more input bindings and routes them to a callback. Actions are created through a fluent builder API returned by `InputContext::AddAction()`.

Action names must be unique within a context. Adding a duplicate name reports `ErrorCode::InvalidArgument`.

```cpp
context.AddAction("Jump").GetValue()
    .OnButton([](Rndr::Trigger trigger, bool is_repeat)
    {
        // Handle jump.
    })
    .Bind(Rndr::Key::Space, Rndr::Trigger::Pressed);
```

Actions can be removed by name:

```cpp
context.RemoveAction("Jump");
```

And queried:

```cpp
context.ContainsAction("Jump");          // Returns bool.
Rndr::InputAction* action = context.GetAction("Jump");  // Returns nullptr if not found.
```

## Binding Types

### Keyboard

Bind keyboard keys with a trigger (Pressed or Released). Multiple keys can be bound to the same action.

```cpp
context.AddAction("MoveForward").GetValue()
    .OnButton([](Rndr::Trigger trigger, bool is_repeat) { /* ... */ })
    .Bind(Rndr::Key::W, Rndr::Trigger::Pressed)
    .Bind(Rndr::Key::UpArrow, Rndr::Trigger::Pressed);
```

**Callback signature:** `void(Trigger trigger, bool is_repeat)`

### Which Key

`OnButton` does not say which of an action's keys fired. `OnKey` does: it is called for the same key bindings, with the key.

```cpp
context.AddAction("Move").GetValue()
    .OnKey([](Rndr::Key key, Rndr::Trigger trigger, bool is_repeat) { /* ... */ })
    .Bind(Rndr::Key::W, Rndr::Trigger::Pressed)
    .Bind(Rndr::Key::S, Rndr::Trigger::Pressed);
```

**Callback signature:** `void(Key key, Trigger trigger, bool is_repeat)`

An action can set both `OnButton` and `OnKey`; a key binding that matches calls both. Hold and combo bindings call
`OnButton` only.

### Any Key

`BindAnyKey()` matches every keyboard key, pressed and released, whatever modifiers are held. With `OnKey` it turns the
events of the keyboard into a state the caller keeps, one action for the whole keyboard:

```cpp
context.AddAction("Keys").GetValue()
    .OnKey([&](Rndr::Key key, Rndr::Trigger trigger, bool is_repeat)
    {
        if (!is_repeat)
        {
            is_down[static_cast<Rndr::u16>(key)] = trigger == Rndr::Trigger::Pressed;
        }
    })
    .BindAnyKey();
```

- A modifier key is reported as a key of its own (`LeftShift`, `RightCtrl`).
- Auto-repeat presses arrive with `is_repeat` set.
- Mouse buttons and characters are not keys: bind those as below.
- It consumes every key it reports, as any binding does, so contexts below it see no key while it is enabled.
- With `OnButton` in place of `OnKey` it is "press any key": the callback gets the trigger and not the key.
- A context that is disabled, or below one that consumes, gets nothing, a release included. A caller that keeps
  key state of its own clears it when it disables the context, or a key held across the change stays down. The state an
  action keeps itself has no such gap: see [Polled State](#polled-state).

### Modifier Keys

Modifiers (Ctrl, Shift, Alt) are specified as flags on the binding. The system tracks modifier state automatically from key press/release events. Both left and right variants (e.g., `LeftCtrl`, `RightCtrl`) set the same modifier flag.

```cpp
// Single modifier.
context.AddAction("SelectAll").GetValue()
    .OnButton(callback)
    .Bind(Rndr::Key::A, Rndr::Trigger::Pressed, Rndr::Modifiers::Ctrl);

// Combined modifiers.
context.AddAction("SaveAs").GetValue()
    .OnButton(callback)
    .Bind(Rndr::Key::S, Rndr::Trigger::Pressed, Rndr::Modifiers::Ctrl | Rndr::Modifiers::Shift);
```

A binding with `Modifiers::None` (the default) matches regardless of which modifiers are held.

### Mouse Buttons

Bind mouse button press/release events. The callback receives the button, trigger, and cursor position.

```cpp
context.AddAction("Shoot").GetValue()
    .OnMouseButton([](Rndr::MouseButton button, Rndr::Trigger trigger, const Rndr::Vector2i& cursor_pos)
    {
        // Handle click.
    })
    .Bind(Rndr::MouseButton::Left, Rndr::Trigger::Pressed);
```

Available buttons: `Left`, `Right`, `Middle`, `X1`, `X2`.

Double-click events are treated as press events.

**Callback signature:** `void(MouseButton button, Trigger trigger, const Vector2i& cursor_position)`

### Mouse Movement

Bind mouse axis movement. Each axis is dispatched individually. Zero-delta axes are not dispatched. Events are not coalesced; each raw mouse move is delivered separately.

```cpp
context.AddAction("Look").GetValue()
    .OnMousePosition([](Rndr::MouseAxis axis, Rndr::f32 delta)
    {
        if (axis == Rndr::MouseAxis::X) { /* horizontal */ }
        else if (axis == Rndr::MouseAxis::Y) { /* vertical */ }
    })
    .Bind(Rndr::MouseAxis::X)
    .Bind(Rndr::MouseAxis::Y);
```

**Callback signature:** `void(MouseAxis axis, f32 delta)`

### Mouse Wheel

Bind mouse wheel scrolling.

```cpp
context.AddAction("Zoom").GetValue()
    .OnMouseWheel([](Rndr::f32 delta_x, Rndr::f32 delta_y)
    {
        // delta_y is the vertical scroll amount.
    })
    .Bind(Rndr::MouseAxis::WheelY);
```

**Callback signature:** `void(f32 delta_x, f32 delta_y)`

### Text Input

Bind character/text input events. These are separate from key press events (pressing `A` generates both a key event and a character event; they are dispatched to different binding types).

```cpp
context.AddAction("ChatInput").GetValue()
    .OnText([](Rndr::uchar32 character)
    {
        // Handle typed character (supports Unicode).
    })
    .BindText();
```

**Callback signature:** `void(uchar32 character)`

### Hold

A hold binding fires a single callback after a key has been held down for a specified duration. It does not auto-repeat. Releasing the key before the duration cancels the hold. Re-pressing restarts the timer.

```cpp
context.AddAction("Interact").GetValue()
    .OnButton(callback)
    .BindHold(Rndr::Key::E, 0.5f);  // Fires after 0.5 seconds.
```

Hold timers are updated in `ProcessSystemEvents(delta_seconds)`, so this method must be called every frame.

### Sequential Combos

A sequence of keys that must be pressed in order within a timeout window between each step. The timer resets after each successful step.

```cpp
Rndr::Key keys[] = {Rndr::Key::UpArrow, Rndr::Key::UpArrow, Rndr::Key::DownArrow};
context.AddAction("SecretCode").GetValue()
    .OnButton(callback)
    .BindCombo(keys, 0.3f);  // 0.3s max between each key.
```

- Pressing the wrong key resets the combo.
- Only press events advance the combo (releases are ignored).
- After completion, the combo resets and can be triggered again.
- Combo timeouts are updated in `ProcessSystemEvents(delta_seconds)`.

### Simultaneous Combos

A combo with `timeout_seconds == 0`. Currently uses the same sequential matching logic as sequential combos but without a timeout, meaning keys must be pressed in the declared order. True order-independent simultaneous detection is not yet implemented.

```cpp
Rndr::Key keys[] = {Rndr::Key::A, Rndr::Key::B};
context.AddAction("SpecialMove").GetValue()
    .OnButton(callback)
    .BindCombo(keys, 0.0f);  // No timeout.
```

### Gamepad

Up to four gamepads (`Rndr::k_max_gamepads`) are polled through XInput. Polling happens inside
`Application::ProcessSystemEvents()`, so nothing extra needs to be called from the frame loop.

```cpp
// Gamepad button.
context.AddAction("Jump").GetValue()
    .OnGamepadButton([](Rndr::GamepadButton button, Rndr::Trigger trigger, Rndr::u8 gamepad_index)
    {
        // Handle jump.
    })
    .Bind(Rndr::GamepadButton::A, Rndr::Trigger::Pressed);

// Gamepad axis.
context.AddAction("MoveX").GetValue()
    .OnGamepadAxis([](Rndr::GamepadAxis axis, Rndr::f32 value, Rndr::u8 gamepad_index)
    {
        // value is dead-zone corrected and in [-1, 1].
    })
    .Bind(Rndr::GamepadAxis::LeftStickX, /*dead_zone=*/ 0.15f);
```

**Callback signatures:**
`void(GamepadButton button, Trigger trigger, u8 gamepad_index)` and
`void(GamepadAxis axis, f32 value, u8 gamepad_index)`

Buttons: `A`, `B`, `X`, `Y`, `LeftBumper`, `RightBumper`, `Back`, `Start`, `LeftThumb`, `RightThumb`,
`DPadUp`, `DPadDown`, `DPadLeft`, `DPadRight`, `LeftTrigger`, `RightTrigger`.

Axes: `LeftStickX`, `LeftStickY`, `RightStickX`, `RightStickY`, `LeftTrigger`, `RightTrigger`. Sticks
report `[-1, 1]` with up and right positive. Triggers report `[0, 1]`.

The triggers appear in both lists. They are analog, so they always report an axis value, and they also
report button press/release as the analog value crosses the platform's trigger threshold. Binding one
as a button and as an axis at the same time is fine; both fire.

#### Gamepad Index

Every binding carries a gamepad index. The default is `Rndr::k_any_gamepad`, which matches events from
every pad — a single-player game keeps working no matter which slot the pad connects on. Pass an
explicit index for local multiplayer.

```cpp
context.AddAction("PlayerTwoJump").GetValue()
    .OnGamepadButton(callback)
    .Bind(Rndr::GamepadButton::A, Rndr::Trigger::Pressed, /*gamepad_index=*/ 1);

context.AddAction("PlayerTwoMove").GetValue()
    .OnGamepadAxis(callback)
    .Bind(Rndr::GamepadAxis::LeftStickX, /*dead_zone=*/ -1.0f, /*gamepad_index=*/ 1);
```

Gamepad events carry no window, so the `ForWindow()` filter does not apply to them. An action with a
window filter still receives gamepad events.

#### Connection Changes

Connected slots are sampled every `ProcessSystemEvents()`. Empty slots are far more expensive to
sample, so they are only retried once a second — expect up to a second of delay before a pad plugged
in mid-session starts reporting.

```cpp
app->on_gamepad_connection_change.Bind([](Rndr::u8 gamepad_index, bool is_connected) { /* ... */ });

bool connected = app->IsGamepadConnected(0);
```

A pad that disconnects while inputs are active reports a release for every button still held and a
zero for every axis still deflected, so nothing stays stuck on.

## Multiple Callback Types Per Action

An action can have callbacks of different types set simultaneously. The correct callback is invoked based on the event type.

```cpp
context.AddAction("Interact").GetValue()
    .OnButton([](Rndr::Trigger trigger, bool is_repeat)
    {
        // Fires on keyboard E press.
    })
    .OnMouseButton([](Rndr::MouseButton button, Rndr::Trigger trigger, const Rndr::Vector2i& pos)
    {
        // Fires on left mouse click.
    })
    .Bind(Rndr::Key::E, Rndr::Trigger::Pressed)
    .Bind(Rndr::MouseButton::Left, Rndr::Trigger::Pressed);
```

## Polled State

An action also keeps the state of what it is bound to, for code that asks once a frame instead of being called. It needs
no callback:

```cpp
context.AddAction("Jump").GetValue()
    .Bind(Rndr::Key::Space, Rndr::Trigger::Pressed)
    .Bind(Rndr::GamepadButton::A, Rndr::Trigger::Pressed);

input_system.ProcessSystemEvents(delta_seconds);

const Rndr::InputAction* jump = context.GetAction("Jump");
if (jump->WasPressed()) { /* ... */ }
```

| Method | True |
|---|---|
| `IsDown()` | while any input the action is bound to is held |
| `WasPressed()` | when the action went down in the last `ProcessSystemEvents()` |
| `WasReleased()` | when the action went up in the last `ProcessSystemEvents()` |

`GetValue()` gives one number for all the inputs of the action, whatever the devices; see [Values](#values). `GetAxis()` gives
the position of the sticks and triggers alone; see [Axes](#axes).

The state changes in `ProcessSystemEvents()`, before the callbacks of the same event, and each edge lasts until the next
call. A tap shorter than a frame reports both edges, with `IsDown()` false.

`GetAction()` returns a pointer into the context, good until an action is added to it or removed.

What each binding gives:

| Binding | Down |
|---|---|
| Key, mouse button | while it is held. The trigger chooses when callbacks are called, not when the action is down |
| Key with modifiers | from a press with the modifiers held until the key is released, whatever the modifiers do then |
| Gamepad button | while it is held on any pad the binding matches |
| Any key | while at least one key is held |
| Hold | from the moment its duration has passed until the key is released |
| Combo | from its last key's press until that key is released |
| Gamepad axis | never: it has a position instead, from `GetAxis()`. A trigger can be bound as a button too |
| Mouse axis, wheel | never: they have a movement instead, from `GetValue()` of a delta action |
| Text | never: it is for callbacks only |

An action bound to several inputs goes down with the first and up with the last. An auto-repeat press never takes an
action down, though it starts a hold whose key was already held when the action first saw it.

### Values

`GetValue()` hides the device: the code that reads an action does not know whether a key, a stick or the mouse moved it. Each
input is bound with `BindValue()` and a scale. An action has one of two kinds of value, chosen when it is added:

| `Rndr::InputValueKind` | `GetValue()` is | A key, a button, a stick or a trigger gives | Mouse movement and the wheel give |
|---|---|---|---|
| `Held` (the default) | how far the action is pushed, in `[-1, 1]` | its scale, times the position of a stick | nothing: they are refused |
| `Delta` | how much it moved in the last `ProcessSystemEvents()` | the same, times `delta_seconds` | the distance moved, times the scale |

```cpp
context.AddAction("MoveForward").GetValue()
    .BindValue(Rndr::Key::W, 1.0f)
    .BindValue(Rndr::Key::S, -1.0f)
    .BindValue(Rndr::GamepadAxis::LeftStickY);
context.AddAction("Turn", Rndr::InputValueKind::Delta).GetValue()
    .BindValue(Rndr::MouseAxis::X, 0.1f)
    .BindValue(Rndr::GamepadAxis::RightStickX, 180.0f);

input_system.ProcessSystemEvents(delta_seconds);

position += forward * context.GetAction("MoveForward")->GetValue() * speed * delta_seconds;
yaw += context.GetAction("Turn")->GetValue();
```

- The scales of a delta action turn its inputs into one unit, here degrees: 0.1 for each unit the mouse moves, 180 in a second
  for a stick at its edge.
- **A held value is multiplied by the frame's time by its reader, a delta never.** The mouse already gives a distance, so time
  would make a turn depend on the frame rate. That is why a held action refuses the mouse, with an error in the log.
- **The inputs add up**, so `W` and `S` together are 0. A held value is then limited to `[-1, 1]`; a delta has no limit.
- An input bound with `Bind()` counts with a scale of 1, so a jump reads 1 while its key is held. A key tapped within one
  frame reads 0: `WasPressed()` sees it.
- Of several pads that one binding matches, the one furthest from its center counts, as for `GetAxis()`.
- Two actions for the two directions of a movement, such as `MoveForward` and `MoveRight`, give a vector longer than 1 on the
  diagonal of a keyboard. The reader limits its length.
- `BindValue(GamepadAxis, ...)` takes the scale first and then the dead zone. `Bind(GamepadAxis, ...)` takes the dead zone.

### Names of Inputs

Every input has a name, for a file of bindings or a screen that shows them:

```cpp
const Opal::Optional<Rndr::InputSource> source = Rndr::FindInputSource("Keyboard.W");
if (source.HasValue())
{
    context.AddAction("MoveForward").GetValue().BindValue(source.GetValue(), 1.0f);
}
const Opal::StringViewUtf8 name = Rndr::GetInputSourceName(Rndr::GamepadAxis::LeftStickY);
```

An `InputSource` is any one of `Key`, `MouseButton`, `MouseAxis`, `GamepadButton` and `GamepadAxis`. Its name is `Keyboard.`,
`Mouse.` or `Gamepad.` and the enumerator, upper and lower case as it is: `Keyboard.Digit_1`, `Mouse.Left`, `Mouse.X`,
`Gamepad.A`. A trigger is an axis under its own name, `Gamepad.LeftTrigger`, and a button as `Gamepad.LeftTriggerButton`. The
horizontal wheel has no name, since it cannot be bound.

### Axes

```cpp
context.AddAction("MoveX").GetValue().Bind(Rndr::GamepadAxis::LeftStickX);

input_system.ProcessSystemEvents(delta_seconds);

position.x += context.GetAction("MoveX")->GetAxis() * speed * delta_seconds;
```

`GetAxis()` is in `[-1, 1]` for a stick and `[0, 1]` for a trigger, with the binding's dead zone applied, and 0 for an
action with no gamepad axis. It keeps its value until the stick moves. Of several axes, or several pads the binding
matches, the one furthest from its center counts, so a second pad lying idle does not disturb the first.

Keys and buttons do not move it, and scales do not change it. An action that takes both is read with
[`GetValue()`](#values).

### What It Consumes

An action with no callback at all is polled only. It consumes presses and releases of the inputs it is bound to, so a menu
context of polled actions hides them from the contexts below, and of two polled actions on one key in a context, only the
first added goes down. An action with a callback consumes as it always did, when a callback is called.

A polled delta action consumes the mouse axes it is bound to, each on its own: with `Turn` on `X` and `LookUp` on `Y`, both
get their part of one movement, and a context that takes only `X` leaves `Y` to the ones below. A callback consumes the whole
movement, as it always did. A polled held action consumes no mouse movement.

An axis is consumed while it is outside the dead zone of the action that takes it, and `GetAxis()` is then 0 in every action
after it. Inside that dead zone it goes on to the contexts below, so a callback there still hears that the stick came back
to its center.

### Releases

An action never misses the end of what it holds:

- A release reaches every action that holds the input, also when a context above consumes the event.
- Disabling a context releases its actions. `IsDown()` and `WasPressed()` are false at once, and `WasReleased()` is true
  after the next `ProcessSystemEvents()`. A hold in progress is cancelled. An input still held when the context is enabled
  again counts from its next press.
- An axis is the exception: `GetAxis()` is 0 as soon as the context is disabled, and has the stick's position again after
  the first `ProcessSystemEvents()` with the context enabled, whether the stick has moved or not. `GetValue()` follows the
  inputs it is made of, and what the mouse moved is gone at once.
- `PopContext()` clears the state of the context's actions, with no `WasReleased()`. The context has to be alive then.
- A window that loses the focus releases keys and mouse buttons, through `SystemMessageHandler::OnWindowFocusLost()`, and
  clears the modifiers, since the system reports none of their releases to it. Callbacks bound to `Released` are not
  called for it. Gamepads belong to no window and keep their state. On the web the held keys are reported as released
  instead, callbacks included.

## Users and Devices

A game with several players at one machine gives each a **user**, an index below `Rndr::k_max_input_users` (8). A user has a
set of devices, and a context can belong to a user. It then hears only that user's devices, so every player's context has
the same actions with the same bindings, and none of them names a gamepad:

```cpp
input_system.SetUserDevices(0, Rndr::InputDevices::KeyboardMouse | Rndr::InputDevices::Gamepad0);
input_system.SetUserDevices(1, Rndr::InputDevices::KeyboardMouse | Rndr::InputDevices::Gamepad1);

player_one.SetUser(0);
player_two.SetUser(1);
```

| | Hears |
|---|---|
| A context with no user, `Rndr::k_any_input_user` (the default) | every device, also one that no user has |
| A context of user 0 | every device, until `SetUserDevices(0, ...)` says otherwise |
| A context of any other user | nothing, until the user is given a device |

So a game for one player sets nothing. A user may have several contexts, such as one for play and one for a menu, and they
all follow a change of its devices.

**Two users can have the same device.** Two players at one keyboard both have `KeyboardMouse` and bind different keys. The
stack still decides who gets an event both want: the context above takes it, whichever user it belongs to. On a device the
users do not share, a menu of one player hides nothing from the others.

**Changing the devices** releases what the devices taken away hold, as disabling a context does (see
[Releases](#releases)): `IsDown()` is false at once, `WasReleased()` is true after the next `ProcessSystemEvents()`, and no
callback is called. An action another of the user's devices still holds stays down. A button already held on a device the
user is given counts from its next press, and a stick at once. `InputContext::SetUser()` with another user releases every
action of the context.

Joining takes a context with no user, which hears a gamepad nobody has yet:

```cpp
join_context.AddAction("Join").GetValue()
    .OnGamepadButton([&](Rndr::GamepadButton, Rndr::Trigger, Rndr::u8 gamepad_index)
    {
        input_system.SetUserDevices(1, Rndr::GetGamepadDevice(gamepad_index));
    })
    .Bind(Rndr::GamepadButton::Start, Rndr::Trigger::Pressed);
```

`SetUser()` and `SetUserDevices()` return false for a user that does not exist, and change nothing.

A device is what the platform tells apart: a gamepad by its slot, and the keyboard and mouse together. See
[Limitations](#limitations).

## Window Filter

Actions can optionally be scoped to a specific window. This is useful for multi-window applications or editor tools where different windows should handle different inputs.

```cpp
context.AddAction("EditorClick").GetValue()
    .OnMouseButton(callback)
    .Bind(Rndr::MouseButton::Left, Rndr::Trigger::Pressed)
    .ForWindow(editor_window);  // Only fires for events from this window.
```

An action with no window filter (the default) fires for events from any window. Gamepad events carry
no window, so the filter never applies to them.

## Dead Zones

The `InputSystem` has a default dead zone (0.2) for analog inputs. Individual gamepad axis bindings can override it with a per-binding value. A dead zone of `-1.0` means "use the system default".

```cpp
input_system.SetDefaultDeadZone(0.15f);

// Per-binding override.
context.AddAction("MoveX").GetValue()
    .OnGamepadAxis(callback)
    .Bind(Rndr::GamepadAxis::LeftStickX, /*dead_zone=*/ 0.1f);
```

A raw value inside the dead zone dispatches nothing. Outside it, the remaining range is rescaled back
onto `[0, 1]`, so the value ramps up continuously from zero rather than jumping to the dead zone edge:

    value = sign(raw) * (|raw| - dead_zone) / (1 - dead_zone)

With a dead zone of 0.2, a raw 0.6 reports 0.5 and a raw 1.0 still reports 1.0.

Returning to center is reported once. When an axis moves from outside the dead zone to inside it, the
binding fires a single callback with a value of 0 and then stays quiet until the axis leaves the dead
zone again. Without that, a released stick would leave whatever it was driving stuck at the last
non-zero value. A binding for any gamepad does this for each gamepad on its own.

## Event Flow

0. Gamepads have no event queue of their own, so `Application::ProcessSystemEvents()` samples every
   XInput slot and reports whatever changed since the previous sample.
1. Platform events arrive through `SystemMessageHandler` callbacks (`OnButtonDown`, `OnMouseMove`, etc.).
2. The `InputSystem` translates them from the legacy `InputPrimitive` enum to the new typed enums (`Key`, `MouseButton`, etc.) and queues them.
3. Modifier key state (Ctrl, Shift, Alt) is tracked on press/release.
4. `ProcessSystemEvents(delta_seconds)` dispatches all queued events and updates time-dependent state:
   - The edges of every action, `WasPressed()` and `WasReleased()`, and what the mouse moved are cleared.
   - A release first ends the polled state of every action that holds the input, in every context.
   - Events are dispatched to contexts top-to-bottom, past those whose user does not have the device. The first context that
     handles an event consumes it.
   - Within a context, actions are checked in order. The first matching action consumes the event.
   - `GetAxis()` of every action is set from the last position of each stick and trigger, before the callbacks of an axis
     event and again once all events are dispatched.
   - Hold timers are advanced by `delta_seconds`. If a hold reaches its threshold, its callback fires.
   - Combo timeouts are checked. If a combo step times out, the combo resets.

## Limitations

- **A mouse button released outside the window** is not reported on Windows, where the window does not capture the mouse.
  An action stays down until the button is pressed again in the window, which counts as a new press, or until the window
  loses the focus.
- **Android** does not report `OnWindowFocusLost()`, and the web does not release mouse buttons when the page loses the
  focus.
- **Simultaneous combos are order-dependent.** `BindCombo` with `timeout == 0` requires keys in the declared order.
- **Horizontal mouse wheel (`WheelX`)** is defined in the `MouseAxis` enum but there is no corresponding `SystemMessageHandler` event, so it cannot be bound.
- **Two keyboards, or two mice, are one device.** Their events do not say which one they come from, so two users can share a
  keyboard but not have one each.
- **A gamepad is its slot.** One that is plugged in again may get another slot, and a user keeps the slot, not the gamepad.
  The application's `on_gamepad_connection_change` is where a game gives the user its gamepad back.
- **Gamepad rumble** is not implemented. Only input is wired up, there is no `XInputSetState` path.
- **A gamepad plugged in mid-session** takes up to a second to be noticed, because empty XInput slots are
  expensive to sample and are therefore only retried once a second.
- **Rebinding/serialization** is not implemented. The API is designed to support it in the future (actions and inputs are named, bindings are data-describable).
- **Not thread-safe.** All input system operations must happen on the same thread.