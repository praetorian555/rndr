#include "rndr/canvas/brush.hpp"

#include <cstring>

#include "opal/container/in-place-string.h"

#include "canvas/web/device.hpp"
#include "rndr/canvas/shader.hpp"
#include "rndr/canvas/texture.hpp"
#include "rndr/log.hpp"

namespace
{

const char* KindName(Rndr::BakedBindingKind kind)
{
    switch (kind)
    {
        case Rndr::BakedBindingKind::UniformBuffer:
            return "a uniform buffer";
        case Rndr::BakedBindingKind::ReadOnlyStorageBuffer:
        case Rndr::BakedBindingKind::StorageBuffer:
            return "a storage buffer";
        case Rndr::BakedBindingKind::Texture:
            return "a texture";
        case Rndr::BakedBindingKind::Sampler:
        default:
            return "a sampler";
    }
}

bool TextureFitsShape(const Rndr::Canvas::TextureDesc& desc, Rndr::BakedTextureShape shape)
{
    switch (shape)
    {
        case Rndr::BakedTextureShape::TextureCube:
            return desc.type == Rndr::Canvas::TextureType::CubeMap;
        case Rndr::BakedTextureShape::Texture2D:
            return desc.type == Rndr::Canvas::TextureType::Texture2D;
        default:
            return false;
    }
}

}  // namespace

Rndr::Canvas::Brush::Brush(const BrushDesc& desc) : m_desc(desc) {}

Rndr::Canvas::Brush::Brush(const BrushDesc& desc, Opal::StringViewUtf8 debug_name)
    : m_debug_name(debug_name.ToString().GetValue()), m_desc(desc)
{
}

Rndr::Canvas::Brush::~Brush() = default;

Rndr::Canvas::Brush::Brush(Brush&& other) noexcept
    : m_debug_name(std::move(other.m_debug_name)),
      m_shader(other.m_shader),
      m_desc(other.m_desc),
      m_web_bindings(std::move(other.m_web_bindings)),
      m_web_groups(std::move(other.m_web_groups))
{
    other.m_shader = nullptr;
    other.m_desc = {};
}

Rndr::Canvas::Brush& Rndr::Canvas::Brush::operator=(Brush&& other) noexcept
{
    if (this != &other)
    {
        m_debug_name = std::move(other.m_debug_name);
        m_shader = other.m_shader;
        m_desc = other.m_desc;
        m_web_bindings = std::move(other.m_web_bindings);
        m_web_groups = std::move(other.m_web_groups);
        other.m_shader = nullptr;
        other.m_desc = {};
    }
    return *this;
}

Opal::Expected<Rndr::Canvas::Brush, Rndr::ErrorCode> Rndr::Canvas::Brush::Clone() const
{
    using ResultType = Opal::Expected<Brush, ErrorCode>;
    Brush clone(m_desc);
    OPAL_TRY_LET(clone.m_debug_name, m_debug_name.Clone());
    if (m_shader == nullptr)
    {
        return ResultType(std::move(clone));
    }
    RNDR_CANVAS_CHECK_EXPECTED(clone.SetShader(*m_shader), ResultType);
    for (u64 i = 0; i < m_web_bindings.GetSize(); ++i)
    {
        const WebBinding& source = *m_web_bindings[i];
        WebBinding& target = *clone.m_web_bindings[i];
        target.buffer = source.buffer;
        target.texture = source.texture;
        if (!source.staging.IsEmpty())
        {
            std::memcpy(target.staging.GetData(), source.staging.GetData(), source.staging.GetSize());
            // The clone's buffer is new and zeroed, so what the source wrote has to be written again.
            target.dirty = true;
        }
    }
    return ResultType(std::move(clone));
}

