// The Application in a browser: a canvas cleared through WebGPU every frame, and the keyboard and mouse it reports, printed
// on the page. Hold the left mouse button to change the clear color, and press L to lock the pointer. See the Application
// on the web section of docs/canvas-web-roadmap.md.

#include <cstdio>

#include <emscripten/em_js.h>
#include <webgpu/webgpu.h>

#include "opal/assert.h"
#include "opal/container/scope-ptr.h"

#include "rndr/application.hpp"
#include "rndr/generic-window.hpp"
#include "rndr/input-system.hpp"

// The page's status line, which the frame loop rewrites every second rather than printing a line each time.
// On wasm64 a pointer reaches JavaScript as a BigInt, which UTF8ToString does not take.
EM_JS(void, SampleSetStatus, (const char* text), {
    var element = document.getElementById('status');
    if (element)
    {
        element.textContent = UTF8ToString(Number(text));
    }
});

namespace
{

constexpr WGPUColor k_idle_color = {0.05, 0.35, 0.40, 1.0};
constexpr WGPUColor k_pressed_color = {0.85, 0.45, 0.10, 1.0};

WGPUStringView ToStringView(const char* text)
{
    return WGPUStringView{text, WGPU_STRLEN};
}

void PrintMessage(const char* prefix, WGPUStringView message)
{
    std::printf("%s: %.*s\n", prefix, static_cast<int>(message.length == WGPU_STRLEN ? 512 : message.length),
                message.data != nullptr ? message.data : "");
}

/** @return A name for the keys the sample reports. */
const char* KeyName(Rndr::Key key, char* buffer)
{
    const auto code = static_cast<Rndr::u16>(key);
    if ((code >= 'A' && code <= 'Z') || (code >= '0' && code <= '9'))
    {
        buffer[0] = static_cast<char>(code);
        buffer[1] = '\0';
        return buffer;
    }
    switch (key)
    {
        case Rndr::Key::Space:
            return "Space";
        case Rndr::Key::Return:
            return "Enter";
        case Rndr::Key::Escape:
            return "Escape";
        case Rndr::Key::Tab:
            return "Tab";
        case Rndr::Key::Backspace:
            return "Backspace";
        case Rndr::Key::LeftArrow:
            return "Left";
        case Rndr::Key::UpArrow:
            return "Up";
        case Rndr::Key::RightArrow:
            return "Right";
        case Rndr::Key::DownArrow:
            return "Down";
        case Rndr::Key::LeftShift:
            return "LeftShift";
        case Rndr::Key::RightShift:
            return "RightShift";
        case Rndr::Key::LeftCtrl:
            return "LeftCtrl";
        case Rndr::Key::RightCtrl:
            return "RightCtrl";
        case Rndr::Key::LeftAlt:
            return "LeftAlt";
        case Rndr::Key::RightAlt:
            return "RightAlt";
        default:
            return "?";
    }
}

const char* MouseButtonName(Rndr::MouseButton button)
{
    switch (button)
    {
        case Rndr::MouseButton::Left:
            return "left";
        case Rndr::MouseButton::Right:
            return "right";
        case Rndr::MouseButton::Middle:
            return "middle";
        case Rndr::MouseButton::X1:
            return "back";
        case Rndr::MouseButton::X2:
            return "forward";
    }
    return "?";
}

/** Owns everything a frame uses, since main returns before the first one. */
class WebWindowSample : public Rndr::FrameHandler
{
public:
    WebWindowSample(Opal::ScopePtr<Rndr::Application> app, Rndr::GenericWindow& window) : m_app(std::move(app)), m_window(window) {}

    ~WebWindowSample() override
    {
        if (m_surface != nullptr)
        {
            wgpuSurfaceRelease(m_surface);
        }
        if (m_device != nullptr)
        {
            wgpuDeviceRelease(m_device);
        }
        if (m_adapter != nullptr)
        {
            wgpuAdapterRelease(m_adapter);
        }
        if (m_instance != nullptr)
        {
            wgpuInstanceRelease(m_instance);
        }
    }

