#include "rndr/core/shader-bake.hpp"

#include <format>
#include <string>
#include <utility>

#include "opal/container/string-format.h"
#include "opal/paths.h"

#include "rndr/core/baked-shader.hpp"
#include "rndr/log.hpp"

namespace
{
using Rndr::ErrorCode;
using Rndr::i32;
using Rndr::u32;
using Rndr::u64;
using Rndr::u8;

/** Generated text, which keeps the first failure to grow rather than having every append checked. */
struct Writer
{
    Opal::StringUtf8 text;
    bool out_of_memory = false;

    template <typename... Args>
    void Append(Opal::FormatString<Args...> fmt, const Args&... args)
    {
        if (Opal::AppendFormat(text, fmt, args...) != Opal::ErrorCode::Success)
        {
            out_of_memory = true;
        }
    }

    template <typename... Args>
    void Line(Opal::FormatString<Args...> fmt, const Args&... args)
    {
        Append(fmt, args...);
        AppendText("\n");
    }

    /** Text as it is, braces included. */
    void AppendText(Opal::StringViewUtf8 more)
    {
        if (text.Append(more) != Opal::ErrorCode::Success)
        {
            out_of_memory = true;
        }
    }

    void TextLine(Opal::StringViewUtf8 more)
    {
        AppendText(more);
        AppendText("\n");
    }
};

bool IsUpper(char c)
{
    return c >= 'A' && c <= 'Z';
}

bool IsLower(char c)
{
    return c >= 'a' && c <= 'z';
}

bool IsDigit(char c)
{
    return c >= '0' && c <= '9';
}

/** albedoMap and AlbedoMap to albedo_map, HDRTexture to hdr_texture; a name in snake case already is unchanged. */
std::string ToSnakeCase(const Opal::StringUtf8& name)
{
    const std::string in(*name, name.GetSize());
    std::string out;
    for (size_t i = 0; i < in.size(); ++i)
    {
        const char c = in[i];
        if (!IsUpper(c))
        {
            out += c;
            continue;
        }
        if (i > 0 && in[i - 1] != '_')
        {
            const bool after_word = IsLower(in[i - 1]) || IsDigit(in[i - 1]);
            const bool ends_acronym = IsUpper(in[i - 1]) && i + 1 < in.size() && IsLower(in[i + 1]);
            if (after_word || ends_acronym)
            {
                out += '_';
            }
        }
        out += static_cast<char>(c - 'A' + 'a');
    }
    return out;
}

/** frame_constants to FrameConstants; FrameConstants is unchanged. */
std::string ToPascalCase(const Opal::StringUtf8& name)
{
    const std::string in(*name, name.GetSize());
    std::string out;
    bool start = true;
    for (const char c : in)
    {
        if (c == '_')
        {
            start = true;
            continue;
        }
        out += start && IsLower(c) ? static_cast<char>(c - 'a' + 'A') : c;
        start = false;
    }
    return out;
}

/** Namespace names are identifiers joined by ::, so that the generated text cannot be broken by them. */
bool IsQualifiedName(const Opal::StringUtf8& name)
{
    const std::string in(*name, name.GetSize());
    if (in.empty())
    {
        return false;
    }
    size_t part_start = 0;
    while (true)
    {
        const size_t separator = in.find("::", part_start);
        const std::string part = in.substr(part_start, separator == std::string::npos ? std::string::npos : separator - part_start);
        if (part.empty() || IsDigit(part[0]))
        {
            return false;
        }
        for (const char c : part)
        {
            if (!IsUpper(c) && !IsLower(c) && !IsDigit(c) && c != '_')
            {
                return false;
            }
        }
        if (separator == std::string::npos)
        {
            return true;
        }
        part_start = separator + 2;
    }
}

/** A float as C++ reads it back to the same value: the shortest form that round-trips, with a point and an f. */
std::string FloatLiteral(float value)
{
    std::string text = std::format("{}", value);
    if (text.find_first_of(".en") == std::string::npos)
    {
        text += ".0";
    }
    return text + "f";
}

/** One byte of the code as a character literal. */
std::string CharLiteral(Rndr::u8 byte)
{
    switch (byte)
    {
        case '\n':
            return "'\\n'";
        case '\t':
            return "'\\t'";
        case '\r':
            return "'\\r'";
        case '\'':
            return "'\\''";
        case '\\':
            return "'\\\\'";
        default:
            break;
    }
    if (byte >= 0x20 && byte < 0x7F)
    {
        return std::string("'") + static_cast<char>(byte) + "'";
    }
    return std::format("'\\x{:02X}'", byte);
}

const char* BindingKindName(Rndr::BakedBindingKind kind)
{
    switch (kind)
    {
        case Rndr::BakedBindingKind::UniformBuffer:
            return "UniformBuffer";
        case Rndr::BakedBindingKind::ReadOnlyStorageBuffer:
            return "ReadOnlyStorageBuffer";
        case Rndr::BakedBindingKind::StorageBuffer:
            return "StorageBuffer";
        case Rndr::BakedBindingKind::Texture:
            return "Texture";
        case Rndr::BakedBindingKind::Sampler:
            return "Sampler";
    }
    return "UniformBuffer";
}

const char* TextureShapeName(Rndr::TextureShape shape)
{
    switch (shape)
    {
        case Rndr::TextureShape::Texture1D:
            return "Texture1D";
        case Rndr::TextureShape::Texture2D:
            return "Texture2D";
        case Rndr::TextureShape::Texture3D:
            return "Texture3D";
        case Rndr::TextureShape::TextureCube:
            return "TextureCube";
        default:
            return "None";
    }
}

/** ShaderParameter::stages as the k_baked_stage_ constants ORed together, or 0. */
std::string StageBits(u8 stages)
{
    std::string text;
    const auto add = [&](Rndr::ShaderStage stage, const char* name)
    {
        if ((stages & Rndr::ShaderStageBit(stage)) != 0)
        {
            text += text.empty() ? "" : " | ";
            text += name;
        }
    };
    add(Rndr::ShaderStage::Vertex, "Rndr::k_baked_stage_vertex");
    add(Rndr::ShaderStage::Fragment, "Rndr::k_baked_stage_fragment");
    add(Rndr::ShaderStage::Compute, "Rndr::k_baked_stage_compute");
    return text.empty() ? "0" : text;
}

/** A binding of the table in the source. */
struct Binding
{
    std::string name;
    u32 group = 0;
    u32 binding = 0;
    Rndr::BakedBindingKind kind = Rndr::BakedBindingKind::UniformBuffer;
    Rndr::TextureShape texture_shape = Rndr::TextureShape::None;
    u32 min_size = 0;
    u8 stages = 0;
};

/** A struct already written to the header, kept to compare with a later use of the same name. */
struct EmittedStruct
{
    std::string name;
    i32 type_index = -1;
};

/** A C++ type for a field: the type, and the array dimensions that follow the field's name. */
struct FieldType
{
    std::string base;
    std::string dimensions;
};

class Baker
{
public:
    Baker(const Rndr::CompileResult& module, const Rndr::ShaderBakeOptions& options) : m_module(module), m_options(options) {}

