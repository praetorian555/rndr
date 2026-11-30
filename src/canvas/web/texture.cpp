#include "rndr/canvas/texture.hpp"

#include "canvas/web/device.hpp"
#include "rndr/log.hpp"
#include "rndr/trace.hpp"

namespace
{

using Rndr::i32;
using Rndr::u32;
using Rndr::u64;
using Rndr::Canvas::Format;
using Rndr::Canvas::TextureDesc;
using Rndr::Canvas::TextureFilter;
using Rndr::Canvas::TextureType;
using Rndr::Canvas::TextureWrap;

constexpr i32 k_cube_face_count = 6;

struct WebFormatInfo
{
    WGPUTextureFormat format = WGPUTextureFormat_Undefined;
    i32 pixel_size = 0;
};

/** The WebGPU format of a pixel format, or Undefined for RGB8, SRGB8 and the vertex formats, which have none. */
WebFormatInfo ToWebFormat(Format format)
{
    switch (format)
    {
        case Format::R8:
            return {WGPUTextureFormat_R8Unorm, 1};
        case Format::RG8:
            return {WGPUTextureFormat_RG8Unorm, 2};
        case Format::RGBA8:
            return {WGPUTextureFormat_RGBA8Unorm, 4};
        case Format::SRGBA8:
            return {WGPUTextureFormat_RGBA8UnormSrgb, 4};
        case Format::R16F:
            return {WGPUTextureFormat_R16Float, 2};
        case Format::RG16F:
            return {WGPUTextureFormat_RG16Float, 4};
        case Format::RGBA16F:
            return {WGPUTextureFormat_RGBA16Float, 8};
        case Format::R32F:
            return {WGPUTextureFormat_R32Float, 4};
        case Format::RG32F:
            return {WGPUTextureFormat_RG32Float, 8};
        case Format::RGBA32F:
            return {WGPUTextureFormat_RGBA32Float, 16};
        case Format::D24S8:
            return {WGPUTextureFormat_Depth24PlusStencil8, 4};
        case Format::D32F:
            return {WGPUTextureFormat_Depth32Float, 4};
        default:
            return {};
    }
}

bool IsDepthFormat(Format format)
{
    return format == Format::D24S8 || format == Format::D32F;
}

bool IsFloat32(Format format)
{
    return format == Format::R32F || format == Format::RG32F || format == Format::RGBA32F;
}

const char* WrapName(TextureWrap wrap)
{
    return wrap == TextureWrap::Border ? "TextureWrap::Border" : "TextureWrap::MirrorOnce";
}

bool HasNoAddressMode(TextureWrap wrap)
{
    return wrap == TextureWrap::Border || wrap == TextureWrap::MirrorOnce;
}

WGPUAddressMode ToWebAddressMode(TextureWrap wrap)
{
    switch (wrap)
    {
        case TextureWrap::Repeat:
            return WGPUAddressMode_Repeat;
        case TextureWrap::MirrorRepeat:
            return WGPUAddressMode_MirrorRepeat;
        case TextureWrap::Clamp:
        default:
            return WGPUAddressMode_ClampToEdge;
    }
}

WGPUFilterMode ToWebFilter(TextureFilter filter)
{
    return filter == TextureFilter::Nearest ? WGPUFilterMode_Nearest : WGPUFilterMode_Linear;
}

WGPUMipmapFilterMode ToWebMipmapFilter(TextureFilter filter)
{
    return filter == TextureFilter::Nearest ? WGPUMipmapFilterMode_Nearest : WGPUMipmapFilterMode_Linear;
}

i32 CalcMipLevels(i32 width, i32 height)
{
    i32 max_dim = width > height ? width : height;
    i32 levels = 1;
    while (max_dim > 1)
    {
        max_dim >>= 1;
        levels++;
    }
    return levels;
}

i32 MipDimension(i32 base, i32 mip_level)
{
    const i32 value = base >> mip_level;
    return value > 1 ? value : 1;
}

/** Layers the texture is allocated with: array_size for an array, 6 for a cube map, 1 otherwise. */
i32 LayerCount(const TextureDesc& desc)
{
    switch (desc.type)
    {
        case TextureType::Texture2DArray:
            return desc.array_size;
        case TextureType::CubeMap:
            return k_cube_face_count;
        default:
            return 1;
    }
}

/** What WebGPU cannot make, refused before anything is created. */
Rndr::ErrorCode ValidateDesc(const TextureDesc& desc)
{
    if (desc.width <= 0 || desc.height <= 0)
    {
        RNDR_LOG_ERROR("Canvas: Texture dimensions must be positive");
        return Rndr::ErrorCode::InvalidArgument;
    }
    if (desc.type == TextureType::Texture2DArray && desc.array_size <= 0)
    {
        RNDR_LOG_ERROR("Canvas: Texture2DArray must have array_size > 0");
        return Rndr::ErrorCode::InvalidArgument;
    }
    if (desc.type == TextureType::CubeMap && desc.width != desc.height)
    {
        RNDR_LOG_ERROR("Canvas: A cube map's faces must be square, and {}x{} is not", desc.width, desc.height);
        return Rndr::ErrorCode::InvalidArgument;
    }
    if (desc.format == Format::RGB8 || desc.format == Format::SRGB8)
    {
        RNDR_LOG_ERROR("Canvas: WebGPU has no three-channel format; use RGBA8 or SRGBA8 instead of RGB8 or SRGB8");
        return Rndr::ErrorCode::FeatureNotSupported;
    }
    if (ToWebFormat(desc.format).format == WGPUTextureFormat_Undefined)
    {
        RNDR_LOG_ERROR("Canvas: A texture needs a pixel format, not a vertex format");
        return Rndr::ErrorCode::InvalidArgument;
    }
    for (const TextureWrap wrap : {desc.wrap_u, desc.wrap_v, desc.wrap_w})
    {
        if (HasNoAddressMode(wrap))
        {
            RNDR_LOG_ERROR("Canvas: WebGPU has no address mode for {}; use Clamp, or a border drawn into the texture", WrapName(wrap));
            return Rndr::ErrorCode::FeatureNotSupported;
        }
    }
    if (desc.sample_count > 1)
    {
        if (desc.sample_count != 4)
        {
            RNDR_LOG_ERROR("Canvas: WebGPU has sample counts of 1 and 4, not {}", desc.sample_count);
            return Rndr::ErrorCode::FeatureNotSupported;
        }
        if (desc.type != TextureType::Texture2D)
        {
            RNDR_LOG_ERROR("Canvas: WebGPU has no multi-sample arrays or cube maps; resolve into one instead");
            return Rndr::ErrorCode::FeatureNotSupported;
        }
    }
    return Rndr::ErrorCode::Success;
}

WGPUTextureViewDimension SampledViewDimension(const TextureDesc& desc)
{
    switch (desc.type)
    {
        case TextureType::Texture2DArray:
            return WGPUTextureViewDimension_2DArray;
        case TextureType::CubeMap:
            return WGPUTextureViewDimension_Cube;
        default:
            return WGPUTextureViewDimension_2D;
    }
}

/** The levels GL's base and max level select: max_mip_level is the last one, inclusive, and 0 means the last there is. */
void SampledLevels(const TextureDesc& desc, i32 level_count, u32& out_base, u32& out_count)
{
    const i32 base = desc.base_mip_level < 0 ? 0 : (desc.base_mip_level >= level_count ? level_count - 1 : desc.base_mip_level);
    i32 last = desc.max_mip_level == 0 ? level_count - 1 : desc.max_mip_level;
    last = last >= level_count ? level_count - 1 : last;
    last = last < base ? base : last;
    out_base = static_cast<u32>(base);
    out_count = static_cast<u32>(last - base + 1);
}

WGPUSampler CreateSampler(const TextureDesc& desc, const Opal::StringUtf8& name)
{
    WGPUSamplerDescriptor sampler_desc = WGPU_SAMPLER_DESCRIPTOR_INIT;
    sampler_desc.label = Rndr::Canvas::Web::ToStringView(name);
    sampler_desc.addressModeU = ToWebAddressMode(desc.wrap_u);
    sampler_desc.addressModeV = ToWebAddressMode(desc.wrap_v);
    sampler_desc.addressModeW = ToWebAddressMode(desc.wrap_w);
    sampler_desc.magFilter = ToWebFilter(desc.mag_filter);
    sampler_desc.minFilter = ToWebFilter(desc.min_filter);
    sampler_desc.mipmapFilter = desc.use_mips ? ToWebMipmapFilter(desc.mip_map_filter) : WGPUMipmapFilterMode_Nearest;
    // GL clamps the level of detail the same way; its default max_lod of 0 also keeps sampling on the base level.
    sampler_desc.lodMinClamp = desc.min_lod;
    sampler_desc.lodMaxClamp = desc.max_lod < desc.min_lod ? desc.min_lod : desc.max_lod;
    // WebGPU takes anisotropy only when every filter is linear, and at most 16.
    const bool all_linear = desc.mag_filter == TextureFilter::Linear && desc.min_filter == TextureFilter::Linear &&
                            sampler_desc.mipmapFilter == WGPUMipmapFilterMode_Linear;
    const Rndr::f32 anisotropy = desc.max_anisotropy > 16.0f ? 16.0f : desc.max_anisotropy;
    sampler_desc.maxAnisotropy = all_linear && anisotropy > 1.0f ? static_cast<Rndr::u16>(anisotropy) : 1;
    if (desc.lod_bias != 0.0f)
    {
        RNDR_LOG_WARNING("Canvas: WebGPU samplers have no level of detail bias, so the texture's {} is ignored", desc.lod_bias);
    }
    return wgpuDeviceCreateSampler(Rndr::Canvas::Web::GetDevice(), &sampler_desc);
}

/** Write rows of pixels into one or more layers of a mip level. */
void WriteTexture(WGPUTexture texture, const Rndr::u8* data, u64 size, i32 pixel_size, i32 x, i32 y, i32 layer, i32 width, i32 height,
                  i32 layer_count, i32 mip_level)
{
    WGPUTexelCopyTextureInfo destination = WGPU_TEXEL_COPY_TEXTURE_INFO_INIT;
    destination.texture = texture;
    destination.mipLevel = static_cast<u32>(mip_level);
    destination.origin = WGPUOrigin3D{static_cast<u32>(x), static_cast<u32>(y), static_cast<u32>(layer)};
    WGPUTexelCopyBufferLayout layout = WGPU_TEXEL_COPY_BUFFER_LAYOUT_INIT;
    layout.bytesPerRow = static_cast<u32>(width * pixel_size);
    layout.rowsPerImage = static_cast<u32>(height);
    const WGPUExtent3D extent{static_cast<u32>(width), static_cast<u32>(height), static_cast<u32>(layer_count)};
    wgpuQueueWriteTexture(Rndr::Canvas::Web::GetQueue(), &destination, data, size, &layout, &extent);
}

Rndr::ErrorCode ValidateCpuAccess(bool is_valid, const TextureDesc& desc)
{
    if (!is_valid)
    {
        RNDR_LOG_ERROR("Canvas: Cannot transfer pixel data for an invalid texture");
        return Rndr::ErrorCode::InvalidArgument;
    }
    if (desc.sample_count > 1)
    {
        RNDR_LOG_ERROR("Canvas: Cannot transfer pixel data for a multi-sample texture");
        return Rndr::ErrorCode::InvalidArgument;
    }
    return Rndr::ErrorCode::Success;
}

/** WebGPU copies neither depth format in, and copies D24S8 out not at all. */
Rndr::ErrorCode ValidateWebCopy(const TextureDesc& desc, bool is_upload)
{
    if (is_upload && IsDepthFormat(desc.format))
    {
        RNDR_LOG_ERROR("Canvas: WebGPU does not copy pixel data into a depth texture; draw the depth instead");
        return Rndr::ErrorCode::FeatureNotSupported;
    }
    if (!is_upload && desc.format == Format::D24S8)
    {
        RNDR_LOG_ERROR("Canvas: WebGPU does not copy a D24S8 texture out; use D32F to read depth back");
        return Rndr::ErrorCode::FeatureNotSupported;
    }
    return Rndr::ErrorCode::Success;
}

/** The layer count of an array or a cube map, or 0 with the error logged for any other type. */
i32 SelectableLayers(const TextureDesc& desc, const char* what)
{
    if (desc.type == TextureType::Texture2DArray)
    {
        return desc.array_size;
    }
    if (desc.type == TextureType::CubeMap)
    {
        return k_cube_face_count;
    }
    RNDR_LOG_ERROR("Canvas: {} is only supported for Texture2DArray and CubeMap", what);
    return 0;
}

}  // namespace

