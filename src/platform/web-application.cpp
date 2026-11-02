#include "rndr/platform/web-application.hpp"

#if RNDR_WEB

#include <emscripten/html5.h>

#include "rndr/log.hpp"
#include "rndr/platform/web-window.hpp"

namespace
{
// requestAnimationFrame stops in a hidden tab, so the first frame back would otherwise report the whole time away.
constexpr Rndr::f32 k_longest_delta_seconds = 0.25f;

Opal::ScopePtr<Rndr::FrameHandler> g_frame_handler;
double g_previous_frame_ms = -1.0;

bool RunFrame(double now_ms, void*)
{
    const double elapsed_ms = g_previous_frame_ms < 0.0 ? 0.0 : now_ms - g_previous_frame_ms;
    g_previous_frame_ms = now_ms;
    const Rndr::f32 delta_seconds = static_cast<Rndr::f32>(elapsed_ms / 1000.0);
    if (g_frame_handler->Frame(delta_seconds < k_longest_delta_seconds ? delta_seconds : k_longest_delta_seconds))
    {
        return true;
    }
    g_frame_handler.Reset();
    g_previous_frame_ms = -1.0;
    return false;
}
}  // namespace

void Rndr::RunFramesInBrowser(Opal::ScopePtr<FrameHandler> handler)
{
    if (g_frame_handler.IsValid())
    {
        RNDR_LOG_ERROR("A frame loop is already running, and the browser runs one at a time");
        return;
    }
    g_frame_handler = std::move(handler);
    emscripten_request_animation_frame_loop(&RunFrame, nullptr);
}

Rndr::WebApplication::WebApplication(SystemMessageHandler* message_handler) : PlatformApplication(message_handler) {}

Rndr::WebApplication::~WebApplication() = default;

void Rndr::WebApplication::ProcessSystemEvents(u32 timeout_ms)
{
    (void)timeout_ms;
    for (const Opal::ScopePtr<GenericWindow>& window : m_generic_windows)
    {
        static_cast<WebWindow*>(window.Get())->Refresh(*m_message_handler);
    }
}

void Rndr::WebApplication::ShowCursor(bool show)
{
    m_is_cursor_visible = show;
}

bool Rndr::WebApplication::IsCursorVisible() const
{
    return m_is_cursor_visible;
}

void Rndr::WebApplication::SetCursorPosition(const Vector2i& pos)
{
    // A page cannot move the cursor.
    (void)pos;
}

Rndr::Vector2i Rndr::WebApplication::GetCursorPosition() const
{
    return Vector2i(0);
}

Rndr::ErrorCode Rndr::WebApplication::SetClipboardText(const Opal::StringUtf8& text)
{
    (void)text;
    return ErrorCode::FeatureNotSupported;
}

Opal::Expected<Opal::StringUtf8, Rndr::ErrorCode> Rndr::WebApplication::GetClipboardText()
{
    return Opal::Expected<Opal::StringUtf8, ErrorCode>(ErrorCode::FeatureNotSupported);
}

Opal::DynamicArray<Rndr::MonitorInfo> Rndr::WebApplication::GetMonitors() const
{
    Opal::DynamicArray<MonitorInfo> monitors;
    monitors.PushBack(GetPrimaryMonitor());
    return monitors;
}

Rndr::MonitorInfo Rndr::WebApplication::GetPrimaryMonitor() const
{
    int width = 0;
    int height = 0;
    emscripten_get_screen_size(&width, &height);
    MonitorInfo monitor;
    monitor.name = "Browser";
    monitor.size = Vector2i(width, height);
    monitor.work_area_size = monitor.size;
    monitor.dpi_scale = static_cast<f32>(emscripten_get_device_pixel_ratio());
    monitor.is_primary = true;
    return monitor;
}

Rndr::MonitorInfo Rndr::WebApplication::GetMonitorAtPosition(const Vector2i& pos) const
{
    (void)pos;
    return GetPrimaryMonitor();
}

Rndr::MonitorInfo Rndr::WebApplication::GetMonitorForWindow(const GenericWindow& window) const
{
    (void)window;
    return GetPrimaryMonitor();
}

#endif  // RNDR_WEB