    void Bake(const Opal::DynamicArray<Rndr::EntryPointInfo>& entry_points, const Opal::DynamicArray<Rndr::ShaderConstant>& constants)
    {
        Writer slots;
        CollectBindings(slots);
        Writer constant_text;
        WriteConstants(constants, constant_text);
        Writer vertex_text;
        WriteVertexInputs(vertex_text);
        WriteHeader(slots, constant_text, vertex_text);
        WriteSource(entry_points);
        m_out_of_memory = m_out_of_memory || slots.out_of_memory || constant_text.out_of_memory || vertex_text.out_of_memory ||
                          m_structs.out_of_memory || m_header.out_of_memory || m_source.out_of_memory;
    }

    u32 GetRefusalCount() const { return m_refusal_count; }
    bool IsOutOfMemory() const { return m_out_of_memory; }
    Opal::StringUtf8& GetHeader() { return m_header.text; }
    Opal::StringUtf8& GetSource() { return m_source.text; }

private:
    const Rndr::ShaderTypeLayout& Type(i32 index) const { return *m_module.types[static_cast<u64>(index)]; }

    /** Log a refusal at a field's declaration, or at the shader's file when there is no field to point at. */
    void Refuse(const Rndr::ShaderField* field, const std::string& where, const std::string& reason)
    {
        ++m_refusal_count;
        if (field != nullptr && !field->source_path.IsEmpty() && field->source_line > 0)
        {
            RNDR_LOG_ERROR("{}:{}: {}: {}", *field->source_path, field->source_line, where.c_str(), reason.c_str());
        }
        else
        {
            RNDR_LOG_ERROR("{}: {}: {}", *m_options.source_path, where.c_str(), reason.c_str());
        }
    }

