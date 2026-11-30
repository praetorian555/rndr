#include "rndr/forge/texture.hpp"

#if RNDR_ANDROID
#include <android/hardware_buffer.h>
#endif

#include "vk_mem_alloc.h"

#include "rndr/forge/buffer.hpp"
#include "rndr/forge/command-buffer.hpp"
#include "rndr/forge/device.hpp"
#include "rndr/forge/physical-device.hpp"
#include "rndr/forge/synchronization.hpp"
#include "rndr/forge/transfer.hpp"
#include "rndr/forge/vulkan-result.hpp"
#include "rndr/graphics-types.hpp"
#include "rndr/log.hpp"

#include "memory-info.hpp"
#include "video-profile.hpp"

static VkFilter ToVkFilter(Rndr::ImageFilter filter)
{
    switch (filter)
    {
        case Rndr::ImageFilter::Nearest:
            return VK_FILTER_NEAREST;
        case Rndr::ImageFilter::Linear:
            return VK_FILTER_LINEAR;
        default:
            return VK_FILTER_LINEAR;
    }
}

static VkSamplerMipmapMode ToVkSamplerMipmapMode(Rndr::ImageFilter filter)
{
    switch (filter)
    {
        case Rndr::ImageFilter::Nearest:
            return VK_SAMPLER_MIPMAP_MODE_NEAREST;
        case Rndr::ImageFilter::Linear:
            return VK_SAMPLER_MIPMAP_MODE_LINEAR;
        default:
            return VK_SAMPLER_MIPMAP_MODE_LINEAR;
    }
}

static Opal::Optional<VkSamplerAddressMode> ToVkSamplerAddressMode(Rndr::ImageAddressMode mode)
{
    switch (mode)
    {
        case Rndr::ImageAddressMode::Clamp:
            return VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        case Rndr::ImageAddressMode::Border:
            return VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER;
        case Rndr::ImageAddressMode::Repeat:
            return VK_SAMPLER_ADDRESS_MODE_REPEAT;
        case Rndr::ImageAddressMode::MirrorRepeat:
            return VK_SAMPLER_ADDRESS_MODE_MIRRORED_REPEAT;
        case Rndr::ImageAddressMode::MirrorOnce:
            return VK_SAMPLER_ADDRESS_MODE_MIRROR_CLAMP_TO_EDGE;
        default:
            return {};
    }
}

static Opal::Optional<VkImageType> ToVkImageType(Rndr::Forge::TextureDimension dimension)
{
    switch (dimension)
    {
        case Rndr::Forge::TextureDimension::Texture1D:
            return Opal::Optional<VkImageType>(VK_IMAGE_TYPE_1D);
        case Rndr::Forge::TextureDimension::Texture2D:
            return Opal::Optional<VkImageType>(VK_IMAGE_TYPE_2D);
        case Rndr::Forge::TextureDimension::Texture3D:
            return Opal::Optional<VkImageType>(VK_IMAGE_TYPE_3D);
    }
    return {};
}

static Opal::Optional<VkImageViewType> ToVkImageViewType(Rndr::Forge::TextureViewType view_type)
{
    switch (view_type)
    {
        case Rndr::Forge::TextureViewType::Texture1D:
            return Opal::Optional<VkImageViewType>(VK_IMAGE_VIEW_TYPE_1D);
        case Rndr::Forge::TextureViewType::Texture2D:
            return Opal::Optional<VkImageViewType>(VK_IMAGE_VIEW_TYPE_2D);
        case Rndr::Forge::TextureViewType::Texture3D:
            return Opal::Optional<VkImageViewType>(VK_IMAGE_VIEW_TYPE_3D);
        case Rndr::Forge::TextureViewType::Cube:
            return Opal::Optional<VkImageViewType>(VK_IMAGE_VIEW_TYPE_CUBE);
        case Rndr::Forge::TextureViewType::Texture1DArray:
            return Opal::Optional<VkImageViewType>(VK_IMAGE_VIEW_TYPE_1D_ARRAY);
        case Rndr::Forge::TextureViewType::Texture2DArray:
            return Opal::Optional<VkImageViewType>(VK_IMAGE_VIEW_TYPE_2D_ARRAY);
        case Rndr::Forge::TextureViewType::CubeArray:
            return Opal::Optional<VkImageViewType>(VK_IMAGE_VIEW_TYPE_CUBE_ARRAY);
    }
    return {};
}

static Opal::Optional<VkSampleCountFlagBits> ToVkSampleCount(Rndr::Forge::SampleCount sample_count)
{
    switch (sample_count)
    {
        case Rndr::Forge::SampleCount::Count1:
            return Opal::Optional<VkSampleCountFlagBits>(VK_SAMPLE_COUNT_1_BIT);
        case Rndr::Forge::SampleCount::Count2:
            return Opal::Optional<VkSampleCountFlagBits>(VK_SAMPLE_COUNT_2_BIT);
        case Rndr::Forge::SampleCount::Count4:
            return Opal::Optional<VkSampleCountFlagBits>(VK_SAMPLE_COUNT_4_BIT);
        case Rndr::Forge::SampleCount::Count8:
            return Opal::Optional<VkSampleCountFlagBits>(VK_SAMPLE_COUNT_8_BIT);
        case Rndr::Forge::SampleCount::Count16:
            return Opal::Optional<VkSampleCountFlagBits>(VK_SAMPLE_COUNT_16_BIT);
        case Rndr::Forge::SampleCount::Count32:
            return Opal::Optional<VkSampleCountFlagBits>(VK_SAMPLE_COUNT_32_BIT);
        case Rndr::Forge::SampleCount::Count64:
            return Opal::Optional<VkSampleCountFlagBits>(VK_SAMPLE_COUNT_64_BIT);
    }
    return {};
}

/** Whether any of the usages a view is allowed for is asked for. The transfer usages are not among them. */
static bool SupportsImageView(Rndr::Forge::TextureUsageBits usage)
{
    using Rndr::Forge::TextureUsageBits;
    constexpr TextureUsageBits k_view_usages = TextureUsageBits::Sampled | TextureUsageBits::Storage | TextureUsageBits::ColorAttachment |
                                               TextureUsageBits::DepthStencilAttachment | TextureUsageBits::TransientAttachment |
                                               TextureUsageBits::InputAttachment | TextureUsageBits::VideoDecodeDestination |
                                               TextureUsageBits::VideoDecodeDpb;
    return !!(usage & k_view_usages);
}

static Opal::Optional<VkBorderColor> ToVkBorderColor(Rndr::BorderColor border_color)
{
    switch (border_color)
    {
        case Rndr::BorderColor::TransparentBlack:
            return VK_BORDER_COLOR_FLOAT_TRANSPARENT_BLACK;
        case Rndr::BorderColor::OpaqueBlack:
            return VK_BORDER_COLOR_FLOAT_OPAQUE_BLACK;
        case Rndr::BorderColor::OpaqueWhite:
            return VK_BORDER_COLOR_FLOAT_OPAQUE_WHITE;
        default:
            return {};
    }
}

/** How many (mip level, array layer) pairs a texture has, which is how many layouts it tracks. */
static Rndr::i64 SubresourceCount(const Rndr::Forge::TextureDesc& desc)
{
    return static_cast<Rndr::i64>(desc.mip_level_count) * static_cast<Rndr::i64>(desc.array_layer_count);
}

Opal::Expected<Rndr::Forge::Texture, Rndr::ErrorCode> Rndr::Forge::Texture::Create(const Device& device, const TextureDesc& desc)
{
    using Result = Opal::Expected<Texture, ErrorCode>;

    Texture texture;
    const ErrorCode status = texture.Init(device, desc);
    if (status != ErrorCode::Success)
    {
        return Result(status);
    }
    return Result(std::move(texture));
}

/** How many mip levels an extent has all the way down to one texel on every axis. */
static Rndr::u32 FullMipCount(Rndr::u32 width, Rndr::u32 height, Rndr::u32 depth)
{
    Rndr::u32 largest = Opal::Max(width, Opal::Max(height, depth));
    Rndr::u32 count = 1;
    while (largest > 1)
    {
        largest >>= 1;
        ++count;
    }
    return count;
}

