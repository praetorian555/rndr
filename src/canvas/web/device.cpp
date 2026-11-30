#include "canvas/web/device.hpp"

#include <cstring>

#include "rndr/canvas/shader.hpp"
#include "rndr/log.hpp"

#include "canvas-blit.baked.hpp"

namespace
{

WGPUDevice g_device = nullptr;
WGPUQueue g_queue = nullptr;

struct CachedPipeline
{
    Rndr::Canvas::Web::PipelineKey key;
    Rndr::Canvas::WebRenderPipeline pipeline;
};

struct CachedComputePipeline
{
    WGPUShaderModule module = nullptr;
    Rndr::Canvas::WebComputePipeline pipeline;
};

struct CachedBlitPipeline
{
    WGPUTextureFormat format = WGPUTextureFormat_Undefined;
    Rndr::Canvas::WebRenderPipeline pipeline;
};

// The context's pipeline caches. There is one context, so they live with the device it was made on.
Opal::DynamicArray<CachedPipeline> g_pipelines;
Opal::DynamicArray<CachedComputePipeline> g_compute_pipelines;

// What blits and mip levels are drawn with, made on first use. The shader is a pointer so that nothing is made before
// there is a device, and so that it is released before the device is.
Rndr::Canvas::Shader* g_blit_shader = nullptr;
Opal::DynamicArray<CachedBlitPipeline> g_blit_pipelines;
Rndr::Canvas::WebSampler g_nearest_sampler;
Rndr::Canvas::WebSampler g_linear_sampler;

void ReleaseBlitter()
{
    g_blit_pipelines.Clear();
    g_nearest_sampler.Reset();
    g_linear_sampler.Reset();
    delete g_blit_shader;
    g_blit_shader = nullptr;
}

WGPUSampler BlitSampler(Rndr::Canvas::TextureFilter filter)
{
    Rndr::Canvas::WebSampler& sampler = filter == Rndr::Canvas::TextureFilter::Nearest ? g_nearest_sampler : g_linear_sampler;
    if (!sampler.IsValid())
    {
        const WGPUFilterMode mode = filter == Rndr::Canvas::TextureFilter::Nearest ? WGPUFilterMode_Nearest : WGPUFilterMode_Linear;
        WGPUSamplerDescriptor desc = WGPU_SAMPLER_DESCRIPTOR_INIT;
        desc.magFilter = mode;
        desc.minFilter = mode;
        sampler.Reset(wgpuDeviceCreateSampler(g_device, &desc));
    }
    return sampler.Get();
}

/** The blit pipeline drawing into @p format, or null when the blit shader could not be made. */
WGPURenderPipeline BlitPipeline(WGPUTextureFormat format)
{
    if (g_blit_shader == nullptr)
    {
        auto shader = Rndr::Canvas::Shader::FromBaked(Rndr::Canvas::Baked::CanvasBlit::k_shader, "Canvas blit");
        if (!shader.HasValue())
        {
            return nullptr;
        }
        g_blit_shader = new Rndr::Canvas::Shader(std::move(shader.GetValue()));
    }
    for (const CachedBlitPipeline& cached : g_blit_pipelines)
    {
        if (cached.format == format)
        {
            return cached.pipeline.Get();
        }
    }
    const Rndr::BakedShader& baked = Rndr::Canvas::Baked::CanvasBlit::k_shader;
    WGPUColorTargetState target = WGPU_COLOR_TARGET_STATE_INIT;
    target.format = format;
    WGPUFragmentState fragment = WGPU_FRAGMENT_STATE_INIT;
    fragment.module = g_blit_shader->GetNativeModule();
    fragment.entryPoint = Rndr::Canvas::Web::ToStringView(Rndr::FindBakedEntryPoint(baked, Rndr::BakedStage::Fragment));
    fragment.targetCount = 1;
    fragment.targets = &target;
    WGPURenderPipelineDescriptor desc = WGPU_RENDER_PIPELINE_DESCRIPTOR_INIT;
    desc.label = Rndr::Canvas::Web::ToStringView("Canvas blit");
    desc.layout = g_blit_shader->GetNativePipelineLayout();
    desc.vertex.module = g_blit_shader->GetNativeModule();
    desc.vertex.entryPoint = Rndr::Canvas::Web::ToStringView(Rndr::FindBakedEntryPoint(baked, Rndr::BakedStage::Vertex));
    desc.fragment = &fragment;
    CachedBlitPipeline cached;
    cached.format = format;
    cached.pipeline.Reset(wgpuDeviceCreateRenderPipeline(g_device, &desc));
    WGPURenderPipeline pipeline = cached.pipeline.Get();
    RNDR_LOG_IF_FAILED(g_blit_pipelines.PushBack(std::move(cached)));
    return pipeline;
}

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
        RNDR_LOG_ERROR("Canvas: Reading back from the GPU failed: {}", Rndr::Canvas::Web::ToString(message));
        readback->callback(Rndr::Canvas::ReadResult(Rndr::ErrorCode::GraphicsAPIError));
        delete readback;
        return;
    }
    const auto* mapped =
        static_cast<const Rndr::u8*>(wgpuBufferGetConstMappedRange(readback->staging.Get(), 0, readback->mapped_size));
    Opal::DynamicArray<Rndr::u8> bytes;
    RNDR_LOG_IF_FAILED(bytes.Resize(readback->row_size * readback->row_count));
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
        ReleaseBlitter();
        g_pipelines.Clear();
        g_compute_pipelines.Clear();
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
    RNDR_LOG_IF_FAILED(g_pipelines.PushBack(std::move(cached)));
}