    /** The C++ type of a value in a buffer, or false when it was refused. */
    bool ResolveFieldType(i32 type_index, const Rndr::ShaderField* field, const std::string& where, FieldType& out)
    {
        if (type_index < 0)
        {
            Refuse(field, where, "has no layout in the reflection");
            return false;
        }
        const Rndr::ShaderTypeLayout& type = Type(type_index);
        switch (type.kind)
        {
            case Rndr::ShaderTypeKind::Scalar:
                return ResolveScalar(type.scalar_type, field, where, out);
            case Rndr::ShaderTypeKind::Vector:
            {
                const u32 count = type.rows > type.columns ? type.rows : type.columns;
                if (type.scalar_type == Rndr::ScalarType::Bool)
                {
                    Refuse(field, where, "a bool vector has no layout in a WGSL buffer; use a uint vector");
                    return false;
                }
                if (count < 2 || count > 4 || type.size != count * 4)
                {
                    Refuse(field, where, std::format("a vector of {} components in {} bytes has no C++ type here", count, type.size));
                    return false;
                }
                if (type.scalar_type == Rndr::ScalarType::Float32)
                {
                    out.base = std::format("Rndr::Vector{}f", count);
                    return true;
                }
                if (type.scalar_type == Rndr::ScalarType::Int32 || type.scalar_type == Rndr::ScalarType::UInt32)
                {
                    out.base = std::format("Opal::Vector{}<Rndr::{}>", count, type.scalar_type == Rndr::ScalarType::Int32 ? "i32" : "u32");
                    return true;
                }
                Refuse(field, where, "a vector of a scalar type with no C++ match");
                return false;
            }
            case Rndr::ShaderTypeKind::Matrix:
                if (type.scalar_type == Rndr::ScalarType::Float32 && type.rows == 4 && type.columns == 4 && type.size == 64)
                {
                    out.base = "Rndr::Matrix4x4f";
                    return true;
                }
                if (type.rows == 3 && type.columns == 3)
                {
                    Refuse(field, where, "WGSL pads each column of a float3x3 to 16 bytes; use float4x4");
                    return false;
                }
                Refuse(field, where, std::format("a {}x{} matrix has no C++ type here; use float4x4", type.rows, type.columns));
                return false;
            case Rndr::ShaderTypeKind::Array:
            {
                if (type.element_count == 0)
                {
                    Refuse(field, where, "an array of no fixed size cannot be a field of a C++ struct");
                    return false;
                }
                FieldType element;
                if (!ResolveFieldType(type.element_type_index, field, where, element))
                {
                    return false;
                }
                const u32 element_size = Type(type.element_type_index).size;
                if (type.stride != element_size)
                {
                    Refuse(field, where,
                           std::format("its elements are {} bytes apart and {} bytes long; use an element whose size is the stride, "
                                       "such as float4 for float",
                                       type.stride, element_size));
                    return false;
                }
                out.base = element.base;
                out.dimensions = std::format("[{}]", type.element_count) + element.dimensions;
                return true;
            }
            case Rndr::ShaderTypeKind::Struct:
                if (type.name.IsEmpty())
                {
                    Refuse(field, where, "a struct with no name cannot be mirrored");
                    return false;
                }
                out.base = std::string(*type.name, type.name.GetSize());
                return EmitStruct(type_index, out.base);
            case Rndr::ShaderTypeKind::Other:
                break;
        }
        Refuse(field, where, "a resource has no layout inside a buffer");
        return false;
    }

