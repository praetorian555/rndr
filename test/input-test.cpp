#include <catch2/catch2.hpp>


#include "rndr/input-system.hpp"

static const auto& g_fake_window = *reinterpret_cast<const Rndr::GenericWindow*>(1);
static const auto& g_fake_window2 = *reinterpret_cast<const Rndr::GenericWindow*>(2);

TEST_CASE("Input system keyboard binding", "[input]")
{
    Rndr::InputSystem input_system;
    Rndr::InputContext& context = input_system.GetCurrentContext();

    bool callback_fired = false;
    Rndr::Trigger received_trigger = Rndr::Trigger::Released;

    context.AddAction("Jump").GetValue()
        .OnButton([&](Rndr::Trigger trigger, bool /*is_repeat*/)
        {
            callback_fired = true;
            received_trigger = trigger;
        })
        .Bind(Rndr::Key::Space, Rndr::Trigger::Pressed);

    SECTION("Pressing bound key triggers callback")
    {
        input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::Space, false);
        input_system.ProcessSystemEvents(0.0f);

        REQUIRE(callback_fired);
        REQUIRE(received_trigger == Rndr::Trigger::Pressed);
    }

    SECTION("Pressing unbound key does not trigger callback")
    {
        input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::Return, false);
        input_system.ProcessSystemEvents(0.0f);

        REQUIRE_FALSE(callback_fired);
    }

    SECTION("Release trigger does not fire on press event")
    {
        context.RemoveAction("Jump");

        context.AddAction("JumpRelease").GetValue()
            .OnButton([&](Rndr::Trigger trigger, bool /*is_repeat*/)
            {
                callback_fired = true;
                received_trigger = trigger;
            })
            .Bind(Rndr::Key::Space, Rndr::Trigger::Released);

        input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::Space, false);
        input_system.ProcessSystemEvents(0.0f);

        REQUIRE_FALSE(callback_fired);
    }

    SECTION("Release event triggers release binding")
    {
        context.RemoveAction("Jump");

        context.AddAction("JumpRelease").GetValue()
            .OnButton([&](Rndr::Trigger trigger, bool /*is_repeat*/)
            {
                callback_fired = true;
                received_trigger = trigger;
            })
            .Bind(Rndr::Key::Space, Rndr::Trigger::Released);

        input_system.OnButtonUp(g_fake_window, Rndr::InputPrimitive::Space, false);
        input_system.ProcessSystemEvents(0.0f);

        REQUIRE(callback_fired);
        REQUIRE(received_trigger == Rndr::Trigger::Released);
    }
}

TEST_CASE("Multiple keys bound to same action", "[input]")
{
    Rndr::InputSystem input_system;
    Rndr::InputContext& context = input_system.GetCurrentContext();

    int callback_count = 0;

    context.AddAction("MoveForward").GetValue()
        .OnButton([&](Rndr::Trigger /*trigger*/, bool /*is_repeat*/)
        {
            callback_count++;
        })
        .Bind(Rndr::Key::W, Rndr::Trigger::Pressed)
        .Bind(Rndr::Key::UpArrow, Rndr::Trigger::Pressed);

    SECTION("First key triggers callback")
    {
        input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::W, false);
        input_system.ProcessSystemEvents(0.0f);

        REQUIRE(callback_count == 1);
    }

    SECTION("Second key also triggers callback")
    {
        input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::UpArrow, false);
        input_system.ProcessSystemEvents(0.0f);

        REQUIRE(callback_count == 1);
    }

    SECTION("Both keys in same frame each trigger callback")
    {
        input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::W, false);
        input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::UpArrow, false);
        input_system.ProcessSystemEvents(0.0f);

        REQUIRE(callback_count == 2);
    }
}

TEST_CASE("Repeated key events pass is_repeat flag", "[input]")
{
    Rndr::InputSystem input_system;
    Rndr::InputContext& context = input_system.GetCurrentContext();

    bool received_is_repeat = false;

    context.AddAction("Jump").GetValue()
        .OnButton([&](Rndr::Trigger /*trigger*/, bool is_repeat)
        {
            received_is_repeat = is_repeat;
        })
        .Bind(Rndr::Key::Space, Rndr::Trigger::Pressed);

    SECTION("Non-repeated key has is_repeat false")
    {
        input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::Space, false);
        input_system.ProcessSystemEvents(0.0f);

        REQUIRE_FALSE(received_is_repeat);
    }

    SECTION("Repeated key has is_repeat true")
    {
        input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::Space, true);
        input_system.ProcessSystemEvents(0.0f);

        REQUIRE(received_is_repeat);
    }
}

TEST_CASE("Same key with different triggers on separate actions", "[input]")
{
    Rndr::InputSystem input_system;
    Rndr::InputContext& context = input_system.GetCurrentContext();

    bool press_fired = false;
    bool release_fired = false;

    context.AddAction("JumpPress").GetValue()
        .OnButton([&](Rndr::Trigger /*trigger*/, bool /*is_repeat*/)
        {
            press_fired = true;
        })
        .Bind(Rndr::Key::Space, Rndr::Trigger::Pressed);

    context.AddAction("JumpRelease").GetValue()
        .OnButton([&](Rndr::Trigger /*trigger*/, bool /*is_repeat*/)
        {
            release_fired = true;
        })
        .Bind(Rndr::Key::Space, Rndr::Trigger::Released);

    SECTION("Press event only fires press action")
    {
        input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::Space, false);
        input_system.ProcessSystemEvents(0.0f);

        REQUIRE(press_fired);
        REQUIRE_FALSE(release_fired);
    }

    SECTION("Release event only fires release action")
    {
        input_system.OnButtonUp(g_fake_window, Rndr::InputPrimitive::Space, false);
        input_system.ProcessSystemEvents(0.0f);

        REQUIRE_FALSE(press_fired);
        REQUIRE(release_fired);
    }
}

TEST_CASE("Modifier key: Ctrl+Key binding", "[input]")
{
    Rndr::InputSystem input_system;
    Rndr::InputContext& context = input_system.GetCurrentContext();

    bool callback_fired = false;

    context.AddAction("SelectAll").GetValue()
        .OnButton([&](Rndr::Trigger /*trigger*/, bool /*is_repeat*/)
        {
            callback_fired = true;
        })
        .Bind(Rndr::Key::A, Rndr::Trigger::Pressed, Rndr::Modifiers::Ctrl);

    SECTION("Ctrl+A triggers callback")
    {
        input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::LeftCtrl, false);
        input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::A, false);
        input_system.ProcessSystemEvents(0.0f);

        REQUIRE(callback_fired);
    }

    SECTION("A without Ctrl does not trigger callback")
    {
        input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::A, false);
        input_system.ProcessSystemEvents(0.0f);

        REQUIRE_FALSE(callback_fired);
    }

    SECTION("RightCtrl+A also triggers callback")
    {
        input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::RightCtrl, false);
        input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::A, false);
        input_system.ProcessSystemEvents(0.0f);

        REQUIRE(callback_fired);
    }

    SECTION("Generic Control primitive also sets Ctrl modifier")
    {
        input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::Control, false);
        input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::A, false);
        input_system.ProcessSystemEvents(0.0f);

        REQUIRE(callback_fired);
    }
}

TEST_CASE("Modifier key: Shift+Key binding", "[input]")
{
    Rndr::InputSystem input_system;
    Rndr::InputContext& context = input_system.GetCurrentContext();

    bool callback_fired = false;

    context.AddAction("ShiftAction").GetValue()
        .OnButton([&](Rndr::Trigger /*trigger*/, bool /*is_repeat*/)
        {
            callback_fired = true;
        })
        .Bind(Rndr::Key::A, Rndr::Trigger::Pressed, Rndr::Modifiers::Shift);

    SECTION("Shift+A triggers callback")
    {
        input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::LeftShift, false);
        input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::A, false);
        input_system.ProcessSystemEvents(0.0f);

        REQUIRE(callback_fired);
    }

    SECTION("A without Shift does not trigger callback")
    {
        input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::A, false);
        input_system.ProcessSystemEvents(0.0f);

        REQUIRE_FALSE(callback_fired);
    }

    SECTION("RightShift+A also triggers callback")
    {
        input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::RightShift, false);
        input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::A, false);
        input_system.ProcessSystemEvents(0.0f);

        REQUIRE(callback_fired);
    }
}

TEST_CASE("Modifier key: Alt+Key binding", "[input]")
{
    Rndr::InputSystem input_system;
    Rndr::InputContext& context = input_system.GetCurrentContext();

    bool callback_fired = false;

    context.AddAction("AltAction").GetValue()
        .OnButton([&](Rndr::Trigger /*trigger*/, bool /*is_repeat*/)
        {
            callback_fired = true;
        })
        .Bind(Rndr::Key::A, Rndr::Trigger::Pressed, Rndr::Modifiers::Alt);

    SECTION("Alt+A triggers callback")
    {
        input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::LeftAlt, false);
        input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::A, false);
        input_system.ProcessSystemEvents(0.0f);

        REQUIRE(callback_fired);
    }

    SECTION("A without Alt does not trigger callback")
    {
        input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::A, false);
        input_system.ProcessSystemEvents(0.0f);

        REQUIRE_FALSE(callback_fired);
    }

    SECTION("RightAlt+A also triggers callback")
    {
        input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::RightAlt, false);
        input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::A, false);
        input_system.ProcessSystemEvents(0.0f);

        REQUIRE(callback_fired);
    }
}

TEST_CASE("Combined modifiers: Ctrl+Shift+Key", "[input]")
{
    Rndr::InputSystem input_system;
    Rndr::InputContext& context = input_system.GetCurrentContext();

    bool callback_fired = false;

    context.AddAction("CtrlShiftA").GetValue()
        .OnButton([&](Rndr::Trigger /*trigger*/, bool /*is_repeat*/)
        {
            callback_fired = true;
        })
        .Bind(Rndr::Key::A, Rndr::Trigger::Pressed, Rndr::Modifiers::Ctrl | Rndr::Modifiers::Shift);

    SECTION("Ctrl+Shift+A triggers callback")
    {
        input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::LeftCtrl, false);
        input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::LeftShift, false);
        input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::A, false);
        input_system.ProcessSystemEvents(0.0f);

        REQUIRE(callback_fired);
    }

    SECTION("Only Ctrl+A does not trigger Ctrl+Shift+A binding")
    {
        input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::LeftCtrl, false);
        input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::A, false);
        input_system.ProcessSystemEvents(0.0f);

        REQUIRE_FALSE(callback_fired);
    }

    SECTION("Only Shift+A does not trigger Ctrl+Shift+A binding")
    {
        input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::LeftShift, false);
        input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::A, false);
        input_system.ProcessSystemEvents(0.0f);

        REQUIRE_FALSE(callback_fired);
    }

    SECTION("A alone does not trigger Ctrl+Shift+A binding")
    {
        input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::A, false);
        input_system.ProcessSystemEvents(0.0f);

        REQUIRE_FALSE(callback_fired);
    }
}

TEST_CASE("No-modifier binding fires regardless of held modifiers", "[input]")
{
    Rndr::InputSystem input_system;
    Rndr::InputContext& context = input_system.GetCurrentContext();

    bool callback_fired = false;

    context.AddAction("Jump").GetValue()
        .OnButton([&](Rndr::Trigger /*trigger*/, bool /*is_repeat*/)
        {
            callback_fired = true;
        })
        .Bind(Rndr::Key::Space, Rndr::Trigger::Pressed);

    SECTION("Space fires without modifiers")
    {
        input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::Space, false);
        input_system.ProcessSystemEvents(0.0f);

        REQUIRE(callback_fired);
    }

    SECTION("Space fires even with Ctrl held")
    {
        input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::LeftCtrl, false);
        input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::Space, false);
        input_system.ProcessSystemEvents(0.0f);

        REQUIRE(callback_fired);
    }

    SECTION("Space fires even with Ctrl+Shift+Alt held")
    {
        input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::LeftCtrl, false);
        input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::LeftShift, false);
        input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::LeftAlt, false);
        input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::Space, false);
        input_system.ProcessSystemEvents(0.0f);

        REQUIRE(callback_fired);
    }
}

TEST_CASE("Releasing modifier clears modifier state", "[input]")
{
    Rndr::InputSystem input_system;
    Rndr::InputContext& context = input_system.GetCurrentContext();

    int callback_count = 0;

    context.AddAction("CtrlA").GetValue()
        .OnButton([&](Rndr::Trigger /*trigger*/, bool /*is_repeat*/)
        {
            callback_count++;
        })
        .Bind(Rndr::Key::A, Rndr::Trigger::Pressed, Rndr::Modifiers::Ctrl);

    SECTION("Ctrl down, Ctrl up, then A does not trigger")
    {
        input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::LeftCtrl, false);
        input_system.ProcessSystemEvents(0.0f);

        input_system.OnButtonUp(g_fake_window, Rndr::InputPrimitive::LeftCtrl, false);
        input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::A, false);
        input_system.ProcessSystemEvents(0.0f);

        REQUIRE(callback_count == 0);
    }

    SECTION("Ctrl down, A fires, Ctrl up, A again does not fire")
    {
        input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::LeftCtrl, false);
        input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::A, false);
        input_system.ProcessSystemEvents(0.0f);

        REQUIRE(callback_count == 1);

        input_system.OnButtonUp(g_fake_window, Rndr::InputPrimitive::LeftCtrl, false);
        input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::A, false);
        input_system.ProcessSystemEvents(0.0f);

        REQUIRE(callback_count == 1);
    }
}

TEST_CASE("Input system mouse button binding", "[input]")
{
    Rndr::InputSystem input_system;
    Rndr::InputContext& context = input_system.GetCurrentContext();

    bool callback_fired = false;
    Rndr::MouseButton received_button = Rndr::MouseButton::Left;
    Rndr::Trigger received_trigger = Rndr::Trigger::Released;
    Rndr::Vector2i received_position{};

    context.AddAction("Shoot").GetValue()
        .OnMouseButton([&](Rndr::MouseButton button, Rndr::Trigger trigger, const Rndr::Vector2i& pos)
        {
            callback_fired = true;
            received_button = button;
            received_trigger = trigger;
            received_position = pos;
        })
        .Bind(Rndr::MouseButton::Left, Rndr::Trigger::Pressed);

    SECTION("Left mouse button press triggers callback")
    {
        input_system.OnMouseButtonDown(g_fake_window, Rndr::InputPrimitive::Mouse_LeftButton, Rndr::Vector2i{100, 200});
        input_system.ProcessSystemEvents(0.0f);

        REQUIRE(callback_fired);
        REQUIRE(received_button == Rndr::MouseButton::Left);
        REQUIRE(received_trigger == Rndr::Trigger::Pressed);
        REQUIRE(received_position[0] == 100);
        REQUIRE(received_position[1] == 200);
    }

    SECTION("Right mouse button does not trigger left button binding")
    {
        input_system.OnMouseButtonDown(g_fake_window, Rndr::InputPrimitive::Mouse_RightButton, Rndr::Vector2i{50, 60});
        input_system.ProcessSystemEvents(0.0f);

        REQUIRE_FALSE(callback_fired);
    }

    SECTION("Mouse button release triggers release binding")
    {
        context.RemoveAction("Shoot");

        context.AddAction("ShootRelease").GetValue()
            .OnMouseButton([&](Rndr::MouseButton button, Rndr::Trigger trigger, const Rndr::Vector2i& pos)
            {
                callback_fired = true;
                received_button = button;
                received_trigger = trigger;
                received_position = pos;
            })
            .Bind(Rndr::MouseButton::Left, Rndr::Trigger::Released);

        input_system.OnMouseButtonUp(g_fake_window, Rndr::InputPrimitive::Mouse_LeftButton, Rndr::Vector2i{10, 20});
        input_system.ProcessSystemEvents(0.0f);

        REQUIRE(callback_fired);
        REQUIRE(received_trigger == Rndr::Trigger::Released);
    }
}

TEST_CASE("Middle, X1, X2 mouse button bindings", "[input]")
{
    Rndr::InputSystem input_system;
    Rndr::InputContext& context = input_system.GetCurrentContext();

    Rndr::MouseButton received_button{};
    int callback_count = 0;

    auto callback = [&](Rndr::MouseButton button, Rndr::Trigger /*trigger*/, const Rndr::Vector2i& /*pos*/)
    {
        received_button = button;
        callback_count++;
    };

    SECTION("Middle mouse button triggers callback")
    {
        context.AddAction("MiddleClick").GetValue()
            .OnMouseButton(callback)
            .Bind(Rndr::MouseButton::Middle, Rndr::Trigger::Pressed);

        input_system.OnMouseButtonDown(g_fake_window, Rndr::InputPrimitive::Mouse_MiddleButton, Rndr::Vector2i{0, 0});
        input_system.ProcessSystemEvents(0.0f);

        REQUIRE(callback_count == 1);
        REQUIRE(received_button == Rndr::MouseButton::Middle);
    }

    SECTION("X1 mouse button triggers callback")
    {
        context.AddAction("X1Click").GetValue()
            .OnMouseButton(callback)
            .Bind(Rndr::MouseButton::X1, Rndr::Trigger::Pressed);

        input_system.OnMouseButtonDown(g_fake_window, Rndr::InputPrimitive::Mouse_XButton1, Rndr::Vector2i{0, 0});
        input_system.ProcessSystemEvents(0.0f);

        REQUIRE(callback_count == 1);
        REQUIRE(received_button == Rndr::MouseButton::X1);
    }

    SECTION("X2 mouse button triggers callback")
    {
        context.AddAction("X2Click").GetValue()
            .OnMouseButton(callback)
            .Bind(Rndr::MouseButton::X2, Rndr::Trigger::Pressed);

        input_system.OnMouseButtonDown(g_fake_window, Rndr::InputPrimitive::Mouse_XButton2, Rndr::Vector2i{0, 0});
        input_system.ProcessSystemEvents(0.0f);

        REQUIRE(callback_count == 1);
        REQUIRE(received_button == Rndr::MouseButton::X2);
    }
}

TEST_CASE("Mouse button cursor position passed correctly", "[input]")
{
    Rndr::InputSystem input_system;
    Rndr::InputContext& context = input_system.GetCurrentContext();

    Rndr::Vector2i received_position{};

    context.AddAction("Click").GetValue()
        .OnMouseButton([&](Rndr::MouseButton /*button*/, Rndr::Trigger /*trigger*/, const Rndr::Vector2i& pos)
        {
            received_position = pos;
        })
        .Bind(Rndr::MouseButton::Left, Rndr::Trigger::Pressed);

    SECTION("Positive coordinates")
    {
        input_system.OnMouseButtonDown(g_fake_window, Rndr::InputPrimitive::Mouse_LeftButton, Rndr::Vector2i{1920, 1080});
        input_system.ProcessSystemEvents(0.0f);

        REQUIRE(received_position[0] == 1920);
        REQUIRE(received_position[1] == 1080);
    }

    SECTION("Zero coordinates")
    {
        input_system.OnMouseButtonDown(g_fake_window, Rndr::InputPrimitive::Mouse_LeftButton, Rndr::Vector2i{0, 0});
        input_system.ProcessSystemEvents(0.0f);

        REQUIRE(received_position[0] == 0);
        REQUIRE(received_position[1] == 0);
    }

    SECTION("Negative coordinates")
    {
        input_system.OnMouseButtonDown(g_fake_window, Rndr::InputPrimitive::Mouse_LeftButton, Rndr::Vector2i{-10, -20});
        input_system.ProcessSystemEvents(0.0f);

        REQUIRE(received_position[0] == -10);
        REQUIRE(received_position[1] == -20);
    }
}

TEST_CASE("Double click is treated as press event", "[input]")
{
    Rndr::InputSystem input_system;
    Rndr::InputContext& context = input_system.GetCurrentContext();

    bool callback_fired = false;
    Rndr::Trigger received_trigger = Rndr::Trigger::Released;

    context.AddAction("Click").GetValue()
        .OnMouseButton([&](Rndr::MouseButton /*button*/, Rndr::Trigger trigger, const Rndr::Vector2i& /*pos*/)
        {
            callback_fired = true;
            received_trigger = trigger;
        })
        .Bind(Rndr::MouseButton::Left, Rndr::Trigger::Pressed);

    input_system.OnMouseDoubleClick(g_fake_window, Rndr::InputPrimitive::Mouse_LeftButton, Rndr::Vector2i{50, 50});
    input_system.ProcessSystemEvents(0.0f);

    REQUIRE(callback_fired);
    REQUIRE(received_trigger == Rndr::Trigger::Pressed);
}

TEST_CASE("Input system mouse move binding", "[input]")
{
    Rndr::InputSystem input_system;
    Rndr::InputContext& context = input_system.GetCurrentContext();

    Rndr::f32 received_delta_x = 0.0f;
    Rndr::f32 received_delta_y = 0.0f;
    int callback_count = 0;

    context.AddAction("Look").GetValue()
        .OnMousePosition([&](Rndr::MouseAxis axis, Rndr::f32 delta)
        {
            callback_count++;
            if (axis == Rndr::MouseAxis::X)
            {
                received_delta_x = delta;
            }
            else if (axis == Rndr::MouseAxis::Y)
            {
                received_delta_y = delta;
            }
        })
        .Bind(Rndr::MouseAxis::X)
        .Bind(Rndr::MouseAxis::Y);

    SECTION("Mouse move dispatches both axes")
    {
        input_system.OnMouseMove(g_fake_window, 5.0f, -3.0f, Rndr::Vector2i{});
        input_system.ProcessSystemEvents(0.0f);

        REQUIRE(callback_count == 2);
        REQUIRE(received_delta_x == 5.0f);
        REQUIRE(received_delta_y == -3.0f);
    }

    SECTION("Zero delta axis is not dispatched")
    {
        input_system.OnMouseMove(g_fake_window, 2.0f, 0.0f, Rndr::Vector2i{});
        input_system.ProcessSystemEvents(0.0f);

        REQUIRE(callback_count == 1);
        REQUIRE(received_delta_x == 2.0f);
        REQUIRE(received_delta_y == 0.0f);
    }
}

