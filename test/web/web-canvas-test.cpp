// The web Canvas on a real GPU: the context on the page's canvas, and buffers, textures, render targets and meshes,
// each written from the CPU and read back through ReadAsync to compare with what was written. A render target is
// cleared through its views with a render pass of the page's own, since the draw list comes later. Each case runs
// under a WebGPU error scope, so a call WebGPU refused fails it even when nothing read back shows it.
//
// web-canvas-test.html prints each line to the page and, with ?report, to run-web-platform-test.py --page.

#include <cstdarg>
#include <cstdio>
#include <cstring>

#include <webgpu/webgpu.h>

#include "opal/assert.h"
#include "opal/container/dynamic-array.h"
#include "opal/container/scope-ptr.h"

#include <cmath>

#include "rndr/application.hpp"
#include "rndr/canvas/brush.hpp"
#include "rndr/canvas/buffer.hpp"
#include "rndr/canvas/context.hpp"
#include "rndr/canvas/draw-list.hpp"
#include "rndr/canvas/mesh.hpp"
#include "rndr/canvas/render-target.hpp"
#include "rndr/canvas/renderers/bitmap-text-renderer.hpp"
#include "rndr/canvas/renderers/cubemap-renderer.hpp"
#include "rndr/canvas/renderers/grid-renderer.hpp"
#include "rndr/canvas/renderers/pbr-renderer.hpp"
#include "rndr/canvas/renderers/shape-renderer.hpp"
#include "rndr/canvas/shader.hpp"
#include "rndr/canvas/texture.hpp"
#include "rndr/canvas/vertex-layout.hpp"
#include "rndr/colors.hpp"
#include "rndr/file.hpp"
#include "rndr/generic-window.hpp"
#include "rndr/projections.hpp"

#include "web-canvas-compute.baked.hpp"
#include "web-canvas-test.baked.hpp"

