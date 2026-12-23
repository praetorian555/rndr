#pragma once

#include "opal/container/array-view.h"
#include "opal/container/expected.h"
#include "opal/container/string.h"

#include "rndr/definitions.hpp"
#include "rndr/error-codes.hpp"
#include "rndr/export.h"
#include "rndr/types.hpp"

#if RNDR_WEB
#include "rndr/canvas/web.hpp"
#endif

OPAL_START_EXPORTED_TYPES

namespace Rndr
{
namespace Canvas
{

/** Describes the intended usage of a Canvas buffer. */
enum class BufferUsage : u8
{
    Vertex,
    Index,
    Uniform,
    Storage,
    EnumCount
};

/**
 * GPU data buffer. Updates happen on the buffer object directly, not on the DrawList, to avoid
 * ambiguity about when updates happen.
 */
class RNDR_API Buffer
{
public:
    Buffer() = default;

    /**
     * Create a GPU buffer.
     * @param usage Intended usage of the buffer.
     * @param size Size in bytes.
     * @param offset Byte offset into the buffer for binding.
     * @param init_data Optional initial data to upload.
     * @param name Debug name for GPU debugging tools.
     * @return The buffer, or the code the failing GL call maps to. The reason is logged at error level.
     */
    [[nodiscard]] static Opal::Expected<Buffer, ErrorCode> Create(BufferUsage usage, u64 size, u64 offset = 0,
                                                                  const Opal::ArrayView<const u8>& init_data = {},
                                                                  Opal::StringViewUtf8 name = {});
    ~Buffer();

    Buffer(const Buffer&) = delete;
    Buffer& operator=(const Buffer&) = delete;
    Buffer(Buffer&& other) noexcept;
    Buffer& operator=(Buffer&& other) noexcept;

    /**
     * Copy this buffer into a new one of the same usage, size and offset.
     * @return The clone, ErrorCode::InvalidArgument for an invalid buffer, or the code the failing GL
     *         call maps to.
     */
    [[nodiscard]] Opal::Expected<Buffer, ErrorCode> Clone(Opal::AllocatorBase* allocator = nullptr) const;
    void Destroy();

    /**
     * Upload data to the buffer.
     * @param data Data to upload. On the web its size must be a multiple of 4 bytes, and so must the buffer's offset.
     * @return ErrorCode::Success, ErrorCode::InvalidArgument for an invalid buffer, or on the web for data whose
     *         size is not a multiple of 4, ErrorCode::OutOfBounds when the data does not fit, or the code the failing
     *         GL call maps to.
     */
    [[nodiscard]] ErrorCode Update(const Opal::ArrayView<const u8>& data) const;

#if RNDR_WEB
    /**
     * Read the whole buffer back, GetSize() bytes. The copy is queued after everything submitted so far.
     * @return ErrorCode::Success, after which @p callback is called once, or ErrorCode::InvalidArgument for an
     *         invalid buffer, after which it is not.
     */
    [[nodiscard]] ErrorCode ReadAsync(ReadCallback callback) const;
#endif

    [[nodiscard]] BufferUsage GetUsage() const;
    [[nodiscard]] u64 GetSize() const;
    [[nodiscard]] u64 GetOffset() const;
    [[nodiscard]] const Opal::StringUtf8& GetName() const;
#if RNDR_WEB
    [[nodiscard]] WGPUBuffer GetNativeHandle() const;
#else
    [[nodiscard]] u32 GetNativeHandle() const;
#endif
    [[nodiscard]] bool IsValid() const;

private:
    BufferUsage m_usage = BufferUsage::Uniform;
    u64 m_size = 0;
    u64 m_offset = 0;
#if RNDR_WEB
    /** GetSize() rounded up to 4 bytes, which is what WebGPU allocates, copies and maps. */
    u64 m_allocated_size = 0;
    WebBuffer m_handle;
#else
    u32 m_handle = 0;
#endif
    Opal::StringUtf8 m_name;
};

}  // namespace Canvas
}  // namespace Rndr

OPAL_END_EXPORTED_TYPES
