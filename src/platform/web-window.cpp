#include "rndr/platform/web-window.hpp"

#if RNDR_WEB

#include "rndr/application.hpp"

Opal::Expected<Opal::ScopePtr<Rndr::GenericWindow>, Rndr::ErrorCode> Rndr::WebWindow::Create(const GenericWindowDesc& desc)
{
    using ResultType = Opal::Expected<Opal::ScopePtr<GenericWindow>, ErrorCode>;
    Opal::ScopePtr<GenericWindow> window = Opal::MakeScoped<GenericWindow, WebWindow>(Opal::GetDefaultAllocator(), desc);
    return ResultType(std::move(window));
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

Rndr::ErrorCode Rndr::WebWindow::SetTitle(const Opal::StringUtf8& title)
{
    (void)title;
    return ErrorCode::FeatureNotSupported;
}

Rndr::NativeWindowHandle Rndr::WebWindow::GetNativeHandle() const
{
    return reinterpret_cast<NativeWindowHandle>(const_cast<WebWindow*>(this));
}

#endif  // RNDR_WEB
