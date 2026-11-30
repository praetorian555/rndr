// Texture's loaders, which decode an image on the CPU and hand the pixels to Texture::Create, so the OpenGL and the
// WebGPU Canvas share them.

#include "rndr/canvas/texture.hpp"

#include "stb_image/stb_image.h"

#if defined(RNDR_KTX)
#include "ktx.h"
#endif

#include "opal/container/optional.h"
#include "opal/file-system.h"
#include "opal/paths.h"

#include "rndr/log.hpp"
#include "rndr/trace.hpp"

#include <algorithm>
#include <cmath>

namespace
{

#if defined(RNDR_KTX)
Opal::Optional<Rndr::Canvas::Format> GlInternalFormatToCanvasFormat(ktx_uint32_t gl_format)
{
    switch (gl_format)
    {
        case 0x8229:  // GL_R8
            return Rndr::Canvas::Format::R8;
        case 0x822B:  // GL_RG8
            return Rndr::Canvas::Format::RG8;
        case 0x8051:  // GL_RGB8
            return Rndr::Canvas::Format::RGB8;
        case 0x8058:  // GL_RGBA8
            return Rndr::Canvas::Format::RGBA8;
        case 0x8C41:  // GL_SRGB8
            return Rndr::Canvas::Format::SRGB8;
        case 0x8C43:  // GL_SRGB8_ALPHA8
            return Rndr::Canvas::Format::SRGBA8;
        case 0x822D:  // GL_R16F
            return Rndr::Canvas::Format::R16F;
        case 0x822F:  // GL_RG16F
            return Rndr::Canvas::Format::RG16F;
        case 0x881A:  // GL_RGBA16F
            return Rndr::Canvas::Format::RGBA16F;
        case 0x822E:  // GL_R32F
            return Rndr::Canvas::Format::R32F;
        case 0x8230:  // GL_RG32F
            return Rndr::Canvas::Format::RG32F;
        case 0x8814:  // GL_RGBA32F
            return Rndr::Canvas::Format::RGBA32F;
        default:
            return {};
    }
}
#endif

void CubemapFaceDirection(Rndr::i32 face, float u, float v, float& out_x, float& out_y, float& out_z)
{
    switch (face)
    {
        case 0: out_x =  1.0f; out_y = -v;    out_z = -u;    break;  // +X
        case 1: out_x = -1.0f; out_y = -v;    out_z =  u;    break;  // -X
        case 2: out_x =  u;    out_y =  1.0f; out_z =  v;    break;  // +Y
        case 3: out_x =  u;    out_y = -1.0f; out_z = -v;    break;  // -Y
        case 4: out_x =  u;    out_y = -v;    out_z =  1.0f; break;  // +Z
        default: out_x = -u;   out_y = -v;    out_z = -1.0f; break;  // -Z
    }
}

}  // namespace