Opal::Expected<Rndr::Canvas::Texture, Rndr::ErrorCode> Rndr::Canvas::Texture::Create(const TextureDesc& desc,
                                                                                     const Opal::ArrayView<const u8>& init_data,
                                                                                     Opal::StringViewUtf8 name)
{
    RNDR_CPU_EVENT_SCOPED("Canvas::Texture::Create");
    using ResultType = Opal::Expected<Texture, ErrorCode>;

    RNDR_CANVAS_CHECK_EXPECTED(Web::RequireDevice("A texture"), ResultType);
    RNDR_CANVAS_CHECK_EXPECTED(ValidateDesc(desc), ResultType);
    const bool multisample = desc.sample_count > 1;
    const WebFormatInfo format = ToWebFormat(desc.format);
    const i32 layer_count = LayerCount(desc);
    const u64 init_size = static_cast<u64>(desc.width) * desc.height * format.pixel_size * layer_count;
    if (!init_data.IsEmpty())
    {
        RNDR_CANVAS_CHECK_EXPECTED(ValidateWebCopy(desc, true), ResultType);
        if (multisample)
        {
            RNDR_LOG_ERROR("Canvas: A multi-sample texture takes no initial data");
            return ResultType(ErrorCode::InvalidArgument);
        }
        if (init_data.GetSize() < init_size)
        {
            RNDR_LOG_ERROR("Canvas: Initial data has {} bytes and the texture needs {}", init_data.GetSize(), init_size);
            return ResultType(ErrorCode::InvalidArgument);
        }
    }

    Texture texture;
    texture.m_desc = desc;
    OPAL_TRY_LET(texture.m_name, name.ToString());
    // WebGPU allocates a multi-sample texture with one level only.
    texture.m_max_mip_levels = desc.use_mips && !multisample ? CalcMipLevels(desc.width, desc.height) : 1;

    WGPUTextureDescriptor texture_desc = WGPU_TEXTURE_DESCRIPTOR_INIT;
    texture_desc.label = Web::ToStringView(texture.m_name);
    texture_desc.size = WGPUExtent3D{static_cast<u32>(desc.width), static_cast<u32>(desc.height), static_cast<u32>(layer_count)};
    texture_desc.format = format.format;
    texture_desc.mipLevelCount = static_cast<u32>(texture.m_max_mip_levels);
    texture_desc.sampleCount = multisample ? 4 : 1;
    texture_desc.usage = WGPUTextureUsage_TextureBinding | WGPUTextureUsage_RenderAttachment;
    if (!multisample)
    {
        texture_desc.usage |= WGPUTextureUsage_CopySrc | WGPUTextureUsage_CopyDst;
    }
    texture.m_handle.Reset(wgpuDeviceCreateTexture(Web::GetDevice(), &texture_desc));
    if (!texture.m_handle.IsValid())
    {
        RNDR_LOG_ERROR("Canvas: Failed to create WebGPU texture");
        return ResultType(ErrorCode::GraphicsAPIError);
    }

    WGPUTextureViewDescriptor view_desc = WGPU_TEXTURE_VIEW_DESCRIPTOR_INIT;
    view_desc.label = texture_desc.label;
    view_desc.dimension = SampledViewDimension(desc);
    SampledLevels(desc, texture.m_max_mip_levels, view_desc.baseMipLevel, view_desc.mipLevelCount);
    view_desc.arrayLayerCount = static_cast<u32>(layer_count);
    // A shader samples depth, never the stencil of D24S8.
    view_desc.aspect = IsDepthFormat(desc.format) ? WGPUTextureAspect_DepthOnly : WGPUTextureAspect_All;
    texture.m_view.Reset(wgpuTextureCreateView(texture.m_handle.Get(), &view_desc));
    if (!multisample)
    {
        texture.m_sampler.Reset(CreateSampler(desc, texture.m_name));
    }

    if (!init_data.IsEmpty())
    {
        WriteTexture(texture.m_handle.Get(), init_data.GetData(), init_size, format.pixel_size, 0, 0, 0, desc.width, desc.height,
                     layer_count, 0);
        // As glGenerateMipmap does after the upload. WebGPU filters 32-bit floats only with an optional feature, so their
        // levels are not made.
        if (texture.m_max_mip_levels > 1)
        {
            if (IsFloat32(desc.format))
            {
                RNDR_LOG_WARNING("Canvas: WebGPU does not filter 32-bit float textures, so the levels of '{}' are not generated",
                                 *texture.m_name);
            }
            else
            {
                Web::GenerateMips(texture.m_handle.Get(), format.format, static_cast<u32>(desc.width), static_cast<u32>(desc.height),
                                  static_cast<u32>(layer_count), static_cast<u32>(texture.m_max_mip_levels));
            }
        }
    }
    return ResultType(std::move(texture));
}

