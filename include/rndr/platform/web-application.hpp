#pragma once

#include "rndr/definitions.hpp"

#if RNDR_WEB

#include "opal/container/dynamic-array.h"
#include "opal/container/scope-ptr.h"

#include "rndr/application.hpp"
#include "rndr/input-primitives.hpp"
#include "rndr/platform-application.hpp"

struct EmscriptenKeyboardEvent;
struct EmscriptenMouseEvent;
struct EmscriptenWheelEvent;

namespace Rndr
{

/**
 * The browser as a platform: one page, one thread and nothing that may block. The DOM fires events between frames, so they wait
 * in a queue and reach the handlers from ProcessSystemEvents, at the point in a frame they do on the desktop. See the Application
 * on the web section of docs/canvas-web-roadmap.md.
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

    /** The one live instance, or null. WebWindow uses it to route the events of its element. */
    static WebApplication* Get();

    /** Start or stop listening to the mouse on a canvas element. */
    void AttachWindow(const char* selector);
    void DetachWindow(const char* selector);

    [[nodiscard]] bool HasFocus() const { return m_has_focus; }
    [[nodiscard]] bool IsMouseOverWindow() const { return m_is_mouse_over_window; }

    /** What the DOM's listeners call. */
    bool OnDomKey(const EmscriptenKeyboardEvent& event, bool is_down);
    bool OnDomMouseButton(const EmscriptenMouseEvent& event, bool is_down);
    bool OnDomDoubleClick(const EmscriptenMouseEvent& event);
    bool OnDomMouseMove(const EmscriptenMouseEvent& event);
    bool OnDomWheel(const EmscriptenWheelEvent& event);
    void OnDomMouseOverWindow(bool is_over);
    void OnDomFocus(bool has_focus);

private:
    enum class EventKind : u8
    {
        ButtonDown,
        ButtonUp,
        Character,
        MouseDown,
        MouseUp,
        DoubleClick,
        MouseMove,
        Wheel
    };

    struct Event
    {
        EventKind kind = EventKind::ButtonDown;
        InputPrimitive primitive = InputPrimitive::Invalid;
        bool is_repeated = false;
        uchar32 character = 0;
        Vector2i position = Vector2i(0);
        f32 delta_x = 0;
        f32 delta_y = 0;
    };

    void Dispatch(const Event& event, const GenericWindow& window);
    void UpdateModifiers(InputPrimitive primitive, bool is_down);
    [[nodiscard]] Vector2i ToClientPosition(const EmscriptenMouseEvent& event) const;

    Opal::DynamicArray<Event> m_events;
    /** Which keys are held, by InputPrimitive. A key let go in another tab sends no key up, so losing the focus releases these. */
    bool m_is_key_down[256] = {};
    bool m_is_cursor_visible = true;
    bool m_has_focus = true;
    bool m_is_mouse_over_window = false;
    Vector2i m_cursor_position = Vector2i(0);
};

/**
 * Application::RunFrames on the web: hands the handler to requestAnimationFrame and returns before the first frame. Only one
 * loop runs at a time, and asking for a second one drops its handler and logs an error.
 * @param handler What to run. Destroyed when its Frame returns false.
 */
void RunFramesInBrowser(Opal::ScopePtr<FrameHandler> handler);

}  // namespace Rndr

#endif  // RNDR_WEB
