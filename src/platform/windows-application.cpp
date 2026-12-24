#include "rndr/platform/windows-application.hpp"

#include <Windowsx.h>
#include <cmath>

#include "glad/glad_wgl.h"

#include "opal/container/in-place-array.h"
#include "opal/math-base.h"

#include <ShellScalingApi.h>
#include <sapi.h>

#include "rndr/application.hpp"
#include "rndr/log.hpp"
#include "rndr/monitor-info.hpp"
#include "rndr/platform/windows-window.hpp"
#include "rndr/system-message-handler.hpp"
#include "rndr/time.hpp"

Rndr::WindowsApplication* g_windows_app = nullptr;

Rndr::WindowsApplication::WindowsApplication(SystemMessageHandler* message_handler)
    : PlatformApplication(message_handler)
{
    g_windows_app = this;
    // Helps to get physical pixel size of monitor and not the scaled version.
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

    for (u8 gamepad_index = 0; gamepad_index < k_max_gamepads; ++gamepad_index)
    {
        m_gamepads[gamepad_index].Initialize(gamepad_index, message_handler);
    }
    m_last_gamepad_poll_timestamp = GetTimestamp();
}

Rndr::WindowsApplication::~WindowsApplication()
{
    if (m_voice != nullptr)
    {
        m_voice->Release();
        m_voice = nullptr;
    }
    if (m_com_initialized)
    {
        CoUninitialize();
    }
}

LRESULT RndrPrivate::WindowProc(HWND window_handle, UINT msg_code, WPARAM param_w, LPARAM param_l)
{
    return g_windows_app->ProcessMessage(window_handle, msg_code, param_w, param_l);
}