Rndr::Canvas::Texture::~Texture()
{
    Destroy();
}

Rndr::Canvas::Texture::Texture(Texture&& other) noexcept
    : m_desc(other.m_desc),
      m_handle(std::move(other.m_handle)),
      m_view(std::move(other.m_view)),
      m_sampler(std::move(other.m_sampler)),
      m_max_mip_levels(other.m_max_mip_levels),
      m_name(std::move(other.m_name))
{
    other.m_desc = {};
    other.m_max_mip_levels = 0;
}

Rndr::Canvas::Texture& Rndr::Canvas::Texture::operator=(Texture&& other) noexcept
{
    if (this != &other)
    {
        Destroy();
        m_desc = other.m_desc;
        m_handle = std::move(other.m_handle);
        m_view = std::move(other.m_view);
        m_sampler = std::move(other.m_sampler);
        m_max_mip_levels = other.m_max_mip_levels;
        m_name = std::move(other.m_name);
        other.m_desc = {};
        other.m_max_mip_levels = 0;
    }
    return *this;
}

Opal::Expected<Rndr::Canvas::Texture, Rndr::ErrorCode> Rndr::Canvas::Texture::Clone() const
{
    using ResultType = Opal::Expected<Texture, ErrorCode>;
    if (!IsValid())
    {
        RNDR_LOG_ERROR("Canvas: Cannot clone an invalid texture");
        return ResultType(ErrorCode::InvalidArgument);
    }
    if (m_desc.sample_count > 1)
    {
        RNDR_LOG_ERROR("Canvas: WebGPU does not copy a multi-sample texture, so it cannot be cloned");
        return ResultType(ErrorCode::FeatureNotSupported);
    }

    ResultType clone_result = Create(m_desc, {}, m_name);
    if (!clone_result.HasValue())
    {
        return clone_result;
    }
    WGPUTexelCopyTextureInfo source = WGPU_TEXEL_COPY_TEXTURE_INFO_INIT;
    source.texture = m_handle.Get();
    WGPUTexelCopyTextureInfo destination = WGPU_TEXEL_COPY_TEXTURE_INFO_INIT;
    destination.texture = clone_result.GetValue().m_handle.Get();
    const WGPUExtent3D extent{static_cast<u32>(m_desc.width), static_cast<u32>(m_desc.height), static_cast<u32>(LayerCount(m_desc))};
    WGPUCommandEncoder encoder = wgpuDeviceCreateCommandEncoder(Web::GetDevice(), nullptr);
    wgpuCommandEncoderCopyTextureToTexture(encoder, &source, &destination, &extent);
    WGPUCommandBuffer commands = wgpuCommandEncoderFinish(encoder, nullptr);
    wgpuQueueSubmit(Web::GetQueue(), 1, &commands);
    wgpuCommandBufferRelease(commands);
    wgpuCommandEncoderRelease(encoder);
    return clone_result;
}

