#include "rndr/canvas/draw-list.hpp"

#include <cstring>

#include <emscripten/em_js.h>

#include "canvas/web/device.hpp"
#include "rndr/canvas/brush.hpp"
#include "rndr/canvas/context.hpp"
#include "rndr/canvas/mesh.hpp"
#include "rndr/canvas/render-target.hpp"
#include "rndr/canvas/shader.hpp"
#include "rndr/log.hpp"
#include "rndr/trace.hpp"

// The web's DrawList::Execute: the whole list is recorded into one command encoder and submitted once. A render pass
// opens at the first draw on a target and ends at the next change of target, clear or debug group. A clear before
// any draw becomes the pass's load operation, so it costs nothing.

namespace
{

// emdawnwebgpu's wgpuCommandEncoderPushDebugGroup throws on wasm64: makeStringFromStringView reads the label's length
// as a BigInt and adds it to the pointer, a Number, which JavaScript refuses with "Cannot mix BigInt and other types".
// Labels on descriptors go through the optional form, which does not. So the group is pushed from here.
EM_JS(void, RndrPushDebugGroup, (WGPUCommandEncoder encoder, const char* name), {
    WebGPU.getJsObject(Number(encoder)).pushDebugGroup(UTF8ToString(Number(name)));
});

using Rndr::i32;
using Rndr::u32;
using Rndr::u64;
namespace Canvas = Rndr::Canvas;
namespace Web = Rndr::Canvas::Web;

/** Where draws land: the attachments of a render target or of the canvas, with their formats. */
struct Target
{
    bool valid = false;
    i32 width = 0;
    i32 height = 0;
    u32 color_count = 0;
    WGPUTextureView color_views[Web::k_max_color_targets] = {};
    WGPUTextureFormat color_formats[Web::k_max_color_targets] = {};
    WGPUTextureView depth_view = nullptr;
    WGPUTextureFormat depth_format = WGPUTextureFormat_Undefined;
    u32 sample_count = 1;
};

WGPUTextureFormat ToWebFormat(Canvas::Format format)
{
    switch (format)
    {
        case Canvas::Format::R8:
            return WGPUTextureFormat_R8Unorm;
        case Canvas::Format::RG8:
            return WGPUTextureFormat_RG8Unorm;
        case Canvas::Format::RGBA8:
            return WGPUTextureFormat_RGBA8Unorm;
        case Canvas::Format::SRGBA8:
            return WGPUTextureFormat_RGBA8UnormSrgb;
        case Canvas::Format::R16F:
            return WGPUTextureFormat_R16Float;
        case Canvas::Format::RG16F:
            return WGPUTextureFormat_RG16Float;
        case Canvas::Format::RGBA16F:
            return WGPUTextureFormat_RGBA16Float;
        case Canvas::Format::R32F:
            return WGPUTextureFormat_R32Float;
        case Canvas::Format::RG32F:
            return WGPUTextureFormat_RG32Float;
        case Canvas::Format::RGBA32F:
            return WGPUTextureFormat_RGBA32Float;
        case Canvas::Format::D24S8:
            return WGPUTextureFormat_Depth24PlusStencil8;
        case Canvas::Format::D32F:
            return WGPUTextureFormat_Depth32Float;
        default:
            return WGPUTextureFormat_Undefined;
    }
}

WGPUVertexFormat ToWebVertexFormat(Canvas::Format format, u64& out_size)
{
    switch (format)
    {
        case Canvas::Format::Float1:
            out_size = 4;
            return WGPUVertexFormat_Float32;
        case Canvas::Format::Float2:
            out_size = 8;
            return WGPUVertexFormat_Float32x2;
        case Canvas::Format::Float3:
            out_size = 12;
            return WGPUVertexFormat_Float32x3;
        case Canvas::Format::Float4:
            out_size = 16;
            return WGPUVertexFormat_Float32x4;
        case Canvas::Format::Int1:
            out_size = 4;
            return WGPUVertexFormat_Sint32;
        case Canvas::Format::Int2:
            out_size = 8;
            return WGPUVertexFormat_Sint32x2;
        case Canvas::Format::Int3:
            out_size = 12;
            return WGPUVertexFormat_Sint32x3;
        case Canvas::Format::Int4:
        default:
            out_size = 16;
            return WGPUVertexFormat_Sint32x4;
    }
}

WGPUCompareFunction ToWebCompare(Canvas::CompareFunc func)
{
    switch (func)
    {
        case Canvas::CompareFunc::LessEqual:
            return WGPUCompareFunction_LessEqual;
        case Canvas::CompareFunc::Greater:
            return WGPUCompareFunction_Greater;
        case Canvas::CompareFunc::GreaterEqual:
            return WGPUCompareFunction_GreaterEqual;
        case Canvas::CompareFunc::Equal:
            return WGPUCompareFunction_Equal;
        case Canvas::CompareFunc::NotEqual:
            return WGPUCompareFunction_NotEqual;
        case Canvas::CompareFunc::Always:
            return WGPUCompareFunction_Always;
        case Canvas::CompareFunc::Never:
            return WGPUCompareFunction_Never;
        case Canvas::CompareFunc::Less:
        default:
            return WGPUCompareFunction_Less;
    }
}

/** The blend the OpenGL brush sets with glBlendFunc, which uses the same factors for color and alpha. */
bool ToWebBlend(Canvas::BlendMode mode, WGPUBlendState& out_blend)
{
    WGPUBlendComponent component = {WGPUBlendOperation_Add, WGPUBlendFactor_One, WGPUBlendFactor_Zero};
    switch (mode)
    {
        case Canvas::BlendMode::Alpha:
            component.srcFactor = WGPUBlendFactor_SrcAlpha;
            component.dstFactor = WGPUBlendFactor_OneMinusSrcAlpha;
            break;
        case Canvas::BlendMode::Additive:
            component.srcFactor = WGPUBlendFactor_One;
            component.dstFactor = WGPUBlendFactor_One;
            break;
        case Canvas::BlendMode::Multiply:
            component.srcFactor = WGPUBlendFactor_Dst;
            component.dstFactor = WGPUBlendFactor_Zero;
            break;
        default:
            return false;
    }
    out_blend.color = component;
    out_blend.alpha = component;
    return true;
}

WGPURenderPipeline CreatePipeline(const Web::PipelineKey& key, const Canvas::Shader& shader, const Canvas::Mesh& mesh)
{
    const Rndr::BakedShader* baked = shader.GetBaked();
    const char* vertex_entry = Rndr::FindBakedEntryPoint(*baked, Rndr::BakedStage::Vertex);
    const char* fragment_entry = Rndr::FindBakedEntryPoint(*baked, Rndr::BakedStage::Fragment);

    WGPUVertexAttribute attributes[Web::k_max_vertex_attributes];
    u64 offset = 0;
    for (u32 i = 0; i < key.attribute_count; ++i)
    {
        u64 size = 0;
        attributes[i] = WGPU_VERTEX_ATTRIBUTE_INIT;
        attributes[i].format = ToWebVertexFormat(key.attributes[i], size);
        attributes[i].offset = offset;
        attributes[i].shaderLocation = i;
        offset += size;
    }
    WGPUVertexBufferLayout vertex_buffer = WGPU_VERTEX_BUFFER_LAYOUT_INIT;
    vertex_buffer.stepMode = WGPUVertexStepMode_Vertex;
    vertex_buffer.arrayStride = key.vertex_stride;
    vertex_buffer.attributeCount = key.attribute_count;
    vertex_buffer.attributes = attributes;

    WGPUBlendState blend = WGPU_BLEND_STATE_INIT;
    const bool blends = ToWebBlend(key.blend_mode, blend);
    WGPUColorTargetState targets[Web::k_max_color_targets];
    for (u32 i = 0; i < key.color_count; ++i)
    {
        targets[i] = WGPU_COLOR_TARGET_STATE_INIT;
        targets[i].format = key.color_formats[i];
        targets[i].blend = blends ? &blend : nullptr;
        targets[i].writeMask = WGPUColorWriteMask_All;
    }
    WGPUFragmentState fragment = WGPU_FRAGMENT_STATE_INIT;
    fragment.module = shader.GetNativeModule();
    fragment.entryPoint = Web::ToStringView(fragment_entry);
    fragment.targetCount = key.color_count;
    fragment.targets = targets;

    WGPUDepthStencilState depth = WGPU_DEPTH_STENCIL_STATE_INIT;
    depth.format = key.depth_format;
    // OpenGL neither tests nor writes depth with the test off, whatever the write mask says.
    depth.depthWriteEnabled = key.depth_test && key.depth_write ? WGPUOptionalBool_True : WGPUOptionalBool_False;
    depth.depthCompare = key.depth_test ? ToWebCompare(key.depth_compare) : WGPUCompareFunction_Always;
    depth.depthBias = static_cast<int32_t>(key.depth_bias_units);
    depth.depthBiasSlopeScale = key.depth_bias_factor;

    WGPURenderPipelineDescriptor desc = WGPU_RENDER_PIPELINE_DESCRIPTOR_INIT;
    desc.label = Web::ToStringView(mesh.GetVertexLayout().GetAttributeCount() > 0 ? "Canvas pipeline" : "Canvas pipeline, no vertices");
    desc.layout = shader.GetNativePipelineLayout();
    desc.vertex.module = shader.GetNativeModule();
    desc.vertex.entryPoint = Web::ToStringView(vertex_entry);
    desc.vertex.bufferCount = key.attribute_count > 0 ? 1 : 0;
    desc.vertex.buffers = &vertex_buffer;
    desc.primitive.topology = WGPUPrimitiveTopology_TriangleList;
    desc.primitive.frontFace = key.winding_order == Canvas::WindingOrder::CW ? WGPUFrontFace_CW : WGPUFrontFace_CCW;
    desc.primitive.cullMode = key.cull_mode == Canvas::CullMode::Back    ? WGPUCullMode_Back
                              : key.cull_mode == Canvas::CullMode::Front ? WGPUCullMode_Front
                                                                         : WGPUCullMode_None;
    desc.depthStencil = key.depth_format != WGPUTextureFormat_Undefined ? &depth : nullptr;
    desc.multisample.count = key.sample_count;
    desc.fragment = &fragment;
    return wgpuDeviceCreateRenderPipeline(Web::GetDevice(), &desc);
}

/** Records one DrawList into one command encoder. */
class Executor
{
public:
    Executor() { m_encoder = wgpuDeviceCreateCommandEncoder(Web::GetDevice(), nullptr); }

