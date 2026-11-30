#include "rndr/canvas/shader.hpp"

#include <cstring>

#include "canvas/web/device.hpp"
#include "rndr/log.hpp"
#include "rndr/trace.hpp"

namespace
{

using Rndr::u32;
using Rndr::u64;

Rndr::Canvas::Attrib AttribFromName(const char* name)
{
    if (std::strcmp(name, "position") == 0 || std::strcmp(name, "pos") == 0)
    {
        return Rndr::Canvas::Attrib::Position;
    }
    if (std::strcmp(name, "normal") == 0 || std::strcmp(name, "norm") == 0)
    {
        return Rndr::Canvas::Attrib::Normal;
    }
    if (std::strcmp(name, "uv") == 0 || std::strcmp(name, "texcoord") == 0 || std::strcmp(name, "texCoord") == 0 ||
        std::strcmp(name, "tex_coord") == 0)
    {
        return Rndr::Canvas::Attrib::UV;
    }
    if (std::strcmp(name, "color") == 0 || std::strcmp(name, "col") == 0)
    {
        return Rndr::Canvas::Attrib::Color;
    }
    if (std::strcmp(name, "tangent") == 0 || std::strcmp(name, "tan") == 0)
    {
        return Rndr::Canvas::Attrib::Tangent;
    }
    return Rndr::Canvas::Attrib::EnumCount;
}

Rndr::Canvas::Format FormatFromVertexInput(const Rndr::BakedVertexInput& input)
{
    constexpr Rndr::Canvas::Format k_float[] = {Rndr::Canvas::Format::Float1, Rndr::Canvas::Format::Float2, Rndr::Canvas::Format::Float3,
                                                Rndr::Canvas::Format::Float4};
    constexpr Rndr::Canvas::Format k_int[] = {Rndr::Canvas::Format::Int1, Rndr::Canvas::Format::Int2, Rndr::Canvas::Format::Int3,
                                              Rndr::Canvas::Format::Int4};
    if (input.component_count < 1 || input.component_count > 4)
    {
        return Rndr::Canvas::Format::EnumCount;
    }
    switch (input.scalar_type)
    {
        case Rndr::BakedScalarType::Float32:
            return k_float[input.component_count - 1];
        case Rndr::BakedScalarType::Int32:
            return k_int[input.component_count - 1];
        default:
            return Rndr::Canvas::Format::EnumCount;
    }
}

WGPUShaderStage ToWebVisibility(u32 stages)
{
    WGPUShaderStage visibility = WGPUShaderStage_None;
    if ((stages & Rndr::k_baked_stage_vertex) != 0)
    {
        visibility |= WGPUShaderStage_Vertex;
    }
    if ((stages & Rndr::k_baked_stage_fragment) != 0)
    {
        visibility |= WGPUShaderStage_Fragment;
    }
    if ((stages & Rndr::k_baked_stage_compute) != 0)
    {
        visibility |= WGPUShaderStage_Compute;
    }
    return visibility;
}

WGPUTextureViewDimension ToWebViewDimension(Rndr::BakedTextureShape shape)
{
    switch (shape)
    {
        case Rndr::BakedTextureShape::Texture1D:
            return WGPUTextureViewDimension_1D;
        case Rndr::BakedTextureShape::Texture3D:
            return WGPUTextureViewDimension_3D;
        case Rndr::BakedTextureShape::TextureCube:
            return WGPUTextureViewDimension_Cube;
        default:
            return WGPUTextureViewDimension_2D;
    }
}

WGPUBindGroupLayoutEntry ToLayoutEntry(const Rndr::BakedBinding& binding)
{
    WGPUBindGroupLayoutEntry entry = WGPU_BIND_GROUP_LAYOUT_ENTRY_INIT;
    entry.binding = binding.binding;
    entry.visibility = ToWebVisibility(binding.stages);
    switch (binding.kind)
    {
        case Rndr::BakedBindingKind::UniformBuffer:
            entry.buffer.type = WGPUBufferBindingType_Uniform;
            entry.buffer.minBindingSize = binding.min_size;
            break;
        case Rndr::BakedBindingKind::ReadOnlyStorageBuffer:
            entry.buffer.type = WGPUBufferBindingType_ReadOnlyStorage;
            entry.buffer.minBindingSize = binding.min_size;
            break;
        case Rndr::BakedBindingKind::StorageBuffer:
            entry.buffer.type = WGPUBufferBindingType_Storage;
            entry.buffer.minBindingSize = binding.min_size;
            break;
        case Rndr::BakedBindingKind::Texture:
            entry.texture.sampleType = WGPUTextureSampleType_Float;
            entry.texture.viewDimension = ToWebViewDimension(binding.texture_shape);
            break;
        case Rndr::BakedBindingKind::Sampler:
            entry.sampler.type = WGPUSamplerBindingType_Filtering;
            break;
    }
    return entry;
}

}  // namespace

