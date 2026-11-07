// What the web backend does, driven from the page: web-platform-test.html sends synthetic DOM events and calls the functions
// exported here, and checks what the backend did against what it expected. html5.h does not run under Node, so this cannot
// be a case in rndr_test; run-web-platform-test.py runs it in a headless browser. See the Application on the web section of
// docs/canvas-web-roadmap.md.

#include <cstdio>

#include <emscripten/em_js.h>
#include <emscripten/emscripten.h>

#include "opal/container/scope-ptr.h"

#include "rndr/application.hpp"
#include "rndr/generic-window.hpp"
#include "rndr/monitor-info.hpp"
#include "rndr/system-message-handler.hpp"

// Each event the backend delivers, as a line in window.rndrEvents. On wasm64 a pointer reaches JavaScript as a BigInt.
EM_JS(void, TestRecordEvent, (const char* line), { (window.rndrEvents = window.rndrEvents || []).push(UTF8ToString(Number(line))); });

// A macro rather than a function, so the format stays a literal that -Wformat checks.
#define TEST_RECORD(...)                                          \
    do                                                            \
    {                                                             \
        char test_line[128];                                      \
        std::snprintf(test_line, sizeof(test_line), __VA_ARGS__); \
        TestRecordEvent(test_line);                               \
    } while (false)

namespace
{

/** Records, and never consumes, so the Application's own handling still runs. */
struct EventRecorder : Rndr::SystemMessageHandler
{
    static int ToInt(Rndr::InputPrimitive primitive) { return static_cast<int>(primitive); }

    bool OnWindowClose(Rndr::GenericWindow&) override
    {
        TEST_RECORD("close");
        return false;
    }
    void OnWindowSizeChanged(const Rndr::GenericWindow&, Rndr::i32 width, Rndr::i32 height) override
    {
        TEST_RECORD("size %d %d", width, height);
    }
    void OnWindowDpiChanged(const Rndr::GenericWindow&, Rndr::f32 scale) override { TEST_RECORD("dpi %.2f", static_cast<double>(scale)); }
    bool OnButtonDown(const Rndr::GenericWindow&, Rndr::InputPrimitive primitive, bool is_repeated) override
    {
        TEST_RECORD("down %d %d", ToInt(primitive), is_repeated ? 1 : 0);
        return false;
    }
    bool OnButtonUp(const Rndr::GenericWindow&, Rndr::InputPrimitive primitive, bool is_repeated) override
    {
        TEST_RECORD("up %d %d", ToInt(primitive), is_repeated ? 1 : 0);
        return false;
    }
    bool OnCharacter(const Rndr::GenericWindow&, Rndr::uchar32 character, bool is_repeated) override
    {
        TEST_RECORD("char %u %d", static_cast<unsigned>(character), is_repeated ? 1 : 0);
        return false;
    }
    bool OnMouseButtonDown(const Rndr::GenericWindow&, Rndr::InputPrimitive primitive, const Rndr::Vector2i& position) override
    {
        TEST_RECORD("mousedown %d %d %d", ToInt(primitive), position.x, position.y);
        return false;
    }
    bool OnMouseButtonUp(const Rndr::GenericWindow&, Rndr::InputPrimitive primitive, const Rndr::Vector2i& position) override
    {
        TEST_RECORD("mouseup %d %d %d", ToInt(primitive), position.x, position.y);
        return false;
    }
    bool OnMouseDoubleClick(const Rndr::GenericWindow&, Rndr::InputPrimitive primitive, const Rndr::Vector2i& position) override
    {
        TEST_RECORD("dblclick %d %d %d", ToInt(primitive), position.x, position.y);
        return false;
    }
    bool OnMouseWheel(const Rndr::GenericWindow&, Rndr::f32 delta, const Rndr::Vector2i& position) override
    {
        TEST_RECORD("wheel %.2f %d %d", static_cast<double>(delta), position.x, position.y);
        return false;
    }
    bool OnMouseMove(const Rndr::GenericWindow&, Rndr::f32 delta_x, Rndr::f32 delta_y, const Rndr::Vector2i& position) override
    {
        TEST_RECORD("move %.0f %.0f %d %d", static_cast<double>(delta_x), static_cast<double>(delta_y), position.x, position.y);
        return false;
    }
};

Rndr::Application* g_app = nullptr;
Rndr::GenericWindow* g_window = nullptr;
EventRecorder g_recorder;
int g_frames = 0;
int g_frames_when_main_returned = -1;
int g_missing_element_error = -1;
int g_second_window_error = -1;

class TestFrames : public Rndr::FrameHandler
{
public:
    explicit TestFrames(Opal::ScopePtr<Rndr::Application> app) : m_app(std::move(app)) {}
    bool Frame(Rndr::f32) override
    {
        m_app->ProcessSystemEvents();
        ++g_frames;
        return true;
    }

private:
    Opal::ScopePtr<Rndr::Application> m_app;
};

}  // namespace