    ~Executor()
    {
        EndPass();
        WGPUCommandBuffer commands = wgpuCommandEncoderFinish(m_encoder, nullptr);
        wgpuQueueSubmit(Web::GetQueue(), 1, &commands);
        wgpuCommandBufferRelease(commands);
        wgpuCommandEncoderRelease(m_encoder);
        // The views made for this list only; the browser shows the canvas when the frame returns.
        for (WGPUTextureView view : m_owned_views)
        {
            wgpuTextureViewRelease(view);
        }
        if (m_surface_texture != nullptr)
        {
            wgpuTextureRelease(m_surface_texture);
        }
    }

    Executor(const Executor&) = delete;
    Executor& operator=(const Executor&) = delete;

    void SetTarget(const Canvas::RenderTarget& render_target)
    {
        EndPass();
        m_target = Target{};
        if (!render_target.IsValid())
        {
            RNDR_LOG_ERROR("Canvas: The draw list's render target '{}' is not valid, so draws into it are skipped", *render_target.GetName());
            return;
        }
        m_target.valid = true;
        m_target.width = render_target.GetWidth();
        m_target.height = render_target.GetHeight();
        m_target.color_count = static_cast<u32>(render_target.GetColorAttachmentCount());
        for (u32 i = 0; i < m_target.color_count; ++i)
        {
            const Canvas::Texture& texture = render_target.GetColorAttachment(static_cast<i32>(i));
            m_target.color_views[i] = render_target.GetColorAttachmentView(static_cast<i32>(i));
            m_target.color_formats[i] = ToWebFormat(texture.GetDesc().format);
            m_target.sample_count = texture.GetDesc().sample_count > 1 ? 4 : 1;
        }
        if (render_target.GetDepthStencilAttachmentView() != nullptr)
        {
            const Canvas::Texture& depth = render_target.GetDepthStencilAttachment();
            m_target.depth_view = render_target.GetDepthStencilAttachmentView();
            m_target.depth_format = ToWebFormat(depth.GetDesc().format);
            m_target.sample_count = depth.GetDesc().sample_count > 1 ? 4 : 1;
        }
        ResetViewport();
    }

