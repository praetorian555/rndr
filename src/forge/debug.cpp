#include "rndr/forge/debug.hpp"

#include "opal/container/in-place-string.h"

#include "rndr/forge/buffer.hpp"
#include "rndr/forge/command-buffer.hpp"
#include "rndr/forge/descriptor-set.hpp"
#include "rndr/forge/device.hpp"
#include "rndr/forge/frame-context.hpp"
#include "rndr/forge/pipeline.hpp"
#include "rndr/forge/query.hpp"
#include "rndr/forge/shader.hpp"
#include "rndr/forge/swap-chain.hpp"
#include "rndr/forge/synchronization.hpp"
#include "rndr/forge/texture.hpp"
#include "rndr/forge/vulkan-result.hpp"

#if RNDR_ANDROID
#include <sys/system_properties.h>
#endif

namespace
{
/**
 * The Android emulator's guest Vulkan driver (gfxstream, vulkan.ranchu) crashes naming an image: its
 * vkSetDebugUtilsObjectNameEXT dereferences null for VK_OBJECT_TYPE_IMAGE. It reports the host GPU's vendor, device
 * and driver IDs, so nothing in Vulkan tells it apart, and ro.kernel.qemu is how Android itself does.
 */
bool IsAndroidEmulator()
{
#if RNDR_ANDROID
    static const bool k_is_emulator = []
    {
        char value[PROP_VALUE_MAX] = {};
        return __system_property_get("ro.kernel.qemu", value) > 0 && value[0] == '1';
    }();
    return k_is_emulator;
#else
    return false;
#endif
}

/**
 * The one call every overload is. Silent when the object holds no handle or the instance has no debug utils:
 * a name is a convenience, and refusing to attach one is never worth failing a frame over.
 */
void SetName(const Rndr::Forge::Device& device, VkObjectType object_type, Rndr::u64 handle, Opal::StringViewUtf8 name)
{
    // The loader hands out a callable pointer for an extension command whether or not the extension was
    // enabled, so asking the device is what keeps this from being an access violation. See CmdDrawMeshTasks.
    if (handle == 0 || !device.AreDebugUtilsEnabled() || vkSetDebugUtilsObjectNameEXT == nullptr || IsAndroidEmulator())
    {
        return;
    }
    Opal::Expected<Opal::StringUtf8, Opal::ErrorCode> terminated = name.ToString();
    if (!terminated.HasValue())
    {
        return;
    }
    const VkDebugUtilsObjectNameInfoEXT name_info{.sType = VK_STRUCTURE_TYPE_DEBUG_UTILS_OBJECT_NAME_INFO_EXT,
                                                  .objectType = object_type,
                                                  .objectHandle = handle,
                                                  .pObjectName = terminated->GetData()};
    const VkResult result = vkSetDebugUtilsObjectNameEXT(device.GetNativeDevice(), &name_info);
    if (result != VK_SUCCESS)
    {
        RNDR_LOG_ERROR("Forge: {} failed: {}", "vkSetDebugUtilsObjectNameEXT", Rndr::Forge::VkResultToString(result));
    }
}

template <typename Handle>
Rndr::u64 ToHandle(Handle handle)
{
    return reinterpret_cast<Rndr::u64>(handle);
}
}  // namespace

void Rndr::Forge::SetDebugName(const Device& device, const Buffer& buffer, Opal::StringViewUtf8 name)
{
    SetName(device, VK_OBJECT_TYPE_BUFFER, ToHandle(buffer.GetNativeBuffer()), name);
}

void Rndr::Forge::SetDebugName(const Device& device, const Texture& texture, Opal::StringViewUtf8 name)
{
    SetName(device, VK_OBJECT_TYPE_IMAGE, ToHandle(texture.GetNativeImage()), name);
    SetName(device, VK_OBJECT_TYPE_IMAGE_VIEW, ToHandle(texture.GetNativeImageView()), name);
}

void Rndr::Forge::SetDebugName(const Device& device, const TextureView& view, Opal::StringViewUtf8 name)
{
    SetName(device, VK_OBJECT_TYPE_IMAGE_VIEW, ToHandle(view.GetNativeImageView()), name);
}

void Rndr::Forge::SetDebugName(const Device& device, const Sampler& sampler, Opal::StringViewUtf8 name)
{
    SetName(device, VK_OBJECT_TYPE_SAMPLER, ToHandle(sampler.GetNativeSampler()), name);
}

void Rndr::Forge::SetDebugName(const Device& device, const Shader& shader, Opal::StringViewUtf8 name)
{
    SetName(device, VK_OBJECT_TYPE_SHADER_MODULE, ToHandle(shader.GetNativeShaderModule()), name);
}

void Rndr::Forge::SetDebugName(const Device& device, const Pipeline& pipeline, Opal::StringViewUtf8 name)
{
    SetName(device, VK_OBJECT_TYPE_PIPELINE, ToHandle(pipeline.GetNativePipeline()), name);
    SetName(device, VK_OBJECT_TYPE_PIPELINE_LAYOUT, ToHandle(pipeline.GetNativePipelineLayout()), name);
}

