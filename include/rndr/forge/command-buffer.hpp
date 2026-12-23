#pragma once

#include "volk.h"

#include "opal/clonable-base.h"
#include "opal/container/expected.h"
#include "opal/container/optional.h"
#include "opal/container/ref.h"
#include "opal/container/scope-ptr.h"
#include "opal/container/string.h"
#include "opal/variant.h"

#include "rndr/error-codes.hpp"
#include "rndr/export.h"
#include "rndr/forge/forward.hpp"
#include "rndr/forge/synchronization.hpp"
#include "rndr/forge/types.hpp"
#include "rndr/forge/video.hpp"

OPAL_START_EXPORTED_TYPES

namespace Rndr::Forge
{

enum class AttachmentLoadOperation : u8
{
    Load,
    Clear,
    DontCare
};

enum class AttachmentStoreOperation : u8
{
    Store,
    DontCare
};

/**
 * How the samples of a texel become the one sample a resolve writes. A colour attachment takes the one its
 * format allows - Average for a float or normalized format, SampleZero for an integer one. Depth and stencil
 * take what the device reports in VkPhysicalDeviceDepthStencilResolveProperties, where SampleZero is the one
 * every device has; stencil is never averaged.
 */
enum class ResolveMode : u8
{
    Average,
    SampleZero,
    Min,
    Max
};

/** What a Clear load operation writes into a depth or a stencil attachment. */
struct DepthStencilClearValue
{
    f32 depth = 0.0f;
    u32 stencil = 0;
};

struct RenderingAttachmentDesc : Opal::ClonableBase<RenderingAttachmentDesc>
{
    /**
     * Texture to render into. Its image view is what the attachment names, and the layout it is rendered in
     * is the one the texture tracks - so a pass says which texture it draws into and nothing else, and a
     * layout that disagrees with the barriers that led up to it cannot be written here at all.
     *
     * Every level and layer the view covers has to be in one layout, and that layout has to be one the role
     * allows: ColorAttachment or General for a colour attachment, DepthStencilAttachment,
     * DepthStencilReadOnly or General for the other two. Anything else is refused, Undefined included - which is
     * a texture no barrier has moved into place yet.
     *
     * Empty for an attachment nobody filled in, which is refused rather than rendering into nothing.
     */
    Opal::Ref<const Texture> texture;
    /**
     * A view to render into instead of the texture's own - one mip level or one layer of it. When set it
     * replaces `texture`, which may be left empty, and the layout checked is the one the view's texture
     * tracks over the view's range. A view over more than one mip level is refused, since an attachment is
     * one level.
     */
    Opal::Ref<const TextureView> view;
    AttachmentLoadOperation load_operation = AttachmentLoadOperation::Clear;
    AttachmentStoreOperation store_operation = AttachmentStoreOperation::Store;
    /**
     * What a Clear load operation writes into the attachment: a Vector4f for a colour attachment, a
     * DepthStencilClearValue for a depth or a stencil one. Read only when `load_operation` is Clear, so an
     * attachment that loads or discards leaves the default alone whichever role it plays.
     *
     * A variant rather than a union because a union cannot say which member was written - which is the one
     * misuse the validation layer cannot catch either, `VkClearValue` being the same union. Writing the kind
     * the role does not use is refused at CmdBeginRendering instead of clearing to whatever the other member's
     * bytes happen to mean.
     */
    Opal::Variant<Vector4f, DepthStencilClearValue> clear_value = Vector4f{0.0f, 0.0f, 0.0f, 1.0f};
    /**
     * A texture with one sample the attachment is resolved into when the pass ends, which is the only resolve
     * there is for depth and stencil and for a transient multisampled attachment - CmdResolveTexture reads a
     * transfer source, and a transient texture cannot be one. Empty for no resolve. Same format as the
     * attachment, and in the layout the attachment's role renders in, less DepthStencilReadOnly: it is written.
     * A combined depth-stencil pass resolving both sides names the same texture on both.
     */
    Opal::Ref<const Texture> resolve_texture;
    /** A view to resolve into instead of resolve_texture's own, one mip level of it, the way `view` is to `texture`. */
    Opal::Ref<const TextureView> resolve_view;
    /** How the samples are combined, refused when the format or the device does not take it. */
    ResolveMode resolve_mode = ResolveMode::Average;