void Rndr::Canvas::Web::ForgetPipelines(WGPUShaderModule module)
{
    Opal::DynamicArray<CachedPipeline> kept;
    for (CachedPipeline& cached : g_pipelines)
    {
        if (cached.key.module != module)
        {
            RNDR_LOG_IF_FAILED(kept.PushBack(std::move(cached)));
        }
    }
    g_pipelines = std::move(kept);
    Opal::DynamicArray<CachedComputePipeline> kept_compute;
    for (CachedComputePipeline& cached : g_compute_pipelines)
    {
        if (cached.module != module)
        {
            RNDR_LOG_IF_FAILED(kept_compute.PushBack(std::move(cached)));
        }
    }
    g_compute_pipelines = std::move(kept_compute);
}

WGPUComputePipeline Rndr::Canvas::Web::GetComputePipeline(const Shader& shader)
{
    for (const CachedComputePipeline& cached : g_compute_pipelines)
    {
        if (cached.module == shader.GetNativeModule())
        {
            return cached.pipeline.Get();
        }
    }
    WGPUComputePipelineDescriptor desc = WGPU_COMPUTE_PIPELINE_DESCRIPTOR_INIT;
    desc.layout = shader.GetNativePipelineLayout();
    desc.compute.module = shader.GetNativeModule();
    desc.compute.entryPoint = ToStringView(FindBakedEntryPoint(*shader.GetBaked(), BakedStage::Compute));
    CachedComputePipeline cached;
    cached.module = shader.GetNativeModule();
    cached.pipeline.Reset(wgpuDeviceCreateComputePipeline(g_device, &desc));
    WGPUComputePipeline pipeline = cached.pipeline.Get();
    RNDR_LOG_IF_FAILED(g_compute_pipelines.PushBack(std::move(cached)));
    return pipeline;
}

