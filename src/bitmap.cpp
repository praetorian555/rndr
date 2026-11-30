#include "rndr/bitmap.hpp"

#include "stb_image/stb_image_resize2.h"

#include "rndr/log.hpp"

Opal::Expected<Rndr::Bitmap, Rndr::ErrorCode> Rndr::Bitmap::Create(i32 width, i32 height, i32 depth, PixelFormat pixel_format,
                                                                   i32 mip_count, const Opal::ArrayView<u8>& data)
{
    if (width <= 0 || height <= 0 || depth <= 0 || mip_count < 1 || !IsPixelFormatSupported(pixel_format))
    {
        RNDR_LOG_ERROR("Invalid input argument when creating bitmap");
        return Opal::Expected<Bitmap, ErrorCode>(ErrorCode::InvalidArgument);
    }

    Bitmap bitmap;
    bitmap.m_width = width;
    bitmap.m_height = height;
    bitmap.m_depth = depth;
    bitmap.m_mip_count = mip_count;
    bitmap.m_pixel_format = pixel_format;
    bitmap.m_comp_count = static_cast<i32>(Rndr::GetComponentCount(pixel_format));
    const u64 buffer_size = bitmap.GetTotalSize();
    if (bitmap.m_data.Resize(buffer_size) != Opal::ErrorCode::Success)
    {
        RNDR_LOG_ERROR("Out of memory for a bitmap of {} bytes", buffer_size);
        return Opal::Expected<Bitmap, ErrorCode>(ErrorCode::OutOfMemory);
    }
    if (!data.IsEmpty())
    {
        const u64 copy_size = data.GetSize() < buffer_size ? data.GetSize() : buffer_size;
        memcpy(bitmap.m_data.GetData(), data.GetData(), copy_size);
    }

    if (IsLowPrecisionFormat(pixel_format))
    {
        bitmap.m_get_pixel_func = &Bitmap::GetPixelUnsignedByte;
        bitmap.m_set_pixel_func = &Bitmap::SetPixelUnsignedByte;
    }
    else if (IsMediumPrecisionFormat(pixel_format))
    {
        bitmap.m_get_pixel_func = &Bitmap::GetPixelUnsignedShort;
        bitmap.m_set_pixel_func = &Bitmap::SetPixelUnsignedShort;
    }
    else
    {
        bitmap.m_get_pixel_func = &Bitmap::GetPixelFloat;
        bitmap.m_set_pixel_func = &Bitmap::SetPixelFloat;
    }
    return Opal::Expected<Bitmap, ErrorCode>(std::move(bitmap));
}

void Rndr::Bitmap::GenerateMips()
{
    if (m_mip_count > 1)
    {
        return;
    }

    i32 max_dim = Opal::Max(Opal::Max(m_width, m_height), m_depth);
    i32 mip_count = 1;
    while (max_dim > 1)
    {
        max_dim >>= 1;
        mip_count++;
    }
    m_mip_count = mip_count;

    RNDR_LOG_IF_FAILED(m_data.Resize(GetTotalSize()));

    stbir_datatype data_type = STBIR_TYPE_UINT8;
    if (IsLowPrecisionFormat(m_pixel_format) && IsSrgbFormat(m_pixel_format))
    {
        data_type = STBIR_TYPE_UINT8_SRGB;
    }
    else if (IsMediumPrecisionFormat(m_pixel_format))
    {
        data_type = STBIR_TYPE_UINT16;
    }
    else if (IsHighPrecisionFormat(m_pixel_format))
    {
        data_type = STBIR_TYPE_FLOAT;
    }

    const stbir_pixel_layout pixel_layout = static_cast<stbir_pixel_layout>(m_comp_count);

    for (i32 mip = 1; mip < m_mip_count; mip++)
    {
        const i32 src_w = Opal::Max(1, m_width >> (mip - 1));
        const i32 src_h = Opal::Max(1, m_height >> (mip - 1));
        const i32 dst_w = Opal::Max(1, m_width >> mip);
        const i32 dst_h = Opal::Max(1, m_height >> mip);
        const i32 src_depth = Opal::Max(1, m_depth >> (mip - 1));
        const i32 dst_depth = Opal::Max(1, m_depth >> mip);

        const u64 src_offset = GetMipLevelOffset(mip - 1);
        const u64 dst_offset = GetMipLevelOffset(mip);
        const u64 src_stride = src_w * GetPixelSize();
        const u64 dst_stride = dst_w * GetPixelSize();

        const i32 slices = Opal::Min(src_depth, dst_depth);
        for (i32 z = 0; z < slices; z++)
        {
            const u64 src_slice_offset = src_offset + (z * src_w * src_h * GetPixelSize());
            const u64 dst_slice_offset = dst_offset + (z * dst_w * dst_h * GetPixelSize());

            stbir_resize(m_data.GetData() + src_slice_offset, src_w, src_h, static_cast<int>(src_stride),
                         m_data.GetData() + dst_slice_offset, dst_w, dst_h, static_cast<int>(dst_stride),
                         pixel_layout, data_type, STBIR_EDGE_CLAMP, STBIR_FILTER_DEFAULT);
        }
    }
}