    OPAL_CLONE_FIELDS(texture, view, load_operation, store_operation, clear_value, resolve_texture, resolve_view, resolve_mode);
};

struct RenderingDesc
{
    Vector2i render_area_extent = {0, 0};
    Opal::DynamicArray<RenderingAttachmentDesc> color_attachments;
    /**
     * Depth attachment, absent for a pass that renders without one. Absent is the default, so a pass that
     * needs no depth says nothing rather than filling in a desc whose empty texture means "ignore this".
     * Present with no texture is a mistake and is refused.
     */
    Opal::Optional<RenderingAttachmentDesc> depth_attachment;
    /**
     * Stencil attachment, absent for a pass that does no stencil work. Vulkan takes the two sides separately
     * even when one texture carries both, so a combined format such as D24_UNORM_S8_UINT names the *same
     * texture* here as the depth attachment does - and takes its own load and store operations, since
     * clearing the depth and keeping the stencil is a thing a pass may want.
     *
     * A texture of its own is allowed only in a pass with no depth attachment: where both are present Vulkan
     * requires one image, and a desc naming two is refused here rather than at the validation layer.
     *
     * Present with no texture is a mistake and is refused, the way the depth attachment does.
     */
    Opal::Optional<RenderingAttachmentDesc> stencil_attachment;
    /**
     * How many attachment layers the pass renders, from the first layer of each attachment's view. A shader
     * picks the layer a primitive lands in with SV_RenderTargetArrayIndex - from a geometry stage, or from
     * the vertex stage with DeviceFeatures::shader_output_layer. Every attachment's view has to cover this
     * many layers, which for a texture's own view means one made with an array view type.
     */
    u32 layer_count = 1;
    /**
     * Views rendered by every draw of the pass, one bit per view; view i lands in attachment layer i, and a
     * shader reads which view it is running for as SV_ViewID. Zero is a pass without multiview. Needs
     * DeviceFeatures::multiview, a pipeline made with the same GraphicsPipelineDesc::view_mask, and every
     * attachment's view covering the highest layer the mask names. Leaves layer_count at one: Vulkan ignores
     * the layer count of a multiview pass, so a desc naming both is refused rather than half read.
     */
    u32 view_mask = 0;
};

/**
 * The three group counts of one indirect dispatch, laid out the way CmdDispatchIndirect reads them out of a
 * buffer. Write this into the buffer rather than three loose integers, so that the layout stays in one place.
 */
struct DispatchIndirectCommand
{
    u32 group_count_x = 0;
    u32 group_count_y = 0;
    u32 group_count_z = 0;
};

/**
 * The workgroup counts of one mesh task draw, laid out the way CmdDrawMeshTasksIndirect reads them. The same
 * three numbers as a dispatch, counted in task workgroups where there is a task stage and in mesh workgroups
 * where there is not.
 */
struct DrawMeshTasksIndirectCommand
{
    u32 group_count_x = 0;
    u32 group_count_y = 0;
    u32 group_count_z = 0;
};

/** The arguments of one indirect draw, laid out the way CmdDrawIndirect reads them out of a buffer. */
struct DrawIndirectCommand
{
    u32 vertex_count = 0;
    u32 instance_count = 0;
    u32 first_vertex = 0;
    u32 first_instance = 0;
};

/** The arguments of one indirect indexed draw, laid out the way CmdDrawIndexedIndirect reads them. */
struct DrawIndexedIndirectCommand
{
    u32 index_count = 0;
    u32 instance_count = 0;
    u32 first_index = 0;
    /** Added to every index before it reaches the vertex buffer. Signed, unlike the rest. */
    i32 vertex_offset = 0;
    u32 first_instance = 0;
};

/** Barriers of every kind that belong to one dependency, for CommandBuffer::CmdBarriers. */
struct Barriers
{
    Opal::ArrayView<const MemoryBarrier> memory;
    Opal::ArrayView<const BufferBarrier> buffer;
    Opal::ArrayView<const TextureBarrier> texture;
    /** What the dependency covers beyond the resources above. ByRegion is only valid inside a render pass. */
    DependencyFlagBits flags = DependencyFlagBits::None;
};

/** One range of one buffer copied into one range of another. */
struct BufferCopyRegion
{
    u64 source_offset = 0;
    u64 destination_offset = 0;
    /** As much as both buffers have left past their offsets, by default. */
    u64 size = k_whole_buffer;
};

/**
 * The part of a texture one copy or blit region touches. Unlike ImageSubresourceRange this names a single
 * mip level, because a copy reads or writes one level at a time.
 */
struct ImageSubresourceLayers
{
    /** Which aspect of the image we care about. Empty derives it from the format. */
    ImageAspectBits aspect_mask = ImageAspectBits::None;
    u32 mip_level = 0;
    u32 first_array_layer = 0;
    u32 array_layer_count = 1;
};

/**
 * One region copied between a buffer and a texture, in either direction. The buffer side is a linear run of
 * pixels and the texture side is a box inside one mip level.
 */
struct BufferTextureCopyRegion
{
    u64 buffer_offset = 0;
    /** Pixels per row in the buffer. Zero means the rows are packed to the width of texture_extent. */
    u32 buffer_row_length = 0;
    /** Rows per array layer in the buffer. Zero means they are packed to the height of texture_extent. */
    u32 buffer_layer_height = 0;
    ImageSubresourceLayers texture_subresource;
    Vector3i texture_offset = {0, 0, 0};
    /** Zero on an axis means the rest of the mip level past texture_offset on that axis. */
    Vector3i texture_extent = {0, 0, 0};
};

/**
 * One box of one mip level of a texture stretched into a box of another. Unlike a copy, the two boxes need
 * not be the same size or the same format - a blit resamples and converts.
 *
 * A negative extent runs the box backwards from its offset, which is how an axis is mirrored.
 */
struct TextureBlitRegion
{
    ImageSubresourceLayers source;
    ImageSubresourceLayers destination;
    Vector3i source_offset = {0, 0, 0};
    /** Zero on an axis means the rest of the source mip level past source_offset on that axis. */
    Vector3i source_extent = {0, 0, 0};
    Vector3i destination_offset = {0, 0, 0};
    /** Zero on an axis means the rest of the destination mip level past destination_offset on that axis. */
    Vector3i destination_extent = {0, 0, 0};
};

/** One box copied from one mip level of a texture into one mip level of another. */
struct TextureCopyRegion
{
    ImageSubresourceLayers source;
    ImageSubresourceLayers destination;
    Vector3i source_offset = {0, 0, 0};
    Vector3i destination_offset = {0, 0, 0};
    /** Zero on an axis means the rest of the source mip level past source_offset on that axis. */
    Vector3i extent = {0, 0, 0};
};

class RNDR_API CommandBuffer
{
public:
    CommandBuffer() = default;
    ~CommandBuffer();

    /**
     * Allocate a primary command buffer out of the queue's command pool.
     *
     * @param device Device the pool belongs to. Has to outlive the command buffer.
     * @param queue Queue the buffer is recorded for and submitted to. Has to outlive it as well.
     * @return The command buffer, or whatever the failing allocation maps to.
     */
    [[nodiscard]] static Opal::Expected<CommandBuffer, ErrorCode> Create(const Device& device, DeviceQueue& queue);