void Rndr::Canvas::Texture::Destroy()
{
    if (m_handle.IsValid())
    {
        m_sampler.Reset();
        m_view.Reset();
        wgpuTextureDestroy(m_handle.Get());
        m_handle.Reset();
        m_desc = {};
        m_max_mip_levels = 0;
    }
}

Rndr::ErrorCode Rndr::Canvas::Texture::Update(const Opal::ArrayView<const u8>& data) const
{
    return UpdateRegion(data, 0, 0, m_desc.width, m_desc.height, 0);
}

Rndr::ErrorCode Rndr::Canvas::Texture::UpdateRegion(const Opal::ArrayView<const u8>& data, i32 x, i32 y, i32 width, i32 height,
                                                    i32 mip_level) const
{
    RNDR_CPU_EVENT_SCOPED("Canvas::Texture::UpdateRegion");

    RNDR_CANVAS_CHECK(ValidateCpuAccess(IsValid(), m_desc));
    if (m_desc.type != TextureType::Texture2D)
    {
        RNDR_LOG_ERROR("Canvas: UpdateRegion is only supported for Texture2D");
        return ErrorCode::InvalidArgument;
    }
    if (mip_level < 0 || mip_level >= m_max_mip_levels)
    {
        RNDR_LOG_ERROR("Canvas: Mip level is out of range");
        return ErrorCode::OutOfBounds;
    }
    const i32 mip_width = MipDimension(m_desc.width, mip_level);
    const i32 mip_height = MipDimension(m_desc.height, mip_level);
    if (x < 0 || y < 0 || width <= 0 || height <= 0 || x + width > mip_width || y + height > mip_height)
    {
        RNDR_LOG_ERROR("Canvas: Update region is out of bounds");
        return ErrorCode::OutOfBounds;
    }
    const i32 pixel_size = ToWebFormat(m_desc.format).pixel_size;
    const u64 expected_size = static_cast<u64>(width) * height * pixel_size;
    if (data.GetSize() != expected_size)
    {
        RNDR_LOG_ERROR("Canvas: Update data size does not match the region");
        return ErrorCode::InvalidArgument;
    }
    RNDR_CANVAS_CHECK(ValidateWebCopy(m_desc, true));

    WriteTexture(m_handle.Get(), data.GetData(), data.GetSize(), pixel_size, x, y, 0, width, height, 1, mip_level);
    return ErrorCode::Success;
}