namespace
{

namespace Canvas = Rndr::Canvas;
using Bytes = Opal::DynamicArray<Rndr::u8>;
using Rndr::ErrorCode;
using Rndr::i32;
using Rndr::u32;
using Rndr::u64;
using Rndr::u8;

int g_passed = 0;
int g_failed = 0;
int g_pending = 0;
bool g_started_all = false;

void Finish()
{
    if (g_started_all && g_pending == 0)
    {
        std::printf("DONE %d passed, %d failed\n", g_passed, g_failed);
    }
}

__attribute__((format(printf, 2, 3))) void Check(bool ok, const char* format, ...)
{
    char text[512];
    va_list args;
    va_start(args, format);
    std::vsnprintf(text, sizeof(text), format, args);
    va_end(args);
    std::printf("%s %s\n", ok ? "PASS" : "FAIL", text);
    ok ? ++g_passed : ++g_failed;
}

void CheckCode(ErrorCode actual, ErrorCode expected, const char* what)
{
    Check(actual == expected, "%s reports %d (expected %d)", what, static_cast<int>(actual), static_cast<int>(expected));
}

template <typename T>
void CheckFails(const Opal::Expected<T, ErrorCode>& result, ErrorCode expected, const char* what)
{
    CheckCode(result.HasValue() ? ErrorCode::Success : result.GetError(), expected, what);
}

WGPUDevice Device(const Canvas::Context& context)
{
    return context.GetNativeDevice();
}

// Each case runs under an error scope; popping it reports the first error WebGPU raised in the case, if any.
void PushScope(WGPUDevice device)
{
    wgpuDevicePushErrorScope(device, WGPUErrorFilter_Validation);
}

void PopScope(WGPUDevice device, const char* name)
{
    ++g_pending;
    WGPUPopErrorScopeCallbackInfo info = WGPU_POP_ERROR_SCOPE_CALLBACK_INFO_INIT;
    info.mode = WGPUCallbackMode_AllowSpontaneous;
    info.callback = [](WGPUPopErrorScopeStatus, WGPUErrorType type, WGPUStringView message, void* userdata, void*)
    {
        const bool ok = type == WGPUErrorType_NoError;
        Check(ok, "%s raised no WebGPU error%s%.*s", static_cast<const char*>(userdata), ok ? "" : ": ",
              ok ? 0 : static_cast<int>(message.length == WGPU_STRLEN ? 300 : message.length), ok ? "" : message.data);
        --g_pending;
        Finish();
    };
    info.userdata1 = const_cast<char*>(name);
    wgpuDevicePopErrorScope(device, info);
}

// What a read must deliver, kept here so that the callback captures only an index. A blend or an sRGB conversion
// rounds on the GPU, so those reads allow a byte to differ by a tolerance.
struct Expectation
{
    const char* what = nullptr;
    Bytes bytes;
    u8 tolerance = 0;
    /** A byte per byte of bytes, 0 where the read may hold anything; empty to check every byte. */
    Bytes care;
};
Opal::DynamicArray<Expectation> g_expectations;

void Compare(u64 index, Canvas::ReadResult& result)
{
    const Expectation& expected = *g_expectations[index];
    if (!result.HasValue())
    {
        Check(false, "%s: the read failed with %d", expected.what, static_cast<int>(result.GetError()));
        return;
    }
    const Bytes& actual = result.GetValue();
    if (actual.GetSize() != expected.bytes.GetSize())
    {
        Check(false, "%s: read %llu bytes, expected %llu", expected.what, static_cast<unsigned long long>(actual.GetSize()),
              static_cast<unsigned long long>(expected.bytes.GetSize()));
        return;
    }
    for (u64 i = 0; i < actual.GetSize(); ++i)
    {
        if (!expected.care.IsEmpty() && *expected.care[i] == 0)
        {
            continue;
        }
        const int difference = static_cast<int>(*actual[i]) - static_cast<int>(*expected.bytes[i]);
        if (difference > expected.tolerance || -difference > expected.tolerance)
        {
            Check(false, "%s: byte %llu is %u, expected %u", expected.what, static_cast<unsigned long long>(i), *actual[i],
                  *expected.bytes[i]);
            return;
        }
    }
    Check(true, "%s: %llu bytes read back as written", expected.what, static_cast<unsigned long long>(actual.GetSize()));
}

/**
 * Start a read through @p start, which takes the callback, and compare what arrives with @p expected, each byte within
 * @p tolerance.
 */
template <typename Start>
void ExpectRead(const char* what, Bytes expected, const Start& start, u8 tolerance = 0)
{
    const u64 index = g_expectations.GetSize();
    OPAL_VERIFY(g_expectations.PushBack(Expectation{what, std::move(expected), tolerance}) == Opal::ErrorCode::Success, "Out of memory");
    ++g_pending;
    const ErrorCode code = start(Canvas::ReadCallback(
        [index](Canvas::ReadResult result)
        {
            Compare(index, result);
            --g_pending;
            Finish();
        }));
    if (code != ErrorCode::Success)
    {
        Check(false, "%s: the read was refused with %d", what, static_cast<int>(code));
        --g_pending;
    }
}

/** Bytes that differ from one position and one seed to the next. */
Bytes Pattern(u64 size, u32 seed)
{
    Bytes bytes;
    OPAL_VERIFY(bytes.Resize(size) == Opal::ErrorCode::Success, "Out of memory");
    for (u64 i = 0; i < size; ++i)
    {
        *bytes[i] = static_cast<u8>((i * 13 + seed * 29 + 7) & 0xFF);
    }
    return bytes;
}

/**
 * A pattern for a texture of @p format: for a float format each component's top byte is kept to a finite, normal
 * exponent, so that no copy has a NaN or a denormal it might be tempted to change.
 */
Bytes PixelPattern(Canvas::Format format, u64 size, u32 seed)
{
    Bytes bytes = Pattern(size, seed);
    u64 component = 0;
    switch (format)
    {
        case Canvas::Format::R16F:
        case Canvas::Format::RG16F:
        case Canvas::Format::RGBA16F:
            component = 2;
            break;
        case Canvas::Format::R32F:
        case Canvas::Format::RG32F:
        case Canvas::Format::RGBA32F:
            component = 4;
            break;
        default:
            return bytes;
    }
    for (u64 i = component - 1; i < size; i += component)
    {
        *bytes[i] = static_cast<u8>(0x10 + *bytes[i] % 0x30);
    }
    return bytes;
}

Bytes Slice(const Bytes& bytes, u64 offset, u64 size)
{
    Bytes slice;
    OPAL_VERIFY(slice.Resize(size) == Opal::ErrorCode::Success, "Out of memory");
    std::memcpy(slice.GetData(), bytes.GetData() + offset, size);
    return slice;
}

Bytes Repeat(const u8* value, u64 value_size, u64 count)
{
    Bytes bytes;
    OPAL_VERIFY(bytes.Resize(value_size * count) == Opal::ErrorCode::Success, "Out of memory");
    for (u64 i = 0; i < count; ++i)
    {
        std::memcpy(bytes.GetData() + i * value_size, value, value_size);
    }
    return bytes;
}

/** Write @p region (x, y, width, height) of @p source, rows of @p width_of_source pixels, into @p target. */
void Blit(Bytes& target, i32 target_width, const Bytes& source, i32 x, i32 y, i32 width, i32 height, i32 pixel_size)
{
    for (i32 row = 0; row < height; ++row)
    {
        std::memcpy(target.GetData() + ((y + row) * target_width + x) * pixel_size, source.GetData() + row * width * pixel_size,
                    static_cast<u64>(width) * pixel_size);
    }
}

Opal::ArrayView<const u8> View(const Bytes& bytes)
{
    return Opal::ArrayView<const u8>(bytes.GetData(), bytes.GetSize());
}

Canvas::TextureDesc MakeTextureDesc(i32 width, i32 height, Canvas::Format format)
{
    Canvas::TextureDesc desc;
    desc.width = width;
    desc.height = height;
    desc.format = format;
    return desc;
}

struct ColorClear
{
    WGPUTextureView view = nullptr;
    WGPUColor color = {};
};

/** Clear color views, and a depth view to @p depth, in one render pass of the page's own. */
void ClearViews(WGPUDevice device, const ColorClear* colors, u32 color_count, WGPUTextureView depth_view, float depth)
{
    WGPURenderPassColorAttachment attachments[4];
    for (u32 i = 0; i < color_count; ++i)
    {
        attachments[i] = WGPU_RENDER_PASS_COLOR_ATTACHMENT_INIT;
        attachments[i].view = colors[i].view;
        attachments[i].loadOp = WGPULoadOp_Clear;
        attachments[i].storeOp = WGPUStoreOp_Store;
        attachments[i].clearValue = colors[i].color;
    }
    WGPURenderPassDepthStencilAttachment depth_attachment = WGPU_RENDER_PASS_DEPTH_STENCIL_ATTACHMENT_INIT;
    depth_attachment.view = depth_view;
    depth_attachment.depthLoadOp = WGPULoadOp_Clear;
    depth_attachment.depthStoreOp = WGPUStoreOp_Store;
    depth_attachment.depthClearValue = depth;
    WGPURenderPassDescriptor pass_desc = WGPU_RENDER_PASS_DESCRIPTOR_INIT;
    pass_desc.colorAttachmentCount = color_count;
    pass_desc.colorAttachments = attachments;
    pass_desc.depthStencilAttachment = depth_view != nullptr ? &depth_attachment : nullptr;
    WGPUCommandEncoder encoder = wgpuDeviceCreateCommandEncoder(device, nullptr);
    WGPURenderPassEncoder pass = wgpuCommandEncoderBeginRenderPass(encoder, &pass_desc);
    wgpuRenderPassEncoderEnd(pass);
    WGPUCommandBuffer commands = wgpuCommandEncoderFinish(encoder, nullptr);
    wgpuQueueSubmit(wgpuDeviceGetQueue(device), 1, &commands);
    wgpuCommandBufferRelease(commands);
    wgpuRenderPassEncoderRelease(pass);
    wgpuCommandEncoderRelease(encoder);
}

/** A color whose channels are k / 255, which RGBA8 stores as exactly k. */
WGPUColor Unorm8Color(u8 r, u8 g, u8 b, u8 a)
{
    return WGPUColor{r / 255.0, g / 255.0, b / 255.0, a / 255.0};
}

Opal::ScopePtr<Rndr::Application> g_app;
Opal::Ref<Rndr::GenericWindow> g_window;
// Created by the context cases and kept for the page's lifetime; Context has no empty state to start from.
Canvas::Context* g_context = nullptr;

// ---------------------------------------------------------------------------------------------------------------------

void ContextCases()
{
    CheckFails(Canvas::Buffer::Create(Canvas::BufferUsage::Uniform, 16), ErrorCode::NoGraphicsDevice, "a buffer before any context");
    CheckFails(Canvas::Context::CreateContext(nullptr), ErrorCode::InvalidArgument, "a context without a window");
    Canvas::ContextDesc desc;
    desc.color_format = Canvas::Format::RGB8;
    CheckFails(Canvas::Context::CreateContext(g_window.Clone(), desc), ErrorCode::FeatureNotSupported, "an RGB8 canvas");
    desc.color_format = Canvas::Format::SRGB8;
    CheckFails(Canvas::Context::CreateContext(g_window.Clone(), desc), ErrorCode::FeatureNotSupported, "an SRGB8 canvas");
    desc.color_format = Canvas::Format::D32F;
    CheckFails(Canvas::Context::CreateContext(g_window.Clone(), desc), ErrorCode::InvalidArgument, "a D32F canvas");
    desc.color_format = Canvas::Format::RGBA8;
    desc.depth_stencil_format = Canvas::Format::RGBA8;
    CheckFails(Canvas::Context::CreateContext(g_window.Clone(), desc), ErrorCode::InvalidArgument, "an RGBA8 depth buffer");

    {
        auto first = Canvas::Context::CreateContext(g_window.Clone());
        Check(first.HasValue(), "the first context on #canvas is created");
        if (!first.HasValue())
        {
            return;
        }
        Canvas::Context& context = first.GetValue();
        const Rndr::Vector2i size = g_window->GetSize();
        Check(context.IsValid() && context.GetNativeDevice() != nullptr && context.GetNativeSurface() != nullptr,
              "the context holds a device and a surface");
        Check(context.GetWidth() == size.x && context.GetHeight() == size.y, "the context is the window's size, %dx%d (window %dx%d)",
              context.GetWidth(), context.GetHeight(), size.x, size.y);
        const Canvas::Texture& depth = context.GetDepthStencilTexture();
        Check(depth.IsValid() && depth.GetDesc().width == size.x && depth.GetDesc().height == size.y &&
                  depth.GetDesc().format == Canvas::Format::D24S8,
              "the context's depth texture is D24S8 at the window's size");
        CheckFails(Canvas::Context::CreateContext(g_window.Clone()), ErrorCode::FeatureNotSupported, "a second context");
        context.Destroy();
        Check(!context.IsValid(), "a destroyed context is not valid");
    }
    CheckFails(Canvas::Buffer::Create(Canvas::BufferUsage::Uniform, 16), ErrorCode::NoGraphicsDevice,
               "a buffer after the context was destroyed");

    // The context the other cases use, created after the first was destroyed: the device is imported again.
    desc.color_format = Canvas::Format::SRGBA8;
    desc.depth_stencil_format = Canvas::Format::D32F;
    auto second = Canvas::Context::CreateContext(g_window.Clone(), desc);
    Check(second.HasValue(), "a context is created again after the first was destroyed");
    if (!second.HasValue())
    {
        return;
    }
    g_context = new Canvas::Context(std::move(second.GetValue()));
    const WGPUDevice device = Device(*g_context);
    PushScope(device);

    g_context->Resize(37, 21);
    const Canvas::Texture& depth = g_context->GetDepthStencilTexture();
    Check(depth.GetDesc().width == 37 && depth.GetDesc().height == 21 && depth.GetDesc().format == Canvas::Format::D32F,
          "Resize makes a D32F depth texture of the new size");
    WGPUSurfaceTexture surface_texture = WGPU_SURFACE_TEXTURE_INIT;
    wgpuSurfaceGetCurrentTexture(g_context->GetNativeSurface(), &surface_texture);
    const bool got_texture = surface_texture.status == WGPUSurfaceGetCurrentTextureStatus_SuccessOptimal ||
                             surface_texture.status == WGPUSurfaceGetCurrentTextureStatus_SuccessSuboptimal;
    Check(got_texture, "the canvas gives a current texture");
    if (got_texture)
    {
        Check(wgpuTextureGetFormat(surface_texture.texture) == WGPUTextureFormat_RGBA8Unorm, "the canvas is rgba8unorm");
        Check(wgpuTextureGetWidth(surface_texture.texture) == 37 && wgpuTextureGetHeight(surface_texture.texture) == 21,
              "the canvas texture is the size Resize gave, %ux%u", wgpuTextureGetWidth(surface_texture.texture),
              wgpuTextureGetHeight(surface_texture.texture));
        // An SRGBA8 context draws through an sRGB view of the canvas, which the configuration must allow.
        WGPUTextureViewDescriptor view_desc = WGPU_TEXTURE_VIEW_DESCRIPTOR_INIT;
        view_desc.format = WGPUTextureFormat_RGBA8UnormSrgb;
        WGPUTextureView view = wgpuTextureCreateView(surface_texture.texture, &view_desc);
        const ColorClear clear{view, WGPUColor{0.2, 0.4, 0.6, 1.0}};
        ClearViews(device, &clear, 1, nullptr, 0.0f);
        wgpuTextureViewRelease(view);
        wgpuTextureRelease(surface_texture.texture);
    }
    const Rndr::Vector2i size = g_window->GetSize();
    g_context->Resize(size.x, size.y);
    PopScope(device, "the context cases");
}

// ---------------------------------------------------------------------------------------------------------------------

void BufferCases()
{
    const WGPUDevice device = Device(*g_context);
    PushScope(device);
    static Canvas::Buffer storage;
    static Canvas::Buffer clone;
    static Canvas::Buffer odd;
    static Canvas::Buffer odd_clone;
    static Canvas::Buffer offset;

    const Bytes initial = Pattern(40, 1);
    const Bytes updated = Pattern(40, 2);
    storage = std::move(Canvas::Buffer::Create(Canvas::BufferUsage::Storage, 40, 0, View(initial), "storage").GetValue());
    clone = std::move(storage.Clone().GetValue());
    CheckCode(storage.Update(View(updated)), ErrorCode::Success, "updating the buffer after cloning it");
    ExpectRead("a storage buffer after Update", updated.Clone().GetValue(), [](Canvas::ReadCallback callback)
               { return storage.ReadAsync(std::move(callback)); });
    ExpectRead("its clone, made before the update", initial.Clone().GetValue(), [](Canvas::ReadCallback callback)
               { return clone.ReadAsync(std::move(callback)); });

    // WebGPU allocates and copies whole words; a buffer of 6 bytes still reads back as 6.
    const Bytes six = Pattern(6, 3);
    odd = std::move(Canvas::Buffer::Create(Canvas::BufferUsage::Uniform, 6, 0, View(six), "odd").GetValue());
    odd_clone = std::move(odd.Clone().GetValue());
    ExpectRead("a 6-byte uniform buffer", six.Clone().GetValue(), [](Canvas::ReadCallback callback) { return odd.ReadAsync(std::move(callback)); });
    ExpectRead("the 6-byte buffer's clone", six.Clone().GetValue(), [](Canvas::ReadCallback callback)
               { return odd_clone.ReadAsync(std::move(callback)); });

    // Update writes at the buffer's offset, and WebGPU zeroes what was never written.
    const Bytes eight = Pattern(8, 4);
    offset = std::move(Canvas::Buffer::Create(Canvas::BufferUsage::Vertex, 16, 8, {}, "offset").GetValue());
    CheckCode(offset.Update(View(eight)), ErrorCode::Success, "updating a buffer with an offset of 8");
    Bytes expected_offset;
    OPAL_VERIFY(expected_offset.Resize(16) == Opal::ErrorCode::Success, "Out of memory");
    std::memset(expected_offset.GetData(), 0, 8);
    std::memcpy(expected_offset.GetData() + 8, eight.GetData(), 8);
    ExpectRead("a vertex buffer updated at offset 8", std::move(expected_offset), [](Canvas::ReadCallback callback)
               { return offset.ReadAsync(std::move(callback)); });

    CheckCode(storage.Update(View(Pattern(6, 5))), ErrorCode::InvalidArgument, "an update of 6 bytes");
    CheckCode(storage.Update(View(Pattern(44, 5))), ErrorCode::OutOfBounds, "an update larger than the buffer");
    CheckFails(Canvas::Buffer::Create(Canvas::BufferUsage::Uniform, 16, 2), ErrorCode::InvalidArgument, "an offset of 2");
    CheckFails(Canvas::Buffer::Create(Canvas::BufferUsage::Uniform, 0), ErrorCode::InvalidArgument, "a buffer of 0 bytes");
    Canvas::Buffer invalid;
    CheckCode(invalid.ReadAsync(Canvas::ReadCallback([](Canvas::ReadResult) {})), ErrorCode::InvalidArgument, "reading an invalid buffer");
    PopScope(device, "the buffer cases");
}

// ---------------------------------------------------------------------------------------------------------------------

struct FormatCase
{
    Canvas::Format format;
    const char* name;
    i32 pixel_size;
};

constexpr FormatCase k_formats[] = {
    {Canvas::Format::R8, "R8 at 5x3", 1},           {Canvas::Format::RG8, "RG8 at 5x3", 2},
    {Canvas::Format::RGBA8, "RGBA8 at 5x3", 4},     {Canvas::Format::SRGBA8, "SRGBA8 at 5x3", 4},
    {Canvas::Format::R16F, "R16F at 5x3", 2},       {Canvas::Format::RG16F, "RG16F at 5x3", 4},
    {Canvas::Format::RGBA16F, "RGBA16F at 5x3", 8}, {Canvas::Format::R32F, "R32F at 5x3", 4},
    {Canvas::Format::RG32F, "RG32F at 5x3", 8},     {Canvas::Format::RGBA32F, "RGBA32F at 5x3", 16},
};

void TextureCases()
{
    const WGPUDevice device = Device(*g_context);
    PushScope(device);

    // Every pixel format the web keeps, 5 pixels wide so that no row fills the 256 bytes a copy pads it to.
    static Canvas::Texture by_format[sizeof(k_formats) / sizeof(k_formats[0])];
    for (u32 i = 0; i < sizeof(k_formats) / sizeof(k_formats[0]); ++i)
    {
        const FormatCase& format = k_formats[i];
        const Bytes pixels = PixelPattern(format.format, 5 * 3 * format.pixel_size, i);
        auto created = Canvas::Texture::Create(MakeTextureDesc(5, 3, format.format), View(pixels), format.name);
        Check(created.HasValue(), "a %s texture is created", format.name);
        if (!created.HasValue())
        {
            continue;
        }
        by_format[i] = std::move(created.GetValue());
        Canvas::Texture* texture = &by_format[i];
        ExpectRead(format.name, pixels.Clone().GetValue(), [texture](Canvas::ReadCallback callback)
                   { return texture->ReadAsync(0, std::move(callback)); });
    }

    // Mip levels: 8x4 has 4, written whole, then a region of level 1 written over.
    static Canvas::Texture mips;
    Canvas::TextureDesc mip_desc = MakeTextureDesc(8, 4, Canvas::Format::RGBA8);
    mip_desc.use_mips = true;
    mips = std::move(Canvas::Texture::Create(mip_desc, {}, "mips").GetValue());
    Check(mips.GetMipLevelCount() == 4, "an 8x4 texture with mips has 4 levels, has %d", mips.GetMipLevelCount());
    static const char* const k_mip_names[] = {"RGBA8 mip 0 of 8x4", "RGBA8 mip 1 with a region written over",
                                              "RGBA8 mip 2 of 8x4", "RGBA8 mip 3 of 8x4"};
    for (i32 level = 0; level < 4; ++level)
    {
        const i32 width = 8 >> level;
        const i32 height = (4 >> level) > 0 ? 4 >> level : 1;
        Bytes pixels = Pattern(static_cast<u64>(width) * height * 4, 10 + level);
        CheckCode(mips.UpdateRegion(View(pixels), 0, 0, width, height, level), ErrorCode::Success, k_mip_names[level]);
        if (level == 1)
        {
            const Bytes region = Pattern(2 * 1 * 4, 20);
            CheckCode(mips.UpdateRegion(View(region), 1, 1, 2, 1, 1), ErrorCode::Success, "a region of mip 1");
            Blit(pixels, width, region, 1, 1, 2, 1, 4);
        }
        ExpectRead(k_mip_names[level], std::move(pixels), [level](Canvas::ReadCallback callback)
                   { return mips.ReadAsync(level, std::move(callback)); });
    }

    // Layers: three of 4x4 with mips, written whole at creation, then a level and a region written per layer.
    static Canvas::Texture layers;
    static Canvas::Texture layers_clone;
    Canvas::TextureDesc layer_desc = MakeTextureDesc(4, 4, Canvas::Format::RGBA8);
    layer_desc.type = Canvas::TextureType::Texture2DArray;
    layer_desc.array_size = 3;
    layer_desc.use_mips = true;
    const Bytes all_layers = Pattern(4 * 4 * 4 * 3, 30);
    layers = std::move(Canvas::Texture::Create(layer_desc, View(all_layers), "layers").GetValue());
    const Bytes level1 = Pattern(2 * 2 * 4, 31);
    CheckCode(layers.UpdateLayer(View(level1), 2, 1), ErrorCode::Success, "UpdateLayer of layer 2, mip 1");
    const Bytes region = Pattern(2 * 2 * 4, 32);
    CheckCode(layers.UpdateLayerRegion(View(region), 1, 1, 1, 2, 2, 0), ErrorCode::Success, "UpdateLayerRegion of layer 1");
    Bytes layer1 = Slice(all_layers, 64, 64);
    Blit(layer1, 4, region, 1, 1, 2, 2, 4);
    ExpectRead("array layer 0, mip 0, from the initial data", Slice(all_layers, 0, 64), [](Canvas::ReadCallback callback)
               { return layers.ReadLayerAsync(0, 0, std::move(callback)); });
    ExpectRead("array layer 1, mip 0, with a region written over", layer1.Clone().GetValue(), [](Canvas::ReadCallback callback)
               { return layers.ReadLayerAsync(1, 0, std::move(callback)); });
    ExpectRead("array layer 2, mip 0, from the initial data", Slice(all_layers, 128, 64), [](Canvas::ReadCallback callback)
               { return layers.ReadLayerAsync(2, 0, std::move(callback)); });
    ExpectRead("array layer 2, mip 1, from UpdateLayer", level1.Clone().GetValue(), [](Canvas::ReadCallback callback)
               { return layers.ReadLayerAsync(2, 1, std::move(callback)); });
    layers_clone = std::move(layers.Clone().GetValue());
    ExpectRead("the array's clone, layer 1", std::move(layer1), [](Canvas::ReadCallback callback)
               { return layers_clone.ReadLayerAsync(1, 0, std::move(callback)); });

    // A cube map of RGBA16F, its six faces written at creation.
    static Canvas::Texture cube;
    Canvas::TextureDesc cube_desc = MakeTextureDesc(2, 2, Canvas::Format::RGBA16F);
    cube_desc.type = Canvas::TextureType::CubeMap;
    const Bytes faces = PixelPattern(Canvas::Format::RGBA16F, 2 * 2 * 8 * 6, 40);
    cube = std::move(Canvas::Texture::Create(cube_desc, View(faces), "cube").GetValue());
    static const char* const k_face_names[] = {"cube face +X", "cube face -X", "cube face +Y", "cube face -Y", "cube face +Z", "cube face -Z"};
    for (i32 face = 0; face < 6; ++face)
    {
        ExpectRead(k_face_names[face], Slice(faces, face * 32, 32), [face](Canvas::ReadCallback callback)
                   { return cube.ReadLayerAsync(face, 0, std::move(callback)); });
    }

    // What the web refuses, and what no texture allows.
    CheckFails(Canvas::Texture::Create(MakeTextureDesc(4, 4, Canvas::Format::RGB8)), ErrorCode::FeatureNotSupported, "an RGB8 texture");
    CheckFails(Canvas::Texture::Create(MakeTextureDesc(4, 4, Canvas::Format::SRGB8)), ErrorCode::FeatureNotSupported, "an SRGB8 texture");
    CheckFails(Canvas::Texture::Create(MakeTextureDesc(4, 4, Canvas::Format::Float3)), ErrorCode::InvalidArgument, "a Float3 texture");
    Canvas::TextureDesc refused = MakeTextureDesc(4, 4, Canvas::Format::RGBA8);
    refused.wrap_v = Canvas::TextureWrap::Border;
    CheckFails(Canvas::Texture::Create(refused), ErrorCode::FeatureNotSupported, "TextureWrap::Border");
    refused.wrap_v = Canvas::TextureWrap::MirrorOnce;
    CheckFails(Canvas::Texture::Create(refused), ErrorCode::FeatureNotSupported, "TextureWrap::MirrorOnce");
    refused = MakeTextureDesc(4, 4, Canvas::Format::RGBA8);
    refused.sample_count = 2;
    CheckFails(Canvas::Texture::Create(refused), ErrorCode::FeatureNotSupported, "a sample count of 2");
    refused.sample_count = 4;
    refused.type = Canvas::TextureType::Texture2DArray;
    refused.array_size = 2;
    CheckFails(Canvas::Texture::Create(refused), ErrorCode::FeatureNotSupported, "a multi-sample array");
    refused = MakeTextureDesc(4, 2, Canvas::Format::RGBA8);
    refused.type = Canvas::TextureType::CubeMap;
    CheckFails(Canvas::Texture::Create(refused), ErrorCode::InvalidArgument, "a cube map of 4x2 faces");
    CheckFails(Canvas::Texture::Create(MakeTextureDesc(0, 4, Canvas::Format::RGBA8)), ErrorCode::InvalidArgument, "a texture 0 wide");
    CheckFails(Canvas::Texture::Create(MakeTextureDesc(4, 4, Canvas::Format::D32F), View(Pattern(64, 1))), ErrorCode::FeatureNotSupported,
               "initial data for D32F");
    CheckFails(Canvas::Texture::Create(MakeTextureDesc(4, 4, Canvas::Format::RGBA8), View(Pattern(63, 1))), ErrorCode::InvalidArgument,
               "initial data one byte short");

    static Canvas::Texture multisample;
    Canvas::TextureDesc multisample_desc = MakeTextureDesc(4, 4, Canvas::Format::RGBA8);
    multisample_desc.sample_count = 4;
    auto multisample_result = Canvas::Texture::Create(multisample_desc);
    Check(multisample_result.HasValue(), "a 4-sample texture is created");
    if (multisample_result.HasValue())
    {
        multisample = std::move(multisample_result.GetValue());
        CheckCode(multisample.ReadAsync(0, Canvas::ReadCallback([](Canvas::ReadResult) {})), ErrorCode::InvalidArgument,
                  "reading a 4-sample texture");
        CheckFails(multisample.Clone(), ErrorCode::FeatureNotSupported, "cloning a 4-sample texture");
    }
    static Canvas::Texture depth24;
    depth24 = std::move(Canvas::Texture::Create(MakeTextureDesc(4, 4, Canvas::Format::D24S8)).GetValue());
    CheckCode(depth24.ReadAsync(0, Canvas::ReadCallback([](Canvas::ReadResult) {})), ErrorCode::FeatureNotSupported, "reading D24S8");
    static Canvas::Texture depth32;
    depth32 = std::move(Canvas::Texture::Create(MakeTextureDesc(4, 4, Canvas::Format::D32F)).GetValue());
    CheckCode(depth32.Update(View(Pattern(64, 1))), ErrorCode::FeatureNotSupported, "updating D32F");
    CheckFails(by_format[2].Read(0), ErrorCode::FeatureNotSupported, "the synchronous Read");
    CheckFails(layers.ReadLayer(0, 0), ErrorCode::FeatureNotSupported, "the synchronous ReadLayer");
    CheckCode(mips.ReadAsync(4, Canvas::ReadCallback([](Canvas::ReadResult) {})), ErrorCode::OutOfBounds, "reading mip 4 of 4");
    CheckCode(layers.ReadAsync(0, Canvas::ReadCallback([](Canvas::ReadResult) {})), ErrorCode::InvalidArgument, "ReadAsync on an array");
    CheckCode(layers.ReadLayerAsync(3, 0, Canvas::ReadCallback([](Canvas::ReadResult) {})), ErrorCode::OutOfBounds, "reading layer 3 of 3");
    CheckCode(mips.UpdateLayer(View(Pattern(128, 1)), 0, 0), ErrorCode::InvalidArgument, "UpdateLayer on a Texture2D");
    PopScope(device, "the texture cases");
}

// ---------------------------------------------------------------------------------------------------------------------

void RenderTargetCases()
{
    const WGPUDevice device = Device(*g_context);
    PushScope(device);

    // Two color attachments of different formats and a D32F depth, owned by the render target and cleared together.
    static Canvas::RenderTarget owned;
    static Canvas::RenderTarget owned_clone;
    Canvas::RenderTargetDesc owned_desc;
    owned_desc.AddColor(6, 4, Canvas::Format::RGBA8).AddColor(6, 4, Canvas::Format::RGBA16F).SetDepthStencil(6, 4, Canvas::Format::D32F);
    auto owned_result = Canvas::RenderTarget::Create(owned_desc, "owned");
    Check(owned_result.HasValue(), "a render target of RGBA8, RGBA16F and D32F is created");
    if (owned_result.HasValue())
    {
        owned = std::move(owned_result.GetValue());
        Check(owned.IsValid() && owned.GetWidth() == 6 && owned.GetHeight() == 4 && owned.GetColorAttachmentCount() == 2,
              "it is valid, 6x4, with two color attachments");
        const ColorClear clears[] = {{owned.GetColorAttachmentView(0), Unorm8Color(51, 102, 153, 255)},
                                     {owned.GetColorAttachmentView(1), WGPUColor{0.5, -2.0, 1024.0, 0.25}}};
        ClearViews(device, clears, 2, owned.GetDepthStencilAttachmentView(), 0.375f);
        const u8 rgba8[] = {51, 102, 153, 255};
        // 0.5, -2, 1024 and 0.25 as halves, little-endian.
        const u8 rgba16f[] = {0x00, 0x38, 0x00, 0xC0, 0x00, 0x64, 0x00, 0x34};
        const float depth_value = 0.375f;
        ExpectRead("an owned RGBA8 attachment, cleared", Repeat(rgba8, 4, 24), [](Canvas::ReadCallback callback)
                   { return owned.GetColorAttachment(0).ReadAsync(0, std::move(callback)); });
        ExpectRead("an owned RGBA16F attachment, cleared", Repeat(rgba16f, 8, 24), [](Canvas::ReadCallback callback)
                   { return owned.GetColorAttachment(1).ReadAsync(0, std::move(callback)); });
        ExpectRead("an owned D32F attachment, cleared to 0.375", Repeat(reinterpret_cast<const u8*>(&depth_value), 4, 24),
                   [](Canvas::ReadCallback callback) { return owned.GetDepthStencilAttachment().ReadAsync(0, std::move(callback)); });
        auto clone_result = owned.Clone();
        Check(clone_result.HasValue(), "the render target is cloned");
        if (clone_result.HasValue())
        {
            owned_clone = std::move(clone_result.GetValue());
            Check(owned_clone.IsValid() && owned_clone.GetColorAttachmentView(0) != owned.GetColorAttachmentView(0),
                  "the clone has views of its own");
            ExpectRead("the clone's RGBA8 attachment, copied from the cleared one", Repeat(rgba8, 4, 24), [](Canvas::ReadCallback callback)
                       { return owned_clone.GetColorAttachment(0).ReadAsync(0, std::move(callback)); });
        }
    }

    // One mip level of one layer of a texture the caller owns: the clear reaches that and nothing else.
    static Canvas::Texture array;
    static Canvas::RenderTarget into_layer;
    Canvas::TextureDesc array_desc = MakeTextureDesc(8, 8, Canvas::Format::RGBA8);
    array_desc.type = Canvas::TextureType::Texture2DArray;
    array_desc.array_size = 3;
    array_desc.use_mips = true;
    const Bytes level0 = Pattern(8 * 8 * 4 * 3, 50);
    array = std::move(Canvas::Texture::Create(array_desc, View(level0), "array").GetValue());
    const Bytes level1_layer0 = Pattern(4 * 4 * 4, 51);
    const Bytes level1_layer1 = Pattern(4 * 4 * 4, 52);
    CheckCode(array.UpdateLayer(View(level1_layer0), 0, 1), ErrorCode::Success, "writing layer 0, mip 1");
    CheckCode(array.UpdateLayer(View(level1_layer1), 1, 1), ErrorCode::Success, "writing layer 1, mip 1");
    Canvas::RenderTargetDesc layer_desc;
    layer_desc.AddColor(array, 1, 1);
    auto layer_result = Canvas::RenderTarget::Create(layer_desc, "into layer");
    Check(layer_result.HasValue(), "a render target on layer 1, mip 1 of an array is created");
    if (layer_result.HasValue())
    {
        into_layer = std::move(layer_result.GetValue());
        Check(into_layer.GetWidth() == 4 && into_layer.GetHeight() == 4 && into_layer.IsColorAttachmentExternal(0),
              "it is 4x4, and its attachment is the caller's");
        const ColorClear clear{into_layer.GetColorAttachmentView(0), Unorm8Color(10, 20, 30, 40)};
        ClearViews(device, &clear, 1, nullptr, 0.0f);
        const u8 cleared[] = {10, 20, 30, 40};
        ExpectRead("layer 1, mip 1, cleared through the render target", Repeat(cleared, 4, 16), [](Canvas::ReadCallback callback)
                   { return array.ReadLayerAsync(1, 1, std::move(callback)); });
        ExpectRead("layer 0, mip 1, left alone", level1_layer0.Clone().GetValue(), [](Canvas::ReadCallback callback)
                   { return array.ReadLayerAsync(0, 1, std::move(callback)); });
        ExpectRead("layer 1, mip 0, left alone", Slice(level0, 256, 256), [](Canvas::ReadCallback callback)
                   { return array.ReadLayerAsync(1, 0, std::move(callback)); });
    }

    // One face of a cube map.
    static Canvas::Texture cube;
    static Canvas::RenderTarget into_face;
    Canvas::TextureDesc cube_desc = MakeTextureDesc(4, 4, Canvas::Format::RGBA8);
    cube_desc.type = Canvas::TextureType::CubeMap;
    cube = std::move(Canvas::Texture::Create(cube_desc, {}, "cube target").GetValue());
    Canvas::RenderTargetDesc face_desc;
    face_desc.AddColor(cube, 0, 3);
    into_face = std::move(Canvas::RenderTarget::Create(face_desc, "into face").GetValue());
    const ColorClear face_clear{into_face.GetColorAttachmentView(0), Unorm8Color(200, 150, 100, 50)};
    ClearViews(device, &face_clear, 1, nullptr, 0.0f);
    const u8 face_color[] = {200, 150, 100, 50};
    const u8 zero[] = {0, 0, 0, 0};
    ExpectRead("cube face -Y, cleared through the render target", Repeat(face_color, 4, 16), [](Canvas::ReadCallback callback)
               { return cube.ReadLayerAsync(3, 0, std::move(callback)); });
    ExpectRead("cube face +Y, left alone", Repeat(zero, 4, 16), [](Canvas::ReadCallback callback)
               { return cube.ReadLayerAsync(2, 0, std::move(callback)); });

    Canvas::RenderTargetDesc refused;
    refused.AddColor(array);
    CheckFails(Canvas::RenderTarget::Create(refused), ErrorCode::FeatureNotSupported, "rendering into every layer at once");
    refused = Canvas::RenderTargetDesc{};
    refused.AddColor(array, 0, 3);
    CheckFails(Canvas::RenderTarget::Create(refused), ErrorCode::OutOfBounds, "layer 3 of 3");
    refused = Canvas::RenderTargetDesc{};
    refused.AddColor(array, 4, 0);
    CheckFails(Canvas::RenderTarget::Create(refused), ErrorCode::OutOfBounds, "mip 4 of 4");
    refused = Canvas::RenderTargetDesc{};
    refused.AddColor(4, 4).AddColor(8, 8);
    CheckFails(Canvas::RenderTarget::Create(refused), ErrorCode::InvalidArgument, "attachments of two sizes");
    CheckFails(Canvas::RenderTarget::Create(Canvas::RenderTargetDesc{}), ErrorCode::InvalidArgument, "no attachments");
    PopScope(device, "the render target cases");
}

// ---------------------------------------------------------------------------------------------------------------------

void MeshCases()
{
    const WGPUDevice device = Device(*g_context);
    PushScope(device);
    Canvas::VertexLayout layout;
    layout.Add(Canvas::Attrib::Position, Canvas::Format::Float3);
    layout.Add(Canvas::Attrib::UV, Canvas::Format::Float2);

    static Canvas::Mesh mesh;
    static Canvas::Mesh clone;
    static Canvas::Mesh growing;
    const Bytes vertices = Pattern(3 * 20, 60);
    const u32 indices[] = {0, 1, 2};
    const Bytes index_bytes = Bytes::Create(reinterpret_cast<const u8*>(indices), sizeof(indices)).GetValue();
    mesh = std::move(Canvas::Mesh::Create(layout, View(vertices), View(index_bytes), "mesh").GetValue());
    Check(mesh.IsValid() && mesh.GetVertexCount() == 3 && mesh.GetIndexCount() == 3, "a mesh of 3 vertices and 3 indices");
    ExpectRead("the mesh's vertex buffer", vertices.Clone().GetValue(), [](Canvas::ReadCallback callback)
               { return mesh.GetVertexBuffer().ReadAsync(std::move(callback)); });
    ExpectRead("the mesh's index buffer", index_bytes.Clone().GetValue(), [](Canvas::ReadCallback callback)
               { return mesh.GetIndexBuffer().ReadAsync(std::move(callback)); });
    clone = std::move(mesh.Clone().GetValue());
    ExpectRead("its clone's vertex buffer", vertices.Clone().GetValue(), [](Canvas::ReadCallback callback)
               { return clone.GetVertexBuffer().ReadAsync(std::move(callback)); });

    // A mesh filled by Append and sent by Upload.
    growing = std::move(Canvas::Mesh::Create(layout, 6, 6, "growing").GetValue());
    const Bytes first = Pattern(2 * 20, 61);
    const Bytes second = Pattern(1 * 20, 62);
    growing.Append(View(first), View(index_bytes));
    growing.Append(View(second), View(index_bytes));
    growing.Upload();
    Check(growing.GetVertexCount() == 3 && growing.GetIndexCount() == 6, "Append counts 3 vertices and 6 indices");
    Bytes expected;
    OPAL_VERIFY(expected.Resize(6 * 20) == Opal::ErrorCode::Success, "Out of memory");
    std::memset(expected.GetData(), 0, expected.GetSize());
    std::memcpy(expected.GetData(), first.GetData(), first.GetSize());
    std::memcpy(expected.GetData() + first.GetSize(), second.GetData(), second.GetSize());
    ExpectRead("a mesh's vertex buffer after Append and Upload", std::move(expected), [](Canvas::ReadCallback callback)
               { return growing.GetVertexBuffer().ReadAsync(std::move(callback)); });

    CheckFails(Canvas::Mesh::Create(layout, View(Pattern(30, 1)), View(index_bytes)), ErrorCode::InvalidArgument,
               "vertex data that is not a whole number of vertices");
    PopScope(device, "the mesh cases");
}

// ---------------------------------------------------------------------------------------------------------------------
// Drawing. Every expected image is worked out on the CPU from where pixel centers fall: WebGPU's clip space has y up
// and puts NDC y = +1 on row 0, so row r of a target H high has its center at y = 1 - (r + 0.5) * 2 / H. No shape's
// edge passes through a center, so no case depends on the rasterizer's tie rule.

namespace Baked = Rndr::Test::Baked::WebCanvasTest;

constexpr i32 k_size = 8;

struct Rgba8
{
    u8 r = 0;
    u8 g = 0;
    u8 b = 0;
    u8 a = 255;
};

constexpr Rgba8 k_black{0, 0, 0, 255};
constexpr Rgba8 k_red{255, 0, 0, 255};
constexpr Rgba8 k_green{0, 255, 0, 255};
constexpr Rgba8 k_blue{0, 0, 255, 255};
constexpr Rgba8 k_yellow{255, 255, 0, 255};
constexpr Rgba8 k_gray{51, 102, 153, 255};

Rndr::Vector4f ToFloat(Rgba8 color)
{
    return Rndr::Vector4f(color.r / 255.0f, color.g / 255.0f, color.b / 255.0f, color.a / 255.0f);
}

u8 ToUnorm8(float value)
{
    value = value < 0.0f ? 0.0f : (value > 1.0f ? 1.0f : value);
    return static_cast<u8>(std::lround(value * 255.0f));
}

/** What an sRGB view stores for a linear value. */
u8 EncodeSrgb8(float linear)
{
    const float encoded = linear <= 0.0031308f ? linear * 12.92f : 1.055f * std::pow(linear, 1.0f / 2.4f) - 0.055f;
    return ToUnorm8(encoded);
}

u8 ToSrgb8(u8 linear_byte)
{
    return EncodeSrgb8(linear_byte / 255.0f);
}

struct Image
{
    i32 width = k_size;
    i32 height = k_size;
    Bytes bytes;