    bool ResolveScalar(Rndr::ScalarType scalar, const Rndr::ShaderField* field, const std::string& where, FieldType& out)
    {
        switch (scalar)
        {
            case Rndr::ScalarType::Float32:
                out.base = "Rndr::f32";
                return true;
            case Rndr::ScalarType::Int32:
                out.base = "Rndr::i32";
                return true;
            case Rndr::ScalarType::UInt32:
                out.base = "Rndr::u32";
                return true;
            case Rndr::ScalarType::Bool:
                Refuse(field, where, "a bool has no layout in a WGSL buffer; use uint");
                return false;
            default:
                Refuse(field, where, "a scalar type with no C++ match");
                return false;
        }
    }

    /** Whether two layouts of a struct give C++ the same size and offsets. Alignment alone does not matter. */
    bool SameLayout(i32 a, i32 b) const
    {
        const Rndr::ShaderTypeLayout& first = Type(a);
        const Rndr::ShaderTypeLayout& second = Type(b);
        if (first.size != second.size || first.fields.GetSize() != second.fields.GetSize())
        {
            return false;
        }
        for (u64 i = 0; i < first.fields.GetSize(); ++i)
        {
            if (first.fields[i]->offset != second.fields[i]->offset || Type(first.fields[i]->type_index).size != Type(second.fields[i]->type_index).size)
            {
                return false;
            }
        }
        return true;
    }

    /** Write a struct to the header, after every struct it contains, unless a struct of the name is there already. */
    bool EmitStruct(i32 type_index, const std::string& name)
    {
        for (const EmittedStruct& emitted : m_emitted)
        {
            if (emitted.name != name)
            {
                continue;
            }
            if (SameLayout(emitted.type_index, type_index))
            {
                return true;
            }
            const Rndr::ShaderTypeLayout& first = Type(emitted.type_index);
            const Rndr::ShaderTypeLayout& second = Type(type_index);
            const Rndr::ShaderField* field = first.fields.IsEmpty() ? nullptr : &*first.fields[0];
            Refuse(field, name,
                   std::format("is laid out two ways, {} bytes in one buffer and {} in another, or with different field offsets; "
                               "declare a struct for each",
                               first.size, second.size));
            return false;
        }
        RNDR_LOG_IF_FAILED(m_emitted.PushBack(EmittedStruct{name, type_index}));

        const Rndr::ShaderTypeLayout& type = Type(type_index);
        Writer body;
        bool ok = true;
        u32 cursor = 0;
        u32 padding_count = 0;
        Opal::DynamicArray<std::string> field_names;
        for (const Rndr::ShaderField& field : type.fields)
        {
            const std::string field_name(*field.name, field.name.GetSize());
            const std::string where = name + "." + field_name;
            FieldType field_type;
            if (!ResolveFieldType(field.type_index, &field, where, field_type))
            {
                ok = false;
                continue;
            }
            if (field.offset < cursor)
            {
                Refuse(&field, where, std::format("its offset {} overlaps the field before it, which ends at {}", field.offset, cursor));
                ok = false;
                continue;
            }
            if (field.offset > cursor)
            {
                body.Line("    Rndr::u8 padding_{}[{}];", padding_count++, field.offset - cursor);
            }
            body.Line("    {} {}{};", field_type.base.c_str(), field_name.c_str(), field_type.dimensions.c_str());
            RNDR_LOG_IF_FAILED(field_names.PushBack(std::string(field_name)));
            cursor = field.offset + Type(field.type_index).size;
        }
        if (!ok)
        {
            return false;
        }
        if (type.size > cursor)
        {
            body.Line("    Rndr::u8 padding_{}[{}];", padding_count++, type.size - cursor);
        }

        m_structs.Line("struct {}", name.c_str());
        m_structs.TextLine("{");
        m_structs.AppendText(body.text);
        m_structs.TextLine("};");
        m_structs.Line("static_assert(sizeof({}) == {});", name.c_str(), type.size);
        for (u64 i = 0; i < field_names.GetSize(); ++i)
        {
            m_structs.Line("static_assert(offsetof({}, {}) == {});", name.c_str(), field_names[i]->c_str(), type.fields[i]->offset);
        }
        m_structs.TextLine("");
        m_out_of_memory = m_out_of_memory || body.out_of_memory;
        return true;
    }

