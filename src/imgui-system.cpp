#include "rndr/imgui-system.hpp"

#if RNDR_WINDOWS
#include "backends/imgui_impl_win32.h"
#endif

#include "imgui.h"

#if RNDR_CANVAS
#include "backends/imgui_impl_opengl3.h"
#endif

#include "opal/container/hash-map.h"
#include "opal/container/scope-ptr.h"

#include "rndr/application.hpp"
#include "rndr/log.hpp"
#include "rndr/trace.hpp"

namespace
{
ImGuiKey ToImGuiKey(Rndr::InputPrimitive primitive)
{
    switch (primitive)
    {
        case Rndr::InputPrimitive::Backspace:
            return ImGuiKey_Backspace;
        case Rndr::InputPrimitive::Tab:
            return ImGuiKey_Tab;
        case Rndr::InputPrimitive::Return:
            return ImGuiKey_Enter;
        case Rndr::InputPrimitive::Shift:
            return ImGuiKey_LeftShift;
        case Rndr::InputPrimitive::Control:
            return ImGuiKey_LeftCtrl;
        case Rndr::InputPrimitive::Alt:
            return ImGuiKey_LeftAlt;
        case Rndr::InputPrimitive::Pause:
            return ImGuiKey_Pause;
        case Rndr::InputPrimitive::CapsLock:
            return ImGuiKey_CapsLock;
        case Rndr::InputPrimitive::Escape:
            return ImGuiKey_Escape;
        case Rndr::InputPrimitive::Space:
            return ImGuiKey_Space;
        case Rndr::InputPrimitive::PageUp:
            return ImGuiKey_PageUp;
        case Rndr::InputPrimitive::PageDown:
            return ImGuiKey_PageDown;
        case Rndr::InputPrimitive::End:
            return ImGuiKey_End;
        case Rndr::InputPrimitive::Home:
            return ImGuiKey_Home;
        case Rndr::InputPrimitive::LeftArrow:
            return ImGuiKey_LeftArrow;
        case Rndr::InputPrimitive::UpArrow:
            return ImGuiKey_UpArrow;
        case Rndr::InputPrimitive::RightArrow:
            return ImGuiKey_RightArrow;
        case Rndr::InputPrimitive::DownArrow:
            return ImGuiKey_DownArrow;
        case Rndr::InputPrimitive::Insert:
            return ImGuiKey_Insert;
        case Rndr::InputPrimitive::Delete:
            return ImGuiKey_Delete;
        case Rndr::InputPrimitive::Digit_0:
            return ImGuiKey_0;
        case Rndr::InputPrimitive::Digit_1:
            return ImGuiKey_1;
        case Rndr::InputPrimitive::Digit_2:
            return ImGuiKey_2;
        case Rndr::InputPrimitive::Digit_3:
            return ImGuiKey_3;
        case Rndr::InputPrimitive::Digit_4:
            return ImGuiKey_4;
        case Rndr::InputPrimitive::Digit_5:
            return ImGuiKey_5;
        case Rndr::InputPrimitive::Digit_6:
            return ImGuiKey_6;
        case Rndr::InputPrimitive::Digit_7:
            return ImGuiKey_7;
        case Rndr::InputPrimitive::Digit_8:
            return ImGuiKey_8;
        case Rndr::InputPrimitive::Digit_9:
            return ImGuiKey_9;
        case Rndr::InputPrimitive::A:
            return ImGuiKey_A;
        case Rndr::InputPrimitive::B:
            return ImGuiKey_B;
        case Rndr::InputPrimitive::C:
            return ImGuiKey_C;
        case Rndr::InputPrimitive::D:
            return ImGuiKey_D;
        case Rndr::InputPrimitive::E:
            return ImGuiKey_E;
        case Rndr::InputPrimitive::F:
            return ImGuiKey_F;
        case Rndr::InputPrimitive::G:
            return ImGuiKey_G;
        case Rndr::InputPrimitive::H:
            return ImGuiKey_H;
        case Rndr::InputPrimitive::I:
            return ImGuiKey_I;
        case Rndr::InputPrimitive::J:
            return ImGuiKey_J;
        case Rndr::InputPrimitive::K:
            return ImGuiKey_K;
        case Rndr::InputPrimitive::L:
            return ImGuiKey_L;
        case Rndr::InputPrimitive::M:
            return ImGuiKey_M;
        case Rndr::InputPrimitive::N:
            return ImGuiKey_N;
        case Rndr::InputPrimitive::O:
            return ImGuiKey_O;
        case Rndr::InputPrimitive::P:
            return ImGuiKey_P;
        case Rndr::InputPrimitive::Q:
            return ImGuiKey_Q;
        case Rndr::InputPrimitive::R:
            return ImGuiKey_R;
        case Rndr::InputPrimitive::S:
            return ImGuiKey_S;
        case Rndr::InputPrimitive::T:
            return ImGuiKey_T;
        case Rndr::InputPrimitive::U:
            return ImGuiKey_U;
        case Rndr::InputPrimitive::V:
            return ImGuiKey_V;
        case Rndr::InputPrimitive::W:
            return ImGuiKey_W;
        case Rndr::InputPrimitive::X:
            return ImGuiKey_X;
        case Rndr::InputPrimitive::Y:
            return ImGuiKey_Y;
        case Rndr::InputPrimitive::Z:
            return ImGuiKey_Z;
        case Rndr::InputPrimitive::Numpad_0:
            return ImGuiKey_Keypad0;
        case Rndr::InputPrimitive::Numpad_1:
            return ImGuiKey_Keypad1;
        case Rndr::InputPrimitive::Numpad_2:
            return ImGuiKey_Keypad2;
        case Rndr::InputPrimitive::Numpad_3:
            return ImGuiKey_Keypad3;
        case Rndr::InputPrimitive::Numpad_4:
            return ImGuiKey_Keypad4;
        case Rndr::InputPrimitive::Numpad_5:
            return ImGuiKey_Keypad5;
        case Rndr::InputPrimitive::Numpad_6:
            return ImGuiKey_Keypad6;
        case Rndr::InputPrimitive::Numpad_7:
            return ImGuiKey_Keypad7;
        case Rndr::InputPrimitive::Numpad_8:
            return ImGuiKey_Keypad8;
        case Rndr::InputPrimitive::Numpad_9:
            return ImGuiKey_Keypad9;
        case Rndr::InputPrimitive::Multiply:
            return ImGuiKey_KeypadMultiply;
        case Rndr::InputPrimitive::Add:
            return ImGuiKey_KeypadAdd;
        case Rndr::InputPrimitive::Subtract:
            return ImGuiKey_KeypadSubtract;
        case Rndr::InputPrimitive::Decimal:
            return ImGuiKey_KeypadDecimal;
        case Rndr::InputPrimitive::Divide:
            return ImGuiKey_KeypadDivide;
        case Rndr::InputPrimitive::F1:
            return ImGuiKey_F1;
        case Rndr::InputPrimitive::F2:
            return ImGuiKey_F2;
        case Rndr::InputPrimitive::F3:
            return ImGuiKey_F3;
        case Rndr::InputPrimitive::F4:
            return ImGuiKey_F4;
        case Rndr::InputPrimitive::F5:
            return ImGuiKey_F5;
        case Rndr::InputPrimitive::F6:
            return ImGuiKey_F6;
        case Rndr::InputPrimitive::F7:
            return ImGuiKey_F7;
        case Rndr::InputPrimitive::F8:
            return ImGuiKey_F8;
        case Rndr::InputPrimitive::F9:
            return ImGuiKey_F9;
        case Rndr::InputPrimitive::F10:
            return ImGuiKey_F10;
        case Rndr::InputPrimitive::F11:
            return ImGuiKey_F11;
        case Rndr::InputPrimitive::F12:
            return ImGuiKey_F12;
        case Rndr::InputPrimitive::NumLock:
            return ImGuiKey_NumLock;
        case Rndr::InputPrimitive::ScrollLock:
            return ImGuiKey_ScrollLock;
        case Rndr::InputPrimitive::LeftShift:
            return ImGuiKey_LeftShift;
        case Rndr::InputPrimitive::RightShift:
            return ImGuiKey_RightShift;
        case Rndr::InputPrimitive::LeftCtrl:
            return ImGuiKey_LeftCtrl;
        case Rndr::InputPrimitive::RightCtrl:
            return ImGuiKey_RightCtrl;
        case Rndr::InputPrimitive::LeftAlt:
            return ImGuiKey_LeftAlt;
        case Rndr::InputPrimitive::RightAlt:
            return ImGuiKey_RightAlt;
        case Rndr::InputPrimitive::Semicolon:
            return ImGuiKey_Semicolon;
        case Rndr::InputPrimitive::Plus:
            return ImGuiKey_Equal;
        case Rndr::InputPrimitive::Comma:
            return ImGuiKey_Comma;
        case Rndr::InputPrimitive::Minus:
            return ImGuiKey_Minus;
        case Rndr::InputPrimitive::Period:
            return ImGuiKey_Period;
        case Rndr::InputPrimitive::Slash:
            return ImGuiKey_Slash;
        case Rndr::InputPrimitive::Tilde:
            return ImGuiKey_GraveAccent;
        case Rndr::InputPrimitive::OpenBracket:
            return ImGuiKey_LeftBracket;
        case Rndr::InputPrimitive::CloseBracket:
            return ImGuiKey_RightBracket;
        case Rndr::InputPrimitive::Backslash:
            return ImGuiKey_Backslash;
        case Rndr::InputPrimitive::Apostrophe:
            return ImGuiKey_Apostrophe;
        default:
            return ImGuiKey_None;
    }
}

/** ImGui's index for a mouse button, or -1 for a primitive that is not one. */
int ToImGuiMouseButton(Rndr::InputPrimitive primitive)
{
    switch (primitive)
    {
        case Rndr::InputPrimitive::Mouse_LeftButton:
            return 0;
        case Rndr::InputPrimitive::Mouse_RightButton:
            return 1;
        case Rndr::InputPrimitive::Mouse_MiddleButton:
            return 2;
        case Rndr::InputPrimitive::Mouse_XButton1:
            return 3;
        case Rndr::InputPrimitive::Mouse_XButton2:
            return 4;
        default:
            return -1;
    }
}
}  // namespace