Rndr::ErrorCode Rndr::Canvas::Texture::UpdateLayer(const Opal::ArrayView<const u8>& data, i32 layer, i32 mip_level) const
{
    // A level out of range is reported by UpdateLayerRegion; here it only must not shift by a negative amount.
    const i32 size_level = mip_level < 0 || mip_level >= m_max_mip_levels ? 0 : mip_level;
    return UpdateLayerRegion(data, layer, 0, 0, MipDimension(m_desc.width, size_level), MipDimension(m_desc.height, size_level),
                             mip_level);
}

Rndr::ErrorCode Rndr::Canvas::Texture::UpdateLayerRegion(const Opal::ArrayView<const u8>& data, i32 layer, i32 x, i32 y, i32 width,
                                                         i32 height, i32 mip_level) const
{
    RNDR_CPU_EVENT_SCOPED("Canvas::Texture::UpdateLayerRegion");

    RNDR_CANVAS_CHECK(ValidateCpuAccess(IsValid(), m_desc));
    const i32 layer_count = SelectableLayers(m_desc, "UpdateLayerRegion");
    if (layer_count == 0)
    {
        return ErrorCode::InvalidArgument;
    }
    if (layer < 0 || layer >= layer_count)
    {
        RNDR_LOG_ERROR("Canvas: Layer is out of range");
        return ErrorCode::OutOfBounds;
    }
    if (mip_level < 0 || mip_level >= m_max_mip_levels)
    {
        RNDR_LOG_ERROR("Canvas: Mip level is out of range");
        return ErrorCode::OutOfBounds;
    }
    const i32 mip_width = MipDimension(m_desc.width, mip_level);
    const i32 mip_height = MipDimension(m_desc.height, mip_level);
    if (x < 0 || y < 0 || width <= 0 || height <= 0 || x + width > mip_width || y + height > mip_height)
    {
        RNDR_LOG_ERROR("Canvas: Update region is out of bounds");
        return ErrorCode::OutOfBounds;
    }
    const i32 pixel_size = ToWebFormat(m_desc.format).pixel_size;
    const u64 expected_size = static_cast<u64>(width) * height * pixel_size;
    if (data.GetSize() != expected_size)
    {
        RNDR_LOG_ERROR("Canvas: Update data size does not match the region");
        return ErrorCode::InvalidArgument;
    }
    RNDR_CANVAS_CHECK(ValidateWebCopy(m_desc, true));

    WriteTexture(m_handle.Get(), data.GetData(), data.GetSize(), pixel_size, x, y, layer, width, height, 1, mip_level);
    return ErrorCode::Success;
}

