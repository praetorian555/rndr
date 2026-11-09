#pragma once

#include "rndr/error-codes.hpp"

/**
 * Give up on the enclosing call when a check or a step reported something. For a function that returns
 * Rndr::ErrorCode.
 */
#define RNDR_CANVAS_CHECK(expr)                      \
    do                                               \
    {                                                \
        const Rndr::ErrorCode error_code_ = (expr);  \
        if (error_code_ != Rndr::ErrorCode::Success) \
        {                                            \
            return error_code_;                      \
        }                                            \
    } while (0)

/** The same, for a function returning the Opal::Expected named by @p ResultType. */
#define RNDR_CANVAS_CHECK_EXPECTED(expr, ResultType) \
    do                                               \
    {                                                \
        const Rndr::ErrorCode error_code_ = (expr);  \
        if (error_code_ != Rndr::ErrorCode::Success) \
        {                                            \
            return ResultType(error_code_);          \
        }                                            \
    } while (0)