    CommandBuffer(const CommandBuffer&) = delete;
    CommandBuffer& operator=(const CommandBuffer&) = delete;

    CommandBuffer(CommandBuffer&& other) noexcept;
    CommandBuffer& operator=(CommandBuffer&& other) noexcept;

    /** Frees the command buffer and releases associated resources. */
    void Destroy();

    [[nodiscard]] bool IsValid() const { return m_native_command_buffer != VK_NULL_HANDLE; }
    [[nodiscard]] VkCommandBuffer GetNativeCommandBuffer() const { return m_native_command_buffer; }

    /**
     * Begin recording commands into the command buffer.
     * @param submit_one_time If true, the command buffer is intended to be submitted once and then reset or freed.
     * @return ErrorCode::Success, or whatever the failing call maps to.
     */
    ErrorCode Begin(bool submit_one_time = true) const;

    /** End recording commands. Must be called after Begin and before submitting the command buffer. */
    ErrorCode End() const;

    /** Reset the command buffer to its initial state, allowing it to be recorded again. */
    ErrorCode Reset() const;

    /**
     * Insert a pipeline barrier for a single texture. Used to transition image layouts and synchronize access
     * between pipeline stages.
     * @param texture_barrier Describes the source and destination stages, access masks, layouts, and the texture.
     */
    ErrorCode CmdTextureBarrier(const TextureBarrier& texture_barrier);

    /**
     * The same, for a barrier that came from one of the TextureBarrier presets that reads the texture's
     * current layout. A preset that could not be built reports through the command that would have used it,
     * so the two spellings read the same at a call site.
     */
    ErrorCode CmdTextureBarrier(const Opal::Expected<TextureBarrier, ErrorCode>& texture_barrier);

    /**
     * Insert a pipeline barrier for multiple textures in a single call.
     * @param texture_barriers Array of texture barrier descriptions.
     */
    ErrorCode CmdTextureBarriers(Opal::ArrayView<const TextureBarrier> texture_barriers);

    /**
     * Insert a pipeline barrier for a single buffer range. Buffers have no layout, so this only orders access.
     * @param buffer_barrier Describes the source and destination stages, access masks, and the range of the buffer.
     */
    ErrorCode CmdBufferBarrier(const BufferBarrier& buffer_barrier);

    /**
     * Insert a pipeline barrier for multiple buffer ranges in a single call.
     * @param buffer_barriers Array of buffer barrier descriptions.
     */
    ErrorCode CmdBufferBarriers(Opal::ArrayView<const BufferBarrier> buffer_barriers);

    /**
     * Insert a pipeline barrier that covers all memory, without naming a resource.
     * @param memory_barrier Describes the source and destination stages and access masks.
     */
    ErrorCode CmdMemoryBarrier(const MemoryBarrier& memory_barrier);

    /**
     * Insert every barrier of a Barriers group as one dependency. All of the other Cmd*Barrier methods are this
     * one with the other two groups left empty, so batching through it is one pipeline barrier where separate
     * calls would be several.
     * @param barriers Memory, buffer and texture barriers, any of which may be empty.
     * @return ErrorCode::Success, ErrorCode::OutOfBounds when a buffer or texture barrier reaches past its
     *         resource, or ErrorCode::InvalidArgument for a buffer barrier of no bytes or a stage the device did
     *         not enable. Nothing is recorded, and no tracked layout moves, when any of them is refused.
     */
    ErrorCode CmdBarriers(const Barriers& barriers);

    /**
     * Move a texture into a layout, with the stages and the access picked from what that layout is for. The
     * layout it is coming from is the one the texture tracks, so this is the whole transition in one line.
     * @param texture Texture to transition. Every mip level and array layer of it, so a texture whose levels
     *        disagree - one halfway through mip generation - is refused rather than guessed at.
     * @param new_layout Layout to move it into. One with no barrier preset is refused.
     */
    ErrorCode CmdTransition(Texture& texture, ImageLayout new_layout);

    /**
     * Copy ranges of one buffer into another. The source needs BufferUsageBits::TransferSource and the
     * destination BufferUsageBits::TransferDestination.
     * @param source Buffer to read from.
     * @param destination Buffer to write into.
     * @param regions Ranges to copy. A region reaching past the end of either buffer is refused.
     */
    ErrorCode CmdCopyBuffer(const Buffer& source, const Buffer& destination, Opal::ArrayView<const BufferCopyRegion> regions);

    /** Copy as much of the source as fits in the destination, both from offset zero. */
    ErrorCode CmdCopyBuffer(const Buffer& source, const Buffer& destination);

    /**
     * Write one 32-bit value over a range of a buffer, the way a counter or a draw count is zeroed before the
     * pass that accumulates into it. The buffer needs BufferUsageBits::TransferDestination, and a barrier from
     * the transfer stage stands between this and whatever reads the range.
     * @param buffer Buffer to fill.
     * @param value Written into every four bytes of the range.
     * @param offset Where the range starts, a multiple of four.
     * @param size Bytes to fill, a multiple of four. k_whole_buffer fills to the end, rounded down to a
     *        multiple of four; a range with nothing left in it, or reaching past the end, is refused.
     */
    ErrorCode CmdFillBuffer(const Buffer& buffer, u32 value, u64 offset = 0, u64 size = k_whole_buffer);

    /**
     * Write a few bytes into a buffer from the command stream, with no staging buffer: the data is copied into
     * the command buffer when this is recorded, so the caller's array may go away straight after. Meant for
     * small things - an indirect command, a handful of constants - and refused above 65536 bytes, which is
     * Vulkan's limit. The buffer needs BufferUsageBits::TransferDestination.
     * @param buffer Buffer to write into.
     * @param data Bytes to write, a non-zero multiple of four of them.
     * @param offset Where they go, a multiple of four. A range reaching past the end is refused.
     */
    ErrorCode CmdUpdateBuffer(const Buffer& buffer, Opal::ArrayView<const u8> data, u64 offset = 0);