    void Start()
    {
        BindInput();
        m_app->on_window_resize.Bind([this](const Rndr::GenericWindow&, int width, int height) { Configure(width, height); });

        m_instance = wgpuCreateInstance(nullptr);
        WGPUEmscriptenSurfaceSourceCanvasHTMLSelector canvas = WGPU_EMSCRIPTEN_SURFACE_SOURCE_CANVAS_HTML_SELECTOR_INIT;
        canvas.selector = ToStringView(reinterpret_cast<const char*>(m_window.GetNativeHandle()));
        WGPUSurfaceDescriptor surface_desc = WGPU_SURFACE_DESCRIPTOR_INIT;
        surface_desc.nextInChain = &canvas.chain;
        m_surface = wgpuInstanceCreateSurface(m_instance, &surface_desc);

        // The adapter and the device arrive in callbacks after main has returned. Frames run meanwhile and draw nothing.
        WGPURequestAdapterCallbackInfo adapter_callback = WGPU_REQUEST_ADAPTER_CALLBACK_INFO_INIT;
        adapter_callback.mode = WGPUCallbackMode_AllowSpontaneous;
        adapter_callback.callback = &OnAdapter;
        adapter_callback.userdata1 = this;
        WGPURequestAdapterOptions adapter_options = WGPU_REQUEST_ADAPTER_OPTIONS_INIT;
        adapter_options.compatibleSurface = m_surface;
        wgpuInstanceRequestAdapter(m_instance, &adapter_options, adapter_callback);
    }

    bool Frame(Rndr::f32 delta_seconds) override
    {
        m_app->ProcessSystemEvents();
        m_app->GetInputSystemChecked().ProcessSystemEvents(delta_seconds);
        ReportMouseMovement();

        ++m_frame_count;
        m_seconds_since_status += delta_seconds;
        if (m_seconds_since_status >= 1.0f)
        {
            char status[160];
            std::snprintf(
                status, sizeof(status), "%s, frame %u, %d x %d device pixels, %s", m_status, m_frame_count, m_window.GetSize().x,
                m_window.GetSize().y,
                m_window.GetCursorPositionMode() == Rndr::CursorPositionMode::ResetToCenter ? "pointer locked (L)" : "pointer free (L)");
            SampleSetStatus(status);
            m_seconds_since_status = 0.0f;
        }

        if (m_is_configured)
        {
            Draw();
        }
        return true;
    }

private:
    static void OnAdapter(WGPURequestAdapterStatus status, WGPUAdapter adapter, WGPUStringView message, void* userdata, void*)
    {
        auto* sample = static_cast<WebWindowSample*>(userdata);
        if (status != WGPURequestAdapterStatus_Success)
        {
            PrintMessage("No WebGPU adapter", message);
            sample->m_status = "no WebGPU adapter";
            return;
        }
        sample->m_adapter = adapter;

        WGPUDeviceDescriptor device_desc = WGPU_DEVICE_DESCRIPTOR_INIT;
        device_desc.uncapturedErrorCallbackInfo.callback = [](WGPUDevice const*, WGPUErrorType, WGPUStringView error, void*, void*)
        { PrintMessage("WebGPU error", error); };
        device_desc.deviceLostCallbackInfo.mode = WGPUCallbackMode_AllowSpontaneous;
        device_desc.deviceLostCallbackInfo.callback = [](WGPUDevice const*, WGPUDeviceLostReason reason, WGPUStringView lost, void*, void*)
        {
            if (reason != WGPUDeviceLostReason_Destroyed)
            {
                PrintMessage("WebGPU device lost", lost);
            }
        };
        WGPURequestDeviceCallbackInfo device_callback = WGPU_REQUEST_DEVICE_CALLBACK_INFO_INIT;
        device_callback.mode = WGPUCallbackMode_AllowSpontaneous;
        device_callback.callback = &OnDevice;
        device_callback.userdata1 = sample;
        wgpuAdapterRequestDevice(adapter, &device_desc, device_callback);
    }