Rndr::ErrorCode Rndr::Canvas::Brush::SetShader(const Shader& shader)
{
    m_shader = &shader;
    m_web_bindings.Clear();
    m_web_groups.Clear();
    const BakedShader* baked = shader.GetBaked();
    if (baked == nullptr)
    {
        RNDR_LOG_ERROR("Canvas: A brush needs a shader made with Shader::FromBaked");
        return ErrorCode::InvalidArgument;
    }
    for (u64 i = 0; i < baked->binding_count; ++i)
    {
        const BakedBinding& binding = baked->bindings[i];
        WebBinding web_binding;
        if (binding.kind == BakedBindingKind::UniformBuffer)
        {
            Opal::InPlaceStringUtf8<128> buffer_name;
            (void)Opal::AppendFormat(buffer_name, "{} - {}", m_debug_name, binding.name);
            auto buffer = Buffer::Create(BufferUsage::Uniform, binding.min_size, 0, {}, buffer_name.GetView());
            RNDR_CANVAS_CHECK(buffer.GetErrorOr(ErrorCode::Success));
            web_binding.uniform = std::move(buffer.GetValue());
            OPAL_TRY(web_binding.staging.Resize(binding.min_size));
            std::memset(web_binding.staging.GetData(), 0, binding.min_size);
        }
        OPAL_TRY(m_web_bindings.PushBack(std::move(web_binding)));
    }
    for (u32 group = 0; group < shader.GetBindGroupCount(); ++group)
    {
        OPAL_TRY(m_web_groups.PushBack(WebGroup{}));
    }
    return ErrorCode::Success;
}

const Rndr::Canvas::Shader* Rndr::Canvas::Brush::GetShader() const
{
    return m_shader;
}

void Rndr::Canvas::Brush::SetBlendMode(BlendMode mode)
{
    m_desc.blend_mode = mode;
}

void Rndr::Canvas::Brush::SetDepthTest(bool enabled)
{
    m_desc.depth_test = enabled;
}

void Rndr::Canvas::Brush::SetDepthWrite(bool enabled)
{
    m_desc.depth_write = enabled;
}

void Rndr::Canvas::Brush::SetDepthCompare(CompareFunc func)
{
    m_desc.depth_compare = func;
}

void Rndr::Canvas::Brush::SetCullMode(CullMode mode)
{
    m_desc.cull_mode = mode;
}

void Rndr::Canvas::Brush::SetWindingOrder(WindingOrder order)
{
    m_desc.winding_order = order;
}

void Rndr::Canvas::Brush::SetFillMode(FillMode mode)
{
    if (mode == FillMode::Wireframe)
    {
        RNDR_LOG_ERROR("Canvas: WebGPU has no wireframe fill, so draws with this brush are skipped; draw lines as geometry instead");
    }
    m_desc.fill_mode = mode;
}

void Rndr::Canvas::Brush::SetDepthBias(f32 factor, f32 units)
{
    m_desc.depth_bias_factor = factor;
    m_desc.depth_bias_units = units;
}

void Rndr::Canvas::Brush::SetScissorTest(bool enabled)
{
    m_desc.scissor_test = enabled;
}

Rndr::ErrorCode Rndr::Canvas::Brush::SetScissor(i32 x, i32 y, i32 width, i32 height)
{
    if (width < 0 || height < 0)
    {
        RNDR_LOG_ERROR("Canvas: Scissor width and height must be non-negative");
        return ErrorCode::InvalidArgument;
    }
    m_desc.scissor_x = x;
    m_desc.scissor_y = y;
    m_desc.scissor_width = width;
    m_desc.scissor_height = height;
    return ErrorCode::Success;
}

const Rndr::Canvas::BrushDesc& Rndr::Canvas::Brush::GetDesc() const
{
    return m_desc;
}

const Opal::StringUtf8& Rndr::Canvas::Brush::GetDebugName() const
{
    return m_debug_name;
}

bool Rndr::Canvas::Brush::IsValid() const
{
    return m_shader != nullptr;
}

Rndr::i64 Rndr::Canvas::Brush::FindBinding(u32 group, u32 binding, const char* what) const
{
    if (m_shader == nullptr || m_shader->GetBaked() == nullptr)
    {
        RNDR_LOG_ERROR("Canvas: Brush '{}' has no shader to bind {} to", *m_debug_name, what);
        return -1;
    }
    const BakedShader& baked = *m_shader->GetBaked();
    for (u64 i = 0; i < baked.binding_count; ++i)
    {
        if (baked.bindings[i].group == group && baked.bindings[i].binding == binding)
        {
            return static_cast<i64>(i);
        }
    }
    RNDR_LOG_ERROR("Canvas: Brush '{}' has no binding {} in group {} to bind {} to; is the slot from another shader?", *m_debug_name,
                   binding, group, what);
    return -1;
}