TEST_CASE("Mouse move binding only X axis ignores Y", "[input]")
{
    Rndr::InputSystem input_system;
    Rndr::InputContext& context = input_system.GetCurrentContext();

    int callback_count = 0;
    Rndr::MouseAxis received_axis{};

    context.AddAction("LookX").GetValue()
        .OnMousePosition([&](Rndr::MouseAxis axis, Rndr::f32 /*delta*/)
        {
            callback_count++;
            received_axis = axis;
        })
        .Bind(Rndr::MouseAxis::X);

    SECTION("X movement fires callback")
    {
        input_system.OnMouseMove(g_fake_window, 5.0f, 0.0f, Rndr::Vector2i{});
        input_system.ProcessSystemEvents(0.0f);

        REQUIRE(callback_count == 1);
        REQUIRE(received_axis == Rndr::MouseAxis::X);
    }

    SECTION("Y-only movement does not fire callback")
    {
        input_system.OnMouseMove(g_fake_window, 0.0f, 5.0f, Rndr::Vector2i{});
        input_system.ProcessSystemEvents(0.0f);

        REQUIRE(callback_count == 0);
    }

    SECTION("Both axes moving only fires X")
    {
        input_system.OnMouseMove(g_fake_window, 3.0f, 7.0f, Rndr::Vector2i{});
        input_system.ProcessSystemEvents(0.0f);

        REQUIRE(callback_count == 1);
        REQUIRE(received_axis == Rndr::MouseAxis::X);
    }
}

TEST_CASE("Mouse move binding only Y axis ignores X", "[input]")
{
    Rndr::InputSystem input_system;
    Rndr::InputContext& context = input_system.GetCurrentContext();

    int callback_count = 0;
    Rndr::MouseAxis received_axis{};

    context.AddAction("LookY").GetValue()
        .OnMousePosition([&](Rndr::MouseAxis axis, Rndr::f32 /*delta*/)
        {
            callback_count++;
            received_axis = axis;
        })
        .Bind(Rndr::MouseAxis::Y);

    SECTION("Y movement fires callback")
    {
        input_system.OnMouseMove(g_fake_window, 0.0f, 5.0f, Rndr::Vector2i{});
        input_system.ProcessSystemEvents(0.0f);

        REQUIRE(callback_count == 1);
        REQUIRE(received_axis == Rndr::MouseAxis::Y);
    }

    SECTION("X-only movement does not fire callback")
    {
        input_system.OnMouseMove(g_fake_window, 5.0f, 0.0f, Rndr::Vector2i{});
        input_system.ProcessSystemEvents(0.0f);

        REQUIRE(callback_count == 0);
    }

    SECTION("Both axes moving only fires Y")
    {
        input_system.OnMouseMove(g_fake_window, 3.0f, 7.0f, Rndr::Vector2i{});
        input_system.ProcessSystemEvents(0.0f);

        REQUIRE(callback_count == 1);
        REQUIRE(received_axis == Rndr::MouseAxis::Y);
    }
}

TEST_CASE("Multiple mouse move events dispatched individually", "[input]")
{
    Rndr::InputSystem input_system;
    Rndr::InputContext& context = input_system.GetCurrentContext();

    Rndr::f32 total_delta_x = 0.0f;
    int callback_count = 0;

    context.AddAction("LookX").GetValue()
        .OnMousePosition([&](Rndr::MouseAxis axis, Rndr::f32 delta)
        {
            if (axis == Rndr::MouseAxis::X)
            {
                total_delta_x += delta;
                callback_count++;
            }
        })
        .Bind(Rndr::MouseAxis::X);

    input_system.OnMouseMove(g_fake_window, 2.0f, 0.0f, Rndr::Vector2i{});
    input_system.OnMouseMove(g_fake_window, 3.0f, 0.0f, Rndr::Vector2i{});
    input_system.OnMouseMove(g_fake_window, -1.0f, 0.0f, Rndr::Vector2i{});
    input_system.ProcessSystemEvents(0.0f);

    REQUIRE(callback_count == 3);
    REQUIRE(total_delta_x == 4.0f);
}

TEST_CASE("Input system mouse wheel binding", "[input]")
{
    Rndr::InputSystem input_system;
    Rndr::InputContext& context = input_system.GetCurrentContext();

    bool callback_fired = false;
    Rndr::f32 received_delta_y = 0.0f;

    context.AddAction("Zoom").GetValue()
        .OnMouseWheel([&](Rndr::f32 /*delta_x*/, Rndr::f32 delta_y)
        {
            callback_fired = true;
            received_delta_y = delta_y;
        })
        .Bind(Rndr::MouseAxis::WheelY);

    SECTION("Mouse wheel event triggers callback")
    {
        input_system.OnMouseWheel(g_fake_window, 120.0f, Rndr::Vector2i{0, 0});
        input_system.ProcessSystemEvents(0.0f);

        REQUIRE(callback_fired);
        REQUIRE(received_delta_y == 120.0f);
    }

    SECTION("Negative wheel delta is passed through")
    {
        input_system.OnMouseWheel(g_fake_window, -120.0f, Rndr::Vector2i{0, 0});
        input_system.ProcessSystemEvents(0.0f);

        REQUIRE(callback_fired);
        REQUIRE(received_delta_y == -120.0f);
    }
}

TEST_CASE("Text input: character event triggers text callback", "[input]")
{
    Rndr::InputSystem input_system;
    Rndr::InputContext& context = input_system.GetCurrentContext();

    Rndr::uchar32 received_char = 0;
    bool callback_fired = false;

    context.AddAction("TextInput").GetValue()
        .OnText([&](Rndr::uchar32 character)
        {
            callback_fired = true;
            received_char = character;
        })
        .BindText();

    SECTION("Single character fires callback")
    {
        input_system.OnCharacter(g_fake_window, U'A', false);
        input_system.ProcessSystemEvents(0.0f);

        REQUIRE(callback_fired);
        REQUIRE(received_char == U'A');
    }

    SECTION("Unicode character fires callback")
    {
        input_system.OnCharacter(g_fake_window, U'\u00E9', false);  // é
        input_system.ProcessSystemEvents(0.0f);

        REQUIRE(callback_fired);
        REQUIRE(received_char == U'\u00E9');
    }
}

TEST_CASE("Text input: multiple characters each fire callback", "[input]")
{
    Rndr::InputSystem input_system;
    Rndr::InputContext& context = input_system.GetCurrentContext();

    Opal::DynamicArray<Rndr::uchar32> received_chars;

    context.AddAction("TextInput").GetValue()
        .OnText([&](Rndr::uchar32 character)
        {
            REQUIRE(received_chars.PushBack(character) == Opal::ErrorCode::Success);
        })
        .BindText();

    input_system.OnCharacter(g_fake_window, U'H', false);
    input_system.OnCharacter(g_fake_window, U'i', false);
    input_system.OnCharacter(g_fake_window, U'!', false);
    input_system.ProcessSystemEvents(0.0f);

    REQUIRE(received_chars.GetSize() == 3);
    REQUIRE((*received_chars[0]) == U'H');
    REQUIRE((*received_chars[1]) == U'i');
    REQUIRE((*received_chars[2]) == U'!');
}

TEST_CASE("Text input: text binding does not fire on key events", "[input]")
{
    Rndr::InputSystem input_system;
    Rndr::InputContext& context = input_system.GetCurrentContext();

    bool text_callback_fired = false;

    context.AddAction("TextInput").GetValue()
        .OnText([&](Rndr::uchar32 /*character*/)
        {
            text_callback_fired = true;
        })
        .BindText();

    SECTION("Key down does not fire text callback")
    {
        input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::A, false);
        input_system.ProcessSystemEvents(0.0f);

        REQUIRE_FALSE(text_callback_fired);
    }

    SECTION("Key up does not fire text callback")
    {
        input_system.OnButtonUp(g_fake_window, Rndr::InputPrimitive::A, false);
        input_system.ProcessSystemEvents(0.0f);

        REQUIRE_FALSE(text_callback_fired);
    }
}

TEST_CASE("Text input: key binding does not fire on character events", "[input]")
{
    Rndr::InputSystem input_system;
    Rndr::InputContext& context = input_system.GetCurrentContext();

    bool button_callback_fired = false;

    context.AddAction("PressA").GetValue()
        .OnButton([&](Rndr::Trigger /*trigger*/, bool /*is_repeat*/)
        {
            button_callback_fired = true;
        })
        .Bind(Rndr::Key::A, Rndr::Trigger::Pressed);

    input_system.OnCharacter(g_fake_window, U'A', false);
    input_system.ProcessSystemEvents(0.0f);

    REQUIRE_FALSE(button_callback_fired);
}

TEST_CASE("Hold binding fires after duration elapses", "[input]")
{
    Rndr::InputSystem input_system;
    Rndr::InputContext& context = input_system.GetCurrentContext();

    int callback_count = 0;

    context.AddAction("Interact").GetValue()
        .OnButton([&](Rndr::Trigger /*trigger*/, bool /*is_repeat*/)
        {
            callback_count++;
        })
        .BindHold(Rndr::Key::E, 0.5f);

    // Press the key.
    input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::E, false);
    input_system.ProcessSystemEvents(0.0f);
    REQUIRE(callback_count == 0);

    SECTION("Does not fire before duration")
    {
        input_system.ProcessSystemEvents(0.3f);
        REQUIRE(callback_count == 0);
    }

    SECTION("Fires exactly when duration is reached")
    {
        input_system.ProcessSystemEvents(0.5f);
        REQUIRE(callback_count == 1);
    }

    SECTION("Fires after duration exceeded")
    {
        input_system.ProcessSystemEvents(1.0f);
        REQUIRE(callback_count == 1);
    }
}

TEST_CASE("Hold binding fires exactly once", "[input]")
{
    Rndr::InputSystem input_system;
    Rndr::InputContext& context = input_system.GetCurrentContext();

    int callback_count = 0;

    context.AddAction("Interact").GetValue()
        .OnButton([&](Rndr::Trigger /*trigger*/, bool /*is_repeat*/)
        {
            callback_count++;
        })
        .BindHold(Rndr::Key::E, 0.5f);

    input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::E, false);
    input_system.ProcessSystemEvents(0.6f);
    REQUIRE(callback_count == 1);

    // Keep holding, should not fire again.
    input_system.ProcessSystemEvents(0.5f);
    REQUIRE(callback_count == 1);

    input_system.ProcessSystemEvents(1.0f);
    REQUIRE(callback_count == 1);
}

TEST_CASE("Hold binding: releasing key before duration cancels hold", "[input]")
{
    Rndr::InputSystem input_system;
    Rndr::InputContext& context = input_system.GetCurrentContext();

    int callback_count = 0;

    context.AddAction("Interact").GetValue()
        .OnButton([&](Rndr::Trigger /*trigger*/, bool /*is_repeat*/)
        {
            callback_count++;
        })
        .BindHold(Rndr::Key::E, 0.5f);

    // Press and hold partway.
    input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::E, false);
    input_system.ProcessSystemEvents(0.3f);
    REQUIRE(callback_count == 0);

    // Release before threshold.
    input_system.OnButtonUp(g_fake_window, Rndr::InputPrimitive::E, false);
    input_system.ProcessSystemEvents(0.3f);
    REQUIRE(callback_count == 0);

    // More time passes, still no fire.
    input_system.ProcessSystemEvents(1.0f);
    REQUIRE(callback_count == 0);
}

TEST_CASE("Hold binding: release and re-press restarts timer", "[input]")
{
    Rndr::InputSystem input_system;
    Rndr::InputContext& context = input_system.GetCurrentContext();

    int callback_count = 0;

    context.AddAction("Interact").GetValue()
        .OnButton([&](Rndr::Trigger /*trigger*/, bool /*is_repeat*/)
        {
            callback_count++;
        })
        .BindHold(Rndr::Key::E, 0.5f);

    // Press and hold partway.
    input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::E, false);
    input_system.ProcessSystemEvents(0.4f);
    REQUIRE(callback_count == 0);

    // Release.
    input_system.OnButtonUp(g_fake_window, Rndr::InputPrimitive::E, false);
    input_system.ProcessSystemEvents(0.0f);

    // Re-press. Timer should restart.
    input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::E, false);
    input_system.ProcessSystemEvents(0.3f);
    REQUIRE(callback_count == 0);

    // Not enough total time from re-press.
    input_system.ProcessSystemEvents(0.1f);
    REQUIRE(callback_count == 0);

    // Now enough time from re-press (0.3 + 0.1 + 0.2 = 0.6 > 0.5).
    input_system.ProcessSystemEvents(0.2f);
    REQUIRE(callback_count == 1);
}

TEST_CASE("Hold binding: timer accumulates across multiple frames", "[input]")
{
    Rndr::InputSystem input_system;
    Rndr::InputContext& context = input_system.GetCurrentContext();

    int callback_count = 0;

    context.AddAction("Interact").GetValue()
        .OnButton([&](Rndr::Trigger /*trigger*/, bool /*is_repeat*/)
        {
            callback_count++;
        })
        .BindHold(Rndr::Key::E, 0.5f);

    input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::E, false);

    // Accumulate in small increments.
    input_system.ProcessSystemEvents(0.1f);
    REQUIRE(callback_count == 0);
    input_system.ProcessSystemEvents(0.1f);
    REQUIRE(callback_count == 0);
    input_system.ProcessSystemEvents(0.1f);
    REQUIRE(callback_count == 0);
    input_system.ProcessSystemEvents(0.1f);
    REQUIRE(callback_count == 0);
    input_system.ProcessSystemEvents(0.1f);
    REQUIRE(callback_count == 1);
}

TEST_CASE("Hold binding: small duration fires on next frame", "[input]")
{
    Rndr::InputSystem input_system;
    Rndr::InputContext& context = input_system.GetCurrentContext();

    int callback_count = 0;

    context.AddAction("QuickHold").GetValue()
        .OnButton([&](Rndr::Trigger /*trigger*/, bool /*is_repeat*/)
        {
            callback_count++;
        })
        .BindHold(Rndr::Key::E, 0.001f);

    input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::E, false);
    input_system.ProcessSystemEvents(0.016f);  // ~1 frame at 60fps

    REQUIRE(callback_count == 1);
}

TEST_CASE("Hold binding: multiple holds on different keys", "[input]")
{
    Rndr::InputSystem input_system;
    Rndr::InputContext& context = input_system.GetCurrentContext();

    int short_hold_count = 0;
    int long_hold_count = 0;

    context.AddAction("ShortHold").GetValue()
        .OnButton([&](Rndr::Trigger /*trigger*/, bool /*is_repeat*/)
        {
            short_hold_count++;
        })
        .BindHold(Rndr::Key::E, 0.2f);

    context.AddAction("LongHold").GetValue()
        .OnButton([&](Rndr::Trigger /*trigger*/, bool /*is_repeat*/)
        {
            long_hold_count++;
        })
        .BindHold(Rndr::Key::F, 1.0f);

    // Press both keys.
    input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::E, false);
    input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::F, false);
    input_system.ProcessSystemEvents(0.0f);

    SECTION("Short hold fires first, long hold not yet")
    {
        input_system.ProcessSystemEvents(0.3f);
        REQUIRE(short_hold_count == 1);
        REQUIRE(long_hold_count == 0);
    }

    SECTION("Both fire after enough time")
    {
        input_system.ProcessSystemEvents(1.0f);
        REQUIRE(short_hold_count == 1);
        REQUIRE(long_hold_count == 1);
    }
}

TEST_CASE("Hold binding: unbound key does not affect hold", "[input]")
{
    Rndr::InputSystem input_system;
    Rndr::InputContext& context = input_system.GetCurrentContext();

    int callback_count = 0;

    context.AddAction("Interact").GetValue()
        .OnButton([&](Rndr::Trigger /*trigger*/, bool /*is_repeat*/)
        {
            callback_count++;
        })
        .BindHold(Rndr::Key::E, 0.5f);

    // Press a different key.
    input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::W, false);
    input_system.ProcessSystemEvents(1.0f);

    REQUIRE(callback_count == 0);
}

TEST_CASE("Sequential combo: correct sequence triggers callback", "[input]")
{
    Rndr::InputSystem input_system;
    Rndr::InputContext& context = input_system.GetCurrentContext();

    int callback_count = 0;

    Rndr::Key keys[] = {Rndr::Key::UpArrow, Rndr::Key::UpArrow, Rndr::Key::DownArrow};
    context.AddAction("SecretCode").GetValue()
        .OnButton([&](Rndr::Trigger /*trigger*/, bool /*is_repeat*/)
        {
            callback_count++;
        })
        .BindCombo(keys, 0.5f);

    input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::UpArrow, false);
    input_system.ProcessSystemEvents(0.1f);
    input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::UpArrow, false);
    input_system.ProcessSystemEvents(0.1f);
    input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::DownArrow, false);
    input_system.ProcessSystemEvents(0.1f);

    REQUIRE(callback_count == 1);
}

TEST_CASE("Sequential combo: wrong key resets combo", "[input]")
{
    Rndr::InputSystem input_system;
    Rndr::InputContext& context = input_system.GetCurrentContext();

    int callback_count = 0;

    Rndr::Key keys[] = {Rndr::Key::A, Rndr::Key::B, Rndr::Key::C};
    context.AddAction("Combo").GetValue()
        .OnButton([&](Rndr::Trigger /*trigger*/, bool /*is_repeat*/)
        {
            callback_count++;
        })
        .BindCombo(keys, 0.5f);

    // A, then wrong key X.
    input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::A, false);
    input_system.ProcessSystemEvents(0.1f);
    input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::X, false);
    input_system.ProcessSystemEvents(0.1f);

    // Combo should be reset, so B,C won't complete it.
    input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::B, false);
    input_system.ProcessSystemEvents(0.1f);
    input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::C, false);
    input_system.ProcessSystemEvents(0.1f);

    REQUIRE(callback_count == 0);
}

TEST_CASE("Sequential combo: can be triggered again after completion", "[input]")
{
    Rndr::InputSystem input_system;
    Rndr::InputContext& context = input_system.GetCurrentContext();

    int callback_count = 0;

    Rndr::Key keys[] = {Rndr::Key::A, Rndr::Key::B};
    context.AddAction("Combo").GetValue()
        .OnButton([&](Rndr::Trigger /*trigger*/, bool /*is_repeat*/)
        {
            callback_count++;
        })
        .BindCombo(keys, 0.5f);

    // First completion.
    input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::A, false);
    input_system.ProcessSystemEvents(0.1f);
    input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::B, false);
    input_system.ProcessSystemEvents(0.1f);
    REQUIRE(callback_count == 1);

    // Second completion.
    input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::A, false);
    input_system.ProcessSystemEvents(0.1f);
    input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::B, false);
    input_system.ProcessSystemEvents(0.1f);
    REQUIRE(callback_count == 2);
}

TEST_CASE("Sequential combo: times out between steps", "[input]")
{
    Rndr::InputSystem input_system;
    Rndr::InputContext& context = input_system.GetCurrentContext();

    int callback_count = 0;

    Rndr::Key keys[] = {Rndr::Key::A, Rndr::Key::B};
    context.AddAction("Combo").GetValue()
        .OnButton([&](Rndr::Trigger /*trigger*/, bool /*is_repeat*/)
        {
            callback_count++;
        })
        .BindCombo(keys, 0.3f);

    // Press A.
    input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::A, false);
    input_system.ProcessSystemEvents(0.0f);

    // Wait longer than timeout.
    input_system.ProcessSystemEvents(0.4f);

    // Press B — combo should have been reset.
    input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::B, false);
    input_system.ProcessSystemEvents(0.0f);

    REQUIRE(callback_count == 0);
}

TEST_CASE("Sequential combo: 2-key combo works", "[input]")
{
    Rndr::InputSystem input_system;
    Rndr::InputContext& context = input_system.GetCurrentContext();

    int callback_count = 0;

    Rndr::Key keys[] = {Rndr::Key::W, Rndr::Key::S};
    context.AddAction("Combo2").GetValue()
        .OnButton([&](Rndr::Trigger /*trigger*/, bool /*is_repeat*/)
        {
            callback_count++;
        })
        .BindCombo(keys, 0.5f);

    input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::W, false);
    input_system.ProcessSystemEvents(0.1f);
    input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::S, false);
    input_system.ProcessSystemEvents(0.1f);

    REQUIRE(callback_count == 1);
}

TEST_CASE("Sequential combo: partial combo does not fire", "[input]")
{
    Rndr::InputSystem input_system;
    Rndr::InputContext& context = input_system.GetCurrentContext();

    int callback_count = 0;

    Rndr::Key keys[] = {Rndr::Key::A, Rndr::Key::B, Rndr::Key::C};
    context.AddAction("Combo").GetValue()
        .OnButton([&](Rndr::Trigger /*trigger*/, bool /*is_repeat*/)
        {
            callback_count++;
        })
        .BindCombo(keys, 0.5f);

    // Only press first 2 of 3.
    input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::A, false);
    input_system.ProcessSystemEvents(0.1f);
    input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::B, false);
    input_system.ProcessSystemEvents(0.1f);

    REQUIRE(callback_count == 0);
}