    /** A byte per byte, 0 for the pixels the comparison skips; empty until DontCare is first called. */
    Bytes care;

    Image(i32 w, i32 h, Rgba8 fill) : width(w), height(h)
    {
        OPAL_VERIFY(bytes.Resize(static_cast<u64>(w) * h * 4) == Opal::ErrorCode::Success, "Out of memory");
        for (i32 i = 0; i < w * h; ++i)
        {
            Set(i % w, i / w, fill);
        }
    }

    void Set(i32 x, i32 row, Rgba8 color)
    {
        u8* pixel = bytes.GetData() + (static_cast<u64>(row) * width + x) * 4;
        pixel[0] = color.r;
        pixel[1] = color.g;
        pixel[2] = color.b;
        pixel[3] = color.a;
    }

    /** Skip the pixel in the comparison: one whose value the rasterizer may round either way. */
    void DontCare(i32 x, i32 row)
    {
        if (care.IsEmpty())
        {
            OPAL_VERIFY(care.Resize(bytes.GetSize()) == Opal::ErrorCode::Success, "Out of memory");
            std::memset(care.GetData(), 1, care.GetSize());
        }
        std::memset(care.GetData() + (static_cast<u64>(row) * width + x) * 4, 0, 4);
    }

    float CenterX(i32 x) const { return (static_cast<float>(x) + 0.5f) * 2.0f / static_cast<float>(width) - 1.0f; }
    float CenterY(i32 row) const { return 1.0f - (static_cast<float>(row) + 0.5f) * 2.0f / static_cast<float>(height); }

    /** Paint where a pixel center is inside the rectangle, in NDC. */
    void PaintRect(float x0, float y0, float x1, float y1, Rgba8 color)
    {
        for (i32 row = 0; row < height; ++row)
        {
            for (i32 x = 0; x < width; ++x)
            {
                if (CenterX(x) > x0 && CenterX(x) < x1 && CenterY(row) > y0 && CenterY(row) < y1)
                {
                    Set(x, row, color);
                }
            }
        }
    }