    void SetTarget(const Canvas::Context& context)
    {
        EndPass();
        m_target = Target{};
        WGPUTextureFormat color_format = WGPUTextureFormat_Undefined;
        WGPUTextureView color_view = CanvasView(context, color_format);
        if (color_view == nullptr)
        {
            return;
        }
        const Canvas::Texture& depth = context.GetDepthStencilTexture();
        const WGPUTextureView depth_view = wgpuTextureCreateView(depth.GetNativeHandle(), nullptr);
        RNDR_LOG_IF_FAILED(m_owned_views.PushBack(depth_view));

        m_target.valid = true;
        m_target.width = static_cast<i32>(wgpuTextureGetWidth(m_surface_texture));
        m_target.height = static_cast<i32>(wgpuTextureGetHeight(m_surface_texture));
        m_target.color_count = 1;
        m_target.color_views[0] = color_view;
        m_target.color_formats[0] = color_format;
        m_target.depth_view = depth_view;
        m_target.depth_format = ToWebFormat(depth.GetDesc().format);
        if (depth.GetDesc().width != m_target.width || depth.GetDesc().height != m_target.height)
        {
            RNDR_LOG_ERROR("Canvas: The canvas is {}x{} and the context's depth {}x{}; call Context::Resize when the window resizes",
                           m_target.width, m_target.height, depth.GetDesc().width, depth.GetDesc().height);
            m_target.valid = false;
            return;
        }
        ResetViewport();
    }

    /**
     * A view of the canvas's texture for this frame, which is acquired once per list: an sRGB one for an SRGBA8 context.
     * @return The view, owned by the list, with its format in @p out_format, or null with the reason logged.
     */
    WGPUTextureView CanvasView(const Canvas::Context& context, WGPUTextureFormat& out_format)
    {
        if (!context.IsValid())
        {
            RNDR_LOG_ERROR("Canvas: The draw list's context is not valid, so what goes to the canvas is skipped");
            return nullptr;
        }
        if (m_surface_texture == nullptr)
        {
            WGPUSurfaceTexture surface_texture = WGPU_SURFACE_TEXTURE_INIT;
            wgpuSurfaceGetCurrentTexture(context.GetNativeSurface(), &surface_texture);
            if (surface_texture.status != WGPUSurfaceGetCurrentTextureStatus_SuccessOptimal &&
                surface_texture.status != WGPUSurfaceGetCurrentTextureStatus_SuccessSuboptimal)
            {
                RNDR_LOG_ERROR("Canvas: The canvas gave no texture to draw into, status {}", static_cast<int>(surface_texture.status));
                return nullptr;
            }
            m_surface_texture = surface_texture.texture;
        }
        out_format = context.GetColorFormat() == Canvas::Format::SRGBA8 ? WGPUTextureFormat_RGBA8UnormSrgb : WGPUTextureFormat_RGBA8Unorm;
        WGPUTextureViewDescriptor desc = WGPU_TEXTURE_VIEW_DESCRIPTOR_INIT;
        desc.format = out_format;
        const WGPUTextureView view = wgpuTextureCreateView(m_surface_texture, &desc);
        RNDR_LOG_IF_FAILED(m_owned_views.PushBack(view));
        return view;
    }