Rndr::i32 Rndr::WindowsApplication::ProcessMessage(HWND window_handle, UINT msg_code, WPARAM param_w, LPARAM param_l)
{
    Opal::Ref<GenericWindow> window = GetGenericWindowByNativeHandle(reinterpret_cast<NativeWindowHandle>(window_handle));
    if (window == nullptr)
    {
        return static_cast<i32>(DefWindowProc(window_handle, msg_code, param_w, param_l));
    }
    GenericWindow& window_checked = *window;
    switch (msg_code)
    {
        case WM_CLOSE:
        {
            m_message_handler->OnWindowClose(window_checked);
            return 0;
        }
        case WM_SIZE:
        {
            const i32 width = LOWORD(param_l);
            const i32 height = HIWORD(param_l);
            m_message_handler->OnWindowSizeChanged(window_checked, width, height);
            return 0;
        }
        case WM_ACTIVATE:
        {
            if (LOWORD(param_w) != WA_INACTIVE)
            {
                m_focused_window = &window_checked;
            }
            else
            {
                if (m_focused_window.GetPtr() == &window_checked)
                {
                    m_focused_window = nullptr;
                }
                m_message_handler->OnWindowFocusLost(window_checked);
            }
            return 0;
        }
        case WM_SYSKEYDOWN:
        case WM_KEYDOWN:
        {
            const i32 virtual_key = TranslateKey(static_cast<i32>(param_w), static_cast<i32>(param_l));
            InputPrimitive primitive = InputPrimitive::A;
            if (!GetInputPrimitive(primitive, virtual_key))
            {
                RNDR_LOG_ERROR("Virtual key {:#X} is not supported!", virtual_key);
                return 1;
            }
            const bool is_repeated = (param_l & 0x40000000) != 0;
            m_message_handler->OnButtonDown(window_checked, primitive, is_repeated);
            return 0;
        }
        case WM_SYSKEYUP:
        case WM_KEYUP:
        {
            const i32 virtual_key = TranslateKey(static_cast<i32>(param_w), static_cast<i32>(param_l));
            InputPrimitive primitive = InputPrimitive::A;
            if (!GetInputPrimitive(primitive, virtual_key))
            {
                RNDR_LOG_ERROR("Virtual key {:#X} is not supported!", virtual_key);
                return 1;
            }
            const bool is_repeated = (param_l & 0x40000000) == 0;
            m_message_handler->OnButtonUp(window_checked, primitive, is_repeated);
            return 0;
        }
        case WM_CHAR:
        {
            const char16 character = static_cast<char16>(param_w);
            Opal::EncodingUtf16LE<char16> encoding = Opal::EncodingUtf16LE<char16>();
            uchar32 utf32_char = 0;
            Opal::ArrayView<const char16> input_view{&character, &character + 1};
            RNDR_LOG_IF_FAILED(encoding.DecodeOne(input_view, utf32_char));
            const bool is_repeated = (param_l & 0x40000000) == 0;
            m_message_handler->OnCharacter(window_checked, utf32_char, is_repeated);
            return 0;
        }
        case WM_LBUTTONDOWN:
        case WM_LBUTTONDBLCLK:
        case WM_LBUTTONUP:
        case WM_RBUTTONDOWN:
        case WM_RBUTTONDBLCLK:
        case WM_RBUTTONUP:
        case WM_MBUTTONDOWN:
        case WM_MBUTTONDBLCLK:
        case WM_MBUTTONUP:
        case WM_XBUTTONDOWN:
        case WM_XBUTTONDBLCLK:
        case WM_XBUTTONUP:
        {
            // Mouse button messages report the cursor position in client-space coordinates.
            const Vector2i cursor_pos(GET_X_LPARAM(param_l), GET_Y_LPARAM(param_l));

            InputPrimitive primitive = InputPrimitive::A;
            bool mouse_up = false;
            bool double_click = false;
            switch (msg_code)
            {
                case WM_LBUTTONDOWN:
                {
                    primitive = InputPrimitive::Mouse_LeftButton;
                    break;
                }
                case WM_LBUTTONDBLCLK:
                {
                    primitive = InputPrimitive::Mouse_LeftButton;
                    double_click = true;
                    break;
                }
                case WM_LBUTTONUP:
                {
                    primitive = InputPrimitive::Mouse_LeftButton;
                    mouse_up = true;
                    break;
                }
                case WM_RBUTTONDOWN:
                {
                    primitive = InputPrimitive::Mouse_RightButton;
                    break;
                }
                case WM_RBUTTONDBLCLK:
                {
                    primitive = InputPrimitive::Mouse_RightButton;
                    double_click = true;
                    break;
                }
                case WM_RBUTTONUP:
                {
                    primitive = InputPrimitive::Mouse_RightButton;
                    mouse_up = true;
                    break;
                }
                case WM_MBUTTONDOWN:
                {
                    primitive = InputPrimitive::Mouse_MiddleButton;
                    break;
                }
                case WM_MBUTTONDBLCLK:
                {
                    primitive = InputPrimitive::Mouse_MiddleButton;
                    double_click = true;
                    break;
                }
                case WM_MBUTTONUP:
                {
                    primitive = InputPrimitive::Mouse_MiddleButton;
                    mouse_up = true;
                    break;
                }
                case WM_XBUTTONDOWN:
                {
                    primitive = (HIWORD(param_w) & XBUTTON1) != 0 ? InputPrimitive::Mouse_XButton1 : InputPrimitive::Mouse_XButton2;
                    break;
                }
                case WM_XBUTTONDBLCLK:
                {
                    primitive = (HIWORD(param_w) & XBUTTON1) != 0 ? InputPrimitive::Mouse_XButton1 : InputPrimitive::Mouse_XButton2;
                    double_click = true;
                    break;
                }
                case WM_XBUTTONUP:
                {
                    primitive = (HIWORD(param_w) & XBUTTON1) != 0 ? InputPrimitive::Mouse_XButton1 : InputPrimitive::Mouse_XButton2;
                    mouse_up = true;
                    break;
                }
                default:
                {
                    RNDR_ASSERT(false, "This should never be reached!");
                }
            }
            if (mouse_up)
            {
                m_message_handler->OnMouseButtonUp(window_checked, primitive, cursor_pos);
            }
            else if (double_click)
            {
                m_message_handler->OnMouseDoubleClick(window_checked, primitive, cursor_pos);
            }
            else
            {
                m_message_handler->OnMouseButtonDown(window_checked, primitive, cursor_pos);
            }
            return 0;
        }
        case WM_MOUSEWHEEL:
        {
            // Unlike the mouse button messages, WM_MOUSEWHEEL reports the cursor position in
            // screen-space coordinates, so convert it to client space for consistency.
            POINT cursor_pos_screen;
            cursor_pos_screen.x = GET_X_LPARAM(param_l);
            cursor_pos_screen.y = GET_Y_LPARAM(param_l);
            ScreenToClient(window_handle, &cursor_pos_screen);
            const Vector2i cursor_pos(cursor_pos_screen.x, cursor_pos_screen.y);

            const i16 wheel_delta = GET_WHEEL_DELTA_WPARAM(param_w);
            constexpr f32 k_rotation_constant = 1 / 120.0f;
            m_message_handler->OnMouseWheel(window_checked, static_cast<f32>(wheel_delta) * k_rotation_constant, cursor_pos);
            return 0;
        }
        case WM_SETCURSOR:
        {
            // Only take over cursor management for the client area, where the window's own shape
            // applies. The window class is registered without a class cursor, so without this the
            // cursor would keep whatever shape it last had (e.g. the sizing arrow after hovering a
            // resize border). For non-client areas (borders, title bar, etc.) defer to the default
            // handler so the OS still shows the appropriate sizing/arrow cursors.
            if (LOWORD(param_l) == HTCLIENT)
            {
                ::SetCursor(GetSystemCursor(window_checked.GetCursorShape()));
                return TRUE;
            }
            return static_cast<i32>(DefWindowProc(window_handle, msg_code, param_w, param_l));
        }
        case WM_DISPLAYCHANGE:
        {
            m_message_handler->OnMonitorChange();
            return 0;
        }
        case WM_DPICHANGED:
        {
            const f32 new_dpi_scale = static_cast<f32>(HIWORD(param_w)) / 96.0f;
            window_checked.SetDpiScale(new_dpi_scale);
            window_checked.on_dpi_change.Execute(new_dpi_scale);
            m_message_handler->OnWindowDpiChanged(window_checked, new_dpi_scale);
            // Take the rect Windows suggests, which keeps the window the same size in logical
            // units on the new monitor. The resize arrives as WM_SIZE, after the handlers above
            // have the new scale.
            // NOLINTNEXTLINE
            const RECT* suggested = reinterpret_cast<const RECT*>(param_l);
            SetWindowPos(window_handle, nullptr, suggested->left, suggested->top, suggested->right - suggested->left,
                         suggested->bottom - suggested->top, SWP_NOZORDER | SWP_NOACTIVATE);
            return 0;
        }
        case WM_INPUT:
        {
            UINT struct_size = sizeof(RAWINPUT);
            Opal::InPlaceArray<uint8_t, sizeof(RAWINPUT)> data_buffer;

            // NOLINTNEXTLINE
            GetRawInputData(reinterpret_cast<HRAWINPUT>(param_l), RID_INPUT, data_buffer.GetData(), &struct_size, sizeof(RAWINPUTHEADER));

            RAWINPUT* raw_data = reinterpret_cast<RAWINPUT*>(data_buffer.GetData());

            if (raw_data->header.dwType == RIM_TYPEMOUSE)
            {
                [[maybe_unused]] const bool is_absolute_input = (raw_data->data.mouse.usFlags & MOUSE_MOVE_ABSOLUTE) == MOUSE_MOVE_ABSOLUTE;
                RNDR_ASSERT(!is_absolute_input, "This is coming from a tablet or a virtual desktop which is not supported!");

                // Raw input only carries relative motion, so query the current cursor position and
                // convert it from screen space to the window's client space.
                POINT cursor_pos_screen;
                GetCursorPos(&cursor_pos_screen);
                ScreenToClient(window_handle, &cursor_pos_screen);
                const Vector2i cursor_pos(cursor_pos_screen.x, cursor_pos_screen.y);

                m_message_handler->OnMouseMove(window_checked, static_cast<float>(raw_data->data.mouse.lLastX),
                                               static_cast<float>(raw_data->data.mouse.lLastY), cursor_pos);
            }
            return 0;
        }
    }
    return static_cast<i32>(DefWindowProc(window_handle, msg_code, param_w, param_l));
}

