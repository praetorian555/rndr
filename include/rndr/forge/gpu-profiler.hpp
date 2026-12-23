#pragma once

#include "opal/container/dynamic-array.h"
#include "opal/container/expected.h"
#include "opal/container/ref.h"
#include "opal/container/string.h"

#include "rndr/error-codes.hpp"
#include "rndr/export.h"
#include "rndr/forge/device.hpp"
#include "rndr/forge/forward.hpp"
#include "rndr/forge/query.hpp"
#include "rndr/trace.hpp"
#include "rndr/types.hpp"

OPAL_START_EXPORTED_TYPES

namespace Rndr::Forge
{

struct GpuProfileLocation
{
    const char* name = nullptr;
    const char* function = nullptr;
    const char* file = nullptr;
    u32 line = 0;
    u32 color = 0;
};

struct GpuProfilerDesc
{
    static constexpr u32 k_most_scopes_per_frame = 32768;

    u32 frames_in_flight = 2;
    u32 max_scopes_per_frame = 64;
    QueueFamily queue_family = QueueFamily::Graphics;
    Opal::StringViewUtf8 name = "GPU";
};

struct GpuScopeTiming
{
    static constexpr u32 k_no_parent = 0xFFFFFFFF;

    const char* name = nullptr;
    u32 parent_index = k_no_parent;
    f64 start_milliseconds = 0.0;
    f64 duration_milliseconds = 0.0;
};

struct GpuFrameTimings
{
    bool is_available = false;
    u64 frame_number = 0;
    QueueFamily queue_family = QueueFamily::Graphics;
    u32 dropped_scope_count = 0;
    Opal::DynamicArray<GpuScopeTiming> scopes;
};

class RNDR_API GpuProfiler
{
public:
    GpuProfiler() = default;

    [[nodiscard]] static Opal::Expected<GpuProfiler, ErrorCode> Create(const Device& device, const GpuProfilerDesc& desc = {});

    GpuProfiler(const GpuProfiler&) = delete;
    GpuProfiler& operator=(const GpuProfiler&) = delete;

    GpuProfiler(GpuProfiler&& other) noexcept;
    GpuProfiler& operator=(GpuProfiler&& other) noexcept;

    void Destroy();

    [[nodiscard]] bool IsValid() const { return !m_frames.IsEmpty(); }

    ErrorCode BeginFrame(CommandBuffer& command_buffer, u32 frame_index, u64 frame_number);
    ErrorCode EndFrame(CommandBuffer& command_buffer);

    [[nodiscard]] const GpuFrameTimings& GetLastFrame() const { return m_last_frame; }

private:
    friend class ScopedGpuProfile;

    static constexpr u32 k_no_scope = 0xFFFFFFFF;

    struct Scope
    {
        const GpuProfileLocation* location = nullptr;
        u32 parent_index = k_no_scope;
        u32 thread_id = 0;
        i64 begin_cpu_time = 0;
        i64 end_cpu_time = 0;
    };

    struct Frame
    {
        TimestampQueryPool query_pool;
        Opal::DynamicArray<Scope> scopes;
        u64 frame_number = 0;
        u64 capture_id = 0;
        u32 dropped_scope_count = 0;
        bool is_recorded = false;
    };

    struct CaptureTimeline
    {
        bool is_open = false;
        u8 context_id = 0;
        u16 next_query_id = 0;
        u64 capture_id = 0;
        u64 first_ticks = 0;
        u64 ticks = 0;
        u64 device_ticks = 0;
        i64 host_nanoseconds = 0;
    };

    u32 BeginScope(CommandBuffer& command_buffer, const GpuProfileLocation& location);
    void EndScope(CommandBuffer& command_buffer, u32 scope_index);

    ErrorCode CollectFrame(Frame& frame);

    void OpenCaptureTimeline(Opal::StringViewUtf8 name);
    void SendFrameToCapture(const Frame& frame, Opal::ArrayView<const u64> frame_ticks);

    Opal::Ref<const Device> m_device;
    Opal::DynamicArray<Frame> m_frames;
    Opal::DynamicArray<u64> m_frame_ticks;
    GpuFrameTimings m_last_frame;
    CaptureTimeline m_capture;
    VkCommandBuffer m_recording_command_buffer = VK_NULL_HANDLE;
    u32 m_recording_frame_index = 0;
    u32 m_open_scope_index = k_no_scope;
};

class RNDR_API ScopedGpuProfile
{
public:
    ScopedGpuProfile(CommandBuffer& command_buffer, const GpuProfileLocation& location);
    ~ScopedGpuProfile();

    ScopedGpuProfile(const ScopedGpuProfile&) = delete;
    ScopedGpuProfile& operator=(const ScopedGpuProfile&) = delete;
    ScopedGpuProfile(ScopedGpuProfile&&) = delete;
    ScopedGpuProfile& operator=(ScopedGpuProfile&&) = delete;

private:
    Trace::ScopedGpuEvent m_label;
    Opal::Ref<CommandBuffer> m_command_buffer;
    u32 m_scope_index = GpuProfiler::k_no_scope;
};

}  // namespace Rndr::Forge

OPAL_END_EXPORTED_TYPES

#define __RNDR_GPU_PROFILE_SCOPE_1(number, command_buffer, name)                                                           \
    static constexpr Rndr::Forge::GpuProfileLocation gpu_profile_location_##number{name, __func__, __FILE__, __LINE__, 0}; \
    const Rndr::Forge::ScopedGpuProfile scoped_gpu_profile_##number(command_buffer, gpu_profile_location_##number)
#define __RNDR_GPU_PROFILE_SCOPE(number, command_buffer, name) __RNDR_GPU_PROFILE_SCOPE_1(number, command_buffer, name)
#define RNDR_GPU_PROFILE_SCOPE(command_buffer, name) __RNDR_GPU_PROFILE_SCOPE(__COUNTER__, command_buffer, name)
