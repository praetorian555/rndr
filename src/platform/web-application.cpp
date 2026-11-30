#include "rndr/platform/web-application.hpp"

#if RNDR_WEB

#include <cstdlib>
#include <cstring>

#include <emscripten/em_js.h>
#include <emscripten/html5.h>

#include "rndr/log.hpp"
#include "rndr/platform/web-window.hpp"
#include "rndr/system-message-handler.hpp"

// A right button is the game's, and html5.h has no listener for the menu the browser would open on it. On wasm64 a pointer reaches
// JavaScript as a BigInt, which UTF8ToString does not take.
EM_JS(void, RndrSetContextMenuBlocked, (const char* selector, bool blocked), {
    document.querySelector(UTF8ToString(Number(selector))).oncontextmenu = blocked ? function(event) { event.preventDefault(); } : null;
});

// The clipboard answers with a promise, after the call has returned, so a refusal can only reach the console.
EM_JS(int, RndrWriteClipboard, (const char* text), {
    if (!navigator.clipboard || !navigator.clipboard.writeText) {
        return 0;
    }
    navigator.clipboard.writeText(UTF8ToString(Number(text))).catch(function(error) {
        console.error('The browser refused the clipboard text: ' + error);
    });
    return 1;
});

// What html5.h leaves out of window.screen: the area outside the taskbar and the like. availLeft and availTop are not in every browser.
EM_JS(int, RndrGetScreenValue, (int which), {
    var values = [screen.width, screen.height, screen.availLeft || 0, screen.availTop || 0, screen.availWidth, screen.availHeight];
    return values[which] | 0;
});