    /**
     * Copy regions of a buffer into a texture. The buffer needs BufferUsageBits::TransferSource and the
     * texture TextureUsageBits::TransferDestination.
     * @param buffer Source buffer holding the pixels.
     * @param texture Destination texture.
     * @param regions Regions to copy, each naming one mip level of the texture. Every level they name has to
     *        be in TransferDestination or General, which is read off the texture rather than asked for.
     */
    ErrorCode CmdCopyBufferToTexture(const Buffer& buffer, Texture& texture,
                                     Opal::ArrayView<const BufferTextureCopyRegion> regions);

    /**
     * Copy data from a buffer to a texture. Handles all mip levels described by the bitmap. The destination
     * texture must be in the TransferDestination layout.
     * @param buffer Source buffer containing the pixel data.
     * @param bitmap Bitmap describing the dimensions of the texture and its mip level offsets.
     * @param texture Destination texture to copy into.
     */
    ErrorCode CmdCopyBufferToTexture(const Buffer& buffer, const Bitmap& bitmap, Texture& texture);

    /**
     * Copy regions of a texture into a buffer, which is how anything rendered is read back. The texture needs
     * TextureUsageBits::TransferSource and the buffer BufferUsageBits::TransferDestination.
     * @param texture Source texture.
     * @param buffer Destination buffer.
     * @param regions Regions to copy, each naming one mip level of the texture. Every level they name has to
     *        be in TransferSource or General, which is read off the texture rather than asked for.
     */
    ErrorCode CmdCopyTextureToBuffer(const Texture& texture, const Buffer& buffer,
                                     Opal::ArrayView<const BufferTextureCopyRegion> regions);

    /**
     * Copy regions of one texture into another. Both must have the same format and sample count, which the
     * validation layer checks; a copy does not convert the way a blit does.
     * @param source Texture to read from. Needs TextureUsageBits::TransferSource.
     * @param destination Texture to write into. Needs TextureUsageBits::TransferDestination.
     * @param regions Regions to copy. The layouts come off the two textures: every level the regions name
     *        has to be in TransferSource on the source and TransferDestination on the destination, or in
     *        General on either.
     */
    ErrorCode CmdCopyTexture(const Texture& source, Texture& destination, Opal::ArrayView<const TextureCopyRegion> regions);

    /**
     * Average the samples of a multisampled texture into a texture with one sample, which is the only way
     * out of a multisampled colour attachment: it cannot be copied, blitted or read back, and a shader has
     * to fetch it one sample at a time.
     *
     * A resolve names regions the way a copy does, so it takes the same region type. Both textures have to
     * share a format, the source has to carry more than one sample and the destination exactly one - all
     * three are refused here rather than found out by the validation layer.
     * @param source Multisampled texture to read. Needs TextureUsageBits::TransferSource.
     * @param destination Texture with one sample to write into. Needs TextureUsageBits::TransferDestination.
     * @param regions Regions to resolve, each naming one mip level on either side. The layouts come off the
     *        two textures, the way CmdCopyTexture reads them.
     */
    ErrorCode CmdResolveTexture(const Texture& source, Texture& destination,
                                Opal::ArrayView<const TextureCopyRegion> regions);

    /**
     * Stretch regions of one texture into another, resampling and converting on the way. The formats need not
     * match, which is what separates this from CmdCopyTexture, but both have to support being blitted - a
     * format that cannot is refused rather than being found out by the validation layer.
     * @param source Texture to read from. Needs TextureUsageBits::TransferSource.
     * @param destination Texture to write into. Needs TextureUsageBits::TransferDestination.
     * @param regions Regions to blit.
     * @param filter How the source is sampled where the two boxes differ in size. A linear filter needs the
     *               source format to support linear filtering.
     * @note The layouts come off the two textures, the way CmdCopyTexture reads them.
     */
    ErrorCode CmdBlitTexture(const Texture& source, Texture& destination, Opal::ArrayView<const TextureBlitRegion> regions,
                             ImageFilter filter = ImageFilter::Linear);

    /**
     * Fill every mip level below the first by blitting each level into the next, halving it each time. The
     * texture needs both transfer usages and a format this device can blit and filter linearly, all three of
     * which are refused rather than being left to the validation layer.
     * @param texture Texture whose mip 0 is filled and whose remaining levels are not. Every level of it has
     *        to be in the same layout, which is what it is brought out of.
     * @param final_layout Layout to leave the whole texture in, every level in the same one.
     */
    ErrorCode CmdGenerateMips(Texture& texture, ImageLayout final_layout = ImageLayout::ShaderReadOnly);

    /**
     * Begin a dynamic rendering pass. Uses VK_KHR_dynamic_rendering, no render pass or framebuffer objects needed.
     * @param desc Render area, colour attachments, and the optional depth and stencil ones. Each attachment
     *        names a texture, and the layout it is rendered in is read off that texture the way the copies
     *        read theirs - so an attachment whose texture is in a layout its role does not allow is refused,
     *        rather than being a plausible-but-wrong layout no validation layer can catch.
     */
    ErrorCode CmdBeginRendering(const RenderingDesc& desc);

    /** End the current dynamic rendering pass. Must be paired with a prior CmdBeginRendering call. */
    ErrorCode CmdEndRendering();

    /**
     * Set the viewport for subsequent draw commands.
     * @param offset Top-left corner of the viewport in pixels.
     * @param extent Width and height of the viewport in pixels.
     * @param min_depth Minimum depth value of the viewport. Range [0, 1].
     * @param max_depth Maximum depth value of the viewport. Range [0, 1].
     */
    ErrorCode CmdSetViewport(const Vector2f& offset, const Vector2f& extent, f32 min_depth = 0.0f, f32 max_depth = 1.0f);