    void AddBinding(const Opal::StringUtf8& name, i32 group, i32 binding, Rndr::BakedBindingKind kind, Rndr::TextureShape shape,
                    u32 min_size, u8 stages)
    {
        Binding entry;
        entry.name = std::string(*name, name.GetSize());
        entry.group = static_cast<u32>(group);
        entry.binding = static_cast<u32>(binding);
        entry.kind = kind;
        entry.texture_shape = shape;
        entry.min_size = min_size;
        entry.stages = stages;
        // By group, then binding, so the table reads in the order a bind group layout lists it.
        RNDR_LOG_IF_FAILED(m_bindings.PushBack(std::move(entry)));
        for (u64 at = m_bindings.GetSize() - 1; at > 0; --at)
        {
            Binding& before = *m_bindings[at - 1];
            Binding& after = *m_bindings[at];
            if (before.group < after.group || (before.group == after.group && before.binding <= after.binding))
            {
                break;
            }
            std::swap(before, after);
        }
    }

    /** A slot in the header and an entry in the binding table for every buffer, texture and sampler. */
    void CollectBindings(Writer& slots)
    {
        if (m_module.global_uniform_type_index >= 0)
        {
            if (EmitStruct(m_module.global_uniform_type_index, "Globals"))
            {
                slots.Line("inline constexpr Rndr::UniformSlot<Globals> k_globals{{{}, {}}};", m_module.global_uniform_binding_space,
                           m_module.global_uniform_binding_index);
                AddBinding(Opal::StringUtf8("globals"), m_module.global_uniform_binding_space, m_module.global_uniform_binding_index,
                           Rndr::BakedBindingKind::UniformBuffer, Rndr::TextureShape::None, Type(m_module.global_uniform_type_index).size,
                           m_module.global_uniform_stages);
            }
        }

        for (const Rndr::ShaderParameter& parameter : m_module.parameters)
        {
            const std::string name(*parameter.name, parameter.name.GetSize());
            const std::string slot = "k_" + ToSnakeCase(parameter.name);
            switch (parameter.category)
            {
                case Rndr::ParameterCategory::Uniform:
                {
                    // A field of a cbuffer or a bare global; the buffers that hold them are slots of their own.
                    if (parameter.size != 0)
                    {
                        break;
                    }
                    if (parameter.type_index < 0 || Type(parameter.type_index).kind != Rndr::ShaderTypeKind::Struct)
                    {
                        Refuse(nullptr, name, "a uniform buffer with no struct in the reflection");
                        break;
                    }
                    const Rndr::ShaderTypeLayout& type = Type(parameter.type_index);
                    const std::string struct_name =
                        type.name.IsEmpty() ? ToPascalCase(parameter.name) : std::string(*type.name, type.name.GetSize());
                    if (EmitStruct(parameter.type_index, struct_name))
                    {
                        slots.Line("inline constexpr Rndr::UniformSlot<{}> {}{{{}, {}}};", struct_name.c_str(), slot.c_str(),
                                   parameter.binding_space, parameter.binding_index);
                        AddBinding(parameter.name, parameter.binding_space, parameter.binding_index, Rndr::BakedBindingKind::UniformBuffer,
                                   Rndr::TextureShape::None, type.size, parameter.stages);
                    }
                    break;
                }
                case Rndr::ParameterCategory::StorageBuffer:
                {
                    if (parameter.type_index < 0)
                    {
                        Refuse(nullptr, name,
                               "a storage buffer with no element type, such as a ByteAddressBuffer or a storage texture, has no "
                               "layout here");
                        break;
                    }
                    const Rndr::ShaderTypeLayout& element = Type(parameter.type_index);
                    if (element.kind == Rndr::ShaderTypeKind::Array)
                    {
                        Refuse(nullptr, name, "a storage buffer of arrays has no C++ element type here; wrap the array in a struct");
                        break;
                    }
                    FieldType element_type;
                    if (!ResolveFieldType(parameter.type_index, nullptr, name, element_type))
                    {
                        break;
                    }
                    if (element.alignment != 0 && element.size % element.alignment != 0)
                    {
                        Refuse(nullptr, name,
                               std::format("its elements are {} bytes long and aligned to {}, so WGSL spaces them further apart "
                                           "than C++ does; use an element whose size is a multiple of its alignment, such as "
                                           "float4 for float3",
                                           element.size, element.alignment));
                        break;
                    }
                    slots.Line("inline constexpr Rndr::StorageSlot<{}> {}{{{}, {}, {}}};", element_type.base.c_str(), slot.c_str(),
                               parameter.binding_space, parameter.binding_index, parameter.is_writable ? "true" : "false");
                    AddBinding(parameter.name, parameter.binding_space, parameter.binding_index,
                               parameter.is_writable ? Rndr::BakedBindingKind::StorageBuffer : Rndr::BakedBindingKind::ReadOnlyStorageBuffer,
                               Rndr::TextureShape::None, element.size, parameter.stages);
                    break;
                }
                case Rndr::ParameterCategory::Texture:
                {
                    if (parameter.texture_shape == Rndr::TextureShape::None)
                    {
                        Refuse(nullptr, name, "a texture of a shape this does not know");
                        break;
                    }
                    if (parameter.is_combined_sampler)
                    {
                        slots.Line("inline constexpr Rndr::TextureSlot {}{{{}, {}, {}}};", slot.c_str(), parameter.binding_space,
                                   parameter.binding_index, parameter.binding_index + 1);
                        AddBinding(parameter.name, parameter.binding_space, parameter.binding_index, Rndr::BakedBindingKind::Texture,
                                   parameter.texture_shape, 0, parameter.stages);
                        AddBinding(parameter.name, parameter.binding_space, parameter.binding_index + 1, Rndr::BakedBindingKind::Sampler,
                                   Rndr::TextureShape::None, 0, parameter.stages);
                    }
                    else
                    {
                        slots.Line("inline constexpr Rndr::TextureSlot {}{{{}, {}, Rndr::k_baked_no_binding}};", slot.c_str(),
                                   parameter.binding_space, parameter.binding_index);
                        AddBinding(parameter.name, parameter.binding_space, parameter.binding_index, Rndr::BakedBindingKind::Texture,
                                   parameter.texture_shape, 0, parameter.stages);
                    }
                    break;
                }
                case Rndr::ParameterCategory::Sampler:
                    slots.Line("inline constexpr Rndr::SamplerSlot {}{{{}, {}}};", slot.c_str(), parameter.binding_space,
                               parameter.binding_index);
                    AddBinding(parameter.name, parameter.binding_space, parameter.binding_index, Rndr::BakedBindingKind::Sampler,
                               Rndr::TextureShape::None, 0, parameter.stages);
                    break;
                default:
                    break;
            }
        }
    }

