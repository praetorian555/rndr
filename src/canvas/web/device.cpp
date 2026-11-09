#include "canvas/web/device.hpp"

#include <cstring>

#include "rndr/log.hpp"

namespace
{

WGPUDevice g_device = nullptr;
WGPUQueue g_queue = nullptr;

struct CachedPipeline
{
    Rndr::Canvas::Web::PipelineKey key;
    Rndr::Canvas::WebRenderPipeline pipeline;
};

// The context's pipeline cache. There is one context, so it lives with the device it was made on.
Opal::DynamicArray<CachedPipeline> g_pipelines;

constexpr Rndr::u64 k_copy_row_alignment = 256;

/** A copy on its way back: the buffer it lands in and how to unpack it. Lives until the map callback has run. */
struct Readback
{
    Rndr::Canvas::WebBuffer staging;
    Rndr::u64 mapped_size = 0;
    Rndr::u64 row_size = 0;
    Rndr::u64 padded_row_size = 0;
    Rndr::u64 row_count = 0;
    Rndr::Canvas::ReadCallback callback;
};

void OnMapped(WGPUMapAsyncStatus status, WGPUStringView message, void* userdata, void*)
{
    Readback* readback = static_cast<Readback*>(userdata);
    if (status != WGPUMapAsyncStatus_Success)
    {
        RNDR_LOG_ERROR("Canvas: Reading back from the GPU failed: {}", *Rndr::Canvas::Web::ToString(message));
        readback->callback(Rndr::Canvas::ReadResult(Rndr::ErrorCode::GraphicsAPIError));
        delete readback;
        return;
    }
    const auto* mapped =
        static_cast<const Rndr::u8*>(wgpuBufferGetConstMappedRange(readback->staging.Get(), 0, readback->mapped_size));
    Opal::DynamicArray<Rndr::u8> bytes;
    bytes.Resize(readback->row_size * readback->row_count);
    for (Rndr::u64 row = 0; row < readback->row_count; ++row)
    {
        std::memcpy(bytes.GetData() + row * readback->row_size, mapped + row * readback->padded_row_size, readback->row_size);
    }
    wgpuBufferUnmap(readback->staging.Get());
    readback->callback(Rndr::Canvas::ReadResult(std::move(bytes)));
    delete readback;
}

/** Make the buffer a copy lands in, record the copy with @p record, submit it and map the buffer once it is done. */
template <typename RecordCopy>
void Submit(Readback* readback, const RecordCopy& record)
{
    WGPUBufferDescriptor desc = WGPU_BUFFER_DESCRIPTOR_INIT;
    desc.label = Rndr::Canvas::Web::ToStringView("Canvas readback");
    desc.size = readback->mapped_size;
    desc.usage = WGPUBufferUsage_CopyDst | WGPUBufferUsage_MapRead;
    readback->staging.Reset(wgpuDeviceCreateBuffer(g_device, &desc));

    WGPUCommandEncoder encoder = wgpuDeviceCreateCommandEncoder(g_device, nullptr);
    record(encoder, readback->staging.Get());
    WGPUCommandBuffer commands = wgpuCommandEncoderFinish(encoder, nullptr);
    wgpuQueueSubmit(g_queue, 1, &commands);
    wgpuCommandBufferRelease(commands);
    wgpuCommandEncoderRelease(encoder);

    WGPUBufferMapCallbackInfo callback = WGPU_BUFFER_MAP_CALLBACK_INFO_INIT;
    callback.mode = WGPUCallbackMode_AllowSpontaneous;
    callback.callback = &OnMapped;
    callback.userdata1 = readback;
    wgpuBufferMapAsync(readback->staging.Get(), WGPUMapMode_Read, 0, readback->mapped_size, callback);
}

}  // namespace

void Rndr::Canvas::Web::SetDevice(WGPUDevice device, WGPUQueue queue)
{
    if (device == nullptr)
    {
        g_pipelines.Clear();
    }
    g_device = device;
    g_queue = queue;
}

WGPURenderPipeline Rndr::Canvas::Web::FindPipeline(const PipelineKey& key)
{
    for (const CachedPipeline& cached : g_pipelines)
    {
        if (std::memcmp(&cached.key, &key, sizeof(PipelineKey)) == 0)
        {
            return cached.pipeline.Get();
        }
    }
    return nullptr;
}

void Rndr::Canvas::Web::AddPipeline(const PipelineKey& key, WebRenderPipeline pipeline)
{
    CachedPipeline cached;
    std::memcpy(&cached.key, &key, sizeof(PipelineKey));
    cached.pipeline = std::move(pipeline);
    g_pipelines.PushBack(std::move(cached));
}

void Rndr::Canvas::Web::ForgetPipelines(WGPUShaderModule module)
{
    Opal::DynamicArray<CachedPipeline> kept;
    for (CachedPipeline& cached : g_pipelines)
    {
        if (cached.key.module != module)
        {
            kept.PushBack(std::move(cached));
        }
    }
    g_pipelines = std::move(kept);
}

WGPUDevice Rndr::Canvas::Web::GetDevice()
{
    return g_device;
}

WGPUQueue Rndr::Canvas::Web::GetQueue()
{
    return g_queue;
}

Rndr::ErrorCode Rndr::Canvas::Web::RequireDevice(const char* what)
{
    if (g_device == nullptr)
    {
        RNDR_LOG_ERROR("Canvas: {} needs a Canvas context, and there is none", what);
        return ErrorCode::NoGraphicsDevice;
    }
    return ErrorCode::Success;
}

void Rndr::Canvas::Web::ReadBufferAsync(WGPUBuffer buffer, u64 size, u64 copy_size, ReadCallback callback)
{
    Readback* readback = new Readback;
    readback->mapped_size = copy_size;
    readback->row_size = size;
    readback->padded_row_size = copy_size;
    readback->row_count = 1;
    readback->callback = std::move(callback);
    Submit(readback, [buffer, copy_size](WGPUCommandEncoder encoder, WGPUBuffer staging)
           { wgpuCommandEncoderCopyBufferToBuffer(encoder, buffer, 0, staging, 0, copy_size); });
}

void Rndr::Canvas::Web::ReadTextureAsync(const TextureRegion& region, ReadCallback callback)
{
    Readback* readback = new Readback;
    readback->row_size = static_cast<u64>(region.width) * region.pixel_size;
    readback->padded_row_size = AlignUp(readback->row_size, k_copy_row_alignment);
    readback->row_count = region.height;
    readback->mapped_size = readback->padded_row_size * region.height;
    readback->callback = std::move(callback);
    const u64 padded_row_size = readback->padded_row_size;
    Submit(readback,
           [&region, padded_row_size](WGPUCommandEncoder encoder, WGPUBuffer staging)
           {
               WGPUTexelCopyTextureInfo source = WGPU_TEXEL_COPY_TEXTURE_INFO_INIT;
               source.texture = region.texture;
               source.mipLevel = region.mip_level;
               source.origin = WGPUOrigin3D{0, 0, region.layer};
               source.aspect = region.aspect;
               WGPUTexelCopyBufferInfo destination = WGPU_TEXEL_COPY_BUFFER_INFO_INIT;
               destination.buffer = staging;
               destination.layout.bytesPerRow = static_cast<u32>(padded_row_size);
               destination.layout.rowsPerImage = region.height;
               const WGPUExtent3D extent{region.width, region.height, 1};
               wgpuCommandEncoderCopyTextureToBuffer(encoder, &source, &destination, &extent);
           });
}