    static void OnDevice(WGPURequestDeviceStatus status, WGPUDevice device, WGPUStringView message, void* userdata, void*)
    {
        auto* sample = static_cast<WebWindowSample*>(userdata);
        if (status != WGPURequestDeviceStatus_Success)
        {
            PrintMessage("No WebGPU device", message);
            sample->m_status = "no WebGPU device";
            return;
        }
        sample->m_device = device;
        sample->m_queue = wgpuDeviceGetQueue(device);

        WGPUSurfaceCapabilities capabilities = WGPU_SURFACE_CAPABILITIES_INIT;
        wgpuSurfaceGetCapabilities(sample->m_surface, sample->m_adapter, &capabilities);
        sample->m_format = capabilities.formatCount > 0 ? capabilities.formats[0] : WGPUTextureFormat_BGRA8Unorm;
        wgpuSurfaceCapabilitiesFreeMembers(capabilities);

        sample->m_status = "clearing through WebGPU";
        std::printf("WebGPU device ready, clearing the canvas every frame\n");
        sample->Configure(sample->m_window.GetSize().x, sample->m_window.GetSize().y);
    }

    void Configure(int width, int height)
    {
        if (m_device == nullptr || width <= 0 || height <= 0)
        {
            return;
        }
        WGPUSurfaceConfiguration config = WGPU_SURFACE_CONFIGURATION_INIT;
        config.device = m_device;
        config.format = m_format;
        config.usage = WGPUTextureUsage_RenderAttachment;
        config.width = static_cast<uint32_t>(width);
        config.height = static_cast<uint32_t>(height);
        config.presentMode = WGPUPresentMode_Fifo;
        config.alphaMode = WGPUCompositeAlphaMode_Opaque;
        wgpuSurfaceConfigure(m_surface, &config);
        m_is_configured = true;
    }

    /** Clears the canvas. The browser shows it when the frame returns, so nothing presents it. */
    void Draw()
    {
        WGPUSurfaceTexture surface_texture = WGPU_SURFACE_TEXTURE_INIT;
        wgpuSurfaceGetCurrentTexture(m_surface, &surface_texture);
        if (surface_texture.status != WGPUSurfaceGetCurrentTextureStatus_SuccessOptimal &&
            surface_texture.status != WGPUSurfaceGetCurrentTextureStatus_SuccessSuboptimal)
        {
            return;
        }
        WGPUTextureView view = wgpuTextureCreateView(surface_texture.texture, nullptr);

        WGPURenderPassColorAttachment color = WGPU_RENDER_PASS_COLOR_ATTACHMENT_INIT;
        color.view = view;
        color.loadOp = WGPULoadOp_Clear;
        color.storeOp = WGPUStoreOp_Store;
        color.clearValue = m_is_left_button_down ? k_pressed_color : k_idle_color;
        WGPURenderPassDescriptor pass_desc = WGPU_RENDER_PASS_DESCRIPTOR_INIT;
        pass_desc.colorAttachmentCount = 1;
        pass_desc.colorAttachments = &color;

        WGPUCommandEncoder encoder = wgpuDeviceCreateCommandEncoder(m_device, nullptr);
        WGPURenderPassEncoder pass = wgpuCommandEncoderBeginRenderPass(encoder, &pass_desc);
        wgpuRenderPassEncoderEnd(pass);
        WGPUCommandBuffer commands = wgpuCommandEncoderFinish(encoder, nullptr);
        wgpuQueueSubmit(m_queue, 1, &commands);

        wgpuCommandBufferRelease(commands);
        wgpuRenderPassEncoderRelease(pass);
        wgpuCommandEncoderRelease(encoder);
        wgpuTextureViewRelease(view);
        wgpuTextureRelease(surface_texture.texture);
    }