TEST_CASE("Sequential combo: timer resets between each step", "[input]")
{
    Rndr::InputSystem input_system;
    Rndr::InputContext& context = input_system.GetCurrentContext();

    int callback_count = 0;

    Rndr::Key keys[] = {Rndr::Key::A, Rndr::Key::B, Rndr::Key::C};
    context.AddAction("Combo").GetValue()
        .OnButton([&](Rndr::Trigger /*trigger*/, bool /*is_repeat*/)
        {
            callback_count++;
        })
        .BindCombo(keys, 0.3f);

    // Each step is within timeout, even though total time exceeds it.
    input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::A, false);
    input_system.ProcessSystemEvents(0.2f);
    input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::B, false);
    input_system.ProcessSystemEvents(0.2f);
    input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::C, false);
    input_system.ProcessSystemEvents(0.0f);

    REQUIRE(callback_count == 1);
}

TEST_CASE("Sequential combo: release events do not advance combo", "[input]")
{
    Rndr::InputSystem input_system;
    Rndr::InputContext& context = input_system.GetCurrentContext();

    int callback_count = 0;

    Rndr::Key keys[] = {Rndr::Key::A, Rndr::Key::B};
    context.AddAction("Combo").GetValue()
        .OnButton([&](Rndr::Trigger /*trigger*/, bool /*is_repeat*/)
        {
            callback_count++;
        })
        .BindCombo(keys, 0.5f);

    // Press A, release A, release B (as if B was pressed), press B.
    input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::A, false);
    input_system.ProcessSystemEvents(0.1f);

    // Release events should not advance.
    input_system.OnButtonUp(g_fake_window, Rndr::InputPrimitive::B, false);
    input_system.ProcessSystemEvents(0.1f);
    REQUIRE(callback_count == 0);

    // Now actually press B to complete.
    input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::B, false);
    input_system.ProcessSystemEvents(0.1f);
    REQUIRE(callback_count == 1);
}

// NOTE: Simultaneous combos (timeout == 0) currently use the same sequential matching as
// sequential combos, but without a timeout. True order-independent detection is not yet
// implemented. These tests document the current behavior.

TEST_CASE("Simultaneous combo: all keys pressed triggers callback", "[input]")
{
    Rndr::InputSystem input_system;
    Rndr::InputContext& context = input_system.GetCurrentContext();

    int callback_count = 0;

    Rndr::Key keys[] = {Rndr::Key::A, Rndr::Key::B};
    context.AddAction("SpecialMove").GetValue()
        .OnButton([&](Rndr::Trigger /*trigger*/, bool /*is_repeat*/)
        {
            callback_count++;
        })
        .BindCombo(keys, 0.0f);

    input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::A, false);
    input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::B, false);
    input_system.ProcessSystemEvents(0.0f);

    REQUIRE(callback_count == 1);
}

TEST_CASE("Simultaneous combo: missing one key does not trigger", "[input]")
{
    Rndr::InputSystem input_system;
    Rndr::InputContext& context = input_system.GetCurrentContext();

    int callback_count = 0;

    Rndr::Key keys[] = {Rndr::Key::A, Rndr::Key::B};
    context.AddAction("SpecialMove").GetValue()
        .OnButton([&](Rndr::Trigger /*trigger*/, bool /*is_repeat*/)
        {
            callback_count++;
        })
        .BindCombo(keys, 0.0f);

    SECTION("Only first key")
    {
        input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::A, false);
        input_system.ProcessSystemEvents(0.0f);

        REQUIRE(callback_count == 0);
    }

    SECTION("Only second key")
    {
        input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::B, false);
        input_system.ProcessSystemEvents(0.0f);

        REQUIRE(callback_count == 0);
    }
}

TEST_CASE("Simultaneous combo: no timeout means no expiry", "[input]")
{
    Rndr::InputSystem input_system;
    Rndr::InputContext& context = input_system.GetCurrentContext();

    int callback_count = 0;

    Rndr::Key keys[] = {Rndr::Key::A, Rndr::Key::B};
    context.AddAction("SpecialMove").GetValue()
        .OnButton([&](Rndr::Trigger /*trigger*/, bool /*is_repeat*/)
        {
            callback_count++;
        })
        .BindCombo(keys, 0.0f);

    // Press first key.
    input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::A, false);
    input_system.ProcessSystemEvents(0.0f);

    // Wait a very long time — no timeout should reset the combo.
    input_system.ProcessSystemEvents(100.0f);

    // Press second key — should still complete.
    input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::B, false);
    input_system.ProcessSystemEvents(0.0f);

    REQUIRE(callback_count == 1);
}

TEST_CASE("Simultaneous combo: wrong key resets combo", "[input]")
{
    Rndr::InputSystem input_system;
    Rndr::InputContext& context = input_system.GetCurrentContext();

    int callback_count = 0;

    Rndr::Key keys[] = {Rndr::Key::A, Rndr::Key::B};
    context.AddAction("SpecialMove").GetValue()
        .OnButton([&](Rndr::Trigger /*trigger*/, bool /*is_repeat*/)
        {
            callback_count++;
        })
        .BindCombo(keys, 0.0f);

    // Press A, then wrong key C.
    input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::A, false);
    input_system.ProcessSystemEvents(0.0f);
    input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::C, false);
    input_system.ProcessSystemEvents(0.0f);

    // Now press B — combo was reset so this doesn't complete it.
    input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::B, false);
    input_system.ProcessSystemEvents(0.0f);

    REQUIRE(callback_count == 0);
}

TEST_CASE("Simultaneous combo: can be retriggered", "[input]")
{
    Rndr::InputSystem input_system;
    Rndr::InputContext& context = input_system.GetCurrentContext();

    int callback_count = 0;

    Rndr::Key keys[] = {Rndr::Key::A, Rndr::Key::B};
    context.AddAction("SpecialMove").GetValue()
        .OnButton([&](Rndr::Trigger /*trigger*/, bool /*is_repeat*/)
        {
            callback_count++;
        })
        .BindCombo(keys, 0.0f);

    // First trigger.
    input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::A, false);
    input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::B, false);
    input_system.ProcessSystemEvents(0.0f);
    REQUIRE(callback_count == 1);

    // Second trigger.
    input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::A, false);
    input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::B, false);
    input_system.ProcessSystemEvents(0.0f);
    REQUIRE(callback_count == 2);
}

TEST_CASE("Context stack: default context exists on construction", "[input]")
{
    Rndr::InputSystem input_system;

    // Should not crash, default context is available.
    Rndr::InputContext& ctx = input_system.GetCurrentContext();
    REQUIRE(ctx.GetName() == Opal::StringUtf8("Default"));
}

TEST_CASE("Context stack: PushContext makes new context active", "[input]")
{
    Rndr::InputSystem input_system;
    Rndr::InputContext gameplay_context(Opal::StringUtf8("Gameplay"));

    input_system.PushContext(gameplay_context);

    REQUIRE(input_system.GetCurrentContext().GetName() == Opal::StringUtf8("Gameplay"));
}

TEST_CASE("Context stack: PopContext returns to previous context", "[input]")
{
    Rndr::InputSystem input_system;
    Rndr::InputContext gameplay_context(Opal::StringUtf8("Gameplay"));

    input_system.PushContext(gameplay_context);
    REQUIRE(input_system.GetCurrentContext().GetName() == Opal::StringUtf8("Gameplay"));

    bool result = input_system.PopContext();
    REQUIRE(result);
    REQUIRE(input_system.GetCurrentContext().GetName() == Opal::StringUtf8("Default"));
}

TEST_CASE("Context stack: PopContext on default context returns false", "[input]")
{
    Rndr::InputSystem input_system;

    bool result = input_system.PopContext();
    REQUIRE_FALSE(result);

    // Default context should still be there.
    REQUIRE(input_system.GetCurrentContext().GetName() == Opal::StringUtf8("Default"));
}

TEST_CASE("Context stack: top context handles events first", "[input]")
{
    Rndr::InputSystem input_system;
    Rndr::InputContext& default_ctx = input_system.GetCurrentContext();

    bool default_fired = false;
    bool top_fired = false;

    default_ctx.AddAction("Jump").GetValue()
        .OnButton([&](Rndr::Trigger /*trigger*/, bool /*is_repeat*/)
        {
            default_fired = true;
        })
        .Bind(Rndr::Key::Space, Rndr::Trigger::Pressed);

    Rndr::InputContext top_context(Opal::StringUtf8("Top"));
    top_context.AddAction("Jump").GetValue()
        .OnButton([&](Rndr::Trigger /*trigger*/, bool /*is_repeat*/)
        {
            top_fired = true;
        })
        .Bind(Rndr::Key::Space, Rndr::Trigger::Pressed);

    input_system.PushContext(top_context);

    input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::Space, false);
    input_system.ProcessSystemEvents(0.0f);

    REQUIRE(top_fired);
    REQUIRE_FALSE(default_fired);
}

TEST_CASE("Context stack: consumed event does not propagate", "[input]")
{
    Rndr::InputSystem input_system;
    Rndr::InputContext& default_ctx = input_system.GetCurrentContext();

    bool default_fired = false;
    bool top_fired = false;

    default_ctx.AddAction("Jump").GetValue()
        .OnButton([&](Rndr::Trigger /*trigger*/, bool /*is_repeat*/)
        {
            default_fired = true;
        })
        .Bind(Rndr::Key::Space, Rndr::Trigger::Pressed);

    Rndr::InputContext top_context(Opal::StringUtf8("Top"));
    top_context.AddAction("Jump").GetValue()
        .OnButton([&](Rndr::Trigger /*trigger*/, bool /*is_repeat*/)
        {
            top_fired = true;
        })
        .Bind(Rndr::Key::Space, Rndr::Trigger::Pressed);

    input_system.PushContext(top_context);

    input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::Space, false);
    input_system.ProcessSystemEvents(0.0f);

    // Top consumed it, default should not fire.
    REQUIRE(top_fired);
    REQUIRE_FALSE(default_fired);
}

TEST_CASE("Context stack: unconsumed event propagates to lower context", "[input]")
{
    Rndr::InputSystem input_system;
    Rndr::InputContext& default_ctx = input_system.GetCurrentContext();

    bool default_fired = false;

    default_ctx.AddAction("Jump").GetValue()
        .OnButton([&](Rndr::Trigger /*trigger*/, bool /*is_repeat*/)
        {
            default_fired = true;
        })
        .Bind(Rndr::Key::Space, Rndr::Trigger::Pressed);

    // Top context has no binding for Space.
    Rndr::InputContext top_context(Opal::StringUtf8("Top"));
    top_context.AddAction("Shoot").GetValue()
        .OnButton([&](Rndr::Trigger /*trigger*/, bool /*is_repeat*/) {})
        .Bind(Rndr::Key::F, Rndr::Trigger::Pressed);

    input_system.PushContext(top_context);

    input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::Space, false);
    input_system.ProcessSystemEvents(0.0f);

    // Top didn't handle Space, so default should get it.
    REQUIRE(default_fired);
}

TEST_CASE("Context stack: disabled context is skipped", "[input]")
{
    Rndr::InputSystem input_system;
    Rndr::InputContext& default_ctx = input_system.GetCurrentContext();

    bool default_fired = false;
    bool top_fired = false;

    default_ctx.AddAction("Jump").GetValue()
        .OnButton([&](Rndr::Trigger /*trigger*/, bool /*is_repeat*/)
        {
            default_fired = true;
        })
        .Bind(Rndr::Key::Space, Rndr::Trigger::Pressed);

    Rndr::InputContext top_context(Opal::StringUtf8("Top"));
    top_context.AddAction("Jump").GetValue()
        .OnButton([&](Rndr::Trigger /*trigger*/, bool /*is_repeat*/)
        {
            top_fired = true;
        })
        .Bind(Rndr::Key::Space, Rndr::Trigger::Pressed);

    top_context.SetEnabled(false);
    input_system.PushContext(top_context);

    input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::Space, false);
    input_system.ProcessSystemEvents(0.0f);

    // Top is disabled, default should handle it.
    REQUIRE_FALSE(top_fired);
    REQUIRE(default_fired);
}

TEST_CASE("Context stack: re-enabling context makes it process events", "[input]")
{
    Rndr::InputSystem input_system;
    Rndr::InputContext& default_ctx = input_system.GetCurrentContext();

    bool default_fired = false;
    bool top_fired = false;

    default_ctx.AddAction("Jump").GetValue()
        .OnButton([&](Rndr::Trigger /*trigger*/, bool /*is_repeat*/)
        {
            default_fired = true;
        })
        .Bind(Rndr::Key::Space, Rndr::Trigger::Pressed);

    Rndr::InputContext top_context(Opal::StringUtf8("Top"));
    top_context.AddAction("Jump").GetValue()
        .OnButton([&](Rndr::Trigger /*trigger*/, bool /*is_repeat*/)
        {
            top_fired = true;
        })
        .Bind(Rndr::Key::Space, Rndr::Trigger::Pressed);

    top_context.SetEnabled(false);
    input_system.PushContext(top_context);

    // While disabled, default handles events.
    input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::Space, false);
    input_system.ProcessSystemEvents(0.0f);
    REQUIRE_FALSE(top_fired);
    REQUIRE(default_fired);

    // Re-enable.
    default_fired = false;
    top_context.SetEnabled(true);

    input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::Space, false);
    input_system.ProcessSystemEvents(0.0f);
    REQUIRE(top_fired);
    REQUIRE_FALSE(default_fired);
}

TEST_CASE("Context stack: multiple contexts stacked correctly", "[input]")
{
    Rndr::InputSystem input_system;

    bool default_fired = false;
    bool a_fired = false;
    bool b_fired = false;

    input_system.GetCurrentContext().AddAction("Jump").GetValue()
        .OnButton([&](Rndr::Trigger /*trigger*/, bool /*is_repeat*/)
        {
            default_fired = true;
        })
        .Bind(Rndr::Key::Space, Rndr::Trigger::Pressed);

    Rndr::InputContext context_a(Opal::StringUtf8("A"));
    context_a.AddAction("Jump").GetValue()
        .OnButton([&](Rndr::Trigger /*trigger*/, bool /*is_repeat*/)
        {
            a_fired = true;
        })
        .Bind(Rndr::Key::Space, Rndr::Trigger::Pressed);

    Rndr::InputContext context_b(Opal::StringUtf8("B"));
    context_b.AddAction("Jump").GetValue()
        .OnButton([&](Rndr::Trigger /*trigger*/, bool /*is_repeat*/)
        {
            b_fired = true;
        })
        .Bind(Rndr::Key::Space, Rndr::Trigger::Pressed);

    input_system.PushContext(context_a);
    input_system.PushContext(context_b);

    SECTION("Top context B handles event")
    {
        input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::Space, false);
        input_system.ProcessSystemEvents(0.0f);

        REQUIRE(b_fired);
        REQUIRE_FALSE(a_fired);
        REQUIRE_FALSE(default_fired);
    }

    SECTION("After popping B, A handles event")
    {
        input_system.PopContext();

        input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::Space, false);
        input_system.ProcessSystemEvents(0.0f);

        REQUIRE_FALSE(b_fired);
        REQUIRE(a_fired);
        REQUIRE_FALSE(default_fired);
    }

    SECTION("After popping both, default handles event")
    {
        input_system.PopContext();
        input_system.PopContext();

        input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::Space, false);
        input_system.ProcessSystemEvents(0.0f);

        REQUIRE_FALSE(b_fired);
        REQUIRE_FALSE(a_fired);
        REQUIRE(default_fired);
    }
}

TEST_CASE("Context stack: GetContextByName returns matching context", "[input]")
{
    Rndr::InputSystem input_system;
    Rndr::InputContext gameplay_context(Opal::StringUtf8("Gameplay"));
    Rndr::InputContext menu_context(Opal::StringUtf8("Menu"));

    input_system.PushContext(gameplay_context);
    input_system.PushContext(menu_context);

    SECTION("Returns pushed context by name")
    {
        Rndr::InputContext& found = input_system.GetContextByName(Opal::StringUtf8("Gameplay")).GetValue();
        REQUIRE(found.GetName() == Opal::StringUtf8("Gameplay"));
    }

    SECTION("Returns default context by name")
    {
        Rndr::InputContext& found = input_system.GetContextByName(Opal::StringUtf8("Default")).GetValue();
        REQUIRE(found.GetName() == Opal::StringUtf8("Default"));
    }

    SECTION("Reports InvalidArgument for non-existent name")
    {
        auto found = input_system.GetContextByName(Opal::StringUtf8("NonExistent"));
        REQUIRE_FALSE(found.HasValue());
        REQUIRE(found.GetError() == Rndr::ErrorCode::InvalidArgument);
    }
}

// Action Management //////////////////////////////////////////////////////////////////////////////

TEST_CASE("Action management: AddAction with unique name succeeds", "[input]")
{
    Rndr::InputSystem input_system;
    Rndr::InputContext& context = input_system.GetCurrentContext();

    context.AddAction("Jump").GetValue()
        .OnButton([](Rndr::Trigger, bool) {})
        .Bind(Rndr::Key::Space, Rndr::Trigger::Pressed);

    REQUIRE(context.ContainsAction("Jump"));
}

TEST_CASE("Action management: AddAction with duplicate name reports InvalidArgument", "[input]")
{
    Rndr::InputSystem input_system;
    Rndr::InputContext& context = input_system.GetCurrentContext();

    context.AddAction("Jump").GetValue()
        .OnButton([](Rndr::Trigger, bool) {})
        .Bind(Rndr::Key::Space, Rndr::Trigger::Pressed);

    auto duplicate = context.AddAction("Jump");
    REQUIRE_FALSE(duplicate.HasValue());
    REQUIRE(duplicate.GetError() == Rndr::ErrorCode::InvalidArgument);
}

TEST_CASE("Action management: RemoveAction removes the action", "[input]")
{
    Rndr::InputSystem input_system;
    Rndr::InputContext& context = input_system.GetCurrentContext();

    context.AddAction("Jump").GetValue()
        .OnButton([](Rndr::Trigger, bool) {})
        .Bind(Rndr::Key::Space, Rndr::Trigger::Pressed);

    REQUIRE(context.ContainsAction("Jump"));

    bool removed = context.RemoveAction("Jump");
    REQUIRE(removed);
    REQUIRE_FALSE(context.ContainsAction("Jump"));
}

TEST_CASE("Action management: RemoveAction returns false for non-existent", "[input]")
{
    Rndr::InputSystem input_system;
    Rndr::InputContext& context = input_system.GetCurrentContext();

    bool removed = context.RemoveAction("NonExistent");
    REQUIRE_FALSE(removed);
}

TEST_CASE("Action management: ContainsAction", "[input]")
{
    Rndr::InputSystem input_system;
    Rndr::InputContext& context = input_system.GetCurrentContext();

    REQUIRE_FALSE(context.ContainsAction("Jump"));

    context.AddAction("Jump").GetValue()
        .OnButton([](Rndr::Trigger, bool) {})
        .Bind(Rndr::Key::Space, Rndr::Trigger::Pressed);

    REQUIRE(context.ContainsAction("Jump"));

    context.RemoveAction("Jump");
    REQUIRE_FALSE(context.ContainsAction("Jump"));
}

TEST_CASE("Action management: GetAction returns pointer or nullptr", "[input]")
{
    Rndr::InputSystem input_system;
    Rndr::InputContext& context = input_system.GetCurrentContext();

    REQUIRE(context.GetAction("Jump") == nullptr);

    context.AddAction("Jump").GetValue()
        .OnButton([](Rndr::Trigger, bool) {})
        .Bind(Rndr::Key::Space, Rndr::Trigger::Pressed);

    Rndr::InputAction* action = context.GetAction("Jump");
    REQUIRE(action != nullptr);
    REQUIRE(action->GetName() == Opal::StringUtf8("Jump"));

    context.RemoveAction("Jump");
    REQUIRE(context.GetAction("Jump") == nullptr);
}

// Window Filter //////////////////////////////////////////////////////////////////////////////////

TEST_CASE("Window filter: action with filter only fires for matching window", "[input]")
{
    Rndr::InputSystem input_system;
    Rndr::InputContext& context = input_system.GetCurrentContext();

    bool callback_fired = false;

    context.AddAction("Jump").GetValue()
        .OnButton([&](Rndr::Trigger, bool)
        {
            callback_fired = true;
        })
        .Bind(Rndr::Key::Space, Rndr::Trigger::Pressed)
        .ForWindow(&g_fake_window);

    SECTION("Matching window fires callback")
    {
        input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::Space, false);
        input_system.ProcessSystemEvents(0.0f);

        REQUIRE(callback_fired);
    }

    SECTION("Different window does not fire callback")
    {
        input_system.OnButtonDown(g_fake_window2, Rndr::InputPrimitive::Space, false);
        input_system.ProcessSystemEvents(0.0f);

        REQUIRE_FALSE(callback_fired);
    }
}