Rndr::ImGuiContext::ImGuiContext(Opal::Ref<Application> app, Opal::Ref<GenericWindow> window, const ImGuiContextDesc& desc)
    : m_app(std::move(app)), m_window(std::move(window))
{

    // Setup Dear ImGui context
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.ConfigFlags |= desc.enable_keyboard_navigation ? ImGuiConfigFlags_NavEnableKeyboard : ImGuiConfigFlags_None;
    io.ConfigFlags |= desc.enable_gamepad_navigation ? ImGuiConfigFlags_NavEnableGamepad : ImGuiConfigFlags_None;

    if (!desc.font_path.IsEmpty())
    {
        io.Fonts->Clear();
        ImFontConfig config;
        config.RasterizerMultiply = desc.alpha_multiplier;
        io.Fonts->AddFontFromFileTTF(desc.font_path.GetData(), desc.font_size_in_pixels, &config);
        io.Fonts->Build();
    }

    const Vector2i window_size = m_window->GetSize();
    io.DisplaySize = ImVec2(static_cast<f32>(window_size.x), static_cast<f32>(window_size.y));

    // Setup Dear ImGui style
    ImGui::StyleColorsDark();

#if RNDR_WINDOWS
    // Setup Platform/Renderer backends
    ImGui_ImplWin32_Init(m_window->GetNativeHandle());
#else
    RNDR_ASSERT(false, "Platform not supported!");
#endif

#if RNDR_CANVAS
    ImGui_ImplOpenGL3_Init("#version 330");
#else
    RNDR_ASSERT(false, "Graphics API not supported!");
#endif

    m_app->RegisterSystemMessageHandler(this);
}