    void BindInput()
    {
        Rndr::InputContext& context = m_app->GetInputSystemChecked().GetCurrentContext();
        Opal::DynamicArray<Rndr::Key> keys;
        for (Rndr::u16 code = 'A'; code <= 'Z'; ++code)
        {
            OPAL_VERIFY(keys.PushBack(static_cast<Rndr::Key>(code)) == Opal::ErrorCode::Success, "Out of memory");
        }
        for (Rndr::u16 code = '0'; code <= '9'; ++code)
        {
            OPAL_VERIFY(keys.PushBack(static_cast<Rndr::Key>(code)) == Opal::ErrorCode::Success, "Out of memory");
        }
        for (Rndr::Key key : {Rndr::Key::Space, Rndr::Key::Return, Rndr::Key::Escape, Rndr::Key::Tab, Rndr::Key::Backspace,
                              Rndr::Key::LeftArrow, Rndr::Key::UpArrow, Rndr::Key::RightArrow, Rndr::Key::DownArrow, Rndr::Key::LeftShift,
                              Rndr::Key::RightShift, Rndr::Key::LeftCtrl, Rndr::Key::RightCtrl, Rndr::Key::LeftAlt, Rndr::Key::RightAlt})
        {
            OPAL_VERIFY(keys.PushBack(key) == Opal::ErrorCode::Success, "Out of memory");
        }
        for (Rndr::Key key : keys)
        {
            char buffer[2];
            char name[32];
            std::snprintf(name, sizeof(name), "key %s", KeyName(key, buffer));
            context.AddAction(name)
                .GetValue()
                .Bind(key, Rndr::Trigger::Pressed)
                .Bind(key, Rndr::Trigger::Released)
                .OnButton(
                    [this, key](Rndr::Trigger trigger, bool is_repeated)
                    {
                        char key_buffer[2];
                        std::printf("key %s %s%s\n", KeyName(key, key_buffer), trigger == Rndr::Trigger::Pressed ? "down" : "up",
                                    is_repeated ? " (repeat)" : "");
                        if (key == Rndr::Key::L && trigger == Rndr::Trigger::Pressed && !is_repeated)
                        {
                            TogglePointerLock();
                        }
                    });
        }

        context.AddAction("text").GetValue().BindText().OnText(
            [](Rndr::uchar32 character)
            {
                char utf8[5] = {};
                if (character < 0x80)
                {
                    utf8[0] = static_cast<char>(character);
                }
                else if (character < 0x800)
                {
                    utf8[0] = static_cast<char>(0xC0 | (character >> 6));
                    utf8[1] = static_cast<char>(0x80 | (character & 0x3F));
                }
                else if (character < 0x10000)
                {
                    utf8[0] = static_cast<char>(0xE0 | (character >> 12));
                    utf8[1] = static_cast<char>(0x80 | ((character >> 6) & 0x3F));
                    utf8[2] = static_cast<char>(0x80 | (character & 0x3F));
                }
                else
                {
                    utf8[0] = static_cast<char>(0xF0 | (character >> 18));
                    utf8[1] = static_cast<char>(0x80 | ((character >> 12) & 0x3F));
                    utf8[2] = static_cast<char>(0x80 | ((character >> 6) & 0x3F));
                    utf8[3] = static_cast<char>(0x80 | (character & 0x3F));
                }
                if (character >= 0x20)
                {
                    std::printf("text '%s'\n", utf8);
                }
            });

        Rndr::InputActionBuilder buttons = context.AddAction("mouse buttons").GetValue();
        for (Rndr::MouseButton button :
             {Rndr::MouseButton::Left, Rndr::MouseButton::Right, Rndr::MouseButton::Middle, Rndr::MouseButton::X1, Rndr::MouseButton::X2})
        {
            buttons.Bind(button, Rndr::Trigger::Pressed).Bind(button, Rndr::Trigger::Released);
        }
        buttons.OnMouseButton(
            [this](Rndr::MouseButton button, Rndr::Trigger trigger, const Rndr::Vector2i& position)
            {
                std::printf("mouse %s %s at %d, %d\n", MouseButtonName(button), trigger == Rndr::Trigger::Pressed ? "down" : "up",
                            position.x, position.y);
                if (button == Rndr::MouseButton::Left)
                {
                    m_is_left_button_down = trigger == Rndr::Trigger::Pressed;
                }
            });

        context.AddAction("mouse movement")
            .GetValue()
            .Bind(Rndr::MouseAxis::X)
            .Bind(Rndr::MouseAxis::Y)
            .OnMousePosition(
                [this](Rndr::MouseAxis axis, Rndr::f32 delta)
                {
                    if (axis == Rndr::MouseAxis::X)
                    {
                        m_movement_x += delta;
                    }
                    else
                    {
                        m_movement_y += delta;
                    }
                    m_has_moved = true;
                });

        context.AddAction("mouse wheel")
            .GetValue()
            .Bind(Rndr::MouseAxis::WheelY)
            .OnMouseWheel([](Rndr::f32, Rndr::f32 delta_y) { std::printf("wheel %+.2f notches\n", static_cast<double>(delta_y)); });
    }