TEST_CASE("Window filter: action with no filter fires for any window", "[input]")
{
    Rndr::InputSystem input_system;
    Rndr::InputContext& context = input_system.GetCurrentContext();

    int callback_count = 0;

    context.AddAction("Jump").GetValue()
        .OnButton([&](Rndr::Trigger, bool)
        {
            callback_count++;
        })
        .Bind(Rndr::Key::Space, Rndr::Trigger::Pressed);

    input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::Space, false);
    input_system.ProcessSystemEvents(0.0f);
    REQUIRE(callback_count == 1);

    input_system.OnButtonDown(g_fake_window2, Rndr::InputPrimitive::Space, false);
    input_system.ProcessSystemEvents(0.0f);
    REQUIRE(callback_count == 2);
}

TEST_CASE("Window filter: multiple actions with different window filters", "[input]")
{
    Rndr::InputSystem input_system;
    Rndr::InputContext& context = input_system.GetCurrentContext();

    bool window1_fired = false;
    bool window2_fired = false;

    context.AddAction("JumpW1").GetValue()
        .OnButton([&](Rndr::Trigger, bool)
        {
            window1_fired = true;
        })
        .Bind(Rndr::Key::Space, Rndr::Trigger::Pressed)
        .ForWindow(&g_fake_window);

    context.AddAction("JumpW2").GetValue()
        .OnButton([&](Rndr::Trigger, bool)
        {
            window2_fired = true;
        })
        .Bind(Rndr::Key::Space, Rndr::Trigger::Pressed)
        .ForWindow(&g_fake_window2);

    SECTION("Event from window1 only fires window1 action")
    {
        input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::Space, false);
        input_system.ProcessSystemEvents(0.0f);

        REQUIRE(window1_fired);
        REQUIRE_FALSE(window2_fired);
    }

    SECTION("Event from window2 only fires window2 action")
    {
        input_system.OnButtonDown(g_fake_window2, Rndr::InputPrimitive::Space, false);
        input_system.ProcessSystemEvents(0.0f);

        REQUIRE_FALSE(window1_fired);
        REQUIRE(window2_fired);
    }
}

// Multiple Callback Types Per Action /////////////////////////////////////////////////////////////

TEST_CASE("Multiple callbacks: OnButton and OnMouseButton on same action", "[input]")
{
    Rndr::InputSystem input_system;
    Rndr::InputContext& context = input_system.GetCurrentContext();

    bool button_fired = false;
    bool mouse_button_fired = false;

    context.AddAction("Interact").GetValue()
        .OnButton([&](Rndr::Trigger, bool)
        {
            button_fired = true;
        })
        .OnMouseButton([&](Rndr::MouseButton, Rndr::Trigger, const Rndr::Vector2i&)
        {
            mouse_button_fired = true;
        })
        .Bind(Rndr::Key::E, Rndr::Trigger::Pressed)
        .Bind(Rndr::MouseButton::Left, Rndr::Trigger::Pressed);

    SECTION("Key press fires button callback only")
    {
        input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::E, false);
        input_system.ProcessSystemEvents(0.0f);

        REQUIRE(button_fired);
        REQUIRE_FALSE(mouse_button_fired);
    }

    SECTION("Mouse click fires mouse button callback only")
    {
        input_system.OnMouseButtonDown(g_fake_window, Rndr::InputPrimitive::Mouse_LeftButton, Rndr::Vector2i{0, 0});
        input_system.ProcessSystemEvents(0.0f);

        REQUIRE_FALSE(button_fired);
        REQUIRE(mouse_button_fired);
    }
}

TEST_CASE("Multiple callbacks: OnButton with key and hold bindings", "[input]")
{
    Rndr::InputSystem input_system;
    Rndr::InputContext& context = input_system.GetCurrentContext();

    int callback_count = 0;

    context.AddAction("Interact").GetValue()
        .OnButton([&](Rndr::Trigger, bool)
        {
            callback_count++;
        })
        .Bind(Rndr::Key::E, Rndr::Trigger::Pressed)
        .BindHold(Rndr::Key::F, 0.5f);

    SECTION("Key press fires immediately")
    {
        input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::E, false);
        input_system.ProcessSystemEvents(0.0f);

        REQUIRE(callback_count == 1);
    }

    SECTION("Hold fires after duration")
    {
        input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::F, false);
        input_system.ProcessSystemEvents(0.3f);
        REQUIRE(callback_count == 0);

        input_system.ProcessSystemEvents(0.3f);
        REQUIRE(callback_count == 1);
    }
}

TEST_CASE("Multiple callbacks: OnMousePosition and OnMouseWheel on same action", "[input]")
{
    Rndr::InputSystem input_system;
    Rndr::InputContext& context = input_system.GetCurrentContext();

    bool position_fired = false;
    bool wheel_fired = false;

    context.AddAction("Camera").GetValue()
        .OnMousePosition([&](Rndr::MouseAxis, Rndr::f32)
        {
            position_fired = true;
        })
        .OnMouseWheel([&](Rndr::f32, Rndr::f32)
        {
            wheel_fired = true;
        })
        .Bind(Rndr::MouseAxis::X)
        .Bind(Rndr::MouseAxis::WheelY);

    SECTION("Mouse move fires position callback only")
    {
        input_system.OnMouseMove(g_fake_window, 5.0f, 0.0f, Rndr::Vector2i{});
        input_system.ProcessSystemEvents(0.0f);

        REQUIRE(position_fired);
        REQUIRE_FALSE(wheel_fired);
    }

    SECTION("Mouse wheel fires wheel callback only")
    {
        input_system.OnMouseWheel(g_fake_window, 120.0f, Rndr::Vector2i{0, 0});
        input_system.ProcessSystemEvents(0.0f);

        REQUIRE_FALSE(position_fired);
        REQUIRE(wheel_fired);
    }
}

// Edge Cases /////////////////////////////////////////////////////////////////////////////////////

TEST_CASE("Edge case: ProcessSystemEvents with no actions", "[input]")
{
    Rndr::InputSystem input_system;

    // Queue an event but no actions are registered.
    input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::Space, false);
    input_system.ProcessSystemEvents(0.0f);

    // Should not crash.
    REQUIRE(true);
}

TEST_CASE("Edge case: ProcessSystemEvents with no events", "[input]")
{
    Rndr::InputSystem input_system;
    Rndr::InputContext& context = input_system.GetCurrentContext();

    context.AddAction("Jump").GetValue()
        .OnButton([](Rndr::Trigger, bool) {})
        .Bind(Rndr::Key::Space, Rndr::Trigger::Pressed);

    // No events queued.
    input_system.ProcessSystemEvents(0.0f);
    input_system.ProcessSystemEvents(1.0f);

    // Should not crash.
    REQUIRE(true);
}

TEST_CASE("Edge case: events handled by default context", "[input]")
{
    Rndr::InputSystem input_system;
    Rndr::InputContext& context = input_system.GetCurrentContext();

    bool callback_fired = false;

    context.AddAction("Jump").GetValue()
        .OnButton([&](Rndr::Trigger, bool)
        {
            callback_fired = true;
        })
        .Bind(Rndr::Key::Space, Rndr::Trigger::Pressed);

    // No extra context pushed, default handles it.
    input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::Space, false);
    input_system.ProcessSystemEvents(0.0f);

    REQUIRE(callback_fired);
}

TEST_CASE("Edge case: removing action does not affect other actions", "[input]")
{
    Rndr::InputSystem input_system;
    Rndr::InputContext& context = input_system.GetCurrentContext();

    bool jump_fired = false;
    bool shoot_fired = false;

    context.AddAction("Jump").GetValue()
        .OnButton([&](Rndr::Trigger, bool)
        {
            jump_fired = true;
        })
        .Bind(Rndr::Key::Space, Rndr::Trigger::Pressed);

    context.AddAction("Shoot").GetValue()
        .OnButton([&](Rndr::Trigger, bool)
        {
            shoot_fired = true;
        })
        .Bind(Rndr::Key::F, Rndr::Trigger::Pressed);

    context.RemoveAction("Jump");

    input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::F, false);
    input_system.ProcessSystemEvents(0.0f);

    REQUIRE_FALSE(jump_fired);
    REQUIRE(shoot_fired);
}

TEST_CASE("Edge case: large delta_seconds does not cause issues", "[input]")
{
    Rndr::InputSystem input_system;
    Rndr::InputContext& context = input_system.GetCurrentContext();

    int callback_count = 0;

    context.AddAction("Hold").GetValue()
        .OnButton([&](Rndr::Trigger, bool)
        {
            callback_count++;
        })
        .BindHold(Rndr::Key::E, 0.5f);

    input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::E, false);
    input_system.ProcessSystemEvents(999999.0f);

    // Should fire exactly once, not crash.
    REQUIRE(callback_count == 1);
}

TEST_CASE("Edge case: multiple event types in same frame", "[input]")
{
    Rndr::InputSystem input_system;
    Rndr::InputContext& context = input_system.GetCurrentContext();

    bool key_fired = false;
    bool mouse_button_fired = false;
    bool mouse_move_fired = false;
    bool wheel_fired = false;
    bool text_fired = false;

    context.AddAction("Jump").GetValue()
        .OnButton([&](Rndr::Trigger, bool)
        {
            key_fired = true;
        })
        .Bind(Rndr::Key::Space, Rndr::Trigger::Pressed);

    context.AddAction("Shoot").GetValue()
        .OnMouseButton([&](Rndr::MouseButton, Rndr::Trigger, const Rndr::Vector2i&)
        {
            mouse_button_fired = true;
        })
        .Bind(Rndr::MouseButton::Left, Rndr::Trigger::Pressed);

    context.AddAction("Look").GetValue()
        .OnMousePosition([&](Rndr::MouseAxis, Rndr::f32)
        {
            mouse_move_fired = true;
        })
        .Bind(Rndr::MouseAxis::X);

    context.AddAction("Zoom").GetValue()
        .OnMouseWheel([&](Rndr::f32, Rndr::f32)
        {
            wheel_fired = true;
        })
        .Bind(Rndr::MouseAxis::WheelY);

    context.AddAction("Chat").GetValue()
        .OnText([&](Rndr::uchar32)
        {
            text_fired = true;
        })
        .BindText();

    // Queue all event types in the same frame.
    input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::Space, false);
    input_system.OnMouseButtonDown(g_fake_window, Rndr::InputPrimitive::Mouse_LeftButton, Rndr::Vector2i{0, 0});
    input_system.OnMouseMove(g_fake_window, 5.0f, 0.0f, Rndr::Vector2i{});
    input_system.OnMouseWheel(g_fake_window, 120.0f, Rndr::Vector2i{0, 0});
    input_system.OnCharacter(g_fake_window, U'A', false);
    input_system.ProcessSystemEvents(0.0f);

    REQUIRE(key_fired);
    REQUIRE(mouse_button_fired);
    REQUIRE(mouse_move_fired);
    REQUIRE(wheel_fired);
    REQUIRE(text_fired);
}

TEST_CASE("Gamepad button binding", "[input]")
{
    Rndr::InputSystem input_system;
    Rndr::InputContext& context = input_system.GetCurrentContext();

    bool callback_fired = false;
    Rndr::GamepadButton received_button = Rndr::GamepadButton::B;
    Rndr::Trigger received_trigger = Rndr::Trigger::Released;
    Rndr::u8 received_index = 0xEE;

    context.AddAction("Jump").GetValue()
        .OnGamepadButton([&](Rndr::GamepadButton button, Rndr::Trigger trigger, Rndr::u8 gamepad_index)
        {
            callback_fired = true;
            received_button = button;
            received_trigger = trigger;
            received_index = gamepad_index;
        })
        .Bind(Rndr::GamepadButton::A, Rndr::Trigger::Pressed);

    SECTION("Pressing bound button triggers callback")
    {
        input_system.OnGamepadButtonDown(0, Rndr::GamepadButton::A);
        input_system.ProcessSystemEvents(0.0f);

        REQUIRE(callback_fired);
        REQUIRE(received_button == Rndr::GamepadButton::A);
        REQUIRE(received_trigger == Rndr::Trigger::Pressed);
        REQUIRE(received_index == 0);
    }

    SECTION("Pressing unbound button does not trigger callback")
    {
        input_system.OnGamepadButtonDown(0, Rndr::GamepadButton::B);
        input_system.ProcessSystemEvents(0.0f);

        REQUIRE_FALSE(callback_fired);
    }

    SECTION("Release does not fire a press binding")
    {
        input_system.OnGamepadButtonUp(0, Rndr::GamepadButton::A);
        input_system.ProcessSystemEvents(0.0f);

        REQUIRE_FALSE(callback_fired);
    }
}

TEST_CASE("Gamepad button: release binding fires on release", "[input]")
{
    Rndr::InputSystem input_system;
    Rndr::InputContext& context = input_system.GetCurrentContext();

    Rndr::Trigger received_trigger = Rndr::Trigger::Pressed;
    int callback_count = 0;

    context.AddAction("Release").GetValue()
        .OnGamepadButton([&](Rndr::GamepadButton, Rndr::Trigger trigger, Rndr::u8)
        {
            callback_count++;
            received_trigger = trigger;
        })
        .Bind(Rndr::GamepadButton::Start, Rndr::Trigger::Released);

    input_system.OnGamepadButtonDown(0, Rndr::GamepadButton::Start);
    input_system.OnGamepadButtonUp(0, Rndr::GamepadButton::Start);
    input_system.ProcessSystemEvents(0.0f);

    REQUIRE(callback_count == 1);
    REQUIRE(received_trigger == Rndr::Trigger::Released);
}

TEST_CASE("Gamepad button: binding to a specific index ignores other pads", "[input]")
{
    Rndr::InputSystem input_system;
    Rndr::InputContext& context = input_system.GetCurrentContext();

    int callback_count = 0;
    Rndr::u8 received_index = 0xEE;

    context.AddAction("PlayerTwoJump").GetValue()
        .OnGamepadButton([&](Rndr::GamepadButton, Rndr::Trigger, Rndr::u8 gamepad_index)
        {
            callback_count++;
            received_index = gamepad_index;
        })
        .Bind(Rndr::GamepadButton::A, Rndr::Trigger::Pressed, 1);

    SECTION("Event from the bound pad fires")
    {
        input_system.OnGamepadButtonDown(1, Rndr::GamepadButton::A);
        input_system.ProcessSystemEvents(0.0f);

        REQUIRE(callback_count == 1);
        REQUIRE(received_index == 1);
    }

    SECTION("Event from another pad is ignored")
    {
        input_system.OnGamepadButtonDown(0, Rndr::GamepadButton::A);
        input_system.OnGamepadButtonDown(2, Rndr::GamepadButton::A);
        input_system.ProcessSystemEvents(0.0f);

        REQUIRE(callback_count == 0);
    }
}

TEST_CASE("Gamepad button: default binding matches any pad", "[input]")
{
    Rndr::InputSystem input_system;
    Rndr::InputContext& context = input_system.GetCurrentContext();

    int callback_count = 0;

    // No gamepad index given, so the binding defaults to k_any_gamepad.
    context.AddAction("Jump").GetValue()
        .OnGamepadButton([&](Rndr::GamepadButton, Rndr::Trigger, Rndr::u8)
        {
            callback_count++;
        })
        .Bind(Rndr::GamepadButton::A, Rndr::Trigger::Pressed);

    input_system.OnGamepadButtonDown(0, Rndr::GamepadButton::A);
    input_system.OnGamepadButtonDown(3, Rndr::GamepadButton::A);
    input_system.ProcessSystemEvents(0.0f);

    REQUIRE(callback_count == 2);
}

TEST_CASE("Gamepad axis: dead zone gates and rescales the value", "[input]")
{
    Rndr::InputSystem input_system;
    Rndr::InputContext& context = input_system.GetCurrentContext();

    int callback_count = 0;
    Rndr::f32 received_value = -99.0f;
    Rndr::GamepadAxis received_axis = Rndr::GamepadAxis::RightStickY;

    // Powers of two keep the rescale exact, so the expected value needs no epsilon.
    input_system.SetDefaultDeadZone(0.5f);

    context.AddAction("MoveX").GetValue()
        .OnGamepadAxis([&](Rndr::GamepadAxis axis, Rndr::f32 value, Rndr::u8)
        {
            callback_count++;
            received_value = value;
            received_axis = axis;
        })
        .Bind(Rndr::GamepadAxis::LeftStickX);

    SECTION("Value inside the dead zone is not dispatched")
    {
        input_system.OnGamepadAxis(0, Rndr::GamepadAxis::LeftStickX, 0.25f);
        input_system.ProcessSystemEvents(0.0f);

        REQUIRE(callback_count == 0);
    }

    SECTION("Value exactly at the dead zone edge is not dispatched")
    {
        input_system.OnGamepadAxis(0, Rndr::GamepadAxis::LeftStickX, 0.5f);
        input_system.ProcessSystemEvents(0.0f);

        REQUIRE(callback_count == 0);
    }

    SECTION("Value outside the dead zone is rescaled onto [0, 1]")
    {
        input_system.OnGamepadAxis(0, Rndr::GamepadAxis::LeftStickX, 0.75f);
        input_system.ProcessSystemEvents(0.0f);

        REQUIRE(callback_count == 1);
        REQUIRE(received_axis == Rndr::GamepadAxis::LeftStickX);
        REQUIRE(received_value == 0.5f);
    }

    SECTION("Full deflection still reports 1")
    {
        input_system.OnGamepadAxis(0, Rndr::GamepadAxis::LeftStickX, 1.0f);
        input_system.ProcessSystemEvents(0.0f);

        REQUIRE(callback_count == 1);
        REQUIRE(received_value == 1.0f);
    }

    SECTION("Negative value keeps its sign")
    {
        input_system.OnGamepadAxis(0, Rndr::GamepadAxis::LeftStickX, -0.75f);
        input_system.ProcessSystemEvents(0.0f);

        REQUIRE(callback_count == 1);
        REQUIRE(received_value == -0.5f);
    }

    SECTION("Unbound axis is ignored")
    {
        input_system.OnGamepadAxis(0, Rndr::GamepadAxis::RightStickX, 0.75f);
        input_system.ProcessSystemEvents(0.0f);

        REQUIRE(callback_count == 0);
    }
}

TEST_CASE("Gamepad axis: rescale with the default dead zone", "[input]")
{
    Rndr::InputSystem input_system;
    Rndr::InputContext& context = input_system.GetCurrentContext();

    Rndr::f32 received_value = -99.0f;

    context.AddAction("MoveX").GetValue()
        .OnGamepadAxis([&](Rndr::GamepadAxis, Rndr::f32 value, Rndr::u8)
        {
            received_value = value;
        })
        .Bind(Rndr::GamepadAxis::LeftStickX);

    // Default dead zone is 0.2, so 0.6 sits halfway through the live range.
    input_system.OnGamepadAxis(0, Rndr::GamepadAxis::LeftStickX, 0.6f);
    input_system.ProcessSystemEvents(0.0f);

    REQUIRE(received_value == Catch::Approx(0.5f));
}

TEST_CASE("Gamepad axis: per-binding dead zone overrides the system default", "[input]")
{
    Rndr::InputSystem input_system;
    Rndr::InputContext& context = input_system.GetCurrentContext();

    input_system.SetDefaultDeadZone(0.5f);

    int callback_count = 0;
    Rndr::f32 received_value = -99.0f;

    context.AddAction("Aim").GetValue()
        .OnGamepadAxis([&](Rndr::GamepadAxis, Rndr::f32 value, Rndr::u8)
        {
            callback_count++;
            received_value = value;
        })
        .Bind(Rndr::GamepadAxis::RightStickX, 0.25f);

    // Inside the system default but outside the binding's own dead zone.
    input_system.OnGamepadAxis(0, Rndr::GamepadAxis::RightStickX, 0.5f);
    input_system.ProcessSystemEvents(0.0f);

    REQUIRE(callback_count == 1);
    REQUIRE(received_value == Catch::Approx(1.0f / 3.0f));
}

TEST_CASE("Gamepad axis: negative dead zone falls back to the system default", "[input]")
{
    Rndr::InputSystem input_system;
    Rndr::InputContext& context = input_system.GetCurrentContext();

    input_system.SetDefaultDeadZone(0.5f);

    int callback_count = 0;

    context.AddAction("MoveY").GetValue()
        .OnGamepadAxis([&](Rndr::GamepadAxis, Rndr::f32, Rndr::u8)
        {
            callback_count++;
        })
        .Bind(Rndr::GamepadAxis::LeftStickY, -1.0f);

    input_system.OnGamepadAxis(0, Rndr::GamepadAxis::LeftStickY, 0.25f);
    input_system.ProcessSystemEvents(0.0f);
    REQUIRE(callback_count == 0);

    input_system.OnGamepadAxis(0, Rndr::GamepadAxis::LeftStickY, 0.75f);
    input_system.ProcessSystemEvents(0.0f);
    REQUIRE(callback_count == 1);
}

TEST_CASE("Gamepad axis: returning to center reports zero exactly once", "[input]")
{
    Rndr::InputSystem input_system;
    Rndr::InputContext& context = input_system.GetCurrentContext();

    input_system.SetDefaultDeadZone(0.5f);

    int callback_count = 0;
    Rndr::f32 received_value = -99.0f;

    context.AddAction("MoveX").GetValue()
        .OnGamepadAxis([&](Rndr::GamepadAxis, Rndr::f32 value, Rndr::u8)
        {
            callback_count++;
            received_value = value;
        })
        .Bind(Rndr::GamepadAxis::LeftStickX);

    input_system.OnGamepadAxis(0, Rndr::GamepadAxis::LeftStickX, 0.75f);
    input_system.ProcessSystemEvents(0.0f);
    REQUIRE(callback_count == 1);
    REQUIRE(received_value == 0.5f);

    // Stick released. The raw value lands inside the dead zone, which still has to report a single
    // zero so whatever the callback drives actually stops.
    input_system.OnGamepadAxis(0, Rndr::GamepadAxis::LeftStickX, 0.1f);
    input_system.ProcessSystemEvents(0.0f);
    REQUIRE(callback_count == 2);
    REQUIRE(received_value == 0.0f);

    // Further events inside the dead zone are silent.
    input_system.OnGamepadAxis(0, Rndr::GamepadAxis::LeftStickX, 0.05f);
    input_system.OnGamepadAxis(0, Rndr::GamepadAxis::LeftStickX, 0.0f);
    input_system.ProcessSystemEvents(0.0f);
    REQUIRE(callback_count == 2);
}