Opal::Expected<Rndr::Forge::Texture, Rndr::ErrorCode> Rndr::Forge::Texture::Create(const Device& device, DeviceQueue& queue,
                                                                                   const Bitmap& bitmap, const TextureDesc& desc,
                                                                                   bool generate_mips)
{
    using Result = Opal::Expected<Texture, ErrorCode>;

    TextureDesc image_desc = desc;
    image_desc.width = bitmap.GetWidth();
    image_desc.height = bitmap.GetHeight();
    image_desc.depth = bitmap.GetDepth();
    image_desc.mip_level_count = generate_mips ? FullMipCount(image_desc.width, image_desc.height, image_desc.depth) : bitmap.GetMipCount();
    image_desc.format = bitmap.GetPixelFormat();
    // The upload needs the destination bit either way, and generating the mips reads every level back as well.
    image_desc.usage = desc.usage | TextureUsageBits::TransferDestination;
    if (generate_mips)
    {
        image_desc.usage |= TextureUsageBits::TransferSource;
    }

    // The image and its view are built into this, so an upload that cannot finish leaves through the
    // destructor with both already released.
    Texture texture;
    const ErrorCode init_status = texture.Init(device, image_desc);
    if (init_status != ErrorCode::Success)
    {
        return Result(init_status);
    }

    Opal::Expected<Buffer, ErrorCode> staging_buffer =
        Buffer::Create(device, {.size = bitmap.GetTotalSize(), .usage = BufferUsageBits::TransferSource});
    if (!staging_buffer.HasValue())
    {
        return Result(staging_buffer.GetError());
    }
    const ErrorCode update_status = staging_buffer.GetValue().Update({bitmap.GetData(), bitmap.GetTotalSize()}, 0);
    if (update_status != ErrorCode::Success)
    {
        return Result(update_status);
    }

    // The first code any of the recorded commands reports, which is what the whole upload reports.
    ErrorCode record_status = ErrorCode::Success;
    const ErrorCode submit_status =
        ImmediateSubmit(device, queue,
                        [&](CommandBuffer& command_buffer)
                        {
                            record_status = command_buffer.CmdTextureBarrier(TextureBarrier::ToTransferDestination(texture));
                            if (record_status != ErrorCode::Success)
                            {
                                return;
                            }
                            record_status = command_buffer.CmdCopyBufferToTexture(staging_buffer.GetValue(), bitmap, texture);
                            if (record_status != ErrorCode::Success)
                            {
                                return;
                            }
                            if (generate_mips && image_desc.mip_level_count > 1)
                            {
                                record_status = command_buffer.CmdGenerateMips(texture);
                                return;
                            }
                            record_status = command_buffer.CmdTextureBarrier(TextureBarrier::ToShaderRead(texture));
                        });
    if (record_status != ErrorCode::Success)
    {
        return Result(record_status);
    }
    if (submit_status != ErrorCode::Success)
    {
        return Result(submit_status);
    }
    return Result(std::move(texture));
}

Opal::Expected<Rndr::Forge::Texture, Rndr::ErrorCode> Rndr::Forge::Texture::Create(const Device& device, VkImage native_image,
                                                                                   const TextureDesc& desc)
{
    using Result = Opal::Expected<Texture, ErrorCode>;

    Texture texture;
    texture.m_device = device;
    texture.m_image = native_image;
    texture.m_desc = desc;
    OPAL_TRY_LET(texture.m_layouts, Opal::DynamicArray<ImageLayout>::Create(SubresourceCount(desc), ImageLayout::Undefined));
    RNDR_FORGE_TRANSLATE_EXPECTED(view_type, ToVkImageViewType(desc.view_type), "TextureDesc::view_type", Result);
    const VkImageViewCreateInfo image_view_create_info = {
        .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
        .image = native_image,
        .viewType = view_type,
        .format = ToVkFormat(desc.format),
        .subresourceRange = {.aspectMask = static_cast<VkImageAspectFlags>(desc.subresource_range.ResolveAspectMask(desc.format)),
                             .baseMipLevel = desc.subresource_range.first_mip_level,
                             .levelCount = desc.subresource_range.mip_level_count,
                             .baseArrayLayer = desc.subresource_range.first_array_layer,
                             .layerCount = desc.subresource_range.array_layer_count},
    };
    RNDR_FORGE_VK_CHECK_EXPECTED(vkCreateImageView(device.GetNativeDevice(), &image_view_create_info, nullptr, &texture.m_view),
                                 "vkCreateImageView", Result);
    return Result(std::move(texture));
}

/** How many of `total` a first index and a count that may be the k_all_* sentinel name. */
static Rndr::u32 ResolveCount(Rndr::u32 first, Rndr::u32 count, Rndr::u32 total)
{
    return count == 0xFFFFFFFF ? total - first : count;
}

/**
 * What Vulkan requires of an image in a format that needs a YCbCr conversion, checked so that a mistake is a log line
 * naming it rather than an image the layer objects to: one 2D level, layer and sample of an even size, used only to
 * be sampled or copied, in a format this device can sample.
 */
static Rndr::ErrorCode CheckYcbcrTexture(const Rndr::Forge::Device& device, const Rndr::Forge::TextureDesc& desc)
{
    using namespace Rndr;
    using Forge::TextureUsageBits;

    if (desc.dimension != Forge::TextureDimension::Texture2D || desc.view_type != Forge::TextureViewType::Texture2D)
    {
        RNDR_LOG_ERROR("Forge: a texture of a YCbCr format is two dimensional, with a Texture2D view type");
        return ErrorCode::InvalidArgument;
    }
    if (desc.mip_level_count != 1 || desc.array_layer_count != 1 || desc.depth != 1 || desc.sample_count != Forge::SampleCount::Count1)
    {
        RNDR_LOG_ERROR("Forge: a texture of a YCbCr format has one mip level, one array layer and one sample");
        return ErrorCode::InvalidArgument;
    }
    if (desc.width % 2 != 0 || desc.height % 2 != 0)
    {
        RNDR_LOG_ERROR("Forge: a texture of a 4:2:0 format has an even width and height, and is {}x{}", desc.width, desc.height);
        return ErrorCode::InvalidArgument;
    }
    constexpr TextureUsageBits k_allowed = TextureUsageBits::Sampled | TextureUsageBits::TransferSource | TextureUsageBits::TransferDestination |
                                           TextureUsageBits::VideoDecodeDestination | TextureUsageBits::VideoDecodeDpb;
    if (!!(desc.usage & ~k_allowed))
    {
        RNDR_LOG_ERROR("Forge: a texture of a YCbCr format can only be sampled, copied or written by a video decode");
        return ErrorCode::InvalidArgument;
    }
    const Forge::YcbcrFormatSupport support = device.GetPhysicalDevice().GetYcbcrFormatSupport(desc.format);
    if (!!(desc.usage & TextureUsageBits::Sampled) && !support.sampled)
    {
        RNDR_LOG_ERROR("Forge: this device cannot sample the YCbCr format {}", static_cast<u32>(desc.format));
        return ErrorCode::FeatureNotSupported;
    }
    if (!!(desc.usage & TextureUsageBits::TransferDestination) && !support.transfer_destination)
    {
        RNDR_LOG_ERROR("Forge: this device cannot copy into the YCbCr format {}", static_cast<u32>(desc.format));
        return ErrorCode::FeatureNotSupported;
    }
    return ErrorCode::Success;
}