Opal::Expected<Rndr::Canvas::Shader, Rndr::ErrorCode> Rndr::Canvas::Shader::FromBaked(const BakedShader& baked, Opal::StringViewUtf8 debug_name_view)
{
    OPAL_TRY_LET(Opal::StringUtf8 debug_name, debug_name_view.ToString());
    RNDR_CPU_EVENT_SCOPED("Canvas::Shader::FromBaked");
    using ResultType = Opal::Expected<Shader, ErrorCode>;

    RNDR_CANVAS_CHECK_EXPECTED(Web::RequireDevice("A shader"), ResultType);
    if (baked.code == nullptr || baked.code_size == 0)
    {
        RNDR_LOG_ERROR("Canvas: The baked shader '{}' has no code", *debug_name);
        return ResultType(ErrorCode::InvalidArgument);
    }
    const bool is_graphics = FindBakedEntryPoint(baked, BakedStage::Vertex) != nullptr &&
                             FindBakedEntryPoint(baked, BakedStage::Fragment) != nullptr;
    const bool is_compute = FindBakedEntryPoint(baked, BakedStage::Compute) != nullptr;
    if (!is_graphics && !is_compute)
    {
        RNDR_LOG_ERROR("Canvas: The baked shader '{}' has neither a vertex and a fragment entry point nor a compute one", *debug_name);
        return ResultType(ErrorCode::InvalidArgument);
    }

    Shader shader;
    shader.m_baked = &baked;
    shader.m_debug_name = std::move(debug_name);
    if (is_graphics)
    {
        for (u64 i = 0; i < baked.vertex_input_count; ++i)
        {
            const BakedVertexInput& input = baked.vertex_inputs[i];
            const Attrib attrib = AttribFromName(input.name);
            const Format format = FormatFromVertexInput(input);
            if (attrib == Attrib::EnumCount || format == Format::EnumCount)
            {
                RNDR_LOG_ERROR("Canvas: Cannot map vertex attribute '{}' to a known Attrib semantic and format", input.name);
                return ResultType(ErrorCode::ShaderCompilationError);
            }
            shader.m_vertex_layout.Add(attrib, format);
        }
    }
    shader.m_num_threads.x = baked.num_threads_x;
    shader.m_num_threads.y = baked.num_threads_y;
    shader.m_num_threads.z = baked.num_threads_z;

    WGPUShaderSourceWGSL wgsl = WGPU_SHADER_SOURCE_WGSL_INIT;
    wgsl.code = WGPUStringView{baked.code, baked.code_size};
    WGPUShaderModuleDescriptor module_desc = WGPU_SHADER_MODULE_DESCRIPTOR_INIT;
    module_desc.nextInChain = &wgsl.chain;
    module_desc.label = Web::ToStringView(shader.m_debug_name);
    shader.m_module.Reset(wgpuDeviceCreateShaderModule(Web::GetDevice(), &module_desc));

    // A layout per group, entry for entry from the binding table, which is sorted by group and binding.
    u32 group_count = 0;
    for (u64 i = 0; i < baked.binding_count; ++i)
    {
        group_count = baked.bindings[i].group + 1 > group_count ? baked.bindings[i].group + 1 : group_count;
    }
    Opal::DynamicArray<WGPUBindGroupLayout> raw_layouts;
    for (u32 group = 0; group < group_count; ++group)
    {
        Opal::DynamicArray<WGPUBindGroupLayoutEntry> entries;
        for (u64 i = 0; i < baked.binding_count; ++i)
        {
            if (baked.bindings[i].group == group)
            {
                OPAL_TRY(entries.PushBack(ToLayoutEntry(baked.bindings[i])));
            }
        }
        WGPUBindGroupLayoutDescriptor layout_desc = WGPU_BIND_GROUP_LAYOUT_DESCRIPTOR_INIT;
        layout_desc.label = module_desc.label;
        layout_desc.entryCount = entries.GetSize();
        layout_desc.entries = entries.GetData();
        OPAL_TRY(shader.m_bind_group_layouts.PushBack(WebBindGroupLayout(wgpuDeviceCreateBindGroupLayout(Web::GetDevice(), &layout_desc))));
        OPAL_TRY(raw_layouts.PushBack(shader.m_bind_group_layouts.Back()->Get()));
    }
    WGPUPipelineLayoutDescriptor pipeline_layout_desc = WGPU_PIPELINE_LAYOUT_DESCRIPTOR_INIT;
    pipeline_layout_desc.label = module_desc.label;
    pipeline_layout_desc.bindGroupLayoutCount = raw_layouts.GetSize();
    pipeline_layout_desc.bindGroupLayouts = raw_layouts.GetData();
    shader.m_pipeline_layout.Reset(wgpuDeviceCreatePipelineLayout(Web::GetDevice(), &pipeline_layout_desc));
    return ResultType(std::move(shader));
}