TEST_CASE("Gamepad axis: each pad returns to center on its own", "[input]")
{
    Rndr::InputSystem input_system;
    Rndr::InputContext& context = input_system.GetCurrentContext();

    input_system.SetDefaultDeadZone(0.5f);

    int callback_counts[2] = {};
    Rndr::f32 received_values[2] = {-99.0f, -99.0f};

    context.AddAction("MoveX").GetValue()
        .OnGamepadAxis([&](Rndr::GamepadAxis, Rndr::f32 value, Rndr::u8 gamepad_index)
        {
            callback_counts[gamepad_index]++;
            received_values[gamepad_index] = value;
        })
        .Bind(Rndr::GamepadAxis::LeftStickX);

    input_system.OnGamepadAxis(0, Rndr::GamepadAxis::LeftStickX, 1.0f);
    input_system.OnGamepadAxis(1, Rndr::GamepadAxis::LeftStickX, 0.25f);
    input_system.ProcessSystemEvents(0.0f);
    REQUIRE(callback_counts[0] == 1);
    REQUIRE(received_values[0] == 1.0f);
    REQUIRE(callback_counts[1] == 0);

    input_system.OnGamepadAxis(1, Rndr::GamepadAxis::LeftStickX, 0.75f);
    input_system.OnGamepadAxis(0, Rndr::GamepadAxis::LeftStickX, 0.0f);
    input_system.ProcessSystemEvents(0.0f);
    REQUIRE(callback_counts[0] == 2);
    REQUIRE(received_values[0] == 0.0f);
    REQUIRE(received_values[1] == 0.5f);

    input_system.OnGamepadAxis(1, Rndr::GamepadAxis::LeftStickX, 0.0f);
    input_system.ProcessSystemEvents(0.0f);
    REQUIRE(callback_counts[0] == 2);
    REQUIRE(callback_counts[1] == 2);
    REQUIRE(received_values[1] == 0.0f);
}

TEST_CASE("Gamepad axis: binding to a specific index ignores other pads", "[input]")
{
    Rndr::InputSystem input_system;
    Rndr::InputContext& context = input_system.GetCurrentContext();

    int callback_count = 0;

    context.AddAction("PlayerTwoMove").GetValue()
        .OnGamepadAxis([&](Rndr::GamepadAxis, Rndr::f32, Rndr::u8)
        {
            callback_count++;
        })
        .Bind(Rndr::GamepadAxis::LeftStickX, -1.0f, 1);

    input_system.OnGamepadAxis(0, Rndr::GamepadAxis::LeftStickX, 0.9f);
    input_system.ProcessSystemEvents(0.0f);
    REQUIRE(callback_count == 0);

    input_system.OnGamepadAxis(1, Rndr::GamepadAxis::LeftStickX, 0.9f);
    input_system.ProcessSystemEvents(0.0f);
    REQUIRE(callback_count == 1);
}

TEST_CASE("Gamepad trigger: bindable as both a button and an axis", "[input]")
{
    Rndr::InputSystem input_system;
    Rndr::InputContext& context = input_system.GetCurrentContext();

    bool button_fired = false;
    Rndr::f32 axis_value = -99.0f;

    context.AddAction("Shoot").GetValue()
        .OnGamepadButton([&](Rndr::GamepadButton, Rndr::Trigger, Rndr::u8)
        {
            button_fired = true;
        })
        .Bind(Rndr::GamepadButton::RightTrigger, Rndr::Trigger::Pressed);

    context.AddAction("ShootPressure").GetValue()
        .OnGamepadAxis([&](Rndr::GamepadAxis, Rndr::f32 value, Rndr::u8)
        {
            axis_value = value;
        })
        .Bind(Rndr::GamepadAxis::RightTrigger, 0.5f);

    // The platform layer reports a pulled trigger both ways in the same sample.
    input_system.OnGamepadButtonDown(0, Rndr::GamepadButton::RightTrigger);
    input_system.OnGamepadAxis(0, Rndr::GamepadAxis::RightTrigger, 0.75f);
    input_system.ProcessSystemEvents(0.0f);

    REQUIRE(button_fired);
    REQUIRE(axis_value == 0.5f);
}

TEST_CASE("Gamepad: context stack consumes and propagates", "[input]")
{
    Rndr::InputSystem input_system;
    Rndr::InputContext& default_context = input_system.GetCurrentContext();

    bool default_fired = false;
    default_context.AddAction("Jump").GetValue()
        .OnGamepadButton([&](Rndr::GamepadButton, Rndr::Trigger, Rndr::u8)
        {
            default_fired = true;
        })
        .Bind(Rndr::GamepadButton::A, Rndr::Trigger::Pressed);

    Rndr::InputContext menu_context(Opal::StringUtf8("Menu"));
    bool menu_fired = false;
    menu_context.AddAction("Confirm").GetValue()
        .OnGamepadButton([&](Rndr::GamepadButton, Rndr::Trigger, Rndr::u8)
        {
            menu_fired = true;
        })
        .Bind(Rndr::GamepadButton::A, Rndr::Trigger::Pressed);

    input_system.PushContext(menu_context);

    SECTION("Top context consumes the event")
    {
        input_system.OnGamepadButtonDown(0, Rndr::GamepadButton::A);
        input_system.ProcessSystemEvents(0.0f);

        REQUIRE(menu_fired);
        REQUIRE_FALSE(default_fired);
    }

    SECTION("Unhandled event falls through to the lower context")
    {
        menu_context.RemoveAction("Confirm");

        input_system.OnGamepadButtonDown(0, Rndr::GamepadButton::A);
        input_system.ProcessSystemEvents(0.0f);

        REQUIRE(default_fired);
    }

    SECTION("Disabled context is skipped")
    {
        menu_context.SetEnabled(false);

        input_system.OnGamepadButtonDown(0, Rndr::GamepadButton::A);
        input_system.ProcessSystemEvents(0.0f);

        REQUIRE_FALSE(menu_fired);
        REQUIRE(default_fired);
    }
}

TEST_CASE("Gamepad: events ignore the window filter", "[input]")
{
    Rndr::InputSystem input_system;
    Rndr::InputContext& context = input_system.GetCurrentContext();

    bool button_fired = false;
    bool axis_fired = false;

    // Gamepad events carry no window, so a window filter has nothing to match against.
    context.AddAction("Jump").GetValue()
        .OnGamepadButton([&](Rndr::GamepadButton, Rndr::Trigger, Rndr::u8)
        {
            button_fired = true;
        })
        .Bind(Rndr::GamepadButton::A, Rndr::Trigger::Pressed)
        .ForWindow(&g_fake_window);

    context.AddAction("Move").GetValue()
        .OnGamepadAxis([&](Rndr::GamepadAxis, Rndr::f32, Rndr::u8)
        {
            axis_fired = true;
        })
        .Bind(Rndr::GamepadAxis::LeftStickX)
        .ForWindow(&g_fake_window2);

    input_system.OnGamepadButtonDown(0, Rndr::GamepadButton::A);
    input_system.OnGamepadAxis(0, Rndr::GamepadAxis::LeftStickX, 0.9f);
    input_system.ProcessSystemEvents(0.0f);

    REQUIRE(button_fired);
    REQUIRE(axis_fired);
}

TEST_CASE("Multiple callbacks: OnButton and OnGamepadButton on same action", "[input]")
{
    Rndr::InputSystem input_system;
    Rndr::InputContext& context = input_system.GetCurrentContext();

    bool key_fired = false;
    bool gamepad_fired = false;

    context.AddAction("Jump").GetValue()
        .OnButton([&](Rndr::Trigger, bool)
        {
            key_fired = true;
        })
        .OnGamepadButton([&](Rndr::GamepadButton, Rndr::Trigger, Rndr::u8)
        {
            gamepad_fired = true;
        })
        .Bind(Rndr::Key::Space, Rndr::Trigger::Pressed)
        .Bind(Rndr::GamepadButton::A, Rndr::Trigger::Pressed);

    input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::Space, false);
    input_system.OnGamepadButtonDown(0, Rndr::GamepadButton::A);
    input_system.ProcessSystemEvents(0.0f);

    REQUIRE(key_fired);
    REQUIRE(gamepad_fired);
}

TEST_CASE("Any key binding reports each key with its trigger", "[input]")
{
    Rndr::InputSystem input_system;
    Rndr::InputContext& context = input_system.GetCurrentContext();

    int call_count = 0;
    Rndr::Key received_key = Rndr::Key::Space;
    Rndr::Trigger received_trigger = Rndr::Trigger::Released;
    bool received_is_repeat = false;

    context.AddAction("Keys").GetValue()
        .OnKey([&](Rndr::Key key, Rndr::Trigger trigger, bool is_repeat)
        {
            ++call_count;
            received_key = key;
            received_trigger = trigger;
            received_is_repeat = is_repeat;
        })
        .BindAnyKey();

    SECTION("A press names the key")
    {
        input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::W, false);
        input_system.ProcessSystemEvents(0.0f);

        REQUIRE(call_count == 1);
        REQUIRE(received_key == Rndr::Key::W);
        REQUIRE(received_trigger == Rndr::Trigger::Pressed);
        REQUIRE_FALSE(received_is_repeat);
    }

    SECTION("A release names the key")
    {
        input_system.OnButtonUp(g_fake_window, Rndr::InputPrimitive::W, false);
        input_system.ProcessSystemEvents(0.0f);

        REQUIRE(call_count == 1);
        REQUIRE(received_key == Rndr::Key::W);
        REQUIRE(received_trigger == Rndr::Trigger::Released);
    }

    SECTION("A repeated press passes is_repeat")
    {
        input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::Space, true);
        input_system.ProcessSystemEvents(0.0f);

        REQUIRE(call_count == 1);
        REQUIRE(received_key == Rndr::Key::Space);
        REQUIRE(received_is_repeat);
    }

    SECTION("Every event of a frame is reported, in order")
    {
        input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::W, false);
        input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::Space, false);
        input_system.OnButtonUp(g_fake_window, Rndr::InputPrimitive::W, false);
        input_system.ProcessSystemEvents(0.0f);

        REQUIRE(call_count == 3);
        REQUIRE(received_key == Rndr::Key::W);
        REQUIRE(received_trigger == Rndr::Trigger::Released);
    }

    SECTION("A held modifier does not stop it, and the modifier is a key too")
    {
        input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::LeftShift, false);
        input_system.ProcessSystemEvents(0.0f);

        REQUIRE(call_count == 1);
        REQUIRE(received_key == Rndr::Key::LeftShift);

        input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::W, false);
        input_system.ProcessSystemEvents(0.0f);

        REQUIRE(call_count == 2);
        REQUIRE(received_key == Rndr::Key::W);
    }

    SECTION("Mouse buttons and characters are not keys")
    {
        input_system.OnMouseButtonDown(g_fake_window, Rndr::InputPrimitive::Mouse_LeftButton, Rndr::Vector2i{0, 0});
        input_system.OnCharacter(g_fake_window, U'w', false);
        input_system.ProcessSystemEvents(0.0f);

        REQUIRE(call_count == 0);
    }
}

TEST_CASE("Any key binding consumes keys from lower contexts", "[input]")
{
    Rndr::InputSystem input_system;
    Rndr::InputContext& default_ctx = input_system.GetCurrentContext();

    bool default_fired = false;
    default_ctx.AddAction("Jump").GetValue()
        .OnButton([&](Rndr::Trigger, bool)
        {
            default_fired = true;
        })
        .Bind(Rndr::Key::Space, Rndr::Trigger::Pressed);

    int top_call_count = 0;
    Rndr::InputContext top_context(Opal::StringUtf8("Top"));
    top_context.AddAction("Keys").GetValue()
        .OnKey([&](Rndr::Key, Rndr::Trigger, bool)
        {
            ++top_call_count;
        })
        .BindAnyKey();
    input_system.PushContext(top_context);

    SECTION("While enabled it takes the key")
    {
        input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::Space, false);
        input_system.ProcessSystemEvents(0.0f);

        REQUIRE(top_call_count == 1);
        REQUIRE_FALSE(default_fired);
    }

    SECTION("While disabled it gets nothing and the key goes on")
    {
        top_context.SetEnabled(false);

        input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::Space, false);
        input_system.ProcessSystemEvents(0.0f);

        REQUIRE(top_call_count == 0);
        REQUIRE(default_fired);
    }

    SECTION("A release while disabled is not reported after it is enabled again")
    {
        input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::W, false);
        input_system.ProcessSystemEvents(0.0f);
        REQUIRE(top_call_count == 1);

        top_context.SetEnabled(false);
        input_system.OnButtonUp(g_fake_window, Rndr::InputPrimitive::W, false);
        input_system.ProcessSystemEvents(0.0f);

        top_context.SetEnabled(true);
        input_system.ProcessSystemEvents(0.0f);

        REQUIRE(top_call_count == 1);
    }
}

TEST_CASE("Any key binding with a button callback fires for every key", "[input]")
{
    Rndr::InputSystem input_system;
    Rndr::InputContext& context = input_system.GetCurrentContext();

    int press_count = 0;
    int release_count = 0;
    context.AddAction("AnyKey").GetValue()
        .OnButton([&](Rndr::Trigger trigger, bool)
        {
            if (trigger == Rndr::Trigger::Pressed)
            {
                ++press_count;
            }
            else
            {
                ++release_count;
            }
        })
        .BindAnyKey();

    input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::W, false);
    input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::Space, false);
    input_system.OnButtonUp(g_fake_window, Rndr::InputPrimitive::W, false);
    input_system.ProcessSystemEvents(0.0f);

    REQUIRE(press_count == 2);
    REQUIRE(release_count == 1);
}

TEST_CASE("Any key binding respects the window filter", "[input]")
{
    Rndr::InputSystem input_system;
    Rndr::InputContext& context = input_system.GetCurrentContext();

    int call_count = 0;
    context.AddAction("Keys").GetValue()
        .OnKey([&](Rndr::Key, Rndr::Trigger, bool)
        {
            ++call_count;
        })
        .BindAnyKey()
        .ForWindow(&g_fake_window);

    input_system.OnButtonDown(g_fake_window2, Rndr::InputPrimitive::W, false);
    input_system.ProcessSystemEvents(0.0f);
    REQUIRE(call_count == 0);

    input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::W, false);
    input_system.ProcessSystemEvents(0.0f);
    REQUIRE(call_count == 1);
}

TEST_CASE("Key callback names the key of a key binding", "[input]")
{
    Rndr::InputSystem input_system;
    Rndr::InputContext& context = input_system.GetCurrentContext();

    int call_count = 0;
    Rndr::Key received_key = Rndr::Key::Space;

    context.AddAction("Move").GetValue()
        .OnKey([&](Rndr::Key key, Rndr::Trigger, bool)
        {
            ++call_count;
            received_key = key;
        })
        .Bind(Rndr::Key::W, Rndr::Trigger::Pressed)
        .Bind(Rndr::Key::S, Rndr::Trigger::Pressed);

    SECTION("A bound key is named")
    {
        input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::S, false);
        input_system.ProcessSystemEvents(0.0f);

        REQUIRE(call_count == 1);
        REQUIRE(received_key == Rndr::Key::S);
    }

    SECTION("A key that is not bound is not reported")
    {
        input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::A, false);
        input_system.ProcessSystemEvents(0.0f);

        REQUIRE(call_count == 0);
    }

    SECTION("The trigger of the binding still filters")
    {
        input_system.OnButtonUp(g_fake_window, Rndr::InputPrimitive::W, false);
        input_system.ProcessSystemEvents(0.0f);

        REQUIRE(call_count == 0);
    }
}

TEST_CASE("Multiple callbacks: OnButton and OnKey on same action", "[input]")
{
    Rndr::InputSystem input_system;
    Rndr::InputContext& context = input_system.GetCurrentContext();

    int button_count = 0;
    int key_count = 0;
    Rndr::Key received_key = Rndr::Key::Space;

    context.AddAction("Jump").GetValue()
        .OnButton([&](Rndr::Trigger, bool)
        {
            ++button_count;
        })
        .OnKey([&](Rndr::Key key, Rndr::Trigger, bool)
        {
            ++key_count;
            received_key = key;
        })
        .Bind(Rndr::Key::W, Rndr::Trigger::Pressed);

    input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::W, false);
    input_system.ProcessSystemEvents(0.0f);

    REQUIRE(button_count == 1);
    REQUIRE(key_count == 1);
    REQUIRE(received_key == Rndr::Key::W);
}

TEST_CASE("Polled action: a key press and release", "[input]")
{
    Rndr::InputSystem input_system;
    Rndr::InputContext& context = input_system.GetCurrentContext();
    context.AddAction("Up").GetValue().Bind(Rndr::Key::W, Rndr::Trigger::Pressed);
    const Rndr::InputAction* up = context.GetAction("Up");

    REQUIRE_FALSE(up->IsDown());
    REQUIRE_FALSE(up->WasPressed());
    REQUIRE_FALSE(up->WasReleased());

    input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::W, false);
    REQUIRE_FALSE(up->IsDown());
    input_system.ProcessSystemEvents(0.0f);
    REQUIRE(up->IsDown());
    REQUIRE(up->WasPressed());
    REQUIRE_FALSE(up->WasReleased());

    input_system.ProcessSystemEvents(0.0f);
    REQUIRE(up->IsDown());
    REQUIRE_FALSE(up->WasPressed());
    REQUIRE_FALSE(up->WasReleased());

    input_system.OnButtonUp(g_fake_window, Rndr::InputPrimitive::W, false);
    input_system.ProcessSystemEvents(0.0f);
    REQUIRE_FALSE(up->IsDown());
    REQUIRE_FALSE(up->WasPressed());
    REQUIRE(up->WasReleased());

    input_system.ProcessSystemEvents(0.0f);
    REQUIRE_FALSE(up->WasReleased());
}

TEST_CASE("Polled action: a tap within one frame reports both edges", "[input]")
{
    Rndr::InputSystem input_system;
    Rndr::InputContext& context = input_system.GetCurrentContext();
    context.AddAction("Up").GetValue().Bind(Rndr::Key::W, Rndr::Trigger::Pressed);
    const Rndr::InputAction* up = context.GetAction("Up");

    input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::W, false);
    input_system.OnButtonUp(g_fake_window, Rndr::InputPrimitive::W, false);
    input_system.ProcessSystemEvents(0.0f);

    REQUIRE_FALSE(up->IsDown());
    REQUIRE(up->WasPressed());
    REQUIRE(up->WasReleased());
}

TEST_CASE("Polled action: the trigger of a binding does not change the state", "[input]")
{
    Rndr::InputSystem input_system;
    Rndr::InputContext& context = input_system.GetCurrentContext();
    int callback_count = 0;
    context.AddAction("Up").GetValue()
        .OnButton([&](Rndr::Trigger, bool)
        {
            ++callback_count;
        })
        .Bind(Rndr::Key::W, Rndr::Trigger::Released);
    const Rndr::InputAction* up = context.GetAction("Up");

    input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::W, false);
    input_system.ProcessSystemEvents(0.0f);
    REQUIRE(up->IsDown());
    REQUIRE(callback_count == 0);

    input_system.OnButtonUp(g_fake_window, Rndr::InputPrimitive::W, false);
    input_system.ProcessSystemEvents(0.0f);
    REQUIRE_FALSE(up->IsDown());
    REQUIRE(callback_count == 1);
}

TEST_CASE("Polled action: two keys held are one press", "[input]")
{
    Rndr::InputSystem input_system;
    Rndr::InputContext& context = input_system.GetCurrentContext();
    context.AddAction("Up").GetValue()
        .Bind(Rndr::Key::W, Rndr::Trigger::Pressed)
        .Bind(Rndr::Key::UpArrow, Rndr::Trigger::Pressed);
    const Rndr::InputAction* up = context.GetAction("Up");

    input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::W, false);
    input_system.ProcessSystemEvents(0.0f);
    REQUIRE(up->WasPressed());

    input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::UpArrow, false);
    input_system.ProcessSystemEvents(0.0f);
    REQUIRE(up->IsDown());
    REQUIRE_FALSE(up->WasPressed());

    input_system.OnButtonUp(g_fake_window, Rndr::InputPrimitive::W, false);
    input_system.ProcessSystemEvents(0.0f);
    REQUIRE(up->IsDown());
    REQUIRE_FALSE(up->WasReleased());

    input_system.OnButtonUp(g_fake_window, Rndr::InputPrimitive::UpArrow, false);
    input_system.ProcessSystemEvents(0.0f);
    REQUIRE_FALSE(up->IsDown());
    REQUIRE(up->WasReleased());
}