Rndr::ErrorCode Rndr::Forge::Texture::Init(const Device& device, const TextureDesc& desc)
{
    m_desc = desc;
    m_device = device;
    // Vulkan says a freshly created image is in the undefined layout, whatever initialLayout below asks for,
    // so the grid starts there and the first barrier on the texture transitions out of it.
    OPAL_TRY_LET(m_layouts, Opal::DynamicArray<ImageLayout>::Create(SubresourceCount(m_desc), ImageLayout::Undefined));

    VmaAllocator gpu_allocator = device.GetGPUAllocator();

    // A cube view is only allowed on an image that was created saying one might be taken of it, and there is
    // no way to add the flag afterwards - so the view type the desc already names is what asks for it.
    const bool wants_cube_view = m_desc.view_type == TextureViewType::Cube || m_desc.view_type == TextureViewType::CubeArray;
    if (wants_cube_view && m_desc.array_layer_count % 6 != 0)
    {
        RNDR_LOG_ERROR("Forge: a cube view needs an array layer count that is a multiple of six, got {}", m_desc.array_layer_count);
        return ErrorCode::InvalidArgument;
    }
    // The flag goes on the image, but the texture's own view is taken over its subresource range, and a cube
    // view is exactly six layers - a twelve layer image with a Cube view type would be made compatible and
    // then handed a view the driver has no defined answer for.
    const u32 view_layer_count =
        ResolveCount(m_desc.subresource_range.first_array_layer, m_desc.subresource_range.array_layer_count, m_desc.array_layer_count);
    if (wants_cube_view && (m_desc.view_type == TextureViewType::Cube ? view_layer_count != 6 : view_layer_count % 6 != 0))
    {
        RNDR_LOG_ERROR("Forge: a cube view covers six layers and a cube array view a multiple of six, the view would cover {}",
                       view_layer_count);
        return ErrorCode::InvalidArgument;
    }
    // More than one cube under one view is a feature of its own, and a device that does not have it rejects
    // the view rather than taking it and reading the first cube.
    if (m_desc.view_type == TextureViewType::CubeArray && !device.GetEnabledFeatures().image_cube_array)
    {
        RNDR_LOG_ERROR("Forge: a cube array view needs the device created with DeviceFeatures::image_cube_array");
        return ErrorCode::InvalidArgument;
    }
    // A transient attachment is memory that may never be backed, so there is nothing to sample, store to or
    // copy out of: Vulkan allows it only beside the attachment usages, and only when one of them is there.
    if (!!(m_desc.usage & TextureUsageBits::TransientAttachment))
    {
        constexpr TextureUsageBits k_attachment_usages =
            TextureUsageBits::ColorAttachment | TextureUsageBits::DepthStencilAttachment | TextureUsageBits::InputAttachment;
        if (!!(m_desc.usage & ~(k_attachment_usages | TextureUsageBits::TransientAttachment)) || !(m_desc.usage & k_attachment_usages))
        {
            RNDR_LOG_ERROR("Forge: a transient attachment may only be a colour, depth stencil or input attachment, and has to be one of them");
            return ErrorCode::InvalidArgument;
        }
    }
    // Vulkan itself would allow a BC format on a device that reports it without the feature, and the layer
    // says nothing either way. Refused here so the feature means what its name says: a device that did not
    // ask for BC formats does not get them.
    const bool is_bc_format = m_desc.format >= PixelFormat::BC1_RGB_UNORM_BLOCK && m_desc.format <= PixelFormat::BC7_SRGB_BLOCK;
    if (is_bc_format && !device.GetEnabledFeatures().texture_compression_bc)
    {
        RNDR_LOG_ERROR("Forge: a BC compressed texture needs the device created with DeviceFeatures::texture_compression_bc");
        return ErrorCode::InvalidArgument;
    }

    const bool is_ycbcr = IsYcbcrFormat(m_desc.format);
    if (is_ycbcr)
    {
        RNDR_FORGE_CHECK(CheckYcbcrTexture(device, m_desc));
    }

    // A picture a video decode writes or keeps is created for the stream it belongs to, which the profile list names.
    const bool is_video = !!(m_desc.usage & (TextureUsageBits::VideoDecodeDestination | TextureUsageBits::VideoDecodeDpb));
    if (is_video)
    {
        RNDR_FORGE_CHECK(CheckVideoUsage(device, m_desc.video_profile, "a VideoDecodeDestination or VideoDecodeDpb texture"));
    }
    const VideoProfileChain profile_chain(m_desc.video_profile);

    RNDR_FORGE_TRANSLATE(image_type, ToVkImageType(m_desc.dimension), "TextureDesc::dimension");
    RNDR_FORGE_TRANSLATE(sample_count, ToVkSampleCount(m_desc.sample_count), "TextureDesc::sample_count");
    const VkImageCreateInfo image_create_info = {
        .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
        .pNext = is_video ? &profile_chain.list : nullptr,
        .flags = wants_cube_view ? static_cast<VkImageCreateFlags>(VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT) : 0u,
        .imageType = image_type,
        .format = ToVkFormat(m_desc.format),
        .extent = {.width = m_desc.width, .height = m_desc.height, .depth = m_desc.depth},
        .mipLevels = m_desc.mip_level_count,
        .arrayLayers = m_desc.array_layer_count,
        .samples = sample_count,
        .tiling = VK_IMAGE_TILING_OPTIMAL,
        // The values of TextureUsageBits mirror VkImageUsageFlagBits, so the mask translates as a cast.
        .usage = static_cast<VkImageUsageFlags>(m_desc.usage),
        .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
    };
    VmaAllocationCreateInfo allocation_create_info = {.flags = VMA_ALLOCATION_CREATE_DEDICATED_MEMORY_BIT,
                                                      .usage = VMA_MEMORY_USAGE_AUTO};
    // A transient attachment belongs in lazily allocated memory, which a tiled device may never back at all.
    // VMA_MEMORY_USAGE_AUTO neither asks for nor avoids it, so left to itself it lands there only when the
    // lazy type happens to come first. It is asked for by name where the device has a type the image can
    // use, and a device without one - every desktop one - gets the ordinary allocation.
    if (!!(m_desc.usage & TextureUsageBits::TransientAttachment))
    {
        VmaAllocationCreateInfo lazy_create_info = allocation_create_info;
        lazy_create_info.usage = VMA_MEMORY_USAGE_GPU_LAZILY_ALLOCATED;
        u32 lazy_type_index = 0;
        if (vmaFindMemoryTypeIndexForImageInfo(gpu_allocator, &image_create_info, &lazy_create_info, &lazy_type_index) == VK_SUCCESS)
        {
            allocation_create_info = lazy_create_info;
        }
    }
    RNDR_FORGE_VK_CHECK(vmaCreateImage(gpu_allocator, &image_create_info, &allocation_create_info, &m_image, &m_image_allocation, nullptr),
                        "vmaCreateImage");
    // A view is only allowed on an image that some stage can read or write. A texture that is nothing but the
    // source or the destination of a transfer is a legitimate thing to create, and giving it one is invalid.
    // A YCbCr texture can only be viewed with a conversion, which the caller brings to a TextureView.
    if (!SupportsImageView(m_desc.usage) || is_ycbcr)
    {
        return ErrorCode::Success;
    }
    RNDR_FORGE_TRANSLATE(view_type, ToVkImageViewType(m_desc.view_type), "TextureDesc::view_type");
    const VkImageViewCreateInfo image_view_create_info = {
        .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
        .image = m_image,
        .viewType = view_type,
        .format = ToVkFormat(m_desc.format),
        .subresourceRange = {.aspectMask = static_cast<VkImageAspectFlags>(m_desc.subresource_range.ResolveAspectMask(m_desc.format)),
                             .baseMipLevel = m_desc.subresource_range.first_mip_level,
                             .levelCount = m_desc.subresource_range.mip_level_count,
                             .baseArrayLayer = m_desc.subresource_range.first_array_layer,
                             .layerCount = m_desc.subresource_range.array_layer_count},
    };
    RNDR_FORGE_VK_CHECK(vkCreateImageView(device.GetNativeDevice(), &image_view_create_info, nullptr, &m_view), "vkCreateImageView");
    return ErrorCode::Success;
}

#if RNDR_ANDROID
namespace
{
/** A buffer's desc and what the driver says of it, asked together. Points into itself, so it is never copied. */
struct HardwareBufferQuery
{
    AHardwareBuffer_Desc desc{};
    VkAndroidHardwareBufferFormatPropertiesANDROID format{.sType = VK_STRUCTURE_TYPE_ANDROID_HARDWARE_BUFFER_FORMAT_PROPERTIES_ANDROID};
    VkAndroidHardwareBufferPropertiesANDROID properties{.sType = VK_STRUCTURE_TYPE_ANDROID_HARDWARE_BUFFER_PROPERTIES_ANDROID};

    HardwareBufferQuery() = default;
    HardwareBufferQuery(const HardwareBufferQuery&) = delete;
    HardwareBufferQuery& operator=(const HardwareBufferQuery&) = delete;
};
}  // namespace

static Rndr::ErrorCode QueryHardwareBuffer(const Rndr::Forge::Device& device, AHardwareBuffer* buffer, HardwareBufferQuery& query)
{
    using namespace Rndr;
    if (!device.GetEnabledFeatures().android_hardware_buffer)
    {
        RNDR_LOG_ERROR("Forge: an Android hardware buffer needs the device created with DeviceFeatures::android_hardware_buffer");
        return ErrorCode::InvalidArgument;
    }
    if (buffer == nullptr)
    {
        RNDR_LOG_ERROR("Forge: the Android hardware buffer is null");
        return ErrorCode::InvalidArgument;
    }
    AHardwareBuffer_describe(buffer, &query.desc);
    query.properties.pNext = &query.format;
    RNDR_FORGE_VK_CHECK(vkGetAndroidHardwareBufferPropertiesANDROID(device.GetNativeDevice(), buffer, &query.properties),
                        "vkGetAndroidHardwareBufferPropertiesANDROID");
    return ErrorCode::Success;
}

/** The buffer's format where PixelFormat has it, Undefined where it does not or only the driver knows it. */
static Rndr::PixelFormat FromHardwareBufferFormat(VkFormat format)
{
    const Rndr::PixelFormat pixel_format = Rndr::FromVkFormat(format);
    return Rndr::ToVkFormat(pixel_format) == format ? pixel_format : Rndr::PixelFormat::Undefined;
}

static Rndr::Forge::ExternalFormat ReadExternalFormat(const HardwareBufferQuery& query)
{
    return {.value = query.format.externalFormat,
            .support = Rndr::Forge::ReadYcbcrFormatFeatures(query.format.formatFeatures),
            .components = query.format.samplerYcbcrConversionComponents};
}

Opal::Expected<Rndr::Forge::HardwareBufferProperties, Rndr::ErrorCode> Rndr::Forge::GetHardwareBufferProperties(const Device& device,
                                                                                                                AHardwareBuffer* buffer)
{
    using Result = Opal::Expected<HardwareBufferProperties, ErrorCode>;

    HardwareBufferQuery query;
    RNDR_FORGE_CHECK_EXPECTED(QueryHardwareBuffer(device, buffer, query), Result);
    HardwareBufferProperties properties;
    properties.width = query.desc.width;
    properties.height = query.desc.height;
    properties.format = FromHardwareBufferFormat(query.format.format);
    properties.external_format = ReadExternalFormat(query);

    // The suggestions are Vulkan's enums, which the Forge ones mirror; one past them is left at the desc's default.
    SamplerYcbcrConversionDesc& conversion = properties.suggested_conversion;
    const bool is_external = properties.format == PixelFormat::Undefined;
    conversion.format = properties.format;
    if (is_external)
    {
        conversion.external_format = properties.external_format;
    }
    if (query.format.suggestedYcbcrModel <= VK_SAMPLER_YCBCR_MODEL_CONVERSION_YCBCR_2020)
    {
        conversion.model = static_cast<YcbcrModel>(query.format.suggestedYcbcrModel);
    }
    if (query.format.suggestedYcbcrRange <= VK_SAMPLER_YCBCR_RANGE_ITU_NARROW)
    {
        conversion.range = static_cast<YcbcrRange>(query.format.suggestedYcbcrRange);
    }
    if (query.format.suggestedXChromaOffset <= VK_CHROMA_LOCATION_MIDPOINT)
    {
        conversion.x_chroma_offset = static_cast<ChromaLocation>(query.format.suggestedXChromaOffset);
    }
    if (query.format.suggestedYChromaOffset <= VK_CHROMA_LOCATION_MIDPOINT)
    {
        conversion.y_chroma_offset = static_cast<ChromaLocation>(query.format.suggestedYChromaOffset);
    }
    const YcbcrFormatSupport support =
        is_external ? properties.external_format.support : device.GetPhysicalDevice().GetYcbcrFormatSupport(properties.format);
    // A sampler filters the way the conversion does, so linear chroma also needs linear filtering of the format.
    conversion.chroma_filter = support.linear_chroma_filter && support.linear_filter ? ImageFilter::Linear : ImageFilter::Nearest;
    return Result(std::move(properties));
}

