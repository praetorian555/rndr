#pragma once

#include "opal/container/array-view.h"
#include "opal/container/expected.h"
#include "opal/container/dynamic-array.h"
#include "opal/container/string.h"

#include "rndr/canvas/format.hpp"
#include "rndr/definitions.hpp"
#include "rndr/error-codes.hpp"
#include "rndr/export.h"

#if RNDR_WEB
#include "rndr/canvas/web.hpp"
#endif

OPAL_START_EXPORTED_TYPES

namespace Rndr
{
namespace Canvas
{

/** Type of the texture resource. */
enum class TextureType : u8
{
    Texture2D,
    Texture2DArray,
    CubeMap,
    EnumCount
};

/** Texture sampling filter. */
enum class TextureFilter : u8
{
    Nearest,
    Linear,
    EnumCount
};

/** Texture coordinate wrapping mode. */
enum class TextureWrap : u8
{
    Clamp,
    Border,
    Repeat,
    MirrorRepeat,
    MirrorOnce,
    EnumCount
};

/**
 * How an 8-bit image file's values are stored: as sRGB, which the GPU decodes to linear when it samples, for colors
 * people see; or as linear, read back as they are, for data such as normals, roughness, metalness and occlusion.
 */
enum class TextureColorSpace : u8
{
    Srgb,
    Linear,
    EnumCount
};

/** Border color used when wrap mode is Border. */
enum class BorderColor : u8
{
    TransparentBlack,
    OpaqueBlack,
    OpaqueWhite,
    EnumCount
};

struct TextureDesc
{
    /** Width of the texture in pixels. */
    i32 width = 0;

    /** Height of the texture in pixels. */
    i32 height = 0;

    /** Number of layers. Only used for Texture2DArray. */
    i32 array_size = 1;

    /** Type of the texture. */
    TextureType type = TextureType::Texture2D;

    /** Pixel format of the texture. */
    Format format = Format::RGBA8;

    /** Minification filter. */
    TextureFilter min_filter = TextureFilter::Linear;

    /** Magnification filter. */
    TextureFilter mag_filter = TextureFilter::Linear;

    /** Filter used when selecting mip level. Only used when use_mips is true. */
    TextureFilter mip_map_filter = TextureFilter::Linear;

    /** Maximum anisotropy level. Values > 1 enable anisotropic filtering. */
    f32 max_anisotropy = 1.0f;

    /** Horizontal wrap mode. */
    TextureWrap wrap_u = TextureWrap::Clamp;

    /** Vertical wrap mode. */
    TextureWrap wrap_v = TextureWrap::Clamp;

    /** Depth wrap mode. Used for Texture2DArray and CubeMap. */
    TextureWrap wrap_w = TextureWrap::Clamp;

    /** Border color when wrap mode is Border. */
    BorderColor border_color = BorderColor::OpaqueBlack;

    /** Generate mipmaps. */
    bool use_mips = false;

    /** Number of samples per pixel. Values > 1 create a multi-sample texture. */
    i32 sample_count = 1;

    /** Bias added to computed mip level. */
    f32 lod_bias = 0.0f;

    /** Minimum mip level to use. */
    i32 base_mip_level = 0;

    /** Maximum mip level to use. 0 means use all available levels. */
    i32 max_mip_level = 0;

    /** Minimum LOD value. */
    f32 min_lod = 0.0f;

