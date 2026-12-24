#include "rndr/application.hpp"

#include "opal/allocator.h"
#include "opal/container/in-place-array.h"
#include "opal/container/scope-ptr.h"
#include "opal/logging.h"

#include "rndr/generic-window.hpp"
#include "rndr/input-system.hpp"
#include "rndr/log.hpp"
#include "rndr/monitor-info.hpp"
#include "rndr/platform-application.hpp"
#include "rndr/time.hpp"

#if RNDR_WINDOWS
#include "rndr/platform/windows-application.hpp"
#include "rndr/platform/windows-window.hpp"
#elif RNDR_ANDROID
#include "rndr/platform/android-application.hpp"
#elif RNDR_LINUX
#include "rndr/platform/linux-application.hpp"
#include "rndr/platform/linux-window.hpp"
#elif RNDR_WEB
#include "rndr/platform/web-application.hpp"
#endif

namespace
{
Rndr::Application* g_instance = nullptr;
}  // namespace

Opal::Expected<Opal::ScopePtr<Rndr::Application>, Rndr::ErrorCode> Rndr::Application::Create(const ApplicationDesc& desc)
{
    using ResultType = Opal::Expected<Opal::ScopePtr<Application>, ErrorCode>;
    if (g_instance != nullptr)
    {
        RNDR_LOG_ERROR("Rndr Application already created, only one can be live at a time");
        return ResultType(ErrorCode::InvalidArgument);
    }
#if RNDR_ANDROID
    if (desc.android_application == nullptr)
    {
        RNDR_LOG_ERROR("On Android the Application needs the android_app that android_main was given");
        return ResultType(ErrorCode::InvalidArgument);
    }
#endif
    Opal::ScopePtr<Application> app = Opal::MakeScoped<Application>(nullptr, CreateKey{}, desc);
    if (!app.IsValid() || !app->m_platform_application.IsValid() || (desc.enable_input_system && !app->m_input_system.IsValid()))
    {
        return ResultType(ErrorCode::OutOfMemory);
    }
    g_instance = app.Get();
    return ResultType(std::move(app));
}

Rndr::Application* Rndr::Application::Get()
{
    return g_instance;
}

Rndr::Application& Rndr::Application::GetChecked()
{
    RNDR_ASSERT(g_instance != nullptr, "There is no instance of the Rndr::Application!");
    return *g_instance;
}

Rndr::Application::Application(CreateKey, const ApplicationDesc& desc) : m_desc(desc)
{
#if RNDR_WINDOWS
    m_platform_application = Opal::MakeScoped<PlatformApplication, WindowsApplication>(Opal::GetDefaultAllocator(), this);
#elif RNDR_ANDROID
    m_platform_application =
        Opal::MakeScoped<PlatformApplication, AndroidApplication>(Opal::GetDefaultAllocator(), this, desc.android_application);
#elif RNDR_LINUX
    m_platform_application = Opal::MakeScoped<PlatformApplication, LinuxApplication>(Opal::GetDefaultAllocator(), this);
#elif RNDR_WEB
    m_platform_application = Opal::MakeScoped<PlatformApplication, WebApplication>(Opal::GetDefaultAllocator(), this);
#else
#error "Platform not supported!"
#endif

    if (m_desc.enable_input_system)
    {
        m_input_system = Opal::MakeScoped<InputSystem>(nullptr);
        RegisterSystemMessageHandler(m_input_system.Get());
    }
}

Rndr::Application::~Application()
{
    g_instance = nullptr;
}

Opal::Expected<Opal::Ref<Rndr::GenericWindow>, Rndr::ErrorCode> Rndr::Application::CreateGenericWindow(const GenericWindowDesc& desc)
{
    return m_platform_application->CreateGenericWindow(desc);
}

void Rndr::Application::DestroyGenericWindow(Opal::Ref<GenericWindow> window)
{
    m_platform_application->DestroyGenericWindow(std::move(window));
}

Rndr::InputSystem& Rndr::Application::GetInputSystemChecked() const
{
    RNDR_ASSERT(m_desc.enable_input_system, "Input system not enabled!");
    return *m_input_system;
}

void Rndr::Application::ProcessSystemEvents(u32 timeout_ms)
{
    m_platform_application->ProcessSystemEvents(timeout_ms);
}