Rndr::Canvas::Shader::~Shader()
{
    Destroy();
}

Rndr::Canvas::Shader::Shader(Shader&& other) noexcept
    : m_baked(other.m_baked),
      m_module(std::move(other.m_module)),
      m_bind_group_layouts(std::move(other.m_bind_group_layouts)),
      m_pipeline_layout(std::move(other.m_pipeline_layout)),
      m_debug_name(std::move(other.m_debug_name)),
      m_vertex_layout(std::move(other.m_vertex_layout)),
      m_num_threads(other.m_num_threads)
{
    other.m_baked = nullptr;
    other.m_num_threads = {};
}

Rndr::Canvas::Shader& Rndr::Canvas::Shader::operator=(Shader&& other) noexcept
{
    if (this != &other)
    {
        Destroy();
        m_baked = other.m_baked;
        m_module = std::move(other.m_module);
        m_bind_group_layouts = std::move(other.m_bind_group_layouts);
        m_pipeline_layout = std::move(other.m_pipeline_layout);
        m_debug_name = std::move(other.m_debug_name);
        m_vertex_layout = std::move(other.m_vertex_layout);
        m_num_threads = other.m_num_threads;
        other.m_baked = nullptr;
        other.m_num_threads = {};
    }
    return *this;
}

Opal::Expected<Rndr::Canvas::Shader, Rndr::ErrorCode> Rndr::Canvas::Shader::Clone() const
{
    if (!IsValid())
    {
        RNDR_LOG_ERROR("Canvas: Cannot clone an invalid shader");
        return Opal::Expected<Shader, ErrorCode>(ErrorCode::InvalidArgument);
    }
    return FromBaked(*m_baked, m_debug_name);
}

void Rndr::Canvas::Shader::Destroy()
{
    if (m_module.IsValid())
    {
        // The pipelines made from this module would otherwise outlive it in the cache, and a later module at the
        // same address would find them.
        Web::ForgetPipelines(m_module.Get());
    }
    m_pipeline_layout.Reset();
    m_bind_group_layouts.Clear();
    m_module.Reset();
    m_baked = nullptr;
    m_vertex_layout = VertexLayout();
    m_num_threads = {};
}

bool Rndr::Canvas::Shader::IsValid() const
{
    return m_module.IsValid();
}

const Rndr::BakedShader* Rndr::Canvas::Shader::GetBaked() const
{
    return m_baked;
}

WGPUShaderModule Rndr::Canvas::Shader::GetNativeModule() const
{
    return m_module.Get();
}

WGPUPipelineLayout Rndr::Canvas::Shader::GetNativePipelineLayout() const
{
    return m_pipeline_layout.Get();
}

Rndr::u32 Rndr::Canvas::Shader::GetBindGroupCount() const
{
    return static_cast<u32>(m_bind_group_layouts.GetSize());
}

WGPUBindGroupLayout Rndr::Canvas::Shader::GetNativeBindGroupLayout(u32 group) const
{
    return group < m_bind_group_layouts.GetSize() ? m_bind_group_layouts[group]->Get() : nullptr;
}

const Rndr::Canvas::VertexLayout& Rndr::Canvas::Shader::GetVertexLayout() const
{
    return m_vertex_layout;
}

const Rndr::NumThreads& Rndr::Canvas::Shader::GetNumThreads() const
{
    return m_num_threads;
}