Opal::Expected<Rndr::Forge::Texture, Rndr::ErrorCode> Rndr::Forge::Texture::Create(const Device& device, AHardwareBuffer* buffer)
{
    using Result = Opal::Expected<Texture, ErrorCode>;

    HardwareBufferQuery query;
    RNDR_FORGE_CHECK_EXPECTED(QueryHardwareBuffer(device, buffer, query), Result);
    if (query.desc.layers != 1)
    {
        RNDR_LOG_ERROR("Forge: an imported Android hardware buffer has one layer, and this one has {}", query.desc.layers);
        return Result(ErrorCode::InvalidArgument);
    }
    if ((query.desc.usage & AHARDWAREBUFFER_USAGE_GPU_SAMPLED_IMAGE) == 0)
    {
        RNDR_LOG_ERROR("Forge: an imported Android hardware buffer is created with AHARDWAREBUFFER_USAGE_GPU_SAMPLED_IMAGE");
        return Result(ErrorCode::InvalidArgument);
    }
    if (query.properties.memoryTypeBits == 0)
    {
        RNDR_LOG_ERROR("Forge: the driver offers no memory type to import this Android hardware buffer into");
        return Result(ErrorCode::FeatureNotSupported);
    }

    const PixelFormat format = FromHardwareBufferFormat(query.format.format);
    const bool is_external = format == PixelFormat::Undefined;
    // A buffer that says its mips are all there has to be imported with all of them.
    const u32 mip_level_count =
        (query.desc.usage & AHARDWAREBUFFER_USAGE_GPU_MIPMAP_COMPLETE) != 0 ? FullMipCount(query.desc.width, query.desc.height, 1) : 1;
    const TextureDesc desc{.format = format,
                           .width = query.desc.width,
                           .height = query.desc.height,
                           .mip_level_count = mip_level_count,
                           .usage = TextureUsageBits::Sampled};
    if (IsYcbcrFormat(format))
    {
        RNDR_FORGE_CHECK_EXPECTED(CheckYcbcrTexture(device, desc), Result);
    }
    // Vulkan asks that the import be one the device reports it can make, which it can only be asked of a format it has
    // a name for; for an external format the buffer's properties are the whole answer.
    if (!is_external)
    {
        const VkPhysicalDeviceExternalImageFormatInfo external_info{
            .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTERNAL_IMAGE_FORMAT_INFO,
            .handleType = VK_EXTERNAL_MEMORY_HANDLE_TYPE_ANDROID_HARDWARE_BUFFER_BIT_ANDROID};
        const VkPhysicalDeviceImageFormatInfo2 format_info{.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_IMAGE_FORMAT_INFO_2,
                                                           .pNext = &external_info,
                                                           .format = ToVkFormat(format),
                                                           .type = VK_IMAGE_TYPE_2D,
                                                           .tiling = VK_IMAGE_TILING_OPTIMAL,
                                                           .usage = VK_IMAGE_USAGE_SAMPLED_BIT};
        VkExternalImageFormatProperties external_properties{.sType = VK_STRUCTURE_TYPE_EXTERNAL_IMAGE_FORMAT_PROPERTIES};
        VkImageFormatProperties2 format_properties{.sType = VK_STRUCTURE_TYPE_IMAGE_FORMAT_PROPERTIES_2, .pNext = &external_properties};
        const VkResult result = vkGetPhysicalDeviceImageFormatProperties2(device.GetPhysicalDevice().GetNativePhysicalDevice(),
                                                                          &format_info, &format_properties);
        if (result != VK_SUCCESS ||
            (external_properties.externalMemoryProperties.externalMemoryFeatures & VK_EXTERNAL_MEMORY_FEATURE_IMPORTABLE_BIT) == 0)
        {
            RNDR_LOG_ERROR("Forge: this device cannot import an Android hardware buffer of format {} to be sampled",
                           static_cast<u32>(format));
            return Result(ErrorCode::FeatureNotSupported);
        }
    }

    Texture texture;
    texture.m_device = device;
    texture.m_desc = desc;
    OPAL_TRY_LET(texture.m_layouts, Opal::DynamicArray<ImageLayout>::Create(SubresourceCount(desc), ImageLayout::Undefined));
    texture.m_external_format = is_external ? query.format.externalFormat : 0;
    texture.m_is_imported = true;

    // A zero external format chained says there is none, which the known-format path relies on.
    const VkExternalFormatANDROID external_format{.sType = VK_STRUCTURE_TYPE_EXTERNAL_FORMAT_ANDROID,
                                                  .externalFormat = texture.m_external_format};
    const VkExternalMemoryImageCreateInfo external_memory{
        .sType = VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_IMAGE_CREATE_INFO,
        .pNext = &external_format,
        .handleTypes = VK_EXTERNAL_MEMORY_HANDLE_TYPE_ANDROID_HARDWARE_BUFFER_BIT_ANDROID};
    const VkImageCreateInfo image_create_info = {
        .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
        .pNext = &external_memory,
        .imageType = VK_IMAGE_TYPE_2D,
        .format = ToVkFormat(format),
        .extent = {.width = desc.width, .height = desc.height, .depth = 1},
        .mipLevels = desc.mip_level_count,
        .arrayLayers = 1,
        .samples = VK_SAMPLE_COUNT_1_BIT,
        .tiling = VK_IMAGE_TILING_OPTIMAL,
        .usage = VK_IMAGE_USAGE_SAMPLED_BIT,
        .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
        .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
    };
    RNDR_FORGE_VK_CHECK_EXPECTED(vkCreateImage(device.GetNativeDevice(), &image_create_info, nullptr, &texture.m_image), "vkCreateImage",
                                 Result);

    // Any of the types the driver offers takes the buffer; the lowest is as good as the rest.
    u32 memory_type_index = 0;
    while ((query.properties.memoryTypeBits & (1u << memory_type_index)) == 0)
    {
        ++memory_type_index;
    }
    const VkImportAndroidHardwareBufferInfoANDROID import_info{.sType = VK_STRUCTURE_TYPE_IMPORT_ANDROID_HARDWARE_BUFFER_INFO_ANDROID,
                                                               .buffer = buffer};
    const VkMemoryDedicatedAllocateInfo dedicated_info{
        .sType = VK_STRUCTURE_TYPE_MEMORY_DEDICATED_ALLOCATE_INFO, .pNext = &import_info, .image = texture.m_image};
    const VkMemoryAllocateInfo allocate_info{.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
                                             .pNext = &dedicated_info,
                                             .allocationSize = query.properties.allocationSize,
                                             .memoryTypeIndex = memory_type_index};
    RNDR_FORGE_VK_CHECK_EXPECTED(vkAllocateMemory(device.GetNativeDevice(), &allocate_info, nullptr, &texture.m_imported_memory),
                                 "vkAllocateMemory", Result);
    RNDR_FORGE_VK_CHECK_EXPECTED(vkBindImageMemory(device.GetNativeDevice(), texture.m_image, texture.m_imported_memory, 0),
                                 "vkBindImageMemory", Result);

    // Read through a conversion, like any YCbCr texture, when the format is the driver's or a YCbCr one.
    if (is_external || IsYcbcrFormat(format))
    {
        return Result(std::move(texture));
    }
    const VkImageViewCreateInfo image_view_create_info = {
        .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
        .image = texture.m_image,
        .viewType = VK_IMAGE_VIEW_TYPE_2D,
        .format = ToVkFormat(format),
        .subresourceRange = {.aspectMask = static_cast<VkImageAspectFlags>(desc.subresource_range.ResolveAspectMask(format)),
                             .baseMipLevel = 0,
                             .levelCount = desc.mip_level_count,
                             .baseArrayLayer = 0,
                             .layerCount = 1},
    };
    RNDR_FORGE_VK_CHECK_EXPECTED(vkCreateImageView(device.GetNativeDevice(), &image_view_create_info, nullptr, &texture.m_view),
                                 "vkCreateImageView", Result);
    return Result(std::move(texture));
}
#endif

Rndr::Forge::Texture::~Texture()
{
    Destroy();
}

Rndr::Forge::Texture::Texture(Texture&& other) noexcept
    : m_desc(other.m_desc),
      m_layouts(std::move(other.m_layouts)),
      m_device(std::move(other.m_device)),
      m_image(other.m_image),
      m_view(other.m_view),
      m_image_allocation(other.m_image_allocation),
      m_imported_memory(other.m_imported_memory),
      m_is_imported(other.m_is_imported),
      m_external_format(other.m_external_format)
{
    other.m_layouts.Clear();
    other.m_image = VK_NULL_HANDLE;
    other.m_image_allocation = VK_NULL_HANDLE;
    other.m_view = VK_NULL_HANDLE;
    other.m_imported_memory = VK_NULL_HANDLE;
    other.m_is_imported = false;
    other.m_external_format = 0;
    other.m_device = nullptr;
}

