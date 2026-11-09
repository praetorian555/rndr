#include "rndr/canvas/context.hpp"

#include <emscripten/em_js.h>

#include "canvas/web/device.hpp"
#include "rndr/generic-window.hpp"
#include "rndr/log.hpp"
#include "rndr/trace.hpp"

namespace
{

// The device pre.js left on Module. emscripten_webgpu_get_device passes its parent pointer to importJsDevice as the
// Number 0, which wasm64 refuses with "Cannot convert 0 to a BigInt", so the import is done here with 0n.
EM_JS(WGPUDevice, RndrImportWebGpuDevice, (), {
    var device = Module['preinitializedWebGPUDevice'];
    return device ? WebGPU.importJsDevice(device, 0n) : 0n;
});

bool IsCanvasColorFormat(Rndr::Canvas::Format format)
{
    return format == Rndr::Canvas::Format::RGBA8 || format == Rndr::Canvas::Format::SRGBA8;
}

bool IsDepthFormat(Rndr::Canvas::Format format)
{
    return format == Rndr::Canvas::Format::D24S8 || format == Rndr::Canvas::Format::D32F;
}

}  // namespace

bool Rndr::Canvas::Context::g_context_exists = false;

Rndr::Canvas::Context::Context() = default;

Rndr::Canvas::Context::~Context()
{
    Destroy();
}

Rndr::Canvas::Context::Context(Context&& other) noexcept
    : m_vsync_enabled(other.m_vsync_enabled),
      m_color_format(other.m_color_format),
      m_depth_stencil_format(other.m_depth_stencil_format),
      m_window(std::move(other.m_window)),
      m_instance(std::move(other.m_instance)),
      m_device(std::move(other.m_device)),
      m_queue(std::move(other.m_queue)),
      m_surface(std::move(other.m_surface)),
      m_depth_stencil_texture(std::move(other.m_depth_stencil_texture)),
      m_width(other.m_width),
      m_height(other.m_height)
{
    other.m_window = nullptr;
    other.m_width = 0;
    other.m_height = 0;
}

Rndr::Canvas::Context& Rndr::Canvas::Context::operator=(Context&& other) noexcept
{
    if (this != &other)
    {
        Destroy();
        m_vsync_enabled = other.m_vsync_enabled;
        m_color_format = other.m_color_format;
        m_depth_stencil_format = other.m_depth_stencil_format;
        m_window = std::move(other.m_window);
        m_instance = std::move(other.m_instance);
        m_device = std::move(other.m_device);
        m_queue = std::move(other.m_queue);
        m_surface = std::move(other.m_surface);
        m_depth_stencil_texture = std::move(other.m_depth_stencil_texture);
        m_width = other.m_width;
        m_height = other.m_height;
        other.m_window = nullptr;
        other.m_width = 0;
        other.m_height = 0;
    }
    return *this;
}

void Rndr::Canvas::Context::Destroy()
{
    // A moved-from context holds no device, and only the live one clears what the resources reach.
    if (!m_device.IsValid())
    {
        return;
    }
    m_depth_stencil_texture.Destroy();
    if (m_surface.IsValid())
    {
        wgpuSurfaceUnconfigure(m_surface.Get());
    }
    m_surface.Reset();
    m_instance.Reset();
    Web::SetDevice(nullptr, nullptr);
    m_queue.Reset();
    m_device.Reset();
    g_context_exists = false;
    m_window = nullptr;
    m_width = 0;
    m_height = 0;
}

void Rndr::Canvas::Context::Present()
{
    // The browser shows the canvas when the frame callback returns.
}

void Rndr::Canvas::Context::SetVsync(bool enabled)
{
    // The browser paces frames with requestAnimationFrame, which is always in step with the display.
    m_vsync_enabled = enabled;
}

bool Rndr::Canvas::Context::MakeCurrent()
{
    return IsValid();
}

bool Rndr::Canvas::Context::ReleaseCurrent()
{
    return true;
}

void Rndr::Canvas::Context::Resize(i32 width, i32 height)
{
    if (width == m_width && height == m_height)
    {
        return;
    }
    m_width = width;
    m_height = height;
    if (IsValid() && width > 0 && height > 0)
    {
        (void)ConfigureSurface();
    }
}

Rndr::i32 Rndr::Canvas::Context::GetWidth() const
{
    return m_width;
}

Rndr::i32 Rndr::Canvas::Context::GetHeight() const
{
    return m_height;
}

bool Rndr::Canvas::Context::IsVsyncEnabled() const
{
    return m_vsync_enabled;
}

Rndr::Canvas::Format Rndr::Canvas::Context::GetColorFormat() const
{
    return m_color_format;
}

Rndr::Canvas::Format Rndr::Canvas::Context::GetDepthStencilFormat() const
{
    return m_depth_stencil_format;
}

bool Rndr::Canvas::Context::IsValid() const
{
    return m_device.IsValid() && m_surface.IsValid();
}

WGPUDevice Rndr::Canvas::Context::GetNativeDevice() const
{
    return m_device.Get();
}

WGPUSurface Rndr::Canvas::Context::GetNativeSurface() const
{
    return m_surface.Get();
}

const Rndr::Canvas::Texture& Rndr::Canvas::Context::GetDepthStencilTexture() const
{
    return m_depth_stencil_texture;
}