    /** Movement comes as many small events, so a frame prints what they added up to. */
    void ReportMouseMovement()
    {
        if (!m_has_moved)
        {
            return;
        }
        const Rndr::Vector2i position = m_window.GetCursorClientPosition();
        std::printf("mouse moved %+.0f, %+.0f to %d, %d\n", static_cast<double>(m_movement_x), static_cast<double>(m_movement_y),
                    position.x, position.y);
        m_movement_x = 0.0f;
        m_movement_y = 0.0f;
        m_has_moved = false;
    }

    void TogglePointerLock()
    {
        const bool lock = m_window.GetCursorPositionMode() == Rndr::CursorPositionMode::Normal;
        m_window.SetCursorPositionMode(lock ? Rndr::CursorPositionMode::ResetToCenter : Rndr::CursorPositionMode::Normal);
        m_app->ShowCursor(!lock);
        std::printf(lock ? "pointer lock asked for: click the canvas\n" : "pointer let go\n");
    }

    Opal::ScopePtr<Rndr::Application> m_app;
    Rndr::GenericWindow& m_window;
    WGPUInstance m_instance = nullptr;
    WGPUSurface m_surface = nullptr;
    WGPUAdapter m_adapter = nullptr;
    WGPUDevice m_device = nullptr;
    WGPUQueue m_queue = nullptr;
    WGPUTextureFormat m_format = WGPUTextureFormat_BGRA8Unorm;
    bool m_is_configured = false;
    bool m_is_left_button_down = false;
    const char* m_status = "waiting for WebGPU";
    Rndr::u32 m_frame_count = 0;
    Rndr::f32 m_seconds_since_status = 1.0f;
    Rndr::f32 m_movement_x = 0.0f;
    Rndr::f32 m_movement_y = 0.0f;
    bool m_has_moved = false;
};

}  // namespace

int main()
{
    auto app = Rndr::Application::Create(Rndr::ApplicationDesc{.enable_input_system = true});
    if (!app.HasValue())
    {
        std::printf("Application::Create failed\n");
        return 1;
    }
    Opal::ScopePtr<Rndr::Application> owned = std::move(app.GetValue());
    auto window = owned->CreateGenericWindow(Rndr::GenericWindowDesc{});
    if (!window.HasValue())
    {
        std::printf("The page has no canvas for the window\n");
        return 1;
    }
    Rndr::GenericWindow& window_ref = window.GetValue().Get();
    Opal::ScopePtr<Rndr::FrameHandler> sample =
        Opal::MakeScoped<Rndr::FrameHandler, WebWindowSample>(Opal::GetDefaultAllocator(), std::move(owned), window_ref);
    static_cast<WebWindowSample*>(sample.Get())->Start();
    Rndr::Application::RunFrames(std::move(sample));
    return 0;
}