Rndr::ErrorCode Rndr::Canvas::Brush::SetUniformBytes(u32 group, u32 binding, const void* data, u64 size)
{
    const i64 index = FindBinding(group, binding, "a uniform");
    if (index < 0)
    {
        return ErrorCode::InvalidArgument;
    }
    const BakedBinding& baked = m_shader->GetBaked()->bindings[index];
    if (baked.kind != BakedBindingKind::UniformBuffer || baked.min_size != size)
    {
        RNDR_LOG_ERROR("Canvas: '{}' is {} of {} bytes, not a uniform buffer of {}", baked.name, KindName(baked.kind), baked.min_size, size);
        return ErrorCode::InvalidArgument;
    }
    WebBinding& web_binding = *m_web_bindings[static_cast<u64>(index)];
    std::memcpy(web_binding.staging.GetData(), data, size);
    web_binding.dirty = true;
    return ErrorCode::Success;
}

Rndr::ErrorCode Rndr::Canvas::Brush::SetStorageBuffer(u32 group, u32 binding, const Buffer& buffer, u64 element_size)
{
    const i64 index = FindBinding(group, binding, "a storage buffer");
    if (index < 0)
    {
        return ErrorCode::InvalidArgument;
    }
    const BakedBinding& baked = m_shader->GetBaked()->bindings[index];
    if (baked.kind != BakedBindingKind::StorageBuffer && baked.kind != BakedBindingKind::ReadOnlyStorageBuffer)
    {
        RNDR_LOG_ERROR("Canvas: '{}' is {}, not a storage buffer", baked.name, KindName(baked.kind));
        return ErrorCode::InvalidArgument;
    }
    if (!buffer.IsValid() || buffer.GetUsage() != BufferUsage::Storage || buffer.GetSize() < element_size)
    {
        RNDR_LOG_ERROR("Canvas: '{}' takes a valid storage buffer of at least {} bytes", baked.name, element_size);
        return ErrorCode::InvalidArgument;
    }
    m_web_bindings[static_cast<u64>(index)]->buffer = &buffer;
    return ErrorCode::Success;
}

Rndr::ErrorCode Rndr::Canvas::Brush::SetTextureBinding(u32 group, u32 binding, const Texture& texture, bool as_sampler)
{
    const i64 index = FindBinding(group, binding, as_sampler ? "a sampler" : "a texture");
    if (index < 0)
    {
        return ErrorCode::InvalidArgument;
    }
    const BakedBinding& baked = m_shader->GetBaked()->bindings[index];
    const BakedBindingKind expected = as_sampler ? BakedBindingKind::Sampler : BakedBindingKind::Texture;
    if (baked.kind != expected)
    {
        RNDR_LOG_ERROR("Canvas: '{}' is {}, not {}", baked.name, KindName(baked.kind), KindName(expected));
        return ErrorCode::InvalidArgument;
    }
    if (!texture.IsValid() || texture.GetDesc().sample_count > 1)
    {
        RNDR_LOG_ERROR("Canvas: '{}' takes a valid single-sample texture", baked.name);
        return ErrorCode::InvalidArgument;
    }
    if (!as_sampler && !TextureFitsShape(texture.GetDesc(), baked.texture_shape))
    {
        RNDR_LOG_ERROR("Canvas: The texture's type does not fit '{}', which the shader declares as another shape", baked.name);
        return ErrorCode::InvalidArgument;
    }
    m_web_bindings[static_cast<u64>(index)]->texture = &texture;
    return ErrorCode::Success;
}

Rndr::ErrorCode Rndr::Canvas::Brush::Set(TextureSlot slot, const Texture& texture)
{
    RNDR_CANVAS_CHECK(SetTextureBinding(slot.group, slot.texture_binding, texture, false));
    if (slot.sampler_binding != k_baked_no_binding)
    {
        return SetTextureBinding(slot.group, slot.sampler_binding, texture, true);
    }
    return ErrorCode::Success;
}

