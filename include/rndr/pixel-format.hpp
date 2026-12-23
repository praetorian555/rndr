#pragma once

#if RNDR_FORGE
#include "volk.h"
#endif

#include "rndr/export.h"
#include "rndr/types.hpp"

namespace Rndr
{

/**
 * Pixel format enum that mirrors Vulkan's VkFormat.
 * Use ToVkFormat() to convert to VkFormat and FromVkFormat() to convert from VkFormat.
 */
enum class PixelFormat : u16
{
    Undefined = 0,

    // 8-bit formats
    R4G4_UNORM_PACK8 = 1,
    R8_UNORM = 9,
    R8_SNORM = 10,
    R8_USCALED = 11,
    R8_SSCALED = 12,
    R8_UINT = 13,
    R8_SINT = 14,
    R8_SRGB = 15,

    // 16-bit formats
    R4G4B4A4_UNORM_PACK16 = 2,
    B4G4R4A4_UNORM_PACK16 = 3,
    R5G6B5_UNORM_PACK16 = 4,
    B5G6R5_UNORM_PACK16 = 5,
    R5G5B5A1_UNORM_PACK16 = 6,
    B5G5R5A1_UNORM_PACK16 = 7,
    A1R5G5B5_UNORM_PACK16 = 8,
    R8G8_UNORM = 16,
    R8G8_SNORM = 17,
    R8G8_USCALED = 18,
    R8G8_SSCALED = 19,
    R8G8_UINT = 20,
    R8G8_SINT = 21,
    R8G8_SRGB = 22,
    R16_UNORM = 70,
    R16_SNORM = 71,
    R16_USCALED = 72,
    R16_SSCALED = 73,
    R16_UINT = 74,
    R16_SINT = 75,
    R16_SFLOAT = 76,

    // 24-bit formats
    R8G8B8_UNORM = 23,
    R8G8B8_SNORM = 24,
    R8G8B8_USCALED = 25,
    R8G8B8_SSCALED = 26,
    R8G8B8_UINT = 27,
    R8G8B8_SINT = 28,
    R8G8B8_SRGB = 29,
    B8G8R8_UNORM = 30,
    B8G8R8_SNORM = 31,
    B8G8R8_USCALED = 32,
    B8G8R8_SSCALED = 33,
    B8G8R8_UINT = 34,
    B8G8R8_SINT = 35,
    B8G8R8_SRGB = 36,

    // 32-bit formats
    R8G8B8A8_UNORM = 37,
    R8G8B8A8_SNORM = 38,
    R8G8B8A8_USCALED = 39,
    R8G8B8A8_SSCALED = 40,
    R8G8B8A8_UINT = 41,
    R8G8B8A8_SINT = 42,
    R8G8B8A8_SRGB = 43,
    B8G8R8A8_UNORM = 44,
    B8G8R8A8_SNORM = 45,
    B8G8R8A8_USCALED = 46,
    B8G8R8A8_SSCALED = 47,
    B8G8R8A8_UINT = 48,
    B8G8R8A8_SINT = 49,
    B8G8R8A8_SRGB = 50,
    A8B8G8R8_UNORM_PACK32 = 51,
    A8B8G8R8_SNORM_PACK32 = 52,
    A8B8G8R8_USCALED_PACK32 = 53,
    A8B8G8R8_SSCALED_PACK32 = 54,
    A8B8G8R8_UINT_PACK32 = 55,
    A8B8G8R8_SINT_PACK32 = 56,
    A8B8G8R8_SRGB_PACK32 = 57,
    A2R10G10B10_UNORM_PACK32 = 58,
    A2R10G10B10_SNORM_PACK32 = 59,
    A2R10G10B10_USCALED_PACK32 = 60,
    A2R10G10B10_SSCALED_PACK32 = 61,
    A2R10G10B10_UINT_PACK32 = 62,
    A2R10G10B10_SINT_PACK32 = 63,
    A2B10G10R10_UNORM_PACK32 = 64,
    A2B10G10R10_SNORM_PACK32 = 65,
    A2B10G10R10_USCALED_PACK32 = 66,
    A2B10G10R10_SSCALED_PACK32 = 67,
    A2B10G10R10_UINT_PACK32 = 68,
    A2B10G10R10_SINT_PACK32 = 69,
    R16G16_UNORM = 77,
    R16G16_SNORM = 78,
    R16G16_USCALED = 79,
    R16G16_SSCALED = 80,
    R16G16_UINT = 81,
    R16G16_SINT = 82,
    R16G16_SFLOAT = 83,
    R32_UINT = 98,
    R32_SINT = 99,
    R32_SFLOAT = 100,