TEST_CASE("Polled action: a repeated press is not a press", "[input]")
{
    Rndr::InputSystem input_system;
    Rndr::InputContext& context = input_system.GetCurrentContext();
    context.AddAction("Up").GetValue().Bind(Rndr::Key::W, Rndr::Trigger::Pressed);
    const Rndr::InputAction* up = context.GetAction("Up");

    SECTION("While the key is down")
    {
        input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::W, false);
        input_system.ProcessSystemEvents(0.0f);
        input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::W, true);
        input_system.ProcessSystemEvents(0.0f);

        REQUIRE(up->IsDown());
        REQUIRE_FALSE(up->WasPressed());
        REQUIRE_FALSE(up->WasReleased());
    }

    SECTION("When the action never saw the first press")
    {
        input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::W, true);
        input_system.ProcessSystemEvents(0.0f);

        REQUIRE_FALSE(up->IsDown());
        REQUIRE_FALSE(up->WasPressed());
    }
}

TEST_CASE("Polled action: a modifier is needed for the press only", "[input]")
{
    Rndr::InputSystem input_system;
    Rndr::InputContext& context = input_system.GetCurrentContext();
    context.AddAction("Save").GetValue().Bind(Rndr::Key::S, Rndr::Trigger::Pressed, Rndr::Modifiers::Ctrl);
    const Rndr::InputAction* save = context.GetAction("Save");

    input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::S, false);
    input_system.ProcessSystemEvents(0.0f);
    REQUIRE_FALSE(save->IsDown());
    input_system.OnButtonUp(g_fake_window, Rndr::InputPrimitive::S, false);
    input_system.ProcessSystemEvents(0.0f);

    input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::LeftCtrl, false);
    input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::S, false);
    input_system.ProcessSystemEvents(0.0f);
    REQUIRE(save->IsDown());

    input_system.OnButtonUp(g_fake_window, Rndr::InputPrimitive::LeftCtrl, false);
    input_system.ProcessSystemEvents(0.0f);
    REQUIRE(save->IsDown());

    input_system.OnButtonUp(g_fake_window, Rndr::InputPrimitive::S, false);
    input_system.ProcessSystemEvents(0.0f);
    REQUIRE_FALSE(save->IsDown());
    REQUIRE(save->WasReleased());
}

TEST_CASE("Polled action: a mouse button", "[input]")
{
    Rndr::InputSystem input_system;
    Rndr::InputContext& context = input_system.GetCurrentContext();
    context.AddAction("Fire").GetValue().Bind(Rndr::MouseButton::Left, Rndr::Trigger::Pressed);
    const Rndr::InputAction* fire = context.GetAction("Fire");

    input_system.OnMouseButtonDown(g_fake_window, Rndr::InputPrimitive::Mouse_RightButton, Rndr::Vector2i{0, 0});
    input_system.ProcessSystemEvents(0.0f);
    REQUIRE_FALSE(fire->IsDown());

    input_system.OnMouseButtonDown(g_fake_window, Rndr::InputPrimitive::Mouse_LeftButton, Rndr::Vector2i{0, 0});
    input_system.ProcessSystemEvents(0.0f);
    REQUIRE(fire->IsDown());
    REQUIRE(fire->WasPressed());

    SECTION("A release ends it")
    {
        input_system.OnMouseButtonUp(g_fake_window, Rndr::InputPrimitive::Mouse_LeftButton, Rndr::Vector2i{0, 0});
        input_system.ProcessSystemEvents(0.0f);
        REQUIRE_FALSE(fire->IsDown());
        REQUIRE(fire->WasReleased());
    }

    SECTION("A second press whose release was never reported is a press")
    {
        input_system.ProcessSystemEvents(0.0f);
        input_system.OnMouseButtonDown(g_fake_window, Rndr::InputPrimitive::Mouse_LeftButton, Rndr::Vector2i{0, 0});
        input_system.ProcessSystemEvents(0.0f);
        REQUIRE(fire->IsDown());
        REQUIRE(fire->WasPressed());
        REQUIRE(fire->WasReleased());
    }
}

TEST_CASE("Polled action: a gamepad button on two pads", "[input]")
{
    Rndr::InputSystem input_system;
    Rndr::InputContext& context = input_system.GetCurrentContext();
    context.AddAction("Jump").GetValue().Bind(Rndr::GamepadButton::A, Rndr::Trigger::Pressed);
    context.AddAction("JumpTwo").GetValue().Bind(Rndr::GamepadButton::B, Rndr::Trigger::Pressed, 1);
    const Rndr::InputAction* jump = context.GetAction("Jump");
    const Rndr::InputAction* jump_two = context.GetAction("JumpTwo");

    input_system.OnGamepadButtonDown(0, Rndr::GamepadButton::A);
    input_system.ProcessSystemEvents(0.0f);
    REQUIRE(jump->WasPressed());

    input_system.OnGamepadButtonDown(1, Rndr::GamepadButton::A);
    input_system.ProcessSystemEvents(0.0f);
    REQUIRE_FALSE(jump->WasPressed());

    input_system.OnGamepadButtonUp(0, Rndr::GamepadButton::A);
    input_system.ProcessSystemEvents(0.0f);
    REQUIRE(jump->IsDown());

    input_system.OnGamepadButtonUp(1, Rndr::GamepadButton::A);
    input_system.ProcessSystemEvents(0.0f);
    REQUIRE_FALSE(jump->IsDown());
    REQUIRE(jump->WasReleased());

    input_system.OnGamepadButtonDown(0, Rndr::GamepadButton::B);
    input_system.ProcessSystemEvents(0.0f);
    REQUIRE_FALSE(jump_two->IsDown());
    input_system.OnGamepadButtonDown(1, Rndr::GamepadButton::B);
    input_system.ProcessSystemEvents(0.0f);
    REQUIRE(jump_two->IsDown());
}

TEST_CASE("Polled action: a hold is down once its duration has passed", "[input]")
{
    Rndr::InputSystem input_system;
    Rndr::InputContext& context = input_system.GetCurrentContext();
    context.AddAction("Open").GetValue().BindHold(Rndr::Key::E, 0.5f);
    const Rndr::InputAction* open = context.GetAction("Open");

    input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::E, false);
    input_system.ProcessSystemEvents(0.3f);
    REQUIRE_FALSE(open->IsDown());

    input_system.ProcessSystemEvents(0.3f);
    REQUIRE(open->IsDown());
    REQUIRE(open->WasPressed());

    input_system.ProcessSystemEvents(0.3f);
    REQUIRE(open->IsDown());
    REQUIRE_FALSE(open->WasPressed());

    input_system.OnButtonUp(g_fake_window, Rndr::InputPrimitive::E, false);
    input_system.ProcessSystemEvents(0.3f);
    REQUIRE_FALSE(open->IsDown());
    REQUIRE(open->WasReleased());
}

TEST_CASE("Polled action: a combo is down until its last key is released", "[input]")
{
    Rndr::InputSystem input_system;
    Rndr::InputContext& context = input_system.GetCurrentContext();
    Rndr::Key keys[] = {Rndr::Key::A, Rndr::Key::B};
    context.AddAction("Special").GetValue().BindCombo(keys, 0.5f);
    const Rndr::InputAction* special = context.GetAction("Special");

    input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::A, false);
    input_system.ProcessSystemEvents(0.1f);
    REQUIRE_FALSE(special->IsDown());

    input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::B, false);
    input_system.ProcessSystemEvents(0.1f);
    REQUIRE(special->IsDown());
    REQUIRE(special->WasPressed());

    input_system.OnButtonUp(g_fake_window, Rndr::InputPrimitive::A, false);
    input_system.ProcessSystemEvents(0.1f);
    REQUIRE(special->IsDown());

    input_system.OnButtonUp(g_fake_window, Rndr::InputPrimitive::B, false);
    input_system.ProcessSystemEvents(0.1f);
    REQUIRE_FALSE(special->IsDown());
    REQUIRE(special->WasReleased());
}

TEST_CASE("Polled action: any key is down while one key is", "[input]")
{
    Rndr::InputSystem input_system;
    Rndr::InputContext& context = input_system.GetCurrentContext();
    context.AddAction("Any").GetValue().BindAnyKey();
    const Rndr::InputAction* any = context.GetAction("Any");

    input_system.OnButtonUp(g_fake_window, Rndr::InputPrimitive::Space, false);
    input_system.ProcessSystemEvents(0.0f);
    REQUIRE_FALSE(any->IsDown());
    REQUIRE_FALSE(any->WasReleased());

    input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::Backspace, false);
    input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::Apostrophe, false);
    input_system.ProcessSystemEvents(0.0f);
    REQUIRE(any->IsDown());

    input_system.OnButtonUp(g_fake_window, Rndr::InputPrimitive::Backspace, false);
    input_system.ProcessSystemEvents(0.0f);
    REQUIRE(any->IsDown());

    input_system.OnButtonUp(g_fake_window, Rndr::InputPrimitive::Apostrophe, false);
    input_system.ProcessSystemEvents(0.0f);
    REQUIRE_FALSE(any->IsDown());
    REQUIRE(any->WasReleased());
}

TEST_CASE("Polled action: it consumes what it is bound to", "[input]")
{
    Rndr::InputSystem input_system;
    Rndr::InputContext& default_ctx = input_system.GetCurrentContext();
    int lower_count = 0;
    default_ctx.AddAction("Keys").GetValue()
        .OnKey([&](Rndr::Key, Rndr::Trigger, bool)
        {
            ++lower_count;
        })
        .BindAnyKey();
    default_ctx.AddAction("Click").GetValue()
        .OnMouseButton([&](Rndr::MouseButton, Rndr::Trigger, const Rndr::Vector2i&)
        {
            ++lower_count;
        })
        .Bind(Rndr::MouseButton::Left, Rndr::Trigger::Pressed);
    default_ctx.AddAction("Pad").GetValue()
        .OnGamepadButton([&](Rndr::GamepadButton, Rndr::Trigger, Rndr::u8)
        {
            ++lower_count;
        })
        .Bind(Rndr::GamepadButton::A, Rndr::Trigger::Released);

    Rndr::InputContext top_context(Opal::StringUtf8("Top"));
    top_context.AddAction("Accept").GetValue()
        .Bind(Rndr::Key::Space, Rndr::Trigger::Pressed)
        .Bind(Rndr::MouseButton::Left, Rndr::Trigger::Pressed)
        .Bind(Rndr::GamepadButton::A, Rndr::Trigger::Pressed);
    input_system.PushContext(top_context);

    input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::Space, false);
    input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::Space, true);
    input_system.OnButtonUp(g_fake_window, Rndr::InputPrimitive::Space, false);
    input_system.OnMouseButtonDown(g_fake_window, Rndr::InputPrimitive::Mouse_LeftButton, Rndr::Vector2i{0, 0});
    input_system.OnMouseButtonUp(g_fake_window, Rndr::InputPrimitive::Mouse_LeftButton, Rndr::Vector2i{0, 0});
    input_system.OnGamepadButtonDown(0, Rndr::GamepadButton::A);
    input_system.OnGamepadButtonUp(0, Rndr::GamepadButton::A);
    input_system.ProcessSystemEvents(0.0f);
    REQUIRE(top_context.GetAction("Accept")->WasPressed());
    REQUIRE_FALSE(top_context.GetAction("Accept")->IsDown());
    REQUIRE(lower_count == 0);

    input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::W, false);
    input_system.ProcessSystemEvents(0.0f);
    REQUIRE(lower_count == 1);
}

TEST_CASE("Polled action: a release consumed above still ends it", "[input]")
{
    Rndr::InputSystem input_system;
    Rndr::InputContext& default_ctx = input_system.GetCurrentContext();
    default_ctx.AddAction("Up").GetValue().Bind(Rndr::Key::W, Rndr::Trigger::Pressed);
    const Rndr::InputAction* up = default_ctx.GetAction("Up");

    input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::W, false);
    input_system.ProcessSystemEvents(0.0f);
    REQUIRE(up->IsDown());

    Rndr::InputContext top_context(Opal::StringUtf8("Top"));
    top_context.AddAction("Keys").GetValue()
        .OnKey([](Rndr::Key, Rndr::Trigger, bool) {})
        .BindAnyKey();
    input_system.PushContext(top_context);

    input_system.OnButtonUp(g_fake_window, Rndr::InputPrimitive::W, false);
    input_system.ProcessSystemEvents(0.0f);
    REQUIRE_FALSE(up->IsDown());
    REQUIRE(up->WasReleased());
}

TEST_CASE("Polled action: disabling its context releases it", "[input]")
{
    Rndr::InputSystem input_system;
    Rndr::InputContext& context = input_system.GetCurrentContext();
    context.AddAction("Up").GetValue()
        .Bind(Rndr::Key::W, Rndr::Trigger::Pressed)
        .Bind(Rndr::GamepadButton::A, Rndr::Trigger::Pressed);
    context.AddAction("Down").GetValue().Bind(Rndr::Key::S, Rndr::Trigger::Pressed);
    const Rndr::InputAction* up = context.GetAction("Up");
    const Rndr::InputAction* down = context.GetAction("Down");

    input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::W, false);
    input_system.OnGamepadButtonDown(0, Rndr::GamepadButton::A);
    input_system.ProcessSystemEvents(0.0f);
    REQUIRE(up->IsDown());

    context.SetEnabled(false);
    REQUIRE_FALSE(up->IsDown());
    REQUIRE_FALSE(up->WasPressed());

    input_system.ProcessSystemEvents(0.0f);
    REQUIRE_FALSE(up->IsDown());
    REQUIRE(up->WasReleased());
    REQUIRE_FALSE(down->WasReleased());

    input_system.ProcessSystemEvents(0.0f);
    REQUIRE_FALSE(up->WasReleased());

    context.SetEnabled(true);
    input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::W, true);
    input_system.ProcessSystemEvents(0.0f);
    REQUIRE_FALSE(up->IsDown());

    input_system.OnButtonUp(g_fake_window, Rndr::InputPrimitive::W, false);
    input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::W, false);
    input_system.ProcessSystemEvents(0.0f);
    REQUIRE(up->IsDown());
    REQUIRE(up->WasPressed());
    REQUIRE_FALSE(up->WasReleased());
}

TEST_CASE("Polled action: disabling its context from its callback leaves it up", "[input]")
{
    Rndr::InputSystem input_system;
    Rndr::InputContext& context = input_system.GetCurrentContext();
    bool was_down_in_callback = false;
    context.AddAction("Menu").GetValue()
        .OnButton([&](Rndr::Trigger, bool)
        {
            was_down_in_callback = context.GetAction("Menu")->IsDown();
            context.SetEnabled(false);
        })
        .Bind(Rndr::Key::Escape, Rndr::Trigger::Pressed);

    input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::Escape, false);
    input_system.ProcessSystemEvents(0.0f);

    REQUIRE(was_down_in_callback);
    REQUIRE_FALSE(context.GetAction("Menu")->IsDown());
}

TEST_CASE("Hold binding: disabling its context cancels it", "[input]")
{
    Rndr::InputSystem input_system;
    Rndr::InputContext& context = input_system.GetCurrentContext();
    int callback_count = 0;
    context.AddAction("Open").GetValue()
        .OnButton([&](Rndr::Trigger, bool)
        {
            ++callback_count;
        })
        .BindHold(Rndr::Key::E, 0.5f);

    input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::E, false);
    input_system.ProcessSystemEvents(0.3f);
    context.SetEnabled(false);
    input_system.OnButtonUp(g_fake_window, Rndr::InputPrimitive::E, false);
    input_system.ProcessSystemEvents(0.3f);
    context.SetEnabled(true);
    input_system.ProcessSystemEvents(0.3f);

    REQUIRE(callback_count == 0);
    REQUIRE_FALSE(context.GetAction("Open")->IsDown());
}

TEST_CASE("Polled action: popping its context clears it", "[input]")
{
    Rndr::InputSystem input_system;
    Rndr::InputContext top_context(Opal::StringUtf8("Top"));
    top_context.AddAction("Up").GetValue().Bind(Rndr::Key::W, Rndr::Trigger::Pressed);
    const Rndr::InputAction* up = top_context.GetAction("Up");
    input_system.PushContext(top_context);

    input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::W, false);
    input_system.ProcessSystemEvents(0.0f);
    REQUIRE(up->IsDown());

    REQUIRE(input_system.PopContext());
    REQUIRE_FALSE(up->IsDown());
    REQUIRE_FALSE(up->WasPressed());

    input_system.PushContext(top_context);
    input_system.ProcessSystemEvents(0.0f);
    REQUIRE_FALSE(up->IsDown());
    REQUIRE_FALSE(up->WasReleased());
}

TEST_CASE("Polled action: its state survives adding and removing others", "[input]")
{
    Rndr::InputSystem input_system;
    Rndr::InputContext& context = input_system.GetCurrentContext();
    context.AddAction("First").GetValue().Bind(Rndr::Key::A, Rndr::Trigger::Pressed);
    context.AddAction("Any").GetValue().BindAnyKey();

    input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::W, false);
    input_system.ProcessSystemEvents(0.0f);
    REQUIRE(context.GetAction("Any")->IsDown());

    for (int i = 0; i < 32; ++i)
    {
        const char name[] = {'N', static_cast<char>('0' + i), '\0'};
        context.AddAction(name).GetValue().Bind(Rndr::Key::B, Rndr::Trigger::Pressed);
    }
    REQUIRE(context.RemoveAction("First"));
    REQUIRE(context.GetAction("Any")->IsDown());
    REQUIRE(context.GetAction("Any")->WasPressed());

    input_system.OnButtonUp(g_fake_window, Rndr::InputPrimitive::W, false);
    input_system.ProcessSystemEvents(0.0f);
    REQUIRE_FALSE(context.GetAction("Any")->IsDown());
}

TEST_CASE("Polled axis: it follows the stick and stays between events", "[input]")
{
    Rndr::InputSystem input_system;
    Rndr::InputContext& context = input_system.GetCurrentContext();
    input_system.SetDefaultDeadZone(0.5f);
    context.AddAction("Move").GetValue().Bind(Rndr::GamepadAxis::LeftStickX);
    context.AddAction("Aim").GetValue().Bind(Rndr::GamepadAxis::RightStickX, 0.0f);
    const Rndr::InputAction* move = context.GetAction("Move");
    const Rndr::InputAction* aim = context.GetAction("Aim");
    REQUIRE(move->GetAxis() == 0.0f);

    input_system.OnGamepadAxis(0, Rndr::GamepadAxis::LeftStickX, -0.75f);
    REQUIRE(move->GetAxis() == 0.0f);
    input_system.ProcessSystemEvents(0.0f);
    REQUIRE(move->GetAxis() == -0.5f);
    REQUIRE(aim->GetAxis() == 0.0f);
    REQUIRE_FALSE(move->IsDown());
    REQUIRE_FALSE(move->WasPressed());

    input_system.ProcessSystemEvents(0.0f);
    REQUIRE(move->GetAxis() == -0.5f);

    input_system.OnGamepadAxis(0, Rndr::GamepadAxis::LeftStickX, 0.25f);
    input_system.OnGamepadAxis(0, Rndr::GamepadAxis::RightStickX, 0.25f);
    input_system.ProcessSystemEvents(0.0f);
    REQUIRE(move->GetAxis() == 0.0f);
    REQUIRE(aim->GetAxis() == 0.25f);
}

TEST_CASE("Polled axis: the largest of several bindings and pads", "[input]")
{
    Rndr::InputSystem input_system;
    Rndr::InputContext& context = input_system.GetCurrentContext();
    context.AddAction("Any").GetValue()
        .Bind(Rndr::GamepadAxis::LeftStickX, 0.0f)
        .Bind(Rndr::GamepadAxis::RightTrigger, 0.0f);
    Rndr::InputContext second_context(Opal::StringUtf8("Second"));
    second_context.AddAction("PlayerTwo").GetValue().Bind(Rndr::GamepadAxis::LeftStickY, 0.0f, 1);
    input_system.PushContext(second_context);
    const Rndr::InputAction* any = context.GetAction("Any");
    const Rndr::InputAction* player_two = second_context.GetAction("PlayerTwo");

    input_system.OnGamepadAxis(0, Rndr::GamepadAxis::LeftStickX, 0.25f);
    input_system.OnGamepadAxis(1, Rndr::GamepadAxis::LeftStickX, -0.75f);
    input_system.OnGamepadAxis(2, Rndr::GamepadAxis::RightTrigger, 0.5f);
    input_system.OnGamepadAxis(0, Rndr::GamepadAxis::LeftStickY, 1.0f);
    input_system.ProcessSystemEvents(0.0f);
    REQUIRE(any->GetAxis() == -0.75f);
    REQUIRE(player_two->GetAxis() == 0.0f);

    input_system.OnGamepadAxis(1, Rndr::GamepadAxis::LeftStickX, 0.0f);
    input_system.OnGamepadAxis(1, Rndr::GamepadAxis::LeftStickY, -1.0f);
    input_system.ProcessSystemEvents(0.0f);
    REQUIRE(any->GetAxis() == 0.5f);
    REQUIRE(player_two->GetAxis() == -1.0f);

    input_system.OnGamepadAxis(2, Rndr::GamepadAxis::RightTrigger, 0.0f);
    input_system.ProcessSystemEvents(0.0f);
    REQUIRE(any->GetAxis() == 0.25f);
}