void Rndr::WindowsApplication::ProcessSystemEvents(u32 timeout_ms)
{
    if (timeout_ms != 0)
    {
        const DWORD wait_timeout = (timeout_ms == Application::k_infinite_timeout) ? INFINITE : static_cast<DWORD>(timeout_ms);
        // Block until the message queue has something to process or the timeout expires. Arguments:
        //   nCount=0, pHandles=nullptr  -- no kernel objects to wait on, we only care about the message queue.
        //   dwMilliseconds=wait_timeout -- INFINITE waits forever, otherwise wake up after this many ms.
        //   dwWakeMask=QS_ALLINPUT      -- wake on any input message (keyboard, mouse, paint, timers, posted msgs, etc.).
        //   dwFlags=MWMO_INPUTAVAILABLE -- also return immediately if a matching message is already queued but
        //                                  has not been seen by GetMessage/PeekMessage yet, avoiding a spurious wait.
        MsgWaitForMultipleObjectsEx(0, nullptr, wait_timeout, QS_ALLINPUT, MWMO_INPUTAVAILABLE);
    }

    // Drain the whole thread queue, not only the messages of our own windows. The wait above returns while any
    // message is queued, so one addressed to the thread itself or to a window some other code created on this thread
    // would otherwise stay there and turn every wait into a spin. DispatchMessage routes each to its window procedure.
    MSG msg;
    while (PeekMessage(&msg, nullptr, 0, 0, PM_REMOVE))
    {
        TranslateMessage(&msg);
        DispatchMessage(&msg);
    }

    if (m_focused_window.IsValid() && m_focused_window->GetCursorPositionMode() == CursorPositionMode::ResetToCenter)
    {
        RECT window_rect;
        GetWindowRect(reinterpret_cast<HWND>(m_focused_window->GetNativeHandle()), &window_rect);
        const int width = window_rect.right - window_rect.left;
        const int height = window_rect.bottom - window_rect.top;
        const int mid_x = window_rect.left + (width / 2);
        const int mid_y = window_rect.top + (height / 2);
        ::SetCursorPos(mid_x, mid_y);
    }

    PollGamepads();
}