    // 48-bit formats
    R16G16B16_UNORM = 84,
    R16G16B16_SNORM = 85,
    R16G16B16_USCALED = 86,
    R16G16B16_SSCALED = 87,
    R16G16B16_UINT = 88,
    R16G16B16_SINT = 89,
    R16G16B16_SFLOAT = 90,

    // 64-bit formats
    R16G16B16A16_UNORM = 91,
    R16G16B16A16_SNORM = 92,
    R16G16B16A16_USCALED = 93,
    R16G16B16A16_SSCALED = 94,
    R16G16B16A16_UINT = 95,
    R16G16B16A16_SINT = 96,
    R16G16B16A16_SFLOAT = 97,
    R32G32_UINT = 101,
    R32G32_SINT = 102,
    R32G32_SFLOAT = 103,
    R64_UINT = 110,
    R64_SINT = 111,
    R64_SFLOAT = 112,

    // 96-bit formats
    R32G32B32_UINT = 104,
    R32G32B32_SINT = 105,
    R32G32B32_SFLOAT = 106,

    // 128-bit formats
    R32G32B32A32_UINT = 107,
    R32G32B32A32_SINT = 108,
    R32G32B32A32_SFLOAT = 109,
    R64G64_UINT = 113,
    R64G64_SINT = 114,
    R64G64_SFLOAT = 115,

    // 192-bit formats
    R64G64B64_UINT = 116,
    R64G64B64_SINT = 117,
    R64G64B64_SFLOAT = 118,

    // 256-bit formats
    R64G64B64A64_UINT = 119,
    R64G64B64A64_SINT = 120,
    R64G64B64A64_SFLOAT = 121,

    // Special packed formats
    B10G11R11_UFLOAT_PACK32 = 122,
    E5B9G9R9_UFLOAT_PACK32 = 123,

    // Depth/stencil formats
    D16_UNORM = 124,
    X8_D24_UNORM_PACK32 = 125,
    D32_SFLOAT = 126,
    S8_UINT = 127,
    D16_UNORM_S8_UINT = 128,
    D24_UNORM_S8_UINT = 129,
    D32_SFLOAT_S8_UINT = 130,

    // BC compressed formats
    BC1_RGB_UNORM_BLOCK = 131,
    BC1_RGB_SRGB_BLOCK = 132,
    BC1_RGBA_UNORM_BLOCK = 133,
    BC1_RGBA_SRGB_BLOCK = 134,
    BC2_UNORM_BLOCK = 135,
    BC2_SRGB_BLOCK = 136,
    BC3_UNORM_BLOCK = 137,
    BC3_SRGB_BLOCK = 138,
    BC4_UNORM_BLOCK = 139,
    BC4_SNORM_BLOCK = 140,
    BC5_UNORM_BLOCK = 141,
    BC5_SNORM_BLOCK = 142,
    BC6H_UFLOAT_BLOCK = 143,
    BC6H_SFLOAT_BLOCK = 144,
    BC7_UNORM_BLOCK = 145,
    BC7_SRGB_BLOCK = 146,

    // ETC2/EAC compressed formats
    ETC2_R8G8B8_UNORM_BLOCK = 147,
    ETC2_R8G8B8_SRGB_BLOCK = 148,
    ETC2_R8G8B8A1_UNORM_BLOCK = 149,
    ETC2_R8G8B8A1_SRGB_BLOCK = 150,
    ETC2_R8G8B8A8_UNORM_BLOCK = 151,
    ETC2_R8G8B8A8_SRGB_BLOCK = 152,
    EAC_R11_UNORM_BLOCK = 153,
    EAC_R11_SNORM_BLOCK = 154,
    EAC_R11G11_UNORM_BLOCK = 155,
    EAC_R11G11_SNORM_BLOCK = 156,

