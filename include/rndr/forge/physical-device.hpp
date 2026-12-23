#pragma once

#include "volk.h"

#include "opal/container/dynamic-array.h"
#include "opal/container/expected.h"
#include "opal/container/optional.h"
#include "opal/container/string.h"

#include "rndr/error-codes.hpp"
#include "rndr/export.h"
#include "rndr/forge/forward.hpp"
#include "rndr/pixel-format.hpp"
#include "rndr/types.hpp"

OPAL_START_EXPORTED_TYPES

namespace Rndr::Forge
{

/**
 * A queue family's flags with the ones Vulkan implies added: a family that can do graphics or compute can do
 * transfer as well, and a driver may leave VK_QUEUE_TRANSFER_BIT out of such a family - Adreno does. Every
 * question Forge asks about a family's capabilities goes through this.
 * @param reported The flags the driver reported for the family.
 * @return The flags with the implied ones set.
 */
[[nodiscard]] constexpr VkQueueFlags AddImpliedQueueFlags(VkQueueFlags reported)
{
    return (reported & (VK_QUEUE_GRAPHICS_BIT | VK_QUEUE_COMPUTE_BIT)) != 0 ? reported | VK_QUEUE_TRANSFER_BIT : reported;
}

/**
 * What a device allows of a YCbCr format when it is sampled through a SamplerYcbcrConversion, which is what decides the
 * conversion it accepts. Every field false, and the count zero, for a format the device cannot sample at all.
 */
struct YcbcrFormatSupport
{
    /** An optimally tiled image of the format can be sampled. */
    bool sampled = false;
    /** It can be filled by a copy, which an upload needs. */
    bool transfer_destination = false;
    /** A conversion may place the chroma samples level with the even luma ones: ChromaLocation::CositedEven. */
    bool cosited_chroma = false;
    /** A conversion may place them between two luma samples: ChromaLocation::Midpoint. */
    bool midpoint_chroma = false;
    /** A conversion may rebuild the chroma between its samples with a linear filter. */
    bool linear_chroma_filter = false;
    /**
     * A sampler may filter linearly between texels and between mips: a sampler whose min_filter, mag_filter or
     * mip_map_filter is Linear needs it. Desktop drivers allow it for their YCbCr formats; a hardware buffer's
     * external format often does not.
     */
    bool linear_filter = false;
    /** A sampler of the format may filter with something other than the conversion's chroma filter. */
    bool separate_reconstruction_filter = false;
    /** A conversion may set force_explicit_reconstruction. */
    bool explicit_reconstruction_forceable = false;
    /**
     * How many descriptors one combined image sampler of the format takes from a descriptor pool. Size a pool for this
     * many per descriptor; most devices answer one, some more for a format of several planes.
     */
    u32 combined_image_sampler_descriptor_count = 0;
};

/**
 * What a set of format features allows a conversion, apart from combined_image_sampler_descriptor_count, which the
 * features do not say. PhysicalDevice::GetYcbcrFormatSupport reads a format's through this, and an Android hardware
 * buffer's format features (GetHardwareBufferProperties) go through it too.
 *
 * @param features The features of an optimally tiled image of the format.
 * @return Everything false when the features do not include sampling.
 */
[[nodiscard]] RNDR_API YcbcrFormatSupport ReadYcbcrFormatFeatures(VkFormatFeatureFlags features);

class RNDR_API PhysicalDevice
{
public:
    PhysicalDevice() = default;
    ~PhysicalDevice();

    /**
     * Read everything this device reports about itself: its properties, its features, its memory, its queue
     * families and its extensions.
     *
     * @param physical_device Handle the loader reported.
     * @param instance_api_version The Vulkan version the instance was created with, which caps what the device may
     *                             be used at - see GetApiVersion.
     * @return The device, ErrorCode::InvalidArgument for a null handle, or ErrorCode::GraphicsAPIError when
     *         the device reports no queue family at all, which no usable device does.
     */
    [[nodiscard]] static Opal::Expected<PhysicalDevice, ErrorCode> Create(VkPhysicalDevice physical_device, u32 instance_api_version);

    PhysicalDevice(const PhysicalDevice&) = delete;
    PhysicalDevice& operator=(const PhysicalDevice&) = delete;
    PhysicalDevice(PhysicalDevice&&) noexcept;
    PhysicalDevice& operator=(PhysicalDevice&&) noexcept;

    void Destroy();

    [[nodiscard]] bool IsValid() const { return m_physical_device != VK_NULL_HANDLE; }

    [[nodiscard]] VkPhysicalDevice GetNativePhysicalDevice() const { return m_physical_device; }
    [[nodiscard]] const VkPhysicalDeviceProperties& GetProperties() const { return m_properties; }
    /**
     * The Vulkan version this device can be used at: the lower of what it reports in GetProperties and what the
     * instance was created with, major and minor only. Functionality a version made core is there without its
     * extension exactly when this reaches that version.
     */
    [[nodiscard]] u32 GetApiVersion() const { return m_api_version; }
    [[nodiscard]] const VkPhysicalDeviceFeatures& GetFeatures() const { return m_features; }
    [[nodiscard]] const VkPhysicalDeviceMemoryProperties& GetMemoryProperties() const { return m_memory_properties; }
    /** The resolve modes for depth and stencil, and whether the two sides of one pass may be resolved apart. */
    [[nodiscard]] const VkPhysicalDeviceDepthStencilResolveProperties& GetDepthStencilResolveProperties() const
    {
        return m_depth_stencil_resolve_properties;
    }
    [[nodiscard]] const Opal::DynamicArray<VkQueueFamilyProperties>& GetQueueFamilyProperties() const { return m_queue_family_properties; }
    [[nodiscard]] const Opal::DynamicArray<Opal::StringUtf8>& GetSupportedExtensions() const { return m_supported_extensions; }
    /**
     * Find a queue family that has all of queue_flags and none of not_queue_flags, reading each family's flags with
     * the ones Vulkan implies added (see AddImpliedQueueFlags). Empty when this device has no such family, which is
     * an answer rather than a failure - see the error handling section of docs/forge.md.
     */
    [[nodiscard]] Opal::Optional<u32> GetQueueFamilyIndex(VkQueueFlags queue_flags, VkQueueFlags not_queue_flags = 0) const;