TEST_CASE("Polled axis: an action with a callback has it before the call", "[input]")
{
    Rndr::InputSystem input_system;
    Rndr::InputContext& context = input_system.GetCurrentContext();
    Rndr::f32 axis_in_callback = -99.0f;
    context.AddAction("Move").GetValue()
        .OnGamepadAxis([&](Rndr::GamepadAxis, Rndr::f32, Rndr::u8)
        {
            axis_in_callback = context.GetAction("Move")->GetAxis();
        })
        .Bind(Rndr::GamepadAxis::LeftStickX, 0.0f);

    input_system.OnGamepadAxis(0, Rndr::GamepadAxis::LeftStickX, 0.5f);
    input_system.OnGamepadAxis(0, Rndr::GamepadAxis::LeftStickX, 0.75f);
    input_system.ProcessSystemEvents(0.0f);
    REQUIRE(axis_in_callback == 0.75f);

    input_system.OnGamepadAxis(0, Rndr::GamepadAxis::LeftStickX, 0.0f);
    input_system.ProcessSystemEvents(0.0f);
    REQUIRE(axis_in_callback == 0.0f);
}

TEST_CASE("Polled axis: a context above hides the stick outside its dead zone", "[input]")
{
    Rndr::InputSystem input_system;
    Rndr::InputContext& context = input_system.GetCurrentContext();
    int callback_count = 0;
    Rndr::f32 received_value = -99.0f;
    context.AddAction("Move").GetValue().Bind(Rndr::GamepadAxis::LeftStickX, 0.0f);
    context.AddAction("Look").GetValue()
        .OnGamepadAxis([&](Rndr::GamepadAxis, Rndr::f32 value, Rndr::u8)
        {
            ++callback_count;
            received_value = value;
        })
        .Bind(Rndr::GamepadAxis::RightStickX, 0.0f);
    const Rndr::InputAction* move = context.GetAction("Move");
    const Rndr::InputAction* look = context.GetAction("Look");

    input_system.OnGamepadAxis(0, Rndr::GamepadAxis::LeftStickX, 1.0f);
    input_system.OnGamepadAxis(0, Rndr::GamepadAxis::RightStickX, 1.0f);
    input_system.ProcessSystemEvents(0.0f);
    REQUIRE(move->GetAxis() == 1.0f);
    REQUIRE(look->GetAxis() == 1.0f);
    REQUIRE(callback_count == 1);

    Rndr::InputContext menu_context(Opal::StringUtf8("Menu"));
    menu_context.AddAction("Scroll").GetValue()
        .Bind(Rndr::GamepadAxis::LeftStickX, 0.5f)
        .Bind(Rndr::GamepadAxis::RightStickX, 0.5f);
    const Rndr::InputAction* scroll = menu_context.GetAction("Scroll");
    input_system.PushContext(menu_context);
    input_system.ProcessSystemEvents(0.0f);
    REQUIRE(scroll->GetAxis() == 1.0f);
    REQUIRE(move->GetAxis() == 0.0f);
    REQUIRE(look->GetAxis() == 0.0f);

    input_system.OnGamepadAxis(0, Rndr::GamepadAxis::RightStickX, 0.75f);
    input_system.ProcessSystemEvents(0.0f);
    REQUIRE(callback_count == 1);

    input_system.OnGamepadAxis(0, Rndr::GamepadAxis::RightStickX, 0.0f);
    input_system.ProcessSystemEvents(0.0f);
    REQUIRE(callback_count == 2);
    REQUIRE(received_value == 0.0f);

    REQUIRE(input_system.PopContext());
    REQUIRE(scroll->GetAxis() == 0.0f);
    input_system.ProcessSystemEvents(0.0f);
    REQUIRE(move->GetAxis() == 1.0f);
}

TEST_CASE("Polled axis: a held stick is back once its context is enabled", "[input]")
{
    Rndr::InputSystem input_system;
    Rndr::InputContext& context = input_system.GetCurrentContext();
    context.AddAction("Move").GetValue().Bind(Rndr::GamepadAxis::LeftStickX);
    const Rndr::InputAction* move = context.GetAction("Move");

    input_system.OnGamepadAxis(0, Rndr::GamepadAxis::LeftStickX, 1.0f);
    input_system.ProcessSystemEvents(0.0f);
    REQUIRE(move->GetAxis() == 1.0f);

    context.SetEnabled(false);
    REQUIRE(move->GetAxis() == 0.0f);
    input_system.ProcessSystemEvents(0.0f);
    REQUIRE(move->GetAxis() == 0.0f);

    context.SetEnabled(true);
    input_system.ProcessSystemEvents(0.0f);
    REQUIRE(move->GetAxis() == 1.0f);

    context.SetEnabled(false);
    input_system.OnGamepadAxis(0, Rndr::GamepadAxis::LeftStickX, 0.0f);
    input_system.ProcessSystemEvents(0.0f);
    context.SetEnabled(true);
    input_system.ProcessSystemEvents(0.0f);
    REQUIRE(move->GetAxis() == 0.0f);
}

TEST_CASE("Polled axis: losing the window's focus keeps it", "[input]")
{
    Rndr::InputSystem input_system;
    Rndr::InputContext& context = input_system.GetCurrentContext();
    context.AddAction("Move").GetValue().Bind(Rndr::GamepadAxis::LeftStickX);

    input_system.OnGamepadAxis(0, Rndr::GamepadAxis::LeftStickX, 1.0f);
    input_system.OnWindowFocusLost(g_fake_window);
    input_system.ProcessSystemEvents(0.0f);
    REQUIRE(context.GetAction("Move")->GetAxis() == 1.0f);
}

TEST_CASE("Held value: keys, buttons and sticks add up between -1 and 1", "[input]")
{
    Rndr::InputSystem input_system;
    Rndr::InputContext& context = input_system.GetCurrentContext();
    context.AddAction("Move").GetValue()
        .BindValue(Rndr::Key::W)
        .BindValue(Rndr::Key::S, -1.0f)
        .BindValue(Rndr::Key::A, 0.25f)
        .BindValue(Rndr::MouseButton::Left, 0.5f)
        .BindValue(Rndr::GamepadButton::DPadUp, 1.0f, 1)
        .BindValue(Rndr::GamepadAxis::LeftStickY, -1.0f, 0.5f);
    const Rndr::InputAction* move = context.GetAction("Move");
    REQUIRE(move->GetValue() == 0.0f);

    input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::W, false);
    REQUIRE(move->GetValue() == 0.0f);
    input_system.ProcessSystemEvents(0.5f);
    REQUIRE(move->GetValue() == 1.0f);
    input_system.ProcessSystemEvents(0.5f);
    REQUIRE(move->GetValue() == 1.0f);

    input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::S, false);
    input_system.ProcessSystemEvents(0.5f);
    REQUIRE(move->GetValue() == 0.0f);

    input_system.OnButtonUp(g_fake_window, Rndr::InputPrimitive::W, false);
    input_system.ProcessSystemEvents(0.5f);
    REQUIRE(move->GetValue() == -1.0f);

    input_system.OnButtonUp(g_fake_window, Rndr::InputPrimitive::S, false);
    input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::A, false);
    input_system.OnMouseButtonDown(g_fake_window, Rndr::InputPrimitive::Mouse_LeftButton, Rndr::Vector2i{});
    input_system.ProcessSystemEvents(0.5f);
    REQUIRE(move->GetValue() == 0.75f);

    input_system.OnGamepadButtonDown(0, Rndr::GamepadButton::DPadUp);
    input_system.ProcessSystemEvents(0.5f);
    REQUIRE(move->GetValue() == 0.75f);
    input_system.OnGamepadButtonDown(1, Rndr::GamepadButton::DPadUp);
    input_system.ProcessSystemEvents(0.5f);
    REQUIRE(move->GetValue() == 1.0f);

    input_system.OnGamepadButtonUp(1, Rndr::GamepadButton::DPadUp);
    input_system.OnGamepadAxis(0, Rndr::GamepadAxis::LeftStickY, 0.75f);
    input_system.ProcessSystemEvents(0.5f);
    REQUIRE(move->GetValue() == 0.25f);
    REQUIRE(move->GetAxis() == 0.5f);
    input_system.OnGamepadAxis(0, Rndr::GamepadAxis::LeftStickY, 0.25f);
    input_system.ProcessSystemEvents(0.5f);
    REQUIRE(move->GetValue() == 0.75f);
}

TEST_CASE("Held value: a plain binding counts as 1", "[input]")
{
    Rndr::InputSystem input_system;
    Rndr::InputContext& context = input_system.GetCurrentContext();
    context.AddAction("Jump").GetValue()
        .Bind(Rndr::Key::Space, Rndr::Trigger::Released)
        .Bind(Rndr::GamepadAxis::RightTrigger, 0.0f);
    const Rndr::InputAction* jump = context.GetAction("Jump");

    input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::Space, false);
    input_system.ProcessSystemEvents(0.5f);
    REQUIRE(jump->GetValue() == 1.0f);
    input_system.OnButtonUp(g_fake_window, Rndr::InputPrimitive::Space, false);
    input_system.OnGamepadAxis(0, Rndr::GamepadAxis::RightTrigger, 0.5f);
    input_system.ProcessSystemEvents(0.5f);
    REQUIRE(jump->GetValue() == 0.5f);
}

TEST_CASE("Held value: a modifier is needed for the press", "[input]")
{
    Rndr::InputSystem input_system;
    Rndr::InputContext& context = input_system.GetCurrentContext();
    context.AddAction("Zoom").GetValue().BindValue(Rndr::Key::W, -0.5f, Rndr::Modifiers::Ctrl);
    const Rndr::InputAction* zoom = context.GetAction("Zoom");

    input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::W, false);
    input_system.ProcessSystemEvents(0.5f);
    REQUIRE(zoom->GetValue() == 0.0f);
    input_system.OnButtonUp(g_fake_window, Rndr::InputPrimitive::W, false);
    input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::LeftCtrl, false);
    input_system.ProcessSystemEvents(0.5f);
    input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::W, false);
    input_system.ProcessSystemEvents(0.5f);
    REQUIRE(zoom->GetValue() == -0.5f);
}

TEST_CASE("Held value: mouse movement is refused and goes to the context below", "[input]")
{
    Rndr::InputSystem input_system;
    Rndr::InputContext& context = input_system.GetCurrentContext();
    context.AddAction("Turn", Rndr::InputValueKind::Delta).GetValue().BindValue(Rndr::MouseAxis::X);
    Rndr::InputContext top_context(Opal::StringUtf8("Top"));
    top_context.AddAction("Refused").GetValue().BindValue(Rndr::Key::W, 0.5f).BindValue(Rndr::MouseAxis::X, 2.0f);
    top_context.AddAction("Callback only").GetValue().Bind(Rndr::MouseAxis::X);
    input_system.PushContext(top_context);

    input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::W, false);
    input_system.OnMouseMove(g_fake_window, 3.0f, 0.0f, Rndr::Vector2i{});
    input_system.ProcessSystemEvents(0.5f);
    REQUIRE(top_context.GetAction("Refused")->GetValue() == 0.5f);
    REQUIRE(top_context.GetAction("Callback only")->GetValue() == 0.0f);
    REQUIRE(context.GetAction("Turn")->GetValue() == 3.0f);
}

TEST_CASE("Delta value: the mouse moves it by distance, the rest by time", "[input]")
{
    Rndr::InputSystem input_system;
    Rndr::InputContext& context = input_system.GetCurrentContext();
    context.AddAction("Turn", Rndr::InputValueKind::Delta).GetValue()
        .BindValue(Rndr::MouseAxis::X, 0.5f)
        .BindValue(Rndr::GamepadAxis::RightStickX, 180.0f, 0.0f)
        .BindValue(Rndr::Key::E, 90.0f)
        .BindValue(Rndr::Key::Q, -90.0f);
    const Rndr::InputAction* turn = context.GetAction("Turn");

    input_system.OnMouseMove(g_fake_window, 3.0f, 0.0f, Rndr::Vector2i{});
    input_system.OnMouseMove(g_fake_window, 5.0f, 0.0f, Rndr::Vector2i{});
    input_system.ProcessSystemEvents(0.25f);
    REQUIRE(turn->GetValue() == 4.0f);
    input_system.ProcessSystemEvents(0.25f);
    REQUIRE(turn->GetValue() == 0.0f);

    input_system.OnGamepadAxis(0, Rndr::GamepadAxis::RightStickX, 0.5f);
    input_system.ProcessSystemEvents(0.25f);
    REQUIRE(turn->GetValue() == 22.5f);
    input_system.ProcessSystemEvents(0.5f);
    REQUIRE(turn->GetValue() == 45.0f);

    input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::Q, false);
    input_system.OnMouseMove(g_fake_window, 2.0f, 0.0f, Rndr::Vector2i{});
    input_system.ProcessSystemEvents(0.5f);
    REQUIRE(turn->GetValue() == 1.0f);
}

TEST_CASE("Delta value: the same turn in one second at any frame rate", "[input]")
{
    for (const int frame_count : {1, 4, 64})
    {
        Rndr::InputSystem input_system;
        Rndr::InputContext& context = input_system.GetCurrentContext();
        context.AddAction("Turn", Rndr::InputValueKind::Delta).GetValue()
            .BindValue(Rndr::MouseAxis::X, 0.25f)
            .BindValue(Rndr::GamepadAxis::RightStickX, 180.0f, 0.0f);
        const Rndr::f32 delta_seconds = 1.0f / static_cast<Rndr::f32>(frame_count);

        Rndr::f32 turned = 0.0f;
        input_system.OnGamepadAxis(0, Rndr::GamepadAxis::RightStickX, 1.0f);
        for (int frame = 0; frame < frame_count; ++frame)
        {
            input_system.OnMouseMove(g_fake_window, 128.0f * delta_seconds, 0.0f, Rndr::Vector2i{});
            input_system.ProcessSystemEvents(delta_seconds);
            turned += context.GetAction("Turn")->GetValue();
        }
        INFO("frames " << frame_count);
        REQUIRE(turned == 212.0f);
    }
}

TEST_CASE("Delta value: the mouse wheel", "[input]")
{
    Rndr::InputSystem input_system;
    Rndr::InputContext& context = input_system.GetCurrentContext();
    context.AddAction("Below", Rndr::InputValueKind::Delta).GetValue().BindValue(Rndr::MouseAxis::WheelY);
    Rndr::InputContext top_context(Opal::StringUtf8("Top"));
    top_context.AddAction("Zoom", Rndr::InputValueKind::Delta).GetValue().BindValue(Rndr::MouseAxis::WheelY, -2.0f);
    input_system.PushContext(top_context);

    input_system.OnMouseWheel(g_fake_window, 1.0f, Rndr::Vector2i{});
    input_system.OnMouseWheel(g_fake_window, 0.5f, Rndr::Vector2i{});
    input_system.ProcessSystemEvents(0.5f);
    REQUIRE(top_context.GetAction("Zoom")->GetValue() == -3.0f);
    REQUIRE(context.GetAction("Below")->GetValue() == 0.0f);
    input_system.ProcessSystemEvents(0.5f);
    REQUIRE(top_context.GetAction("Zoom")->GetValue() == 0.0f);
}

TEST_CASE("Delta value: one movement gives each axis to its own action", "[input]")
{
    Rndr::InputSystem input_system;
    Rndr::InputContext& context = input_system.GetCurrentContext();
    Rndr::f32 callback_x = 0.0f;
    Rndr::f32 callback_y = 0.0f;
    context.AddAction("Pointer").GetValue()
        .OnMousePosition([&](Rndr::MouseAxis axis, Rndr::f32 delta)
        {
            (axis == Rndr::MouseAxis::X ? callback_x : callback_y) += delta;
        })
        .Bind(Rndr::MouseAxis::X)
        .Bind(Rndr::MouseAxis::Y);
    Rndr::InputContext look_context(Opal::StringUtf8("Look"));
    look_context.AddAction("Turn", Rndr::InputValueKind::Delta).GetValue().BindValue(Rndr::MouseAxis::X);
    input_system.PushContext(look_context);

    input_system.OnMouseMove(g_fake_window, 3.0f, 7.0f, Rndr::Vector2i{});
    input_system.ProcessSystemEvents(0.5f);
    REQUIRE(look_context.GetAction("Turn")->GetValue() == 3.0f);
    REQUIRE(callback_x == 0.0f);
    REQUIRE(callback_y == 7.0f);

    look_context.AddAction("Look up", Rndr::InputValueKind::Delta).GetValue().BindValue(Rndr::MouseAxis::Y, -1.0f);
    input_system.OnMouseMove(g_fake_window, 3.0f, 7.0f, Rndr::Vector2i{});
    input_system.ProcessSystemEvents(0.5f);
    REQUIRE(look_context.GetAction("Turn")->GetValue() == 3.0f);
    REQUIRE(look_context.GetAction("Look up")->GetValue() == -7.0f);
    REQUIRE(callback_x == 0.0f);
    REQUIRE(callback_y == 7.0f);
}

TEST_CASE("Delta value: an action with a callback has it before the call", "[input]")
{
    Rndr::InputSystem input_system;
    Rndr::InputContext& context = input_system.GetCurrentContext();
    Rndr::f32 value_in_callback = -99.0f;
    context.AddAction("Turn", Rndr::InputValueKind::Delta).GetValue()
        .OnMousePosition([&](Rndr::MouseAxis, Rndr::f32) { value_in_callback = context.GetAction("Turn")->GetValue(); })
        .BindValue(Rndr::MouseAxis::X, 2.0f);

    input_system.OnMouseMove(g_fake_window, 3.0f, 0.0f, Rndr::Vector2i{});
    input_system.OnMouseMove(g_fake_window, 1.0f, 0.0f, Rndr::Vector2i{});
    input_system.ProcessSystemEvents(0.5f);
    REQUIRE(value_in_callback == 8.0f);
    REQUIRE(context.GetAction("Turn")->GetValue() == 8.0f);
}

TEST_CASE("Values: disabling the context makes them 0 at once", "[input]")
{
    Rndr::InputSystem input_system;
    Rndr::InputContext& context = input_system.GetCurrentContext();
    context.AddAction("Move").GetValue().BindValue(Rndr::Key::W).BindValue(Rndr::GamepadAxis::LeftStickY, 0.5f, 0.0f);
    context.AddAction("Turn", Rndr::InputValueKind::Delta).GetValue().BindValue(Rndr::MouseAxis::X);
    const Rndr::InputAction* move = context.GetAction("Move");
    const Rndr::InputAction* turn = context.GetAction("Turn");

    input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::W, false);
    input_system.OnGamepadAxis(0, Rndr::GamepadAxis::LeftStickY, -1.0f);
    input_system.OnMouseMove(g_fake_window, 3.0f, 0.0f, Rndr::Vector2i{});
    input_system.ProcessSystemEvents(0.5f);
    REQUIRE(move->GetValue() == 0.5f);
    REQUIRE(turn->GetValue() == 3.0f);

    context.SetEnabled(false);
    REQUIRE(move->GetValue() == 0.0f);
    REQUIRE(turn->GetValue() == 0.0f);
    input_system.OnMouseMove(g_fake_window, 3.0f, 0.0f, Rndr::Vector2i{});
    input_system.ProcessSystemEvents(0.5f);
    REQUIRE(move->GetValue() == 0.0f);
    REQUIRE(turn->GetValue() == 0.0f);

    context.SetEnabled(true);
    input_system.ProcessSystemEvents(0.5f);
    REQUIRE(move->GetValue() == -0.5f);
    REQUIRE(turn->GetValue() == 0.0f);
}

TEST_CASE("Values: they follow the user's devices, the window and the focus", "[input]")
{
    Rndr::InputSystem input_system;
    Rndr::InputContext& context = input_system.GetCurrentContext();
    REQUIRE(context.SetUser(0));
    context.AddAction("Move").GetValue().BindValue(Rndr::Key::W).BindValue(Rndr::GamepadAxis::LeftStickY, 0.5f, 0.0f);
    context.AddAction("Turn", Rndr::InputValueKind::Delta).GetValue()
        .BindValue(Rndr::MouseAxis::X)
        .ForWindow(&g_fake_window);
    const Rndr::InputAction* move = context.GetAction("Move");
    const Rndr::InputAction* turn = context.GetAction("Turn");

    input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::W, false);
    input_system.OnGamepadAxis(0, Rndr::GamepadAxis::LeftStickY, -0.5f);
    input_system.OnMouseMove(g_fake_window, 3.0f, 0.0f, Rndr::Vector2i{});
    input_system.OnMouseMove(g_fake_window2, 5.0f, 0.0f, Rndr::Vector2i{});
    input_system.ProcessSystemEvents(0.5f);
    REQUIRE(move->GetValue() == 0.75f);
    REQUIRE(turn->GetValue() == 3.0f);

    SECTION("a device taken away")
    {
        REQUIRE(input_system.SetUserDevices(0, Rndr::InputDevices::Gamepad0));
        REQUIRE(move->GetValue() == -0.25f);
        REQUIRE(turn->GetValue() == 0.0f);
        REQUIRE(input_system.SetUserDevices(0, Rndr::InputDevices::None));
        REQUIRE(move->GetValue() == 0.0f);
    }

    SECTION("the focus lost")
    {
        input_system.OnWindowFocusLost(g_fake_window);
        input_system.ProcessSystemEvents(0.5f);
        REQUIRE(move->GetValue() == -0.25f);
        REQUIRE(turn->GetValue() == 0.0f);
    }
}

