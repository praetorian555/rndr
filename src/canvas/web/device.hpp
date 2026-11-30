#pragma once

// What the web Canvas's resources share: the device the one Context imported, and the asynchronous readback that
// Buffer::ReadAsync and Texture::ReadAsync both go through.

#include <webgpu/webgpu.h>

#include "opal/container/string.h"

#include "rndr/canvas/brush.hpp"
#include "rndr/canvas/check.hpp"
#include "rndr/canvas/format.hpp"
#include "rndr/canvas/texture.hpp"
#include "rndr/canvas/web.hpp"
#include "rndr/error-codes.hpp"
#include "rndr/types.hpp"

namespace Rndr::Canvas
{
class Shader;
}

namespace Rndr::Canvas::Web
{

/** Set by Context::CreateContext once it has the device, and cleared when that context is destroyed. */
void SetDevice(WGPUDevice device, WGPUQueue queue);

/** The device of the live context, or null when there is none. */
[[nodiscard]] WGPUDevice GetDevice();
[[nodiscard]] WGPUQueue GetQueue();

/**
 * Log that @p what needs a Canvas context, when there is none.
 * @return ErrorCode::Success with a context, ErrorCode::NoGraphicsDevice without.
 */
[[nodiscard]] ErrorCode RequireDevice(const char* what);

[[nodiscard]] inline WGPUStringView ToStringView(const Opal::StringUtf8& text)
{
    return WGPUStringView{text.GetData(), text.GetSize()};
}

[[nodiscard]] inline WGPUStringView ToStringView(const char* text)
{
    return WGPUStringView{text, WGPU_STRLEN};
}

/** A message WebGPU handed over, for the log. */
[[nodiscard]] inline Opal::StringViewUtf8 ToString(WGPUStringView text)
{
    if (text.data == nullptr)
    {
        return {};
    }
    return text.length == WGPU_STRLEN ? Opal::StringViewUtf8(text.data) : Opal::StringViewUtf8(text.data, text.length);
}

[[nodiscard]] constexpr u64 AlignUp(u64 value, u64 alignment)
{
    return (value + alignment - 1) / alignment * alignment;
}

/** Copy the first @p size bytes of @p buffer, which is @p copy_size rounded up to 4, out and hand them to @p callback. */
void ReadBufferAsync(WGPUBuffer buffer, u64 size, u64 copy_size, ReadCallback callback);

/** Where in a texture ReadTextureAsync copies from, and how big one texel is. */
struct TextureRegion
{
    WGPUTexture texture = nullptr;
    WGPUTextureAspect aspect = WGPUTextureAspect_All;
    u32 mip_level = 0;
    u32 layer = 0;
    u32 width = 0;
    u32 height = 0;
    u32 pixel_size = 0;
};

/**
 * Copy one layer of one mip level out and hand it to @p callback with its rows tightly packed. WebGPU pads each row of
 * a copy into a buffer to 256 bytes, so the padding is stripped on the way out.
 */
void ReadTextureAsync(const TextureRegion& region, ReadCallback callback);

constexpr u32 k_max_vertex_attributes = 8;
constexpr u32 k_max_color_targets = 4;

/**
 * Everything a render pipeline is made from: the shader, the fields of BrushDesc a pipeline holds, the mesh's vertex
 * layout, and the target's formats and sample count. Compared byte for byte, so it is zeroed before it is filled.
 */
struct PipelineKey
{
    WGPUShaderModule module = nullptr;
    BlendMode blend_mode = BlendMode::None;
    bool depth_test = false;
    bool depth_write = false;
    CompareFunc depth_compare = CompareFunc::Less;
    CullMode cull_mode = CullMode::None;
    WindingOrder winding_order = WindingOrder::CCW;
    f32 depth_bias_factor = 0.0f;
    f32 depth_bias_units = 0.0f;
    u32 vertex_stride = 0;
    u32 attribute_count = 0;
    Format attributes[k_max_vertex_attributes] = {};
    u32 color_count = 0;
    WGPUTextureFormat color_formats[k_max_color_targets] = {};
    WGPUTextureFormat depth_format = WGPUTextureFormat_Undefined;
    u32 sample_count = 1;
};

/** The pipeline the live context's cache holds for @p key, or null. */
[[nodiscard]] WGPURenderPipeline FindPipeline(const PipelineKey& key);

/** Keep @p pipeline for @p key until the context is destroyed or the shader is. */
void AddPipeline(const PipelineKey& key, WebRenderPipeline pipeline);

/** Drop every pipeline made from @p module, which is about to be released. */
void ForgetPipelines(WGPUShaderModule module);

/** The compute pipeline of a shader with a compute entry point, made on first use and cached as render pipelines are. */
[[nodiscard]] WGPUComputePipeline GetComputePipeline(const Shader& shader);

/** Where a blit samples, in texture coordinates with v = 0 on the first row, and where it draws, in pixels from the top left. */
struct BlitRegion
{
    f32 u0 = 0.0f;
    f32 v0 = 0.0f;
    f32 u1 = 1.0f;
    f32 v1 = 1.0f;
    u32 x = 0;
    u32 y = 0;
    u32 width = 0;
    u32 height = 0;
};

/**
 * Record a render pass into @p destination, of @p destination_format, that draws the region of @p source over the
 * region of the destination with @p filter, keeping what is outside it. Both views are single 2D levels.
 */
void RecordBlit(WGPUCommandEncoder encoder, WGPUTextureView source, WGPUTextureView destination, WGPUTextureFormat destination_format,
                TextureFilter filter, const BlitRegion& region);

/**
 * Make every level of every layer from the level above it, a linear sample between four texels being their average, and
 * submit it. What glGenerateMipmap does, which WebGPU has no command for.
 */
void GenerateMips(WGPUTexture texture, WGPUTextureFormat format, u32 width, u32 height, u32 layer_count, u32 level_count);

}  // namespace Rndr::Canvas::Web