    // ASTC compressed formats
    ASTC_4x4_UNORM_BLOCK = 157,
    ASTC_4x4_SRGB_BLOCK = 158,
    ASTC_5x4_UNORM_BLOCK = 159,
    ASTC_5x4_SRGB_BLOCK = 160,
    ASTC_5x5_UNORM_BLOCK = 161,
    ASTC_5x5_SRGB_BLOCK = 162,
    ASTC_6x5_UNORM_BLOCK = 163,
    ASTC_6x5_SRGB_BLOCK = 164,
    ASTC_6x6_UNORM_BLOCK = 165,
    ASTC_6x6_SRGB_BLOCK = 166,
    ASTC_8x5_UNORM_BLOCK = 167,
    ASTC_8x5_SRGB_BLOCK = 168,
    ASTC_8x6_UNORM_BLOCK = 169,
    ASTC_8x6_SRGB_BLOCK = 170,
    ASTC_8x8_UNORM_BLOCK = 171,
    ASTC_8x8_SRGB_BLOCK = 172,
    ASTC_10x5_UNORM_BLOCK = 173,
    ASTC_10x5_SRGB_BLOCK = 174,
    ASTC_10x6_UNORM_BLOCK = 175,
    ASTC_10x6_SRGB_BLOCK = 176,
    ASTC_10x8_UNORM_BLOCK = 177,
    ASTC_10x8_SRGB_BLOCK = 178,
    ASTC_10x10_UNORM_BLOCK = 179,
    ASTC_10x10_SRGB_BLOCK = 180,
    ASTC_12x10_UNORM_BLOCK = 181,
    ASTC_12x10_SRGB_BLOCK = 182,
    ASTC_12x12_UNORM_BLOCK = 183,
    ASTC_12x12_SRGB_BLOCK = 184,

    // Video frames: formats with more than one plane, and the single plane formats their planes are copied as. Vulkan
    // numbers these from 1000156000, past what a u16 holds, so each sits at its Vulkan value less 1000155000 and
    // ToVkFormat maps it back. A frame in one of the multi-planar formats is sampled through a SamplerYcbcrConversion.
    /** I420: Y, then Cb, then Cr, each in a plane of its own, the two chroma planes at half width and half height. */
    G8_B8_R8_3PLANE_420_UNORM = 1002,
    /** NV12: Y, then one plane of Cb and Cr pairs at half width and half height. */
    G8_B8R8_2PLANE_420_UNORM = 1003,
    /** One 10-bit component in the top bits of a 16-bit word: the Y plane of a P010 frame. */
    R10X6_UNORM_PACK16 = 1007,
    /** Two 10-bit components, each in the top bits of a 16-bit word: the chroma plane of a P010 frame. */
    R10X6G10X6_UNORM_2PACK16 = 1008,
    /** P010: NV12 with 10 bits in the top of each 16-bit sample, which 10-bit video decodes into. */
    G10X6_B10X6R10X6_2PLANE_420_UNORM_3PACK16 = 1013,