Rndr::ErrorCode Rndr::WindowsApplication::SetKeepScreenOn(bool keep_on)
{
    // ES_CONTINUOUS makes the state stick until the next call; alone it clears the display request.
    const EXECUTION_STATE state = keep_on ? (ES_CONTINUOUS | ES_DISPLAY_REQUIRED | ES_SYSTEM_REQUIRED) : ES_CONTINUOUS;
    if (SetThreadExecutionState(state) == 0)
    {
        RNDR_LOG_ERROR("SetThreadExecutionState failed to {} the display on", keep_on ? "keep" : "stop keeping");
        return ErrorCode::PlatformError;
    }
    PlatformApplication::SetKeepScreenOn(keep_on);
    return ErrorCode::Success;
}

Rndr::ErrorCode Rndr::WindowsApplication::Speak(const Opal::StringUtf8& text, const Opal::StringUtf8& language)
{
    (void)language;
    Opal::StringWide wide_text;
    if (Opal::Transcode(text, wide_text) != Opal::ErrorCode::Success)
    {
        RNDR_LOG_ERROR("Text to speak is not valid UTF-8");
        return ErrorCode::InvalidArgument;
    }
    if (!m_voice_attempted)
    {
        m_voice_attempted = true;
        // S_FALSE means COM was already initialized on this thread, and still counts a call to undo. A thread that
        // someone else made multithreaded answers RPC_E_CHANGED_MODE; SAPI works there too, and that is not ours to undo.
        const HRESULT com_result = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        if (SUCCEEDED(com_result))
        {
            m_com_initialized = true;
        }
        else if (com_result != RPC_E_CHANGED_MODE)
        {
            RNDR_LOG_ERROR("CoInitializeEx failed with {:#x}, so there is no voice to speak with", static_cast<u32>(com_result));
            return ErrorCode::PlatformError;
        }
        const HRESULT voice_result =
            CoCreateInstance(__uuidof(SpVoice), nullptr, CLSCTX_ALL, __uuidof(ISpVoice), reinterpret_cast<void**>(&m_voice));
        if (FAILED(voice_result))
        {
            RNDR_LOG_WARNING("No SAPI voice could be made ({:#x}), so Speak says nothing", static_cast<u32>(voice_result));
            m_voice = nullptr;
        }
        else if (m_speech_rate_step != 0)
        {
            (void)m_voice->SetRate(m_speech_rate_step);
        }
    }
    if (m_voice == nullptr)
    {
        return ErrorCode::FeatureNotSupported;
    }
    const HRESULT result = m_voice->Speak(wide_text.GetData(), SPF_ASYNC | SPF_PURGEBEFORESPEAK | SPF_IS_NOT_XML, nullptr);
    if (FAILED(result))
    {
        RNDR_LOG_ERROR("ISpVoice::Speak failed with {:#x}", static_cast<u32>(result));
        return ErrorCode::PlatformError;
    }
    return ErrorCode::Success;
}