    /** A viewport as OpenGL takes it, from the lower-left corner, which WebGPU takes from the upper left. */
    void SetViewport(i32 x, i32 y, i32 width, i32 height)
    {
        m_viewport_x = x;
        m_viewport_y = m_target.height - y - height;
        m_viewport_width = width;
        m_viewport_height = height;
        m_viewport_valid = width > 0 && height > 0 && x >= 0 && m_viewport_y >= 0 && x + width <= m_target.width &&
                           m_viewport_y + height <= m_target.height;
        if (!m_viewport_valid)
        {
            RNDR_LOG_ERROR("Canvas: WebGPU needs the viewport inside the target, and ({}, {}, {}x{}) is not inside {}x{}; draws are skipped "
                           "until the next viewport",
                           x, y, width, height, m_target.width, m_target.height);
        }
        ApplyViewport();
    }

    void Clear(const Canvas::Impl::ClearCommand& clear)
    {
        // A clear is a load operation of the next pass, so a pass with draws in it has to end first.
        EndPass();
        if (clear.clear_color)
        {
            m_clear.clear_color = true;
            m_clear.color = clear.color;
        }
        if (clear.clear_depth)
        {
            m_clear.clear_depth = true;
            m_clear.depth = clear.depth;
        }
        if (clear.clear_stencil)
        {
            m_clear.clear_stencil = true;
            m_clear.stencil = clear.stencil;
        }
    }

    void Draw(Canvas::Mesh& mesh, Canvas::Brush& brush, u32 instance_count)
    {
        if (!brush.IsValid() || !brush.GetShader()->IsValid() || brush.GetShader()->GetBaked() == nullptr ||
            Rndr::FindBakedEntryPoint(*brush.GetShader()->GetBaked(), Rndr::BakedStage::Vertex) == nullptr)
        {
            RNDR_LOG_ERROR("Canvas: Brush '{}' has no valid graphics shader, so its draw is skipped", *brush.GetDebugName());
            return;
        }
        if (brush.GetDesc().fill_mode == Canvas::FillMode::Wireframe || !mesh.IsValid() || instance_count == 0)
        {
            return;
        }
        if (!m_target.valid || !m_viewport_valid)
        {
            RNDR_LOG_ERROR("Canvas: A draw with brush '{}' has no valid target or viewport, and is skipped", *brush.GetDebugName());
            return;
        }
        mesh.Upload();
        if (brush.PrepareBindGroups() != Rndr::ErrorCode::Success)
        {
            return;
        }
        WGPURenderPipeline pipeline = GetPipeline(brush, mesh);
        if (pipeline == nullptr)
        {
            return;
        }
        BeginPass();
        wgpuRenderPassEncoderSetPipeline(m_pass, pipeline);
        for (u32 group = 0; group < brush.GetShader()->GetBindGroupCount(); ++group)
        {
            wgpuRenderPassEncoderSetBindGroup(m_pass, group, brush.GetNativeBindGroup(group), 0, nullptr);
        }
        ApplyScissor(brush.GetDesc());
        if (mesh.GetVertexLayout().GetAttributeCount() > 0)
        {
            wgpuRenderPassEncoderSetVertexBuffer(m_pass, 0, mesh.GetVertexBuffer().GetNativeHandle(), 0, WGPU_WHOLE_SIZE);
        }
        if (mesh.HasIndices())
        {
            wgpuRenderPassEncoderSetIndexBuffer(m_pass, mesh.GetIndexBuffer().GetNativeHandle(), WGPUIndexFormat_Uint32, 0,
                                                WGPU_WHOLE_SIZE);
            wgpuRenderPassEncoderDrawIndexed(m_pass, mesh.GetIndexCount(), instance_count, 0, 0, 0);
        }
        else
        {
            wgpuRenderPassEncoderDraw(m_pass, mesh.GetVertexCount(), instance_count, 0, 0);
        }
    }

    void PushGroup(const char* name)
    {
        // A debug group on the encoder may not span a pass's end, so the pass ends here and the next draw opens one.
        EndPass();
        RndrPushDebugGroup(m_encoder, name);
    }

    void PopGroup()
    {
        EndPass();
        wgpuCommandEncoderPopDebugGroup(m_encoder);
    }

    /** A compute pass of its own between render passes; WebGPU orders the passes, so no barrier is needed. */
    void Dispatch(Canvas::Brush& brush, u32 group_count_x, u32 group_count_y, u32 group_count_z)
    {
        if (!brush.IsValid() || brush.GetShader()->GetBaked() == nullptr ||
            Rndr::FindBakedEntryPoint(*brush.GetShader()->GetBaked(), Rndr::BakedStage::Compute) == nullptr)
        {
            RNDR_LOG_ERROR("Canvas: Brush '{}' has no compute shader, so its dispatch is skipped", *brush.GetDebugName());
            return;
        }
        if (brush.PrepareBindGroups() != Rndr::ErrorCode::Success)
        {
            return;
        }
        EndPass();
        WGPUComputePassEncoder pass = wgpuCommandEncoderBeginComputePass(m_encoder, nullptr);
        wgpuComputePassEncoderSetPipeline(pass, Web::GetComputePipeline(*brush.GetShader()));
        for (u32 group = 0; group < brush.GetShader()->GetBindGroupCount(); ++group)
        {
            wgpuComputePassEncoderSetBindGroup(pass, group, brush.GetNativeBindGroup(group), 0, nullptr);
        }
        wgpuComputePassEncoderDispatchWorkgroups(pass, group_count_x, group_count_y, group_count_z);
        wgpuComputePassEncoderEnd(pass);
        wgpuComputePassEncoderRelease(pass);
    }

