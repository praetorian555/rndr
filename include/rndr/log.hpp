#pragma once

#include "opal/container/expected.h"
#include "opal/error-codes.h"
#include "opal/logging.h"

#include "rndr/export.h"

namespace Rndr
{

/**
 * The global Opal logger, with the "Rndr" category registered at Verbose on first use unless something registered it
 * first. A program that sets its own level registers the category before it calls into rndr. Not synchronized, like
 * Opal::Logger itself: the first call must not race another.
 */
RNDR_LOG_API Opal::Logger& GetLogger();

namespace Impl
{
inline bool IsFailure(Opal::ErrorCode error)
{
    return error != Opal::ErrorCode::Success;
}

template <typename T>
bool IsFailure(const Opal::Expected<T, Opal::ErrorCode>& result)
{
    return !result.HasValue();
}
}  // namespace Impl

}  // namespace Rndr

// The format string travels inside __VA_ARGS__ rather than as a named parameter, so there is always at
// least one argument and no trailing comma for the GNU `, ##__VA_ARGS__` extension to swallow.
#define RNDR_LOG_ERROR(...) Rndr::GetLogger().Error("Rndr", __VA_ARGS__)
#define RNDR_LOG_WARNING(...) Rndr::GetLogger().Warning("Rndr", __VA_ARGS__)
#define RNDR_LOG_DEBUG(...) Rndr::GetLogger().Verbose("Rndr", __VA_ARGS__)
#define RNDR_LOG_INFO(...) Rndr::GetLogger().Info("Rndr", __VA_ARGS__)

/**
 * Runs an Opal call that returns an ErrorCode or an Expected and logs an error when it fails, then carries on. Only for a
 * call site whose own API has no way yet to pass the failure up: a void function, a fluent builder, an OS event callback.
 */
#define RNDR_LOG_IF_FAILED(...)                                                                     \
    do                                                                                              \
    {                                                                                               \
        if (Rndr::Impl::IsFailure(__VA_ARGS__))                                                     \
        {                                                                                           \
            RNDR_LOG_ERROR("{}({}): {} failed", __FILE__, __LINE__, #__VA_ARGS__);                  \
        }                                                                                           \
    } while (false)