Rndr::ImGuiContext::~ImGuiContext()
{
    if (m_app != nullptr)
    {
        m_app->UnregisterSystemMessageHandler(this);
    }
    Destroy();
}

bool Rndr::ImGuiContext::Destroy()
{
#if RNDR_CANVAS
    ImGui_ImplOpenGL3_Shutdown();
#else
    RNDR_ASSERT(false, "Platform not supported!");
#endif

#if RNDR_WINDOWS
    ImGui_ImplWin32_Shutdown();
#else
    RNDR_ASSERT(false, "Platform not supported!");
#endif

    ImGui::DestroyContext();

    m_window = nullptr;

    return true;
}

void Rndr::ImGuiContext::StartFrame()
{
    if (m_frame_started)
    {
        RNDR_LOG_WARNING("Frame already started!");
        return;
    }

    RNDR_GPU_EVENT_BEGIN("ImGui Context");

#if RNDR_WINDOWS
    ImGui_ImplWin32_NewFrame();
#else
    RNDR_ASSERT(false, "Platform not supported!");
#endif

#if RNDR_CANVAS
    ImGui_ImplOpenGL3_NewFrame();
#else
    RNDR_ASSERT(false, "Platform not supported!");
#endif

    ImGui::NewFrame();

    m_frame_started = true;
}

