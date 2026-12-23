#include "rndr/forge/gpu-profiler.hpp"

#include <cstddef>
#include <cstring>
#include <utility>

#include "opal/profile.h"

#include "rndr/definitions.hpp"
#include "rndr/forge/command-buffer.hpp"
#include "rndr/forge/debug.hpp"
#include "rndr/forge/physical-device.hpp"
#include "rndr/forge/types.hpp"
#include "rndr/forge/vulkan-result.hpp"
#include "rndr/log.hpp"

#include "host-clock.hpp"

namespace
{

using namespace Rndr;

constexpr f64 k_nanoseconds_per_millisecond = 1'000'000.0;
constexpr u32 k_queries_per_scope = 2;

u64 CountTicksBetween(u64 start_ticks, u64 end_ticks, u64 valid_bits_mask)
{
    const u64 ticks = (end_ticks - start_ticks) & valid_bits_mask;
    return ticks > valid_bits_mask / 2 ? 0 : ticks;
}

#if defined(OPAL_PROFILER_TRACY)

static_assert(sizeof(Forge::GpuProfileLocation) == sizeof(tracy::SourceLocationData));
static_assert(offsetof(Forge::GpuProfileLocation, name) == offsetof(tracy::SourceLocationData, name));
static_assert(offsetof(Forge::GpuProfileLocation, function) == offsetof(tracy::SourceLocationData, function));
static_assert(offsetof(Forge::GpuProfileLocation, file) == offsetof(tracy::SourceLocationData, file));
static_assert(offsetof(Forge::GpuProfileLocation, line) == offsetof(tracy::SourceLocationData, line));
static_assert(offsetof(Forge::GpuProfileLocation, color) == offsetof(tracy::SourceLocationData, color));

constexpr u8 k_last_context_id = 255;

struct ClockReading
{
    u64 device_ticks = 0;
    i64 host_nanoseconds = 0;
    i64 cpu_time = 0;
};

u64 GetCaptureId()
{
    return tracy::GetProfiler().IsConnected() ? tracy::GetProfiler().ConnectionId() : 0;
}

i64 GetCpuTime()
{
    return tracy::Profiler::GetTime();
}

u32 GetCpuThreadId()
{
    return tracy::GetThreadHandle();
}

bool CanReadClocks(const Forge::Device& device)
{
    if (!device.GetEnabledFeatures().calibrated_timestamps)
    {
        return false;
    }
    const auto get_time_domains = device.IsExtensionEnabled(VK_KHR_CALIBRATED_TIMESTAMPS_EXTENSION_NAME)
                                      ? vkGetPhysicalDeviceCalibrateableTimeDomainsKHR
                                      : vkGetPhysicalDeviceCalibrateableTimeDomainsEXT;
    VkTimeDomainKHR domains[16] = {};
    u32 domain_count = 16;
    const VkResult result = get_time_domains(device.GetPhysicalDevice().GetNativePhysicalDevice(), &domain_count, domains);
    if (result != VK_SUCCESS && result != VK_INCOMPLETE)
    {
        return false;
    }
    bool has_device_domain = false;
    bool has_host_domain = false;
    for (u32 i = 0; i < domain_count; ++i)
    {
        has_device_domain = has_device_domain || domains[i] == VK_TIME_DOMAIN_DEVICE_KHR;
        has_host_domain = has_host_domain || domains[i] == Forge::k_host_time_domain;
    }
    return has_device_domain && has_host_domain;
}

bool ReadClocks(const Forge::Device& device, ClockReading& out_reading)
{
    const VkCalibratedTimestampInfoKHR infos[2] = {
        {.sType = VK_STRUCTURE_TYPE_CALIBRATED_TIMESTAMP_INFO_KHR, .timeDomain = VK_TIME_DOMAIN_DEVICE_KHR},
        {.sType = VK_STRUCTURE_TYPE_CALIBRATED_TIMESTAMP_INFO_KHR, .timeDomain = Forge::k_host_time_domain}};
    const auto get_timestamps = device.IsExtensionEnabled(VK_KHR_CALIBRATED_TIMESTAMPS_EXTENSION_NAME) ? vkGetCalibratedTimestampsKHR
                                                                                                       : vkGetCalibratedTimestampsEXT;
    uint64_t timestamps[2] = {};
    uint64_t max_deviation = 0;
    const i64 time_before = GetCpuTime();
    if (get_timestamps(device.GetNativeDevice(), 2, infos, timestamps, &max_deviation) != VK_SUCCESS)
    {
        return false;
    }
    const i64 time_after = GetCpuTime();
    out_reading.device_ticks = timestamps[0];
    out_reading.host_nanoseconds =
        static_cast<i64>(static_cast<f64>(timestamps[1]) * Forge::GetSecondsPerTick(Forge::k_host_time_domain) * 1e9);
    out_reading.cpu_time = time_before + (time_after - time_before) / 2;
    return true;
}

template <typename Fill>
void SendToCapture(tracy::QueueType type, Fill&& fill)
{
    tracy::QueueItem* item = tracy::Profiler::QueueSerial();
    tracy::MemWrite(&item->hdr.type, type);
    fill(*item);
    tracy::Profiler::QueueSerialFinish();
}

template <typename Fill>
void SendToEveryCapture(tracy::QueueType type, Fill&& fill)
{
    SendToCapture(type,
                  [&fill](tracy::QueueItem& item)
                  {
                      fill(item);
                      tracy::GetProfiler().DeferItem(item);
                  });
}

#else

u64 GetCaptureId()
{
    return 0;
}

i64 GetCpuTime()
{
    return 0;
}

u32 GetCpuThreadId()
{
    return 0;
}

#endif

}  // namespace

