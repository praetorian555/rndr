#pragma once

#include "volk.h"

#include "opal/container/dynamic-array.h"
#include "opal/container/expected.h"
#include "opal/container/ref.h"
#include "opal/container/string.h"

#include "rndr/error-codes.hpp"
#include "rndr/export.h"
#include "rndr/forge/command-buffer.hpp"
#include "rndr/forge/forward.hpp"
#include "rndr/forge/swap-chain.hpp"
#include "rndr/forge/synchronization.hpp"
#include "rndr/forge/types.hpp"
#include "rndr/math.hpp"
#include "rndr/types.hpp"

OPAL_START_EXPORTED_TYPES

namespace Rndr::Forge
{

struct FrameContextDesc
{
    /**
     * How many frames the host may run ahead of the device. Two lets the host record the next frame while the
     * device works on this one; one makes every frame wait for the previous, which is only worth it while
     * debugging.
     */
    i32 frames_in_flight = 2;
};

/**
 * The frame loop of a windowed application: the frames in flight, the command buffer of each, the semaphores
 * on both sides of the swap chain, the timeline that counts the frames off, and the order they have to
 * happen in.
 *
 * BeginFrame waits for the slot this frame will reuse, acquires a texture, and hands back a command buffer
 * that is already recording. EndFrame closes it, submits it against the right semaphores, and presents.
 * Between them the caller records whatever it likes.
 *
 *     while (!window->IsClosed())
 *     {
 *         if (frame_context.BeginFrame() != SwapChainStatus::Success)
 *         {
 *             continue;  // the swap chain was rebuilt, or no texture came free in time; nothing was recorded
 *         }
 *         CommandBuffer& command_buffer = frame_context.GetCommandBuffer();
 *         ...
 *         frame_context.EndFrame();
 *     }
 *
 * A resized or minimized window is not an error here either: BeginFrame and EndFrame return
 * SwapChainStatus::OutOfDate and have already rebuilt what went stale, so the caller skips the frame and
 * carries on. Nothing was submitted for a skipped frame, so the counter does not advance.
 */
class RNDR_API FrameContext
{
public:
    FrameContext() = default;

    ~FrameContext();

    /**
     * @param device Device everything is created from.
     * @param swap_chain Swap chain to render into. Acquired from and presented to, so it is held by reference.
     * @param graphics_queue Queue the frame's command buffer is submitted to.
     * @param present_queue Queue the texture is presented on. The same object as the graphics queue on most devices.
     * @param desc How many frames are in flight.
     * @return The frame context, ErrorCode::InvalidArgument for fewer than one frame in flight, or whatever
     *         the failing creation of a slot reported.
     */
    [[nodiscard]] static Opal::Expected<FrameContext, ErrorCode> Create(const Device& device, SwapChain& swap_chain,
                                                                        DeviceQueue& graphics_queue, DeviceQueue& present_queue,
                                                                        const FrameContextDesc& desc = {});

    FrameContext(const FrameContext&) = delete;
    FrameContext& operator=(const FrameContext&) = delete;
    FrameContext(FrameContext&& other) noexcept;
    FrameContext& operator=(FrameContext&& other) noexcept;

    /** Releases the semaphores and command buffers. Waits for the device first, since they may be in use. */
    void Destroy();

    /** Whichever paces the frames is there: the timeline, or the fences on a device without timelines. */
    [[nodiscard]] bool IsValid() const { return m_frame_timeline.IsValid() || !m_frame_fences.IsEmpty(); }
    [[nodiscard]] const FrameContextDesc& GetDesc() const { return m_desc; }

    /**
     * Wait for the slot this frame reuses, acquire a texture, and begin its command buffer.
     * @return Success when the frame can be recorded, OutOfDate when the swap chain was rebuilt and this frame
     *         has to be skipped - nothing was recorded and nothing has to be undone - NotReady when no texture
     *         came free within SwapChainDesc::acquire_timeout, skipped the same way, or the code the wait, the
     *         acquire or the command buffer reported.
     */
    Opal::Expected<SwapChainStatus, ErrorCode> BeginFrame();