    /**
     * Set the scissor rectangle for subsequent draw commands. Pixels outside the scissor rectangle are discarded.
     * @param offset Top-left corner of the scissor rectangle in pixels.
     * @param extent Width and height of the scissor rectangle in pixels.
     */
    ErrorCode CmdSetScissor(const Vector2i& offset, const Vector2i& extent);

    /**
     * Set the depth bias for the draws that follow, for a pipeline that named DynamicStateBits::DepthBias.
     * The pipeline still decides whether bias is enabled at all; this only supplies the values.
     * @param constant_factor Added to every fragment, scaled by the smallest depth difference the format resolves.
     * @param clamp Largest bias in either direction. Zero disables clamping, and a non-zero value needs
     *              DeviceFeatures::depth_bias_clamp.
     * @param slope_factor Scaled by how steep the polygon is in screen space.
     */
    ErrorCode CmdSetDepthBias(f32 constant_factor, f32 clamp = 0.0f, f32 slope_factor = 0.0f);

    /**
     * Set the stencil comparison value for the draws that follow, for a pipeline that named
     * DynamicStateBits::StencilReference.
     * @param reference Value the stencil test compares against.
     * @param faces Which faces it applies to.
     */
    ErrorCode CmdSetStencilReference(u32 reference, StencilFaceBits faces = StencilFaceBits::FrontAndBack);

    /**
     * Set which bits the stencil test reads, for a pipeline that named DynamicStateBits::StencilCompareMask.
     * @param compare_mask Bits of the stencil value and of the reference the comparison looks at.
     * @param faces Which faces it applies to.
     */
    ErrorCode CmdSetStencilCompareMask(u32 compare_mask, StencilFaceBits faces = StencilFaceBits::FrontAndBack);

    /**
     * Set which bits a stencil write touches, for a pipeline that named DynamicStateBits::StencilWriteMask.
     * @param write_mask Bits a stencil operation is allowed to change. Zero writes nothing.
     * @param faces Which faces it applies to.
     */
    ErrorCode CmdSetStencilWriteMask(u32 write_mask, StencilFaceBits faces = StencilFaceBits::FrontAndBack);

    /**
     * Set the line width for the draws that follow, for a pipeline that named DynamicStateBits::LineWidth.
     * @param width Width in pixels. Anything other than one needs DeviceFeatures::wide_lines, which this
     *              checks rather than leaving to the validation layer.
     */
    ErrorCode CmdSetLineWidth(f32 width);

    /**
     * Bind a vertex buffer to a specific binding point.
     * @param buffer The vertex buffer to bind.
     * @param binding The binding point index as specified in the vertex input description.
     * @param offset Byte offset into the buffer where vertex data begins.
     */
    ErrorCode CmdBindVertexBuffer(const Buffer& buffer, u32 binding, u64 offset = 0);

    /**
     * Bind an index buffer for subsequent indexed draw commands.
     * @param buffer The index buffer to bind.
     * @param offset Byte offset into the buffer where index data begins.
     * @param index_size Size of each index element (uint8, uint16, or uint32).
     */
    ErrorCode CmdBindIndexBuffer(const Buffer& buffer, u64 offset, IndexSize index_size);

    /**
     * Bind a graphics or compute pipeline. The bind point is determined by the pipeline type.
     * @param pipeline The pipeline to bind.
     */
    ErrorCode CmdBindPipeline(const Pipeline& pipeline);

    /**
     * Bind a single descriptor set to a pipeline.
     * @param pipeline The pipeline whose layout is used for binding.
     * @param descriptor_set The descriptor set to bind.
     * @param first_set Index of the first descriptor set slot to bind to.
     */
    ErrorCode CmdBindDescriptorSet(const Pipeline& pipeline, const DescriptorSet& descriptor_set, u32 first_set = 0);

    /**
     * Bind multiple descriptor sets to a pipeline in a single call.
     * @param pipeline The pipeline whose layout is used for binding.
     * @param descriptor_sets Array of descriptor sets to bind.
     * @param first_set Index of the first descriptor set slot to bind to.
     */
    ErrorCode CmdBindDescriptorSets(const Pipeline& pipeline,
                                    Opal::ArrayView<const Opal::Ref<const DescriptorSet>> descriptor_sets, u32 first_set = 0);

    /**
     * Push constant data to the pipeline.
     * @param pipeline The pipeline whose layout defines the push constant ranges.
     * @param shader_stages Shader stages that will access the push constant data.
     * @param data Data to push as byte array.
     * @param offset Byte offset into the push constant range.
     * @return ErrorCode::Success, or ErrorCode::InvalidArgument for an empty pipeline, empty data, an offset or
     *         size that is not a multiple of 4, or a push the pipeline's ranges do not allow: every byte pushed
     *         has to lie in a range for each of the stages named, and the stages named have to include every
     *         stage of each range the push touches.
     */
    ErrorCode CmdPushConstants(const Pipeline& pipeline, ShaderTypeBits shader_stages, Opal::ArrayView<const u8> data,
                               u32 offset = 0);

    /**
     * Draw indexed primitives.
     * @param index_count Number of indices to draw.
     * @param instance_count Number of instances to draw.
     * @param first_index Offset into the index buffer in number of indices.
     * @param vertex_offset Value added to the vertex index before indexing into the vertex buffer.
     * @param first_instance Instance ID of the first instance to draw.
     */
    ErrorCode CmdDrawIndexed(u32 index_count, u32 instance_count = 1, u32 first_index = 0, i32 vertex_offset = 0,
                             u32 first_instance = 0);

    /**
     * Draw without an index buffer, walking the vertex buffers in order.
     * @param vertex_count Number of vertices to draw.
     * @param instance_count Number of instances to draw.
     * @param first_vertex Index of the first vertex to draw.
     * @param first_instance Instance ID of the first instance to draw.
     */
    ErrorCode CmdDraw(u32 vertex_count, u32 instance_count = 1, u32 first_vertex = 0, u32 first_instance = 0);

