#pragma once

#include "opal/container/dynamic-array.h"
#include "opal/container/expected.h"
#include "opal/container/ref.h"
#include "opal/container/scope-ptr.h"
#include "opal/container/string.h"
#include "opal/delegate.h"

#include "rndr/error-codes.hpp"
#include "rndr/export.h"
#include "rndr/monitor-info.hpp"
#include "rndr/platform/android-forward-def.hpp"
#include "rndr/system-message-handler.hpp"

OPAL_START_EXPORTED_TYPES

namespace Rndr
{

struct ApplicationDesc
{
    /** If we should enable the input system. Defaults to no. */
    bool enable_input_system = false;

    /**
     * Android only, and required there: the android_app the glue passed to android_main. Ignored elsewhere.
     * rndr defines no entry point, so the application's android_main hands it over here.
     */
    android_app* android_application = nullptr;
};

class GenericWindow;
struct GenericWindowDesc;

/** What Application::RunFrames calls once per frame. It owns everything a frame uses, see Application::RunFrames. */
class FrameHandler
{
public:
    virtual ~FrameHandler() = default;

    /**
     * Run one frame.
     * @param delta_seconds Seconds since the previous frame started; close to zero on the first one.
     * @return False to stop.
     */
    virtual bool Frame(f32 delta_seconds) = 0;
};

class RNDR_API Application : public SystemMessageHandler
{
    struct CreateKey
    {
        explicit CreateKey() = default;
    };

public:
    using WindowCloseDelegate = Opal::Delegate<bool(const GenericWindow& /*window*/)>;
    WindowCloseDelegate on_window_close;

    using WindowResizeDelegate = Opal::MultiDelegate<void(const GenericWindow& window /*window*/, int /*width*/, int /*height*/)>;
    WindowResizeDelegate on_window_resize;

    using MonitorChangeDelegate = Opal::MultiDelegate<void()>;
    MonitorChangeDelegate on_monitor_change;

    using WindowDpiChangeDelegate = Opal::MultiDelegate<void(const GenericWindow& /*window*/, f32 /*new_dpi_scale*/)>;
    WindowDpiChangeDelegate on_window_dpi_change;

    using GamepadConnectionDelegate = Opal::MultiDelegate<void(u8 /*gamepad_index*/, bool /*is_connected*/)>;
    GamepadConnectionDelegate on_gamepad_connection_change;

    /** See SystemMessageHandler::OnWindowNativeHandleChanged. Fired on Android only. */
    using WindowNativeHandleChangeDelegate = Opal::MultiDelegate<void(const GenericWindow& /*window*/)>;
    WindowNativeHandleChangeDelegate on_window_native_handle_change;

    using LocationFixDelegate = Opal::MultiDelegate<void(const LocationFix& /*fix*/)>;
    LocationFixDelegate on_location_fix;

    using LocationPermissionChangeDelegate = Opal::MultiDelegate<void(LocationPermission /*permission*/)>;
    LocationPermissionChangeDelegate on_location_permission_change;

    /**
     * Creates the one Application instance. Reports ErrorCode::InvalidArgument when one already exists, and on
     * Android when desc.android_application is null.
     */
    [[nodiscard]] static Opal::Expected<Opal::ScopePtr<Application>, ErrorCode> Create(const ApplicationDesc& desc = ApplicationDesc{});

    static Application* Get();
    static Application& GetChecked();
    ~Application() override;

    Opal::Expected<Opal::Ref<GenericWindow>, ErrorCode> CreateGenericWindow(const GenericWindowDesc& desc);
    void DestroyGenericWindow(Opal::Ref<GenericWindow> window);

    [[nodiscard]] class InputSystem& GetInputSystemChecked() const;

    /** Monitor API. */
    [[nodiscard]] Opal::DynamicArray<MonitorInfo> GetMonitors() const;
    [[nodiscard]] MonitorInfo GetPrimaryMonitor() const;
    [[nodiscard]] MonitorInfo GetMonitorAtPosition(const Vector2i& pos) const;
    [[nodiscard]] MonitorInfo GetMonitorForWindow(const GenericWindow& window) const;
    /** End of monitor API. */

    /** Sentinel timeout value passed to ProcessSystemEvents that causes it to block until an event arrives. */
    static constexpr u32 k_infinite_timeout = 0xFFFFFFFFu;

    /**
     * Process any messages received from the OS, like input events.
     * @param timeout_ms How long to block waiting for an event before returning. Defaults to 0 which returns
     *                  immediately if no events are pending. Pass k_infinite_timeout to block until at least
     *                  one event arrives.
     */
    void ProcessSystemEvents(u32 timeout_ms = 0);

    /**
     * Run a handler once per frame until its Frame returns false, then destroy it. This is the loop that holds on every
     * platform. A browser freezes the tab under a `while` loop, so on the web this returns before the first frame and the
     * caller's stack is gone by then: the handler owns everything a frame uses, the Application and its windows included.
     * Static for that reason, since the Application may be destroyed with the handler.
     * @param handler What to run. Null does nothing.
     */
    static void RunFrames(Opal::ScopePtr<FrameHandler> handler);

    /** Cursor manipulation API. */
    void ShowCursor(bool show);
    [[nodiscard]] bool IsCursorVisible() const;
    void SetCursorPosition(const Vector2i& pos);
    [[nodiscard]] Vector2i GetCursorPosition() const;
    /** End of cursor manipulation API. */