void Rndr::ImGuiContext::EndFrame()
{
    if (!m_frame_started)
    {
        RNDR_LOG_WARNING("Frame not started!");
        return;
    }

    ImGui::Render();

#if RNDR_CANVAS
    ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
#else
    RNDR_ASSERT(false, "Platform not supported!");
#endif

    RNDR_GPU_EVENT_END("ImGui Context");

    m_frame_started = false;
}

void Rndr::ImGuiContext::OnWindowSizeChanged(const GenericWindow&, i32, i32) {}

bool Rndr::ImGuiContext::OnButtonDown(const GenericWindow& window, InputPrimitive primitive, bool)
{
    if (m_window.GetPtr() != &window)
    {
        return false;
    }
    ImGuiIO& io = ImGui::GetIO();
    if (const ImGuiKey key = ToImGuiKey(primitive); key != ImGuiKey_None)
    {
        io.AddKeyEvent(key, true);
    }
    return true;
}

bool Rndr::ImGuiContext::OnButtonUp(const GenericWindow& window, InputPrimitive primitive, bool)
{
    if (m_window.GetPtr() != &window)
    {
        return false;
    }
    ImGuiIO& io = ImGui::GetIO();
    if (const ImGuiKey key = ToImGuiKey(primitive); key != ImGuiKey_None)
    {
        io.AddKeyEvent(key, false);
    }
    return true;
}

bool Rndr::ImGuiContext::OnCharacter(const GenericWindow& window, uchar32 character, bool)
{
    if (m_window.GetPtr() != &window)
    {
        return false;
    }
    ImGuiIO& io = ImGui::GetIO();
    io.AddInputCharacter(character);
    return true;
}

bool Rndr::ImGuiContext::OnMouseButtonDown(const GenericWindow& window, InputPrimitive primitive, const Vector2i&)
{
    if (m_window.GetPtr() != &window)
    {
        return false;
    }
    if (const int button = ToImGuiMouseButton(primitive); button >= 0)
    {
        ImGuiIO& io = ImGui::GetIO();
        io.AddMouseButtonEvent(button, true);
    }
    return true;
}

bool Rndr::ImGuiContext::OnMouseButtonUp(const GenericWindow& window, InputPrimitive primitive, const Vector2i&)
{
    if (m_window.GetPtr() != &window)
    {
        return false;
    }

    if (const int button = ToImGuiMouseButton(primitive); button >= 0)
    {
        ImGuiIO& io = ImGui::GetIO();
        io.AddMouseButtonEvent(button, false);
    }
    return true;
}

bool Rndr::ImGuiContext::OnMouseDoubleClick(const GenericWindow& window, InputPrimitive primitive, const Vector2i& cursor_position)
{
    // The platform delivers a double click in place of the second press. ImGui counts clicks
    // itself, so it only needs the press.
    return OnMouseButtonDown(window, primitive, cursor_position);
}

bool Rndr::ImGuiContext::OnMouseWheel(const GenericWindow& window, f32 delta, const Vector2i&)
{
    if (m_window.GetPtr() != &window)
    {
        return false;
    }
    ImGuiIO& io = ImGui::GetIO();
    io.AddMouseWheelEvent(0.0f, delta);
    return true;
}

bool Rndr::ImGuiContext::OnMouseMove(const GenericWindow&, f32, f32, const Vector2i&)
{
    return true;
}
