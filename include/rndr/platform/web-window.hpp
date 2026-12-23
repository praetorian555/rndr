#pragma once

#include "rndr/definitions.hpp"
#include "rndr/export.h"

#if RNDR_WEB

#include "opal/container/expected.h"
#include "opal/container/scope-ptr.h"
#include "opal/container/string.h"

#include "rndr/error-codes.hpp"
#include "rndr/generic-window.hpp"
#include "rndr/types.hpp"

OPAL_START_EXPORTED_TYPES

namespace Rndr
{

struct SystemMessageHandler;

/**
 * A canvas element on the page. The page lays it out, so what moves or decorates a desktop window does nothing here. GetSize is
 * the element's size in device pixels, which the drawing buffer follows, and GetNativeHandle is its CSS selector.
 */
class RNDR_API WebWindow : public GenericWindow
{
    struct CreateKey
    {
        explicit CreateKey() = default;
    };

public:
    /**
     * Takes over the canvas element desc names.
     * @return ErrorCode::InvalidArgument when the page has no such element, ErrorCode::FeatureNotSupported when a window is
     * already live, since a page gets one.
     */
    [[nodiscard]] static Opal::Expected<Opal::ScopePtr<GenericWindow>, ErrorCode> Create(const GenericWindowDesc& desc);

    ~WebWindow() override;

    ErrorCode RequestClose() override;

    ErrorCode Reshape(i32 pos_x, i32 pos_y, i32 width, i32 height) override;
    ErrorCode MoveTo(i32 pos_x, i32 pos_y) override;
    void BringToFront() override {}
    void Destroy() override {}
    void Minimize() override {}
    void Maximize() override {}
    void Restore() override {}
    void Enable(bool enable) override { m_is_enabled = enable; }
    void Show() override {}
    void Hide() override {}
    void Focus() override {}

    void SetMode(GenericWindowMode mode) override { (void)mode; }
    ErrorCode SetOpacity(f32 opacity) override;
    ErrorCode SetTitle(Opal::StringViewUtf8 title) override;

    void SetResizable(bool resizable) override { (void)resizable; }
    void SetTitleBarVisible(bool visible) override { (void)visible; }
    void SetBorderVisible(bool visible) override { (void)visible; }
    void SetMinimizeSupported(bool supported) override { (void)supported; }
    void SetMaximizeSupported(bool supported) override { (void)supported; }
    void SetCloseSupported(bool supported) override { (void)supported; }
    void SetVisibleInTaskbar(bool visible) override { (void)visible; }
    void SetAlwaysOnTop(bool always_on_top) override { (void)always_on_top; }

    [[nodiscard]] bool IsMaximized() const override { return false; }
    [[nodiscard]] bool IsMinimized() const override { return false; }
    [[nodiscard]] bool IsVisible() const override;
    [[nodiscard]] bool IsFocused() const override;
    [[nodiscard]] bool IsEnabled() const override { return m_is_enabled; }
    [[nodiscard]] bool IsBorderlessFullscreen() const override { return false; }
    [[nodiscard]] bool IsResizable() const override { return false; }
    [[nodiscard]] bool IsWindowed() const override { return true; }
    [[nodiscard]] bool IsMouseHovering() const override;

    void EnableHighPrecisionCursorMode(bool enable) override { (void)enable; }
    [[nodiscard]] bool IsHighPrecisionCursorModeEnabled() const override { return false; }

    /** Sets the canvas's CSS cursor, which the browser shows at once. */
    void SetCursorShape(CursorShape shape) override;

    [[nodiscard]] Vector2i GetPosition() const override { return Vector2i(0); }
    [[nodiscard]] Vector2i GetSize() const override { return Vector2i(m_width, m_height); }
    [[nodiscard]] Vector2i GetCursorClientPosition() const override;
    [[nodiscard]] GenericWindowMode GetMode() const override { return GenericWindowMode::Windowed; }
    [[nodiscard]] NativeWindowHandle GetNativeHandle() const override;
    [[nodiscard]] NativeDisplayHandle GetNativeDisplayHandle() const override { return nullptr; }

public:
    /** Used by Create; call Create instead. */
    WebWindow(CreateKey, const GenericWindowDesc& desc) : GenericWindow(desc) {}

private:
    /** ProcessSystemEvents calls Refresh, since a page's layout can change the element at any time without an event. */
    friend class WebApplication;

    /** Sizes the drawing buffer. The page may give the element no CSS size, in which case the desc does. */
    void Initialize();
    /** Follows the element's CSS size and the page's device pixel ratio, reporting what changed. */
    void Refresh(SystemMessageHandler& message_handler);
    /** Sets the drawing buffer to a CSS size in device pixels. */
    void ApplySize(f64 css_width, f64 css_height);
    /** Sets the element's CSS cursor from its shape, or to none while Application::ShowCursor hides it. */
    void ApplyCursor();

    Opal::StringUtf8 m_selector;
    bool m_is_enabled = true;
    i32 m_width = 0;
    i32 m_height = 0;
};

}  // namespace Rndr

OPAL_END_EXPORTED_TYPES

#endif  // RNDR_WEB