Opal::Expected<Opal::DynamicArray<Rndr::u8>, Rndr::ErrorCode> Rndr::Canvas::Texture::Read(i32 mip_level) const
{
    (void)mip_level;
    RNDR_LOG_ERROR("Canvas: The web cannot wait for the GPU, so reading a texture back is ReadAsync there");
    return Opal::Expected<Opal::DynamicArray<u8>, ErrorCode>(ErrorCode::FeatureNotSupported);
}

Opal::Expected<Opal::DynamicArray<Rndr::u8>, Rndr::ErrorCode> Rndr::Canvas::Texture::ReadRegion(i32 x, i32 y, i32 width, i32 height,
                                                                                                i32 mip_level) const
{
    (void)x;
    (void)y;
    (void)width;
    (void)height;
    (void)mip_level;
    RNDR_LOG_ERROR("Canvas: The web cannot wait for the GPU, so reading a texture back is ReadAsync there");
    return Opal::Expected<Opal::DynamicArray<u8>, ErrorCode>(ErrorCode::FeatureNotSupported);
}

Opal::Expected<Opal::DynamicArray<Rndr::u8>, Rndr::ErrorCode> Rndr::Canvas::Texture::ReadLayer(i32 layer, i32 mip_level) const
{
    (void)layer;
    (void)mip_level;
    RNDR_LOG_ERROR("Canvas: The web cannot wait for the GPU, so reading a layer back is ReadLayerAsync there");
    return Opal::Expected<Opal::DynamicArray<u8>, ErrorCode>(ErrorCode::FeatureNotSupported);
}