void Rndr::Canvas::Web::RecordBlit(WGPUCommandEncoder encoder, WGPUTextureView source, WGPUTextureView destination,
                                   WGPUTextureFormat destination_format, TextureFilter filter, const BlitRegion& region)
{
    namespace Baked = Rndr::Canvas::Baked::CanvasBlit;
    WGPURenderPipeline pipeline = BlitPipeline(destination_format);
    if (pipeline == nullptr)
    {
        RNDR_LOG_ERROR("Canvas: The blit shader could not be made, so the blit is skipped");
        return;
    }

    const Baked::BlitConstants constants{Rndr::Vector4f(region.u0, region.v0, region.u1, region.v1)};
    WGPUBufferDescriptor buffer_desc = WGPU_BUFFER_DESCRIPTOR_INIT;
    buffer_desc.size = sizeof(constants);
    buffer_desc.usage = WGPUBufferUsage_Uniform;
    buffer_desc.mappedAtCreation = true;
    WGPUBuffer buffer = wgpuDeviceCreateBuffer(g_device, &buffer_desc);
    std::memcpy(wgpuBufferGetMappedRange(buffer, 0, sizeof(constants)), &constants, sizeof(constants));
    wgpuBufferUnmap(buffer);

    WGPUBindGroupEntry entries[3] = {WGPU_BIND_GROUP_ENTRY_INIT, WGPU_BIND_GROUP_ENTRY_INIT, WGPU_BIND_GROUP_ENTRY_INIT};
    entries[0].binding = Baked::k_blit.binding;
    entries[0].buffer = buffer;
    entries[1].binding = Baked::k_source.texture_binding;
    entries[1].textureView = source;
    entries[2].binding = Baked::k_source.sampler_binding;
    entries[2].sampler = BlitSampler(filter);
    WGPUBindGroupDescriptor group_desc = WGPU_BIND_GROUP_DESCRIPTOR_INIT;
    group_desc.layout = g_blit_shader->GetNativeBindGroupLayout(0);
    group_desc.entryCount = 3;
    group_desc.entries = entries;
    WGPUBindGroup group = wgpuDeviceCreateBindGroup(g_device, &group_desc);

    WGPURenderPassColorAttachment color = WGPU_RENDER_PASS_COLOR_ATTACHMENT_INIT;
    color.view = destination;
    color.loadOp = WGPULoadOp_Load;
    color.storeOp = WGPUStoreOp_Store;
    WGPURenderPassDescriptor pass_desc = WGPU_RENDER_PASS_DESCRIPTOR_INIT;
    pass_desc.colorAttachmentCount = 1;
    pass_desc.colorAttachments = &color;
    WGPURenderPassEncoder pass = wgpuCommandEncoderBeginRenderPass(encoder, &pass_desc);
    wgpuRenderPassEncoderSetPipeline(pass, pipeline);
    wgpuRenderPassEncoderSetBindGroup(pass, 0, group, 0, nullptr);
    wgpuRenderPassEncoderSetViewport(pass, static_cast<f32>(region.x), static_cast<f32>(region.y), static_cast<f32>(region.width),
                                     static_cast<f32>(region.height), 0.0f, 1.0f);
    wgpuRenderPassEncoderSetScissorRect(pass, region.x, region.y, region.width, region.height);
    wgpuRenderPassEncoderDraw(pass, 3, 1, 0, 0);
    wgpuRenderPassEncoderEnd(pass);
    // The encoder holds what it recorded, so these go as soon as they are used.
    wgpuRenderPassEncoderRelease(pass);
    wgpuBindGroupRelease(group);
    wgpuBufferRelease(buffer);
}

void Rndr::Canvas::Web::GenerateMips(WGPUTexture texture, WGPUTextureFormat format, u32 width, u32 height, u32 layer_count, u32 level_count)
{
    WGPUCommandEncoder encoder = wgpuDeviceCreateCommandEncoder(g_device, nullptr);
    for (u32 layer = 0; layer < layer_count; ++layer)
    {
        for (u32 level = 1; level < level_count; ++level)
        {
            WGPUTextureViewDescriptor view_desc = WGPU_TEXTURE_VIEW_DESCRIPTOR_INIT;
            view_desc.dimension = WGPUTextureViewDimension_2D;
            view_desc.mipLevelCount = 1;
            view_desc.baseArrayLayer = layer;
            view_desc.arrayLayerCount = 1;
            view_desc.baseMipLevel = level - 1;
            WGPUTextureView source = wgpuTextureCreateView(texture, &view_desc);
            view_desc.baseMipLevel = level;
            WGPUTextureView destination = wgpuTextureCreateView(texture, &view_desc);
            BlitRegion region;
            region.width = width >> level > 0 ? width >> level : 1;
            region.height = height >> level > 0 ? height >> level : 1;
            RecordBlit(encoder, source, destination, format, TextureFilter::Linear, region);
            wgpuTextureViewRelease(source);
            wgpuTextureViewRelease(destination);
        }
    }
    WGPUCommandBuffer commands = wgpuCommandEncoderFinish(encoder, nullptr);
    wgpuQueueSubmit(g_queue, 1, &commands);
    wgpuCommandBufferRelease(commands);
    wgpuCommandEncoderRelease(encoder);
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
