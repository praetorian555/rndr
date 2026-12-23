#pragma once

#include "volk.h"

#include "rndr/definitions.hpp"
#include "rndr/types.hpp"

#if RNDR_WINDOWS
#include "rndr/platform/windows-header.hpp"
#endif

namespace Rndr::Forge
{

/** The time domain Opal::GetSeconds reads. */
#if RNDR_WINDOWS
inline constexpr VkTimeDomainKHR k_host_time_domain = VK_TIME_DOMAIN_QUERY_PERFORMANCE_COUNTER_KHR;
#else
inline constexpr VkTimeDomainKHR k_host_time_domain = VK_TIME_DOMAIN_CLOCK_MONOTONIC_KHR;
#endif

/** What one unit of a time domain is in seconds, for a domain Opal::GetSeconds reads; 0 for any other. */
inline f64 GetSecondsPerTick(VkTimeDomainKHR time_domain)
{
#if RNDR_WINDOWS
    if (time_domain == VK_TIME_DOMAIN_QUERY_PERFORMANCE_COUNTER_KHR)
    {
        LARGE_INTEGER frequency{};
        QueryPerformanceFrequency(&frequency);
        return frequency.QuadPart > 0 ? 1.0 / static_cast<f64>(frequency.QuadPart) : 0.0;
    }
#else
    if (time_domain == VK_TIME_DOMAIN_CLOCK_MONOTONIC_KHR)
    {
        return 1e-9;
    }
#endif
    return 0.0;
}

}  // namespace Rndr::Forge