    /** Maximum LOD value. The default, as OpenGL's, reaches every mip level; 0 keeps sampling to the base level. */
    f32 max_lod = 1000.0f;
};

/**
 * GPU texture resource. Move-only, RAII.
 */
class RNDR_API Texture
{
public:
    Texture() = default;
    /**
     * Create a GPU texture. Requires an active Canvas context on the calling thread.
     * @param desc Texture descriptor.
     * @param init_data Optional initial pixel data.
     * @param name Debug name for GPU debugging tools.
     * @return The texture, ErrorCode::InvalidArgument for a desc that asks for what a texture cannot be -
     *         non-positive dimensions, a Texture2DArray with no layers - or the code the failing GL call
     *         maps to. The reason is logged at error level. On the web also ErrorCode::FeatureNotSupported for
     *         what WebGPU lacks: RGB8 and SRGB8, TextureWrap::Border and MirrorOnce, a sample count other than 1
     *         or 4, a multi-sample array or cube map, and initial data for a depth format. With use_mips the levels
     *         are generated from initial data as on the desktop, except for R32F, RG32F and RGBA32F, which WebGPU does
     *         not filter.
     */
    [[nodiscard]] static Opal::Expected<Texture, ErrorCode> Create(const TextureDesc& desc,
                                                                   const Opal::ArrayView<const u8>& init_data = {},
                                                                   Opal::StringViewUtf8 name = {});
    ~Texture();

    Texture(const Texture&) = delete;
    Texture& operator=(const Texture&) = delete;
    Texture(Texture&& other) noexcept;
    Texture& operator=(Texture&& other) noexcept;

    /**
     * Load a texture from an image file. Supports PNG, JPEG, HDR (via stbi).
     * Width, height, and format are determined from the file. Sampling parameters (filters, wrap modes, etc.)
     * are taken from the provided descriptor. Requires an active Canvas context on the calling thread.
     * @param file_path Path to the image file.
     * @param desc Texture descriptor for sampling parameters. Width, height, and format fields are overridden.
     * @param flip_vertically If true, flip the image vertically. Only applies to stbi-loaded images.
     * @param color_space How an 8-bit image is stored: SRGBA8 for Srgb, RGBA8 for Linear. HDR and KTX files keep their
     *                    own format.
     * @param debug_name Debug name for GPU debugging tools.
     * @return The texture, ErrorCode::FileNotFound when the path names nothing,
     *         ErrorCode::UnsupportedFormat for a KTX format this backend does not map,
     *         ErrorCode::CorruptData for a file no loader here could decode, or whatever creating the
     *         texture reports. The reason is logged at error level.
     */
    [[nodiscard]] static Opal::Expected<Texture, ErrorCode> FromFile(const Opal::StringUtf8& file_path, TextureDesc desc = {},
                                                                     bool flip_vertically = false,
                                                                     TextureColorSpace color_space = TextureColorSpace::Srgb,
                                                                     Opal::StringUtf8 debug_name = {});

    /**
     * Create a cubemap texture from an equirectangular image file. The image is loaded, converted
     * to 6 cubemap faces using bilinear sampling, and uploaded as a CubeMap texture. Requires an
     * active Canvas context on the calling thread.
     * @param file_path Path to the equirectangular image file (PNG, JPEG, HDR).
     * @param face_size Size of each cubemap face in pixels. If 0, the smallest power of two at least the image width
     *                  divided by pi, at which the middle of a face keeps every texel the image has around its equator.
     * @param desc Texture descriptor for sampling parameters. Width, height, format, and type fields are overridden.
     * @param debug_name Debug name for GPU debugging tools.
     * @return The cubemap texture, ErrorCode::FileNotFound when the path names nothing,
     *         ErrorCode::CorruptData for a file stbi could not decode, or whatever creating the texture
     *         reports. The reason is logged at error level.
     */
    [[nodiscard]] static Opal::Expected<Texture, ErrorCode> FromEquirectangular(const Opal::StringUtf8& file_path, i32 face_size = 0,
                                                                                TextureDesc desc = {}, Opal::StringUtf8 debug_name = {});

    /**
     * Copy this texture into a new one with the same desc and sampler parameters. Only the base mip level
     * is copied; when the texture uses mips the caller regenerates them on the clone.
     * @return The clone, ErrorCode::InvalidArgument for an invalid texture, or the code the failing GL
     *         call maps to.
     */
    [[nodiscard]] Opal::Expected<Texture, ErrorCode> Clone() const;
    void Destroy();