Rndr::Forge::Texture& Rndr::Forge::Texture::operator=(Texture&& other) noexcept
{
    if (this != &other)
    {
        Destroy();
        m_desc = other.m_desc;
        m_layouts = std::move(other.m_layouts);
        m_device = std::move(other.m_device);
        m_image = other.m_image;
        m_image_allocation = other.m_image_allocation;
        m_view = other.m_view;
        m_imported_memory = other.m_imported_memory;
        m_is_imported = other.m_is_imported;
        m_external_format = other.m_external_format;
        other.m_layouts.Clear();
        other.m_image = VK_NULL_HANDLE;
        other.m_image_allocation = VK_NULL_HANDLE;
        other.m_view = VK_NULL_HANDLE;
        other.m_imported_memory = VK_NULL_HANDLE;
        other.m_is_imported = false;
        other.m_external_format = 0;
        other.m_device = nullptr;
    }
    return *this;
}

void Rndr::Forge::Texture::Destroy()
{
    if (m_view != VK_NULL_HANDLE)
    {
        vkDestroyImageView(m_device->GetNativeDevice(), m_view, nullptr);
        m_view = VK_NULL_HANDLE;
    }
    m_external_format = 0;
    if (m_is_imported)
    {
        // The image goes before the memory bound to it.
        if (m_image != VK_NULL_HANDLE)
        {
            vkDestroyImage(m_device->GetNativeDevice(), m_image, nullptr);
            m_image = VK_NULL_HANDLE;
        }
        if (m_imported_memory != VK_NULL_HANDLE)
        {
            vkFreeMemory(m_device->GetNativeDevice(), m_imported_memory, nullptr);
            m_imported_memory = VK_NULL_HANDLE;
        }
        m_is_imported = false;
    }
    else if (m_image != VK_NULL_HANDLE && m_image_allocation != VK_NULL_HANDLE)
    {
        vmaDestroyImage(m_device->GetGPUAllocator(), m_image, m_image_allocation);
        m_image = VK_NULL_HANDLE;
        m_image_allocation = VK_NULL_HANDLE;
    }
    else
    {
        // We were not the owner of the native image
        m_image = VK_NULL_HANDLE;
    }
    m_layouts.Clear();
}

Opal::Optional<Rndr::Forge::MemoryInfo> Rndr::Forge::Texture::GetMemoryInfo() const
{
    if (m_image_allocation == VK_NULL_HANDLE)
    {
        return {};
    }
    return DescribeAllocation(*m_device, m_image_allocation);
}

/**
 * The half-open subresource range a range names, with the k_all_* counts resolved against the desc. A range
 * that reaches past the texture is refused rather than clamped, since it is a mistake either way.
 */
static Rndr::ErrorCode ResolveRange(const Rndr::Forge::TextureDesc& desc, const Rndr::Forge::ImageSubresourceRange& range,
                                    Rndr::u32& first_mip, Rndr::u32& last_mip, Rndr::u32& first_layer, Rndr::u32& last_layer)
{
    using namespace Rndr;
    first_mip = range.first_mip_level;
    last_mip = range.mip_level_count == Forge::k_all_mip_levels ? desc.mip_level_count : first_mip + range.mip_level_count;
    first_layer = range.first_array_layer;
    last_layer = range.array_layer_count == Forge::k_all_array_layers ? desc.array_layer_count : first_layer + range.array_layer_count;
    if (last_mip > desc.mip_level_count || first_mip >= last_mip)
    {
        RNDR_LOG_ERROR("Forge: the subresource range names mip levels [{}, {}) that a texture with {} does not have", first_mip, last_mip,
                       desc.mip_level_count);
        return ErrorCode::OutOfBounds;
    }
    if (last_layer > desc.array_layer_count || first_layer >= last_layer)
    {
        RNDR_LOG_ERROR("Forge: the subresource range names array layers [{}, {}) that a texture with {} does not have", first_layer,
                       last_layer, desc.array_layer_count);
        return ErrorCode::OutOfBounds;
    }
    return ErrorCode::Success;
}

Opal::Expected<Rndr::Forge::ImageLayout, Rndr::ErrorCode> Rndr::Forge::Texture::GetCurrentLayout() const
{
    return GetCurrentLayout(ImageSubresourceRange{});
}

Opal::Expected<Rndr::Forge::ImageLayout, Rndr::ErrorCode> Rndr::Forge::Texture::GetCurrentLayout(u32 mip_level, u32 array_layer) const
{
    using Result = Opal::Expected<ImageLayout, ErrorCode>;

    if (mip_level >= m_desc.mip_level_count || array_layer >= m_desc.array_layer_count)
    {
        RNDR_LOG_ERROR("Forge: the texture has no subresource at mip {} layer {}", mip_level, array_layer);
        return Result(ErrorCode::OutOfBounds);
    }
    return Result(*m_layouts[static_cast<i64>(mip_level) * m_desc.array_layer_count + array_layer]);
}

Opal::Expected<Rndr::Forge::ImageLayout, Rndr::ErrorCode> Rndr::Forge::Texture::GetCurrentLayout(const ImageSubresourceRange& range) const
{
    using Result = Opal::Expected<ImageLayout, ErrorCode>;

    u32 first_mip = 0;
    u32 last_mip = 0;
    u32 first_layer = 0;
    u32 last_layer = 0;
    const ErrorCode range_status = ResolveRange(m_desc, range, first_mip, last_mip, first_layer, last_layer);
    if (range_status != ErrorCode::Success)
    {
        return Result(range_status);
    }
    const ImageLayout common = *m_layouts[static_cast<i64>(first_mip) * m_desc.array_layer_count + first_layer];
    for (u32 mip = first_mip; mip < last_mip; ++mip)
    {
        for (u32 layer = first_layer; layer < last_layer; ++layer)
        {
            const ImageLayout layout = *m_layouts[static_cast<i64>(mip) * m_desc.array_layer_count + layer];
            if (layout != common)
            {
                RNDR_LOG_ERROR(
                    "Forge: the subresources of the texture are not all in one layout - found {} and {}. Ask for the layout "
                    "of one subresource instead.",
                    ImageLayoutToString(common), ImageLayoutToString(layout));
                return Result(ErrorCode::InvalidArgument);
            }
        }
    }
    return Result(common);
}

Rndr::ErrorCode Rndr::Forge::Texture::CheckRange(const ImageSubresourceRange& range) const
{
    u32 first_mip = 0;
    u32 last_mip = 0;
    u32 first_layer = 0;
    u32 last_layer = 0;
    return ResolveRange(m_desc, range, first_mip, last_mip, first_layer, last_layer);
}

Rndr::ErrorCode Rndr::Forge::Texture::SetCurrentLayout(const ImageSubresourceRange& range, ImageLayout layout)
{
    u32 first_mip = 0;
    u32 last_mip = 0;
    u32 first_layer = 0;
    u32 last_layer = 0;
    const ErrorCode range_status = ResolveRange(m_desc, range, first_mip, last_mip, first_layer, last_layer);
    if (range_status != ErrorCode::Success)
    {
        return range_status;
    }
    for (u32 mip = first_mip; mip < last_mip; ++mip)
    {
        for (u32 layer = first_layer; layer < last_layer; ++layer)
        {
            *m_layouts[static_cast<i64>(mip) * m_desc.array_layer_count + layer] = layout;
        }
    }
    return ErrorCode::Success;
}

// TextureView

Opal::Expected<Rndr::Forge::TextureView, Rndr::ErrorCode> Rndr::Forge::TextureView::Create(const Device& device, const Texture& texture,
                                                                                           const TextureViewDesc& desc)
{
    // Only a view that is sampled reads through a conversion; one a video decode writes does not.
    const TextureUsageBits view_usage = desc.usage != TextureUsageBits::None ? desc.usage : texture.GetDesc().usage;
    const bool needs_conversion = IsYcbcrFormat(texture.GetDesc().format) || texture.GetExternalFormat() != 0;
    if (texture.IsValid() && needs_conversion && !!(view_usage & TextureUsageBits::Sampled))
    {
        RNDR_LOG_ERROR(
            "Forge: a sampled view of a YCbCr texture, or of one in an external format, needs a SamplerYcbcrConversion, which "
            "the other TextureView::Create takes; a view that is not sampled says so in TextureViewDesc::usage");
        return Opal::Expected<TextureView, ErrorCode>(ErrorCode::InvalidArgument);
    }
    return CreateView(device, texture, nullptr, desc);
}

Opal::Expected<Rndr::Forge::TextureView, Rndr::ErrorCode> Rndr::Forge::TextureView::Create(const Device& device, const Texture& texture,
                                                                                           const SamplerYcbcrConversion& conversion,
                                                                                           const TextureViewDesc& desc)
{
    using Result = Opal::Expected<TextureView, ErrorCode>;

    if (!conversion.IsValid())
    {
        RNDR_LOG_ERROR("Forge: TextureView::Create was given an empty SamplerYcbcrConversion");
        return Result(ErrorCode::InvalidArgument);
    }
    if (texture.IsValid() && texture.GetDesc().format != conversion.GetDesc().format)
    {
        RNDR_LOG_ERROR("Forge: a view's conversion has to be for the texture's format, {}, and is for {}", static_cast<u32>(texture.GetDesc().format),
                       static_cast<u32>(conversion.GetDesc().format));
        return Result(ErrorCode::InvalidArgument);
    }
    if (texture.IsValid() && texture.GetExternalFormat() != conversion.GetDesc().external_format.value)
    {
        RNDR_LOG_ERROR("Forge: a view's conversion has to be for the texture's external format, {}, and is for {}",
                       texture.GetExternalFormat(), conversion.GetDesc().external_format.value);
        return Result(ErrorCode::InvalidArgument);
    }
    return CreateView(device, texture, &conversion, desc);
}