Opal::Expected<Rndr::Forge::GpuProfiler, Rndr::ErrorCode> Rndr::Forge::GpuProfiler::Create(const Device& device,
                                                                                           const GpuProfilerDesc& desc)
{
    using Result = Opal::Expected<GpuProfiler, ErrorCode>;

    if (desc.frames_in_flight == 0 || desc.max_scopes_per_frame == 0 ||
        desc.max_scopes_per_frame > GpuProfilerDesc::k_most_scopes_per_frame)
    {
        RNDR_LOG_ERROR(
            "Forge: a GPU profiler of {} frames in flight and {} scopes per frame; it takes at least one frame and 1 to {} scopes",
            desc.frames_in_flight, desc.max_scopes_per_frame, GpuProfilerDesc::k_most_scopes_per_frame);
        return Result(ErrorCode::InvalidArgument);
    }
    const u32 query_count = desc.max_scopes_per_frame * k_queries_per_scope;

    GpuProfiler profiler;
    profiler.m_device = &device;
    profiler.m_last_frame.queue_family = desc.queue_family;
    OPAL_TRY(profiler.m_last_frame.scopes.Reserve(desc.max_scopes_per_frame));
    OPAL_TRY(profiler.m_frame_ticks.Resize(query_count));
    OPAL_TRY(profiler.m_frames.Reserve(desc.frames_in_flight));
    for (u32 i = 0; i < desc.frames_in_flight; ++i)
    {
        Frame frame;
        OPAL_TRY_LET(frame.query_pool, TimestampQueryPool::Create(device, {.query_count = query_count, .queue_family = desc.queue_family}));
        SetDebugName(device, frame.query_pool, desc.name);
        OPAL_TRY(frame.scopes.Reserve(desc.max_scopes_per_frame));
        OPAL_TRY(profiler.m_frames.PushBack(std::move(frame)));
    }
    profiler.OpenCaptureTimeline(desc.name);
    return Result(std::move(profiler));
}

Rndr::Forge::GpuProfiler::GpuProfiler(GpuProfiler&& other) noexcept
{
    *this = std::move(other);
}

Rndr::Forge::GpuProfiler& Rndr::Forge::GpuProfiler::operator=(GpuProfiler&& other) noexcept
{
    if (this != &other)
    {
        m_device = std::move(other.m_device);
        m_frames = std::move(other.m_frames);
        m_frame_ticks = std::move(other.m_frame_ticks);
        m_last_frame = std::exchange(other.m_last_frame, GpuFrameTimings());
        m_capture = std::exchange(other.m_capture, CaptureTimeline());
        m_recording_command_buffer = std::exchange(other.m_recording_command_buffer, VK_NULL_HANDLE);
        m_recording_frame_index = other.m_recording_frame_index;
        m_open_scope_index = std::exchange(other.m_open_scope_index, k_no_scope);
    }
    return *this;
}

void Rndr::Forge::GpuProfiler::Destroy()
{
    *this = GpuProfiler();
}