void Rndr::Application::RunFrames(Opal::ScopePtr<FrameHandler> handler)
{
    if (!handler.IsValid())
    {
        return;
    }
#if RNDR_WEB
    RunFramesInBrowser(std::move(handler));
#else
    Timestamp previous = GetTimestamp();
    while (true)
    {
        const Timestamp now = GetTimestamp();
        const f32 delta_seconds = static_cast<f32>(GetDuration(previous, now));
        previous = now;
        if (!handler->Frame(delta_seconds))
        {
            break;
        }
    }
#endif
}

void Rndr::Application::ShowCursor(bool show)
{
    m_platform_application->ShowCursor(show);
}

bool Rndr::Application::IsCursorVisible() const
{
    return m_platform_application->IsCursorVisible();
}

bool Rndr::Application::IsGamepadConnected(u8 gamepad_index) const
{
    return m_platform_application->IsGamepadConnected(gamepad_index);
}

void Rndr::Application::SetCursorPosition(const Vector2i& pos)
{
    m_platform_application->SetCursorPosition(pos);
}

Rndr::Vector2i Rndr::Application::GetCursorPosition() const
{
    return m_platform_application->GetCursorPosition();
}

Rndr::ErrorCode Rndr::Application::SetClipboardText(Opal::StringViewUtf8 text)
{
    return m_platform_application->SetClipboardText(text);
}

Opal::Expected<Opal::StringUtf8, Rndr::ErrorCode> Rndr::Application::GetClipboardText()
{
    return m_platform_application->GetClipboardText();
}

Rndr::ErrorCode Rndr::Application::StartTextInput()
{
    return m_platform_application->SetTextInputActive(true);
}

Rndr::ErrorCode Rndr::Application::StopTextInput()
{
    return m_platform_application->SetTextInputActive(false);
}

bool Rndr::Application::IsTextInputActive() const
{
    return m_platform_application->IsTextInputActive();
}

Rndr::ErrorCode Rndr::Application::SetKeepScreenOn(bool keep_on)
{
    return m_platform_application->SetKeepScreenOn(keep_on);
}

bool Rndr::Application::IsKeepScreenOn() const
{
    return m_platform_application->IsKeepScreenOn();
}

Rndr::ErrorCode Rndr::Application::SetSystemBarsDarkContent(bool dark)
{
    return m_platform_application->SetSystemBarsDarkContent(dark);
}

Rndr::ErrorCode Rndr::Application::Vibrate(u32 milliseconds)
{
    return m_platform_application->Vibrate(milliseconds);
}

Rndr::ErrorCode Rndr::Application::Speak(const Opal::StringUtf8& text, const Opal::StringUtf8& language)
{
    return m_platform_application->Speak(text, language);
}

Rndr::ErrorCode Rndr::Application::StopSpeaking()
{
    return m_platform_application->StopSpeaking();
}

Rndr::ErrorCode Rndr::Application::SetSpeechGain(f32 decibels)
{
    return m_platform_application->SetSpeechGain(decibels);
}

Rndr::ErrorCode Rndr::Application::SetSpeechRate(f32 rate)
{
    return m_platform_application->SetSpeechRate(rate);
}

Rndr::LocationPermission Rndr::Application::GetLocationPermission() const
{
    return m_platform_application->GetLocationPermission();
}

Rndr::ErrorCode Rndr::Application::RequestLocationPermission()
{
    return m_platform_application->RequestLocationPermission();
}

Rndr::ErrorCode Rndr::Application::StartLocationUpdates(const LocationUpdatesDesc& desc)
{
    return m_platform_application->StartLocationUpdates(desc);
}

Rndr::ErrorCode Rndr::Application::StopLocationUpdates()
{
    return m_platform_application->StopLocationUpdates();
}

Rndr::ErrorCode Rndr::Application::ShowOngoingNotification(const Opal::StringUtf8& title, const Opal::StringUtf8& text)
{
    return m_platform_application->ShowOngoingNotification(title, text);
}

Rndr::ErrorCode Rndr::Application::HideOngoingNotification()
{
    return m_platform_application->HideOngoingNotification();
}

Opal::DynamicArray<Rndr::MonitorInfo> Rndr::Application::GetMonitors() const
{
    return m_platform_application->GetMonitors();
}