    /** Clipboard API. See PlatformApplication for what each returns. */
    ErrorCode SetClipboardText(Opal::StringViewUtf8 text);
    [[nodiscard]] Opal::Expected<Opal::StringUtf8, ErrorCode> GetClipboardText();
    /** End of clipboard API. */

    /**
     * Text input API. Start when the application wants text, as when a text field takes the focus, and stop when it
     * no longer does: on Android that shows and hides the on-screen keyboard. Typed characters arrive as
     * OnCharacter, and through InputActionBuilder::BindText. See PlatformApplication::SetTextInputActive.
     */
    ErrorCode StartTextInput();
    ErrorCode StopTextInput();
    [[nodiscard]] bool IsTextInputActive() const;
    /** End of text input API. */

    /**
     * Keep the display on while the application shows something the user watches without touching, or let it dim and
     * lock again. See PlatformApplication::SetKeepScreenOn for what each platform does and returns.
     */
    ErrorCode SetKeepScreenOn(bool keep_on);
    [[nodiscard]] bool IsKeepScreenOn() const;

    /** Dark or light icons in the system bars over the window. See PlatformApplication::SetSystemBarsDarkContent. */
    ErrorCode SetSystemBarsDarkContent(bool dark);

    /** Buzz the vibrator for a moment. See PlatformApplication::Vibrate. */
    ErrorCode Vibrate(u32 milliseconds);

    /** Say text aloud with the system's voice, or stop saying it. See PlatformApplication::Speak. */
    ErrorCode Speak(const Opal::StringUtf8& text, const Opal::StringUtf8& language = Opal::StringUtf8());
    ErrorCode StopSpeaking();
    /** Boost the voice above the system's volume. See PlatformApplication::SetSpeechGain. */
    ErrorCode SetSpeechGain(f32 decibels);
    /** Make the voice talk slower or faster. See PlatformApplication::SetSpeechRate. */
    ErrorCode SetSpeechRate(f32 rate);

    /**
     * Location API: the GPS, on Android. Ask for the permission, then start updates; fixes arrive as
     * SystemMessageHandler::OnLocationFix and on_location_fix. See PlatformApplication for what each returns.
     */
    [[nodiscard]] LocationPermission GetLocationPermission() const;
    ErrorCode RequestLocationPermission();
    ErrorCode StartLocationUpdates(const LocationUpdatesDesc& desc);
    ErrorCode StopLocationUpdates();
    /** End of location API. */

    /**
     * An ongoing notification that keeps the application running in the background. See
     * PlatformApplication::ShowOngoingNotification.
     */
    ErrorCode ShowOngoingNotification(const Opal::StringUtf8& title, const Opal::StringUtf8& text);
    ErrorCode HideOngoingNotification();

    /**
     * Checks whether a gamepad is currently connected on the given slot. Connection state is
     * refreshed by ProcessSystemEvents.
     * @param gamepad_index Slot in [0, k_max_gamepads).
     */
    [[nodiscard]] bool IsGamepadConnected(u8 gamepad_index) const;

    void RegisterSystemMessageHandler(SystemMessageHandler* handler);
    void UnregisterSystemMessageHandler(SystemMessageHandler* handler);

    /** Implementation of SystemMessageHandler API */
    bool OnWindowClose(GenericWindow& window) override;
    void OnWindowSizeChanged(const GenericWindow& window, i32 width, i32 height) override;
    void OnMonitorChange() override;
    void OnWindowDpiChanged(const GenericWindow& window, f32 new_dpi_scale) override;
    void OnWindowNativeHandleChanged(const GenericWindow& window) override;
    void OnWindowFocusLost(const GenericWindow& window) override;

    bool OnButtonDown(const GenericWindow& window, InputPrimitive key_code, bool is_repeated) override;
    bool OnButtonUp(const GenericWindow& window, InputPrimitive key_code, bool is_repeated) override;
    bool OnCharacter(const GenericWindow& window, uchar32 character, bool is_repeated) override;

    bool OnMouseButtonDown(const GenericWindow& window, InputPrimitive primitive, const Vector2i& cursor_position) override;
    bool OnMouseButtonUp(const GenericWindow& window, InputPrimitive primitive, const Vector2i& cursor_position) override;
    bool OnMouseDoubleClick(const GenericWindow& window, InputPrimitive primitive, const Vector2i& cursor_position) override;
    bool OnMouseWheel(const GenericWindow& window, f32 wheel_delta, const Vector2i& cursor_position) override;
    bool OnMouseMove(const GenericWindow& window, f32 delta_x, f32 delta_y, const Vector2i& cursor_position) override;

    bool OnGamepadButtonDown(u8 gamepad_index, GamepadButton button) override;
    bool OnGamepadButtonUp(u8 gamepad_index, GamepadButton button) override;
    bool OnGamepadAxis(u8 gamepad_index, GamepadAxis axis, f32 value) override;
    void OnGamepadConnectionChanged(u8 gamepad_index, bool is_connected) override;
    void OnLocationFix(const LocationFix& fix) override;
    void OnLocationPermissionChanged(LocationPermission permission) override;
    /** End of SystemMessageHandler API */

public:
    /** Used by Create; call Create instead. */
    Application(CreateKey key, const ApplicationDesc& desc);

private:
    ApplicationDesc m_desc;
    Opal::ScopePtr<class PlatformApplication> m_platform_application;
    Opal::ScopePtr<class InputSystem> m_input_system;
    Opal::DynamicArray<Opal::Ref<SystemMessageHandler>> m_system_message_handlers;
};

}  // namespace Rndr

OPAL_END_EXPORTED_TYPES
