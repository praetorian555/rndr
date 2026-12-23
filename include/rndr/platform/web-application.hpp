#pragma once

#include "rndr/definitions.hpp"
#include "rndr/export.h"

#if RNDR_WEB

#include "opal/container/dynamic-array.h"
#include "opal/container/scope-ptr.h"

#include "rndr/application.hpp"
#include "rndr/input-primitives.hpp"
#include "rndr/platform-application.hpp"

struct EmscriptenKeyboardEvent;
struct EmscriptenMouseEvent;
struct EmscriptenWheelEvent;

OPAL_START_EXPORTED_TYPES

namespace Rndr
{

/**
 * The browser as a platform: one page, one thread and nothing that may block. The DOM fires events between frames, so they wait
 * in a queue and reach the handlers from ProcessSystemEvents, at the point in a frame they do on the desktop. See the Application
 * on the web section of docs/canvas-web-roadmap.md.
 */
class RNDR_API WebApplication : public PlatformApplication
{
public:
    explicit WebApplication(struct SystemMessageHandler* message_handler);
    ~WebApplication() override;

    /** @param timeout_ms Ignored: the page cannot wait for an event, since events only arrive once it returns to the browser. */
    void ProcessSystemEvents(u32 timeout_ms) override;

    /** Sets the canvas's CSS cursor to none, or back to the window's shape. */
    void ShowCursor(bool show) override;
    [[nodiscard]] bool IsCursorVisible() const override;
    /** Does nothing: a page cannot move the cursor. CursorPositionMode::ResetToCenter locks the pointer instead. */
    void SetCursorPosition(const Vector2i& pos) override;
    /** @return The cursor on the canvas, in device pixels, not on the screen, which a page cannot see. While the pointer is locked,
     * the canvas's center. */
    [[nodiscard]] Vector2i GetCursorPosition() const override;

    /**
     * Hands the text to the browser's clipboard, which takes it later: the call cannot report a refusal, which goes to the browser's
     * console. A browser refuses a page that does not have the focus, and Firefox and Safari a call outside a click or a key.
     * @return ErrorCode::FeatureNotSupported when the page has no clipboard, which needs a secure context such as https or localhost.
     */
    ErrorCode SetClipboardText(Opal::StringViewUtf8 text) override;
    /** @return ErrorCode::FeatureNotSupported: the browser's clipboard answers later, and nothing has needed to wait for it yet. */
    [[nodiscard]] Opal::Expected<Opal::StringUtf8, ErrorCode> GetClipboardText() override;

    /** The one screen the browser shows a page, from window.screen, in device pixels. Its refresh rate is not known, so it is 60. */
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
    [[nodiscard]] bool IsPointerLocked() const { return m_is_pointer_locked; }

    /** What the DOM's listeners call. */
    bool OnDomKey(const EmscriptenKeyboardEvent& event, bool is_down);
    bool OnDomMouseButton(const EmscriptenMouseEvent& event, bool is_down);
    bool OnDomDoubleClick(const EmscriptenMouseEvent& event);
    bool OnDomMouseMove(const EmscriptenMouseEvent& event);
    bool OnDomWheel(const EmscriptenWheelEvent& event);
    void OnDomMouseOverWindow(bool is_over);
    void OnDomFocus(bool has_focus);
    void OnDomPointerLockChange(bool is_locked);
    void OnDomPointerLockError();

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
    /**
     * CursorPositionMode::ResetToCenter is the browser's pointer lock. A page may only lock it from a click or a key, so the request
     * waits for the next one, and the user can let go with Escape, after which the next click locks it again.
     */
    void UpdatePointerLock(const GenericWindow& window);
    [[nodiscard]] Vector2i ToClientPosition(const EmscriptenMouseEvent& event) const;

    Opal::DynamicArray<Event> m_events;
    /** Which keys are held, by InputPrimitive. A key let go in another tab sends no key up, so losing the focus releases these. */
    bool m_is_key_down[256] = {};
    bool m_is_cursor_visible = true;
    bool m_has_focus = true;
    bool m_is_mouse_over_window = false;
    bool m_is_pointer_locked = false;
    /** A lock asked for and not granted yet, so a frame does not ask again. */
    bool m_is_pointer_lock_requested = false;
    /** The browser refused the last request, as Chrome does for a second of an Escape. The next click asks again. */
    bool m_is_pointer_lock_refused = false;
    Vector2i m_cursor_position = Vector2i(0);
};

/**
 * Application::RunFrames on the web: hands the handler to requestAnimationFrame and returns before the first frame. Only one
 * loop runs at a time, and asking for a second one drops its handler and logs an error.
 * @param handler What to run. Destroyed when its Frame returns false.
 */
RNDR_API void RunFramesInBrowser(Opal::ScopePtr<FrameHandler> handler);

}  // namespace Rndr

OPAL_END_EXPORTED_TYPES

#endif  // RNDR_WEB