Rndr::MonitorInfo Rndr::Application::GetPrimaryMonitor() const
{
    return m_platform_application->GetPrimaryMonitor();
}

Rndr::MonitorInfo Rndr::Application::GetMonitorAtPosition(const Vector2i& pos) const
{
    return m_platform_application->GetMonitorAtPosition(pos);
}

Rndr::MonitorInfo Rndr::Application::GetMonitorForWindow(const GenericWindow& window) const
{
    return m_platform_application->GetMonitorForWindow(window);
}

void Rndr::Application::RegisterSystemMessageHandler(SystemMessageHandler* handler)
{
    if (handler == nullptr)
    {
        RNDR_LOG_ERROR("Trying to register invalid system message handler!");
        return;
    }
    for (const Opal::Ref<SystemMessageHandler>& system_message_handler : m_system_message_handlers)
    {
        if (system_message_handler.GetPtr() == handler)
        {
            return;
        }
    }
    if (m_system_message_handlers.PushBack(Opal::Ref(*handler)) != Opal::ErrorCode::Success)
    {
        RNDR_LOG_ERROR("Out of memory registering a system message handler");
    }
}

void Rndr::Application::UnregisterSystemMessageHandler(SystemMessageHandler* handler)
{
    for (u64 i = 0; i < m_system_message_handlers.GetSize(); i++)
    {
        const Opal::Ref<SystemMessageHandler>& system_message_handler = *m_system_message_handlers[i];
        if (system_message_handler.GetPtr() == handler)
        {
            (void)m_system_message_handlers.EraseWithSwap(m_system_message_handlers.begin() + i);
            return;
        }
    }
}

bool Rndr::Application::OnWindowClose(GenericWindow& window)
{
    for (const Opal::Ref<SystemMessageHandler>& system_message_handler : m_system_message_handlers)
    {
        if (system_message_handler->OnWindowClose(window))
        {
            return true;
        }
    }
    if (on_window_close.Execute(window))
    {
        return true;
    }
    window.MarkClosed();
    return true;
}

void Rndr::Application::OnWindowSizeChanged(const GenericWindow& window, i32 width, i32 height)
{
    for (const Opal::Ref<SystemMessageHandler>& system_message_handler : m_system_message_handlers)
    {
        system_message_handler->OnWindowSizeChanged(window, width, height);
    }
    on_window_resize.Execute(window, width, height);
}

void Rndr::Application::OnLocationFix(const LocationFix& fix)
{
    for (const Opal::Ref<SystemMessageHandler>& system_message_handler : m_system_message_handlers)
    {
        system_message_handler->OnLocationFix(fix);
    }
    on_location_fix.Execute(fix);
}

void Rndr::Application::OnLocationPermissionChanged(LocationPermission permission)
{
    for (const Opal::Ref<SystemMessageHandler>& system_message_handler : m_system_message_handlers)
    {
        system_message_handler->OnLocationPermissionChanged(permission);
    }
    on_location_permission_change.Execute(permission);
}

void Rndr::Application::OnMonitorChange()
{
    for (const Opal::Ref<SystemMessageHandler>& system_message_handler : m_system_message_handlers)
    {
        system_message_handler->OnMonitorChange();
    }
    on_monitor_change.Execute();
}

void Rndr::Application::OnWindowDpiChanged(const GenericWindow& window, f32 new_dpi_scale)
{
    for (const Opal::Ref<SystemMessageHandler>& system_message_handler : m_system_message_handlers)
    {
        system_message_handler->OnWindowDpiChanged(window, new_dpi_scale);
    }
    on_window_dpi_change.Execute(window, new_dpi_scale);
}

void Rndr::Application::OnWindowNativeHandleChanged(const GenericWindow& window)
{
    for (const Opal::Ref<SystemMessageHandler>& system_message_handler : m_system_message_handlers)
    {
        system_message_handler->OnWindowNativeHandleChanged(window);
    }
    on_window_native_handle_change.Execute(window);
}

void Rndr::Application::OnWindowFocusLost(const GenericWindow& window)
{
    for (const Opal::Ref<SystemMessageHandler>& system_message_handler : m_system_message_handlers)
    {
        system_message_handler->OnWindowFocusLost(window);
    }
}

