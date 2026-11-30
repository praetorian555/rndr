#include "rndr/platform/web-window.hpp"

#if RNDR_WEB

#include <emscripten/em_js.h>
#include <emscripten/emscripten.h>
#include <emscripten/html5.h>

#include "rndr/application.hpp"
#include "rndr/log.hpp"
#include "rndr/platform/web-application.hpp"
#include "rndr/system-message-handler.hpp"

// On wasm64 a pointer reaches JavaScript as a BigInt, which UTF8ToString does not take.
EM_JS(void, RndrSetElementCursor, (const char* selector, const char* cursor), {
    document.querySelector(UTF8ToString(Number(selector))).style.cursor = UTF8ToString(Number(cursor));
});

namespace
{
bool g_is_window_live = false;

/** @return The CSS cursor that draws a shape. */
const char* ToCssCursor(Rndr::CursorShape shape)
{
    switch (shape)
    {
        case Rndr::CursorShape::IBeam:
            return "text";
        case Rndr::CursorShape::Hand:
            return "pointer";
        case Rndr::CursorShape::Crosshair:
            return "crosshair";
        case Rndr::CursorShape::ResizeHorizontal:
            return "ew-resize";
        case Rndr::CursorShape::ResizeVertical:
            return "ns-resize";
        case Rndr::CursorShape::ResizeDiagonalDown:
            return "nwse-resize";
        case Rndr::CursorShape::ResizeDiagonalUp:
            return "nesw-resize";
        case Rndr::CursorShape::ResizeAll:
            return "move";
        case Rndr::CursorShape::NotAllowed:
            return "not-allowed";
        case Rndr::CursorShape::Wait:
            return "wait";
        case Rndr::CursorShape::Progress:
            return "progress";
        case Rndr::CursorShape::Help:
            return "help";
        case Rndr::CursorShape::Arrow:
        case Rndr::CursorShape::Count:
            break;
    }
    return "default";
}

Rndr::i32 ToDevicePixels(Rndr::f64 css_size, Rndr::f64 device_pixel_ratio)
{
    const Rndr::i32 size = static_cast<Rndr::i32>(css_size * device_pixel_ratio + 0.5);
    return size > 0 ? size : 1;
}
}  // namespace

Opal::Expected<Opal::ScopePtr<Rndr::GenericWindow>, Rndr::ErrorCode> Rndr::WebWindow::Create(const GenericWindowDesc& desc)
{
    using ResultType = Opal::Expected<Opal::ScopePtr<GenericWindow>, ErrorCode>;
    if (g_is_window_live)
    {
        RNDR_LOG_ERROR("A page has one window, and one is live");
        return ResultType(ErrorCode::FeatureNotSupported);
    }
    f64 css_width = 0;
    f64 css_height = 0;
    if (desc.web_canvas_selector == nullptr ||
        emscripten_get_element_css_size(desc.web_canvas_selector, &css_width, &css_height) != EMSCRIPTEN_RESULT_SUCCESS)
    {
        RNDR_LOG_ERROR("The page has no canvas element '{}'", desc.web_canvas_selector != nullptr ? desc.web_canvas_selector : "");
        return ResultType(ErrorCode::InvalidArgument);
    }
    Opal::ScopePtr<GenericWindow> window = Opal::MakeScoped<GenericWindow, WebWindow>(Opal::GetDefaultAllocator(), CreateKey{}, desc);
    if (!window.IsValid())
    {
        return ResultType(ErrorCode::OutOfMemory);
    }
    auto* web_window = static_cast<WebWindow*>(window.Get());
    OPAL_TRY(web_window->m_selector.Assign(desc.web_canvas_selector != nullptr ? desc.web_canvas_selector : ""));
    web_window->Initialize();
    g_is_window_live = true;
    return ResultType(std::move(window));
}

Rndr::WebWindow::~WebWindow()
{
    g_is_window_live = false;
    if (WebApplication* application = WebApplication::Get(); application != nullptr)
    {
        application->DetachWindow(*m_selector);
    }
}

void Rndr::WebWindow::Initialize()
{
    SetDpiScale(static_cast<f32>(emscripten_get_device_pixel_ratio()));
    f64 css_width = 0;
    f64 css_height = 0;
    emscripten_get_element_css_size(*m_selector, &css_width, &css_height);

    // An element the page leaves unsized takes its layout size from the drawing buffer, and following that would grow it every frame.
    emscripten_set_canvas_element_size(*m_selector, static_cast<int>(css_width) + 1, static_cast<int>(css_height) + 1);
    f64 probed_width = 0;
    f64 probed_height = 0;
    emscripten_get_element_css_size(*m_selector, &probed_width, &probed_height);
    if (probed_width != css_width)
    {
        css_width = m_desc.width;
        css_height = m_desc.height;
        emscripten_set_element_css_size(*m_selector, css_width, css_height);
    }
    ApplySize(css_width, css_height);
    ApplyCursor();
    if (WebApplication* application = WebApplication::Get(); application != nullptr)
    {
        application->AttachWindow(*m_selector);
    }
}