    /** Find a queue family that can present to the given surface. Empty when this device cannot present to it. */
    [[nodiscard]] Opal::Optional<u32> GetPresentQueueFamilyIndex(const Surface& surface) const;

    /**
     * Find a queue family that can present on this platform, asked without a surface - which is what a
     * device created before any window exists has to ask. On Windows this is
     * vkGetPhysicalDeviceWin32PresentationSupportKHR, which answers per family with nothing but the
     * physical device. On Linux the equivalent XCB query needs a connection and a visual, both of which
     * only a window supplies, and Android has no such query, so on both the graphics-capable family is
     * returned instead; whether it can present to a particular surface is verified when a swap chain is
     * created over one.
     *
     * Empty when no family can present, which is an answer rather than a failure.
     */
    [[nodiscard]] Opal::Optional<u32> GetPresentQueueFamilyIndex() const;

    [[nodiscard]] bool IsExtensionSupported(const char* extension_name) const;

    /**
     * The codecs a queue family can decode, as VkVideoCodecOperationFlagsKHR. Zero for a family that decodes nothing,
     * for one past the last, and for every family of a device without VK_KHR_video_queue.
     */
    [[nodiscard]] VkVideoCodecOperationFlagsKHR GetVideoCodecOperations(u32 queue_family) const;

    /** Whether a queue family can report the status of a video operation through a result status query. */
    [[nodiscard]] bool SupportsQueryResultStatus(u32 queue_family) const;

    /**
     * Find a video decode queue family that decodes every one of `codecs`. Empty when this device has none, which is an
     * answer rather than a failure.
     */
    [[nodiscard]] Opal::Optional<u32> GetDecodeQueueFamilyIndex(VkVideoCodecOperationFlagsKHR codecs) const;

    /**
     * Whether an optimally tiled image of this format can take part in a blit. Support is per format and per
     * side, so a format that can be blitted from cannot always be blitted into.
     * @param format Format of the image.
     * @param as_source True to ask about the source of the blit, false about the destination.
     */
    [[nodiscard]] bool SupportsBlit(PixelFormat format, bool as_source) const;

    /**
     * What this device allows of a YCbCr format sampled through a conversion, for an optimally tiled two dimensional
     * image. The answer for a format that is not a YCbCr one, or that the device cannot sample, has every field off.
     * @param format Format of the image, one that IsYcbcrFormat reports.
     */
    [[nodiscard]] YcbcrFormatSupport GetYcbcrFormatSupport(PixelFormat format) const;

    /**
     * Whether an optimally tiled image of this format can be filtered linearly, which a blit with a linear
     * filter needs of its source.
     */
    [[nodiscard]] bool SupportsLinearFilter(PixelFormat format) const;

    /**
     * The first memory type this device offers that the filter allows and that has all of `properties`.
     *
     * Forge allocates through VMA and never calls this; it is here for a caller reaching past Forge to
     * Vulkan, where the filter is `VkMemoryRequirements::memoryTypeBits` and the properties are whatever
     * the allocation needs to be able to do.
     *
     * @param type_filter Bit per memory type of this device, set for the ones the allocation may use.
     * @param properties Every property the type has to have. Zero accepts the first type the filter allows.
     * @return Index into the device's memory type array, or ErrorCode::FeatureNotSupported when no type
     *         satisfies both. Not a returned sentinel: index zero is a real memory type, so a caller could
     *         not tell one from a match and would allocate from the wrong heap.
     */
    [[nodiscard]] Opal::Expected<u32, ErrorCode> FindMemoryTypeIndex(u32 type_filter, VkMemoryPropertyFlags properties) const;

private:
    VkPhysicalDevice m_physical_device = VK_NULL_HANDLE;
    VkPhysicalDeviceProperties m_properties = {};
    u32 m_api_version = 0;
    VkPhysicalDeviceFeatures m_features = {};
    VkPhysicalDeviceMemoryProperties m_memory_properties = {};
    VkPhysicalDeviceDepthStencilResolveProperties m_depth_stencil_resolve_properties = {
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DEPTH_STENCIL_RESOLVE_PROPERTIES};
    Opal::DynamicArray<VkQueueFamilyProperties> m_queue_family_properties;
    /** Per queue family: the codecs it decodes or encodes, and whether it reports result status. Empty without video. */
    Opal::DynamicArray<VkVideoCodecOperationFlagsKHR> m_video_codec_operations;
    Opal::DynamicArray<bool> m_query_result_status_support;
    Opal::DynamicArray<Opal::StringUtf8> m_supported_extensions;
};

}  // namespace Rndr::Forge

OPAL_END_EXPORTED_TYPES