Rndr::ErrorCode Rndr::WindowsApplication::StopSpeaking()
{
    if (m_voice == nullptr)
    {
        return m_voice_attempted ? ErrorCode::FeatureNotSupported : ErrorCode::Success;
    }
    // Speaking nothing with the purge flag cuts off what is queued and what is being said.
    const HRESULT result = m_voice->Speak(nullptr, SPF_ASYNC | SPF_PURGEBEFORESPEAK, nullptr);
    if (FAILED(result))
    {
        RNDR_LOG_ERROR("ISpVoice::Speak failed to stop the voice with {:#x}", static_cast<u32>(result));
        return ErrorCode::PlatformError;
    }
    return ErrorCode::Success;
}

Rndr::ErrorCode Rndr::WindowsApplication::SetSpeechRate(f32 rate)
{
    // SAPI's step 10 is three times the normal speed and -10 a third of it.
    const f32 step = 10.0f * std::log(Opal::Clamp(rate, 0.25f, 4.0f)) / std::log(3.0f);
    m_speech_rate_step = static_cast<i32>(std::round(Opal::Clamp(step, -10.0f, 10.0f)));
    if (m_voice == nullptr)
    {
        return m_voice_attempted ? ErrorCode::FeatureNotSupported : ErrorCode::Success;
    }
    const HRESULT result = m_voice->SetRate(m_speech_rate_step);
    if (FAILED(result))
    {
        RNDR_LOG_ERROR("ISpVoice::SetRate failed with {:#x}", static_cast<u32>(result));
        return ErrorCode::PlatformError;
    }
    return ErrorCode::Success;
}

void Rndr::WindowsApplication::PollGamepads()
{
    const Timestamp now = GetTimestamp();
    const auto delta_seconds = static_cast<f32>(GetDuration(m_last_gamepad_poll_timestamp, now));
    m_last_gamepad_poll_timestamp = now;

    for (WindowsGamepad& gamepad : m_gamepads)
    {
        gamepad.Tick(delta_seconds);
    }
}

bool Rndr::WindowsApplication::IsGamepadConnected(u8 gamepad_index) const
{
    if (gamepad_index >= k_max_gamepads)
    {
        return false;
    }
    return m_gamepads[gamepad_index].IsConnected();
}

void Rndr::WindowsApplication::ShowCursor(bool show)
{
    ::ShowCursor(show ? TRUE : FALSE);
}

bool Rndr::WindowsApplication::IsCursorVisible() const
{
    CURSORINFO cursor_info;
    GetCursorInfo(&cursor_info);
    return (cursor_info.flags & CURSOR_SHOWING) != 0u;
}

void Rndr::WindowsApplication::SetCursorPosition(const Vector2i& pos)
{
    SetCursorPos(pos.x, pos.y);
}

Rndr::Vector2i Rndr::WindowsApplication::GetCursorPosition() const
{
    POINT cursor_pos;
    GetCursorPos(&cursor_pos);
    return {cursor_pos.x, cursor_pos.y};
}

namespace
{
/**
 * Only one process has the clipboard open at a time, and others open it on their own after every change -
 * clipboard history, remote desktop, WSLg mirroring it into Linux - so a first attempt that fails is worth
 * a few more before giving up.
 */
bool OpenClipboardRetrying()
{
    constexpr int k_attempts = 10;
    constexpr DWORD k_wait_between_ms = 10;
    for (int attempt = 0; attempt < k_attempts; ++attempt)
    {
        if (::OpenClipboard(nullptr) != 0)
        {
            return true;
        }
        ::Sleep(k_wait_between_ms);
    }
    RNDR_LOG_ERROR("OpenClipboard failed for {} ms, another application is holding the clipboard open",
                   k_attempts * k_wait_between_ms);
    return false;
}
}  // namespace