Opal::Expected<Rndr::Forge::TextureView, Rndr::ErrorCode> Rndr::Forge::TextureView::CreateView(const Device& device, const Texture& texture,
                                                                                               const SamplerYcbcrConversion* conversion,
                                                                                               const TextureViewDesc& desc)
{
    using Result = Opal::Expected<TextureView, ErrorCode>;

    if (!texture.IsValid())
    {
        RNDR_LOG_ERROR("Forge: TextureView::Create was given an empty texture");
        return Result(ErrorCode::InvalidArgument);
    }
    const TextureDesc& texture_desc = texture.GetDesc();
    if (!SupportsImageView(texture_desc.usage))
    {
        RNDR_LOG_ERROR("Forge: a view needs a texture whose usage a shader or an attachment can use - this one is transfer only");
        return Result(ErrorCode::InvalidArgument);
    }
    RNDR_FORGE_CHECK_EXPECTED(texture.CheckRange(desc.subresource_range), Result);
    if (!!(desc.usage & ~texture_desc.usage))
    {
        RNDR_LOG_ERROR("Forge: TextureViewDesc::usage names a usage the texture was not created with");
        return Result(ErrorCode::InvalidArgument);
    }

    // What the image can be seen as is decided when it was created, so each view type is checked against that
    // rather than left for the layer to name.
    const ImageSubresourceRange& range = desc.subresource_range;
    const u32 layer_count = ResolveCount(range.first_array_layer, range.array_layer_count, texture_desc.array_layer_count);
    const bool cube_compatible = texture_desc.view_type == TextureViewType::Cube || texture_desc.view_type == TextureViewType::CubeArray;
    const char* mismatch = nullptr;
    switch (desc.view_type)
    {
        case TextureViewType::Texture1D:
        case TextureViewType::Texture1DArray:
            mismatch = texture_desc.dimension != TextureDimension::Texture1D ? "a one dimensional view needs a one dimensional texture" : nullptr;
            break;
        case TextureViewType::Texture2D:
        case TextureViewType::Texture2DArray:
            mismatch = texture_desc.dimension != TextureDimension::Texture2D ? "a two dimensional view needs a two dimensional texture" : nullptr;
            break;
        case TextureViewType::Texture3D:
            mismatch = texture_desc.dimension != TextureDimension::Texture3D ? "a three dimensional view needs a three dimensional texture" : nullptr;
            break;
        case TextureViewType::Cube:
        case TextureViewType::CubeArray:
            if (!cube_compatible)
            {
                mismatch = "a cube view needs a texture created with a cube view type, which is what makes its image cube compatible";
            }
            else if (desc.view_type == TextureViewType::Cube ? layer_count != 6 : layer_count % 6 != 0)
            {
                mismatch = "a cube view covers six layers, and a cube array view a multiple of six";
            }
            else if (desc.view_type == TextureViewType::CubeArray && !device.GetEnabledFeatures().image_cube_array)
            {
                mismatch = "a cube array view needs the device created with DeviceFeatures::image_cube_array";
            }
            break;
        default:
            mismatch = "TextureViewDesc::view_type names nothing Forge maps to Vulkan";
            break;
    }
    const bool is_flat = desc.view_type == TextureViewType::Texture1D || desc.view_type == TextureViewType::Texture2D ||
                         desc.view_type == TextureViewType::Texture3D;
    if (mismatch == nullptr && is_flat && layer_count != 1)
    {
        mismatch = "a view that is not an array covers one layer";
    }
    if (mismatch != nullptr)
    {
        RNDR_LOG_ERROR("Forge: {}", mismatch);
        return Result(ErrorCode::InvalidArgument);
    }

    TextureView view;
    view.m_device = device;
    view.m_texture = texture;
    view.m_desc = desc;
    view.m_conversion = conversion != nullptr ? conversion->GetNativeConversion() : VK_NULL_HANDLE;
    RNDR_FORGE_TRANSLATE_EXPECTED(view_type, ToVkImageViewType(desc.view_type), "TextureViewDesc::view_type", Result);
    // Either structure is chained only when it says something, and the conversion goes behind the usage.
    const VkSamplerYcbcrConversionInfo conversion_info{.sType = VK_STRUCTURE_TYPE_SAMPLER_YCBCR_CONVERSION_INFO,
                                                       .conversion = view.m_conversion};
    const VkImageViewUsageCreateInfo usage_info{.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_USAGE_CREATE_INFO,
                                                .pNext = conversion != nullptr ? &conversion_info : nullptr,
                                                .usage = static_cast<VkImageUsageFlags>(desc.usage)};
    const void* view_next = conversion != nullptr ? static_cast<const void*>(&conversion_info) : nullptr;
    if (desc.usage != TextureUsageBits::None)
    {
        view_next = &usage_info;
    }
    const VkImageViewCreateInfo image_view_create_info = {
        .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
        .pNext = view_next,
        .image = texture.GetNativeImage(),
        .viewType = view_type,
        .format = ToVkFormat(texture_desc.format),
        .subresourceRange = {.aspectMask = static_cast<VkImageAspectFlags>(range.ResolveAspectMask(texture_desc.format)),
                             .baseMipLevel = range.first_mip_level,
                             .levelCount = range.mip_level_count,
                             .baseArrayLayer = range.first_array_layer,
                             .layerCount = range.array_layer_count},
    };
    RNDR_FORGE_VK_CHECK_EXPECTED(vkCreateImageView(device.GetNativeDevice(), &image_view_create_info, nullptr, &view.m_view),
                                 "vkCreateImageView", Result);
    return Result(std::move(view));
}

Rndr::Forge::TextureView::~TextureView()
{
    Destroy();
}

Rndr::Forge::TextureView::TextureView(TextureView&& other) noexcept
    : m_device(std::move(other.m_device)),
      m_texture(std::move(other.m_texture)),
      m_view(other.m_view),
      m_conversion(other.m_conversion),
      m_desc(other.m_desc)
{
    other.m_view = VK_NULL_HANDLE;
    other.m_conversion = VK_NULL_HANDLE;
}

Rndr::Forge::TextureView& Rndr::Forge::TextureView::operator=(TextureView&& other) noexcept
{
    if (this != &other)
    {
        Destroy();
        m_device = std::move(other.m_device);
        m_texture = std::move(other.m_texture);
        m_view = other.m_view;
        m_conversion = other.m_conversion;
        m_desc = other.m_desc;
        other.m_view = VK_NULL_HANDLE;
        other.m_conversion = VK_NULL_HANDLE;
    }
    return *this;
}

void Rndr::Forge::TextureView::Destroy()
{
    if (m_view != VK_NULL_HANDLE)
    {
        vkDestroyImageView(m_device->GetNativeDevice(), m_view, nullptr);
        m_view = VK_NULL_HANDLE;
    }
}

// Sampler

static Opal::Optional<VkCompareOp> ToVkCompareOp(Rndr::Comparator comparator)
{
    switch (comparator)
    {
        case Rndr::Comparator::Never:
            return Opal::Optional<VkCompareOp>(VK_COMPARE_OP_NEVER);
        case Rndr::Comparator::Always:
            return Opal::Optional<VkCompareOp>(VK_COMPARE_OP_ALWAYS);
        case Rndr::Comparator::Less:
            return Opal::Optional<VkCompareOp>(VK_COMPARE_OP_LESS);
        case Rndr::Comparator::Greater:
            return Opal::Optional<VkCompareOp>(VK_COMPARE_OP_GREATER);
        case Rndr::Comparator::Equal:
            return Opal::Optional<VkCompareOp>(VK_COMPARE_OP_EQUAL);
        case Rndr::Comparator::NotEqual:
            return Opal::Optional<VkCompareOp>(VK_COMPARE_OP_NOT_EQUAL);
        case Rndr::Comparator::LessEqual:
            return Opal::Optional<VkCompareOp>(VK_COMPARE_OP_LESS_OR_EQUAL);
        case Rndr::Comparator::GreaterEqual:
            return Opal::Optional<VkCompareOp>(VK_COMPARE_OP_GREATER_OR_EQUAL);
        default:
            return {};
    }
}

static Opal::Optional<VkSamplerReductionMode> ToVkSamplerReductionMode(Rndr::SamplerReduction reduction)
{
    switch (reduction)
    {
        case Rndr::SamplerReduction::WeightedAverage:
            return Opal::Optional<VkSamplerReductionMode>(VK_SAMPLER_REDUCTION_MODE_WEIGHTED_AVERAGE);
        case Rndr::SamplerReduction::Min:
            return Opal::Optional<VkSamplerReductionMode>(VK_SAMPLER_REDUCTION_MODE_MIN);
        case Rndr::SamplerReduction::Max:
            return Opal::Optional<VkSamplerReductionMode>(VK_SAMPLER_REDUCTION_MODE_MAX);
        default:
            return {};
    }
}

