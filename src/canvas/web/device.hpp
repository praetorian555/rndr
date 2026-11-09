#pragma once

// What the web Canvas's resources share: the device the one Context imported, and the asynchronous readback that
// Buffer::ReadAsync and Texture::ReadAsync both go through.

#include <webgpu/webgpu.h>

#include "opal/container/string.h"

#include "rndr/canvas/check.hpp"
#include "rndr/canvas/web.hpp"
#include "rndr/error-codes.hpp"
#include "rndr/types.hpp"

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
[[nodiscard]] inline Opal::StringUtf8 ToString(WGPUStringView text)
{
    if (text.data == nullptr)
    {
        return {};
    }
    return text.length == WGPU_STRLEN ? Opal::StringUtf8(text.data) : Opal::StringUtf8(text.data, text.length);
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

}  // namespace Rndr::Canvas::Web