    void WriteConstants(const Opal::DynamicArray<Rndr::ShaderConstant>& constants, Writer& out)
    {
        for (const Rndr::ShaderConstant& constant : constants)
        {
            const char* name = *constant.name;
            switch (constant.scalar_type)
            {
                case Rndr::ScalarType::Float32:
                {
                    const float value = constant.is_integer ? static_cast<float>(constant.integer_value) : constant.float_value;
                    if (value != value || value - value != 0.0f)
                    {
                        Refuse(nullptr, std::string(name), "a constant that is not a finite number");
                        break;
                    }
                    out.Line("inline constexpr Rndr::f32 {} = {};", name, FloatLiteral(value).c_str());
                    break;
                }
                case Rndr::ScalarType::Int32:
                    out.Line("inline constexpr Rndr::i32 {} = {};", name, static_cast<i32>(constant.integer_value));
                    break;
                case Rndr::ScalarType::UInt32:
                    out.Line("inline constexpr Rndr::u32 {} = {}u;", name, static_cast<u32>(constant.integer_value));
                    break;
                case Rndr::ScalarType::Bool:
                    out.Line("inline constexpr bool {} = {};", name, constant.integer_value != 0 ? "true" : "false");
                    break;
                default:
                    Refuse(nullptr, std::string(name), "a constant of a scalar type with no C++ match");
                    break;
            }
        }
    }