    EnumCount
};

#if RNDR_FORGE

/**
 * Convert PixelFormat to VkFormat.
 * @param format The PixelFormat to convert.
 * @return The corresponding VkFormat value.
 */
[[nodiscard]] RNDR_API VkFormat ToVkFormat(PixelFormat format);

/**
 * Convert VkFormat to PixelFormat.
 * @param format The VkFormat to convert.
 * @return The corresponding PixelFormat value.
 */
[[nodiscard]] RNDR_API PixelFormat FromVkFormat(VkFormat format);

#endif

/**
 * What a format delivers to a shader that reads it. Every normalised, scaled, sRGB and floating point
 * format arrives as a float, which is why those are one class and not several.
 */
enum class FormatNumericClass : u8
{
    Undefined,
    Float,
    SignedInt,
    UnsignedInt
};

/**
 * The numeric class of a format. A vertex attribute and the shader input reading it have to agree on this -
 * they need not agree on the component count, which Vulkan is happy to pad or truncate.
 * @param format The pixel format.
 * @return The class, or Undefined for PixelFormat::Undefined.
 */
[[nodiscard]] RNDR_API FormatNumericClass GetFormatNumericClass(PixelFormat format);

/**
 * Get the size of a pixel in bytes for the given format.
 * @param format The pixel format.
 * @return Size in bytes, or 0 for compressed, multi-planar and undefined formats. A plane of a multi-planar format has
 *         the size of GetPlaneFormat.
 */
[[nodiscard]] RNDR_API u32 GetPixelSize(PixelFormat format);

/**
 * How many planes an image of the format keeps its samples in.
 * @param format The pixel format.
 * @return 2 or 3 for a multi-planar format, 1 for every other one.
 */
[[nodiscard]] RNDR_API u32 GetPlaneCount(PixelFormat format);

/**
 * Check if the format holds YCbCr video samples that Vulkan only samples through a sampler YCbCr conversion: every
 * multi-planar format here.
 * @param format The pixel format.
 * @return True for such a format.
 */
[[nodiscard]] RNDR_API bool IsYcbcrFormat(PixelFormat format);

/**
 * The single plane format one plane of a multi-planar format is copied as: R8_UNORM for the Y plane of an NV12 frame,
 * R8G8_UNORM for its chroma plane.
 * @param format The pixel format.
 * @param plane Which plane, from 0.
 * @return The plane's format, the format itself for plane 0 of a single plane format, or Undefined for a plane the
 *         format does not have.
 */
[[nodiscard]] RNDR_API PixelFormat GetPlaneFormat(PixelFormat format, u32 plane);

/**
 * How much smaller than the image a plane is on each axis: 2 for the chroma planes of a 4:2:0 format, 1 otherwise. A
 * plane of an image `width` wide is `width / divisor` wide.
 * @param format The pixel format.
 * @param plane Which plane, from 0.
 * @return The divisor, the same on both axes for every format here.
 */
[[nodiscard]] RNDR_API u32 GetPlaneDivisor(PixelFormat format, u32 plane);

/**
 * Check if the format is a depth format.
 * @param format The pixel format.
 * @return True if the format contains a depth component.
 */
[[nodiscard]] RNDR_API bool IsDepthFormat(PixelFormat format);

/**
 * Check if the format is a stencil format.
 * @param format The pixel format.
 * @return True if the format contains a stencil component.
 */
[[nodiscard]] RNDR_API bool IsStencilFormat(PixelFormat format);

/**
 * Check if the format is a compressed format.
 * @param format The pixel format.
 * @return True if the format is compressed (BC, ETC2, EAC, or ASTC).
 */
[[nodiscard]] RNDR_API bool IsCompressedFormat(PixelFormat format);

/**
 * Check if the format is an sRGB format.
 * @param format The pixel format.
 * @return True if the format uses sRGB color space.
 */
[[nodiscard]] RNDR_API bool IsSrgbFormat(PixelFormat format);

/**
 * Get the number of components for the given format.
 * @param format The pixel format.
 * @return Number of components (e.g. 4 for RGBA), or 0 for compressed/undefined formats.
 */
[[nodiscard]] RNDR_API u32 GetComponentCount(PixelFormat format);

/**
 * Check if the format uses 8-bit per component.
 * @param format The pixel format.
 * @return True if each component is 8 bits.
 */
[[nodiscard]] RNDR_API bool IsLowPrecisionFormat(PixelFormat format);

/**
 * Check if the format uses 16-bit per component.
 * @param format The pixel format.
 * @return True if each component is 16 bits.
 */
[[nodiscard]] RNDR_API bool IsMediumPrecisionFormat(PixelFormat format);

/**
 * Check if the format uses 32-bit per component.
 * @param format The pixel format.
 * @return True if each component is 32 bits.
 */
[[nodiscard]] RNDR_API bool IsHighPrecisionFormat(PixelFormat format);

}  // namespace Rndr