    /**
     * A blit, in regions from the lower-left corner as glBlitFramebuffer takes them. Between regions of one size and one
     * format it is a copy; otherwise it draws the source region over the destination one with the filter. A multi-sample
     * source resolves into the destination, which takes whole targets of one size and one format.
     */
    void Blit(const Canvas::Impl::BlitCommand& c)
    {
        EndPass();
        struct End
        {
            WGPUTexture texture = nullptr;
            WGPUTextureView view = nullptr;
            WGPUTextureFormat format = WGPUTextureFormat_Undefined;
            i32 width = 0;
            i32 height = 0;
            u32 mip_level = 0;
            u32 layer = 0;
            bool multisample = false;
        };
        End source;
        if (c.source.IsValid())
        {
            const Canvas::Texture& texture = c.source.Get();
            const Canvas::TextureDesc& desc = texture.GetDesc();
            if (!texture.IsValid() || desc.type != Canvas::TextureType::Texture2D)
            {
                RNDR_LOG_ERROR("Canvas: A blit takes a valid Texture2D, and '{}' is not one", *texture.GetName());
                return;
            }
            WGPUTextureViewDescriptor view_desc = WGPU_TEXTURE_VIEW_DESCRIPTOR_INIT;
            view_desc.dimension = WGPUTextureViewDimension_2D;
            view_desc.mipLevelCount = 1;
            const WGPUTextureView view = wgpuTextureCreateView(texture.GetNativeHandle(), &view_desc);
            RNDR_LOG_IF_FAILED(m_owned_views.PushBack(view));
            source = {texture.GetNativeHandle(), view, ToWebFormat(desc.format), desc.width, desc.height, 0, 0,
                      desc.sample_count > 1};
        }
        else
        {
            const Canvas::RenderTarget& target = c.source_target.Get();
            if (!target.IsValid() || target.GetColorAttachmentCount() == 0)
            {
                RNDR_LOG_ERROR("Canvas: A blit takes a render target with a color attachment");
                return;
            }
            const Canvas::Texture& texture = target.GetColorAttachment(0);
            source = {texture.GetNativeHandle(),
                      target.GetColorAttachmentView(0),
                      ToWebFormat(texture.GetDesc().format),
                      target.GetWidth(),
                      target.GetHeight(),
                      static_cast<u32>(target.GetColorAttachmentMipLevel(0)),
                      static_cast<u32>(target.GetColorAttachmentLayer(0)),
                      texture.GetDesc().sample_count > 1};
        }

        End destination;
        if (c.destination_target.IsValid())
        {
            const Canvas::RenderTarget& target = c.destination_target.Get();
            if (!target.IsValid() || target.GetColorAttachmentCount() == 0)
            {
                RNDR_LOG_ERROR("Canvas: A blit needs a render target with a color attachment to copy into");
                return;
            }
            const Canvas::Texture& texture = target.GetColorAttachment(0);
            destination = {texture.GetNativeHandle(),
                           target.GetColorAttachmentView(0),
                           ToWebFormat(texture.GetDesc().format),
                           target.GetWidth(),
                           target.GetHeight(),
                           static_cast<u32>(target.GetColorAttachmentMipLevel(0)),
                           static_cast<u32>(target.GetColorAttachmentLayer(0)),
                           texture.GetDesc().sample_count > 1};
        }
        else
        {
            const Canvas::Context& context = c.destination_context.Get();
            WGPUTextureFormat format = WGPUTextureFormat_Undefined;
            WGPUTextureView view = CanvasView(context, format);
            if (view == nullptr)
            {
                return;
            }
            destination = {m_surface_texture, view, format, static_cast<i32>(wgpuTextureGetWidth(m_surface_texture)),
                           static_cast<i32>(wgpuTextureGetHeight(m_surface_texture)), 0, 0};
        }

        if (c.src_width <= 0 || c.src_height <= 0 || c.dst_width <= 0 || c.dst_height <= 0 || c.src_x < 0 || c.src_y < 0 ||
            c.dst_x < 0 || c.dst_y < 0 || c.src_x + c.src_width > source.width || c.src_y + c.src_height > source.height ||
            c.dst_x + c.dst_width > destination.width || c.dst_y + c.dst_height > destination.height)
        {
            RNDR_LOG_ERROR("Canvas: On the web a blit's regions must have a size and lie inside their textures, {}x{} and {}x{}",
                           source.width, source.height, destination.width, destination.height);
            return;
        }
        if (source.texture == destination.texture && source.mip_level == destination.mip_level && source.layer == destination.layer)
        {
            RNDR_LOG_ERROR("Canvas: WebGPU does not blit within one mip level of one layer");
            return;
        }

        if (source.multisample || destination.multisample)
        {
            const bool whole = c.src_x == 0 && c.src_y == 0 && c.dst_x == 0 && c.dst_y == 0 && c.src_width == source.width &&
                               c.src_height == source.height && c.dst_width == destination.width && c.dst_height == destination.height;
            if (!source.multisample || destination.multisample || !whole || source.width != destination.width ||
                source.height != destination.height || source.format != destination.format)
            {
                RNDR_LOG_ERROR("Canvas: On the web a multi-sample blit resolves a whole target into a single-sample one of its "
                               "size and format, {}x{} into {}x{}",
                               source.width, source.height, destination.width, destination.height);
                return;
            }
            WGPURenderPassColorAttachment attachment = WGPU_RENDER_PASS_COLOR_ATTACHMENT_INIT;
            attachment.view = source.view;
            attachment.resolveTarget = destination.view;
            attachment.loadOp = WGPULoadOp_Load;
            attachment.storeOp = WGPUStoreOp_Store;
            WGPURenderPassDescriptor pass_desc = WGPU_RENDER_PASS_DESCRIPTOR_INIT;
            pass_desc.colorAttachmentCount = 1;
            pass_desc.colorAttachments = &attachment;
            WGPURenderPassEncoder pass = wgpuCommandEncoderBeginRenderPass(m_encoder, &pass_desc);
            wgpuRenderPassEncoderEnd(pass);
            wgpuRenderPassEncoderRelease(pass);
            return;
        }

        // Rows from the top, as WebGPU counts them, of regions given from the bottom.
        const i32 source_top = source.height - c.src_y - c.src_height;
        const i32 destination_top = destination.height - c.dst_y - c.dst_height;
        if (c.src_width == c.dst_width && c.src_height == c.dst_height && source.format == destination.format)
        {
            WGPUTexelCopyTextureInfo from = WGPU_TEXEL_COPY_TEXTURE_INFO_INIT;
            from.texture = source.texture;
            from.mipLevel = source.mip_level;
            from.origin = WGPUOrigin3D{static_cast<u32>(c.src_x), static_cast<u32>(source_top), source.layer};
            WGPUTexelCopyTextureInfo to = WGPU_TEXEL_COPY_TEXTURE_INFO_INIT;
            to.texture = destination.texture;
            to.mipLevel = destination.mip_level;
            to.origin = WGPUOrigin3D{static_cast<u32>(c.dst_x), static_cast<u32>(destination_top), destination.layer};
            const WGPUExtent3D extent{static_cast<u32>(c.src_width), static_cast<u32>(c.src_height), 1};
            wgpuCommandEncoderCopyTextureToTexture(m_encoder, &from, &to, &extent);
            return;
        }
        if (source.format == WGPUTextureFormat_R32Float || source.format == WGPUTextureFormat_RG32Float ||
            source.format == WGPUTextureFormat_RGBA32Float)
        {
            RNDR_LOG_ERROR("Canvas: WebGPU does not filter 32-bit floats, so they blit only between regions of one size and format");
            return;
        }
        Web::BlitRegion region;
        region.u0 = static_cast<float>(c.src_x) / static_cast<float>(source.width);
        region.v0 = static_cast<float>(source_top) / static_cast<float>(source.height);
        region.u1 = static_cast<float>(c.src_x + c.src_width) / static_cast<float>(source.width);
        region.v1 = static_cast<float>(source_top + c.src_height) / static_cast<float>(source.height);
        region.x = static_cast<u32>(c.dst_x);
        region.y = static_cast<u32>(destination_top);
        region.width = static_cast<u32>(c.dst_width);
        region.height = static_cast<u32>(c.dst_height);
        Web::RecordBlit(m_encoder, source.view, destination.view, destination.format, c.filter, region);
    }

private:
    struct PendingClear
    {
        bool clear_color = false;
        bool clear_depth = false;
        bool clear_stencil = false;
        Rndr::Vector4f color = {0, 0, 0, 1};
        Rndr::f32 depth = 1.0f;
        i32 stencil = 0;
    };