Rndr::ErrorCode Rndr::WindowsApplication::SetClipboardText(Opal::StringViewUtf8 text)
{
    Opal::StringWide wide_text;
    if (Opal::Transcode(text, wide_text) != Opal::ErrorCode::Success)
    {
        RNDR_LOG_ERROR("Clipboard text is not valid UTF-8");
        return ErrorCode::InvalidArgument;
    }

    // Opened without an owner window, the way Dear ImGui's default Win32 clipboard does it: nothing here
    // renders the text late, and that is all an owner window is for.
    if (!OpenClipboardRetrying())
    {
        return ErrorCode::PlatformError;
    }
    ::EmptyClipboard();

    // The clipboard takes ownership of the memory on success, and wants the null terminator in it.
    const size_t byte_count = (wide_text.GetSize() + 1) * sizeof(wchar_t);
    HGLOBAL memory = ::GlobalAlloc(GMEM_MOVEABLE, byte_count);
    if (memory == nullptr)
    {
        ::CloseClipboard();
        RNDR_LOG_ERROR("GlobalAlloc failed for {} bytes of clipboard text", byte_count);
        return ErrorCode::OutOfMemory;
    }
    void* destination = ::GlobalLock(memory);
    memcpy(destination, wide_text.GetData(), byte_count);
    ::GlobalUnlock(memory);
    if (::SetClipboardData(CF_UNICODETEXT, memory) == nullptr)
    {
        ::GlobalFree(memory);
        ::CloseClipboard();
        RNDR_LOG_ERROR("SetClipboardData failed");
        return ErrorCode::PlatformError;
    }
    ::CloseClipboard();
    return ErrorCode::Success;
}

Opal::Expected<Opal::StringUtf8, Rndr::ErrorCode> Rndr::WindowsApplication::GetClipboardText()
{
    using Result = Opal::Expected<Opal::StringUtf8, ErrorCode>;
    if (::IsClipboardFormatAvailable(CF_UNICODETEXT) == 0)
    {
        return Result(Opal::StringUtf8());
    }
    if (!OpenClipboardRetrying())
    {
        return Result(ErrorCode::PlatformError);
    }
    HANDLE memory = ::GetClipboardData(CF_UNICODETEXT);
    const auto* source = memory != nullptr ? static_cast<const wchar_t*>(::GlobalLock(memory)) : nullptr;
    if (source == nullptr)
    {
        // Emptied between the format check and the open.
        ::CloseClipboard();
        return Result(Opal::StringUtf8());
    }
    const Opal::StringViewWide wide_text(source);
    ::GlobalUnlock(memory);
    ::CloseClipboard();

    Opal::StringUtf8 text;
    if (Opal::Transcode(wide_text, text) != Opal::ErrorCode::Success)
    {
        RNDR_LOG_ERROR("The clipboard holds text that is not valid UTF-16");
        return Result(ErrorCode::CorruptData);
    }
    return Result(std::move(text));
}

Rndr::i32 Rndr::WindowsApplication::TranslateKey(i32 win_key, i32 desc)
{
    switch (win_key)
    {
        case VK_MENU:
            return ((desc & 0x01000000) != 0) ? VK_LMENU : VK_RMENU;
        case VK_CONTROL:
            return ((desc & 0x01000000) != 0) ? VK_LCONTROL : VK_RCONTROL;
        case VK_SHIFT:
            return MapVirtualKey((desc & 0x00FF0000) >> 16, MAPVK_VSC_TO_VK_EX);
        default:
            return win_key;
    }
}

namespace
{

/**
 * Uses the CCD API (QueryDisplayConfig + DisplayConfigGetDeviceInfo) to get the friendly monitor
 * name (e.g., "DELL U2720Q") for a given GDI device name (e.g., "\\\\.\\DISPLAY1").
 */
Opal::StringUtf8 GetMonitorFriendlyName(const wchar_t* gdi_device_name)
{
    UINT32 path_count = 0;
    UINT32 mode_count = 0;
    if (::GetDisplayConfigBufferSizes(QDC_ONLY_ACTIVE_PATHS, &path_count, &mode_count) != ERROR_SUCCESS)
    {
        return Opal::StringUtf8();
    }

    Opal::DynamicArray<DISPLAYCONFIG_PATH_INFO> paths = Opal::DynamicArray<DISPLAYCONFIG_PATH_INFO>::Create(path_count).GetValue();
    Opal::DynamicArray<DISPLAYCONFIG_MODE_INFO> modes = Opal::DynamicArray<DISPLAYCONFIG_MODE_INFO>::Create(mode_count).GetValue();
    if (::QueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS, &path_count, paths.GetData(), &mode_count, modes.GetData(), nullptr) != ERROR_SUCCESS)
    {
        return Opal::StringUtf8();
    }