namespace
{
// requestAnimationFrame stops in a hidden tab, so the first frame back would otherwise report the whole time away.
constexpr Rndr::f32 k_longest_delta_seconds = 0.25f;

// One notch of a wheel, in the units a browser reports it in: pixels, lines or pages.
constexpr Rndr::f32 k_pixels_per_wheel_notch = 100.0f;
constexpr Rndr::f32 k_lines_per_wheel_notch = 3.0f;

Opal::ScopePtr<Rndr::FrameHandler> g_frame_handler;
double g_previous_frame_ms = -1.0;
Rndr::WebApplication* g_web_application = nullptr;

struct NamedKey
{
    const char* code;
    Rndr::InputPrimitive primitive;
};

constexpr NamedKey k_named_keys[] = {
    {"Backspace", Rndr::InputPrimitive::Backspace},
    {"Tab", Rndr::InputPrimitive::Tab},
    {"Enter", Rndr::InputPrimitive::Return},
    {"NumpadEnter", Rndr::InputPrimitive::Return},
    {"ShiftLeft", Rndr::InputPrimitive::LeftShift},
    {"ShiftRight", Rndr::InputPrimitive::RightShift},
    {"ControlLeft", Rndr::InputPrimitive::LeftCtrl},
    {"ControlRight", Rndr::InputPrimitive::RightCtrl},
    {"AltLeft", Rndr::InputPrimitive::LeftAlt},
    {"AltRight", Rndr::InputPrimitive::RightAlt},
    {"MetaLeft", Rndr::InputPrimitive::LeftLogo},
    {"MetaRight", Rndr::InputPrimitive::RightLogo},
    {"Pause", Rndr::InputPrimitive::Pause},
    {"CapsLock", Rndr::InputPrimitive::CapsLock},
    {"Escape", Rndr::InputPrimitive::Escape},
    {"Space", Rndr::InputPrimitive::Space},
    {"PageUp", Rndr::InputPrimitive::PageUp},
    {"PageDown", Rndr::InputPrimitive::PageDown},
    {"End", Rndr::InputPrimitive::End},
    {"Home", Rndr::InputPrimitive::Home},
    {"ArrowLeft", Rndr::InputPrimitive::LeftArrow},
    {"ArrowUp", Rndr::InputPrimitive::UpArrow},
    {"ArrowRight", Rndr::InputPrimitive::RightArrow},
    {"ArrowDown", Rndr::InputPrimitive::DownArrow},
    {"Insert", Rndr::InputPrimitive::Insert},
    {"Delete", Rndr::InputPrimitive::Delete},
    {"NumpadMultiply", Rndr::InputPrimitive::Multiply},
    {"NumpadAdd", Rndr::InputPrimitive::Add},
    {"NumpadSubtract", Rndr::InputPrimitive::Subtract},
    {"NumpadDecimal", Rndr::InputPrimitive::Decimal},
    {"NumpadDivide", Rndr::InputPrimitive::Divide},
    {"NumLock", Rndr::InputPrimitive::NumLock},
    {"ScrollLock", Rndr::InputPrimitive::ScrollLock},
    {"Semicolon", Rndr::InputPrimitive::Semicolon},
    {"Equal", Rndr::InputPrimitive::Plus},
    {"Comma", Rndr::InputPrimitive::Comma},
    {"Minus", Rndr::InputPrimitive::Minus},
    {"Period", Rndr::InputPrimitive::Period},
    {"Slash", Rndr::InputPrimitive::Slash},
    {"Backquote", Rndr::InputPrimitive::Tilde},
    {"BracketLeft", Rndr::InputPrimitive::OpenBracket},
    {"BracketRight", Rndr::InputPrimitive::CloseBracket},
    {"Backslash", Rndr::InputPrimitive::Backslash},
    {"Quote", Rndr::InputPrimitive::Apostrophe},
};

Rndr::InputPrimitive Offset(Rndr::InputPrimitive first, Rndr::u32 offset)
{
    return static_cast<Rndr::InputPrimitive>(static_cast<Rndr::u32>(first) + offset);
}

/** @return What a KeyboardEvent.code names, the physical key, or InputPrimitive::Invalid. */
Rndr::InputPrimitive TranslateCode(const char* code)
{
    const size_t length = std::strlen(code);
    if (length == 4 && std::strncmp(code, "Key", 3) == 0 && code[3] >= 'A' && code[3] <= 'Z')
    {
        return Offset(Rndr::InputPrimitive::A, static_cast<Rndr::u32>(code[3] - 'A'));
    }
    if (length == 6 && std::strncmp(code, "Digit", 5) == 0 && code[5] >= '0' && code[5] <= '9')
    {
        return Offset(Rndr::InputPrimitive::Digit_0, static_cast<Rndr::u32>(code[5] - '0'));
    }
    if (length == 7 && std::strncmp(code, "Numpad", 6) == 0 && code[6] >= '0' && code[6] <= '9')
    {
        return Offset(Rndr::InputPrimitive::Numpad_0, static_cast<Rndr::u32>(code[6] - '0'));
    }
    if (length >= 2 && length <= 3 && code[0] == 'F' && code[1] >= '0' && code[1] <= '9')
    {
        const int number = std::atoi(code + 1);
        if (number >= 1 && number <= 24)
        {
            return Offset(Rndr::InputPrimitive::F1, static_cast<Rndr::u32>(number - 1));
        }
    }
    for (const NamedKey& key : k_named_keys)
    {
        if (std::strcmp(code, key.code) == 0)
        {
            return key.primitive;
        }
    }
    return Rndr::InputPrimitive::Invalid;
}

/** @return What a KeyboardEvent.key types, or 0: the name of a key that types nothing is not one code point long. */
Rndr::uchar32 TranslateKey(const char* key)
{
    if (std::strcmp(key, "Backspace") == 0)
    {
        return '\b';
    }
    if (std::strcmp(key, "Tab") == 0)
    {
        return '\t';
    }
    if (std::strcmp(key, "Enter") == 0)
    {
        return '\r';
    }
    const Rndr::u8 first = static_cast<Rndr::u8>(key[0]);
    const size_t length = std::strlen(key);
    const size_t expected = first < 0x80 ? 1 : first >= 0xF0 ? 4 : first >= 0xE0 ? 3 : first >= 0xC0 ? 2 : 0;
    if (expected == 0 || length != expected)
    {
        return 0;
    }
    if (length == 1)
    {
        return first >= 0x20 ? first : 0;
    }
    Rndr::uchar32 character = first & (0xFF >> (length + 1));
    for (size_t i = 1; i < length; ++i)
    {
        character = (character << 6) | (static_cast<Rndr::u8>(key[i]) & 0x3F);
    }
    return character;
}

Rndr::InputPrimitive TranslateMouseButton(unsigned short button)
{
    switch (button)
    {
        case 0:
            return Rndr::InputPrimitive::Mouse_LeftButton;
        case 1:
            return Rndr::InputPrimitive::Mouse_MiddleButton;
        case 2:
            return Rndr::InputPrimitive::Mouse_RightButton;
        case 3:
            return Rndr::InputPrimitive::Mouse_XButton1;
        case 4:
            return Rndr::InputPrimitive::Mouse_XButton2;
        default:
            return Rndr::InputPrimitive::Invalid;
    }
}

bool OnKeyDown(int, const EmscriptenKeyboardEvent* event, void* application)
{
    return static_cast<Rndr::WebApplication*>(application)->OnDomKey(*event, true);
}

bool OnKeyUp(int, const EmscriptenKeyboardEvent* event, void* application)
{
    return static_cast<Rndr::WebApplication*>(application)->OnDomKey(*event, false);
}

bool OnMouseDown(int, const EmscriptenMouseEvent* event, void* application)
{
    return static_cast<Rndr::WebApplication*>(application)->OnDomMouseButton(*event, true);
}

bool OnMouseUp(int, const EmscriptenMouseEvent* event, void* application)
{
    return static_cast<Rndr::WebApplication*>(application)->OnDomMouseButton(*event, false);
}

bool OnDoubleClick(int, const EmscriptenMouseEvent* event, void* application)
{
    return static_cast<Rndr::WebApplication*>(application)->OnDomDoubleClick(*event);
}

bool OnMouseMove(int, const EmscriptenMouseEvent* event, void* application)
{
    return static_cast<Rndr::WebApplication*>(application)->OnDomMouseMove(*event);
}

bool OnWheel(int, const EmscriptenWheelEvent* event, void* application)
{
    return static_cast<Rndr::WebApplication*>(application)->OnDomWheel(*event);
}

bool OnMouseEnter(int, const EmscriptenMouseEvent*, void* application)
{
    static_cast<Rndr::WebApplication*>(application)->OnDomMouseOverWindow(true);
    return false;
}

bool OnMouseLeave(int, const EmscriptenMouseEvent*, void* application)
{
    static_cast<Rndr::WebApplication*>(application)->OnDomMouseOverWindow(false);
    return false;
}

bool OnFocus(int, const EmscriptenFocusEvent*, void* application)
{
    static_cast<Rndr::WebApplication*>(application)->OnDomFocus(true);
    return false;
}

bool OnBlur(int, const EmscriptenFocusEvent*, void* application)
{
    static_cast<Rndr::WebApplication*>(application)->OnDomFocus(false);
    return false;
}

bool OnPointerLockChange(int, const EmscriptenPointerlockChangeEvent* event, void* application)
{
    static_cast<Rndr::WebApplication*>(application)->OnDomPointerLockChange(event->isActive);
    return false;
}

bool OnPointerLockError(int, const void*, void* application)
{
    static_cast<Rndr::WebApplication*>(application)->OnDomPointerLockError();
    return false;
}

/** @return A value of window.screen in device pixels, the unit of a window's size. */
Rndr::i32 GetScreenDevicePixels(int which)
{
    return static_cast<Rndr::i32>(RndrGetScreenValue(which) * emscripten_get_device_pixel_ratio() + 0.5);
}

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

Rndr::WebApplication::WebApplication(SystemMessageHandler* message_handler) : PlatformApplication(message_handler)
{
    g_web_application = this;
    // On the window, not the canvas, so keys work without clicking the canvas first and a mouse button let go outside it is seen.
    const char* window = EMSCRIPTEN_EVENT_TARGET_WINDOW;
    emscripten_set_keydown_callback(window, this, false, &OnKeyDown);
    emscripten_set_keyup_callback(window, this, false, &OnKeyUp);
    emscripten_set_mouseup_callback(window, this, false, &OnMouseUp);
    emscripten_set_focus_callback(window, this, false, &OnFocus);
    emscripten_set_blur_callback(window, this, false, &OnBlur);
    emscripten_set_pointerlockchange_callback(EMSCRIPTEN_EVENT_TARGET_DOCUMENT, this, false, &OnPointerLockChange);
    emscripten_set_pointerlockerror_callback(EMSCRIPTEN_EVENT_TARGET_DOCUMENT, this, false, &OnPointerLockError);
}

Rndr::WebApplication::~WebApplication()
{
    g_web_application = nullptr;
    emscripten_html5_remove_all_event_listeners();
}

Rndr::WebApplication* Rndr::WebApplication::Get()
{
    return g_web_application;
}

void Rndr::WebApplication::AttachWindow(const char* selector)
{
    emscripten_set_mousedown_callback(selector, this, false, &OnMouseDown);
    emscripten_set_dblclick_callback(selector, this, false, &OnDoubleClick);
    emscripten_set_mousemove_callback(selector, this, false, &OnMouseMove);
    emscripten_set_wheel_callback(selector, this, false, &OnWheel);
    emscripten_set_mouseenter_callback(selector, this, false, &OnMouseEnter);
    emscripten_set_mouseleave_callback(selector, this, false, &OnMouseLeave);
    RndrSetContextMenuBlocked(selector, true);
}

void Rndr::WebApplication::DetachWindow(const char* selector)
{
    emscripten_set_mousedown_callback(selector, nullptr, false, nullptr);
    emscripten_set_dblclick_callback(selector, nullptr, false, nullptr);
    emscripten_set_mousemove_callback(selector, nullptr, false, nullptr);
    emscripten_set_wheel_callback(selector, nullptr, false, nullptr);
    emscripten_set_mouseenter_callback(selector, nullptr, false, nullptr);
    emscripten_set_mouseleave_callback(selector, nullptr, false, nullptr);
    RndrSetContextMenuBlocked(selector, false);
    m_is_mouse_over_window = false;
}

void Rndr::WebApplication::ProcessSystemEvents(u32 timeout_ms)
{
    (void)timeout_ms;
    for (const Opal::ScopePtr<GenericWindow>& window : m_generic_windows)
    {
        static_cast<WebWindow*>(window.Get())->Refresh(*m_message_handler);
    }
    if (m_generic_windows.IsEmpty())
    {
        m_events.Clear();
        return;
    }
    const GenericWindow& window = **m_generic_windows[0];
    for (u64 i = 0; i < m_events.GetSize(); ++i)
    {
        Dispatch(*m_events[i], window);
    }
    m_events.Clear();
    UpdatePointerLock(window);
}

void Rndr::WebApplication::UpdatePointerLock(const GenericWindow& window)
{
    const bool wants_lock = window.GetCursorPositionMode() == CursorPositionMode::ResetToCenter;
    if (wants_lock && !m_is_pointer_locked && !m_is_pointer_lock_requested)
    {
        const char* selector = reinterpret_cast<const char*>(window.GetNativeHandle());
        const EMSCRIPTEN_RESULT result = emscripten_request_pointerlock(selector, true);
        if (result != EMSCRIPTEN_RESULT_SUCCESS && result != EMSCRIPTEN_RESULT_DEFERRED)
        {
            RNDR_LOG_ERROR("The browser cannot lock the pointer, so ResetToCenter leaves the cursor free: error {}", result);
        }
        // Asked once, not every frame. A request that fails stays asked, so the error is reported once.
        m_is_pointer_lock_requested = true;
    }
    else if (!wants_lock && (m_is_pointer_locked || m_is_pointer_lock_requested))
    {
        // Also drops a request still waiting for a click.
        emscripten_exit_pointerlock();
        m_is_pointer_lock_requested = false;
        m_is_pointer_lock_refused = false;
    }
}

void Rndr::WebApplication::Dispatch(const Event& event, const GenericWindow& window)
{
    switch (event.kind)
    {
        case EventKind::ButtonDown:
            UpdateModifiers(event.primitive, true);
            m_message_handler->OnButtonDown(window, event.primitive, event.is_repeated);
            break;
        case EventKind::ButtonUp:
            UpdateModifiers(event.primitive, false);
            m_message_handler->OnButtonUp(window, event.primitive, event.is_repeated);
            break;
        case EventKind::Character:
            m_message_handler->OnCharacter(window, event.character, event.is_repeated);
            break;
        case EventKind::MouseDown:
            m_message_handler->OnMouseButtonDown(window, event.primitive, event.position);
            break;
        case EventKind::MouseUp:
            m_message_handler->OnMouseButtonUp(window, event.primitive, event.position);
            break;
        case EventKind::DoubleClick:
            m_message_handler->OnMouseDoubleClick(window, event.primitive, event.position);
            break;
        case EventKind::MouseMove:
            m_message_handler->OnMouseMove(window, event.delta_x, event.delta_y, event.position);
            break;
        case EventKind::Wheel:
            m_message_handler->OnMouseWheel(window, event.delta_x, event.position);
            break;
    }
}

void Rndr::WebApplication::UpdateModifiers(InputPrimitive primitive, bool is_down)
{
    switch (primitive)
    {
        case InputPrimitive::LeftShift:
            m_modifier_keys.is_left_shift_down = is_down;
            break;
        case InputPrimitive::RightShift:
            m_modifier_keys.is_right_shift_down = is_down;
            break;
        case InputPrimitive::LeftCtrl:
            m_modifier_keys.is_left_control_down = is_down;
            break;
        case InputPrimitive::RightCtrl:
            m_modifier_keys.is_right_control_down = is_down;
            break;
        case InputPrimitive::LeftAlt:
            m_modifier_keys.is_left_alt_down = is_down;
            break;
        case InputPrimitive::RightAlt:
            m_modifier_keys.is_right_alt_down = is_down;
            break;
        case InputPrimitive::LeftLogo:
            m_modifier_keys.is_left_command_down = is_down;
            break;
        case InputPrimitive::RightLogo:
            m_modifier_keys.is_right_command_down = is_down;
            break;
        default:
            break;
    }
}

Rndr::Vector2i Rndr::WebApplication::ToClientPosition(const EmscriptenMouseEvent& event) const
{
    // A locked pointer stays where it was locked, and ResetToCenter reports the center, as the desktop warps the cursor there.
    if (m_is_pointer_locked && !m_generic_windows.IsEmpty())
    {
        return (*m_generic_windows[0])->GetSize() / 2;
    }
    const f64 device_pixel_ratio = emscripten_get_device_pixel_ratio();
    return Vector2i(static_cast<i32>(event.targetX * device_pixel_ratio), static_cast<i32>(event.targetY * device_pixel_ratio));
}

bool Rndr::WebApplication::OnDomKey(const EmscriptenKeyboardEvent& event, bool is_down)
{
    const InputPrimitive primitive = TranslateCode(event.code);
    if (primitive != InputPrimitive::Invalid)
    {
        Event queued;
        queued.kind = is_down ? EventKind::ButtonDown : EventKind::ButtonUp;
        queued.primitive = primitive;
        queued.is_repeated = event.repeat;
        if (m_events.PushBack(queued) != Opal::ErrorCode::Success)
        {
            return false;
        }
        m_is_key_down[static_cast<u32>(primitive) & 0xFF] = is_down;
    }
    // Control and Alt together are how Windows reports AltGr, which types.
    const bool is_shortcut = (event.ctrlKey && !event.altKey) || event.metaKey;
    if (is_down && !is_shortcut)
    {
        const uchar32 character = TranslateKey(event.key);
        if (character != 0)
        {
            Event queued;
            queued.kind = EventKind::Character;
            queued.character = character;
            queued.is_repeated = event.repeat;
            if (m_events.PushBack(queued) != Opal::ErrorCode::Success)
            {
                return false;
            }
        }
    }
    // What is left to the browser: its shortcuts, and keys like F5 and F12 that reload or inspect the page.
    const bool is_function_key = primitive >= InputPrimitive::F1 && primitive <= InputPrimitive::F24;
    return primitive != InputPrimitive::Invalid && !is_shortcut && !is_function_key;
}

bool Rndr::WebApplication::OnDomMouseButton(const EmscriptenMouseEvent& event, bool is_down)
{
    const InputPrimitive primitive = TranslateMouseButton(event.button);
    if (primitive == InputPrimitive::Invalid)
    {
        return false;
    }
    if (is_down && m_is_pointer_lock_refused)
    {
        // This click lets the page ask again, from the next frame, while the click still counts as the user's.
        m_is_pointer_lock_refused = false;
        m_is_pointer_lock_requested = false;
    }
    Event queued;
    queued.kind = is_down ? EventKind::MouseDown : EventKind::MouseUp;
    queued.primitive = primitive;
    // A button let go reaches the window's listener, whose coordinates are not the canvas's.
    if (is_down)
    {
        m_cursor_position = ToClientPosition(event);
    }
    queued.position = m_cursor_position;
    if (m_events.PushBack(queued) != Opal::ErrorCode::Success)
    {
        return false;
    }
    return true;
}

bool Rndr::WebApplication::OnDomDoubleClick(const EmscriptenMouseEvent& event)
{
    Event queued;
    queued.kind = EventKind::DoubleClick;
    queued.primitive = TranslateMouseButton(event.button);
    queued.position = ToClientPosition(event);
    if (m_events.PushBack(queued) != Opal::ErrorCode::Success)
    {
        return false;
    }
    return true;
}

bool Rndr::WebApplication::OnDomMouseMove(const EmscriptenMouseEvent& event)
{
    const f64 device_pixel_ratio = emscripten_get_device_pixel_ratio();
    m_cursor_position = ToClientPosition(event);
    Event queued;
    queued.kind = EventKind::MouseMove;
    queued.position = m_cursor_position;
    queued.delta_x = static_cast<f32>(event.movementX * device_pixel_ratio);
    queued.delta_y = static_cast<f32>(event.movementY * device_pixel_ratio);
    if (m_events.PushBack(queued) != Opal::ErrorCode::Success)
    {
        return false;
    }
    return true;
}

bool Rndr::WebApplication::OnDomWheel(const EmscriptenWheelEvent& event)
{
    f32 notches = static_cast<f32>(event.deltaY);
    if (event.deltaMode == DOM_DELTA_PIXEL)
    {
        notches /= k_pixels_per_wheel_notch;
    }
    else if (event.deltaMode == DOM_DELTA_LINE)
    {
        notches /= k_lines_per_wheel_notch;
    }
    Event queued;
    queued.kind = EventKind::Wheel;
    queued.position = ToClientPosition(event.mouse);
    // The DOM counts down the page as positive, and SystemMessageHandler counts away from the user.
    queued.delta_x = -notches;
    if (m_events.PushBack(queued) != Opal::ErrorCode::Success)
    {
        return false;
    }
    return true;
}

void Rndr::WebApplication::OnDomMouseOverWindow(bool is_over)
{
    m_is_mouse_over_window = is_over;
}

void Rndr::WebApplication::OnDomFocus(bool has_focus)
{
    m_has_focus = has_focus;
    if (has_focus)
    {
        return;
    }
    for (u32 i = 0; i < 256; ++i)
    {
        if (m_is_key_down[i])
        {
            m_is_key_down[i] = false;
            Event queued;
            queued.kind = EventKind::ButtonUp;
            queued.primitive = static_cast<InputPrimitive>(i);
            RNDR_LOG_IF_FAILED(m_events.PushBack(queued));
        }
    }
}

void Rndr::WebApplication::OnDomPointerLockChange(bool is_locked)
{
    m_is_pointer_locked = is_locked;
    // Unlocked by Escape or by the page losing the focus, a later frame asks again, and the request waits for a click.
    m_is_pointer_lock_requested = false;
    if (is_locked && !m_generic_windows.IsEmpty())
    {
        m_cursor_position = (*m_generic_windows[0])->GetSize() / 2;
    }
}

void Rndr::WebApplication::OnDomPointerLockError()
{
    RNDR_LOG_WARNING("The browser refused to lock the pointer, and the next click asks again");
    m_is_pointer_lock_refused = true;
}

void Rndr::WebApplication::ShowCursor(bool show)
{
    m_is_cursor_visible = show;
    for (const Opal::ScopePtr<GenericWindow>& window : m_generic_windows)
    {
        static_cast<WebWindow*>(window.Get())->ApplyCursor();
    }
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
    return m_cursor_position;
}

Rndr::ErrorCode Rndr::WebApplication::SetClipboardText(Opal::StringViewUtf8 text)
{
    OPAL_TRY_LET(const Opal::StringUtf8 terminated, text.ToString());
    if (RndrWriteClipboard(*terminated) == 0)
    {
        RNDR_LOG_ERROR("The page has no clipboard, which takes a secure context such as https or localhost");
        return ErrorCode::FeatureNotSupported;
    }
    return ErrorCode::Success;
}

Opal::Expected<Opal::StringUtf8, Rndr::ErrorCode> Rndr::WebApplication::GetClipboardText()
{
    return Opal::Expected<Opal::StringUtf8, ErrorCode>(ErrorCode::FeatureNotSupported);
}

Opal::DynamicArray<Rndr::MonitorInfo> Rndr::WebApplication::GetMonitors() const
{
    Opal::DynamicArray<MonitorInfo> monitors;
    RNDR_LOG_IF_FAILED(monitors.PushBack(GetPrimaryMonitor()));
    return monitors;
}

Rndr::MonitorInfo Rndr::WebApplication::GetPrimaryMonitor() const
{
    MonitorInfo monitor;
    monitor.name = "Browser";
    monitor.size = Vector2i(GetScreenDevicePixels(0), GetScreenDevicePixels(1));
    monitor.work_area_position = Vector2i(GetScreenDevicePixels(2), GetScreenDevicePixels(3));
    monitor.work_area_size = Vector2i(GetScreenDevicePixels(4), GetScreenDevicePixels(5));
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