Rndr::ErrorCode Rndr::Canvas::Context::ConfigureSurface()
{
    // Every browser takes rgba8unorm for a canvas, unlike the preferred format, which is often bgra8unorm and has no
    // Format. SRGBA8 draws through an sRGB view of the same texture.
    const WGPUTextureFormat srgb_view = WGPUTextureFormat_RGBA8UnormSrgb;
    WGPUSurfaceConfiguration config = WGPU_SURFACE_CONFIGURATION_INIT;
    config.device = m_device.Get();
    config.format = WGPUTextureFormat_RGBA8Unorm;
    // Copied to for a blit into the canvas, and copied from to read what was drawn.
    config.usage = WGPUTextureUsage_RenderAttachment | WGPUTextureUsage_CopyDst | WGPUTextureUsage_CopySrc;
    config.width = static_cast<u32>(m_width);
    config.height = static_cast<u32>(m_height);
    config.alphaMode = WGPUCompositeAlphaMode_Opaque;
    if (m_color_format == Format::SRGBA8)
    {
        config.viewFormatCount = 1;
        config.viewFormats = &srgb_view;
    }
    wgpuSurfaceConfigure(m_surface.Get(), &config);

    TextureDesc depth_desc;
    depth_desc.width = m_width;
    depth_desc.height = m_height;
    depth_desc.format = m_depth_stencil_format;
    depth_desc.min_filter = TextureFilter::Nearest;
    depth_desc.mag_filter = TextureFilter::Nearest;
    auto depth_result = Texture::Create(depth_desc, {}, "Canvas depth/stencil");
    if (!depth_result.HasValue())
    {
        return depth_result.GetError();
    }
    m_depth_stencil_texture = std::move(depth_result.GetValue());
    return ErrorCode::Success;
}

Opal::Expected<Rndr::Canvas::Context, Rndr::ErrorCode> Rndr::Canvas::Context::CreateContext(Opal::Ref<GenericWindow> window,
                                                                                            const ContextDesc& desc)
{
    RNDR_CPU_EVENT_SCOPED("Canvas::Context::CreateContext");
    using ResultType = Opal::Expected<Context, ErrorCode>;

    if (!window.IsValid())
    {
        RNDR_LOG_ERROR("Canvas: Window handle is null");
        return ResultType(ErrorCode::InvalidArgument);
    }
    if (g_context_exists)
    {
        RNDR_LOG_ERROR("Canvas: The web has one context, and it exists; share it instead of creating another");
        return ResultType(ErrorCode::FeatureNotSupported);
    }
    if (desc.color_format == Format::RGB8 || desc.color_format == Format::SRGB8)
    {
        RNDR_LOG_ERROR("Canvas: WebGPU has no three-channel canvas format; use RGBA8 or SRGBA8 instead of RGB8 or SRGB8");
        return ResultType(ErrorCode::FeatureNotSupported);
    }
    if (!IsCanvasColorFormat(desc.color_format))
    {
        RNDR_LOG_ERROR("Canvas: A context's color format must be RGBA8 or SRGBA8");
        return ResultType(ErrorCode::InvalidArgument);
    }
    if (!IsDepthFormat(desc.depth_stencil_format))
    {
        RNDR_LOG_ERROR("Canvas: A context's depth/stencil format must be D24S8 or D32F");
        return ResultType(ErrorCode::InvalidArgument);
    }

    WGPUDevice device = RndrImportWebGpuDevice();
    if (device == nullptr)
    {
        RNDR_LOG_ERROR("Canvas: The page has no WebGPU device; the console says why");
        return ResultType(ErrorCode::FeatureNotSupported);
    }

    // On failure beyond this point, ctx's destructor releases what it took and lets another context be created.
    Context ctx;
    ctx.m_vsync_enabled = desc.vsync_enabled;
    ctx.m_color_format = desc.color_format;
    ctx.m_depth_stencil_format = desc.depth_stencil_format;
    ctx.m_window = std::move(window);
    ctx.m_device.Reset(device);
    ctx.m_queue.Reset(wgpuDeviceGetQueue(device));
    Web::SetDevice(device, ctx.m_queue.Get());
    g_context_exists = true;

    ctx.m_instance.Reset(wgpuCreateInstance(nullptr));
    // The window's native handle on the web is the selector of its canvas element.
    const char* selector = reinterpret_cast<const char*>(ctx.m_window->GetNativeHandle());
    WGPUEmscriptenSurfaceSourceCanvasHTMLSelector canvas = WGPU_EMSCRIPTEN_SURFACE_SOURCE_CANVAS_HTML_SELECTOR_INIT;
    canvas.selector = Web::ToStringView(selector);
    WGPUSurfaceDescriptor surface_desc = WGPU_SURFACE_DESCRIPTOR_INIT;
    surface_desc.nextInChain = &canvas.chain;
    ctx.m_surface.Reset(wgpuInstanceCreateSurface(ctx.m_instance.Get(), &surface_desc));
    if (!ctx.m_surface.IsValid())
    {
        RNDR_LOG_ERROR("Canvas: Failed to create a WebGPU surface on the canvas '{}'", selector);
        return ResultType(ErrorCode::GraphicsAPIError);
    }

    const Vector2i size = ctx.m_window->GetSize();
    ctx.m_width = size.x;
    ctx.m_height = size.y;
    RNDR_CANVAS_CHECK_EXPECTED(ctx.ConfigureSurface(), ResultType);
    RNDR_LOG_INFO("WebGPU context initialized on the canvas '{}'.", selector);
    return ResultType(std::move(ctx));
}