Opal::Expected<Rndr::Canvas::Texture, Rndr::ErrorCode> Rndr::Canvas::Texture::FromEquirectangular(const Opal::StringUtf8& file_path,
                                                                                                  i32 face_size, TextureDesc desc,
                                                                                                  Opal::StringUtf8 debug_name)
{
    RNDR_CPU_EVENT_SCOPED("Canvas::Texture::FromEquirectangular");
    using ResultType = Opal::Expected<Texture, ErrorCode>;

    if (!Opal::Exists(file_path))
    {
        RNDR_LOG_ERROR("Canvas: Image file does not exist: {}", *file_path);
        return ResultType(ErrorCode::FileNotFound);
    }

    if (debug_name.IsEmpty())
    {
        OPAL_TRY_LET(debug_name, file_path.Clone());
    }

    // Load equirectangular image.
    int eq_width = 0;
    int eq_height = 0;
    int channels = 0;
    constexpr int k_desired_channels = 4;

    const bool is_hdr = stbi_is_hdr(*file_path) > 0;
    void* eq_data = nullptr;
    i32 bytes_per_component = 0;

    stbi_set_flip_vertically_on_load(0);

    if (is_hdr)
    {
        eq_data = stbi_loadf(*file_path, &eq_width, &eq_height, &channels, k_desired_channels);
        bytes_per_component = static_cast<i32>(sizeof(f32));
        desc.format = Format::RGBA32F;
    }
    else
    {
        eq_data = stbi_load(*file_path, &eq_width, &eq_height, &channels, k_desired_channels);
        bytes_per_component = static_cast<i32>(sizeof(u8));
        desc.format = Format::SRGBA8;
    }

    if (eq_data == nullptr)
    {
        RNDR_LOG_ERROR("Canvas: Failed to load equirectangular image {}: {}", *file_path, stbi_failure_reason());
        return ResultType(ErrorCode::CorruptData);
    }

    if (face_size <= 0)
    {
        // A face's middle spans face_size / 2 texels a radian, and the image's equator eq_width / (2 pi).
        const i32 min_face_size = static_cast<i32>(std::ceil(static_cast<f32>(eq_width) / 3.14159265358979323846f));
        face_size = 1;
        while (face_size < min_face_size)
        {
            face_size *= 2;
        }
    }

    constexpr i32 k_face_count = 6;
    const i32 pixel_size = k_desired_channels * bytes_per_component;
    const u64 face_bytes = static_cast<u64>(face_size) * face_size * pixel_size;
    const u64 total_bytes = face_bytes * k_face_count;

    Opal::DynamicArray<u8> cubemap_data;
    OPAL_TRY(cubemap_data.Resize(total_bytes));

    constexpr f32 k_pi = 3.14159265358979323846f;
    constexpr f32 k_two_pi = 2.0f * k_pi;

    for (i32 face = 0; face < k_face_count; face++)
    {
        u8* face_ptr = cubemap_data.GetData() + face * face_bytes;

        for (i32 j = 0; j < face_size; j++)
        {
            for (i32 i = 0; i < face_size; i++)
            {
                const f32 u = 2.0f * (static_cast<f32>(i) + 0.5f) / static_cast<f32>(face_size) - 1.0f;
                const f32 v = 2.0f * (static_cast<f32>(j) + 0.5f) / static_cast<f32>(face_size) - 1.0f;

                float dx = 0;
                float dy = 0;
                float dz = 0;
                CubemapFaceDirection(face, u, v, dx, dy, dz);

                // Normalize direction.
                const f32 len = std::sqrt(dx * dx + dy * dy + dz * dz);
                dx /= len;
                dy /= len;
                dz /= len;

                // Convert to equirectangular UV.
                const f32 theta = std::atan2(dz, dx);
                const f32 phi = std::asin(std::clamp(dy, -1.0f, 1.0f));

                const f32 eq_u = theta / k_two_pi + 0.5f;
                const f32 eq_v = 0.5f - phi / k_pi;

                // Bilinear sample coordinates.
                const f32 px = eq_u * static_cast<f32>(eq_width - 1);
                const f32 py = eq_v * static_cast<f32>(eq_height - 1);

                const i32 x0 = static_cast<i32>(std::floor(px));
                const i32 y0 = static_cast<i32>(std::floor(py));
                const i32 y1 = std::min(y0 + 1, eq_height - 1);

                // Wrap horizontally for seamless sampling.
                const i32 x0w = ((x0 % eq_width) + eq_width) % eq_width;
                const i32 x1w = ((x0 + 1) % eq_width + eq_width) % eq_width;

                const f32 fx = px - std::floor(px);
                const f32 fy = py - std::floor(py);

                const i32 dst_offset = (j * face_size + i) * pixel_size;

                if (is_hdr)
                {
                    const f32* src = static_cast<const f32*>(eq_data);
                    f32* dst = reinterpret_cast<f32*>(face_ptr + dst_offset);

                    for (i32 c = 0; c < k_desired_channels; c++)
                    {
                        const f32 s00 = src[(y0 * eq_width + x0w) * k_desired_channels + c];
                        const f32 s10 = src[(y0 * eq_width + x1w) * k_desired_channels + c];
                        const f32 s01 = src[(y1 * eq_width + x0w) * k_desired_channels + c];
                        const f32 s11 = src[(y1 * eq_width + x1w) * k_desired_channels + c];

                        dst[c] = (1 - fx) * (1 - fy) * s00 + fx * (1 - fy) * s10 +
                                 (1 - fx) * fy * s01 + fx * fy * s11;
                    }
                }
                else
                {
                    const u8* src = static_cast<const u8*>(eq_data);
                    u8* dst = face_ptr + dst_offset;

                    for (i32 c = 0; c < k_desired_channels; c++)
                    {
                        const f32 s00 = static_cast<f32>(src[(y0 * eq_width + x0w) * k_desired_channels + c]);
                        const f32 s10 = static_cast<f32>(src[(y0 * eq_width + x1w) * k_desired_channels + c]);
                        const f32 s01 = static_cast<f32>(src[(y1 * eq_width + x0w) * k_desired_channels + c]);
                        const f32 s11 = static_cast<f32>(src[(y1 * eq_width + x1w) * k_desired_channels + c]);

                        const f32 val = (1 - fx) * (1 - fy) * s00 + fx * (1 - fy) * s10 +
                                        (1 - fx) * fy * s01 + fx * fy * s11;
                        dst[c] = static_cast<u8>(std::clamp(val + 0.5f, 0.0f, 255.0f));
                    }
                }
            }
        }
    }

    stbi_image_free(eq_data);

    desc.type = TextureType::CubeMap;
    desc.width = face_size;
    desc.height = face_size;

    return Create(desc, {cubemap_data.GetData(), total_bytes}, debug_name);
}

