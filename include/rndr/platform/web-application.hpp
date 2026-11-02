#pragma once

#include "rndr/definitions.hpp"

#if RNDR_WEB

#include "opal/container/scope-ptr.h"

#include "rndr/application.hpp"
#include "rndr/platform-application.hpp"

namespace Rndr
{

/**
 * The browser as a platform: one page, one thread and nothing that may block. See the Application on the web section of
 * docs/canvas-web-roadmap.md.
 */
class WebApplication : public PlatformApplication
{
public:
    explicit WebApplication(struct SystemMessageHandler* message_handler);
    ~WebApplication() override;

    /** @param timeout_ms Ignored: the page cannot wait for an event, since events only arrive once it returns to the browser. */
    void ProcessSystemEvents(u32 timeout_ms) override;

    void ShowCursor(bool show) override;
    [[nodiscard]] bool IsCursorVisible() const override;
    void SetCursorPosition(const Vector2i& pos) override;
    [[nodiscard]] Vector2i GetCursorPosition() const override;

    ErrorCode SetClipboardText(const Opal::StringUtf8& text) override;
    [[nodiscard]] Opal::Expected<Opal::StringUtf8, ErrorCode> GetClipboardText() override;

    [[nodiscard]] Opal::DynamicArray<MonitorInfo> GetMonitors() const override;
    [[nodiscard]] MonitorInfo GetPrimaryMonitor() const override;
    [[nodiscard]] MonitorInfo GetMonitorAtPosition(const Vector2i& pos) const override;
    [[nodiscard]] MonitorInfo GetMonitorForWindow(const GenericWindow& window) const override;

private:
    bool m_is_cursor_visible = true;
};

/**
 * Application::RunFrames on the web: hands the handler to requestAnimationFrame and returns before the first frame. Only one
 * loop runs at a time, and asking for a second one drops its handler and logs an error.
 * @param handler What to run. Destroyed when its Frame returns false.
 */
void RunFramesInBrowser(Opal::ScopePtr<FrameHandler> handler);

}  // namespace Rndr

#endif  // RNDR_WEB