    /**
     * Upload pixel data to the entire base mip level of a single-sample Texture2D.
     * @param data Pixel data to upload. Must be exactly width * height * pixel_size bytes.
     * @return ErrorCode::Success, ErrorCode::InvalidArgument when the texture is invalid, multi-sample,
     *         not a Texture2D or the data size is wrong, or the code the failing GL call maps to.
     */
    [[nodiscard]] ErrorCode Update(const Opal::ArrayView<const u8>& data) const;

    /**
     * Upload pixel data to a rectangular sub-region of a single-sample Texture2D mip level.
     * @param data Pixel data to upload. Must be exactly width * height * pixel_size bytes.
     * @param x Horizontal texel offset of the region within the mip level.
     * @param y Vertical texel offset of the region within the mip level.
     * @param width Width of the region in texels.
     * @param height Height of the region in texels.
     * @param mip_level Target mip level. Defaults to 0.
     * @return ErrorCode::Success, ErrorCode::InvalidArgument when the texture is invalid, multi-sample,
     *         not a Texture2D or the data size does not match the region, ErrorCode::OutOfBounds when the
     *         region or mip level does not fit, or the code the failing GL call maps to.
     */
    [[nodiscard]] ErrorCode UpdateRegion(const Opal::ArrayView<const u8>& data, i32 x, i32 y, i32 width, i32 height,
                                         i32 mip_level = 0) const;

    /**
     * Upload pixel data to one full layer of a Texture2DArray or one face of a CubeMap, at a mip level.
     * @param data Pixel data to upload. Must be exactly mip_width * mip_height * pixel_size bytes, where the
     *        mip dimensions are the texture dimensions halved per mip level (clamped to 1).
     * @param layer Array layer index for Texture2DArray, or face index [0, 5] for CubeMap.
     * @param mip_level Target mip level. Defaults to 0.
     * @return ErrorCode::Success, ErrorCode::InvalidArgument when the texture is invalid, multi-sample,
     *         not a Texture2DArray or CubeMap or the data size does not match the layer,
     *         ErrorCode::OutOfBounds when the layer or mip level does not fit, or the code the failing GL
     *         call maps to.
     */
    [[nodiscard]] ErrorCode UpdateLayer(const Opal::ArrayView<const u8>& data, i32 layer, i32 mip_level = 0) const;

    /**
     * Upload pixel data to a sub-region of one layer of a Texture2DArray, or of one face of a CubeMap, at a
     * mip level. The layer equivalent of UpdateRegion: a caller that packs many small items into a layer -- a
     * glyph atlas page, a sprite sheet -- updates only what changed instead of re-uploading the whole layer.
     * @param data Pixel data to upload. Must be exactly width * height * pixel_size bytes, rows tightly packed
     *        top-to-bottom with no padding.
     * @param layer Array layer index for Texture2DArray, or face index [0, 5] for CubeMap.
     * @param x Left edge of the target region, in texels.
     * @param y Top edge of the target region, in texels.
     * @param width Width of the target region, in texels.
     * @param height Height of the target region, in texels.
     * @param mip_level Target mip level. Defaults to 0.
     * @return ErrorCode::Success, ErrorCode::InvalidArgument when the texture is invalid, multi-sample,
     *         not a Texture2DArray or CubeMap or the data size does not match the region,
     *         ErrorCode::OutOfBounds when the layer, mip level or region does not fit, or the code the
     *         failing GL call maps to.
     */
    [[nodiscard]] ErrorCode UpdateLayerRegion(const Opal::ArrayView<const u8>& data, i32 layer, i32 x, i32 y, i32 width, i32 height,
                                              i32 mip_level = 0) const;

    /**
     * Read back the entire mip level of a single-sample Texture2D into CPU memory.
     * @param mip_level Mip level to read. Defaults to 0.
     * @return Pixel data, mip_width * mip_height * pixel_size bytes; ErrorCode::InvalidArgument when the
     *         texture is invalid, multi-sample or not a Texture2D; ErrorCode::OutOfBounds when the mip
     *         level does not fit.
     */
    [[nodiscard]] Opal::Expected<Opal::DynamicArray<u8>, ErrorCode> Read(i32 mip_level = 0) const;

