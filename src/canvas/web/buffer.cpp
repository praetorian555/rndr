#include "rndr/canvas/buffer.hpp"

#include <cstring>

#include "canvas/web/device.hpp"
#include "rndr/log.hpp"
#include "rndr/trace.hpp"

namespace
{

WGPUBufferUsage ToWebUsage(Rndr::Canvas::BufferUsage usage)
{
    // Every buffer can be copied from and to, which Clone, Update and ReadAsync need.
    const WGPUBufferUsage copy = WGPUBufferUsage_CopySrc | WGPUBufferUsage_CopyDst;
    switch (usage)
    {
        case Rndr::Canvas::BufferUsage::Vertex:
            return WGPUBufferUsage_Vertex | copy;
        case Rndr::Canvas::BufferUsage::Index:
            return WGPUBufferUsage_Index | copy;
        case Rndr::Canvas::BufferUsage::Storage:
            return WGPUBufferUsage_Storage | copy;
        case Rndr::Canvas::BufferUsage::Uniform:
        default:
            return WGPUBufferUsage_Uniform | copy;
    }
}

}  // namespace

Opal::Expected<Rndr::Canvas::Buffer, Rndr::ErrorCode> Rndr::Canvas::Buffer::Create(BufferUsage usage, u64 size, u64 offset,
                                                                                   const Opal::ArrayView<const u8>& init_data,
                                                                                   Opal::StringViewUtf8 name_view)
{
    OPAL_TRY_LET(Opal::StringUtf8 name, name_view.ToString());
    RNDR_CPU_EVENT_SCOPED("Canvas::Buffer::Create");
    using ResultType = Opal::Expected<Buffer, ErrorCode>;

    RNDR_CANVAS_CHECK_EXPECTED(Web::RequireDevice("A buffer"), ResultType);
    if (size == 0)
    {
        RNDR_LOG_ERROR("Canvas: A buffer needs a size");
        return ResultType(ErrorCode::InvalidArgument);
    }
    if (offset % 4 != 0)
    {
        RNDR_LOG_ERROR("Canvas: On the web a buffer's offset must be a multiple of 4 bytes, and {} is not", offset);
        return ResultType(ErrorCode::InvalidArgument);
    }

    Buffer buffer;
    buffer.m_usage = usage;
    buffer.m_size = size;
    buffer.m_offset = offset;
    buffer.m_allocated_size = Web::AlignUp(size, 4);
    buffer.m_name = std::move(name);

    WGPUBufferDescriptor desc = WGPU_BUFFER_DESCRIPTOR_INIT;
    desc.label = Web::ToStringView(buffer.m_name);
    desc.size = buffer.m_allocated_size;
    desc.usage = ToWebUsage(usage);
    desc.mappedAtCreation = !init_data.IsEmpty();
    buffer.m_handle.Reset(wgpuDeviceCreateBuffer(Web::GetDevice(), &desc));
    if (!buffer.m_handle.IsValid())
    {
        RNDR_LOG_ERROR("Canvas: Failed to create WebGPU buffer");
        return ResultType(ErrorCode::GraphicsAPIError);
    }
    if (!init_data.IsEmpty())
    {
        void* mapped = wgpuBufferGetMappedRange(buffer.m_handle.Get(), 0, buffer.m_allocated_size);
        const u64 copy_size = init_data.GetSize() < size ? init_data.GetSize() : size;
        std::memcpy(mapped, init_data.GetData(), copy_size);
        wgpuBufferUnmap(buffer.m_handle.Get());
    }
    return ResultType(std::move(buffer));
}

Rndr::Canvas::Buffer::~Buffer()
{
    Destroy();
}

Rndr::Canvas::Buffer::Buffer(Buffer&& other) noexcept
    : m_usage(other.m_usage),
      m_size(other.m_size),
      m_offset(other.m_offset),
      m_allocated_size(other.m_allocated_size),
      m_handle(std::move(other.m_handle)),
      m_name(std::move(other.m_name))
{
    other.m_size = 0;
    other.m_offset = 0;
    other.m_allocated_size = 0;
}