    void WriteVertexInputs(Writer& out)
    {
        if (m_module.vertex_inputs.IsEmpty())
        {
            return;
        }
        out.TextLine("inline constexpr Rndr::BakedVertexInput k_vertex_inputs[] = {");
        for (const Rndr::VertexInputAttribute& input : m_module.vertex_inputs)
        {
            const char* scalar = nullptr;
            switch (input.scalar_type)
            {
                case Rndr::ScalarType::Float32:
                    scalar = "Float32";
                    break;
                case Rndr::ScalarType::Int32:
                    scalar = "Int32";
                    break;
                case Rndr::ScalarType::UInt32:
                    scalar = "UInt32";
                    break;
                default:
                    Refuse(nullptr, std::string(*input.name, input.name.GetSize()), "a vertex input of a scalar type WebGPU has no format for");
                    continue;
            }
            out.Line("    {{\"{}\", {}, Rndr::BakedScalarType::{}, {}}},", *input.name, input.location, scalar,
                     static_cast<u32>(input.component_count));
        }
        out.TextLine("};");
        m_has_vertex_inputs = true;
    }

    std::string SourceFileName() const
    {
        const Opal::StringViewUtf8 name = Opal::Paths::GetFileName(m_options.source_path);
        return std::string(name.GetData(), name.GetSize());
    }

    void WriteHeader(const Writer& slots, const Writer& constants, const Writer& vertex_inputs)
    {
        m_header.Line("// Generated by rndr_bake from {}. Do not edit.", SourceFileName().c_str());
        m_header.TextLine("#pragma once");
        m_header.TextLine("");
        m_header.TextLine("#include <cstddef>");
        m_header.TextLine("");
        m_header.TextLine("#include \"rndr/core/baked-shader.hpp\"");
        m_header.TextLine("#include \"rndr/math.hpp\"");
        m_header.TextLine("");
        m_header.Line("namespace {}", *m_options.namespace_name);
        m_header.TextLine("{");
        m_header.TextLine("");
        m_header.AppendText(m_structs.text);
        if (!slots.text.IsEmpty())
        {
            m_header.AppendText(slots.text);
            m_header.TextLine("");
        }
        if (!constants.text.IsEmpty())
        {
            m_header.AppendText(constants.text);
            m_header.TextLine("");
        }
        if (!vertex_inputs.text.IsEmpty())
        {
            m_header.AppendText(vertex_inputs.text);
            m_header.TextLine("");
        }
        m_header.TextLine("extern const Rndr::BakedShader k_shader;");
        m_header.TextLine("");
        m_header.Line("}}  // namespace {}", *m_options.namespace_name);
    }