    /**
     * End the command buffer, submit it, and present the texture it rendered into. The transition to Present
     * is made from whatever layout the frame left the swap chain texture in, which the texture itself tracks.
     * @return OutOfDate when the swap chain stopped matching the surface, in which case it has been rebuilt,
     *         or the code the recording, the submit or the present reported. ErrorCode::InvalidArgument when
     *         there is no frame being recorded.
     */
    Opal::Expected<SwapChainStatus, ErrorCode> EndFrame();

    /**
     * The command buffer of the frame in flight.
     * @return The command buffer, or ErrorCode::InvalidArgument outside a frame.
     */
    [[nodiscard]] Opal::Expected<CommandBuffer&, ErrorCode> GetCommandBuffer();

    /** Which of the frames in flight this is, for indexing anything the caller keeps one of per frame. */
    [[nodiscard]] u32 GetFrameIndex() const { return static_cast<u32>(m_frames_submitted % static_cast<u64>(m_desc.frames_in_flight)); }

    /**
     * Which swap chain texture this frame acquired. Only meaningful between BeginFrame and EndFrame; the swap
     * chain is what remembers it, and answers k_invalid_texture_index outside a frame.
     */
    [[nodiscard]] u32 GetTextureIndex() const { return m_swap_chain->GetCurrentTextureIndex(); }

    /**
     * The swap chain texture this frame renders into.
     * @return The texture, or ErrorCode::InvalidArgument outside a frame.
     */
    [[nodiscard]] Opal::Expected<const Texture&, ErrorCode> GetColorTexture() const;
    /** The same texture, mutable, since a barrier on it moves the layout it tracks. */
    [[nodiscard]] Opal::Expected<Texture&, ErrorCode> GetColorTexture();

    /**
     * The size to render at, which is the size of the swap chain rather than of the window - the window can be
     * a frame ahead of it.
     */
    [[nodiscard]] Vector2i GetRenderSize() const;

private:
    /** Names everything a frame context owns, which is the only reason anything outside needs to see them. */
    friend RNDR_API void SetDebugName(const Device& device, const FrameContext& frame_context, Opal::StringViewUtf8 name);

    /** One semaphore per swap chain texture, rebuilt whenever the swap chain is. */
    ErrorCode MatchRenderSemaphoresToSwapChain();

    FrameContextDesc m_desc;
    Opal::Ref<const Device> m_device;
    Opal::Ref<SwapChain> m_swap_chain;
    Opal::Ref<DeviceQueue> m_graphics_queue;
    Opal::Ref<DeviceQueue> m_present_queue;

    /**
     * One counter for the whole loop rather than a fence per slot: frame k signals k + 1 + frames_in_flight
     * and waits for k + 1, which is what the frame whose slot it is about to reuse signalled. It starts at
     * frames_in_flight, so the first frames in flight wait for a value that has already been reached.
     */
    Semaphore m_frame_timeline;
    /**
     * One per frame in flight, created signalled, on a device without timeline semaphores - where they stand in for
     * the timeline, the way frame loops did before there were timelines. Empty on every other device.
     */
    Opal::DynamicArray<Fence> m_frame_fences;

    /** Per frame in flight. */
    Opal::DynamicArray<Semaphore> m_texture_ready_semaphores;
    Opal::DynamicArray<CommandBuffer> m_command_buffers;

    /**
     * Per swap chain texture rather than per frame: the semaphore a present waits on has to belong to the
     * texture being presented, not to the frame that drew it.
     */
    Opal::DynamicArray<Semaphore> m_render_finished_semaphores;

    /** Frames submitted since the context was built. The slot is this modulo the frames in flight. */
    u64 m_frames_submitted = 0;
    bool m_is_frame_recording = false;
};

}  // namespace Rndr::Forge

OPAL_END_EXPORTED_TYPES
