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

#include "opal/container/dynamic-array.h"
#include "opal/container/scope-ptr.h"

#include "rndr/application.hpp"
#include "rndr/canvas/buffer.hpp"
#include "rndr/canvas/context.hpp"
#include "rndr/canvas/mesh.hpp"
#include "rndr/canvas/render-target.hpp"
#include "rndr/canvas/texture.hpp"
#include "rndr/canvas/vertex-layout.hpp"
#include "rndr/generic-window.hpp"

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

// What a read must deliver, kept here so that the callback captures only an index.
struct Expectation
{
    const char* what = nullptr;
    Bytes bytes;
};
Opal::DynamicArray<Expectation> g_expectations;

void Compare(u64 index, Canvas::ReadResult& result)
{
    const Expectation& expected = g_expectations[index];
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
        if (actual[i] != expected.bytes[i])
        {
            Check(false, "%s: byte %llu is %u, expected %u", expected.what, static_cast<unsigned long long>(i), actual[i],
                  expected.bytes[i]);
            return;
        }
    }
    Check(true, "%s: %llu bytes read back as written", expected.what, static_cast<unsigned long long>(actual.GetSize()));
}

/** Start a read through @p start, which takes the callback, and compare what arrives with @p expected. */
template <typename Start>
void ExpectRead(const char* what, Bytes expected, const Start& start)
{
    const u64 index = g_expectations.GetSize();
    g_expectations.PushBack(Expectation{what, std::move(expected)});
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
    bytes.Resize(size);
    for (u64 i = 0; i < size; ++i)
    {
        bytes[i] = static_cast<u8>((i * 13 + seed * 29 + 7) & 0xFF);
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
        bytes[i] = static_cast<u8>(0x10 + bytes[i] % 0x30);
    }
    return bytes;
}

Bytes Slice(const Bytes& bytes, u64 offset, u64 size)
{
    Bytes slice;
    slice.Resize(size);
    std::memcpy(slice.GetData(), bytes.GetData() + offset, size);
    return slice;
}

Bytes Repeat(const u8* value, u64 value_size, u64 count)
{
    Bytes bytes;
    bytes.Resize(value_size * count);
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
    ExpectRead("a storage buffer after Update", Bytes(updated.Clone()), [](Canvas::ReadCallback callback)
               { return storage.ReadAsync(std::move(callback)); });
    ExpectRead("its clone, made before the update", Bytes(initial.Clone()), [](Canvas::ReadCallback callback)
               { return clone.ReadAsync(std::move(callback)); });

    // WebGPU allocates and copies whole words; a buffer of 6 bytes still reads back as 6.
    const Bytes six = Pattern(6, 3);
    odd = std::move(Canvas::Buffer::Create(Canvas::BufferUsage::Uniform, 6, 0, View(six), "odd").GetValue());
    odd_clone = std::move(odd.Clone().GetValue());
    ExpectRead("a 6-byte uniform buffer", Bytes(six.Clone()), [](Canvas::ReadCallback callback) { return odd.ReadAsync(std::move(callback)); });
    ExpectRead("the 6-byte buffer's clone", Bytes(six.Clone()), [](Canvas::ReadCallback callback)
               { return odd_clone.ReadAsync(std::move(callback)); });

    // Update writes at the buffer's offset, and WebGPU zeroes what was never written.
    const Bytes eight = Pattern(8, 4);
    offset = std::move(Canvas::Buffer::Create(Canvas::BufferUsage::Vertex, 16, 8, {}, "offset").GetValue());
    CheckCode(offset.Update(View(eight)), ErrorCode::Success, "updating a buffer with an offset of 8");
    Bytes expected_offset;
    expected_offset.Resize(16);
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
        ExpectRead(format.name, Bytes(pixels.Clone()), [texture](Canvas::ReadCallback callback)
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
    ExpectRead("array layer 1, mip 0, with a region written over", Bytes(layer1.Clone()), [](Canvas::ReadCallback callback)
               { return layers.ReadLayerAsync(1, 0, std::move(callback)); });
    ExpectRead("array layer 2, mip 0, from the initial data", Slice(all_layers, 128, 64), [](Canvas::ReadCallback callback)
               { return layers.ReadLayerAsync(2, 0, std::move(callback)); });
    ExpectRead("array layer 2, mip 1, from UpdateLayer", Bytes(level1.Clone()), [](Canvas::ReadCallback callback)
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
        ExpectRead("layer 0, mip 1, left alone", Bytes(level1_layer0.Clone()), [](Canvas::ReadCallback callback)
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
    const Bytes index_bytes(reinterpret_cast<const u8*>(indices), sizeof(indices));
    mesh = std::move(Canvas::Mesh::Create(layout, View(vertices), View(index_bytes), "mesh").GetValue());
    Check(mesh.IsValid() && mesh.GetVertexCount() == 3 && mesh.GetIndexCount() == 3, "a mesh of 3 vertices and 3 indices");
    ExpectRead("the mesh's vertex buffer", Bytes(vertices.Clone()), [](Canvas::ReadCallback callback)
               { return mesh.GetVertexBuffer().ReadAsync(std::move(callback)); });
    ExpectRead("the mesh's index buffer", Bytes(index_bytes.Clone()), [](Canvas::ReadCallback callback)
               { return mesh.GetIndexBuffer().ReadAsync(std::move(callback)); });
    clone = std::move(mesh.Clone().GetValue());
    ExpectRead("its clone's vertex buffer", Bytes(vertices.Clone()), [](Canvas::ReadCallback callback)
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
    expected.Resize(6 * 20);
    std::memset(expected.GetData(), 0, expected.GetSize());
    std::memcpy(expected.GetData(), first.GetData(), first.GetSize());
    std::memcpy(expected.GetData() + first.GetSize(), second.GetData(), second.GetSize());
    ExpectRead("a mesh's vertex buffer after Append and Upload", std::move(expected), [](Canvas::ReadCallback callback)
               { return growing.GetVertexBuffer().ReadAsync(std::move(callback)); });

    CheckFails(Canvas::Mesh::Create(layout, View(Pattern(30, 1)), View(index_bytes)), ErrorCode::InvalidArgument,
               "vertex data that is not a whole number of vertices");
    PopScope(device, "the mesh cases");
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