    void ResetViewport()
    {
        m_viewport_x = 0;
        m_viewport_y = 0;
        m_viewport_width = m_target.width;
        m_viewport_height = m_target.height;
        m_viewport_valid = true;
    }

    void ApplyViewport()
    {
        if (m_pass != nullptr && m_viewport_valid)
        {
            wgpuRenderPassEncoderSetViewport(m_pass, static_cast<float>(m_viewport_x), static_cast<float>(m_viewport_y),
                                             static_cast<float>(m_viewport_width), static_cast<float>(m_viewport_height), 0.0f, 1.0f);
        }
    }

    /** The brush's scissor, from the lower-left corner as OpenGL takes it, cut to the target, or the whole target. */
    void ApplyScissor(const Canvas::BrushDesc& desc)
    {
        i32 left = 0;
        i32 top = 0;
        i32 right = m_target.width;
        i32 bottom = m_target.height;
        if (desc.scissor_test)
        {
            const i32 scissor_top = m_target.height - desc.scissor_y - desc.scissor_height;
            left = desc.scissor_x > 0 ? desc.scissor_x : 0;
            top = scissor_top > 0 ? scissor_top : 0;
            right = desc.scissor_x + desc.scissor_width < m_target.width ? desc.scissor_x + desc.scissor_width : m_target.width;
            bottom = scissor_top + desc.scissor_height < m_target.height ? scissor_top + desc.scissor_height : m_target.height;
            right = right > left ? right : left;
            bottom = bottom > top ? bottom : top;
        }
        wgpuRenderPassEncoderSetScissorRect(m_pass, static_cast<u32>(left), static_cast<u32>(top), static_cast<u32>(right - left),
                                            static_cast<u32>(bottom - top));
    }