    /**
     * Read back a rectangular sub-region of a single-sample Texture2D mip level into CPU memory.
     * @param x Horizontal texel offset of the region within the mip level.
     * @param y Vertical texel offset of the region within the mip level.
     * @param width Width of the region in texels.
     * @param height Height of the region in texels.
     * @param mip_level Mip level to read. Defaults to 0.
     * @return Pixel data, width * height * pixel_size bytes; ErrorCode::InvalidArgument when the texture is
     *         invalid, multi-sample or not a Texture2D; ErrorCode::OutOfBounds when the region or mip level
     *         does not fit.
     */
    [[nodiscard]] Opal::Expected<Opal::DynamicArray<u8>, ErrorCode> ReadRegion(i32 x, i32 y, i32 width, i32 height,
                                                                               i32 mip_level = 0) const;

    /**
     * Read back one full layer of a Texture2DArray or one face of a CubeMap, at a mip level, into CPU memory.
     * @param layer Array layer index for Texture2DArray, or face index [0, 5] for CubeMap.
     * @param mip_level Mip level to read. Defaults to 0.
     * @return Pixel data, mip_width * mip_height * pixel_size bytes; ErrorCode::InvalidArgument when the
     *         texture is invalid, multi-sample or not a Texture2DArray or CubeMap; ErrorCode::OutOfBounds
     *         when the layer or mip level does not fit.
     */
    [[nodiscard]] Opal::Expected<Opal::DynamicArray<u8>, ErrorCode> ReadLayer(i32 layer, i32 mip_level = 0) const;

#if RNDR_WEB
    /**
     * Read back a whole mip level of a single-sample Texture2D, as Read does on the desktop, where Read reports
     * ErrorCode::FeatureNotSupported. The copy is queued after everything submitted so far.
     * @return ErrorCode::Success, after which @p callback is called once with mip_width * mip_height * pixel_size
     *         bytes; ErrorCode::InvalidArgument when the texture is invalid, multi-sample or not a Texture2D;
     *         ErrorCode::OutOfBounds when the mip level does not fit; ErrorCode::FeatureNotSupported for D24S8, which
     *         WebGPU does not copy out. On an error @p callback is not called.
     */
    [[nodiscard]] ErrorCode ReadAsync(i32 mip_level, ReadCallback callback) const;

    /** ReadLayer's asynchronous form, reporting as ReadAsync does, for a Texture2DArray or CubeMap. */
    [[nodiscard]] ErrorCode ReadLayerAsync(i32 layer, i32 mip_level, ReadCallback callback) const;
#endif

    [[nodiscard]] bool IsValid() const;
    [[nodiscard]] const TextureDesc& GetDesc() const;

    /** Number of mip levels the texture was allocated with. 1 when mips are disabled. */
    [[nodiscard]] i32 GetMipLevelCount() const;

    [[nodiscard]] const Opal::StringUtf8& GetName() const;
#if RNDR_WEB
    [[nodiscard]] WGPUTexture GetNativeHandle() const;

    /** The view a shader samples: every layer, the levels from base_mip_level to max_mip_level. */
    [[nodiscard]] WGPUTextureView GetNativeView() const;

    /** The sampler the desc describes. Null for a multi-sample texture, which is not sampled through one. */
    [[nodiscard]] WGPUSampler GetNativeSampler() const;
#else
    [[nodiscard]] u32 GetNativeHandle() const;
#endif

private:
    TextureDesc m_desc;
#if RNDR_WEB
    WebTexture m_handle;
    WebTextureView m_view;
    WebSampler m_sampler;
#else
    u32 m_handle = 0;
#endif
    i32 m_max_mip_levels = 0;
    Opal::StringUtf8 m_name;
};

}  // namespace Canvas
}  // namespace Rndr

OPAL_END_EXPORTED_TYPES