Opal::Expected<Rndr::Canvas::Texture, Rndr::ErrorCode> Rndr::Canvas::Texture::FromFile(const Opal::StringUtf8& file_path,
                                                                                       TextureDesc desc, bool flip_vertically,
                                                                                       TextureColorSpace color_space,
                                                                                       Opal::StringUtf8 debug_name)
{
    using ResultType = Opal::Expected<Texture, ErrorCode>;
    if (!Opal::Exists(file_path))
    {
        RNDR_LOG_ERROR("Canvas: Image file does not exist: {}", *file_path);
        return ResultType(ErrorCode::FileNotFound);
    }

    if (debug_name.IsEmpty())
    {
        OPAL_TRY_LET(debug_name, file_path.Clone());
    }

    const Opal::StringViewUtf8 extension = Opal::Paths::GetExtension(file_path);

#if defined(RNDR_KTX)
    if (extension == ".ktx")
    {
        ktxTexture1* ktx_texture = nullptr;
        const KTX_error_code result = ktxTexture1_CreateFromNamedFile(*file_path, KTX_TEXTURE_CREATE_LOAD_IMAGE_DATA_BIT, &ktx_texture);
        if (result != KTX_SUCCESS || ktx_texture == nullptr)
        {
            RNDR_LOG_ERROR("Canvas: Failed to load KTX texture from file: {}", *file_path);
            return ResultType(ErrorCode::CorruptData);
        }

        const Opal::Optional<Format> ktx_format = GlInternalFormatToCanvasFormat(ktx_texture->glInternalformat);
        if (!ktx_format.HasValue())
        {
            RNDR_LOG_ERROR("Canvas: Unsupported GL internal format in KTX file: {}", *file_path);
            ktxTexture_Destroy(reinterpret_cast<ktxTexture*>(ktx_texture));
            return ResultType(ErrorCode::UnsupportedFormat);
        }
        desc.format = ktx_format.GetValue();
        desc.width = static_cast<i32>(ktx_texture->baseWidth);
        desc.height = static_cast<i32>(ktx_texture->baseHeight);

        const i32 depth = static_cast<i32>(ktx_texture->baseDepth);
        const i32 layers = static_cast<i32>(ktx_texture->numLayers);
        if (layers > 1 || depth > 1)
        {
            desc.type = TextureType::Texture2DArray;
            desc.array_size = layers > 1 ? layers : depth;
        }

        const u8* data = ktxTexture_GetData(reinterpret_cast<ktxTexture*>(ktx_texture));
        const u64 data_size = ktxTexture_GetDataSize(reinterpret_cast<ktxTexture*>(ktx_texture));

        ResultType tex_result = Create(desc, {data, data_size}, debug_name);
        ktxTexture_Destroy(reinterpret_cast<ktxTexture*>(ktx_texture));
        return tex_result;
    }
#endif

    stbi_set_flip_vertically_on_load(flip_vertically ? 1 : 0);

    int width = 0;
    int height = 0;
    int channels_in_file = 0;
    constexpr int k_desired_channels = 4;

    u8* pixel_data = nullptr;
    u64 data_size = 0;

    if (stbi_is_hdr(*file_path) > 0)
    {
        f32* data = stbi_loadf(*file_path, &width, &height, &channels_in_file, k_desired_channels);
        if (data == nullptr)
        {
            RNDR_LOG_ERROR("Canvas: Failed to load HDR image {}: {}", *file_path, stbi_failure_reason());
            return ResultType(ErrorCode::CorruptData);
        }
        pixel_data = reinterpret_cast<u8*>(data);
        desc.format = Format::RGBA32F;
        data_size = static_cast<u64>(width) * height * k_desired_channels * sizeof(f32);
    }
    else
    {
        u8* data = stbi_load(*file_path, &width, &height, &channels_in_file, k_desired_channels);
        if (data == nullptr)
        {
            RNDR_LOG_ERROR("Canvas: Failed to load image {}: {}", *file_path, stbi_failure_reason());
            return ResultType(ErrorCode::CorruptData);
        }
        pixel_data = data;
        desc.format = color_space == TextureColorSpace::Linear ? Format::RGBA8 : Format::SRGBA8;
        data_size = static_cast<u64>(width) * height * k_desired_channels * sizeof(u8);
    }

    desc.width = width;
    desc.height = height;

    ResultType tex_result = Create(desc, {pixel_data, data_size}, debug_name);
    stbi_image_free(pixel_data);
    return tex_result;
}