extern "C"
{
    EMSCRIPTEN_KEEPALIVE int test_frames()
    {
        return g_frames;
    }
    EMSCRIPTEN_KEEPALIVE int test_frames_when_main_returned()
    {
        return g_frames_when_main_returned;
    }
    EMSCRIPTEN_KEEPALIVE int test_missing_element_error()
    {
        return g_missing_element_error;
    }
    EMSCRIPTEN_KEEPALIVE int test_second_window_error()
    {
        return g_second_window_error;
    }
    EMSCRIPTEN_KEEPALIVE int test_error_code(int which)
    {
        const Rndr::ErrorCode codes[] = {Rndr::ErrorCode::Success, Rndr::ErrorCode::InvalidArgument, Rndr::ErrorCode::FeatureNotSupported};
        return static_cast<int>(codes[which]);
    }
    EMSCRIPTEN_KEEPALIVE int test_window_width()
    {
        return g_window->GetSize().x;
    }
    EMSCRIPTEN_KEEPALIVE int test_window_height()
    {
        return g_window->GetSize().y;
    }
    EMSCRIPTEN_KEEPALIVE int test_set_title()
    {
        return static_cast<int>(g_window->SetTitle(Opal::StringUtf8("rndr t\xC3\xADtulo")));
    }
    EMSCRIPTEN_KEEPALIVE int test_is_focused()
    {
        return g_window->IsFocused() ? 1 : 0;
    }
    EMSCRIPTEN_KEEPALIVE int test_is_hovered()
    {
        return g_window->IsMouseHovering() ? 1 : 0;
    }
    EMSCRIPTEN_KEEPALIVE void test_show_cursor(int show)
    {
        g_app->ShowCursor(show != 0);
    }
    EMSCRIPTEN_KEEPALIVE int test_is_cursor_visible()
    {
        return g_app->IsCursorVisible() ? 1 : 0;
    }
    EMSCRIPTEN_KEEPALIVE void test_set_cursor_shape(int shape)
    {
        g_window->SetCursorShape(static_cast<Rndr::CursorShape>(shape));
    }
    EMSCRIPTEN_KEEPALIVE void test_set_cursor_mode(int mode)
    {
        g_window->SetCursorPositionMode(static_cast<Rndr::CursorPositionMode>(mode));
    }
    EMSCRIPTEN_KEEPALIVE int test_cursor_x()
    {
        return g_window->GetCursorClientPosition().x;
    }
    EMSCRIPTEN_KEEPALIVE int test_cursor_y()
    {
        return g_window->GetCursorClientPosition().y;
    }
    EMSCRIPTEN_KEEPALIVE int test_set_clipboard()
    {
        return static_cast<int>(g_app->SetClipboardText(Opal::StringUtf8("h\xC3\xA9llo w\xC3\xB6rld")));
    }
    EMSCRIPTEN_KEEPALIVE int test_get_clipboard_error()
    {
        auto text = g_app->GetClipboardText();
        return text.HasValue() ? -1 : static_cast<int>(text.GetError());
    }
    EMSCRIPTEN_KEEPALIVE int test_monitor(int which)
    {
        const Rndr::MonitorInfo monitor = g_app->GetPrimaryMonitor();
        const int values[] = {monitor.size.x,
                              monitor.size.y,
                              monitor.work_area_position.x,
                              monitor.work_area_position.y,
                              monitor.work_area_size.x,
                              monitor.work_area_size.y,
                              static_cast<int>(monitor.dpi_scale * 100.0f + 0.5f),
                              monitor.refresh_rate,
                              static_cast<int>(g_app->GetMonitors().GetSize())};
        return values[which];
    }
}

int main()
{
    auto app = Rndr::Application::Create();
    if (!app.HasValue())
    {
        std::printf("FAIL Application::Create\n");
        return 1;
    }
    Opal::ScopePtr<Rndr::Application> owned = std::move(app.GetValue());
    g_app = owned.Get();
    g_app->RegisterSystemMessageHandler(&g_recorder);

    Rndr::GenericWindowDesc missing;
    missing.web_canvas_selector = "#no-such-canvas";
    auto missing_window = g_app->CreateGenericWindow(missing);
    g_missing_element_error = missing_window.HasValue() ? 0 : static_cast<int>(missing_window.GetError());

    auto window = g_app->CreateGenericWindow(Rndr::GenericWindowDesc{});
    if (!window.HasValue())
    {
        std::printf("FAIL the window on #canvas\n");
        return 1;
    }
    g_window = &window.GetValue().Get();
    auto second_window = g_app->CreateGenericWindow(Rndr::GenericWindowDesc{});
    g_second_window_error = second_window.HasValue() ? 0 : static_cast<int>(second_window.GetError());

    Rndr::Application::RunFrames(Opal::MakeScoped<Rndr::FrameHandler, TestFrames>(Opal::GetDefaultAllocator(), std::move(owned)));
    g_frames_when_main_returned = g_frames;
    return 0;
}