Rndr::ErrorCode Rndr::Canvas::Texture::ReadAsync(i32 mip_level, ReadCallback callback) const
{
    RNDR_CANVAS_CHECK(ValidateCpuAccess(IsValid(), m_desc));
    if (m_desc.type != TextureType::Texture2D)
    {
        RNDR_LOG_ERROR("Canvas: ReadAsync is only supported for Texture2D");
        return ErrorCode::InvalidArgument;
    }
    if (mip_level < 0 || mip_level >= m_max_mip_levels)
    {
        RNDR_LOG_ERROR("Canvas: Mip level is out of range");
        return ErrorCode::OutOfBounds;
    }
    RNDR_CANVAS_CHECK(ValidateWebCopy(m_desc, false));

    Web::TextureRegion region;
    region.texture = m_handle.Get();
    region.aspect = IsDepthFormat(m_desc.format) ? WGPUTextureAspect_DepthOnly : WGPUTextureAspect_All;
    region.mip_level = static_cast<u32>(mip_level);
    region.width = static_cast<u32>(MipDimension(m_desc.width, mip_level));
    region.height = static_cast<u32>(MipDimension(m_desc.height, mip_level));
    region.pixel_size = static_cast<u32>(ToWebFormat(m_desc.format).pixel_size);
    Web::ReadTextureAsync(region, std::move(callback));
    return ErrorCode::Success;
}