Rndr::ErrorCode Rndr::Canvas::Brush::Set(SamplerSlot slot, const Texture& texture)
{
    return SetTextureBinding(slot.group, slot.binding, texture, true);
}

Rndr::ErrorCode Rndr::Canvas::Brush::PrepareBindGroups()
{
    if (m_shader == nullptr || m_shader->GetBaked() == nullptr)
    {
        RNDR_LOG_ERROR("Canvas: Brush '{}' has no shader", *m_debug_name);
        return ErrorCode::InvalidArgument;
    }
    const BakedShader& baked = *m_shader->GetBaked();
    for (u32 group = 0; group < m_web_groups.GetSize(); ++group)
    {
        Opal::DynamicArray<WGPUBindGroupEntry> entries;
        Opal::DynamicArray<const void*> made_from;
        for (u64 i = 0; i < baked.binding_count; ++i)
        {
            const BakedBinding& binding = baked.bindings[i];
            if (binding.group != group)
            {
                continue;
            }
            WebBinding& web_binding = *m_web_bindings[i];
            WGPUBindGroupEntry entry = WGPU_BIND_GROUP_ENTRY_INIT;
            entry.binding = binding.binding;
            switch (binding.kind)
            {
                case BakedBindingKind::UniformBuffer:
                    if (web_binding.dirty)
                    {
                        RNDR_CANVAS_CHECK(web_binding.uniform.Update(web_binding.staging));
                        web_binding.dirty = false;
                    }
                    entry.buffer = web_binding.uniform.GetNativeHandle();
                    OPAL_TRY(made_from.PushBack(entry.buffer));
                    break;
                case BakedBindingKind::ReadOnlyStorageBuffer:
                case BakedBindingKind::StorageBuffer:
                    entry.buffer = web_binding.buffer != nullptr ? web_binding.buffer->GetNativeHandle() : nullptr;
                    OPAL_TRY(made_from.PushBack(entry.buffer));
                    break;
                case BakedBindingKind::Texture:
                    entry.textureView = web_binding.texture != nullptr ? web_binding.texture->GetNativeView() : nullptr;
                    OPAL_TRY(made_from.PushBack(entry.textureView));
                    break;
                case BakedBindingKind::Sampler:
                    entry.sampler = web_binding.texture != nullptr ? web_binding.texture->GetNativeSampler() : nullptr;
                    OPAL_TRY(made_from.PushBack(entry.sampler));
                    break;
            }
            if (*made_from.Back() == nullptr)
            {
                RNDR_LOG_ERROR("Canvas: Brush '{}' leaves '{}' unset, so its draw is skipped", *m_debug_name, binding.name);
                return ErrorCode::InvalidArgument;
            }
            OPAL_TRY(entries.PushBack(entry));
        }

        // A bind group holds the objects it was made from, so it is made again whenever one of them is another.
        WebGroup& web_group = *m_web_groups[group];
        bool same = web_group.bind_group.IsValid() && web_group.made_from.GetSize() == made_from.GetSize();
        for (u64 i = 0; same && i < made_from.GetSize(); ++i)
        {
            same = *web_group.made_from[i] == *made_from[i];
        }
        if (same)
        {
            continue;
        }
        WGPUBindGroupDescriptor desc = WGPU_BIND_GROUP_DESCRIPTOR_INIT;
        desc.label = Web::ToStringView(m_debug_name);
        desc.layout = m_shader->GetNativeBindGroupLayout(group);
        desc.entryCount = entries.GetSize();
        desc.entries = entries.GetData();
        web_group.bind_group.Reset(wgpuDeviceCreateBindGroup(Web::GetDevice(), &desc));
        web_group.made_from = std::move(made_from);
    }
    return ErrorCode::Success;
}

WGPUBindGroup Rndr::Canvas::Brush::GetNativeBindGroup(u32 group) const
{
    return group < m_web_groups.GetSize() ? m_web_groups[group]->bind_group.Get() : nullptr;
}