Rndr::ErrorCode Rndr::Forge::GpuProfiler::BeginFrame(CommandBuffer& command_buffer, u32 frame_index, u64 frame_number)
{
    if (!IsValid() || !command_buffer.IsValid())
    {
        return ErrorCode::InvalidArgument;
    }
    if (frame_index >= m_frames.GetSize())
    {
        RNDR_LOG_ERROR("Forge: frame index {} of a GPU profiler with {} frames in flight", frame_index, m_frames.GetSize());
        return ErrorCode::OutOfBounds;
    }

    Frame& frame = *m_frames[frame_index];
    m_recording_command_buffer = VK_NULL_HANDLE;
    RNDR_FORGE_CHECK(CollectFrame(frame));
    RNDR_FORGE_CHECK(command_buffer.CmdResetQueryPool(frame.query_pool));

    frame.scopes.Clear();
    frame.frame_number = frame_number;
    frame.capture_id = GetCaptureId();
    frame.dropped_scope_count = 0;
    m_recording_command_buffer = command_buffer.GetNativeCommandBuffer();
    m_recording_frame_index = frame_index;
    m_open_scope_index = k_no_scope;
    command_buffer.m_gpu_profiler = this;
    return ErrorCode::Success;
}

Rndr::ErrorCode Rndr::Forge::GpuProfiler::EndFrame(CommandBuffer& command_buffer)
{
    if (!command_buffer.IsValid() || command_buffer.GetNativeCommandBuffer() != m_recording_command_buffer)
    {
        return ErrorCode::InvalidArgument;
    }
    while (m_open_scope_index != k_no_scope)
    {
        EndScope(command_buffer, m_open_scope_index);
    }
    m_frames[m_recording_frame_index]->is_recorded = true;
    m_recording_command_buffer = VK_NULL_HANDLE;
    command_buffer.m_gpu_profiler = nullptr;
    return ErrorCode::Success;
}

Rndr::u32 Rndr::Forge::GpuProfiler::BeginScope(CommandBuffer& command_buffer, const GpuProfileLocation& location)
{
    if (command_buffer.GetNativeCommandBuffer() != m_recording_command_buffer)
    {
        return k_no_scope;
    }
    Frame& frame = *m_frames[m_recording_frame_index];
    const u32 scope_index = static_cast<u32>(frame.scopes.GetSize());
    const u32 query_index = scope_index * k_queries_per_scope;
    if (query_index >= frame.query_pool.GetQueryCount())
    {
        ++frame.dropped_scope_count;
        return k_no_scope;
    }
    const Scope scope{
        .location = &location, .parent_index = m_open_scope_index, .thread_id = GetCpuThreadId(), .begin_cpu_time = GetCpuTime()};
    if (command_buffer.CmdWriteTimestamp(frame.query_pool, query_index, PipelineStageBits::PipelineStart) != ErrorCode::Success ||
        frame.scopes.PushBack(scope) != Opal::ErrorCode::Success)
    {
        ++frame.dropped_scope_count;
        return k_no_scope;
    }
    m_open_scope_index = scope_index;
    return scope_index;
}

void Rndr::Forge::GpuProfiler::EndScope(CommandBuffer& command_buffer, u32 scope_index)
{
    if (scope_index == k_no_scope || command_buffer.GetNativeCommandBuffer() != m_recording_command_buffer)
    {
        return;
    }
    Frame& frame = *m_frames[m_recording_frame_index];
    Scope& scope = *frame.scopes[scope_index];
    (void)command_buffer.CmdWriteTimestamp(frame.query_pool, scope_index * k_queries_per_scope + 1, PipelineStageBits::PipelineEnd);
    scope.end_cpu_time = GetCpuTime();
    m_open_scope_index = scope.parent_index;
}

Rndr::ErrorCode Rndr::Forge::GpuProfiler::CollectFrame(Frame& frame)
{
    if (!frame.is_recorded)
    {
        return ErrorCode::Success;
    }
    frame.is_recorded = false;

    const Opal::ArrayView<u64> ticks(m_frame_ticks.GetData(), frame.scopes.GetSize() * k_queries_per_scope);
    if (!frame.scopes.IsEmpty())
    {
        const Opal::Expected<bool, ErrorCode> is_ready = frame.query_pool.TryGetResults(ticks);
        if (!is_ready.HasValue())
        {
            return is_ready.GetError();
        }
        if (!is_ready.GetValue())
        {
            return ErrorCode::Success;
        }
    }

    const u64 valid_bits_mask = frame.query_pool.GetValidBitsMask();
    const f64 milliseconds_per_tick = static_cast<f64>(frame.query_pool.GetTimestampPeriod()) / k_nanoseconds_per_millisecond;
    m_last_frame.is_available = true;
    m_last_frame.frame_number = frame.frame_number;
    m_last_frame.dropped_scope_count = frame.dropped_scope_count;
    m_last_frame.scopes.Clear();
    for (u64 i = 0; i < frame.scopes.GetSize(); ++i)
    {
        const Scope& scope = *frame.scopes[i];
        const u64 start_ticks = *ticks[i * k_queries_per_scope];
        const u64 end_ticks = *ticks[i * k_queries_per_scope + 1];
        const GpuScopeTiming timing{
            .name = scope.location->name,
            .parent_index = scope.parent_index,
            .start_milliseconds = static_cast<f64>(CountTicksBetween(*ticks[0], start_ticks, valid_bits_mask)) * milliseconds_per_tick,
            .duration_milliseconds = static_cast<f64>(CountTicksBetween(start_ticks, end_ticks, valid_bits_mask)) * milliseconds_per_tick};
        OPAL_TRY(m_last_frame.scopes.PushBack(timing));
    }
    SendFrameToCapture(frame, ticks);
    return ErrorCode::Success;
}