    /**
     * Draw one or more times with the arguments the device reads out of a buffer when it runs the command,
     * rather than from values known while recording.
     * @param buffer Buffer holding the commands. Must have been created with BufferUsageBits::IndirectBuffer.
     * @param offset Byte offset of the first DrawIndirectCommand. Must be a multiple of 4.
     * @param draw_count Number of commands to read.
     * @param stride Bytes between commands. Only read when draw_count is above one.
     */
    ErrorCode CmdDrawIndirect(const Buffer& buffer, u64 offset = 0, u32 draw_count = 1,
                              u32 stride = static_cast<u32>(sizeof(DrawIndirectCommand)));

    /**
     * The indexed counterpart of CmdDrawIndirect. Reads DrawIndexedIndirectCommand and needs a bound index
     * buffer, the way CmdDrawIndexed does.
     * @param buffer Buffer holding the commands. Must have been created with BufferUsageBits::IndirectBuffer.
     * @param offset Byte offset of the first DrawIndexedIndirectCommand. Must be a multiple of 4.
     * @param draw_count Number of commands to read.
     * @param stride Bytes between commands. Only read when draw_count is above one.
     */
    ErrorCode CmdDrawIndexedIndirect(const Buffer& buffer, u64 offset = 0, u32 draw_count = 1,
                                     u32 stride = static_cast<u32>(sizeof(DrawIndexedIndirectCommand)));

    /**
     * CmdDrawIndirect with the number of commands read out of a buffer as well, when the device runs the
     * command. What a culling pass on the device writes is the list of draws and how long it is, and this is
     * the draw that reads both.
     *
     * Needs DeviceFeatures::draw_indirect_count, and is refused without it. More than one command does not
     * need multi_draw_indirect here: the count is the device's to decide.
     *
     * @param buffer Buffer holding the commands. Must have been created with BufferUsageBits::IndirectBuffer.
     * @param offset Byte offset of the first DrawIndirectCommand. Must be a multiple of 4.
     * @param count_buffer Buffer holding the count, a u32. Must have been created with
     *        BufferUsageBits::IndirectBuffer as well.
     * @param count_offset Byte offset of the count. Must be a multiple of 4.
     * @param max_draw_count The most commands the device may read, whatever the count says. All of them have
     *        to fit in the buffer, since which of them are read is not known while recording.
     * @param stride Bytes between commands. Always read, unlike the plain indirect draw, since the count is.
     * @return ErrorCode::Success, ErrorCode::InvalidArgument without the feature, for a buffer without the
     *         indirect usage, or for an unaligned offset or stride, or ErrorCode::OutOfBounds when the commands
     *         or the count reach past their buffer.
     */
    ErrorCode CmdDrawIndirectCount(const Buffer& buffer, u64 offset, const Buffer& count_buffer, u64 count_offset,
                                   u32 max_draw_count, u32 stride = static_cast<u32>(sizeof(DrawIndirectCommand)));

    /** The indexed counterpart of CmdDrawIndirectCount, reading DrawIndexedIndirectCommand. */
    ErrorCode CmdDrawIndexedIndirectCount(const Buffer& buffer, u64 offset, const Buffer& count_buffer, u64 count_offset,
                                          u32 max_draw_count,
                                          u32 stride = static_cast<u32>(sizeof(DrawIndexedIndirectCommand)));

    /**
     * Draw through the task and mesh shader stages, which replace vertex input and the vertex shader. The
     * counts are in workgroups, the way a compute dispatch counts them.
     * @note Needs the device created with DeviceFeatures::mesh_shader, which pulls in VK_EXT_mesh_shader.
     *       The loader hands out a callable trampoline whether or not the extension was enabled, so this
     *       is refused rather than calling through one that has nothing behind it.
     * @param group_count_x Number of workgroups in the X dimension.
     * @param group_count_y Number of workgroups in the Y dimension.
     * @param group_count_z Number of workgroups in the Z dimension.
     */
    ErrorCode CmdDrawMeshTasks(u32 group_count_x, u32 group_count_y = 1, u32 group_count_z = 1);

    /**
     * CmdDrawMeshTasks with the workgroup counts read out of a buffer when the device runs the command, which is
     * how a culling pass on the device hands its surviving clusters to the mesh stage.
     *
     * Needs DeviceFeatures::mesh_shader, and more than one command needs multi_draw_indirect as well - both
     * refused without them.
     *
     * @param buffer Buffer holding the commands. Must have been created with BufferUsageBits::IndirectBuffer.
     * @param offset Byte offset of the first DrawMeshTasksIndirectCommand. Must be a multiple of 4.
     * @param draw_count Number of commands to read.
     * @param stride Bytes between commands. Only read when draw_count is above one.
     */
    ErrorCode CmdDrawMeshTasksIndirect(const Buffer& buffer, u64 offset = 0, u32 draw_count = 1,
                                       u32 stride = static_cast<u32>(sizeof(DrawMeshTasksIndirectCommand)));

    /**
     * CmdDrawMeshTasksIndirect with the number of commands read out of a buffer too, the way
     * CmdDrawIndirectCount reads it. Needs DeviceFeatures::mesh_shader and DeviceFeatures::draw_indirect_count,
     * and takes the same arguments and the same checks as that draw.
     */
    ErrorCode CmdDrawMeshTasksIndirectCount(const Buffer& buffer, u64 offset, const Buffer& count_buffer, u64 count_offset,
                                            u32 max_draw_count,
                                            u32 stride = static_cast<u32>(sizeof(DrawMeshTasksIndirectCommand)));

