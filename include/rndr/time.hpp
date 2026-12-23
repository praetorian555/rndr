#pragma once

#include "rndr/export.h"
#include "rndr/types.hpp"

namespace Rndr
{

using Timestamp = i64;

/**
 * @brief Get the current timestamp in microseconds.
 * @return The current timestamp in microseconds.
 */
RNDR_API Timestamp GetTimestamp();

/**
 * @brief Get the duration between two timestamps in seconds.
 * @param start The start timestamp.
 * @param end The end timestamp.
 * @return The duration between the two timestamps in seconds.
 */
RNDR_API f64 GetDuration(Timestamp start, Timestamp end);

/**
 * @brief Get the current time in seconds.
 * @return The current time in seconds.
 */
RNDR_API f64 GetSystemTime();

}  // namespace Rndr