Rndr::u64 Rndr::Bitmap::GetPixelSize() const
{
    return Rndr::GetPixelSize(m_pixel_format);
}

Rndr::u64 Rndr::Bitmap::GetRowSize(i32 mip_level) const
{
    RNDR_ASSERT(mip_level < m_mip_count, "Requested mip level does not exist!");
    const i32 width = Opal::Max(1, m_width >> mip_level);
    return width * GetPixelSize();
}

Rndr::u64 Rndr::Bitmap::GetSize2D(i32 mip_level) const
{
    RNDR_ASSERT(mip_level < m_mip_count, "Requested mip level does not exist!");
    const i32 width = Opal::Max(1, m_width >> mip_level);
    const i32 height = Opal::Max(1, m_height >> mip_level);
    return width * height * GetPixelSize();
}

Rndr::u64 Rndr::Bitmap::GetSize3D(i32 mip_level) const
{
    RNDR_ASSERT(mip_level < m_mip_count, "Requested mip level does not exist!");
    const i32 width = Opal::Max(1, m_width >> mip_level);
    const i32 height = Opal::Max(1, m_height >> mip_level);
    const i32 depth = Opal::Max(1, m_depth >> mip_level);
    return width * height * depth * GetPixelSize();
}

Rndr::u64 Rndr::Bitmap::GetTotalSize() const
{
    i64 width = m_width;
    i64 height = m_height;
    i64 depth = m_depth;
    u64 total_size = 0;
    for (i32 current_mip_level = 0; current_mip_level < m_mip_count; current_mip_level++)
    {
        total_size += width * height * depth * GetPixelSize();
        width = width != 1 ? width >> 1 : 1;
        height = height != 1 ? height >> 1 : 1;
        depth = depth != 1 ? depth >> 1 : 1;
    }
    return total_size;
}

Rndr::u64 Rndr::Bitmap::GetMipLevelOffset(i32 mip_level) const
{
    RNDR_ASSERT(mip_level < m_mip_count, "Requested mip level does not exist!");
    if (mip_level == 0)
    {
        return 0;
    }
    u64 offset = 0;
    i32 width = m_width;
    i32 height = m_height;
    i32 depth = m_depth;
    for (i32 current_mip_level = 0; current_mip_level < mip_level; ++current_mip_level)
    {
        offset += width * height * depth * GetPixelSize();
        width = Opal::Max(1, width >> 1);
        height = Opal::Max(1, height >> 1);
        depth = Opal::Max(1, depth >> 1);
    }
    return offset;
}

