#pragma once

#include "opal/export.h"

#if !defined(RNDR_API)
#define RNDR_API
#endif

#if !defined(RNDR_LOG_API)
#define RNDR_LOG_API
#endif

#if !defined(RNDR_SHADER_COMPILER_API)
#define RNDR_SHADER_COMPILER_API
#endif

#if defined(_MSC_VER)
#define RNDR_DEPRECATED __declspec(deprecated)
#else
#define RNDR_DEPRECATED __attribute__((__deprecated__))
#endif