void Rndr::Forge::SetDebugName(const Device& device, const DescriptorSetLayout& layout, Opal::StringViewUtf8 name)
{
    SetName(device, VK_OBJECT_TYPE_DESCRIPTOR_SET_LAYOUT, ToHandle(layout.GetNativeDescriptorSetLayout()), name);
}

void Rndr::Forge::SetDebugName(const Device& device, const DescriptorPool& pool, Opal::StringViewUtf8 name)
{
    SetName(device, VK_OBJECT_TYPE_DESCRIPTOR_POOL, ToHandle(pool.GetNativeDescriptorPool()), name);
}

void Rndr::Forge::SetDebugName(const Device& device, const DescriptorSet& descriptor_set, Opal::StringViewUtf8 name)
{
    SetName(device, VK_OBJECT_TYPE_DESCRIPTOR_SET, ToHandle(descriptor_set.GetNativeDescriptorSet()), name);
}

void Rndr::Forge::SetDebugName(const Device& device, const CommandBuffer& command_buffer, Opal::StringViewUtf8 name)
{
    SetName(device, VK_OBJECT_TYPE_COMMAND_BUFFER, ToHandle(command_buffer.GetNativeCommandBuffer()), name);
}

void Rndr::Forge::SetDebugName(const Device& device, const Fence& fence, Opal::StringViewUtf8 name)
{
    SetName(device, VK_OBJECT_TYPE_FENCE, ToHandle(fence.GetNativeFence()), name);
}

void Rndr::Forge::SetDebugName(const Device& device, const Semaphore& semaphore, Opal::StringViewUtf8 name)
{
    SetName(device, VK_OBJECT_TYPE_SEMAPHORE, ToHandle(semaphore.GetNativeSemaphore()), name);
}

void Rndr::Forge::SetDebugName(const Device& device, const DeviceQueue& queue, Opal::StringViewUtf8 name)
{
    SetName(device, VK_OBJECT_TYPE_QUEUE, ToHandle(queue.GetNativeQueue()), name);
    SetName(device, VK_OBJECT_TYPE_COMMAND_POOL, ToHandle(queue.GetNativeCommandPool()), name);
}

void Rndr::Forge::SetDebugName(const Device& device, const TimestampQueryPool& query_pool, Opal::StringViewUtf8 name)
{
    SetName(device, VK_OBJECT_TYPE_QUERY_POOL, ToHandle(query_pool.GetNativeQueryPool()), name);
}

Rndr::Forge::ScopedDebugLabel::ScopedDebugLabel(CommandBuffer& command_buffer, const char* name, const Vector4f& color)
    : m_command_buffer(&command_buffer)
{
    // Best effort: a label that cannot be recorded is not something a scope guard has anything to do about.
    (void)m_command_buffer->CmdBeginDebugLabel(name, color);
}

Rndr::Forge::ScopedDebugLabel::ScopedDebugLabel(CommandBuffer& command_buffer, const Opal::StringUtf8& name, const Vector4f& color)
    : m_command_buffer(&command_buffer)
{
    (void)m_command_buffer->CmdBeginDebugLabel(name, color);
}

Rndr::Forge::ScopedDebugLabel::~ScopedDebugLabel()
{
    (void)m_command_buffer->CmdEndDebugLabel();
}

/** "shadow pass" plus " fence 1", since a name that does not say which frame it belongs to is half a name. */
static Opal::InPlaceStringUtf8<128> Indexed(Opal::StringViewUtf8 name, const char* what, Rndr::u32 index)
{
    Opal::InPlaceStringUtf8<128> text;
    (void)Opal::AppendFormat(text, "{} {} {}", name, what, index);
    return text;
}

void Rndr::Forge::SetDebugName(const Device& device, const FrameContext& frame_context, Opal::StringViewUtf8 name)
{
    // One name outside the loop: the timeline belongs to the whole loop rather than to a frame in it.
    Opal::InPlaceStringUtf8<128> timeline_name;
    (void)Opal::AppendFormat(timeline_name, "{} frame timeline", name);
    SetDebugName(device, frame_context.m_frame_timeline, timeline_name.GetView());
    for (i32 frame = 0; frame < frame_context.m_texture_ready_semaphores.GetSize(); ++frame)
    {
        SetDebugName(device, *frame_context.m_texture_ready_semaphores[frame],
                     Indexed(name, "texture ready", static_cast<u32>(frame)).GetView());
        SetDebugName(device, *frame_context.m_command_buffers[frame], Indexed(name, "commands", static_cast<u32>(frame)).GetView());
    }
    for (i32 texture = 0; texture < frame_context.m_render_finished_semaphores.GetSize(); ++texture)
    {
        SetDebugName(device, *frame_context.m_render_finished_semaphores[texture],
                     Indexed(name, "render finished", static_cast<u32>(texture)).GetView());
    }
}

void Rndr::Forge::SetDebugName(const Device& device, const SwapChain& swap_chain, Opal::StringViewUtf8 name)
{
    SetName(device, VK_OBJECT_TYPE_SWAPCHAIN_KHR, ToHandle(swap_chain.GetNativeSwapChain()), name);
    for (u32 texture_index = 0; texture_index < swap_chain.GetColorTextureCount(); ++texture_index)
    {
        SetDebugName(device, swap_chain.GetColorTexture(texture_index), name);
    }
}