bool Rndr::Application::OnButtonDown(const GenericWindow& window, InputPrimitive key_code, bool is_repeated)
{
    for (const Opal::Ref<SystemMessageHandler>& system_message_handler : m_system_message_handlers)
    {
        system_message_handler->OnButtonDown(window, key_code, is_repeated);
    }
    return true;
}

bool Rndr::Application::OnButtonUp(const GenericWindow& window, InputPrimitive key_code, bool is_repeated)
{
    for (const Opal::Ref<SystemMessageHandler>& system_message_handler : m_system_message_handlers)
    {
        system_message_handler->OnButtonUp(window, key_code, is_repeated);
    }
    return true;
}

bool Rndr::Application::OnCharacter(const GenericWindow& window, uchar32 character, bool is_repeated)
{
    for (const Opal::Ref<SystemMessageHandler>& system_message_handler : m_system_message_handlers)
    {
        system_message_handler->OnCharacter(window, character, is_repeated);
    }
    return true;
}

bool Rndr::Application::OnMouseButtonDown(const GenericWindow& window, InputPrimitive primitive, const Vector2i& cursor_position)
{
    for (const Opal::Ref<SystemMessageHandler>& system_message_handler : m_system_message_handlers)
    {
        system_message_handler->OnMouseButtonDown(window, primitive, cursor_position);
    }
    return true;
}

bool Rndr::Application::OnMouseButtonUp(const GenericWindow& window, InputPrimitive primitive, const Vector2i& cursor_position)
{
    for (const Opal::Ref<SystemMessageHandler>& system_message_handler : m_system_message_handlers)
    {
        system_message_handler->OnMouseButtonUp(window, primitive, cursor_position);
    }
    return true;
}

bool Rndr::Application::OnMouseDoubleClick(const GenericWindow& window, InputPrimitive primitive, const Vector2i& cursor_position)
{
    for (const Opal::Ref<SystemMessageHandler>& system_message_handler : m_system_message_handlers)
    {
        system_message_handler->OnMouseDoubleClick(window, primitive, cursor_position);
    }
    return true;
}

bool Rndr::Application::OnMouseWheel(const GenericWindow& window, f32 wheel_delta, const Vector2i& cursor_position)
{
    for (const Opal::Ref<SystemMessageHandler>& system_message_handler : m_system_message_handlers)
    {
        system_message_handler->OnMouseWheel(window, wheel_delta, cursor_position);
    }
    return true;
}

bool Rndr::Application::OnMouseMove(const GenericWindow& window, f32 delta_x, f32 delta_y, const Vector2i& cursor_position)
{
    for (const Opal::Ref<SystemMessageHandler>& system_message_handler : m_system_message_handlers)
    {
        system_message_handler->OnMouseMove(window, delta_x, delta_y, cursor_position);
    }
    return true;
}

bool Rndr::Application::OnGamepadButtonDown(u8 gamepad_index, GamepadButton button)
{
    for (const Opal::Ref<SystemMessageHandler>& system_message_handler : m_system_message_handlers)
    {
        system_message_handler->OnGamepadButtonDown(gamepad_index, button);
    }
    return true;
}

bool Rndr::Application::OnGamepadButtonUp(u8 gamepad_index, GamepadButton button)
{
    for (const Opal::Ref<SystemMessageHandler>& system_message_handler : m_system_message_handlers)
    {
        system_message_handler->OnGamepadButtonUp(gamepad_index, button);
    }
    return true;
}

bool Rndr::Application::OnGamepadAxis(u8 gamepad_index, GamepadAxis axis, f32 value)
{
    for (const Opal::Ref<SystemMessageHandler>& system_message_handler : m_system_message_handlers)
    {
        system_message_handler->OnGamepadAxis(gamepad_index, axis, value);
    }
    return true;
}

void Rndr::Application::OnGamepadConnectionChanged(u8 gamepad_index, bool is_connected)
{
    for (const Opal::Ref<SystemMessageHandler>& system_message_handler : m_system_message_handlers)
    {
        system_message_handler->OnGamepadConnectionChanged(gamepad_index, is_connected);
    }
    on_gamepad_connection_change.Execute(gamepad_index, is_connected);
}