Rndr::Canvas::Buffer& Rndr::Canvas::Buffer::operator=(Buffer&& other) noexcept
{
    if (this != &other)
    {
        Destroy();
        m_usage = other.m_usage;
        m_size = other.m_size;
        m_offset = other.m_offset;
        m_allocated_size = other.m_allocated_size;
        m_handle = std::move(other.m_handle);
        m_name = std::move(other.m_name);
        other.m_size = 0;
        other.m_offset = 0;
        other.m_allocated_size = 0;
    }
    return *this;
}

Opal::Expected<Rndr::Canvas::Buffer, Rndr::ErrorCode> Rndr::Canvas::Buffer::Clone(Opal::AllocatorBase* allocator) const
{
    using ResultType = Opal::Expected<Buffer, ErrorCode>;
    if (!IsValid())
    {
        RNDR_LOG_ERROR("Canvas: Cannot clone an invalid buffer");
        return ResultType(ErrorCode::InvalidArgument);
    }
    RNDR_UNUSED(allocator);
    ResultType clone_result = Create(m_usage, m_size, m_offset, {}, m_name);
    if (!clone_result.HasValue())
    {
        return clone_result;
    }
    WGPUCommandEncoder encoder = wgpuDeviceCreateCommandEncoder(Web::GetDevice(), nullptr);
    wgpuCommandEncoderCopyBufferToBuffer(encoder, m_handle.Get(), 0, clone_result.GetValue().m_handle.Get(), 0, m_allocated_size);
    WGPUCommandBuffer commands = wgpuCommandEncoderFinish(encoder, nullptr);
    wgpuQueueSubmit(Web::GetQueue(), 1, &commands);
    wgpuCommandBufferRelease(commands);
    wgpuCommandEncoderRelease(encoder);
    return clone_result;
}

void Rndr::Canvas::Buffer::Destroy()
{
    if (m_handle.IsValid())
    {
        wgpuBufferDestroy(m_handle.Get());
        m_handle.Reset();
        m_size = 0;
        m_offset = 0;
        m_allocated_size = 0;
    }
}

Rndr::ErrorCode Rndr::Canvas::Buffer::Update(const Opal::ArrayView<const u8>& data) const
{
    RNDR_CPU_EVENT_SCOPED("Canvas::Buffer::Update");

    if (!m_handle.IsValid())
    {
        RNDR_LOG_ERROR("Canvas: Cannot update an invalid buffer");
        return ErrorCode::InvalidArgument;
    }
    if (data.GetSize() > m_size || m_offset + data.GetSize() > m_allocated_size)
    {
        RNDR_LOG_ERROR("Canvas: Update size exceeds buffer size");
        return ErrorCode::OutOfBounds;
    }
    if (data.GetSize() % 4 != 0)
    {
        RNDR_LOG_ERROR("Canvas: On the web a buffer update must be a multiple of 4 bytes, and {} is not", data.GetSize());
        return ErrorCode::InvalidArgument;
    }
    if (data.IsEmpty())
    {
        return ErrorCode::Success;
    }
    wgpuQueueWriteBuffer(Web::GetQueue(), m_handle.Get(), m_offset, data.GetData(), data.GetSize());
    return ErrorCode::Success;
}

Rndr::ErrorCode Rndr::Canvas::Buffer::ReadAsync(ReadCallback callback) const
{
    if (!m_handle.IsValid())
    {
        RNDR_LOG_ERROR("Canvas: Cannot read an invalid buffer");
        return ErrorCode::InvalidArgument;
    }
    Web::ReadBufferAsync(m_handle.Get(), m_size, m_allocated_size, std::move(callback));
    return ErrorCode::Success;
}

Rndr::Canvas::BufferUsage Rndr::Canvas::Buffer::GetUsage() const
{
    return m_usage;
}

Rndr::u64 Rndr::Canvas::Buffer::GetSize() const
{
    return m_size;
}

Rndr::u64 Rndr::Canvas::Buffer::GetOffset() const
{
    return m_offset;
}

const Opal::StringUtf8& Rndr::Canvas::Buffer::GetName() const
{
    return m_name;
}

WGPUBuffer Rndr::Canvas::Buffer::GetNativeHandle() const
{
    return m_handle.Get();
}

bool Rndr::Canvas::Buffer::IsValid() const
{
    return m_handle.IsValid();
}