    WGPURenderPipeline GetPipeline(const Canvas::Brush& brush, const Canvas::Mesh& mesh)
    {
        const Canvas::BrushDesc& desc = brush.GetDesc();
        const Canvas::VertexLayout& layout = mesh.GetVertexLayout();
        if (layout.GetAttributeCount() > Web::k_max_vertex_attributes)
        {
            RNDR_LOG_ERROR("Canvas: A mesh has {} vertex attributes, more than the {} the web Canvas takes", layout.GetAttributeCount(),
                           Web::k_max_vertex_attributes);
            return nullptr;
        }
        Web::PipelineKey key;
        std::memset(&key, 0, sizeof(key));
        key.module = brush.GetShader()->GetNativeModule();
        key.blend_mode = desc.blend_mode;
        key.depth_test = desc.depth_test;
        key.depth_write = desc.depth_write;
        key.depth_compare = desc.depth_compare;
        key.cull_mode = desc.cull_mode;
        key.winding_order = desc.winding_order;
        key.depth_bias_factor = desc.depth_bias_factor;
        key.depth_bias_units = desc.depth_bias_units;
        key.vertex_stride = layout.GetStride();
        key.attribute_count = layout.GetAttributeCount();
        for (u32 i = 0; i < key.attribute_count; ++i)
        {
            key.attributes[i] = layout.GetAttribute(i).format;
        }
        key.color_count = m_target.color_count;
        for (u32 i = 0; i < key.color_count; ++i)
        {
            key.color_formats[i] = m_target.color_formats[i];
        }
        key.depth_format = m_target.depth_format;
        key.sample_count = m_target.sample_count;

        WGPURenderPipeline pipeline = Web::FindPipeline(key);
        if (pipeline == nullptr)
        {
            Canvas::WebRenderPipeline created(CreatePipeline(key, *brush.GetShader(), mesh));
            pipeline = created.Get();
            Web::AddPipeline(key, std::move(created));
        }
        return pipeline;
    }

    void BeginPass()
    {
        if (m_pass != nullptr)
        {
            return;
        }
        WGPURenderPassColorAttachment colors[Web::k_max_color_targets];
        for (u32 i = 0; i < m_target.color_count; ++i)
        {
            colors[i] = WGPU_RENDER_PASS_COLOR_ATTACHMENT_INIT;
            colors[i].view = m_target.color_views[i];
            colors[i].loadOp = m_clear.clear_color ? WGPULoadOp_Clear : WGPULoadOp_Load;
            colors[i].storeOp = WGPUStoreOp_Store;
            colors[i].clearValue = WGPUColor{static_cast<double>(m_clear.color.x), static_cast<double>(m_clear.color.y),
                                         static_cast<double>(m_clear.color.z), static_cast<double>(m_clear.color.w)};
        }
        WGPURenderPassDepthStencilAttachment depth = WGPU_RENDER_PASS_DEPTH_STENCIL_ATTACHMENT_INIT;
        depth.view = m_target.depth_view;
        depth.depthLoadOp = m_clear.clear_depth ? WGPULoadOp_Clear : WGPULoadOp_Load;
        depth.depthStoreOp = WGPUStoreOp_Store;
        depth.depthClearValue = m_clear.depth;
        // Only a format with stencil takes stencil operations at all.
        if (m_target.depth_format == WGPUTextureFormat_Depth24PlusStencil8)
        {
            depth.stencilLoadOp = m_clear.clear_stencil ? WGPULoadOp_Clear : WGPULoadOp_Load;
            depth.stencilStoreOp = WGPUStoreOp_Store;
            depth.stencilClearValue = static_cast<u32>(m_clear.stencil);
        }
        WGPURenderPassDescriptor desc = WGPU_RENDER_PASS_DESCRIPTOR_INIT;
        desc.colorAttachmentCount = m_target.color_count;
        desc.colorAttachments = colors;
        desc.depthStencilAttachment = m_target.depth_view != nullptr ? &depth : nullptr;
        m_pass = wgpuCommandEncoderBeginRenderPass(m_encoder, &desc);
        m_clear = PendingClear{};
        ApplyViewport();
    }

    /** End the open pass. A clear with no draw after it still clears, in a pass of its own. */
    void EndPass()
    {
        if (m_pass == nullptr && m_target.valid && (m_clear.clear_color || m_clear.clear_depth || m_clear.clear_stencil))
        {
            BeginPass();
        }
        if (m_pass != nullptr)
        {
            wgpuRenderPassEncoderEnd(m_pass);
            wgpuRenderPassEncoderRelease(m_pass);
            m_pass = nullptr;
        }
        m_clear = PendingClear{};
    }

    WGPUCommandEncoder m_encoder = nullptr;
    WGPURenderPassEncoder m_pass = nullptr;
    WGPUTexture m_surface_texture = nullptr;
    Opal::DynamicArray<WGPUTextureView> m_owned_views;
    Target m_target;
    PendingClear m_clear;
    i32 m_viewport_x = 0;
    i32 m_viewport_y = 0;
    i32 m_viewport_width = 0;
    i32 m_viewport_height = 0;
    bool m_viewport_valid = false;
};

Canvas::Impl::BlitCommand MakeBlit(i32 src_x, i32 src_y, i32 src_width, i32 src_height, i32 dst_x, i32 dst_y, i32 dst_width,
                                   i32 dst_height, Canvas::TextureFilter filter)
{
    Canvas::Impl::BlitCommand cmd;
    cmd.src_x = src_x;
    cmd.src_y = src_y;
    cmd.src_width = src_width;
    cmd.src_height = src_height;
    cmd.dst_x = dst_x;
    cmd.dst_y = dst_y;
    cmd.dst_width = dst_width;
    cmd.dst_height = dst_height;
    cmd.filter = filter;
    return cmd;
}

}  // namespace

void Rndr::Canvas::DrawList::Blit(const Texture& source, const RenderTarget& destination, TextureFilter filter)
{
    Blit(source, 0, 0, source.GetDesc().width, source.GetDesc().height, destination, 0, 0, destination.GetWidth(),
         destination.GetHeight(), filter);
}