    /** Paint where a pixel center is inside the triangle, in NDC, whichever way it winds. */
    void PaintTriangle(const float (&a)[2], const float (&b)[2], const float (&c)[2], Rgba8 color)
    {
        const auto edge = [](const float (&p)[2], const float (&q)[2], float x, float y)
        { return (q[0] - p[0]) * (y - p[1]) - (q[1] - p[1]) * (x - p[0]); };
        for (i32 row = 0; row < height; ++row)
        {
            for (i32 x = 0; x < width; ++x)
            {
                const float e0 = edge(a, b, CenterX(x), CenterY(row));
                const float e1 = edge(b, c, CenterX(x), CenterY(row));
                const float e2 = edge(c, a, CenterX(x), CenterY(row));
                if ((e0 > 0 && e1 > 0 && e2 > 0) || (e0 < 0 && e1 < 0 && e2 < 0))
                {
                    Set(x, row, color);
                }
            }
        }
    }
};

struct Vertex
{
    float x, y, z, u, v;
};

Canvas::VertexLayout MakeLayout()
{
    Canvas::VertexLayout layout;
    layout.Add(Canvas::Attrib::Position, Canvas::Format::Float3);
    layout.Add(Canvas::Attrib::UV, Canvas::Format::Float2);
    return layout;
}

Canvas::Mesh* NewMesh(const Vertex* vertices, u64 vertex_count, const u32* indices, u64 index_count, const char* name)
{
    auto mesh = Canvas::Mesh::Create(MakeLayout(), Opal::ArrayView<const u8>(reinterpret_cast<const u8*>(vertices), vertex_count * sizeof(Vertex)),
                                     Opal::ArrayView<const u8>(reinterpret_cast<const u8*>(indices), index_count * sizeof(u32)), name);
    return new Canvas::Mesh(std::move(mesh.GetValue()));
}

/** A rectangle in NDC at depth z, wound counter-clockwise, with uv (0, 0) at its top left. */
Canvas::Mesh* NewQuad(float x0, float y0, float x1, float y1, float z, const char* name)
{
    const Vertex vertices[] = {{x0, y0, z, 0, 1}, {x1, y0, z, 1, 1}, {x1, y1, z, 1, 0}, {x0, y1, z, 0, 0}};
    const u32 indices[] = {0, 1, 2, 0, 2, 3};
    return NewMesh(vertices, 4, indices, 6, name);
}

Canvas::RenderTarget* NewTarget(bool with_depth, const char* name)
{
    Canvas::RenderTargetDesc desc;
    desc.AddColor(k_size, k_size, Canvas::Format::RGBA8);
    if (with_depth)
    {
        desc.SetDepthStencil(k_size, k_size, Canvas::Format::D32F);
    }
    return new Canvas::RenderTarget(std::move(Canvas::RenderTarget::Create(desc, name).GetValue()));
}

Canvas::Shader* g_shader = nullptr;
Canvas::Buffer* g_instance_colors = nullptr;
Canvas::Texture* g_texture_a = nullptr;
Canvas::Texture* g_texture_b = nullptr;

Baked::DrawConstants Constants(Rgba8 color, u32 mode = 0, float instance_offset_x = 0.0f)
{
    Baked::DrawConstants constants{};
    constants.color = ToFloat(color);
    constants.instance_offset = Rndr::Vector4f(instance_offset_x, 0, 0, 0);
    constants.mode = mode;
    return constants;
}

/** A brush on the test shader with every binding set, so that only what a case changes differs. */
Canvas::Brush* NewBrush(const Canvas::BrushDesc& desc, const char* name, const Baked::DrawConstants& constants)
{
    auto* brush = new Canvas::Brush(desc, name);
    const bool ok = brush->SetShader(*g_shader) == ErrorCode::Success && brush->Set(Baked::k_constants, constants) == ErrorCode::Success &&
                    brush->Set(Baked::k_instance_colors, *g_instance_colors) == ErrorCode::Success &&
                    brush->Set(Baked::k_albedo, *g_texture_a) == ErrorCode::Success;
    if (!ok)
    {
        Check(false, "brush '%s' takes the shader and its bindings", name);
    }
    return brush;
}

void ExpectTarget(const char* what, const Canvas::RenderTarget& target, const Image& expected, u8 tolerance = 0)
{
    const Canvas::RenderTarget* pointer = &target;
    const u64 index = g_expectations.GetSize();
    ExpectRead(what, expected.bytes.Clone().GetValue(), [pointer](Canvas::ReadCallback callback)
               { return pointer->GetColorAttachment(0).ReadAsync(0, std::move(callback)); }, tolerance);
    g_expectations[index]->care = expected.care.Clone().GetValue();
}

/** Read the canvas's current texture back, which the page copies itself since the canvas is no Canvas::Texture. */
void ExpectCanvas(const char* what, const Canvas::Context& context, const Image& expected, u8 tolerance)
{
    WGPUSurfaceTexture surface_texture = WGPU_SURFACE_TEXTURE_INIT;
    wgpuSurfaceGetCurrentTexture(context.GetNativeSurface(), &surface_texture);
    const u32 width = wgpuTextureGetWidth(surface_texture.texture);
    const u32 height = wgpuTextureGetHeight(surface_texture.texture);
    const u32 padded_row = (width * 4 + 255) / 256 * 256;
    const WGPUDevice device = context.GetNativeDevice();

    struct Pending
    {
        WGPUBuffer buffer;
        u64 index;
        u32 width;
        u32 height;
        u32 padded_row;
    };
    WGPUBufferDescriptor buffer_desc = WGPU_BUFFER_DESCRIPTOR_INIT;
    buffer_desc.size = static_cast<u64>(padded_row) * height;
    buffer_desc.usage = WGPUBufferUsage_CopyDst | WGPUBufferUsage_MapRead;
    auto* pending = new Pending{wgpuDeviceCreateBuffer(device, &buffer_desc), g_expectations.GetSize(), width, height, padded_row};
    OPAL_VERIFY(g_expectations.PushBack(Expectation{what, expected.bytes.Clone().GetValue(), tolerance, expected.care.Clone().GetValue()}) == Opal::ErrorCode::Success, "Out of memory");
    ++g_pending;

    WGPUTexelCopyTextureInfo source = WGPU_TEXEL_COPY_TEXTURE_INFO_INIT;
    source.texture = surface_texture.texture;
    WGPUTexelCopyBufferInfo destination = WGPU_TEXEL_COPY_BUFFER_INFO_INIT;
    destination.buffer = pending->buffer;
    destination.layout.bytesPerRow = padded_row;
    destination.layout.rowsPerImage = height;
    const WGPUExtent3D extent{width, height, 1};
    WGPUCommandEncoder encoder = wgpuDeviceCreateCommandEncoder(device, nullptr);
    wgpuCommandEncoderCopyTextureToBuffer(encoder, &source, &destination, &extent);
    WGPUCommandBuffer commands = wgpuCommandEncoderFinish(encoder, nullptr);
    wgpuQueueSubmit(wgpuDeviceGetQueue(device), 1, &commands);
    wgpuCommandBufferRelease(commands);
    wgpuCommandEncoderRelease(encoder);
    wgpuTextureRelease(surface_texture.texture);

    WGPUBufferMapCallbackInfo callback = WGPU_BUFFER_MAP_CALLBACK_INFO_INIT;
    callback.mode = WGPUCallbackMode_AllowSpontaneous;
    callback.userdata1 = pending;
    callback.callback = [](WGPUMapAsyncStatus status, WGPUStringView, void* userdata, void*)
    {
        auto* read = static_cast<Pending*>(userdata);
        Canvas::ReadResult result(ErrorCode::GraphicsAPIError);
        if (status == WGPUMapAsyncStatus_Success)
        {
            const auto* mapped = static_cast<const u8*>(wgpuBufferGetConstMappedRange(read->buffer, 0, static_cast<u64>(read->padded_row) * read->height));
            Bytes bytes;
            OPAL_VERIFY(bytes.Resize(static_cast<u64>(read->width) * read->height * 4) == Opal::ErrorCode::Success, "Out of memory");
            for (u32 row = 0; row < read->height; ++row)
            {
                std::memcpy(bytes.GetData() + row * read->width * 4, mapped + row * read->padded_row, read->width * 4);
            }
            result = Canvas::ReadResult(std::move(bytes));
        }
        Compare(read->index, result);
        wgpuBufferRelease(read->buffer);
        delete read;
        --g_pending;
        Finish();
    };
    wgpuBufferMapAsync(pending->buffer, WGPUMapMode_Read, 0, buffer_desc.size, callback);
}

constexpr float k_tri_a[2] = {-1.0f, -1.0f};
constexpr float k_tri_b[2] = {1.1f, -1.0f};
constexpr float k_tri_c[2] = {-1.0f, 1.1f};

void DrawCases()
{
    const WGPUDevice device = Device(*g_context);
    PushScope(device);

    // What every case draws with.
    auto shader = Canvas::Shader::FromBaked(Baked::k_shader, "web canvas test");
    Check(shader.HasValue(), "Shader::FromBaked makes the test shader");
    if (!shader.HasValue())
    {
        PopScope(device, "the draw cases");
        return;
    }
    g_shader = new Canvas::Shader(std::move(shader.GetValue()));
    Check(g_shader->GetVertexLayout().GetAttributeCount() == 2 && g_shader->GetVertexLayout().GetStride() == 20 &&
              g_shader->GetBindGroupCount() == 1,
          "its vertex layout is position and uv, 20 bytes, and its bindings one group");
    const Rndr::BakedShader no_code{};
    CheckFails(Canvas::Shader::FromBaked(no_code), ErrorCode::InvalidArgument, "a baked shader with no code");

    const Rgba8 instance_rgba[] = {{200, 40, 10, 255}, {30, 220, 60, 255}, {90, 10, 230, 255}};
    Rndr::Vector4f instance_colors[3];
    for (u32 i = 0; i < 3; ++i)
    {
        instance_colors[i] = ToFloat(instance_rgba[i]);
    }
    g_instance_colors = new Canvas::Buffer(std::move(
        Canvas::Buffer::Create(Canvas::BufferUsage::Storage, sizeof(instance_colors), 0,
                               Opal::ArrayView<const u8>(reinterpret_cast<const u8*>(instance_colors), sizeof(instance_colors)), "instance colors")
            .GetValue()));
    const Rgba8 texels_a[] = {{250, 0, 0, 255}, {0, 250, 0, 255}, {0, 0, 250, 255}, {250, 250, 0, 255}};
    const Rgba8 texels_b[] = {{10, 20, 30, 255}, {40, 50, 60, 255}, {70, 80, 90, 255}, {100, 110, 120, 255}};
    Canvas::TextureDesc texture_desc = MakeTextureDesc(2, 2, Canvas::Format::RGBA8);
    texture_desc.min_filter = Canvas::TextureFilter::Nearest;
    texture_desc.mag_filter = Canvas::TextureFilter::Nearest;
    g_texture_a = new Canvas::Texture(std::move(
        Canvas::Texture::Create(texture_desc, Opal::ArrayView<const u8>(reinterpret_cast<const u8*>(texels_a), sizeof(texels_a)), "a")
            .GetValue()));
    g_texture_b = new Canvas::Texture(std::move(
        Canvas::Texture::Create(texture_desc, Opal::ArrayView<const u8>(reinterpret_cast<const u8*>(texels_b), sizeof(texels_b)), "b")
            .GetValue()));

    const Vertex triangle_vertices[] = {{k_tri_a[0], k_tri_a[1], 0.5f, 0, 1}, {k_tri_b[0], k_tri_b[1], 0.5f, 1, 1}, {k_tri_c[0], k_tri_c[1], 0.5f, 0, 0}};
    const u32 triangle_indices[] = {0, 1, 2};
    Canvas::Mesh* triangle = NewMesh(triangle_vertices, 3, triangle_indices, 3, "triangle");
    Canvas::Mesh* fullscreen = NewQuad(-1, -1, 1, 1, 0.5f, "fullscreen");
    Canvas::Mesh* column = NewQuad(-1, -1, -0.5f, 1, 0.5f, "column");
    const Canvas::BrushDesc plain;
    Canvas::DrawList list;

    // An indexed triangle in a uniform color.
    {
        Canvas::RenderTarget* target = NewTarget(false, "triangle target");
        Canvas::Brush* brush = NewBrush(plain, "uniform color", Constants(k_gray));
        list.SetRenderTarget(*target);
        list.Clear(ToFloat(k_black));
        list.Draw(*triangle, *brush);
        list.Execute();
        Image expected(k_size, k_size, k_black);
        expected.PaintTriangle(k_tri_a, k_tri_b, k_tri_c, k_gray);
        ExpectTarget("an indexed triangle's coverage, in the uniform color", *target, expected);
    }

    // Three instances side by side, each colored from the storage buffer by its instance index.
    {
        Canvas::RenderTarget* target = NewTarget(false, "instance target");
        Canvas::Brush* brush = NewBrush(plain, "per instance", Constants(k_gray, 1, 0.75f));
        list.SetRenderTarget(*target);
        list.Clear(ToFloat(k_black));
        list.DrawInstanced(*column, *brush, 3);
        list.Execute();
        Image expected(k_size, k_size, k_black);
        for (u32 i = 0; i < 3; ++i)
        {
            expected.PaintRect(-1.0f + 0.75f * static_cast<float>(i), -1, -0.5f + 0.75f * static_cast<float>(i), 1, instance_rgba[i]);
        }
        ExpectTarget("three instances, each in its color from the storage buffer", *target, expected);
    }

    // A sampled texture, then another set on the same brush: its bind group has to be made again.
    {
        Canvas::RenderTarget* target = NewTarget(false, "texture target");
        Canvas::Brush* brush = NewBrush(plain, "textured", Constants(k_gray, 2));
        const auto quadrants = [](const Rgba8 (&texels)[4])
        {
            Image image(k_size, k_size, k_black);
            for (i32 row = 0; row < k_size; ++row)
            {
                for (i32 x = 0; x < k_size; ++x)
                {
                    image.Set(x, row, texels[(row / 4) * 2 + x / 4]);
                }
            }
            return image;
        };
        list.SetRenderTarget(*target);
        list.Draw(*fullscreen, *brush);
        list.Execute();
        ExpectTarget("a 2x2 texture sampled over the target, texel row 0 on top", *target, quadrants(texels_a));
        CheckCode(brush->Set(Baked::k_albedo, *g_texture_b), ErrorCode::Success, "setting another texture on the brush");
        list.SetRenderTarget(*target);
        list.Draw(*fullscreen, *brush);
        list.Execute();
        ExpectTarget("the texture set after the first draw", *target, quadrants(texels_b));
    }

    // Each blend mode in a column of its own, cut out by the brush's scissor, over a known destination.
    {
        Canvas::RenderTarget* target = NewTarget(false, "blend target");
        const Rgba8 source{153, 51, 102, 128};
        const Rgba8 destination{102, 153, 51, 204};
        const Canvas::BlendMode modes[] = {Canvas::BlendMode::None, Canvas::BlendMode::Alpha, Canvas::BlendMode::Additive,
                                           Canvas::BlendMode::Multiply};
        list.SetRenderTarget(*target);
        list.Clear(ToFloat(destination));
        Image expected(k_size, k_size, destination);
        const Rndr::Vector4f s = ToFloat(source);
        const Rndr::Vector4f d = ToFloat(destination);
        for (i32 i = 0; i < 4; ++i)
        {
            Canvas::BrushDesc desc;
            desc.blend_mode = modes[i];
            desc.scissor_test = true;
            desc.scissor_x = i * 2;
            desc.scissor_y = 0;
            desc.scissor_width = 2;
            desc.scissor_height = k_size;
            list.Draw(*fullscreen, *NewBrush(desc, "blend", Constants(source)));
            const float sv[4] = {s.x, s.y, s.z, s.w};
            const float dv[4] = {d.x, d.y, d.z, d.w};
            u8 out[4];
            for (i32 c = 0; c < 4; ++c)
            {
                switch (modes[i])
                {
                    case Canvas::BlendMode::Alpha:
                        out[c] = ToUnorm8(sv[c] * s.w + dv[c] * (1.0f - s.w));
                        break;
                    case Canvas::BlendMode::Additive:
                        out[c] = ToUnorm8(sv[c] + dv[c]);
                        break;
                    case Canvas::BlendMode::Multiply:
                        out[c] = ToUnorm8(sv[c] * dv[c]);
                        break;
                    default:
                        out[c] = ToUnorm8(sv[c]);
                        break;
                }
            }
            for (i32 row = 0; row < k_size; ++row)
            {
                expected.Set(i * 2, row, Rgba8{out[0], out[1], out[2], out[3]});
                expected.Set(i * 2 + 1, row, Rgba8{out[0], out[1], out[2], out[3]});
            }
        }
        list.Execute();
        ExpectTarget("None, Alpha, Additive and Multiply, a column each", *target, expected, 1);
    }

    // Depth: a test that passes and fails by half, a draw that tests and does not write, and the depth read back.
    {
        Canvas::RenderTarget* target = NewTarget(true, "depth target");
        Canvas::BrushDesc test_and_write;
        test_and_write.depth_test = true;
        test_and_write.depth_write = true;
        test_and_write.depth_compare = Canvas::CompareFunc::Less;
        Canvas::BrushDesc test_only = test_and_write;
        test_only.depth_write = false;
        Canvas::Mesh* left_near = NewQuad(-1, -1, 0, 1, 0.25f, "left at 0.25");
        Canvas::Mesh* full_04 = NewQuad(-1, -1, 1, 1, 0.4f, "full at 0.4");
        Canvas::Mesh* full_01 = NewQuad(-1, -1, 1, 1, 0.1f, "full at 0.1");
        Canvas::Mesh* full_0375 = NewQuad(-1, -1, 1, 1, 0.375f, "full at 0.375");
        list.SetRenderTarget(*target);
        list.Clear(ToFloat(k_black), 0.5f);
        list.Draw(*left_near, *NewBrush(test_and_write, "red at 0.25", Constants(k_red)));
        list.Draw(*full_04, *NewBrush(test_and_write, "green at 0.4", Constants(k_green)));
        list.Draw(*full_01, *NewBrush(test_only, "blue at 0.1, unwritten", Constants(k_blue)));
        list.Draw(*full_0375, *NewBrush(test_and_write, "yellow at 0.375", Constants(k_yellow)));
        list.Execute();
        Image expected(k_size, k_size, k_blue);
        expected.PaintRect(0, -1, 1, 1, k_yellow);
        ExpectTarget("depth: blue where 0.375 lost to 0.25, yellow where it beat 0.4", *target, expected);
        Bytes depth;
        OPAL_VERIFY(depth.Resize(k_size * k_size * 4) == Opal::ErrorCode::Success, "Out of memory");
        for (i32 row = 0; row < k_size; ++row)
        {
            for (i32 x = 0; x < k_size; ++x)
            {
                const float value = x < k_size / 2 ? 0.25f : 0.375f;
                std::memcpy(depth.GetData() + (row * k_size + x) * 4, &value, 4);
            }
        }
        const Canvas::RenderTarget* pointer = target;
        ExpectRead("the depth written: 0.25 on the left, 0.375 on the right, none by the unwritten draw", std::move(depth),
                   [pointer](Canvas::ReadCallback callback) { return pointer->GetDepthStencilAttachment().ReadAsync(0, std::move(callback)); });
    }

    // Culling: a counter-clockwise triangle on the left and a clockwise one on the right, in NDC.
    {
        const float left_a[2] = {-1, -1};
        const float left_b[2] = {0, -1};
        const float left_c[2] = {-1, 1};
        const float right_a[2] = {0, -1};
        const float right_b[2] = {1, 1};
        const float right_c[2] = {1, -1};
        const Vertex vertices[] = {{left_a[0], left_a[1], 0.5f, 0, 0},   {left_b[0], left_b[1], 0.5f, 0, 0},   {left_c[0], left_c[1], 0.5f, 0, 0},
                                   {right_a[0], right_a[1], 0.5f, 0, 0}, {right_b[0], right_b[1], 0.5f, 0, 0}, {right_c[0], right_c[1], 0.5f, 0, 0}};
        const u32 indices[] = {0, 1, 2, 3, 4, 5};
        Canvas::Mesh* pair = NewMesh(vertices, 6, indices, 6, "a triangle of each winding");
        struct CullCase
        {
            Canvas::CullMode cull;
            Canvas::WindingOrder winding;
            bool left;
            bool right;
            const char* name;
        };
        static const CullCase k_cases[] = {
            {Canvas::CullMode::Back, Canvas::WindingOrder::CCW, true, false, "Back culling with CCW in front keeps the CCW triangle"},
            {Canvas::CullMode::Back, Canvas::WindingOrder::CW, false, true, "Back culling with CW in front keeps the CW triangle"},
            {Canvas::CullMode::Front, Canvas::WindingOrder::CCW, false, true, "Front culling with CCW in front keeps the CW triangle"},
            {Canvas::CullMode::None, Canvas::WindingOrder::CCW, true, true, "no culling keeps both"},
        };
        for (const CullCase& cull_case : k_cases)
        {
            Canvas::RenderTarget* target = NewTarget(false, "cull target");
            Canvas::BrushDesc desc;
            desc.cull_mode = cull_case.cull;
            desc.winding_order = cull_case.winding;
            list.SetRenderTarget(*target);
            list.Clear(ToFloat(k_black));
            list.Draw(*pair, *NewBrush(desc, "culling", Constants(k_green)));
            list.Execute();
            Image expected(k_size, k_size, k_black);
            if (cull_case.left)
            {
                expected.PaintTriangle(left_a, left_b, left_c, k_green);
            }
            if (cull_case.right)
            {
                expected.PaintTriangle(right_a, right_b, right_c, k_green);
            }
            ExpectTarget(cull_case.name, *target, expected);
        }
    }

    // A viewport and a scissor, both from the lower-left corner as on the desktop.
    {
        Canvas::RenderTarget* target = NewTarget(false, "viewport target");
        Canvas::BrushDesc scissored;
        scissored.scissor_test = true;
        scissored.scissor_x = 4;
        scissored.scissor_y = 0;
        scissored.scissor_width = 4;
        scissored.scissor_height = 2;
        list.SetRenderTarget(*target);
        list.Clear(ToFloat(k_black));
        list.SetViewport(0, 0, 4, 4);
        list.Draw(*fullscreen, *NewBrush(plain, "into the viewport", Constants(k_red)));
        list.SetViewport(0, 0, k_size, k_size);
        list.Draw(*fullscreen, *NewBrush(scissored, "into the scissor", Constants(k_green)));
        list.Execute();
        Image expected(k_size, k_size, k_black);
        expected.PaintRect(-1, -1, 0, 0, k_red);
        expected.PaintRect(0, -1, 1, -0.5f, k_green);
        ExpectTarget("the viewport (0, 0, 4, 4) is the lower-left quarter, the scissor (4, 0, 4, 2) the bottom right rows", *target,
                     expected);
    }

    // A clear after a draw ends the pass and clears in the next one.
    {
        Canvas::RenderTarget* target = NewTarget(false, "clear target");
        Canvas::Mesh* corner = NewQuad(-1, 0.5f, -0.5f, 1, 0.5f, "top-left corner");
        list.SetRenderTarget(*target);
        list.Clear(ToFloat(k_red));
        list.Draw(*triangle, *NewBrush(plain, "drawn then cleared", Constants(k_green)));
        list.ClearColor(ToFloat(k_blue));
        list.Draw(*corner, *NewBrush(plain, "after the clear", Constants(k_yellow)));
        list.Execute();
        Image expected(k_size, k_size, k_blue);
        expected.PaintRect(-1, 0.5f, -0.5f, 1, k_yellow);
        ExpectTarget("a clear after a draw covers it, and the draw after the clear stays", *target, expected);
    }

    // A brush that leaves a binding unset, and a wireframe brush: both draws are skipped, and the clear stays.
    {
        Canvas::RenderTarget* target = NewTarget(false, "skipped target");
        auto* unset = new Canvas::Brush(plain, "texture and storage unset");
        CheckCode(unset->SetShader(*g_shader), ErrorCode::Success, "SetShader on a brush");
        CheckCode(unset->Set(Baked::k_constants, Constants(k_red)), ErrorCode::Success, "setting the constants alone");
        Canvas::Brush* wireframe = NewBrush(plain, "wireframe", Constants(k_green));
        wireframe->SetFillMode(Canvas::FillMode::Wireframe);
        list.SetRenderTarget(*target);
        list.Clear(ToFloat(k_gray));
        list.Draw(*fullscreen, *unset);
        list.Draw(*fullscreen, *wireframe);
        list.Execute();
        ExpectTarget("draws with an unset binding or in wireframe are skipped", *target, Image(k_size, k_size, k_gray));

        CheckCode(unset->Set(Rndr::UniformSlot<Baked::DrawConstants>{0, 1}, Constants(k_red)), ErrorCode::InvalidArgument,
                  "a uniform slot on the storage buffer's binding");
        CheckCode(unset->Set(Rndr::UniformSlot<Baked::DrawConstants>{0, 9}, Constants(k_red)), ErrorCode::InvalidArgument,
                  "a uniform slot on a binding the shader does not have");
        CheckCode(unset->Set(Baked::k_instance_colors, *g_instance_colors), ErrorCode::Success, "the storage buffer on its slot");
        auto uniform_buffer = Canvas::Buffer::Create(Canvas::BufferUsage::Uniform, 48);
        CheckCode(unset->Set(Baked::k_instance_colors, uniform_buffer.GetValue()), ErrorCode::InvalidArgument,
                  "a uniform buffer on the storage slot");
        Canvas::TextureDesc cube_desc = MakeTextureDesc(2, 2, Canvas::Format::RGBA8);
        cube_desc.type = Canvas::TextureType::CubeMap;
        auto cube = Canvas::Texture::Create(cube_desc);
        CheckCode(unset->Set(Baked::k_albedo, cube.GetValue()), ErrorCode::InvalidArgument, "a cube map on a Sampler2D");
        Canvas::Brush no_shader;
        CheckCode(no_shader.Set(Baked::k_constants, Constants(k_red)), ErrorCode::InvalidArgument, "setting a slot on a brush with no shader");
    }

    // The canvas: an sRGB context stores what it is given sRGB-encoded.
    {
        list.SetRenderTarget(*g_context);
        list.Clear(ToFloat(k_gray));
        list.Draw(*triangle, *NewBrush(plain, "on the canvas", Constants(k_red)));
        list.Execute();
        const Rndr::Vector2i size = g_window->GetSize();
        const Rgba8 gray_srgb{ToSrgb8(k_gray.r), ToSrgb8(k_gray.g), ToSrgb8(k_gray.b), 255};
        Image expected(size.x, size.y, gray_srgb);
        expected.PaintTriangle(k_tri_a, k_tri_b, k_tri_c, k_red);
        ExpectCanvas("the canvas, through its sRGB view, at the window's size", *g_context, expected, 1);
    }
    PopScope(device, "the draw cases");
}

// ---------------------------------------------------------------------------------------------------------------------
// Blits, mip levels and compute. Blit regions are from the lower-left corner, so on the web the region (x, y, w, h) of a
// texture H high is rows H - y - h to H - y - 1 counted from the first.

/** The pixel at @p x, @p row of an image @p width wide, as a color. */
Rgba8 PixelAt(const Bytes& bytes, i32 width, i32 x, i32 row)
{
    const u8* pixel = bytes.GetData() + (static_cast<u64>(row) * width + x) * 4;
    return Rgba8{pixel[0], pixel[1], pixel[2], pixel[3]};
}

Canvas::Texture* NewPatternTexture(i32 width, i32 height, Canvas::Format format, u32 seed, Bytes& out_pixels, bool use_mips = false,
                                   i32 layers = 1)
{
    out_pixels = Pattern(static_cast<u64>(width) * height * 4 * layers, seed);
    Canvas::TextureDesc desc = MakeTextureDesc(width, height, format);
    desc.use_mips = use_mips;
    if (layers > 1)
    {
        desc.type = Canvas::TextureType::Texture2DArray;
        desc.array_size = layers;
    }
    return new Canvas::Texture(std::move(Canvas::Texture::Create(desc, View(out_pixels), "pattern").GetValue()));
}

/** The next level of an RGBA8 or SRGBA8 image: each pixel the average of four, in linear light for sRGB. */
Bytes BoxDown(const Bytes& level, i32 width, i32 height, bool srgb)
{
    const auto decode = [srgb](u8 value)
    {
        const float v = value / 255.0f;
        if (!srgb)
        {
            return v;
        }
        return v <= 0.04045f ? v / 12.92f : std::pow((v + 0.055f) / 1.055f, 2.4f);
    };
    const i32 next_width = width / 2;
    const i32 next_height = height / 2;
    Bytes next;
    OPAL_VERIFY(next.Resize(static_cast<u64>(next_width) * next_height * 4) == Opal::ErrorCode::Success, "Out of memory");
    for (i32 row = 0; row < next_height; ++row)
    {
        for (i32 x = 0; x < next_width; ++x)
        {
            for (i32 c = 0; c < 4; ++c)
            {
                float sum = 0.0f;
                for (i32 dy = 0; dy < 2; ++dy)
                {
                    for (i32 dx = 0; dx < 2; ++dx)
                    {
                        const u8 value = *level[(static_cast<u64>(row * 2 + dy) * width + (x * 2 + dx)) * 4 + c];
                        sum += c == 3 ? value / 255.0f : decode(value);
                    }
                }
                const float average = sum / 4.0f;
                *next[(static_cast<u64>(row) * next_width + x) * 4 + c] = srgb && c != 3 ? EncodeSrgb8(average) : ToUnorm8(average);
            }
        }
    }
    return next;
}

void BlitCases()
{
    const WGPUDevice device = Device(*g_context);
    PushScope(device);
    Canvas::DrawList list;

    Bytes pixels8;
    Bytes pixels4;
    Canvas::Texture* texture8 = NewPatternTexture(8, 8, Canvas::Format::RGBA8, 70, pixels8);
    Canvas::Texture* texture4 = NewPatternTexture(4, 4, Canvas::Format::RGBA8, 71, pixels4);

    // One size and one format: a copy.
    {
        Canvas::RenderTarget* target = NewTarget(false, "copy target");
        list.Blit(*texture8, *target);
        list.Execute();
        Image expected(k_size, k_size, k_black);
        expected.bytes = pixels8.Clone().GetValue();
        ExpectTarget("a blit of one size is a copy, byte for byte", *target, expected);
    }
    // Up by two with Nearest, and down by two with Linear, which averages each 2x2.
    {
        Canvas::RenderTarget* up = NewTarget(false, "nearest target");
        list.Blit(*texture4, *up, Canvas::TextureFilter::Nearest);
        list.Execute();
        Image expected(k_size, k_size, k_black);
        for (i32 row = 0; row < k_size; ++row)
        {
            for (i32 x = 0; x < k_size; ++x)
            {
                expected.Set(x, row, PixelAt(pixels4, 4, x / 2, row / 2));
            }
        }
        ExpectTarget("4x4 to 8x8 with Nearest, each texel a 2x2 block", *up, expected);

        Canvas::RenderTargetDesc down_desc;
        down_desc.AddColor(4, 4, Canvas::Format::RGBA8);
        auto* down = new Canvas::RenderTarget(std::move(Canvas::RenderTarget::Create(down_desc, "linear target").GetValue()));
        list.Blit(*texture8, *down, Canvas::TextureFilter::Linear);
        list.Execute();
        Image averaged(4, 4, k_black);
        averaged.bytes = BoxDown(pixels8, 8, 8, false);
        ExpectTarget("8x8 to 4x4 with Linear, each pixel the average of four", *down, averaged, 1);
    }
    // Regions from the lower-left corner, one copied and one stretched, after a clear in the same list.
    {
        Canvas::RenderTarget* target = NewTarget(false, "region target");
        list.SetRenderTarget(*target);
        list.Clear(ToFloat(k_black));
        list.Blit(*texture8, 0, 0, 4, 4, *target, 4, 4, 4, 4);
        list.Blit(*texture8, 0, 4, 4, 4, *target, 0, 0, 8, 4, Canvas::TextureFilter::Nearest);
        list.Execute();
        Image expected(k_size, k_size, k_black);
        for (i32 row = 0; row < 4; ++row)
        {
            for (i32 x = 0; x < 4; ++x)
            {
                // The source's lower-left quarter, rows 4 to 7, to the destination's upper-right one, rows 0 to 3.
                expected.Set(4 + x, row, PixelAt(pixels8, 8, x, 4 + row));
            }
        }
        for (i32 row = 4; row < 8; ++row)
        {
            for (i32 x = 0; x < 8; ++x)
            {
                // The source's upper-left quarter, stretched twice as wide over the destination's lower half.
                expected.Set(x, row, PixelAt(pixels8, 8, x / 2, row - 4));
            }
        }
        ExpectTarget("a region copied from the lower left to the upper right, and one stretched along the bottom", *target, expected);
    }
    // A render target's attachment as the source, copied and stretched.
    {
        Canvas::RenderTarget* source = NewTarget(false, "source target");
        Canvas::RenderTarget* copied = NewTarget(false, "copied target");
        Canvas::RenderTarget* corner = NewTarget(false, "corner target");
        list.SetRenderTarget(*source);
        list.Clear(ToFloat(k_yellow));
        list.SetRenderTarget(*corner);
        list.Clear(ToFloat(k_black));
        list.Blit(*source, *copied);
        list.Blit(*source, 0, 0, k_size, k_size, *corner, 0, 0, 2, 2, Canvas::TextureFilter::Linear);
        list.Execute();
        ExpectTarget("a render target blitted into another of its size", *copied, Image(k_size, k_size, k_yellow));
        Image expected(k_size, k_size, k_black);
        expected.PaintRect(-1, -1, -0.5f, -0.5f, k_yellow);
        ExpectTarget("a render target shrunk into the lower-left 2x2", *corner, expected);
    }
    // Into the canvas, stretched with Nearest and written through its sRGB view.
    {
        list.Blit(*texture4, *g_context, Canvas::TextureFilter::Nearest);
        list.Execute();
        const Rndr::Vector2i size = g_window->GetSize();
        Image expected(size.x, size.y, k_black);
        for (i32 row = 0; row < size.y; ++row)
        {
            for (i32 x = 0; x < size.x; ++x)
            {
                const Rgba8 texel = PixelAt(pixels4, 4, x * 4 / size.x, row * 4 / size.y);
                expected.Set(x, row, Rgba8{ToSrgb8(texel.r), ToSrgb8(texel.g), ToSrgb8(texel.b), texel.a});
            }
        }
        ExpectCanvas("a 4x4 texture stretched over the canvas, sRGB-encoded", *g_context, expected, 1);
    }
    // Refused, and logged: nothing happens and WebGPU raises nothing.
    {
        Canvas::RenderTarget* target = NewTarget(false, "refused target");
        list.SetRenderTarget(*target);
        list.Clear(ToFloat(k_gray));
        list.Blit(*texture8, 0, 0, 9, 8, *target, 0, 0, 8, 8);
        list.Blit(*texture8, 0, 0, 0, 8, *target, 0, 0, 8, 8);
        list.Execute();
        ExpectTarget("blits of a region outside the texture or of no size are skipped", *target, Image(k_size, k_size, k_gray));
    }
    PopScope(device, "the blit cases");
}

// A triangle drawn into a 4-sample target and resolved by a blit. WebGPU fixes where the four samples of a pixel lie, so
// each pixel resolves to the share of them the triangle covers: 0, a quarter, a half, three quarters or all of its
// color, averaged in linear light for SRGBA8.
void MultisampleCases()
{
    const WGPUDevice device = Device(*g_context);
    PushScope(device);
    constexpr float k_sample_positions[4][2] = {{0.375f, 0.125f}, {0.875f, 0.375f}, {0.125f, 0.625f}, {0.625f, 0.875f}};
    const Vertex vertices[] = {{k_tri_a[0], k_tri_a[1], 0.5f, 0, 1}, {k_tri_b[0], k_tri_b[1], 0.5f, 1, 1}, {k_tri_c[0], k_tri_c[1], 0.5f, 0, 0}};
    const u32 indices[] = {0, 1, 2};
    Canvas::Mesh* triangle = NewMesh(vertices, 3, indices, 3, "multisample triangle");
    Canvas::Brush* brush = NewBrush(Canvas::BrushDesc{.cull_mode = Canvas::CullMode::None}, "multisample triangle", Constants(k_red));

    // The share of a pixel's samples inside the triangle, with samples given from the pixel's top-left corner.
    const auto covered = [&](i32 x, i32 row, i32 width, i32 height)
    {
        i32 inside = 0;
        for (const auto& sample : k_sample_positions)
        {
            const float ndc_x = (static_cast<float>(x) + sample[0]) / static_cast<float>(width) * 2.0f - 1.0f;
            const float ndc_y = 1.0f - (static_cast<float>(row) + sample[1]) / static_cast<float>(height) * 2.0f;
            const auto edge = [](const float (&p)[2], const float (&q)[2], float px, float py)
            { return (q[0] - p[0]) * (py - p[1]) - (q[1] - p[1]) * (px - p[0]); };
            const float e0 = edge(k_tri_a, k_tri_b, ndc_x, ndc_y);
            const float e1 = edge(k_tri_b, k_tri_c, ndc_x, ndc_y);
            const float e2 = edge(k_tri_c, k_tri_a, ndc_x, ndc_y);
            if ((e0 > 0 && e1 > 0 && e2 > 0) || (e0 < 0 && e1 < 0 && e2 < 0))
            {
                ++inside;
            }
        }
        return static_cast<float>(inside) / 4.0f;
    };

    // Into another render target, RGBA8.
    {
        Canvas::TextureDesc color_desc = MakeTextureDesc(k_size, k_size, Canvas::Format::RGBA8);
        color_desc.sample_count = 4;
        Canvas::RenderTargetDesc msaa_desc;
        msaa_desc.AddColor(color_desc);
        auto* msaa = new Canvas::RenderTarget(std::move(Canvas::RenderTarget::Create(msaa_desc, "4-sample target").GetValue()));
        Canvas::RenderTarget* resolved = NewTarget(false, "resolved target");
        Canvas::DrawList list;
        list.SetRenderTarget(*msaa);
        list.Clear(ToFloat(k_black));
        list.Draw(*triangle, *brush);
        list.Blit(*msaa, *resolved);
        list.Execute();

        Image expected(k_size, k_size, k_black);
        bool has_partial = false;
        for (i32 row = 0; row < k_size; ++row)
        {
            for (i32 x = 0; x < k_size; ++x)
            {
                const float share = covered(x, row, k_size, k_size);
                has_partial = has_partial || (share > 0.0f && share < 1.0f);
                expected.Set(x, row, Rgba8{ToUnorm8(share), 0, 0, 255});
            }
        }
        Check(has_partial, "the triangle's edge leaves pixels partly covered, which only multi-sampling resolves to a share");
        ExpectTarget("a 4-sample RGBA8 triangle resolves to each pixel's covered share of its samples", *resolved, expected, 1);
    }

    // Into the canvas, from an SRGBA8 target of its size and format: samples average in linear light, then encode.
    {
        const Rndr::Vector2i size = g_window->GetSize();
        Canvas::TextureDesc color_desc = MakeTextureDesc(size.x, size.y, g_context->GetColorFormat());
        color_desc.sample_count = 4;
        Canvas::RenderTargetDesc msaa_desc;
        msaa_desc.AddColor(color_desc);
        auto* msaa = new Canvas::RenderTarget(std::move(Canvas::RenderTarget::Create(msaa_desc, "4-sample canvas-sized target").GetValue()));
        Canvas::DrawList list;
        list.SetRenderTarget(*msaa);
        list.Clear(ToFloat(k_black));
        list.Draw(*triangle, *brush);
        list.Blit(*msaa, *g_context);
        list.Execute();

        Image expected(size.x, size.y, k_black);
        for (i32 row = 0; row < size.y; ++row)
        {
            for (i32 x = 0; x < size.x; ++x)
            {
                expected.Set(x, row, Rgba8{EncodeSrgb8(covered(x, row, size.x, size.y)), 0, 0, 255});
            }
        }
        ExpectCanvas("a 4-sample SRGBA8 triangle resolves into the canvas, averaged in linear light", *g_context, expected, 1);
    }
    PopScope(device, "the multi-sample cases");
}

void MipCases()
{
    const WGPUDevice device = Device(*g_context);
    PushScope(device);
    static const char* const k_rgba8_names[] = {"", "RGBA8 mip 1, the average of four of mip 0", "RGBA8 mip 2, of mip 1",
                                                "RGBA8 mip 3, of mip 2"};
    static const char* const k_srgb_names[] = {"", "SRGBA8 mip 1, averaged in linear light", "SRGBA8 mip 2", "SRGBA8 mip 3"};
    for (const bool srgb : {false, true})
    {
        Bytes level;
        Canvas::Texture* texture = NewPatternTexture(8, 8, srgb ? Canvas::Format::SRGBA8 : Canvas::Format::RGBA8, srgb ? 81 : 80, level, true);
        i32 width = 8;
        for (i32 mip = 1; mip < 4; ++mip)
        {
            level = BoxDown(level, width, width, srgb);
            width /= 2;
            ExpectRead((srgb ? k_srgb_names : k_rgba8_names)[mip], level.Clone().GetValue(),
                       [texture, mip](Canvas::ReadCallback callback) { return texture->ReadAsync(mip, std::move(callback)); }, 1);
        }
    }
    // Every layer of an array gets its own levels.
    Bytes layers;
    Canvas::Texture* array = NewPatternTexture(4, 4, Canvas::Format::RGBA8, 82, layers, true, 2);
    const Bytes layer1_mip1 = BoxDown(Slice(layers, 64, 64), 4, 4, false);
    ExpectRead("array layer 1, mip 1, from layer 1", layer1_mip1.Clone().GetValue(),
               [array](Canvas::ReadCallback callback) { return array->ReadLayerAsync(1, 1, std::move(callback)); }, 1);
    ExpectRead("array layer 1, mip 2", BoxDown(layer1_mip1, 2, 2, false),
               [array](Canvas::ReadCallback callback) { return array->ReadLayerAsync(1, 2, std::move(callback)); }, 1);

    // Sampled, a texture 64 texels across drawn over 8 pixels reads its level 3 with the desc's default level of detail
    // clamp. With nearest filters each pixel is one texel of that level.
    Bytes base;
    Canvas::TextureDesc minified_desc = MakeTextureDesc(64, 64, Canvas::Format::RGBA8);
    minified_desc.use_mips = true;
    minified_desc.min_filter = Canvas::TextureFilter::Nearest;
    minified_desc.mag_filter = Canvas::TextureFilter::Nearest;
    minified_desc.mip_map_filter = Canvas::TextureFilter::Nearest;
    base = Pattern(64 * 64 * 4, 83);
    auto* minified = new Canvas::Texture(std::move(Canvas::Texture::Create(minified_desc, View(base), "minified").GetValue()));
    Bytes level3 = BoxDown(BoxDown(BoxDown(base, 64, 64, false), 32, 32, false), 16, 16, false);
    Canvas::RenderTarget* target = NewTarget(false, "minified target");
    Canvas::Mesh* quad = NewQuad(-1, -1, 1, 1, 0.5f, "minified quad");
    Canvas::Brush* brush = NewBrush(Canvas::BrushDesc{}, "minified", Constants(k_black, 2));
    CheckCode(brush->Set(Baked::k_albedo, *minified), ErrorCode::Success, "binding the minified texture");
    Canvas::DrawList list;
    list.SetRenderTarget(*target);
    list.Clear(ToFloat(k_black));
    list.Draw(*quad, *brush);
    list.Execute();
    Image expected(k_size, k_size, k_black);
    expected.bytes = std::move(level3);
    ExpectTarget("a texture 64 texels across over 8 pixels samples its level 3", *target, expected, 1);
    PopScope(device, "the mip cases");
}

// FromEquirectangular's face when the caller leaves it to the image: the smallest power of two at least its width over
// pi. The images are written to emscripten's in-memory file system.
void EquirectangularCases()
{
    struct FaceCase
    {
        i32 width;
        i32 height;
        i32 face_size;
        i32 expected;
        const char* what;
    };
    constexpr FaceCase k_cases[] = {
        {200, 100, 0, 64, "a 200x100 image gets 64-texel faces, 200 / pi being 63.7"},
        {256, 128, 0, 128, "a 256x128 image gets 128-texel faces, 256 / pi being 81.5"},
        {256, 128, 16, 16, "a face size given is kept"},
    };
    for (const FaceCase& face_case : k_cases)
    {
        auto bitmap = Rndr::Bitmap::Create(face_case.width, face_case.height, 1, Rndr::PixelFormat::R8G8B8A8_UNORM);
        const Opal::StringUtf8 path = Opal::StringUtf8::Create("/tmp/equirectangular.png").GetValue();
        if (!bitmap.HasValue() || !Rndr::File::SaveImage(bitmap.GetValue(), path))
        {
            Check(false, "%s: the image is written", face_case.what);
            continue;
        }
        auto cube = Canvas::Texture::FromEquirectangular(path, face_case.face_size);
        Check(cube.HasValue() && cube.GetValue().GetDesc().width == face_case.expected &&
                  cube.GetValue().GetDesc().height == face_case.expected,
              "%s (got %d)", face_case.what, cube.HasValue() ? cube.GetValue().GetDesc().width : -1);
    }
}

// Arithmetic for colors and vectors worked out on the CPU.

struct F3
{
    float x = 0;
    float y = 0;
    float z = 0;
};

F3 operator+(F3 a, F3 b)
{
    return {a.x + b.x, a.y + b.y, a.z + b.z};
}
F3 operator-(F3 a, F3 b)
{
    return {a.x - b.x, a.y - b.y, a.z - b.z};
}
F3 operator*(F3 a, float s)
{
    return {a.x * s, a.y * s, a.z * s};
}
F3 operator*(F3 a, F3 b)
{
    return {a.x * b.x, a.y * b.y, a.z * b.z};
}
float Dot(F3 a, F3 b)
{
    return a.x * b.x + a.y * b.y + a.z * b.z;
}
F3 Normalize(F3 a)
{
    return a * (1.0f / std::sqrt(Dot(a, a)));
}
float Saturate(float value)
{
    return value < 0.0f ? 0.0f : (value > 1.0f ? 1.0f : value);
}
float Clamp(float value, float low, float high)
{
    return value < low ? low : (value > high ? high : value);
}

Rgba8 ToRgba8(F3 color, float alpha)
{
    return Rgba8{ToUnorm8(color.x), ToUnorm8(color.y), ToUnorm8(color.z), ToUnorm8(alpha)};
}

/** The sRGB transfer functions and the ACES fit, as the Canvas shaders have them. */
F3 DecodeSrgb(F3 c)
{
    const auto decode = [](float v) { return v <= 0.04045f ? v / 12.92f : std::pow((v + 0.055f) / 1.055f, 2.4f); };
    return {decode(c.x), decode(c.y), decode(c.z)};
}

F3 EncodeSrgb(F3 c)
{
    const auto encode = [](float v)
    {
        v = Saturate(v);
        return v <= 0.0031308f ? v * 12.92f : 1.055f * std::pow(v, 1.0f / 2.4f) - 0.055f;
    };
    return {encode(c.x), encode(c.y), encode(c.z)};
}

F3 ToneMapAces(F3 x)
{
    const auto curve = [](float v) { return Saturate((v * (2.51f * v + 0.03f)) / (v * (2.43f * v + 0.59f) + 0.14f)); };
    return {curve(x.x), curve(x.y), curve(x.z)};
}

/** What an RGBA8 target holds for a linear color the shader encodes on the way out. */
Rgba8 Shown(F3 linear, float alpha)
{
    return ToRgba8(EncodeSrgb(linear), alpha);
}

// ---------------------------------------------------------------------------------------------------------------------
// The shape and grid renderers, on the WebGPU projection. ShapeRenderer projects window pixels from the lower-left
// corner over the whole context, so its cases draw on the canvas, where the pixel in row r of a canvas H high has its
// center at y = H - r - 0.5.

void RendererCases()
{
    const WGPUDevice device = Device(*g_context);
    PushScope(device);
    Canvas::DrawList list;
    const Rndr::Vector2i size = g_window->GetSize();
    const Rgba8 gray_srgb{ToSrgb8(k_gray.r), ToSrgb8(k_gray.g), ToSrgb8(k_gray.b), 255};
    const auto window_y = [&size](i32 row) { return static_cast<float>(size.y - row) - 0.5f; };
    const auto window_x = [](i32 x) { return static_cast<float>(x) + 0.5f; };

    auto shape_result = Canvas::ShapeRenderer::Create(Opal::Ref<Canvas::Context>(g_context));
    Check(shape_result.HasValue(), "ShapeRenderer is created from its baked shader");
    if (shape_result.HasValue())
    {
        auto* shapes = new Canvas::ShapeRenderer(std::move(shape_result.GetValue()));
        shapes->BeginFrame();
        shapes->DrawRect(Rndr::Point2f(4, 4), Rndr::Vector2f(12, 8), ToFloat(k_red));
        shapes->DrawLine(Rndr::Point2f(20, 30), Rndr::Point2f(60, 30), ToFloat(k_green), 4);
        shapes->DrawTriangle(Rndr::Point2f(30, 4), Rndr::Point2f(50, 4), Rndr::Point2f(30, 20), ToFloat(k_blue));
        shapes->DrawCircle(Rndr::Point2f(12, 32), 6, ToFloat(k_yellow));
        list.SetRenderTarget(*g_context);
        list.Clear(ToFloat(k_gray));
        shapes->Render(list);
        list.Execute();

        Image expected(size.x, size.y, gray_srgb);
        for (i32 row = 0; row < size.y; ++row)
        {
            for (i32 x = 0; x < size.x; ++x)
            {
                const float px = window_x(x);
                const float py = window_y(row);
                if (px > 4 && px < 16 && py > 4 && py < 12)
                {
                    expected.Set(x, row, k_red);
                }
                if (px > 20 && px < 60 && py > 28 && py < 32)
                {
                    expected.Set(x, row, k_green);
                }
                // Below the hypotenuse from (50, 4) to (30, 20), and inside the two legs.
                if (px > 30 && py > 4 && (px - 30) / 20 + (py - 4) / 16 < 1)
                {
                    expected.Set(x, row, k_blue);
                }
                // The circle is sixteen triangles: inside its inscribed radius it is filled, outside the radius it is not,
                // and between the two the pixel depends on which side of a chord its center falls.
                const float distance = std::sqrt((px - 12) * (px - 12) + (py - 32) * (py - 32));
                if (distance < 5.3f)
                {
                    expected.Set(x, row, k_yellow);
                }
                else if (distance < 6.5f)
                {
                    expected.DontCare(x, row);
                }
            }
        }
        ExpectCanvas("a rectangle, a line, a triangle and a circle from the lower-left corner", *g_context, expected, 1);

        // The next frame starts empty.
        shapes->BeginFrame();
        shapes->DrawRect(Rndr::Point2f(40, 36), Rndr::Vector2f(8, 8), ToFloat(k_green));
        list.SetRenderTarget(*g_context);
        list.Clear(ToFloat(k_gray));
        shapes->Render(list);
        list.Execute();
        Image next(size.x, size.y, gray_srgb);
        for (i32 row = 0; row < size.y; ++row)
        {
            for (i32 x = 0; x < size.x; ++x)
            {
                if (window_x(x) > 40 && window_x(x) < 48 && window_y(row) > 36 && window_y(row) < 44)
                {
                    next.Set(x, row, k_green);
                }
            }
        }
        ExpectCanvas("the next frame holds only what was drawn after BeginFrame", *g_context, next, 1);
    }

    // The grid from above, orthographic, over black, against canvas-grid.slang's fragment worked out on the CPU. Near, at
    // 32 pixels a unit, the X and Z axes, a line of each direction, and away from the axes a major line of each direction
    // are each wider than a pixel. Far, at half a pixel a unit, the lines fade to their average but the major lines, 5
    // pixels apart, do not. Farther, at 20 units a pixel, the major lines fade too, and away from the axes every pixel is
    // the same.
    auto grid_result = Canvas::GridRenderer::Create(Opal::Ref<Canvas::Context>(g_context));
    Check(grid_result.HasValue(), "GridRenderer is created from its baked shader");
    if (grid_result.HasValue())
    {
        auto* grid = new Canvas::GridRenderer(std::move(grid_result.GetValue()));
        constexpr i32 k_width = 64;
        constexpr i32 k_height = 48;
        // Looking down from y = 10: view x is world x, view y is world -z, and the ground is 10 in front.
        Rndr::Matrix4x4f view(1.0f);
        view.elements[1][1] = 0;
        view.elements[1][2] = -1;
        view.elements[2][1] = 1;
        view.elements[2][2] = 0;
        view.elements[2][3] = -10;

        const auto smoothstep = [](float edge0, float edge1, float x)
        {
            const float t = Saturate((x - edge0) / (edge1 - edge0));
            return t * t * (3.0f - 2.0f * t);
        };
        const auto coverage = [&smoothstep](float distance, float deriv, float width)
        {
            const float draw = std::fmin(std::fmax(width, deriv), 0.5f);
            const float aa = std::fmax(deriv, 0.000001f) * 1.5f;
            return (1.0f - smoothstep(draw - aa, draw + aa, distance)) * Saturate(width / draw);
        };
        // Lines at the whole numbers of u, which is in cells, as is width.
        const auto line = [&coverage](float u, float deriv, float width)
        {
            const float distance = 1.0f - std::fabs((u - std::floor(u)) * 2.0f - 1.0f);
            const float c = coverage(distance, deriv, width);
            return c + (width - c) * Saturate(deriv * 2.0f - 1.0f);
        };
        const auto lines_at = [&line](float u, float v, float du, float dv, float spacing, float width)
        {
            const float along_u = line(u / spacing, du / spacing, width / spacing);
            return along_u + (1.0f - along_u) * line(v / spacing, dv / spacing, width / spacing);
        };
        struct GridView
        {
            const char* what;
            float left;
            float right;
            float bottom;
            float top;
        };
        constexpr GridView k_views[] = {
            {"the grid near: both axes and a line each way, without a dark edge", -0.5f, 1.5f, -0.25f, 1.25f},
            {"the grid near a major line each way, thicker than the lines beside them", 9.5f, 11.5f, 9.7f, 11.2f},
            {"the grid far: its lines faded to their average, its major lines not", -64.0f, 64.0f, -48.0f, 48.0f},
            {"the grid farther: the major lines faded to their average too", -640.0f, 640.0f, -480.0f, 480.0f},
        };
        for (const GridView& grid_view : k_views)
        {
            Canvas::RenderTargetDesc desc;
            desc.AddColor(k_width, k_height, Canvas::Format::RGBA8).SetDepthStencil(k_width, k_height, Canvas::Format::D32F);
            auto* target = new Canvas::RenderTarget(std::move(Canvas::RenderTarget::Create(desc, "grid target").GetValue()));
            list.SetRenderTarget(*target);
            list.Clear(ToFloat(k_black), 1.0f);
            grid->Render(list, view, Rndr::OrthographicWebGPU(grid_view.left, grid_view.right, grid_view.bottom, grid_view.top, 1, 100));
            list.Execute();

            const float du = (grid_view.right - grid_view.left) / k_width;
            const float dv = (grid_view.top - grid_view.bottom) / k_height;
            Image expected(k_width, k_height, k_black);
            for (i32 row = 0; row < k_height; ++row)
            {
                for (i32 x = 0; x < k_width; ++x)
                {
                    const float u = grid_view.left + (static_cast<float>(x) + 0.5f) * du;
                    const float v = -(grid_view.top - (static_cast<float>(row) + 0.5f) * dv);
                    const float minor = lines_at(u, v, du, dv, 1.0f, 0.02f);
                    const float major = lines_at(u, v, du, dv, 10.0f, 0.04f);
                    const float lines = minor + (1.0f - minor) * major;
                    // White lines, then the red X axis and the blue Z axis over them, premultiplied; blended over black.
                    F3 color{lines, lines, lines};
                    float alpha = lines;
                    const float x_axis = coverage(std::fabs(v) * 2.0f, dv, 0.04f);
                    color = F3{1, 0, 0} * x_axis + color * (1.0f - x_axis);
                    alpha = x_axis + alpha * (1.0f - x_axis);
                    const float z_axis = coverage(std::fabs(u) * 2.0f, du, 0.04f);
                    color = F3{0, 0, 1} * z_axis + color * (1.0f - z_axis);
                    alpha = z_axis + alpha * (1.0f - z_axis);
                    expected.Set(x, row, ToRgba8(color, alpha * alpha + 1.0f - alpha));
                }
            }
            ExpectTarget(grid_view.what, *target, expected, 2);
        }
    }
    PopScope(device, "the renderer cases");
}

// The bitmap text renderer on the canvas, against the font packed here as the renderer packs it. At one sample a texel,
// each glyph is its rectangle of the atlas copied one texel to a pixel, the top row of the rectangle at the top.
void TextCases()
{
    const WGPUDevice device = Device(*g_context);
    PushScope(device);

    Canvas::BitmapTextRendererDesc missing;
    missing.font_file_path = Opal::StringUtf8::Create(RNDR_CORE_ASSETS_DIR "/missing.ttf").GetValue();
    CheckFails(Canvas::BitmapTextRenderer::Create(Opal::Ref<Canvas::Context>(g_context), missing), ErrorCode::FileNotFound,
               "a font that was not preloaded");

    constexpr i32 k_atlas_size = 1024;
    constexpr i32 k_first = 32;
    constexpr i32 k_count = 95;
    constexpr float k_font_size = 24.0f;
    Canvas::BitmapTextRendererDesc desc;
    desc.font_file_path = Opal::StringUtf8::Create(RNDR_CORE_ASSETS_DIR "/OpenSans.ttf").GetValue();
    desc.font_size = k_font_size;
    desc.oversample_h = 1;
    desc.oversample_v = 1;
    auto result = Canvas::BitmapTextRenderer::Create(Opal::Ref<Canvas::Context>(g_context), desc);
    Check(result.HasValue(), "BitmapTextRenderer is created from its baked shader and the preloaded font");
    const Bytes font = Rndr::File::ReadEntireFile(desc.font_file_path);
    if (!result.HasValue() || font.IsEmpty())
    {
        PopScope(device, "the text cases");
        return;
    }
    auto* text = new Canvas::BitmapTextRenderer(std::move(result.GetValue()));

    Bytes atlas;
    OPAL_VERIFY(atlas.Resize(static_cast<u64>(k_atlas_size) * k_atlas_size) == Opal::ErrorCode::Success, "Out of memory");
    stbtt_packedchar packed[k_count];
    stbtt_pack_context pack{};
    stbtt_PackBegin(&pack, atlas.GetData(), k_atlas_size, k_atlas_size, k_atlas_size, 1, nullptr);
    stbtt_PackSetOversampling(&pack, 1, 1);
    stbtt_PackFontRange(&pack, font.GetData(), 0, k_font_size, k_first, k_count, packed);
    stbtt_PackEnd(&pack);

    // F tells a flip either way, and g reaches below the baseline. Positions are floored, so the fractions must not matter.
    struct Glyph
    {
        const char* text;
        float x;
        float y;
    };
    constexpr Glyph k_glyphs[] = {{"F", 4.3f, 14.6f}, {"g", 30.0f, 14.0f}};
    const Rndr::Vector2i size = g_window->GetSize();
    Image expected(size.x, size.y, k_black);
    text->BeginFrame();
    for (const Glyph& glyph : k_glyphs)
    {
        Check(text->DrawText(glyph.text, Rndr::Vector2f(glyph.x, glyph.y), Rndr::Colors::k_white), "DrawText takes '%s'",
              glyph.text);
        const i32 index = glyph.text[0] - k_first;
        const stbtt_packedchar& p = packed[index];
        float quad_x = 0;
        float quad_y = 0;
        stbtt_aligned_quad quad;
        stbtt_GetPackedQuad(packed, k_atlas_size, k_atlas_size, index, &quad_x, &quad_y, &quad, 0);
        const i32 width = p.x1 - p.x0;
        const i32 height = p.y1 - p.y0;
        Check(std::lround(quad.x1 - quad.x0) == width && std::lround(quad.y1 - quad.y0) == height,
              "'%s' is %dx%d on screen as in the atlas", glyph.text, width, height);
        const i32 left = static_cast<i32>(std::floor(std::floor(glyph.x) + p.xoff));
        const i32 bottom = static_cast<i32>(std::floor(std::floor(glyph.y) - (p.yoff + quad.y1 - quad.y0)));
        for (i32 j = 0; j < height; ++j)
        {
            for (i32 i = 0; i < width; ++i)
            {
                const i32 x = left + i;
                const i32 row = size.y - bottom - height + j;
                if (x < 0 || x >= size.x || row < 0 || row >= size.y)
                {
                    continue;
                }
                // White over black at this coverage, blended in linear light and stored as sRGB; alpha blends the same way.
                const float coverage = *atlas[static_cast<u64>(p.y0 + j) * k_atlas_size + p.x0 + i] / 255.0f;
                const u8 encoded = EncodeSrgb8(coverage);
                expected.Set(x, row, Rgba8{encoded, encoded, encoded, ToUnorm8(coverage * coverage + 1.0f - coverage)});
            }
        }
    }
    Canvas::DrawList list;
    list.SetRenderTarget(*g_context);
    list.Clear(ToFloat(k_black));
    text->Render(list);
    list.Execute();
    ExpectCanvas("'F' and 'g' are their glyphs of the atlas, one texel to a pixel, upright", *g_context, expected, 2);

    // The next frame holds only what was drawn after BeginFrame.
    text->BeginFrame();
    list.SetRenderTarget(*g_context);
    list.Clear(ToFloat(k_black));
    text->Render(list);
    list.Execute();
    ExpectCanvas("the next frame holds no text after BeginFrame", *g_context, Image(size.x, size.y, k_black), 0);
    PopScope(device, "the text cases");
}

// The cube map renderer looking along each axis. Each 2x2 face has its own color per texel, and the inverse
// view-projection turns the target's NDC into directions within 30 degrees of the axis, so each case sees one face whole.
// Which texel lands where follows the cube map face table of WebGPU, OpenGL and Vulkan alike.
void CubemapCases()
{
    const WGPUDevice device = Device(*g_context);
    PushScope(device);
    auto result = Canvas::CubemapRenderer::Create(Opal::Ref<Canvas::Context>(g_context));
    Check(result.HasValue(), "CubemapRenderer is created from its baked shader");
    if (!result.HasValue())
    {
        PopScope(device, "the cube map cases");
        return;
    }
    auto* sky = new Canvas::CubemapRenderer(std::move(result.GetValue()));

    constexpr i32 k_face = 2;
    const auto texel = [](i32 face, i32 s, i32 t)
    { return Rgba8{static_cast<u8>(face * 40 + 20), static_cast<u8>(s * 200 + 20), static_cast<u8>(t * 200 + 20), 255}; };
    Bytes faces;
    OPAL_VERIFY(faces.Resize(6 * k_face * k_face * 4) == Opal::ErrorCode::Success, "Out of memory");
    for (i32 face = 0; face < 6; ++face)
    {
        for (i32 t = 0; t < k_face; ++t)
        {
            for (i32 s = 0; s < k_face; ++s)
            {
                const Rgba8 color = texel(face, s, t);
                u8* pixel = faces.GetData() + ((static_cast<u64>(face) * k_face + t) * k_face + s) * 4;
                pixel[0] = color.r;
                pixel[1] = color.g;
                pixel[2] = color.b;
                pixel[3] = color.a;
            }
        }
    }
    Canvas::TextureDesc desc = MakeTextureDesc(k_face, k_face, Canvas::Format::RGBA8);
    desc.type = Canvas::TextureType::CubeMap;
    desc.min_filter = Canvas::TextureFilter::Nearest;
    desc.mag_filter = Canvas::TextureFilter::Nearest;
    auto cube = Canvas::Texture::Create(desc, View(faces), "cube faces");
    Check(cube.HasValue(), "a 2x2 cube map with a color per texel");
    if (!cube.HasValue())
    {
        PopScope(device, "the cube map cases");
        return;
    }
    auto* cube_texture = new Canvas::Texture(std::move(cube.GetValue()));
    sky->SetCubemap(*cube_texture);

    // Looking along each axis, with x and y of NDC along two directions across it.
    struct View
    {
        const char* name;
        float axis[3];
        float across_x[3];
        float across_y[3];
    };
    constexpr View k_views[] = {
        {"+X", {1, 0, 0}, {0, 0, -1}, {0, 1, 0}},  {"-X", {-1, 0, 0}, {0, 0, 1}, {0, 1, 0}}, {"+Y", {0, 1, 0}, {1, 0, 0}, {0, 0, -1}},
        {"-Y", {0, -1, 0}, {1, 0, 0}, {0, 0, 1}}, {"+Z", {0, 0, 1}, {1, 0, 0}, {0, 1, 0}},  {"-Z", {0, 0, -1}, {-1, 0, 0}, {0, 1, 0}},
    };
    // The sample is linear: an RGBA8 target gets it encoded by the shader, an SRGBA8 one encodes it itself, and both
    // hold the same bytes. Each view is drawn into RGBA8, and the first into SRGBA8 as well.
    i32 view_index = 0;
    for (const View& view : k_views)
    for (const Canvas::Format format : {Canvas::Format::RGBA8, Canvas::Format::SRGBA8})
    {
        if (format == Canvas::Format::SRGBA8 && view_index++ != 0)
        {
            continue;
        }
        Rndr::Matrix4x4f inverse_vp(1.0f);
        for (i32 i = 0; i < 3; ++i)
        {
            inverse_vp.elements[i][0] = 0.5f * view.across_x[i];
            inverse_vp.elements[i][1] = 0.5f * view.across_y[i];
            inverse_vp.elements[i][2] = view.axis[i];
            inverse_vp.elements[i][3] = 0;
        }
        Canvas::RenderTargetDesc target_desc;
        target_desc.AddColor(k_size, k_size, format);
        auto* target = new Canvas::RenderTarget(std::move(Canvas::RenderTarget::Create(target_desc, view.name).GetValue()));
        Canvas::DrawList list;
        list.SetRenderTarget(*target);
        list.Clear(ToFloat(k_black));
        sky->Render(list, inverse_vp);
        list.Execute();

        Image expected(k_size, k_size, k_black);
        for (i32 row = 0; row < k_size; ++row)
        {
            for (i32 x = 0; x < k_size; ++x)
            {
                float d[3];
                for (i32 i = 0; i < 3; ++i)
                {
                    d[i] = 0.5f * expected.CenterX(x) * view.across_x[i] + 0.5f * expected.CenterY(row) * view.across_y[i] + view.axis[i];
                }
                const float ax = std::fabs(d[0]);
                const float ay = std::fabs(d[1]);
                const float az = std::fabs(d[2]);
                i32 face = 0;
                float sc = 0;
                float tc = 0;
                float ma = 0;
                if (ax >= ay && ax >= az)
                {
                    face = d[0] > 0 ? 0 : 1;
                    sc = d[0] > 0 ? -d[2] : d[2];
                    tc = -d[1];
                    ma = ax;
                }
                else if (ay >= az)
                {
                    face = d[1] > 0 ? 2 : 3;
                    sc = d[0];
                    tc = d[1] > 0 ? d[2] : -d[2];
                    ma = ay;
                }
                else
                {
                    face = d[2] > 0 ? 4 : 5;
                    sc = d[2] > 0 ? d[0] : -d[0];
                    tc = -d[1];
                    ma = az;
                }
                const i32 s = (sc / ma + 1.0f) * 0.5f < 0.5f ? 0 : 1;
                const i32 t = (tc / ma + 1.0f) * 0.5f < 0.5f ? 0 : 1;
                const Rgba8 linear = texel(face, s, t);
                expected.Set(x, row, Shown(F3{linear.r / 255.0f, linear.g / 255.0f, linear.b / 255.0f}, 1.0f));
            }
        }
        char what[96];
        std::snprintf(what, sizeof(what), "looking along %s shows that face, each texel where the face table puts it, into %s", view.name,
                      format == Canvas::Format::SRGBA8 ? "SRGBA8" : "RGBA8");
        // The name outlives the read: it is copied into a string kept for the page's lifetime.
        ExpectTarget((new Opal::StringUtf8(Opal::StringUtf8::Create(what).GetValue()))->GetData(), *target, expected, 1);
    }
    PopScope(device, "the cube map cases");
}

// The PBR renderer: a cube scaled by 1.2, seen face-on through an orthographic projection from z = 5, so that its +Z face
// covers the pixels whose centers lie within 0.6 of the middle of a 16x16 target and nothing else does. Each pixel of the
// face is worked out on the CPU with the shader's own formulas, from the material, the lights and the camera.

constexpr i32 k_pbr_size = 16;
constexpr float k_pbr_half = 0.6f;
constexpr float k_pi = 3.14159265358979f;

struct PbrLight
{
    F3 vector;
    F3 color;
    bool is_point = false;
};

struct PbrPixel
{
    F3 albedo;
    float roughness = 0.6f;
    float metallic = 0.2f;
    F3 normal{0, 0, 1};
    float ambient_occlusion = 1.0f;
    F3 emissive;
};

/** canvas-pbr.slang's lit color for a point of the face, linear and tone mapped, before the output encoding: its formulas, step by step. */
/** Hemisphere ambient light: the sky's linear color from above, the ground's from below. */
struct PbrAmbient
{
    F3 sky;
    F3 ground;
    // With an environment, its color in every direction the cases sample, times the intensity, in place of the
    // hemisphere.
    bool use_environment = false;
    F3 environment;
    float environment_intensity = 1.0f;
};

F3 ShadePbr(const PbrPixel& pixel, F3 position, F3 camera, const PbrLight* lights, i32 light_count, float exposure = 1.0f,
            const PbrAmbient& ambient_light = {})
{
    const float perceptual_roughness = Clamp(pixel.roughness, 0.04f, 1.0f);
    const float metallic = Saturate(pixel.metallic);
    const float alpha_roughness = perceptual_roughness * perceptual_roughness;
    const F3 f0{0.04f, 0.04f, 0.04f};
    const F3 diffuse_color = pixel.albedo * (1.0f - 0.04f) * (1.0f - metallic);
    const F3 specular_color = f0 + (pixel.albedo - f0) * metallic;
    const float reflectance = std::fmax(std::fmax(specular_color.x, specular_color.y), specular_color.z);
    const float reflectance90 = Saturate(reflectance * 25.0f);
    const F3 n = pixel.normal;
    const F3 v = Normalize(camera - position);
    const float n_dot_v = Clamp(std::fabs(Dot(n, v)), 0.001f, 1.0f);

    F3 color;
    for (i32 i = 0; i < light_count; ++i)
    {
        const F3 l = Normalize(lights[i].is_point ? lights[i].vector - position : lights[i].vector);
        if (Dot(n, l) <= 0.0f)
        {
            continue;
        }
        const F3 h = Normalize(l + v);
        const float n_dot_l = Clamp(Dot(n, l), 0.001f, 1.0f);
        const float n_dot_h = Saturate(Dot(n, h));
        const float l_dot_h = Saturate(Dot(l, h));
        const float v_dot_h = Saturate(Dot(v, h));
        const F3 fresnel = specular_color + (F3{reflectance90, reflectance90, reflectance90} - specular_color) * std::pow(Saturate(1.0f - v_dot_h), 5.0f);
        const float r_sqr = alpha_roughness * alpha_roughness;
        const float attenuation_l = 2.0f * n_dot_l / (n_dot_l + std::sqrt(r_sqr + (1.0f - r_sqr) * n_dot_l * n_dot_l));
        const float attenuation_v = 2.0f * n_dot_v / (n_dot_v + std::sqrt(r_sqr + (1.0f - r_sqr) * n_dot_v * n_dot_v));
        const float geometric = attenuation_l * attenuation_v;
        const float f = (n_dot_h * r_sqr - n_dot_h) * n_dot_h + 1.0f;
        const float distribution = r_sqr / (k_pi * f * f);
        const float f90 = 2.0f * l_dot_h * l_dot_h * alpha_roughness - 0.5f;
        const F3 burley = diffuse_color * (1.0f / k_pi) * ((1.0f + f90 * std::pow(1.0f - n_dot_l, 5.0f)) * (1.0f + f90 * std::pow(1.0f - n_dot_v, 5.0f)));
        const F3 one{1, 1, 1};
        const F3 diffuse = (one - fresnel) * burley;
        const F3 specular = fresnel * (geometric * distribution / (4.0f * n_dot_l * n_dot_v));
        color = color + lights[i].color * (diffuse + specular) * n_dot_l;
    }
    // Ambient: the hemisphere for the normal, diffuse, and for the reflection, weighted by the analytic environment BRDF.
    const auto hemisphere = [&ambient_light](F3 direction)
    { return ambient_light.ground + (ambient_light.sky - ambient_light.ground) * (direction.y * 0.5f + 0.5f); };
    const F3 reflected = v * -1.0f + n * (2.0f * Dot(v, n));
    const float r_x = perceptual_roughness * -1.0f + 1.0f;
    const float r_y = perceptual_roughness * -0.0275f + 0.0425f;
    const float r_z = perceptual_roughness * -0.572f + 1.04f;
    const float r_w = perceptual_roughness * 0.022f - 0.04f;
    const float a004 = std::fmin(r_x * r_x, std::exp2(-9.28f * n_dot_v)) * r_x + r_y;
    const float env_a = -1.04f * a004 + r_z;
    const float env_b = 1.04f * a004 + r_w;
    const F3 env_brdf = specular_color * env_a + F3{env_b, env_b, env_b};
    const F3 environment = ambient_light.environment * ambient_light.environment_intensity;
    const F3 diffuse_light = ambient_light.use_environment ? environment : hemisphere(n);
    const F3 specular_light = ambient_light.use_environment ? environment : hemisphere(reflected);
    F3 ambient = diffuse_light * diffuse_color + specular_light * env_brdf;
    ambient = ambient * (pixel.ambient_occlusion < 0.01f ? 1.0f : pixel.ambient_occlusion);
    color = color + ambient;
    const F3 total = (DecodeSrgb(pixel.emissive) + color) * exposure;
    return ToneMapAces(total);
}

Canvas::Texture* NewTexel(Rgba8 texel, const char* name, Canvas::Format format = Canvas::Format::RGBA8)
{
    const u8 bytes[4] = {texel.r, texel.g, texel.b, texel.a};
    return new Canvas::Texture(std::move(Canvas::Texture::Create(MakeTextureDesc(1, 1, format),
                                                                 Opal::ArrayView<const u8>(bytes, 4), name)
                                             .GetValue()));
}

constexpr F3 k_pbr_camera{0, 0, 5};

/**
 * Draw the cube with @p material into a new target and expect @p shade at each pixel of its face, black elsewhere. A
 * @p quad, which has to cover the same face, is drawn in place of the cube. The target is RGBA8 unless @p format says
 * otherwise.
 */
template <typename Shade>
void ExpectPbr(const char* what, Canvas::PbrRenderer& pbr, const Canvas::PbrMaterialDesc& material, u32 draw_flags, const PbrLight* lights,
               i32 light_count, const Shade& shade, u8 tolerance, const Canvas::Mesh* quad = nullptr,
               Canvas::Format format = Canvas::Format::RGBA8)
{
    Canvas::RenderTargetDesc desc;
    desc.AddColor(k_pbr_size, k_pbr_size, format).SetDepthStencil(k_pbr_size, k_pbr_size, Canvas::Format::D32F);
    auto* target = new Canvas::RenderTarget(std::move(Canvas::RenderTarget::Create(desc, what).GetValue()));

    Rndr::Matrix4x4f view(1.0f);
    view.elements[2][3] = -k_pbr_camera.z;
    Rndr::Matrix4x4f model(1.0f);
    model.elements[0][0] = 2 * k_pbr_half;
    model.elements[1][1] = 2 * k_pbr_half;
    model.elements[2][2] = 2 * k_pbr_half;
    pbr.BeginFrame();
    pbr.SetViewProjection(Rndr::OrthographicWebGPU(-1, 1, -1, 1, 0.1f, 20.0f) * view);
    pbr.SetCameraPosition(Rndr::Point3f(k_pbr_camera.x, k_pbr_camera.y, k_pbr_camera.z));
    pbr.SetDrawFlags(draw_flags);
    for (i32 i = 0; i < light_count; ++i)
    {
        const Rndr::Vector4f color(lights[i].color.x, lights[i].color.y, lights[i].color.z, 1.0f);
        if (lights[i].is_point)
        {
            pbr.AddPointLight(Rndr::Point3f(lights[i].vector.x, lights[i].vector.y, lights[i].vector.z), color);
        }
        else
        {
            pbr.AddDirectionalLight(Rndr::Vector3f(lights[i].vector.x, lights[i].vector.y, lights[i].vector.z), color);
        }
    }
    if (quad != nullptr)
    {
        CheckCode(pbr.DrawMesh(Opal::StringUtf8("quad"), *quad, Rndr::Matrix4x4f(1.0f), material), ErrorCode::Success, what);
    }
    else
    {
        CheckCode(pbr.DrawCube(model, material), ErrorCode::Success, what);
    }
    Canvas::DrawList list;
    list.SetRenderTarget(*target);
    list.Clear(ToFloat(k_black), 1.0f);
    pbr.Render(list);
    list.Execute();

    Image expected(k_pbr_size, k_pbr_size, k_black);
    for (i32 row = 0; row < k_pbr_size; ++row)
    {
        for (i32 x = 0; x < k_pbr_size; ++x)
        {
            const float cx = expected.CenterX(x);
            const float cy = expected.CenterY(row);
            if (std::fabs(cx) < k_pbr_half && std::fabs(cy) < k_pbr_half)
            {
                expected.Set(x, row, shade(F3{cx, cy, k_pbr_half}));
            }
        }
    }
    ExpectTarget(what, *target, expected, tolerance);
}

void PbrCases()
{
    const WGPUDevice device = Device(*g_context);
    PushScope(device);
    auto result = Canvas::PbrRenderer::Create(Opal::Ref<Canvas::Context>(g_context));
    Check(result.HasValue(), "PbrRenderer is created from its baked shader");
    if (!result.HasValue())
    {
        PopScope(device, "the PBR cases");
        return;
    }
    auto* pbr = new Canvas::PbrRenderer(std::move(result.GetValue()));
    CheckFails(pbr->LoadModel(Opal::StringUtf8(RNDR_CORE_ASSETS_DIR "/model.gltf")), ErrorCode::FeatureNotSupported,
               "LoadModel without assimp");

    constexpr u32 k_lit = 0;
    constexpr u32 k_unlit = 1;
    constexpr u32 k_normals = 2;
    const F3 albedo{0.8f, 0.4f, 0.2f};
    Canvas::PbrMaterialDesc plain;
    plain.material_name = Opal::StringUtf8::Create("plain").GetValue();
    plain.albedo_color = Rndr::Vector4f(albedo.x, albedo.y, albedo.z, 1.0f);
    // Two directional lights and a point light, so that each array of the frame's constants is read past its first.
    const PbrLight k_lights[] = {
        {{0.3f, 0.4f, 1.0f}, {1.0f, 0.9f, 0.8f}},
        {{-0.5f, 0.2f, 0.6f}, {0.2f, 0.3f, 0.5f}},
        {{0.5f, -0.3f, 2.0f}, {0.6f, 0.6f, 0.6f}, true},
    };
    const auto lit = [&](const PbrPixel& pixel, float alpha)
    {
        return [&lights = k_lights, pixel, alpha](F3 position) { return Shown(ShadePbr(pixel, position, k_pbr_camera, lights, 3), alpha); };
    };
    PbrPixel base;
    base.albedo = albedo;

    ExpectPbr("unlit, the material's albedo", *pbr, plain, k_unlit, nullptr, 0, [&](F3) { return Shown(albedo, 1.0f); }, 1);
    ExpectPbr("lit by two directional lights and a point light", *pbr, plain, k_lit, k_lights, 3, lit(base, 1.0f), 2);

    // An SRGBA8 target encodes what it is given, so the shader writes linear color and the bytes come out the same.
    ExpectPbr("unlit into SRGBA8, the same as into RGBA8", *pbr, plain, k_unlit, nullptr, 0, [&](F3) { return Shown(albedo, 1.0f); }, 1,
              nullptr, Canvas::Format::SRGBA8);
    ExpectPbr("lit into SRGBA8, the same as into RGBA8", *pbr, plain, k_lit, k_lights, 3, lit(base, 1.0f), 2, nullptr,
              Canvas::Format::SRGBA8);

    // A light six times as bright: the tone curve keeps the face below white rather than clipping it.
    const PbrLight k_bright_light[] = {{{0.3f, 0.4f, 1.0f}, {6.0f, 6.0f, 6.0f}}};
    ExpectPbr("lit six times as bright, compressed below white", *pbr, plain, k_lit, k_bright_light, 1,
              [&](F3 position) { return Shown(ShadePbr(base, position, k_pbr_camera, k_bright_light, 1), 1.0f); }, 2);

    pbr->SetExposure(0.25f);
    ExpectPbr("lit at a quarter of the exposure", *pbr, plain, k_lit, k_lights, 3,
              [&](F3 position) { return Shown(ShadePbr(base, position, k_pbr_camera, k_lights, 3, 0.25f), 1.0f); }, 2);
    pbr->SetExposure(1.0f);

    const Rgba8 albedo_texel{10, 200, 90, 255};
    Canvas::PbrMaterialDesc with_albedo;
    with_albedo.material_name = Opal::StringUtf8::Create("albedo texture").GetValue();
    with_albedo.albedo_texture = Opal::Ref<const Canvas::Texture>(*NewTexel(albedo_texel, "albedo texel"));
    ExpectPbr("unlit, the albedo texture's texel rather than the color", *pbr, with_albedo, k_unlit, nullptr, 0,
              [&](F3) { return Shown(F3{albedo_texel.r / 255.0f, albedo_texel.g / 255.0f, albedo_texel.b / 255.0f}, 1.0f); }, 1);

    Canvas::PbrMaterialDesc with_opacity;
    with_opacity.material_name = Opal::StringUtf8::Create("opacity texture").GetValue();
    with_opacity.albedo_color = plain.albedo_color;
    with_opacity.opacity_texture = Opal::Ref<const Canvas::Texture>(*NewTexel(Rgba8{0, 0, 0, 128}, "opacity texel"));
    ExpectPbr("unlit, the opacity texture's alpha", *pbr, with_opacity, k_unlit, nullptr, 0,
              [&](F3) { return Shown(albedo, 128 / 255.0f); }, 1);

    // An emissive texture is an sRGB color texture: the sampler decodes it once, and the shader only encodes the result.
    const Rgba8 emissive_texel{40, 160, 220, 255};
    Canvas::PbrMaterialDesc with_emissive;
    with_emissive.material_name = Opal::StringUtf8::Create("emissive texture").GetValue();
    with_emissive.emissive_texture =
        Opal::Ref<const Canvas::Texture>(*NewTexel(emissive_texel, "emissive texel", Canvas::Format::SRGBA8));
    const auto decoded = [](u8 value)
    {
        const float encoded = value / 255.0f;
        return encoded <= 0.04045f ? encoded / 12.92f : std::pow((encoded + 0.055f) / 1.055f, 2.4f);
    };
    const F3 emissive_linear{decoded(emissive_texel.r), decoded(emissive_texel.g), decoded(emissive_texel.b)};
    const F3 emissive_shown = ToneMapAces(emissive_linear);
    ExpectPbr("lit without lights, the emissive sRGB texel decoded once", *pbr, with_emissive, k_lit, nullptr, 0,
              [&](F3) { return Shown(emissive_shown, 1.0f); }, 1);

    // A light behind the face, with nothing else, leaves it black.
    const PbrLight k_back_light[] = {{{0.2f, 0.1f, -1.0f}, {1.0f, 1.0f, 1.0f}}};
    ExpectPbr("lit only from behind, the face stays black", *pbr, plain, k_lit, k_back_light, 1, [&](F3) { return k_black; }, 1);


    Canvas::PbrMaterialDesc with_metallic_roughness;
    with_metallic_roughness.material_name = Opal::StringUtf8::Create("metallic-roughness texture").GetValue();
    with_metallic_roughness.albedo_color = plain.albedo_color;
    with_metallic_roughness.metallic_roughness_texture =
        Opal::Ref<const Canvas::Texture>(*NewTexel(Rgba8{0, 77, 230, 255}, "metallic-roughness texel"));
    PbrPixel metal = base;
    metal.roughness = 77 / 255.0f;
    metal.metallic = 230 / 255.0f;
    ExpectPbr("lit, roughness and metalness from the texture's green and blue", *pbr, with_metallic_roughness, k_lit, k_lights, 3,
              lit(metal, 1.0f), 2);

    Canvas::PbrMaterialDesc with_occlusion;
    with_occlusion.material_name = Opal::StringUtf8::Create("ambient occlusion texture").GetValue();
    with_occlusion.albedo_color = plain.albedo_color;
    with_occlusion.ambient_occlusion_texture = Opal::Ref<const Canvas::Texture>(*NewTexel(Rgba8{128, 0, 0, 255}, "occlusion texel"));
    // Occlusion darkens the ambient light only: direct light comes from one direction, which occlusion says nothing about.
    const PbrAmbient k_ambient{{0.6f, 0.7f, 0.9f}, {0.2f, 0.15f, 0.1f}};
    pbr->SetAmbientLight(Rndr::Vector3f(0.6f, 0.7f, 0.9f), Rndr::Vector3f(0.2f, 0.15f, 0.1f));
    PbrPixel occluded = base;
    occluded.ambient_occlusion = 128 / 255.0f;
    ExpectPbr("lit and ambient, the ambient darkened by the occlusion texture's red", *pbr, with_occlusion, k_lit, k_lights, 3,
              [&](F3 position) { return Shown(ShadePbr(occluded, position, k_pbr_camera, k_lights, 3, 1.0f, k_ambient), 1.0f); }, 2);

    // Ambient alone: the face looks along +Z, halfway between sky and ground.
    ExpectPbr("ambient only, halfway between the sky and the ground", *pbr, plain, k_lit, nullptr, 0,
              [&](F3 position) { return Shown(ShadePbr(base, position, k_pbr_camera, nullptr, 0, 1.0f, k_ambient), 1.0f); }, 2);

    // A normal map tilting the face 45 degrees up takes more of the sky.
    const Rgba8 up_texel{128, 218, 218, 255};
    Canvas::PbrMaterialDesc with_up_normal;
    with_up_normal.material_name = Opal::StringUtf8::Create("normal tilted up").GetValue();
    with_up_normal.albedo_color = plain.albedo_color;
    with_up_normal.normal_texture = Opal::Ref<const Canvas::Texture>(*NewTexel(up_texel, "up normal texel"));
    PbrPixel facing_up = base;
    facing_up.normal = Normalize(F3{up_texel.r / 255.0f * 2 - 1, up_texel.g / 255.0f * 2 - 1, up_texel.b / 255.0f * 2 - 1});
    ExpectPbr("ambient only, a normal tilted up taking more of the sky", *pbr, with_up_normal, k_lit, nullptr, 0,
              [&](F3 position) { return Shown(ShadePbr(facing_up, position, k_pbr_camera, nullptr, 0, 1.0f, k_ambient), 1.0f); }, 2);

    // An environment cube map, 4 texels a face with mips, a color to each face. The face looks along +Z, and its normal
    // and reflections stay near the middle of the +Z face, so every sample, blurred or not, is that face's color. Set,
    // it takes the place of the hemisphere, which is still set here.
    constexpr Rgba8 k_face_colors[6] = {{230, 50, 25, 255}, {25, 230, 50, 255}, {50, 25, 230, 255},
                                         {200, 200, 30, 255}, {128, 153, 204, 255}, {25, 25, 25, 255}};
    Bytes faces;
    OPAL_VERIFY(faces.Resize(6 * 4 * 4 * 4) == Opal::ErrorCode::Success, "Out of memory");
    for (i32 face = 0; face < 6; ++face)
    {
        for (i32 texel = 0; texel < 16; ++texel)
        {
            u8* pixel = faces.GetData() + (static_cast<u64>(face) * 16 + texel) * 4;
            pixel[0] = k_face_colors[face].r;
            pixel[1] = k_face_colors[face].g;
            pixel[2] = k_face_colors[face].b;
            pixel[3] = 255;
        }
    }
    Canvas::TextureDesc environment_desc = MakeTextureDesc(4, 4, Canvas::Format::RGBA8);
    environment_desc.type = Canvas::TextureType::CubeMap;
    environment_desc.use_mips = true;
    auto* environment = new Canvas::Texture(std::move(Canvas::Texture::Create(environment_desc, View(faces), "environment").GetValue()));
    CheckCode(pbr->SetEnvironmentMap(Opal::Ref<const Canvas::Texture>(*g_texture_a)), ErrorCode::InvalidArgument,
              "a 2D texture as the PBR environment");
    CheckCode(pbr->SetEnvironmentMap(Opal::Ref<const Canvas::Texture>(*environment)), ErrorCode::Success, "a cube map as the PBR environment");
    const Rgba8 plus_z = k_face_colors[4];
    PbrAmbient lit_by_environment = k_ambient;
    lit_by_environment.use_environment = true;
    lit_by_environment.environment = F3{plus_z.r / 255.0f, plus_z.g / 255.0f, plus_z.b / 255.0f};
    ExpectPbr("lit by the environment alone, its +Z face, in place of the hemisphere", *pbr, plain, k_lit, nullptr, 0,
              [&](F3 position) { return Shown(ShadePbr(base, position, k_pbr_camera, nullptr, 0, 1.0f, lit_by_environment), 1.0f); }, 2);

    CheckCode(pbr->SetEnvironmentMap(Opal::Ref<const Canvas::Texture>(*environment), 0.5f), ErrorCode::Success, "the environment at half");
    Canvas::PbrMaterialDesc smooth_metal;
    smooth_metal.material_name = Opal::StringUtf8::Create("smooth metal").GetValue();
    smooth_metal.albedo_color = Rndr::Vector4f(0.9f, 0.9f, 0.9f, 1.0f);
    smooth_metal.roughness = Rndr::Vector4f(0.1f, 0.1f, 0, 0);
    smooth_metal.metallic_factor = 1.0f;
    PbrPixel metal_pixel = base;
    metal_pixel.albedo = F3{0.9f, 0.9f, 0.9f};
    metal_pixel.roughness = 0.1f;
    metal_pixel.metallic = 1.0f;
    PbrAmbient half_environment = lit_by_environment;
    half_environment.environment_intensity = 0.5f;
    ExpectPbr("smooth metal reflecting the environment at half its intensity", *pbr, smooth_metal, k_lit, nullptr, 0,
              [&](F3 position) { return Shown(ShadePbr(metal_pixel, position, k_pbr_camera, nullptr, 0, 1.0f, half_environment), 1.0f); },
              2);
    CheckCode(pbr->SetEnvironmentMap(nullptr), ErrorCode::Success, "no environment again");
    pbr->SetAmbientLight(Rndr::Vector3f(0, 0, 0), Rndr::Vector3f(0, 0, 0));

    // A normal tilted 45 degrees toward +X in tangent space. On the +Z face the tangent is +X and the bitangent +Y, as
    // OpenGL derives them, so the normal in world space is the same; a frame turned the other way would face it away
    // from a light along +X.
    const Rgba8 normal_texel{218, 128, 218, 255};
    Canvas::PbrMaterialDesc with_normal;
    with_normal.material_name = Opal::StringUtf8::Create("normal texture").GetValue();
    with_normal.albedo_color = plain.albedo_color;
    with_normal.normal_texture = Opal::Ref<const Canvas::Texture>(*NewTexel(normal_texel, "normal texel"));
    PbrPixel tilted = base;
    tilted.normal =
        Normalize(F3{normal_texel.r / 255.0f * 2 - 1, normal_texel.g / 255.0f * 2 - 1, normal_texel.b / 255.0f * 2 - 1});
    ExpectPbr("as normals, the normal texture's normal in world space", *pbr, with_normal, k_normals, nullptr, 0,
              [&](F3) { return Shown((tilted.normal + F3{1, 1, 1}) * 0.5f, 1.0f); }, 1);
    const PbrLight k_side_light[] = {{{1.0f, 0.0f, 0.0f}, {1.0f, 1.0f, 1.0f}}};
    ExpectPbr("lit from +X, the tilted normal turned toward the light", *pbr, with_normal, k_lit, k_side_light, 1,
              [&](F3 position) { return Shown(ShadePbr(tilted, position, k_pbr_camera, k_side_light, 1), 1.0f); }, 2);

    // The same face as a quad whose texture coordinates are its position turned 30 degrees, so that its tangent is
    // (cos, -sin) and its bitangent (sin, cos) in the plane: a frame that is not the identity, which a map multiplied by
    // its transpose turns the wrong way.
    const float cos30 = std::cos(k_pi / 6);
    const float sin30 = std::sin(k_pi / 6);
    struct PbrVertex
    {
        float position[3];
        float normal[3];
        float uv[2];
    };
    PbrVertex quad_vertices[4];
    const float corners[4][2] = {{-k_pbr_half, -k_pbr_half}, {k_pbr_half, -k_pbr_half}, {k_pbr_half, k_pbr_half}, {-k_pbr_half, k_pbr_half}};
    for (i32 i = 0; i < 4; ++i)
    {
        const float x = corners[i][0];
        const float y = corners[i][1];
        quad_vertices[i] = PbrVertex{{x, y, k_pbr_half}, {0, 0, 1}, {cos30 * x - sin30 * y, sin30 * x + cos30 * y}};
    }
    const u32 quad_indices[] = {0, 1, 2, 0, 2, 3};
    Canvas::VertexLayout pbr_layout;
    pbr_layout.Add(Canvas::Attrib::Position, Canvas::Format::Float3);
    pbr_layout.Add(Canvas::Attrib::Normal, Canvas::Format::Float3);
    pbr_layout.Add(Canvas::Attrib::UV, Canvas::Format::Float2);
    auto quad = Canvas::Mesh::Create(pbr_layout, Opal::AsBytes(quad_vertices), Opal::AsBytes(quad_indices), "turned quad");
    Check(quad.HasValue(), "a quad with turned texture coordinates for DrawMesh");
    if (quad.HasValue())
    {
        auto* turned_quad = new Canvas::Mesh(std::move(quad.GetValue()));
        const F3 map = tilted.normal;
        const F3 tangent{cos30, -sin30, 0};
        const F3 bitangent{sin30, cos30, 0};
        PbrPixel turned = base;
        turned.normal = Normalize(tangent * map.x + bitangent * map.y + F3{0, 0, 1} * map.z);
        ExpectPbr("as normals, the map taken out of a turned frame", *pbr, with_normal, k_normals, nullptr, 0,
                  [&](F3) { return Shown((turned.normal + F3{1, 1, 1}) * 0.5f, 1.0f); }, 1, turned_quad);
        ExpectPbr("lit from +X, the normal of the turned frame", *pbr, with_normal, k_lit, k_side_light, 1,
                  [&](F3 position) { return Shown(ShadePbr(turned, position, k_pbr_camera, k_side_light, 1), 1.0f); }, 2, turned_quad);
    }

    // A flat normal map from a file, as LoadModel loads one: as data, so (128, 128, 255) reads as it is and the normal
    // faces straight out. Decoded as sRGB, 128 would read as 0.216 and tilt the normal by 39 degrees.
    u8 flat_texel[4] = {128, 128, 255, 255};
    auto flat_bitmap = Rndr::Bitmap::Create(1, 1, 1, Rndr::PixelFormat::R8G8B8A8_UNORM, 1, Opal::ArrayView<u8>(flat_texel, 4));
    const Opal::StringUtf8 flat_path("/tmp/flat-normal.png");
    if (flat_bitmap.HasValue() && Rndr::File::SaveImage(flat_bitmap.GetValue(), flat_path))
    {
        auto as_color = Canvas::Texture::FromFile(flat_path);
        Check(as_color.HasValue() && as_color.GetValue().GetDesc().format == Canvas::Format::SRGBA8,
              "FromFile stores an 8-bit image as SRGBA8 by default");
        auto as_data = Canvas::Texture::FromFile(flat_path, {}, false, Canvas::TextureColorSpace::Linear);
        Check(as_data.HasValue() && as_data.GetValue().GetDesc().format == Canvas::Format::RGBA8,
              "FromFile stores an 8-bit image as RGBA8 when it holds data");
        if (as_data.HasValue())
        {
            auto* flat_map = new Canvas::Texture(std::move(as_data.GetValue()));
            Canvas::PbrMaterialDesc with_flat;
            with_flat.material_name = Opal::StringUtf8::Create("flat normal map").GetValue();
            with_flat.normal_texture = Opal::Ref<const Canvas::Texture>(*flat_map);
            const F3 flat = Normalize(F3{128 / 255.0f * 2 - 1, 128 / 255.0f * 2 - 1, 1});
            ExpectPbr("as normals, a flat normal map from a file faces straight out", *pbr, with_flat, k_normals, nullptr, 0,
                      [&](F3) { return Shown((flat + F3{1, 1, 1}) * 0.5f, 1.0f); }, 1);
        }
    }
    else
    {
        Check(false, "the flat normal map is written");
    }
    PopScope(device, "the PBR cases");
}

void ComputeCases()
{
    namespace Compute = Rndr::Test::Baked::WebCanvasCompute;
    const WGPUDevice device = Device(*g_context);
    PushScope(device);
    auto shader = Canvas::Shader::FromBaked(Compute::k_shader, "compute");
    Check(shader.HasValue() && shader.GetValue().GetNumThreads().x == 64, "a compute shader with 64 threads a group is made from its bake");
    if (!shader.HasValue())
    {
        PopScope(device, "the compute cases");
        return;
    }
    auto* compute_shader = new Canvas::Shader(std::move(shader.GetValue()));
    constexpr u32 k_count = 128;
    u32 input[k_count];
    for (u32 i = 0; i < k_count; ++i)
    {
        input[i] = i * 3 + 1;
    }
    auto* input_buffer = new Canvas::Buffer(std::move(
        Canvas::Buffer::Create(Canvas::BufferUsage::Storage, sizeof(input), 0,
                               Opal::ArrayView<const u8>(reinterpret_cast<const u8*>(input), sizeof(input)), "input")
            .GetValue()));
    auto* output_buffer = new Canvas::Buffer(std::move(Canvas::Buffer::Create(Canvas::BufferUsage::Storage, sizeof(input), 0, {}, "output").GetValue()));
    auto* brush = new Canvas::Brush(Canvas::BrushDesc{}, "compute");
    Compute::ComputeConstants constants{};
    constants.multiplier = 5;
    const bool bound = brush->SetShader(*compute_shader) == ErrorCode::Success && brush->Set(Compute::k_constants, constants) == ErrorCode::Success &&
                       brush->Set(Compute::k_input, *input_buffer) == ErrorCode::Success &&
                       brush->Set(Compute::k_output, *output_buffer) == ErrorCode::Success;
    Check(bound, "the compute brush takes its constants and both storage buffers");

    // A dispatch between two draws, so that it ends the open render pass: the clear and both draws land around it.
    Canvas::RenderTarget* target = NewTarget(false, "compute target");
    const Vertex triangle_vertices[] = {{k_tri_a[0], k_tri_a[1], 0.5f, 0, 1}, {k_tri_b[0], k_tri_b[1], 0.5f, 1, 1}, {k_tri_c[0], k_tri_c[1], 0.5f, 0, 0}};
    const u32 triangle_indices[] = {0, 1, 2};
    Canvas::Mesh* triangle = NewMesh(triangle_vertices, 3, triangle_indices, 3, "compute triangle");
    Canvas::Mesh* corner = NewQuad(0.5f, 0.5f, 1, 1, 0.5f, "top-right corner");
    Canvas::Brush* before = NewBrush(Canvas::BrushDesc{}, "drawn before the dispatch", Constants(k_blue));
    Canvas::Brush* graphics = NewBrush(Canvas::BrushDesc{}, "drawn after the dispatch", Constants(k_green));
    Canvas::DrawList list;
    list.SetRenderTarget(*target);
    list.Clear(ToFloat(k_red));
    list.Draw(*corner, *before);
    list.Dispatch(*brush, k_count / 64);
    list.Draw(*triangle, *graphics);
    // Each skipped and logged: a draw with the compute brush, a dispatch with the graphics one.
    list.Draw(*triangle, *brush);
    list.Dispatch(*graphics, 1);
    list.Execute();

    Bytes expected;
    OPAL_VERIFY(expected.Resize(sizeof(input)) == Opal::ErrorCode::Success, "Out of memory");
    for (u32 i = 0; i < k_count; ++i)
    {
        const u32 value = input[i] * 5 + i;
        std::memcpy(expected.GetData() + i * 4, &value, 4);
    }
    ExpectRead("the dispatch wrote input * 5 + index for 128 threads", std::move(expected),
               [output_buffer](Canvas::ReadCallback callback) { return output_buffer->ReadAsync(std::move(callback)); });
    Image image(k_size, k_size, k_red);
    image.PaintRect(0.5f, 0.5f, 1, 1, k_blue);
    image.PaintTriangle(k_tri_a, k_tri_b, k_tri_c, k_green);
    ExpectTarget("the clear and the draw before the dispatch, and the draw after it", *target, image);
    PopScope(device, "the compute cases");
}

}  // namespace

int main()
{
    auto app = Rndr::Application::Create();
    if (!app.HasValue())
    {
        std::printf("FAIL Application::Create\nDONE 0 passed, 1 failed\n");
        return 1;
    }
    g_app = std::move(app.GetValue());
    auto window = g_app->CreateGenericWindow(Rndr::GenericWindowDesc{});
    if (!window.HasValue())
    {
        std::printf("FAIL the window on #canvas\nDONE 0 passed, 1 failed\n");
        return 1;
    }
    g_window = window.GetValue().Clone();

    ContextCases();
    if (g_context != nullptr && g_context->IsValid())
    {
        BufferCases();
        TextureCases();
        RenderTargetCases();
        MeshCases();
        DrawCases();
        BlitCases();
        MipCases();
        MultisampleCases();
        ComputeCases();
        EquirectangularCases();
        RendererCases();
        TextCases();
        CubemapCases();
        PbrCases();
    }
    else
    {
        Check(false, "no context, so no resources were tried");
    }
    // The reads and the error scopes report from the browser's event loop, after main returned.
    g_started_all = true;
    Finish();
    return 0;
}