void Rndr::WebWindow::Refresh(SystemMessageHandler& message_handler)
{
    const f64 device_pixel_ratio = emscripten_get_device_pixel_ratio();
    if (static_cast<f32>(device_pixel_ratio) != GetDpiScale())
    {
        const f32 new_dpi_scale = static_cast<f32>(device_pixel_ratio);
        SetDpiScale(new_dpi_scale);
        on_dpi_change.Execute(new_dpi_scale);
        message_handler.OnWindowDpiChanged(*this, new_dpi_scale);
    }

    f64 css_width = 0;
    f64 css_height = 0;
    // A hidden element measures zero, and the window keeps its size until it is back.
    if (emscripten_get_element_css_size(*m_selector, &css_width, &css_height) != EMSCRIPTEN_RESULT_SUCCESS || css_width <= 0 || css_height <= 0)
    {
        return;
    }
    const i32 width = ToDevicePixels(css_width, device_pixel_ratio);
    const i32 height = ToDevicePixels(css_height, device_pixel_ratio);
    if (width != m_width || height != m_height)
    {
        ApplySize(css_width, css_height);
        message_handler.OnWindowSizeChanged(*this, m_width, m_height);
    }
}

void Rndr::WebWindow::ApplySize(f64 css_width, f64 css_height)
{
    const f64 device_pixel_ratio = emscripten_get_device_pixel_ratio();
    m_width = ToDevicePixels(css_width, device_pixel_ratio);
    m_height = ToDevicePixels(css_height, device_pixel_ratio);
    emscripten_set_canvas_element_size(*m_selector, m_width, m_height);
}

void Rndr::WebWindow::SetCursorShape(CursorShape shape)
{
    GenericWindow::SetCursorShape(shape);
    ApplyCursor();
}

void Rndr::WebWindow::ApplyCursor()
{
    const WebApplication* application = WebApplication::Get();
    const bool is_visible = application == nullptr || application->IsCursorVisible();
    RndrSetElementCursor(*m_selector, is_visible ? ToCssCursor(GetCursorShape()) : "none");
}

Rndr::ErrorCode Rndr::WebWindow::RequestClose()
{
    if (m_is_closed)
    {
        return ErrorCode::WindowAlreadyClosed;
    }
    Application::GetChecked().OnWindowClose(*this);
    return ErrorCode::Success;
}

Rndr::ErrorCode Rndr::WebWindow::Reshape(i32 pos_x, i32 pos_y, i32 width, i32 height)
{
    (void)pos_x;
    (void)pos_y;
    (void)width;
    (void)height;
    return ErrorCode::FeatureNotSupported;
}

Rndr::ErrorCode Rndr::WebWindow::MoveTo(i32 pos_x, i32 pos_y)
{
    (void)pos_x;
    (void)pos_y;
    return ErrorCode::FeatureNotSupported;
}

Rndr::ErrorCode Rndr::WebWindow::SetOpacity(f32 opacity)
{
    (void)opacity;
    return ErrorCode::FeatureNotSupported;
}

Rndr::ErrorCode Rndr::WebWindow::SetTitle(Opal::StringViewUtf8 title)
{
    OPAL_TRY_LET(const Opal::StringUtf8 terminated, title.ToString());
    emscripten_set_window_title(*terminated);
    return ErrorCode::Success;
}

bool Rndr::WebWindow::IsVisible() const
{
    EmscriptenVisibilityChangeEvent status;
    return emscripten_get_visibility_status(&status) != EMSCRIPTEN_RESULT_SUCCESS || !status.hidden;
}

bool Rndr::WebWindow::IsFocused() const
{
    const WebApplication* application = WebApplication::Get();
    return application != nullptr && application->HasFocus();
}

bool Rndr::WebWindow::IsMouseHovering() const
{
    const WebApplication* application = WebApplication::Get();
    return application != nullptr && application->IsMouseOverWindow();
}

Rndr::Vector2i Rndr::WebWindow::GetCursorClientPosition() const
{
    const WebApplication* application = WebApplication::Get();
    return application != nullptr ? application->GetCursorPosition() : Vector2i(0);
}

Rndr::NativeWindowHandle Rndr::WebWindow::GetNativeHandle() const
{
    return reinterpret_cast<NativeWindowHandle>(const_cast<char*>(*m_selector));
}

#endif  // RNDR_WEB