Rndr::Vector4f Rndr::Bitmap::GetPixel(i32 x, i32 y, i32 z, i32 mip_level) const
{
    RNDR_ASSERT(IsPixelFormatSupported(m_pixel_format), "Pixel Format can't be sampled on the CPU side");
    RNDR_ASSERT(x >= 0 && x < m_width, "X out of bounds!");
    RNDR_ASSERT(y >= 0 && y < m_height, "Y out of bounds!");
    RNDR_ASSERT(z >= 0 && z < m_depth, "Z out of bounds!");
    RNDR_ASSERT(mip_level >= 0 && mip_level < m_mip_count, "Mip level is missing!");
    RNDR_ASSERT(m_get_pixel_func != nullptr, "Get pixel function unavailable!");
    return (*this.*m_get_pixel_func)(x, y, z, mip_level);
}

void Rndr::Bitmap::SetPixel(i32 x, i32 y, i32 z, i32 mip_level, const Vector4f& pixel)
{
    RNDR_ASSERT(IsPixelFormatSupported(m_pixel_format), "Pixel Format doesn't allow modification of individual pixels on the CPU side");
    RNDR_ASSERT(x >= 0 && x < m_width, "X out of bounds!");
    RNDR_ASSERT(y >= 0 && y < m_height, "Y out of bounds!");
    RNDR_ASSERT(z >= 0 && z < m_depth, "Z out of bounds!");
    RNDR_ASSERT(mip_level >= 0 && mip_level < m_mip_count, "Mip level is missing!");
    RNDR_ASSERT(m_set_pixel_func != nullptr, "Set pixel function unavailable!");
    (*this.*m_set_pixel_func)(x, y, z, mip_level, pixel);
}

Rndr::Vector4f Rndr::Bitmap::GetPixelUnsignedByte(i32 x, i32 y, i32 z, i32 mip_level) const
{
    const i32 width = Opal::Max(1, m_width >> mip_level);
    const i32 height = Opal::Max(1, m_height >> mip_level);
    const u64 mip_offset = GetMipLevelOffset(mip_level);
    const u64 offset = mip_offset + (((z * width * height) + (y * width) + x) * m_comp_count);
    const uint8_t* pixel = m_data.GetData() + offset;
    Vector4f result = Vector4f::Zero();
    constexpr float k_inv_255 = 1.0f / 255.0f;
    if (m_comp_count > 0)
    {
        result.x = static_cast<float>(pixel[0]) * k_inv_255;
    }
    if (m_comp_count > 1)
    {
        result.y = static_cast<float>(pixel[1]) * k_inv_255;
    }
    if (m_comp_count > 2)
    {
        result.z = static_cast<float>(pixel[2]) * k_inv_255;
    }
    if (m_comp_count > 3)
    {
        result.w = static_cast<float>(pixel[3]) * k_inv_255;
    }
    return result;
}

void Rndr::Bitmap::SetPixelUnsignedByte(i32 x, i32 y, i32 z, i32 mip_level, const Vector4f& pixel)
{
    const i32 width = Opal::Max(1, m_width >> mip_level);
    const i32 height = Opal::Max(1, m_height >> mip_level);
    const u64 mip_offset = GetMipLevelOffset(mip_level);
    const u64 offset = mip_offset + ((z * width * height + y * width + x) * m_comp_count);
    uint8_t* pixel_ptr = m_data.GetData() + offset;
    constexpr float k_255 = 255.0f;
    if (m_comp_count > 0)
    {
        pixel_ptr[0] = static_cast<uint8_t>(pixel.x * k_255);
    }
    if (m_comp_count > 1)
    {
        pixel_ptr[1] = static_cast<uint8_t>(pixel.y * k_255);
    }
    if (m_comp_count > 2)
    {
        pixel_ptr[2] = static_cast<uint8_t>(pixel.z * k_255);
    }
    if (m_comp_count > 3)
    {
        pixel_ptr[3] = static_cast<uint8_t>(pixel.w * k_255);
    }
}