#if defined(OPAL_PROFILER_TRACY)

void Rndr::Forge::GpuProfiler::OpenCaptureTimeline(Opal::StringViewUtf8 name)
{
    ClockReading clocks;
    if (!CanReadClocks(*m_device) || !ReadClocks(*m_device, clocks))
    {
        RNDR_LOG_WARNING("Forge: GPU scopes are not sent to Tracy, since this device's clock cannot be read against the host's");
        return;
    }
    if (tracy::GetGpuCtxCounter().load(std::memory_order_relaxed) == k_last_context_id)
    {
        RNDR_LOG_WARNING("Forge: GPU scopes are not sent to Tracy, which takes at most {} GPU profilers in one run", k_last_context_id);
        return;
    }

    const TimestampQueryPool& query_pool = m_frames[0]->query_pool;
    m_capture.is_open = true;
    m_capture.context_id = tracy::GetGpuCtxCounter().fetch_add(1, std::memory_order_relaxed);
    m_capture.device_ticks = clocks.device_ticks & query_pool.GetValidBitsMask();
    m_capture.ticks = m_capture.device_ticks;
    m_capture.first_ticks = m_capture.device_ticks;
    m_capture.host_nanoseconds = clocks.host_nanoseconds;

    SendToEveryCapture(tracy::QueueType::GpuNewContext,
                       [&](tracy::QueueItem& item)
                       {
                           tracy::MemWrite(&item.gpuNewContext.cpuTime, clocks.cpu_time);
                           tracy::MemWrite(&item.gpuNewContext.gpuTime, static_cast<int64_t>(m_capture.ticks));
                           tracy::MemWrite(&item.gpuNewContext.thread, uint32_t{0});
                           tracy::MemWrite(&item.gpuNewContext.period, query_pool.GetTimestampPeriod());
                           tracy::MemWrite(&item.gpuNewContext.context, m_capture.context_id);
                           tracy::MemWrite(&item.gpuNewContext.flags, tracy::GpuContextCalibration);
                           tracy::MemWrite(&item.gpuNewContext.type, tracy::GpuContextType::Vulkan);
                       });

    const auto name_size = static_cast<uint16_t>(name.GetSize());
    auto* name_copy = static_cast<char*>(tracy::tracy_malloc(name_size));
    memcpy(name_copy, name.GetData(), name_size);
    SendToEveryCapture(tracy::QueueType::GpuContextName,
                       [&](tracy::QueueItem& item)
                       {
                           tracy::MemWrite(&item.gpuContextNameFat.context, m_capture.context_id);
                           tracy::MemWrite(&item.gpuContextNameFat.ptr, reinterpret_cast<uint64_t>(name_copy));
                           tracy::MemWrite(&item.gpuContextNameFat.size, name_size);
                       });
}