Opal::Expected<Rndr::Forge::Sampler, Rndr::ErrorCode> Rndr::Forge::Sampler::Create(const Device& device, const SamplerDesc& desc)
{
    return CreateSampler(device, desc, nullptr);
}

Opal::Expected<Rndr::Forge::Sampler, Rndr::ErrorCode> Rndr::Forge::Sampler::Create(const Device& device, const SamplerDesc& desc,
                                                                                   const SamplerYcbcrConversion& conversion)
{
    using Result = Opal::Expected<Sampler, ErrorCode>;

    if (!conversion.IsValid())
    {
        RNDR_LOG_ERROR("Forge: Sampler::Create was given an empty SamplerYcbcrConversion");
        return Result(ErrorCode::InvalidArgument);
    }
    const char* broken = nullptr;
    if (desc.address_mode_u != ImageAddressMode::Clamp || desc.address_mode_v != ImageAddressMode::Clamp ||
        desc.address_mode_w != ImageAddressMode::Clamp)
    {
        broken = "every address mode is Clamp";
    }
    else if (desc.max_anisotropy > 1.0f)
    {
        broken = "there is no anisotropy";
    }
    else if (desc.compare_enabled || desc.reduction != SamplerReduction::WeightedAverage)
    {
        broken = "it neither compares nor reduces";
    }
    else if ((desc.min_filter == ImageFilter::Linear || desc.mag_filter == ImageFilter::Linear ||
              desc.mip_map_filter == ImageFilter::Linear) &&
             !conversion.GetFormatSupport().linear_filter)
    {
        broken = "every filter, mip_map_filter included, is Nearest, since the format allows no linear filtering";
    }
    else if ((desc.min_filter != conversion.GetDesc().chroma_filter || desc.mag_filter != conversion.GetDesc().chroma_filter) &&
             !conversion.GetFormatSupport().separate_reconstruction_filter)
    {
        broken = "min_filter and mag_filter equal the conversion's chroma_filter, since the format allows no separate one";
    }
    if (broken != nullptr)
    {
        RNDR_LOG_ERROR("Forge: a sampler with a YCbCr conversion has to keep to what Vulkan allows it: {}", broken);
        return Result(ErrorCode::InvalidArgument);
    }
    return CreateSampler(device, desc, &conversion);
}

Opal::Expected<Rndr::Forge::Sampler, Rndr::ErrorCode> Rndr::Forge::Sampler::CreateSampler(const Device& device, const SamplerDesc& desc,
                                                                                          const SamplerYcbcrConversion* conversion)
{
    using Result = Opal::Expected<Sampler, ErrorCode>;

    if (desc.max_anisotropy > 1.0f && !device.GetEnabledFeatures().sampler_anisotropy)
    {
        RNDR_LOG_ERROR("Forge: an anisotropic sampler needs the device created with DeviceFeatures::sampler_anisotropy");
        return Result(ErrorCode::InvalidArgument);
    }
    // MIRROR_CLAMP_TO_EDGE is core in Vulkan 1.2 but still a feature, and a sampler naming it on a device
    // that did not enable it is undefined rather than a sampler that fails to create - the layer says so and
    // the driver samples something. Named here, the way max_anisotropy above is.
    const bool mirrors_once = desc.address_mode_u == ImageAddressMode::MirrorOnce || desc.address_mode_v == ImageAddressMode::MirrorOnce ||
                              desc.address_mode_w == ImageAddressMode::MirrorOnce;
    if (mirrors_once && !device.GetEnabledFeatures().sampler_mirror_clamp_to_edge)
    {
        RNDR_LOG_ERROR("Forge: ImageAddressMode::MirrorOnce needs the device created with DeviceFeatures::sampler_mirror_clamp_to_edge");
        return Result(ErrorCode::InvalidArgument);
    }
    RNDR_FORGE_TRANSLATE_EXPECTED(address_mode_u, ToVkSamplerAddressMode(desc.address_mode_u), "SamplerDesc::address_mode_u", Result);
    RNDR_FORGE_TRANSLATE_EXPECTED(address_mode_v, ToVkSamplerAddressMode(desc.address_mode_v), "SamplerDesc::address_mode_v", Result);
    RNDR_FORGE_TRANSLATE_EXPECTED(address_mode_w, ToVkSamplerAddressMode(desc.address_mode_w), "SamplerDesc::address_mode_w", Result);
    RNDR_FORGE_TRANSLATE_EXPECTED(border_color, ToVkBorderColor(desc.border_color), "SamplerDesc::border_color", Result);
    // Translated whether or not the comparison is on, so an operator out of range is refused either way
    // rather than only once someone turns it on.
    RNDR_FORGE_TRANSLATE_EXPECTED(compare_op, ToVkCompareOp(desc.compare_operator), "SamplerDesc::compare_operator", Result);
    RNDR_FORGE_TRANSLATE_EXPECTED(reduction_mode, ToVkSamplerReductionMode(desc.reduction), "SamplerDesc::reduction", Result);
    // A reduction is a feature of its own, and Vulkan has no answer for one that also compares: the two are
    // different ways of turning the texels read into one value.
    if (desc.reduction != SamplerReduction::WeightedAverage)
    {
        if (!device.GetEnabledFeatures().sampler_filter_minmax)
        {
            RNDR_LOG_ERROR("Forge: a min or max sampler needs the device created with DeviceFeatures::sampler_filter_minmax");
            return Result(ErrorCode::InvalidArgument);
        }
        if (desc.compare_enabled)
        {
            RNDR_LOG_ERROR("Forge: a sampler cannot both compare and reduce to a min or a max");
            return Result(ErrorCode::InvalidArgument);
        }
    }
    // Chained only when it changes something, so a device without the feature never sees the structure.
    const VkSamplerReductionModeCreateInfo reduction_create_info{.sType = VK_STRUCTURE_TYPE_SAMPLER_REDUCTION_MODE_CREATE_INFO,
                                                                 .reductionMode = reduction_mode};
    Sampler sampler;
    sampler.m_device = device;
    sampler.m_conversion = conversion != nullptr ? conversion->GetNativeConversion() : VK_NULL_HANDLE;
    // A sampler with a conversion neither reduces nor compares, so the two never share the chain.
    const VkSamplerYcbcrConversionInfo conversion_info{.sType = VK_STRUCTURE_TYPE_SAMPLER_YCBCR_CONVERSION_INFO,
                                                       .conversion = sampler.m_conversion};
    const void* next = nullptr;
    if (conversion != nullptr)
    {
        next = &conversion_info;
    }
    else if (desc.reduction != SamplerReduction::WeightedAverage)
    {
        next = &reduction_create_info;
    }
    const VkSamplerCreateInfo sampler_create_info = {
        .sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO,
        .pNext = next,
        .magFilter = ToVkFilter(desc.mag_filter),
        .minFilter = ToVkFilter(desc.min_filter),
        .mipmapMode = ToVkSamplerMipmapMode(desc.mip_map_filter),
        .addressModeU = address_mode_u,
        .addressModeV = address_mode_v,
        .addressModeW = address_mode_w,
        .mipLodBias = desc.lod_bias,
        .anisotropyEnable = desc.max_anisotropy > 1.0f ? VK_TRUE : VK_FALSE,
        .maxAnisotropy = desc.max_anisotropy,
        .compareEnable = desc.compare_enabled ? VK_TRUE : VK_FALSE,
        .compareOp = compare_op,
        .minLod = desc.min_lod,
        .maxLod = desc.max_lod,
        .borderColor = border_color,
    };
    RNDR_FORGE_VK_CHECK_EXPECTED(vkCreateSampler(device.GetNativeDevice(), &sampler_create_info, nullptr, &sampler.m_sampler),
                                 "vkCreateSampler", Result);
    return Result(std::move(sampler));
}

Rndr::Forge::Sampler::~Sampler()
{
    Destroy();
}

Rndr::Forge::Sampler::Sampler(Sampler&& other) noexcept
    : m_device(std::move(other.m_device)), m_sampler(other.m_sampler), m_conversion(other.m_conversion)
{
    other.m_sampler = VK_NULL_HANDLE;
    other.m_conversion = VK_NULL_HANDLE;
    other.m_device = nullptr;
}

Rndr::Forge::Sampler& Rndr::Forge::Sampler::operator=(Sampler&& other) noexcept
{
    if (this != &other)
    {
        Destroy();
        m_device = std::move(other.m_device);
        m_sampler = other.m_sampler;
        m_conversion = other.m_conversion;
        other.m_sampler = VK_NULL_HANDLE;
        other.m_conversion = VK_NULL_HANDLE;
        other.m_device = nullptr;
    }
    return *this;
}

void Rndr::Forge::Sampler::Destroy()
{
    if (m_sampler != VK_NULL_HANDLE)
    {
        vkDestroySampler(m_device->GetNativeDevice(), m_sampler, nullptr);
        m_sampler = VK_NULL_HANDLE;
    }
    m_conversion = VK_NULL_HANDLE;
}

// SamplerYcbcrConversion