    for (UINT32 i = 0; i < path_count; i++)
    {
        DISPLAYCONFIG_SOURCE_DEVICE_NAME source_name = {};
        source_name.header.type = DISPLAYCONFIG_DEVICE_INFO_GET_SOURCE_NAME;
        source_name.header.size = sizeof(source_name);
        source_name.header.adapterId = paths[i]->sourceInfo.adapterId;
        source_name.header.id = paths[i]->sourceInfo.id;
        if (::DisplayConfigGetDeviceInfo(&source_name.header) != ERROR_SUCCESS)
        {
            continue;
        }

        if (wcscmp(source_name.viewGdiDeviceName, gdi_device_name) != 0)
        {
            continue;
        }

        DISPLAYCONFIG_TARGET_DEVICE_NAME target_name = {};
        target_name.header.type = DISPLAYCONFIG_DEVICE_INFO_GET_TARGET_NAME;
        target_name.header.size = sizeof(target_name);
        target_name.header.adapterId = paths[i]->targetInfo.adapterId;
        target_name.header.id = paths[i]->targetInfo.id;
        if (::DisplayConfigGetDeviceInfo(&target_name.header) != ERROR_SUCCESS)
        {
            continue;
        }

        if (target_name.flags.friendlyNameFromEdid)
        {
            Opal::StringUtf8 utf8_name;
            if (Opal::Transcode(Opal::StringViewWide(target_name.monitorFriendlyDeviceName), utf8_name) == Opal::ErrorCode::Success)
            {
                return utf8_name;
            }
        }
        break;
    }

    return Opal::StringUtf8();
}

Rndr::MonitorInfo MonitorInfoFromHMONITOR(HMONITOR hmonitor, Rndr::i32 index)
{
    MONITORINFOEX mi = {};
    mi.cbSize = sizeof(MONITORINFOEX);
    ::GetMonitorInfo(hmonitor, &mi);

    Rndr::MonitorInfo info;
    info.index = index;
    info.position = {mi.rcMonitor.left, mi.rcMonitor.top};
    info.size = {mi.rcMonitor.right - mi.rcMonitor.left, mi.rcMonitor.bottom - mi.rcMonitor.top};
    info.work_area_position = {mi.rcWork.left, mi.rcWork.top};
    info.work_area_size = {mi.rcWork.right - mi.rcWork.left, mi.rcWork.bottom - mi.rcWork.top};
    info.is_primary = (mi.dwFlags & MONITORINFOF_PRIMARY) != 0;

    UINT dpi_x = 96;
    UINT dpi_y = 96;
    ::GetDpiForMonitor(hmonitor, MDT_EFFECTIVE_DPI, &dpi_x, &dpi_y);
    info.dpi_scale = static_cast<Rndr::f32>(dpi_x) / 96.0f;

    DEVMODE dev_mode = {};
    dev_mode.dmSize = sizeof(DEVMODE);
    if (::EnumDisplaySettings(mi.szDevice, ENUM_CURRENT_SETTINGS, &dev_mode))
    {
        info.refresh_rate = static_cast<Rndr::i32>(dev_mode.dmDisplayFrequency);
    }

    info.name = GetMonitorFriendlyName(mi.szDevice);
    if (info.name.IsEmpty())
    {
        // Fallback to GDI device name if friendly name is unavailable.
        Opal::StringUtf8 utf8_name;
        if (Opal::Transcode(Opal::StringViewWide(mi.szDevice), utf8_name) == Opal::ErrorCode::Success)
        {
            info.name = std::move(utf8_name);
        }
    }

    return info;
}

struct EnumMonitorsData
{
    Opal::DynamicArray<Rndr::MonitorInfo>* monitors;
    Rndr::i32 current_index;
};