Rndr::Vector4f Rndr::Bitmap::GetPixelUnsignedShort(i32 x, i32 y, i32 z, i32 mip_level) const
{
    const i32 width = Opal::Max(1, m_width >> mip_level);
    const i32 height = Opal::Max(1, m_height >> mip_level);
    const u64 mip_offset = GetMipLevelOffset(mip_level);
    const u64 offset = mip_offset + (((z * width * height) + (y * width) + x) * m_comp_count * sizeof(u16));
    const u16* pixel = reinterpret_cast<const u16*>(m_data.GetData() + offset);
    Vector4f result = Vector4f::Zero();
    constexpr float k_inv_65535 = 1.0f / 65535.0f;
    if (m_comp_count > 0)
    {
        result.x = static_cast<float>(pixel[0]) * k_inv_65535;
    }
    if (m_comp_count > 1)
    {
        result.y = static_cast<float>(pixel[1]) * k_inv_65535;
    }
    if (m_comp_count > 2)
    {
        result.z = static_cast<float>(pixel[2]) * k_inv_65535;
    }
    if (m_comp_count > 3)
    {
        result.w = static_cast<float>(pixel[3]) * k_inv_65535;
    }
    return result;
}

void Rndr::Bitmap::SetPixelUnsignedShort(i32 x, i32 y, i32 z, i32 mip_level, const Vector4f& pixel)
{
    const i32 width = Opal::Max(1, m_width >> mip_level);
    const i32 height = Opal::Max(1, m_height >> mip_level);
    const u64 mip_offset = GetMipLevelOffset(mip_level);
    const u64 offset = mip_offset + ((z * width * height + y * width + x) * m_comp_count * sizeof(u16));
    u16* pixel_ptr = reinterpret_cast<u16*>(m_data.GetData() + offset);
    constexpr float k_65535 = 65535.0f;
    if (m_comp_count > 0)
    {
        pixel_ptr[0] = static_cast<u16>(pixel.x * k_65535);
    }
    if (m_comp_count > 1)
    {
        pixel_ptr[1] = static_cast<u16>(pixel.y * k_65535);
    }
    if (m_comp_count > 2)
    {
        pixel_ptr[2] = static_cast<u16>(pixel.z * k_65535);
    }
    if (m_comp_count > 3)
    {
        pixel_ptr[3] = static_cast<u16>(pixel.w * k_65535);
    }
}

Rndr::Vector4f Rndr::Bitmap::GetPixelFloat(i32 x, i32 y, i32 z, i32 mip_level) const
{
    const i32 width = Opal::Max(1, m_width >> mip_level);
    const i32 height = Opal::Max(1, m_height >> mip_level);
    const u64 mip_offset = GetMipLevelOffset(mip_level);
    const u64 offset = mip_offset + ((z * width * height + y * width + x) * m_comp_count);
    const float* pixel = reinterpret_cast<const float*>(m_data.GetData()) + offset;
    Vector4f result = Vector4f::Zero();
    if (m_comp_count > 0)
    {
        result.x = pixel[0];
    }
    if (m_comp_count > 1)
    {
        result.y = pixel[1];
    }
    if (m_comp_count > 2)
    {
        result.z = pixel[2];
    }
    if (m_comp_count > 3)
    {
        result.w = pixel[3];
    }
    return result;
}

void Rndr::Bitmap::SetPixelFloat(i32 x, i32 y, i32 z, i32 mip_level, const Vector4f& pixel)
{
    const i32 width = Opal::Max(1, m_width >> mip_level);
    const i32 height = Opal::Max(1, m_height >> mip_level);
    const u64 mip_offset = GetMipLevelOffset(mip_level);
    const u64 offset = mip_offset + ((z * width * height + y * width + x) * m_comp_count);
    float* pixel_ptr = reinterpret_cast<float*>(m_data.GetData()) + offset;
    if (m_comp_count > 0)
    {
        pixel_ptr[0] = pixel.x;
    }
    if (m_comp_count > 1)
    {
        pixel_ptr[1] = pixel.y;
    }
    if (m_comp_count > 2)
    {
        pixel_ptr[2] = pixel.z;
    }
    if (m_comp_count > 3)
    {
        pixel_ptr[3] = pixel.w;
    }
}

bool Rndr::Bitmap::IsPixelFormatSupported(PixelFormat pixel_format)
{
    return IsLowPrecisionFormat(pixel_format) || IsMediumPrecisionFormat(pixel_format) || IsHighPrecisionFormat(pixel_format);
}