Rndr::ErrorCode Rndr::Canvas::Texture::ReadLayerAsync(i32 layer, i32 mip_level, ReadCallback callback) const
{
    RNDR_CANVAS_CHECK(ValidateCpuAccess(IsValid(), m_desc));
    const i32 layer_count = SelectableLayers(m_desc, "ReadLayerAsync");
    if (layer_count == 0)
    {
        return ErrorCode::InvalidArgument;
    }
    if (layer < 0 || layer >= layer_count)
    {
        RNDR_LOG_ERROR("Canvas: Layer is out of range");
        return ErrorCode::OutOfBounds;
    }
    if (mip_level < 0 || mip_level >= m_max_mip_levels)
    {
        RNDR_LOG_ERROR("Canvas: Mip level is out of range");
        return ErrorCode::OutOfBounds;
    }
    RNDR_CANVAS_CHECK(ValidateWebCopy(m_desc, false));

    Web::TextureRegion region;
    region.texture = m_handle.Get();
    region.aspect = IsDepthFormat(m_desc.format) ? WGPUTextureAspect_DepthOnly : WGPUTextureAspect_All;
    region.mip_level = static_cast<u32>(mip_level);
    region.layer = static_cast<u32>(layer);
    region.width = static_cast<u32>(MipDimension(m_desc.width, mip_level));
    region.height = static_cast<u32>(MipDimension(m_desc.height, mip_level));
    region.pixel_size = static_cast<u32>(ToWebFormat(m_desc.format).pixel_size);
    Web::ReadTextureAsync(region, std::move(callback));
    return ErrorCode::Success;
}

bool Rndr::Canvas::Texture::IsValid() const
{
    return m_handle.IsValid();
}

const Rndr::Canvas::TextureDesc& Rndr::Canvas::Texture::GetDesc() const
{
    return m_desc;
}

Rndr::i32 Rndr::Canvas::Texture::GetMipLevelCount() const
{
    return m_max_mip_levels;
}

const Opal::StringUtf8& Rndr::Canvas::Texture::GetName() const
{
    return m_name;
}

WGPUTexture Rndr::Canvas::Texture::GetNativeHandle() const
{
    return m_handle.Get();
}

WGPUTextureView Rndr::Canvas::Texture::GetNativeView() const
{
    return m_view.Get();
}

WGPUSampler Rndr::Canvas::Texture::GetNativeSampler() const
{
    return m_sampler.Get();
}