BOOL CALLBACK EnumMonitorsCallback(HMONITOR hmonitor, HDC, LPRECT, LPARAM user_data)
{
    auto* data = reinterpret_cast<EnumMonitorsData*>(user_data);
    RNDR_LOG_IF_FAILED(data->monitors->PushBack(MonitorInfoFromHMONITOR(hmonitor, data->current_index)));
    data->current_index++;
    return TRUE;
}

struct FindMonitorData
{
    HMONITOR target;
    Rndr::i32 current_index;
    Rndr::i32 found_index;
};

BOOL CALLBACK FindMonitorCallback(HMONITOR hmonitor, HDC, LPRECT, LPARAM user_data)
{
    auto* data = reinterpret_cast<FindMonitorData*>(user_data);
    if (hmonitor == data->target)
    {
        data->found_index = data->current_index;
        return FALSE;
    }
    data->current_index++;
    return TRUE;
}

/** @return The monitor's info, with its index in the order GetMonitors lists the monitors. */
Rndr::MonitorInfo MonitorInfoWithIndex(HMONITOR hmonitor)
{
    FindMonitorData data = {hmonitor, 0, 0};
    ::EnumDisplayMonitors(nullptr, nullptr, FindMonitorCallback, reinterpret_cast<LPARAM>(&data));
    return MonitorInfoFromHMONITOR(hmonitor, data.found_index);
}

}  // namespace

Opal::DynamicArray<Rndr::MonitorInfo> Rndr::WindowsApplication::GetMonitors() const
{
    Opal::DynamicArray<MonitorInfo> monitors;
    EnumMonitorsData data = {&monitors, 0};
    ::EnumDisplayMonitors(nullptr, nullptr, EnumMonitorsCallback, reinterpret_cast<LPARAM>(&data));
    return monitors;
}

Rndr::MonitorInfo Rndr::WindowsApplication::GetPrimaryMonitor() const
{
    const POINT origin = {0, 0};
    HMONITOR hmonitor = ::MonitorFromPoint(origin, MONITOR_DEFAULTTOPRIMARY);
    return MonitorInfoWithIndex(hmonitor);
}

Rndr::MonitorInfo Rndr::WindowsApplication::GetMonitorAtPosition(const Vector2i& pos) const
{
    const POINT point = {pos.x, pos.y};
    HMONITOR hmonitor = ::MonitorFromPoint(point, MONITOR_DEFAULTTONEAREST);
    return MonitorInfoWithIndex(hmonitor);
}

Rndr::MonitorInfo Rndr::WindowsApplication::GetMonitorForWindow(const GenericWindow& window) const
{
    HWND hwnd = reinterpret_cast<HWND>(window.GetNativeHandle());
    HMONITOR hmonitor = ::MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST);
    return MonitorInfoWithIndex(hmonitor);
}

bool Rndr::WindowsApplication::GetInputPrimitive(InputPrimitive& out_primitive, i32 virtual_key)
{
    if (virtual_key < VK_BACK || virtual_key > VK_OEM_102)
    {
        return false;
    }
    if (virtual_key == 0x0A || virtual_key == 0x0B || virtual_key == 0x0E || virtual_key == 0x0F)
    {
        return false;
    }
    if (virtual_key >= 0x15 && virtual_key <= 0x1A)
    {
        return false;
    }
    if (virtual_key >= 0x1C && virtual_key <= 0x1F)
    {
        return false;
    }
    if (virtual_key >= 0x29 && virtual_key <= 0x2C)
    {
        return false;
    }
    if (virtual_key == 0x29)
    {
        return false;
    }
    if (virtual_key >= 0x3A && virtual_key <= 0x40)
    {
        return false;
    }
    if (virtual_key >= 0x5D && virtual_key <= 0x5F)
    {
        return false;
    }
    if (virtual_key >= 0x88 && virtual_key <= 0x8F)
    {
        return false;
    }
    if (virtual_key >= 0x92 && virtual_key <= 0x9F)
    {
        return false;
    }
    if (virtual_key >= 0xA6 && virtual_key <= 0xB9)
    {
        return false;
    }
    if (virtual_key >= 0xC1 && virtual_key <= 0xDA)
    {
        return false;
    }
    if (virtual_key == 0xDF || virtual_key == 0xE0 || virtual_key == 0xE1)
    {
        return false;
    }
    out_primitive = static_cast<InputPrimitive>(virtual_key);
    return true;
}