static Opal::Optional<VkSamplerYcbcrModelConversion> ToVkYcbcrModel(Rndr::Forge::YcbcrModel model)
{
    switch (model)
    {
        case Rndr::Forge::YcbcrModel::RgbIdentity:
            return Opal::Optional<VkSamplerYcbcrModelConversion>(VK_SAMPLER_YCBCR_MODEL_CONVERSION_RGB_IDENTITY);
        case Rndr::Forge::YcbcrModel::YcbcrIdentity:
            return Opal::Optional<VkSamplerYcbcrModelConversion>(VK_SAMPLER_YCBCR_MODEL_CONVERSION_YCBCR_IDENTITY);
        case Rndr::Forge::YcbcrModel::Bt709:
            return Opal::Optional<VkSamplerYcbcrModelConversion>(VK_SAMPLER_YCBCR_MODEL_CONVERSION_YCBCR_709);
        case Rndr::Forge::YcbcrModel::Bt601:
            return Opal::Optional<VkSamplerYcbcrModelConversion>(VK_SAMPLER_YCBCR_MODEL_CONVERSION_YCBCR_601);
        case Rndr::Forge::YcbcrModel::Bt2020:
            return Opal::Optional<VkSamplerYcbcrModelConversion>(VK_SAMPLER_YCBCR_MODEL_CONVERSION_YCBCR_2020);
    }
    return {};
}

static Opal::Optional<VkSamplerYcbcrRange> ToVkYcbcrRange(Rndr::Forge::YcbcrRange range)
{
    switch (range)
    {
        case Rndr::Forge::YcbcrRange::Full:
            return Opal::Optional<VkSamplerYcbcrRange>(VK_SAMPLER_YCBCR_RANGE_ITU_FULL);
        case Rndr::Forge::YcbcrRange::Narrow:
            return Opal::Optional<VkSamplerYcbcrRange>(VK_SAMPLER_YCBCR_RANGE_ITU_NARROW);
    }
    return {};
}

static Opal::Optional<VkChromaLocation> ToVkChromaLocation(Rndr::Forge::ChromaLocation location)
{
    switch (location)
    {
        case Rndr::Forge::ChromaLocation::CositedEven:
            return Opal::Optional<VkChromaLocation>(VK_CHROMA_LOCATION_COSITED_EVEN);
        case Rndr::Forge::ChromaLocation::Midpoint:
            return Opal::Optional<VkChromaLocation>(VK_CHROMA_LOCATION_MIDPOINT);
    }
    return {};
}

Opal::Expected<Rndr::Forge::SamplerYcbcrConversion, Rndr::ErrorCode> Rndr::Forge::SamplerYcbcrConversion::Create(
    const Device& device, const SamplerYcbcrConversionDesc& desc)
{
    using Result = Opal::Expected<SamplerYcbcrConversion, ErrorCode>;

    if (!device.GetEnabledFeatures().sampler_ycbcr_conversion)
    {
        RNDR_LOG_ERROR("Forge: a SamplerYcbcrConversion needs the device created with DeviceFeatures::sampler_ycbcr_conversion");
        return Result(ErrorCode::InvalidArgument);
    }
    const bool is_external = desc.external_format.value != 0;
    if (is_external)
    {
#if RNDR_ANDROID
        if (!device.GetEnabledFeatures().android_hardware_buffer)
        {
            RNDR_LOG_ERROR(
                "Forge: a SamplerYcbcrConversion over an external format needs the device created with "
                "DeviceFeatures::android_hardware_buffer");
            return Result(ErrorCode::InvalidArgument);
        }
        if (desc.format != PixelFormat::Undefined)
        {
            RNDR_LOG_ERROR("Forge: a SamplerYcbcrConversion over an external format has PixelFormat::Undefined as its format");
            return Result(ErrorCode::InvalidArgument);
        }
#else
        RNDR_LOG_ERROR("Forge: an external format is an Android hardware buffer's, and this is not Android");
        return Result(ErrorCode::InvalidArgument);
#endif
    }
    else if (!IsYcbcrFormat(desc.format))
    {
        RNDR_LOG_ERROR("Forge: a SamplerYcbcrConversion is for a YCbCr format, and {} is not one", static_cast<u32>(desc.format));
        return Result(ErrorCode::InvalidArgument);
    }
    RNDR_FORGE_TRANSLATE_EXPECTED(model, ToVkYcbcrModel(desc.model), "SamplerYcbcrConversionDesc::model", Result);
    RNDR_FORGE_TRANSLATE_EXPECTED(range, ToVkYcbcrRange(desc.range), "SamplerYcbcrConversionDesc::range", Result);
    RNDR_FORGE_TRANSLATE_EXPECTED(x_offset, ToVkChromaLocation(desc.x_chroma_offset), "SamplerYcbcrConversionDesc::x_chroma_offset", Result);
    RNDR_FORGE_TRANSLATE_EXPECTED(y_offset, ToVkChromaLocation(desc.y_chroma_offset), "SamplerYcbcrConversionDesc::y_chroma_offset", Result);

    // What the format allows decides what the conversion may ask for, and a device is free to allow little.
    const YcbcrFormatSupport support =
        is_external ? desc.external_format.support : device.GetPhysicalDevice().GetYcbcrFormatSupport(desc.format);
    const bool wants_cosited = desc.x_chroma_offset == ChromaLocation::CositedEven || desc.y_chroma_offset == ChromaLocation::CositedEven;
    const bool wants_midpoint = desc.x_chroma_offset == ChromaLocation::Midpoint || desc.y_chroma_offset == ChromaLocation::Midpoint;
    const char* missing = nullptr;
    if (!support.sampled)
    {
        missing = "sampling the format at all";
    }
    else if (wants_cosited && !support.cosited_chroma)
    {
        missing = "cosited chroma (YcbcrFormatSupport::cosited_chroma)";
    }
    else if (wants_midpoint && !support.midpoint_chroma)
    {
        missing = "midpoint chroma (YcbcrFormatSupport::midpoint_chroma)";
    }
    else if (desc.chroma_filter == ImageFilter::Linear && !support.linear_chroma_filter)
    {
        missing = "a linear chroma filter (YcbcrFormatSupport::linear_chroma_filter)";
    }
    else if (desc.force_explicit_reconstruction && !support.explicit_reconstruction_forceable)
    {
        missing = "forcing explicit reconstruction (YcbcrFormatSupport::explicit_reconstruction_forceable)";
    }
    if (missing != nullptr)
    {
        if (is_external)
        {
            RNDR_LOG_ERROR("Forge: this buffer does not allow {} for its external format {}", missing, desc.external_format.value);
        }
        else
        {
            RNDR_LOG_ERROR("Forge: this device does not allow {} for the YCbCr format {}", missing, static_cast<u32>(desc.format));
        }
        return Result(ErrorCode::InvalidArgument);
    }

    SamplerYcbcrConversion conversion;
    conversion.m_device = device;
    conversion.m_desc = desc;
    conversion.m_support = support;
#if RNDR_ANDROID
    const VkExternalFormatANDROID external_format{.sType = VK_STRUCTURE_TYPE_EXTERNAL_FORMAT_ANDROID,
                                                  .externalFormat = desc.external_format.value};
    const void* next = is_external ? &external_format : nullptr;
#else
    const void* next = nullptr;
#endif
    constexpr VkComponentMapping k_identity = {.r = VK_COMPONENT_SWIZZLE_IDENTITY,
                                               .g = VK_COMPONENT_SWIZZLE_IDENTITY,
                                               .b = VK_COMPONENT_SWIZZLE_IDENTITY,
                                               .a = VK_COMPONENT_SWIZZLE_IDENTITY};
    const VkSamplerYcbcrConversionCreateInfo create_info{
        .sType = VK_STRUCTURE_TYPE_SAMPLER_YCBCR_CONVERSION_CREATE_INFO,
        .pNext = next,
        .format = ToVkFormat(desc.format),
        .ycbcrModel = model,
        .ycbcrRange = range,
        .components = is_external ? desc.external_format.components : k_identity,
        .xChromaOffset = x_offset,
        .yChromaOffset = y_offset,
        .chromaFilter = ToVkFilter(desc.chroma_filter),
        .forceExplicitReconstruction = desc.force_explicit_reconstruction ? VK_TRUE : VK_FALSE,
    };
    RNDR_FORGE_VK_CHECK_EXPECTED(vkCreateSamplerYcbcrConversion(device.GetNativeDevice(), &create_info, nullptr, &conversion.m_conversion),
                                 "vkCreateSamplerYcbcrConversion", Result);
    return Result(std::move(conversion));
}

Rndr::Forge::SamplerYcbcrConversion::~SamplerYcbcrConversion()
{
    Destroy();
}

Rndr::Forge::SamplerYcbcrConversion::SamplerYcbcrConversion(SamplerYcbcrConversion&& other) noexcept
    : m_device(std::move(other.m_device)), m_conversion(other.m_conversion), m_desc(other.m_desc), m_support(other.m_support)
{
    other.m_conversion = VK_NULL_HANDLE;
    other.m_device = nullptr;
}

Rndr::Forge::SamplerYcbcrConversion& Rndr::Forge::SamplerYcbcrConversion::operator=(SamplerYcbcrConversion&& other) noexcept
{
    if (this != &other)
    {
        Destroy();
        m_device = std::move(other.m_device);
        m_conversion = other.m_conversion;
        m_desc = other.m_desc;
        m_support = other.m_support;
        other.m_conversion = VK_NULL_HANDLE;
        other.m_device = nullptr;
    }
    return *this;
}

void Rndr::Forge::SamplerYcbcrConversion::Destroy()
{
    if (m_conversion != VK_NULL_HANDLE)
    {
        vkDestroySamplerYcbcrConversion(m_device->GetNativeDevice(), m_conversion, nullptr);
        m_conversion = VK_NULL_HANDLE;
    }
}