void Rndr::Canvas::DrawList::Blit(const Texture& source, i32 src_x, i32 src_y, i32 src_width, i32 src_height, const RenderTarget& destination,
                                  i32 dst_x, i32 dst_y, i32 dst_width, i32 dst_height, TextureFilter filter)
{
    Impl::BlitCommand cmd = MakeBlit(src_x, src_y, src_width, src_height, dst_x, dst_y, dst_width, dst_height, filter);
    cmd.source = &source;
    cmd.destination_target = &destination;
    RNDR_LOG_IF_FAILED(m_commands.PushBack(std::move(cmd)));
}

void Rndr::Canvas::DrawList::Blit(const RenderTarget& source, const RenderTarget& destination, TextureFilter filter)
{
    Blit(source, 0, 0, source.GetWidth(), source.GetHeight(), destination, 0, 0, destination.GetWidth(), destination.GetHeight(),
         filter);
}

void Rndr::Canvas::DrawList::Blit(const RenderTarget& source, i32 src_x, i32 src_y, i32 src_width, i32 src_height,
                                  const RenderTarget& destination, i32 dst_x, i32 dst_y, i32 dst_width, i32 dst_height,
                                  TextureFilter filter)
{
    Impl::BlitCommand cmd = MakeBlit(src_x, src_y, src_width, src_height, dst_x, dst_y, dst_width, dst_height, filter);
    cmd.source_target = &source;
    cmd.destination_target = &destination;
    RNDR_LOG_IF_FAILED(m_commands.PushBack(std::move(cmd)));
}

void Rndr::Canvas::DrawList::Blit(const Texture& source, const Context& destination, TextureFilter filter)
{
    Blit(source, 0, 0, source.GetDesc().width, source.GetDesc().height, destination, 0, 0, destination.GetWidth(),
         destination.GetHeight(), filter);
}

void Rndr::Canvas::DrawList::Blit(const Texture& source, i32 src_x, i32 src_y, i32 src_width, i32 src_height, const Context& destination,
                                  i32 dst_x, i32 dst_y, i32 dst_width, i32 dst_height, TextureFilter filter)
{
    Impl::BlitCommand cmd = MakeBlit(src_x, src_y, src_width, src_height, dst_x, dst_y, dst_width, dst_height, filter);
    cmd.source = &source;
    cmd.destination_context = &destination;
    RNDR_LOG_IF_FAILED(m_commands.PushBack(std::move(cmd)));
}

void Rndr::Canvas::DrawList::Blit(const RenderTarget& source, const Context& destination, TextureFilter filter)
{
    Blit(source, 0, 0, source.GetWidth(), source.GetHeight(), destination, 0, 0, destination.GetWidth(), destination.GetHeight(),
         filter);
}

void Rndr::Canvas::DrawList::Blit(const RenderTarget& source, i32 src_x, i32 src_y, i32 src_width, i32 src_height, const Context& destination,
                                  i32 dst_x, i32 dst_y, i32 dst_width, i32 dst_height, TextureFilter filter)
{
    Impl::BlitCommand cmd = MakeBlit(src_x, src_y, src_width, src_height, dst_x, dst_y, dst_width, dst_height, filter);
    cmd.source_target = &source;
    cmd.destination_context = &destination;
    RNDR_LOG_IF_FAILED(m_commands.PushBack(std::move(cmd)));
}

void Rndr::Canvas::DrawList::WriteTimestamp(TimestampQuery&)
{
    RNDR_LOG_ERROR("Canvas: WebGPU's timestamp queries are an optional feature the web Canvas does not ask for; time on the CPU instead");
}

void Rndr::Canvas::DrawList::Execute()
{
    RNDR_CPU_EVENT_SCOPED("Canvas::DrawList::Execute");
    if (Web::RequireDevice("DrawList::Execute") != ErrorCode::Success)
    {
        m_commands.Clear();
        return;
    }
    {
        Executor executor;
        for (u64 i = 0; i < m_commands.GetSize(); ++i)
        {
            m_commands[i]->Visit(Opal::Overloaded{
                [&executor](const Impl::SetViewportCommand& c) { executor.SetViewport(c.x, c.y, c.width, c.height); },
                [&executor](const Impl::SetRenderTargetCommand& c) { executor.SetTarget(c.target.Get()); },
                [&executor](const Impl::SetContextCommand& c) { executor.SetTarget(c.context.Get()); },
                [&executor](const Impl::DrawMeshCommand& c) { executor.Draw(c.mesh.Get(), c.brush.Get(), 1); },
                [&executor](const Impl::DrawMeshInstancedCommand& c) { executor.Draw(c.mesh.Get(), c.brush.Get(), c.instance_count); },
                [&executor](const Impl::DispatchCommand& c)
                { executor.Dispatch(*c.brush, c.group_count_x, c.group_count_y, c.group_count_z); },
                [&executor](const Impl::ClearCommand& c) { executor.Clear(c); },
                [&executor](const Impl::BlitCommand& c) { executor.Blit(c); },
                [](const Impl::BlitTargetCommand&) {},
                [](const Impl::WriteTimestampCommand&) {},
                [&executor](const Impl::BeginEventCommand& c) { executor.PushGroup(c.event_name); },
                [&executor](const Impl::EndEventCommand&) { executor.PopGroup(); }});
        }
        // The executor submits what it recorded as it goes out of scope.
    }
    m_commands.Clear();
}
