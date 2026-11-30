/* rndr/export.h: rndr is a static library, so the export macros expand to nothing. */
#ifndef RNDR_EXPORT_H
#define RNDR_EXPORT_H

#define RNDR_EXPORT
#define RNDR_NO_EXPORT

#if defined(_MSC_VER)
#define RNDR_DEPRECATED __declspec(deprecated)
#else
#define RNDR_DEPRECATED __attribute__((__deprecated__))
#endif
#define RNDR_DEPRECATED_EXPORT RNDR_EXPORT RNDR_DEPRECATED
#define RNDR_DEPRECATED_NO_EXPORT RNDR_NO_EXPORT RNDR_DEPRECATED

#endif /* RNDR_EXPORT_H */