void Rndr::Forge::GpuProfiler::SendFrameToCapture(const Frame& frame, Opal::ArrayView<const u64> frame_ticks)
{
    ClockReading clocks;
    if (!m_capture.is_open || frame.scopes.IsEmpty() || frame.capture_id == 0 || frame.capture_id != GetCaptureId() ||
        !ReadClocks(*m_device, clocks))
    {
        return;
    }

    const u64 valid_bits_mask = frame.query_pool.GetValidBitsMask();
    const u64 device_ticks = clocks.device_ticks & valid_bits_mask;
    const u64 ticks = m_capture.ticks + ((device_ticks - m_capture.device_ticks) & valid_bits_mask);
    const bool is_first_in_capture = m_capture.capture_id != frame.capture_id;
    const i64 cpu_nanoseconds =
        is_first_in_capture
            ? static_cast<i64>(static_cast<f64>(ticks - m_capture.first_ticks) * static_cast<f64>(frame.query_pool.GetTimestampPeriod()))
            : clocks.host_nanoseconds - m_capture.host_nanoseconds;
    if (ticks > m_capture.ticks && cpu_nanoseconds > 0)
    {
        SendToCapture(tracy::QueueType::GpuCalibration,
                      [&](tracy::QueueItem& item)
                      {
                          tracy::MemWrite(&item.gpuCalibration.gpuTime, static_cast<int64_t>(ticks));
                          tracy::MemWrite(&item.gpuCalibration.cpuTime, clocks.cpu_time);
                          tracy::MemWrite(&item.gpuCalibration.cpuDelta, cpu_nanoseconds);
                          tracy::MemWrite(&item.gpuCalibration.context, m_capture.context_id);
                      });
        m_capture.capture_id = frame.capture_id;
        m_capture.device_ticks = device_ticks;
        m_capture.ticks = ticks;
        m_capture.host_nanoseconds = clocks.host_nanoseconds;
    }

    const u16 first_query_id = m_capture.next_query_id;
    m_capture.next_query_id = static_cast<u16>(first_query_id + frame_ticks.GetSize());
    const auto get_query_id = [first_query_id](u64 query_index) { return static_cast<uint16_t>(first_query_id + query_index); };

    u32 open_scope_index = k_no_scope;
    const auto close_scopes_inside = [&](u32 parent_index)
    {
        while (open_scope_index != parent_index)
        {
            const Scope& scope = *frame.scopes[open_scope_index];
            SendToCapture(tracy::QueueType::GpuZoneEndSerial,
                          [&](tracy::QueueItem& item)
                          {
                              tracy::MemWrite(&item.gpuZoneEnd.cpuTime, scope.end_cpu_time);
                              tracy::MemWrite(&item.gpuZoneEnd.thread, scope.thread_id);
                              tracy::MemWrite(&item.gpuZoneEnd.queryId, get_query_id(open_scope_index * k_queries_per_scope + 1));
                              tracy::MemWrite(&item.gpuZoneEnd.context, m_capture.context_id);
                          });
            open_scope_index = scope.parent_index;
        }
    };
    for (u32 i = 0; i < frame.scopes.GetSize(); ++i)
    {
        const Scope& scope = *frame.scopes[i];
        close_scopes_inside(scope.parent_index);
        SendToCapture(tracy::QueueType::GpuZoneBeginSerial,
                      [&](tracy::QueueItem& item)
                      {
                          tracy::MemWrite(&item.gpuZoneBegin.cpuTime, scope.begin_cpu_time);
                          tracy::MemWrite(&item.gpuZoneBegin.thread, scope.thread_id);
                          tracy::MemWrite(&item.gpuZoneBegin.queryId, get_query_id(i * k_queries_per_scope));
                          tracy::MemWrite(&item.gpuZoneBegin.context, m_capture.context_id);
                          tracy::MemWrite(&item.gpuZoneBegin.srcloc, reinterpret_cast<uint64_t>(scope.location));
                      });
        open_scope_index = i;
    }
    close_scopes_inside(k_no_scope);

    for (u64 i = 0; i < frame_ticks.GetSize(); ++i)
    {
        const u64 query_ticks = ticks - ((device_ticks - *frame_ticks[i]) & valid_bits_mask);
        SendToCapture(tracy::QueueType::GpuTime,
                      [&](tracy::QueueItem& item)
                      {
                          tracy::MemWrite(&item.gpuTime.gpuTime, static_cast<int64_t>(query_ticks));
                          tracy::MemWrite(&item.gpuTime.queryId, get_query_id(i));
                          tracy::MemWrite(&item.gpuTime.context, m_capture.context_id);
                      });
    }
}

#else

void Rndr::Forge::GpuProfiler::OpenCaptureTimeline(Opal::StringViewUtf8) {}

void Rndr::Forge::GpuProfiler::SendFrameToCapture(const Frame&, Opal::ArrayView<const u64>) {}

#endif

Rndr::Forge::ScopedGpuProfile::ScopedGpuProfile(CommandBuffer& command_buffer, const GpuProfileLocation& location)
    : m_label(command_buffer, location.name), m_command_buffer(command_buffer)
{
    if (command_buffer.m_gpu_profiler != nullptr)
    {
        m_scope_index = command_buffer.m_gpu_profiler->BeginScope(command_buffer, location);
    }
}

Rndr::Forge::ScopedGpuProfile::~ScopedGpuProfile()
{
    if (m_command_buffer->m_gpu_profiler != nullptr)
    {
        m_command_buffer->m_gpu_profiler->EndScope(*m_command_buffer, m_scope_index);
    }
}
