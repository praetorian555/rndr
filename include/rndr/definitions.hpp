#pragma once

#include <cassert>

#include "opal/defines.h"

#if defined(OPAL_PLATFORM_WINDOWS)
#define RNDR_WINDOWS 1
// Android defines __linux__, so Opal reports OPAL_PLATFORM_LINUX there - right for Opal's own sources, and wrong
// for rndr, whose Linux backend is XCB. Checked first for that reason.
#elif defined(__ANDROID__)
#define RNDR_ANDROID 1
#elif defined(OPAL_PLATFORM_LINUX)
#define RNDR_LINUX 1
#elif defined(OPAL_PLATFORM_WEB)
#define RNDR_WEB 1
#endif

#if defined(OPAL_DEBUG)
#define RNDR_DEBUG 1
#endif

#if RNDR_WINDOWS
#define RNDR_OPTIMIZE_OFF __pragma(optimize("", off))
#define RNDR_OPTIMIZE_ON __pragma(optimize("", on))
#define RNDR_ALIGN(Amount) __declspec(align(Amount))
#define RNDR_FORCE_INLINE __forceinline
#define RNDR_DEBUG_BREAK __debugbreak()
#elif RNDR_LINUX || RNDR_ANDROID || RNDR_WEB
#if defined(__clang__)
#define RNDR_OPTIMIZE_OFF _Pragma("clang optimize off")
#define RNDR_OPTIMIZE_ON _Pragma("clang optimize on")
#else
#define RNDR_OPTIMIZE_OFF _Pragma("GCC push_options") _Pragma("GCC optimize(\"O0\")")
#define RNDR_OPTIMIZE_ON _Pragma("GCC pop_options")
#endif
#define RNDR_ALIGN(Amount) alignas(Amount)
#define RNDR_FORCE_INLINE inline __attribute__((always_inline))
#define RNDR_DEBUG_BREAK __builtin_trap()
#else
#error "Platfrom not supported!"
#endif  // RNDR_WINDOWS

#if RNDR_DEBUG
#define RNDR_STATIC_ASSERT(expr, msg) static_assert(expr, msg)
#define RNDR_ASSERT(expr, msg) assert(expr&& msg)
#define RNDR_HALT(...)                       \
    do                                       \
    {                                        \
        RNDR_LOG_ERROR(__VA_ARGS__);         \
        RNDR_DEBUG_BREAK;                    \
    } while (0)
#else
#define RNDR_STATIC_ASSERT(expr, msg)
#define RNDR_ASSERT(expr, msg)
#define RNDR_HALT(...) exit(1)
#endif  // RNDR_DEBUG

#define RNDR_UNUSED(Expr) (void)(Expr)

#include <utility>

#include "rndr/export.h"

#if defined(RNDR_WINDOWS)
// disable warnings on extern before template instantiation
#pragma warning(disable : 4231)

#if rndr_EXPORTS
#define RNDR_EXTERN_TEMPLATE
#else
#define RNDR_EXTERN_TEMPLATE extern
#endif
#else
#define RNDR_EXTERN_TEMPLATE
#endif

#define RNDR_DECLARE_HANDLE(name) \
    struct name##__;              \
    typedef struct name##__* name

#define RNDR_NOOP