TEST_CASE("Input sources: each has a name of its own that finds it", "[input]")
{
    const auto require_named = [](Rndr::InputSource source, const char* name)
    {
        INFO(name);
        REQUIRE(Rndr::GetInputSourceName(source) == name);
        const Opal::Optional<Rndr::InputSource> found = Rndr::FindInputSource(name);
        REQUIRE(found.HasValue());
        REQUIRE(found.GetValue() == source);
    };
    require_named(Rndr::Key::W, "Keyboard.W");
    require_named(Rndr::Key::Digit_1, "Keyboard.Digit_1");
    require_named(Rndr::Key::Apostrophe, "Keyboard.Apostrophe");
    require_named(Rndr::MouseButton::Left, "Mouse.Left");
    require_named(Rndr::MouseButton::X1, "Mouse.X1");
    require_named(Rndr::MouseAxis::X, "Mouse.X");
    require_named(Rndr::MouseAxis::WheelY, "Mouse.WheelY");
    require_named(Rndr::GamepadButton::A, "Gamepad.A");
    require_named(Rndr::GamepadButton::LeftTrigger, "Gamepad.LeftTriggerButton");
    require_named(Rndr::GamepadAxis::LeftTrigger, "Gamepad.LeftTrigger");
    require_named(Rndr::GamepadAxis::LeftStickY, "Gamepad.LeftStickY");

    const auto count_named = [](Rndr::InputSourceKind kind)
    {
        int count = 0;
        for (Rndr::u16 code = 0; code < 256; ++code)
        {
            Rndr::InputSource source;
            source.kind = kind;
            source.code = code;
            const Opal::StringViewUtf8 name = Rndr::GetInputSourceName(source);
            if (name.IsEmpty())
            {
                continue;
            }
            ++count;
            const Opal::Optional<Rndr::InputSource> found = Rndr::FindInputSource(name);
            REQUIRE(found.HasValue());
            REQUIRE(found.GetValue() == source);
        }
        return count;
    };
    REQUIRE(count_named(Rndr::InputSourceKind::Key) == 118);
    REQUIRE(count_named(Rndr::InputSourceKind::MouseButton) == 5);
    REQUIRE(count_named(Rndr::InputSourceKind::MouseAxis) == 3);
    REQUIRE(count_named(Rndr::InputSourceKind::GamepadButton) == Rndr::k_gamepad_button_count);
    REQUIRE(count_named(Rndr::InputSourceKind::GamepadAxis) == Rndr::k_gamepad_axis_count);

    for (const char* name : {"", "W", "keyboard.W", "Keyboard.", "Keyboard.w", "Keyboard.Ww", "Mouse.WheelX", "Gamepad.LeftStick"})
    {
        INFO(name);
        REQUIRE_FALSE(Rndr::FindInputSource(name).HasValue());
    }
    REQUIRE(Rndr::GetInputSourceName(Rndr::MouseAxis::WheelX).IsEmpty());
}

TEST_CASE("Input sources: a value bound by one acts as the input it names", "[input]")
{
    Rndr::InputSystem input_system;
    Rndr::InputContext& context = input_system.GetCurrentContext();
    const auto find = [](const char* name) { return Rndr::FindInputSource(name).GetValue(); };
    context.AddAction("Move").GetValue()
        .BindValue(find("Keyboard.W"), 0.5f, -1.0f, Rndr::Modifiers::Shift)
        .BindValue(find("Mouse.Left"), 0.25f)
        .BindValue(find("Gamepad.DPadUp"))
        .BindValue(find("Gamepad.LeftStickY"), -1.0f, 0.5f);
    context.AddAction("Turn", Rndr::InputValueKind::Delta).GetValue().BindValue(find("Mouse.X"), 2.0f);
    const Rndr::InputAction* move = context.GetAction("Move");
    REQUIRE(move->GetValueKind() == Rndr::InputValueKind::Held);
    REQUIRE(context.GetAction("Turn")->GetValueKind() == Rndr::InputValueKind::Delta);

    input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::W, false);
    input_system.OnMouseButtonDown(g_fake_window, Rndr::InputPrimitive::Mouse_LeftButton, Rndr::Vector2i{});
    input_system.OnMouseMove(g_fake_window, 3.0f, 0.0f, Rndr::Vector2i{});
    input_system.ProcessSystemEvents(0.5f);
    REQUIRE(move->GetValue() == 0.25f);
    REQUIRE(context.GetAction("Turn")->GetValue() == 6.0f);

    input_system.OnButtonUp(g_fake_window, Rndr::InputPrimitive::W, false);
    input_system.ProcessSystemEvents(0.5f);
    input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::LeftShift, false);
    input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::W, false);
    input_system.ProcessSystemEvents(0.5f);
    REQUIRE(move->GetValue() == 0.75f);

    input_system.OnGamepadButtonDown(0, Rndr::GamepadButton::DPadUp);
    input_system.OnGamepadAxis(0, Rndr::GamepadAxis::LeftStickY, 1.0f);
    input_system.ProcessSystemEvents(0.5f);
    REQUIRE(move->GetValue() == 0.75f);
}

TEST_CASE("Input users: each hears only its own devices", "[input]")
{
    Rndr::InputSystem input_system;
    Rndr::InputContext players[2] = {Rndr::InputContext(Opal::StringUtf8("One")), Rndr::InputContext(Opal::StringUtf8("Two"))};
    int callback_counts[2] = {};
    Rndr::u8 received_gamepad = 0xFF;
    for (Rndr::u8 user = 0; user < 2; ++user)
    {
        players[user].AddAction("Fire").GetValue().Bind(Rndr::GamepadButton::A, Rndr::Trigger::Pressed);
        players[user].AddAction("Move").GetValue().Bind(Rndr::GamepadAxis::LeftStickX, 0.0f);
        players[user].AddAction("Use").GetValue()
            .OnGamepadButton([&, user](Rndr::GamepadButton, Rndr::Trigger, Rndr::u8 gamepad_index)
            {
                callback_counts[user]++;
                received_gamepad = gamepad_index;
            })
            .Bind(Rndr::GamepadButton::X, Rndr::Trigger::Pressed);
        REQUIRE(players[user].SetUser(user));
        input_system.PushContext(players[user]);
    }
    REQUIRE(input_system.SetUserDevices(0, Rndr::InputDevices::KeyboardMouse | Rndr::InputDevices::Gamepad0));
    REQUIRE(input_system.SetUserDevices(1, Rndr::InputDevices::Gamepad1 | Rndr::InputDevices::Gamepad2));

    input_system.OnGamepadButtonDown(0, Rndr::GamepadButton::A);
    input_system.OnGamepadAxis(0, Rndr::GamepadAxis::LeftStickX, 0.5f);
    input_system.OnGamepadAxis(1, Rndr::GamepadAxis::LeftStickX, -0.25f);
    input_system.OnGamepadAxis(2, Rndr::GamepadAxis::LeftStickX, -0.75f);
    input_system.OnGamepadAxis(3, Rndr::GamepadAxis::LeftStickX, 1.0f);
    input_system.OnGamepadButtonDown(2, Rndr::GamepadButton::X);
    input_system.OnGamepadButtonDown(3, Rndr::GamepadButton::X);
    input_system.ProcessSystemEvents(0.0f);

    REQUIRE(players[0].GetAction("Fire")->IsDown());
    REQUIRE_FALSE(players[1].GetAction("Fire")->IsDown());
    REQUIRE(players[0].GetAction("Move")->GetAxis() == 0.5f);
    REQUIRE(players[1].GetAction("Move")->GetAxis() == -0.75f);
    REQUIRE(callback_counts[0] == 0);
    REQUIRE(callback_counts[1] == 1);
    REQUIRE(received_gamepad == 2);

    input_system.OnGamepadButtonUp(0, Rndr::GamepadButton::A);
    input_system.ProcessSystemEvents(0.0f);
    REQUIRE(players[0].GetAction("Fire")->WasReleased());
}

TEST_CASE("Input users: two of them share the keyboard", "[input]")
{
    Rndr::InputSystem input_system;
    Rndr::InputContext player_one(Opal::StringUtf8("One"));
    Rndr::InputContext player_two(Opal::StringUtf8("Two"));
    player_one.AddAction("Up").GetValue().Bind(Rndr::Key::W, Rndr::Trigger::Pressed);
    player_two.AddAction("Up").GetValue().Bind(Rndr::Key::UpArrow, Rndr::Trigger::Pressed);
    REQUIRE(player_one.SetUser(0));
    REQUIRE(player_two.SetUser(1));
    input_system.PushContext(player_two);
    input_system.PushContext(player_one);
    REQUIRE(input_system.SetUserDevices(1, Rndr::InputDevices::KeyboardMouse));

    input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::UpArrow, false);
    input_system.ProcessSystemEvents(0.0f);
    REQUIRE_FALSE(player_one.GetAction("Up")->IsDown());
    REQUIRE(player_two.GetAction("Up")->IsDown());

    input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::W, false);
    input_system.ProcessSystemEvents(0.0f);
    REQUIRE(player_one.GetAction("Up")->IsDown());
    REQUIRE(player_two.GetAction("Up")->IsDown());
}

TEST_CASE("Input users: the first has every device and the others none", "[input]")
{
    Rndr::InputSystem input_system;
    Rndr::InputContext& context = input_system.GetCurrentContext();
    context.AddAction("Fire").GetValue()
        .Bind(Rndr::Key::Space, Rndr::Trigger::Pressed)
        .Bind(Rndr::GamepadButton::A, Rndr::Trigger::Pressed);
    const Rndr::InputAction* fire = context.GetAction("Fire");
    REQUIRE(context.GetUser() == Rndr::k_any_input_user);
    REQUIRE(input_system.GetUserDevices(0) == Rndr::InputDevices::All);
    REQUIRE(input_system.GetUserDevices(1) == Rndr::InputDevices::None);

    const auto tap = [&]
    {
        input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::Space, false);
        input_system.OnButtonUp(g_fake_window, Rndr::InputPrimitive::Space, false);
        input_system.ProcessSystemEvents(0.0f);
        const bool is_key_heard = fire->WasPressed();
        input_system.OnGamepadButtonDown(3, Rndr::GamepadButton::A);
        input_system.OnGamepadButtonUp(3, Rndr::GamepadButton::A);
        input_system.ProcessSystemEvents(0.0f);
        REQUIRE(fire->WasPressed() == is_key_heard);
        return is_key_heard;
    };
    REQUIRE(tap());
    REQUIRE(context.SetUser(0));
    REQUIRE(tap());
    REQUIRE(context.SetUser(1));
    REQUIRE_FALSE(tap());

    REQUIRE(input_system.SetUserDevices(0, Rndr::InputDevices::None));
    REQUIRE(context.SetUser(Rndr::k_any_input_user));
    REQUIRE(tap());
}

TEST_CASE("Input users: taking a device away releases what it held", "[input]")
{
    Rndr::InputSystem input_system;
    Rndr::InputContext& context = input_system.GetCurrentContext();
    REQUIRE(context.SetUser(0));
    context.AddAction("Fire").GetValue()
        .Bind(Rndr::Key::Space, Rndr::Trigger::Pressed)
        .Bind(Rndr::GamepadButton::A, Rndr::Trigger::Pressed);
    context.AddAction("Open").GetValue().BindHold(Rndr::Key::E, 0.5f);
    context.AddAction("Move").GetValue().Bind(Rndr::GamepadAxis::LeftStickX, 0.0f);
    const Rndr::InputAction* fire = context.GetAction("Fire");
    const Rndr::InputAction* open = context.GetAction("Open");
    const Rndr::InputAction* move = context.GetAction("Move");

    input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::Space, false);
    input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::E, false);
    input_system.OnGamepadButtonDown(0, Rndr::GamepadButton::A);
    input_system.OnGamepadButtonDown(1, Rndr::GamepadButton::A);
    input_system.OnGamepadAxis(0, Rndr::GamepadAxis::LeftStickX, 1.0f);
    input_system.OnGamepadAxis(1, Rndr::GamepadAxis::LeftStickX, 0.5f);
    input_system.ProcessSystemEvents(0.25f);
    REQUIRE(fire->IsDown());

    REQUIRE(input_system.SetUserDevices(0, Rndr::InputDevices::Gamepad0 | Rndr::InputDevices::Gamepad1));
    REQUIRE(fire->IsDown());
    input_system.ProcessSystemEvents(0.5f);
    REQUIRE(fire->IsDown());
    REQUIRE_FALSE(fire->WasReleased());
    REQUIRE_FALSE(open->IsDown());

    REQUIRE(input_system.SetUserDevices(0, Rndr::InputDevices::Gamepad1));
    REQUIRE(fire->IsDown());
    REQUIRE(move->GetAxis() == 0.5f);

    REQUIRE(input_system.SetUserDevices(0, Rndr::InputDevices::None));
    REQUIRE_FALSE(fire->IsDown());
    REQUIRE_FALSE(fire->WasReleased());
    REQUIRE(move->GetAxis() == 0.0f);
    input_system.ProcessSystemEvents(0.0f);
    REQUIRE(fire->WasReleased());
    input_system.ProcessSystemEvents(0.0f);
    REQUIRE_FALSE(fire->WasReleased());

    REQUIRE(input_system.SetUserDevices(0, Rndr::InputDevices::All));
    input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::Space, true);
    input_system.ProcessSystemEvents(0.0f);
    REQUIRE_FALSE(fire->IsDown());
    REQUIRE(move->GetAxis() == 1.0f);
}

TEST_CASE("Input users: a menu hides only its own user's devices", "[input]")
{
    Rndr::InputSystem input_system;
    Rndr::InputContext players[2] = {Rndr::InputContext(Opal::StringUtf8("One")), Rndr::InputContext(Opal::StringUtf8("Two"))};
    for (Rndr::u8 user = 0; user < 2; ++user)
    {
        players[user].AddAction("Fire").GetValue().Bind(Rndr::GamepadButton::A, Rndr::Trigger::Pressed);
        players[user].AddAction("Move").GetValue().Bind(Rndr::GamepadAxis::LeftStickX, 0.0f);
        REQUIRE(players[user].SetUser(user));
        REQUIRE(input_system.SetUserDevices(user, Rndr::GetGamepadDevice(user)));
        input_system.PushContext(players[user]);
    }
    Rndr::InputContext menu(Opal::StringUtf8("Menu"));
    menu.AddAction("Accept").GetValue().Bind(Rndr::GamepadButton::A, Rndr::Trigger::Pressed);
    menu.AddAction("Scroll").GetValue().Bind(Rndr::GamepadAxis::LeftStickX, 0.0f);
    REQUIRE(menu.SetUser(0));
    input_system.PushContext(menu);

    for (Rndr::u8 gamepad_index = 0; gamepad_index < 2; ++gamepad_index)
    {
        input_system.OnGamepadButtonDown(gamepad_index, Rndr::GamepadButton::A);
        input_system.OnGamepadAxis(gamepad_index, Rndr::GamepadAxis::LeftStickX, 1.0f);
    }
    input_system.ProcessSystemEvents(0.0f);

    REQUIRE(menu.GetAction("Accept")->IsDown());
    REQUIRE(menu.GetAction("Scroll")->GetAxis() == 1.0f);
    REQUIRE_FALSE(players[0].GetAction("Fire")->IsDown());
    REQUIRE(players[0].GetAction("Move")->GetAxis() == 0.0f);
    REQUIRE(players[1].GetAction("Fire")->IsDown());
    REQUIRE(players[1].GetAction("Move")->GetAxis() == 1.0f);
}

TEST_CASE("Input users: a gamepad joins from a callback", "[input]")
{
    Rndr::InputSystem input_system;
    Rndr::InputContext player(Opal::StringUtf8("Two"));
    player.AddAction("Fire").GetValue().Bind(Rndr::GamepadButton::A, Rndr::Trigger::Pressed);
    REQUIRE(player.SetUser(1));
    input_system.PushContext(player);

    Rndr::InputContext join(Opal::StringUtf8("Join"));
    join.AddAction("Join").GetValue()
        .OnGamepadButton([&](Rndr::GamepadButton, Rndr::Trigger, Rndr::u8 gamepad_index)
        {
            input_system.SetUserDevices(1, Rndr::GetGamepadDevice(gamepad_index));
            join.SetEnabled(false);
        })
        .Bind(Rndr::GamepadButton::Start, Rndr::Trigger::Pressed);
    input_system.PushContext(join);

    input_system.OnGamepadButtonDown(2, Rndr::GamepadButton::A);
    input_system.OnGamepadButtonUp(2, Rndr::GamepadButton::A);
    input_system.ProcessSystemEvents(0.0f);
    REQUIRE_FALSE(player.GetAction("Fire")->WasPressed());

    input_system.OnGamepadButtonDown(2, Rndr::GamepadButton::Start);
    input_system.OnGamepadButtonDown(2, Rndr::GamepadButton::A);
    input_system.ProcessSystemEvents(0.0f);
    REQUIRE(input_system.GetUserDevices(1) == Rndr::InputDevices::Gamepad2);
    REQUIRE(player.GetAction("Fire")->WasPressed());
}

TEST_CASE("Input users: a context given to another user releases its actions", "[input]")
{
    Rndr::InputSystem input_system;
    Rndr::InputContext& context = input_system.GetCurrentContext();
    context.AddAction("Fire").GetValue().Bind(Rndr::Key::Space, Rndr::Trigger::Pressed);
    const Rndr::InputAction* fire = context.GetAction("Fire");
    input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::Space, false);
    input_system.ProcessSystemEvents(0.0f);

    REQUIRE(context.SetUser(Rndr::k_any_input_user));
    REQUIRE(fire->IsDown());
    REQUIRE(context.SetUser(1));
    REQUIRE_FALSE(fire->IsDown());
    input_system.ProcessSystemEvents(0.0f);
    REQUIRE(fire->WasReleased());

    const Rndr::InputContext moved(std::move(context));
    REQUIRE(moved.GetUser() == 1);
}

TEST_CASE("Input users: one that does not exist is refused", "[input]")
{
    Rndr::InputSystem input_system;
    Rndr::InputContext& context = input_system.GetCurrentContext();
    REQUIRE(context.SetUser(Rndr::k_max_input_users - 1));
    REQUIRE_FALSE(context.SetUser(Rndr::k_max_input_users));
    REQUIRE(context.GetUser() == Rndr::k_max_input_users - 1);
    REQUIRE_FALSE(input_system.SetUserDevices(Rndr::k_max_input_users, Rndr::InputDevices::All));
    REQUIRE_FALSE(input_system.SetUserDevices(Rndr::k_any_input_user, Rndr::InputDevices::All));
    REQUIRE(input_system.GetUserDevices(Rndr::k_any_input_user) == Rndr::InputDevices::None);
    REQUIRE(Rndr::GetGamepadDevice(3) == Rndr::InputDevices::Gamepad3);
    REQUIRE(Rndr::GetGamepadDevice(Rndr::k_max_gamepads) == Rndr::InputDevices::None);
}

TEST_CASE("Losing the window's focus releases keys and mouse buttons", "[input]")
{
    Rndr::InputSystem input_system;
    Rndr::InputContext& context = input_system.GetCurrentContext();
    context.AddAction("Up").GetValue().Bind(Rndr::Key::W, Rndr::Trigger::Pressed);
    context.AddAction("Fire").GetValue().Bind(Rndr::MouseButton::Left, Rndr::Trigger::Pressed);
    context.AddAction("Jump").GetValue().Bind(Rndr::GamepadButton::A, Rndr::Trigger::Pressed);
    context.AddAction("Open").GetValue().BindHold(Rndr::Key::E, 0.5f);
    context.AddAction("Save").GetValue().Bind(Rndr::Key::S, Rndr::Trigger::Pressed, Rndr::Modifiers::Alt);

    input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::W, false);
    input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::E, false);
    input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::LeftAlt, false);
    input_system.OnMouseButtonDown(g_fake_window, Rndr::InputPrimitive::Mouse_LeftButton, Rndr::Vector2i{0, 0});
    input_system.OnGamepadButtonDown(0, Rndr::GamepadButton::A);
    input_system.ProcessSystemEvents(0.3f);
    REQUIRE(context.GetAction("Up")->IsDown());
    REQUIRE(context.GetAction("Fire")->IsDown());
    REQUIRE(context.GetAction("Jump")->IsDown());

    input_system.OnWindowFocusLost(g_fake_window);
    input_system.ProcessSystemEvents(0.3f);
    REQUIRE_FALSE(context.GetAction("Up")->IsDown());
    REQUIRE(context.GetAction("Up")->WasReleased());
    REQUIRE_FALSE(context.GetAction("Fire")->IsDown());
    REQUIRE(context.GetAction("Fire")->WasReleased());
    REQUIRE(context.GetAction("Jump")->IsDown());
    REQUIRE_FALSE(context.GetAction("Open")->IsDown());

    input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::S, false);
    input_system.ProcessSystemEvents(0.3f);
    REQUIRE_FALSE(context.GetAction("Save")->IsDown());
    REQUIRE_FALSE(context.GetAction("Open")->IsDown());
}

TEST_CASE("Losing the window's focus keeps the order of events", "[input]")
{
    Rndr::InputSystem input_system;
    Rndr::InputContext& context = input_system.GetCurrentContext();
    context.AddAction("Up").GetValue().Bind(Rndr::Key::W, Rndr::Trigger::Pressed);

    input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::W, false);
    input_system.OnWindowFocusLost(g_fake_window);
    input_system.ProcessSystemEvents(0.0f);
    REQUIRE_FALSE(context.GetAction("Up")->IsDown());

    input_system.OnWindowFocusLost(g_fake_window);
    input_system.OnButtonDown(g_fake_window, Rndr::InputPrimitive::W, false);
    input_system.ProcessSystemEvents(0.0f);
    REQUIRE(context.GetAction("Up")->IsDown());
}