    void WriteSource(const Opal::DynamicArray<Rndr::EntryPointInfo>& entry_points)
    {
        // The code without the terminator Slang may have left, which the array below adds back.
        u64 code_size = m_module.code.GetSize();
        while (code_size > 0 && *m_module.code[code_size - 1] == 0)
        {
            --code_size;
        }

        m_source.Line("// Generated by rndr_bake from {}. Do not edit.", SourceFileName().c_str());
        m_source.Line("#include \"{}\"", *m_options.header_include);
        m_source.TextLine("");
        m_source.Line("namespace {}", *m_options.namespace_name);
        m_source.TextLine("{");
        m_source.TextLine("");
        m_source.TextLine("namespace");
        m_source.TextLine("{");
        m_source.TextLine("");
        // Characters rather than a string literal, which MSVC caps at 16 KB before concatenation.
        m_source.TextLine("constexpr char k_code[] = {");
        for (u64 i = 0; i < code_size; i += 16)
        {
            m_source.Append("   ");
            for (u64 j = i; j < i + 16 && j < code_size; ++j)
            {
                m_source.Append(" {},", CharLiteral(*m_module.code[j]).c_str());
            }
            m_source.TextLine("");
        }
        m_source.TextLine("    '\\0'};");
        m_source.TextLine("");

        u64 entry_point_count = 0;
        Writer entry_text;
        for (const Rndr::EntryPointInfo& entry_point : entry_points)
        {
            const char* stage = nullptr;
            switch (entry_point.stage)
            {
                case Rndr::ShaderStage::Vertex:
                    stage = "Vertex";
                    break;
                case Rndr::ShaderStage::Fragment:
                    stage = "Fragment";
                    break;
                case Rndr::ShaderStage::Compute:
                    stage = "Compute";
                    break;
                default:
                    Refuse(nullptr, std::string(*entry_point.name, entry_point.name.GetSize()), "an entry point of a stage WebGPU has not");
                    continue;
            }
            entry_text.Line("    {{\"{}\", Rndr::BakedStage::{}}},", *entry_point.name, stage);
            ++entry_point_count;
        }
        if (entry_point_count > 0)
        {
            m_source.TextLine("constexpr Rndr::BakedEntryPoint k_entry_points[] = {");
            m_source.AppendText(entry_text.text);
            m_source.TextLine("};");
            m_source.TextLine("");
        }
        m_out_of_memory = m_out_of_memory || entry_text.out_of_memory;

        if (!m_bindings.IsEmpty())
        {
            m_source.TextLine("constexpr Rndr::BakedBinding k_bindings[] = {");
            for (const Binding& binding : m_bindings)
            {
                m_source.Line("    {{\"{}\", {}, {}, Rndr::BakedBindingKind::{}, Rndr::BakedTextureShape::{}, {}, {}}},", binding.name.c_str(),
                              binding.group, binding.binding, BindingKindName(binding.kind), TextureShapeName(binding.texture_shape),
                              binding.min_size, StageBits(binding.stages).c_str());
            }
            m_source.TextLine("};");
            m_source.TextLine("");
        }
        m_source.TextLine("}  // namespace");
        m_source.TextLine("");

        m_source.TextLine("const Rndr::BakedShader k_shader = {");
        m_source.TextLine("    k_code,");
        m_source.Line("    {},", code_size);
        m_source.TextLine(entry_point_count > 0 ? "    k_entry_points," : "    nullptr,");
        m_source.Line("    {},", entry_point_count);
        m_source.TextLine(m_bindings.IsEmpty() ? "    nullptr," : "    k_bindings,");
        m_source.Line("    {},", m_bindings.GetSize());
        m_source.TextLine(m_has_vertex_inputs ? "    k_vertex_inputs," : "    nullptr,");
        m_source.Line("    {},", m_has_vertex_inputs ? m_module.vertex_inputs.GetSize() : 0);
        m_source.Line("    {},", m_module.num_threads.x);
        m_source.Line("    {},", m_module.num_threads.y);
        m_source.Line("    {},", m_module.num_threads.z);
        m_source.TextLine("};");
        m_source.TextLine("");
        m_source.Line("}}  // namespace {}", *m_options.namespace_name);
    }

    const Rndr::CompileResult& m_module;
    const Rndr::ShaderBakeOptions& m_options;
    Writer m_structs;
    Writer m_header;
    Writer m_source;
    Opal::DynamicArray<EmittedStruct> m_emitted;
    Opal::DynamicArray<Binding> m_bindings;
    u32 m_refusal_count = 0;
    bool m_out_of_memory = false;
    bool m_has_vertex_inputs = false;
};

}  // namespace

Opal::Expected<Rndr::ShaderBakeOutput, Rndr::ErrorCode> Rndr::GenerateBakedShader(const CompileResult& module,
                                                                                  const Opal::DynamicArray<EntryPointInfo>& entry_points,
                                                                                  const Opal::DynamicArray<ShaderConstant>& constants,
                                                                                  const ShaderBakeOptions& options)
{
    using Result = Opal::Expected<ShaderBakeOutput, ErrorCode>;

    if (!IsQualifiedName(options.namespace_name))
    {
        RNDR_LOG_ERROR("Baking a shader needs a namespace of identifiers joined by ::, not '{}'", *options.namespace_name);
        return Result(ErrorCode::InvalidArgument);
    }
    if (options.header_include.IsEmpty())
    {
        RNDR_LOG_ERROR("Baking a shader needs the name its source includes the header by");
        return Result(ErrorCode::InvalidArgument);
    }

    Baker baker(module, options);
    baker.Bake(entry_points, constants);
    if (baker.IsOutOfMemory())
    {
        return Result(ErrorCode::OutOfMemory);
    }
    if (baker.GetRefusalCount() > 0)
    {
        RNDR_LOG_ERROR("Baking {}: {} refused, as logged above", *options.source_path, baker.GetRefusalCount());
        return Result(ErrorCode::ShaderCompilationError);
    }
    ShaderBakeOutput out;
    out.header = std::move(baker.GetHeader());
    out.source = std::move(baker.GetSource());
    return Result(std::move(out));
}