    /**
     * Dispatch a compute workload. The counts are in local workgroups, not invocations, so the total invocation
     * count is these multiplied by the local size the compute shader declares. Requires a bound compute pipeline.
     * @param group_count_x Number of local workgroups in the X dimension.
     * @param group_count_y Number of local workgroups in the Y dimension.
     * @param group_count_z Number of local workgroups in the Z dimension.
     */
    ErrorCode CmdDispatch(u32 group_count_x, u32 group_count_y = 1, u32 group_count_z = 1);

    /**
     * Dispatch a compute workload whose group counts the device reads out of a buffer when it runs the command,
     * rather than from values known while recording. The buffer holds a DispatchIndirectCommand at the offset.
     * @param buffer Buffer holding the group counts. Must have been created with BufferUsageBits::IndirectBuffer.
     * @param offset Byte offset of the DispatchIndirectCommand. Must be a multiple of 4.
     */
    ErrorCode CmdDispatchIndirect(const Buffer& buffer, u64 offset = 0);

    /**
     * Open a named region in the command stream, which a capture shows as one collapsible entry in place of
     * the loose commands inside it. Where SetDebugName says what a resource is, a label says what a stretch
     * of work is, so the two answer different questions about the same capture.
     *
     * Every label call is a no-op when the instance did not enable VK_EXT_debug_utils - all three test the
     * same condition, so a build without it skips both halves of a region rather than one. A label is a
     * convenience, and refusing to attach one is never worth failing a frame over.
     *
     * The const char* overload is the one a label written into the source wants, and the one the
     * RNDR_GPU_EVENT_* macros use. Vulkan takes a const char* here, so it converts nothing; a StringUtf8 built
     * from a literal at the call site is a copy, and past the 23 characters that fit inline an allocation, both
     * paid before the extension is even known to be there.
     *
     * @param name Text shown in place of the region. Copied by the driver during the call, so it does not have
     *        to outlive it.
     * @param color What a capture tool tints the region with, RGBA in [0, 1]. Purely a hint: Vulkan gives it
     *        no meaning, the validation layer never reads it, and a tool is free to ignore it.
     */
    ErrorCode CmdBeginDebugLabel(const char* name, const Vector4f& color = {1.0f, 1.0f, 1.0f, 1.0f});
    ErrorCode CmdBeginDebugLabel(const Opal::StringUtf8& name, const Vector4f& color = {1.0f, 1.0f, 1.0f, 1.0f});

    /** Close the region the last CmdBeginDebugLabel opened. Regions nest, and every one has to be closed. */
    ErrorCode CmdEndDebugLabel();

    /**
     * Mark one point in the command stream rather than a region, for something that happens rather than
     * something that takes time.
     * @param name Text shown at the marker.
     * @param color What a capture tool tints the marker with, RGBA in [0, 1]. A hint, as above.
     */
    ErrorCode CmdInsertDebugLabel(const char* name, const Vector4f& color = {1.0f, 1.0f, 1.0f, 1.0f});
    ErrorCode CmdInsertDebugLabel(const Opal::StringUtf8& name, const Vector4f& color = {1.0f, 1.0f, 1.0f, 1.0f});

    /**
     * Put a range of a query pool back into the state a write needs. A pool holds undefined values until it
     * is reset, so this has to run before the first timestamp is written into it and before every reuse.
     *
     * The host side of this is TimestampQueryPool::Reset, which needs DeviceFeatures::host_query_reset;
     * recording the reset works on every device and is what a per-frame pool wants anyway.
     *
     * @param query_pool Pool to reset.
     * @param first_query First query to reset.
     * @param query_count How many to reset. k_all_queries is the rest of the pool past first_query.
     */
    ErrorCode CmdResetQueryPool(const TimestampQueryPool& query_pool, u32 first_query = 0, u32 query_count = k_all_queries);

    /**
     * The same for video status queries, recorded outside a video coding scope - before CmdBeginVideoCoding.
     * @return ErrorCode::InvalidArgument inside a scope or for an empty pool, ErrorCode::OutOfBounds when the range does not fit.
     */
    ErrorCode CmdResetQueryPool(const VideoStatusQueryPool& query_pool, u32 first_query = 0, u32 query_count = k_all_queries);

    /**
     * Write the GPU tick counter into one query of a pool.
     *
     * This is a marker in the command stream rather than a timer around a scope: the tick is written once
     * every previously submitted command has reached @p stage. Which stage that is decides what a pair of
     * timestamps means - see the timestamp section of docs/forge.md - and the short version is that
     * PipelineStart then PipelineEnd measures a span of the queue while PipelineEnd on both sides measures
     * one operation with the pipeline drained around it.
     *
     * @param query_pool Pool to write into. Must have been reset since the last write to this query.
     * @param query_index Which query of the pool. Past the end of the pool is refused.
     * @param stage Exactly one pipeline stage. More than one bit is refused, since vkCmdWriteTimestamp2 forbids
     *        it, and the stage also has to be one the queue family supports.
     */
    ErrorCode CmdWriteTimestamp(const TimestampQueryPool& query_pool, u32 query_index,
                                PipelineStageBits stage = PipelineStageBits::AllCommands);

    /**
     * Open a video coding scope over a session, which every decode is recorded inside. Only on a command buffer of a
     * decode queue whose family decodes the session's codec, and not inside another scope.
     * @param desc The session, the stream's parameters, and every reference slot the scope's decodes read or fill.
     * @return ErrorCode::InvalidArgument for an empty session, an AV1 session without parameters, a slot past the
     *         session's, a picture without a decode view, a queue that does not decode the codec, or a scope already open.
     */
    ErrorCode CmdBeginVideoCoding(const VideoCodingDesc& desc);

    /**
     * Reset the session, which a session needs before its first decode and a stream after a seek to start over: every
     * reference slot is let go.
     */
    ErrorCode CmdResetVideoCoding();

    /**
     * Decode one picture of an H.264, H.265 or AV1 session. With VideoDecodeDesc::status_query_pool set, the decode writes
     * whether it succeeded into that query. What the desc points at is copied, the AV1 picture's structures included, so
     * it need only last until the call returns.
     * @return ErrorCode::InvalidArgument outside a scope, for a bitstream buffer without BufferUsageBits::VideoDecodeSource,
     *         a bitstream range that breaks the session's alignments or reaches past the buffer, no slice, a picture
     *         without a decode view, more references than the session takes, an H.265 reference picture set naming a slot
     *         that is not among the references, an AV1 reference name that is not among them or a reference no name
     *         names, an AV1 picture without a tile, with a tile or its frame header outside the range, without a structure
     *         its picture information has to point at, or applying film grain under a profile without it or into its own
     *         setup slot, or a status query pool for another profile;
     *         OutOfBounds for a slot past the session's or a status query past its pool.
     */
    ErrorCode CmdDecodeVideo(const VideoDecodeDesc& desc);

    /** Close the video coding scope CmdBeginVideoCoding opened. */
    ErrorCode CmdEndVideoCoding();

private:
    friend class GpuProfiler;
    friend class ScopedGpuProfile;

    /** Destroy the framebuffers and drop the decode records of the last recording. Only while the buffer is not pending. */
    void ReleaseRecording() const;

    Opal::Ref<const Device> m_device;
    Opal::Ref<DeviceQueue> m_queue;
    VkCommandBuffer m_native_command_buffer = VK_NULL_HANDLE;
    /** The session of the open video coding scope, or null outside one. Mutable since Begin, which is const, clears it. */
    mutable const VideoSession* m_video_session = nullptr;
    mutable GpuProfiler* m_gpu_profiler = nullptr;
    /**
     * On a device that records passes as render passes (Device::UsesRenderPasses), the framebuffer each pass of this
     * recording was made with. Kept until the buffer is recorded again, reset or freed, which Vulkan only allows once
     * the device is done with it - so no pass still in flight loses its framebuffer. Mutable since Begin and Reset are
     * const, and what they release is bookkeeping rather than state a caller sees.
     */
    mutable Opal::DynamicArray<VkFramebuffer> m_framebuffers;

    /** The Vulkan structures one CmdDecodeVideo was recorded with, at addresses that stay put. */
    struct VideoDecodeRecord
    {
        VkVideoDecodeInfoKHR decode_info{};
        Opal::DynamicArray<u32> slice_offsets;
        VkVideoReferenceSlotInfoKHR setup_slot{};
        VkVideoPictureResourceInfoKHR setup_picture{};
        Opal::DynamicArray<VkVideoReferenceSlotInfoKHR> reference_slots;
        Opal::DynamicArray<VkVideoPictureResourceInfoKHR> reference_pictures;
        // H.264
        VkVideoDecodeH264PictureInfoKHR h264_info{};
        StdVideoDecodeH264PictureInfo h264_picture{};
        VkVideoDecodeH264DpbSlotInfoKHR setup_h264{};
        StdVideoDecodeH264ReferenceInfo setup_h264_reference{};
        Opal::DynamicArray<VkVideoDecodeH264DpbSlotInfoKHR> reference_h264;
        Opal::DynamicArray<StdVideoDecodeH264ReferenceInfo> reference_h264_infos;
        // H.265
        VkVideoDecodeH265PictureInfoKHR h265_info{};
        StdVideoDecodeH265PictureInfo h265_picture{};
        VkVideoDecodeH265DpbSlotInfoKHR setup_h265{};
        StdVideoDecodeH265ReferenceInfo setup_h265_reference{};
        Opal::DynamicArray<VkVideoDecodeH265DpbSlotInfoKHR> reference_h265;
        Opal::DynamicArray<StdVideoDecodeH265ReferenceInfo> reference_h265_infos;
        // AV1, with every structure its picture information points at
        VkVideoDecodeAV1PictureInfoKHR av1_info{};
        StdVideoDecodeAV1PictureInfo av1_picture{};
        StdVideoAV1TileInfo av1_tile_info{};
        Opal::DynamicArray<u16> av1_mi_col_starts;
        Opal::DynamicArray<u16> av1_mi_row_starts;
        Opal::DynamicArray<u16> av1_width_in_sbs_minus_1;
        Opal::DynamicArray<u16> av1_height_in_sbs_minus_1;
        StdVideoAV1Quantization av1_quantization{};
        StdVideoAV1Segmentation av1_segmentation{};
        StdVideoAV1LoopFilter av1_loop_filter{};
        StdVideoAV1CDEF av1_cdef{};
        StdVideoAV1LoopRestoration av1_loop_restoration{};
        StdVideoAV1GlobalMotion av1_global_motion{};
        StdVideoAV1FilmGrain av1_film_grain{};
        Opal::DynamicArray<u32> av1_tile_offsets;
        Opal::DynamicArray<u32> av1_tile_sizes;
        VkVideoDecodeAV1DpbSlotInfoKHR setup_av1{};
        StdVideoDecodeAV1ReferenceInfo setup_av1_reference{};
        Opal::DynamicArray<VkVideoDecodeAV1DpbSlotInfoKHR> reference_av1;
        Opal::DynamicArray<StdVideoDecodeAV1ReferenceInfo> reference_av1_infos;
    };
    /**
     * What each CmdDecodeVideo of this recording handed to Vulkan, kept like the framebuffers until the buffer is recorded
     * again, reset or freed: the NVIDIA driver reads it again when the buffer is submitted. Mutable for the same reason.
     */
    mutable Opal::DynamicArray<Opal::ScopePtr<VideoDecodeRecord>> m_video_decodes;
};

}  // namespace Rndr::Forge

OPAL_END_EXPORTED_TYPES