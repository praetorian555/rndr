#include "rndr/core/shader-compiler.hpp"

#include "slang-com-ptr.h"
#include "slang.h"

#include "opal/file-system.h"
#include "opal/paths.h"

#include "rndr/log.hpp"

#include <cstdint>
#include <cstring>

namespace
{

Rndr::ShaderStage FromSlangStage(SlangStage stage)
{
    switch (stage)
    {
        case SLANG_STAGE_VERTEX:
            return Rndr::ShaderStage::Vertex;
        case SLANG_STAGE_FRAGMENT:
            return Rndr::ShaderStage::Fragment;
        case SLANG_STAGE_COMPUTE:
            return Rndr::ShaderStage::Compute;
        default:
            return Rndr::ShaderStage::Unknown;
    }
}

Rndr::ParameterCategory CategorizeFromType(slang::TypeLayoutReflection* type_layout)
{
    if (type_layout == nullptr)
    {
        return Rndr::ParameterCategory::EnumCount;
    }
    const slang::TypeReflection::Kind kind = type_layout->getType()->getKind();
    switch (kind)
    {
        case slang::TypeReflection::Kind::SamplerState:
            return Rndr::ParameterCategory::Sampler;
        case slang::TypeReflection::Kind::Resource:
        {
            const auto shape = static_cast<SlangResourceShape>(type_layout->getType()->getResourceShape() & SLANG_RESOURCE_BASE_SHAPE_MASK);
            if (shape == SLANG_STRUCTURED_BUFFER || shape == SLANG_BYTE_ADDRESS_BUFFER)
            {
                return Rndr::ParameterCategory::StorageBuffer;
            }
            const SlangResourceAccess access = type_layout->getType()->getResourceAccess();
            if (access == SLANG_RESOURCE_ACCESS_READ_WRITE)
            {
                return Rndr::ParameterCategory::StorageBuffer;
            }
            return Rndr::ParameterCategory::Texture;
        }
        case slang::TypeReflection::Kind::ConstantBuffer:
        case slang::TypeReflection::Kind::ParameterBlock:
            return Rndr::ParameterCategory::Uniform;
        default:
            return Rndr::ParameterCategory::EnumCount;
    }
}

Rndr::ParameterCategory FromSlangCategory(slang::VariableLayoutReflection* param)
{
    const slang::ParameterCategory category = param->getCategory();
    switch (category)
    {
        case slang::ParameterCategory::Uniform:
        case slang::ParameterCategory::ConstantBuffer:
        case slang::ParameterCategory::PushConstantBuffer:
            return Rndr::ParameterCategory::Uniform;
        case slang::ParameterCategory::ShaderResource:
            return CategorizeFromType(param->getTypeLayout());
        case slang::ParameterCategory::SamplerState:
            return Rndr::ParameterCategory::Sampler;
        case slang::ParameterCategory::UnorderedAccess:
            return Rndr::ParameterCategory::StorageBuffer;
        case slang::ParameterCategory::VaryingInput:
            return Rndr::ParameterCategory::VaryingInput;
        case slang::ParameterCategory::VaryingOutput:
            return Rndr::ParameterCategory::VaryingOutput;
        case slang::ParameterCategory::DescriptorTableSlot:
        case slang::ParameterCategory::SubElementRegisterSpace:
            return CategorizeFromType(param->getTypeLayout());
        default:
            return Rndr::ParameterCategory::EnumCount;
    }
}

Rndr::ScalarType FromSlangScalarType(slang::TypeReflection::ScalarType scalar)
{
    switch (scalar)
    {
        case slang::TypeReflection::Float32:
            return Rndr::ScalarType::Float32;
        case slang::TypeReflection::Int32:
            return Rndr::ScalarType::Int32;
        case slang::TypeReflection::UInt32:
            return Rndr::ScalarType::UInt32;
        case slang::TypeReflection::Bool:
            return Rndr::ScalarType::Bool;
        default:
            return Rndr::ScalarType::Unknown;
    }
}

/**
 * Append the layout of a type, and of every type it is made of before it, to types.
 * @return The type's index in types.
 */
Rndr::i32 AddType(slang::TypeLayoutReflection* type_layout, Opal::DynamicArray<Rndr::ShaderTypeLayout>& types)
{
    Rndr::ShaderTypeLayout type;
    switch (type_layout->getKind())
    {
        case slang::TypeReflection::Kind::Scalar:
            type.kind = Rndr::ShaderTypeKind::Scalar;
            break;
        case slang::TypeReflection::Kind::Vector:
            type.kind = Rndr::ShaderTypeKind::Vector;
            break;
        case slang::TypeReflection::Kind::Matrix:
            type.kind = Rndr::ShaderTypeKind::Matrix;
            break;
        case slang::TypeReflection::Kind::Array:
            type.kind = Rndr::ShaderTypeKind::Array;
            break;
        case slang::TypeReflection::Kind::Struct:
            type.kind = Rndr::ShaderTypeKind::Struct;
            break;
        default:
            type.kind = Rndr::ShaderTypeKind::Other;
            break;
    }

    if (type.kind == Rndr::ShaderTypeKind::Scalar || type.kind == Rndr::ShaderTypeKind::Vector ||
        type.kind == Rndr::ShaderTypeKind::Matrix)
    {
        type.scalar_type = FromSlangScalarType(type_layout->getScalarType());
        type.rows = type_layout->getRowCount();
        type.columns = type_layout->getColumnCount();
    }
    else if (type.kind == Rndr::ShaderTypeKind::Array)
    {
        type.element_count = static_cast<Rndr::u32>(type_layout->getElementCount());
        type.stride = static_cast<Rndr::u32>(type_layout->getElementStride(SLANG_PARAMETER_CATEGORY_UNIFORM));
        type.element_type_index = AddType(type_layout->getElementTypeLayout(), types);
    }
    else if (type.kind == Rndr::ShaderTypeKind::Struct)
    {
        const char* name = type_layout->getName();
        RNDR_LOG_IF_FAILED(type.name.Assign(name != nullptr ? name : ""));
        for (unsigned i = 0; i < type_layout->getFieldCount(); ++i)
        {
            slang::VariableLayoutReflection* field = type_layout->getFieldByIndex(i);
            Rndr::ShaderField out_field;
            RNDR_LOG_IF_FAILED(out_field.name.Assign(field->getName()));
            out_field.offset = static_cast<Rndr::u32>(field->getOffset(SLANG_PARAMETER_CATEGORY_UNIFORM));
            out_field.type_index = AddType(field->getTypeLayout(), types);
            RNDR_LOG_IF_FAILED(type.fields.PushBack(std::move(out_field)));
        }
    }

    if (type.kind != Rndr::ShaderTypeKind::Other)
    {
        type.size = static_cast<Rndr::u32>(type_layout->getSize(SLANG_PARAMETER_CATEGORY_UNIFORM));
        type.alignment = static_cast<Rndr::u32>(type_layout->getAlignment(SLANG_PARAMETER_CATEGORY_UNIFORM));
    }

    RNDR_LOG_IF_FAILED(types.PushBack(std::move(type)));
    return static_cast<Rndr::i32>(types.GetSize() - 1);
}

/** Fill in what a texture or storage buffer parameter is beyond its category. */
void ExtractResourceDetails(slang::TypeLayoutReflection* type_layout, Rndr::ShaderParameter& sp,
                            Opal::DynamicArray<Rndr::ShaderTypeLayout>& types)
{
    if (type_layout == nullptr || type_layout->getType()->getKind() != slang::TypeReflection::Kind::Resource)
    {
        return;
    }
    const auto shape = static_cast<unsigned>(type_layout->getType()->getResourceShape());
    const auto base_shape = static_cast<SlangResourceShape>(shape & SLANG_RESOURCE_BASE_SHAPE_MASK);
    if (sp.category == Rndr::ParameterCategory::Texture)
    {
        switch (base_shape)
        {
            case SLANG_TEXTURE_1D:
                sp.texture_shape = Rndr::TextureShape::Texture1D;
                break;
            case SLANG_TEXTURE_2D:
                sp.texture_shape = Rndr::TextureShape::Texture2D;
                break;
            case SLANG_TEXTURE_3D:
                sp.texture_shape = Rndr::TextureShape::Texture3D;
                break;
            case SLANG_TEXTURE_CUBE:
                sp.texture_shape = Rndr::TextureShape::TextureCube;
                break;
            default:
                break;
        }
        sp.is_combined_sampler = (shape & SLANG_TEXTURE_COMBINED_FLAG) != 0;
    }
    else if (sp.category == Rndr::ParameterCategory::StorageBuffer)
    {
        sp.is_writable = type_layout->getType()->getResourceAccess() == SLANG_RESOURCE_ACCESS_READ_WRITE;
        if (base_shape == SLANG_STRUCTURED_BUFFER && type_layout->getElementTypeLayout() != nullptr)
        {
            sp.type_index = AddType(type_layout->getElementTypeLayout(), types);
        }
    }
}

void ExtractUniformFields(slang::TypeLayoutReflection* type_layout, Rndr::i32 binding_index, Rndr::i32 binding_space,
                          Opal::DynamicArray<Rndr::ShaderParameter>& out_params, Opal::DynamicArray<Rndr::ShaderTypeLayout>& types)
{
    slang::TypeLayoutReflection* element_layout = type_layout->getElementTypeLayout();
    if (element_layout == nullptr)
    {
        return;
    }
    const unsigned field_count = element_layout->getFieldCount();
    for (unsigned i = 0; i < field_count; ++i)
    {
        slang::VariableLayoutReflection* field = element_layout->getFieldByIndex(i);
        Rndr::ShaderParameter sp;
        RNDR_LOG_IF_FAILED(sp.name.Assign(field->getName()));
        sp.binding_index = binding_index;
        sp.binding_space = binding_space;
        sp.offset = static_cast<Rndr::i32>(field->getOffset(SLANG_PARAMETER_CATEGORY_UNIFORM));
        sp.size = static_cast<Rndr::i32>(field->getTypeLayout()->getSize(SLANG_PARAMETER_CATEGORY_UNIFORM));
        sp.category = Rndr::ParameterCategory::Uniform;
        sp.type_index = AddType(field->getTypeLayout(), types);

        slang::TypeReflection* field_type = field->getTypeLayout()->getType();
        if (field_type->getKind() == slang::TypeReflection::Kind::Array)
        {
            const auto element_count = static_cast<Rndr::i32>(field_type->getElementCount());
            if (element_count > 0)
            {
                sp.array_element_count = element_count;
                sp.array_stride = sp.size / element_count;
            }
        }

        RNDR_LOG_IF_FAILED(out_params.PushBack(std::move(sp)));
    }
}

void ExtractParam(slang::VariableLayoutReflection* param, Opal::DynamicArray<Rndr::ShaderParameter>& out_params,
                  Opal::DynamicArray<Rndr::ShaderTypeLayout>& types)
{
    const Rndr::ParameterCategory category = FromSlangCategory(param);
    if (category == Rndr::ParameterCategory::EnumCount)
    {
        return;
    }
    const Rndr::i32 binding_index = static_cast<Rndr::i32>(param->getBindingIndex());
    const Rndr::i32 binding_space = static_cast<Rndr::i32>(param->getBindingSpace());

    Rndr::ShaderParameter sp;
    RNDR_LOG_IF_FAILED(sp.name.Assign(param->getName()));
    sp.binding_index = binding_index;
    sp.binding_space = binding_space;
    sp.category = category;

    if (category == Rndr::ParameterCategory::Uniform)
    {
        slang::TypeLayoutReflection* type_layout = param->getTypeLayout();
        if (type_layout != nullptr)
        {
            const slang::TypeReflection::Kind kind = type_layout->getType()->getKind();
            if (kind == slang::TypeReflection::Kind::ConstantBuffer || kind == slang::TypeReflection::Kind::ParameterBlock)
            {
                if (type_layout->getElementTypeLayout() != nullptr)
                {
                    sp.type_index = AddType(type_layout->getElementTypeLayout(), types);
                }
                RNDR_LOG_IF_FAILED(out_params.PushBack(std::move(sp)));
                ExtractUniformFields(type_layout, binding_index, binding_space, out_params, types);
                return;
            }

            sp.offset = static_cast<Rndr::i32>(param->getOffset(SLANG_PARAMETER_CATEGORY_UNIFORM));
            sp.size = static_cast<Rndr::i32>(type_layout->getSize(SLANG_PARAMETER_CATEGORY_UNIFORM));
            sp.type_index = AddType(type_layout, types);

            slang::TypeReflection* type = type_layout->getType();
            if (type->getKind() == slang::TypeReflection::Kind::Array)
            {
                const auto element_count = static_cast<Rndr::i32>(type->getElementCount());
                if (element_count > 0)
                {
                    sp.array_element_count = element_count;
                    sp.array_stride = sp.size / element_count;
                }
            }
        }
    }
    else
    {
        ExtractResourceDetails(param->getTypeLayout(), sp, types);
    }

    RNDR_LOG_IF_FAILED(out_params.PushBack(std::move(sp)));
}

/** The program's global parameters, without any entry point's. */
void ExtractGlobalParameters(slang::ProgramLayout* layout, Opal::DynamicArray<Rndr::ShaderParameter>& out_params,
                             Rndr::CompileResult& out)
{
    for (unsigned i = 0; i < layout->getParameterCount(); ++i)
    {
        ExtractParam(layout->getParameterByIndex(i), out_params, out.types);
    }

    // Bare globals are gathered into one uniform buffer, which only the global scope's own layout shows as such: a
    // ConstantBuffer. Without bare globals the scope is a plain struct of the resources.
    slang::VariableLayoutReflection* globals = layout->getGlobalParamsVarLayout();
    if (globals != nullptr && globals->getTypeLayout() != nullptr &&
        globals->getTypeLayout()->getKind() == slang::TypeReflection::Kind::ConstantBuffer &&
        globals->getTypeLayout()->getElementTypeLayout() != nullptr)
    {
        out.global_uniform_binding_index = static_cast<Rndr::i32>(globals->getBindingIndex());
        out.global_uniform_binding_space = static_cast<Rndr::i32>(globals->getBindingSpace());
        out.global_uniform_type_index = AddType(globals->getTypeLayout()->getElementTypeLayout(), out.types);

        // The scope's struct holds every global, resources and cbuffers too. Only the bare globals take bytes in the
        // buffer, so the rest are dropped: they have a size of 0 there.
        Rndr::ShaderTypeLayout& scope = *out.types[static_cast<Rndr::u64>(out.global_uniform_type_index)];
        Opal::DynamicArray<Rndr::ShaderField> bare_globals;
        for (Rndr::u64 i = 0; i < scope.fields.GetSize(); ++i)
        {
            if (out.types[static_cast<Rndr::u64>(scope.fields[i]->type_index)]->size > 0)
            {
                RNDR_LOG_IF_FAILED(bare_globals.PushBack(std::move(*scope.fields[i])));
            }
        }
        scope.fields = std::move(bare_globals);
    }
}

/** Where a variable is declared: in a struct, keyed by the struct's name and its own, or at the top level by its own. */
struct DeclLocation
{
    Opal::StringUtf8 scope;
    Opal::StringUtf8 name;
    Opal::StringUtf8 path;
    Rndr::u32 line = 0;
};

/**
 * The variables under decl, with scope as the name of the struct that declares them. A function's parameters and locals
 * are not fields, so functions are not entered.
 */
void CollectDeclLocations(slang::ISession& session, slang::DeclReflection* decl, const char* scope, Opal::DynamicArray<DeclLocation>& out)
{
    for (unsigned i = 0; i < decl->getChildrenCount(); ++i)
    {
        slang::DeclReflection* child = decl->getChild(i);
        const char* name = child->getName();
        switch (child->getKind())
        {
            case slang::DeclReflection::Kind::Variable:
            {
                slang::SourceLocation location;
                if (name != nullptr && SLANG_SUCCEEDED(session.getDeclSourceLocation(child, &location)) && location.filePath != nullptr &&
                    location.line > 0)
                {
                    DeclLocation entry;
                    RNDR_LOG_IF_FAILED(entry.scope.Assign(scope));
                    RNDR_LOG_IF_FAILED(entry.name.Assign(name));
                    RNDR_LOG_IF_FAILED(entry.path.Assign(location.filePath));
                    entry.line = static_cast<Rndr::u32>(location.line);
                    RNDR_LOG_IF_FAILED(out.PushBack(std::move(entry)));
                }
                break;
            }
            case slang::DeclReflection::Kind::Struct:
                CollectDeclLocations(session, child, name != nullptr ? name : "", out);
                break;
            case slang::DeclReflection::Kind::Func:
                break;
            default:
                CollectDeclLocations(session, child, scope, out);
                break;
        }
    }
}

/**
 * Give every struct field in out.types the place it is declared, from the declarations of every module the session
 * loaded, imports included. Reflection names a declared struct, while a cbuffer's struct has no name in reflection and
 * is declared as SLANG_ParameterGroup_ and the cbuffer's name, and the bare globals are declared at the top level.
 */
void AttachSourceLocations(slang::ISession& session, Rndr::CompileResult& out)
{
    Opal::DynamicArray<DeclLocation> locations;
    for (SlangInt i = 0; i < session.getLoadedModuleCount(); ++i)
    {
        slang::IModule* module = session.getLoadedModule(i);
        if (module != nullptr && module->getModuleReflection() != nullptr)
        {
            CollectDeclLocations(session, module->getModuleReflection(), "", locations);
        }
    }

    for (Rndr::u64 type_index = 0; type_index < out.types.GetSize(); ++type_index)
    {
        Rndr::ShaderTypeLayout& type = *out.types[type_index];
        if (type.kind != Rndr::ShaderTypeKind::Struct)
        {
            continue;
        }
        Opal::StringUtf8 scope = type.name.Clone().GetValue();
        if (static_cast<Rndr::i32>(type_index) == out.global_uniform_type_index)
        {
            scope = "";
        }
        else if (scope.IsEmpty())
        {
            for (const Rndr::ShaderParameter& parameter : out.parameters)
            {
                if (parameter.type_index == static_cast<Rndr::i32>(type_index) && parameter.category == Rndr::ParameterCategory::Uniform &&
                    parameter.size == 0)
                {
                    scope = "SLANG_ParameterGroup_";
                    RNDR_LOG_IF_FAILED(scope.Append(parameter.name));
                    break;
                }
            }
            if (scope.IsEmpty())
            {
                continue;
            }
        }
        for (Rndr::ShaderField& field : type.fields)
        {
            for (const DeclLocation& location : locations)
            {
                if (location.scope == scope && location.name == field.name)
                {
                    field.source_path = location.path.Clone().GetValue();
                    field.source_line = location.line;
                    break;
                }
            }
        }
    }
}

void ExtractParameters(slang::ProgramLayout* layout, Rndr::CompileResult& out)
{
    ExtractGlobalParameters(layout, out.parameters, out);

    if (layout->getEntryPointCount() > 0)
    {
        slang::EntryPointReflection* ep = layout->getEntryPointByIndex(0);
        for (unsigned i = 0; i < ep->getParameterCount(); ++i)
        {
            ExtractParam(ep->getParameterByIndex(i), out.parameters, out.types);
        }
    }
}

// ---------------------------------------------------------------------------
// Vertex input attribute extraction from reflection.
// ---------------------------------------------------------------------------

void ExtractVertexInputFromType(const char* name, slang::TypeLayoutReflection* type_layout, Rndr::u32 location,
                                Opal::DynamicArray<Rndr::VertexInputAttribute>& out_inputs)
{
    slang::TypeReflection* type = type_layout->getType();
    const slang::TypeReflection::Kind kind = type->getKind();

    Rndr::VertexInputAttribute attr;
    RNDR_LOG_IF_FAILED(attr.name.Assign(name));
    attr.location = location;

    if (kind == slang::TypeReflection::Kind::Vector)
    {
        attr.component_count = static_cast<Rndr::u8>(type->getElementCount());
        attr.scalar_type = FromSlangScalarType(type->getElementType()->getScalarType());
    }
    else if (kind == slang::TypeReflection::Kind::Scalar)
    {
        attr.component_count = 1;
        attr.scalar_type = FromSlangScalarType(type->getScalarType());
    }
    else
    {
        return;
    }

    RNDR_LOG_IF_FAILED(out_inputs.PushBack(std::move(attr)));
}

void ExtractVertexInputs(slang::EntryPointReflection* ep, Opal::DynamicArray<Rndr::VertexInputAttribute>& out_inputs)
{
    for (unsigned i = 0; i < ep->getParameterCount(); ++i)
    {
        slang::VariableLayoutReflection* param = ep->getParameterByIndex(i);
        if (param->getCategory() != slang::ParameterCategory::VaryingInput)
        {
            continue;
        }

        slang::TypeLayoutReflection* type_layout = param->getTypeLayout();
        if (type_layout == nullptr)
        {
            continue;
        }

        const auto base_location = static_cast<Rndr::u32>(param->getOffset(SLANG_PARAMETER_CATEGORY_VARYING_INPUT));
        slang::TypeReflection* type = type_layout->getType();
        if (type->getKind() == slang::TypeReflection::Kind::Struct)
        {
            const unsigned field_count = type_layout->getFieldCount();
            for (unsigned j = 0; j < field_count; ++j)
            {
                slang::VariableLayoutReflection* field = type_layout->getFieldByIndex(j);
                const auto location = base_location + static_cast<Rndr::u32>(field->getOffset(SLANG_PARAMETER_CATEGORY_VARYING_INPUT));
                ExtractVertexInputFromType(field->getName(), field->getTypeLayout(), location, out_inputs);
            }
        }
        else
        {
            ExtractVertexInputFromType(param->getName(), type_layout, base_location, out_inputs);
        }
    }
}

void ExtractNumThreads(slang::EntryPointReflection* ep, Rndr::NumThreads& out)
{
    SlangUInt thread_group_size[3];
    ep->getComputeThreadGroupSize(3, thread_group_size);
    out.x = static_cast<Rndr::u32>(thread_group_size[0]);
    out.y = static_cast<Rndr::u32>(thread_group_size[1]);
    out.z = static_cast<Rndr::u32>(thread_group_size[2]);
}

/** The diagnostic Slang wrote, after a message of our own. */
Opal::StringUtf8 WithDiagnostics(const char* message, ISlangBlob* diagnostics)
{
    const char* detail = diagnostics != nullptr ? static_cast<const char*>(diagnostics->getBufferPointer()) : "";
    Opal::Expected<Opal::StringUtf8, Opal::ErrorCode> text = Opal::Format("{}\n{}", message, detail);
    return text.HasValue() ? std::move(text).GetValue() : Opal::StringUtf8();
}

/**
 * Mark each binding with the stages whose entry points use it, from the linked program's metadata for each entry
 * point. Slang reports a binding of a WGSL or SPIR-V target as a descriptor table slot, at its space and binding. A
 * Sampler2D's sampler half has no location of its own, and is used wherever its texture is.
 */
Rndr::ErrorCode AttachStageUsage(slang::IComponentType& linked_program, slang::ProgramLayout& layout, Rndr::CompileResult& out)
{
    for (SlangUInt i = 0; i < layout.getEntryPointCount(); ++i)
    {
        const Rndr::ShaderStage stage = FromSlangStage(layout.getEntryPointByIndex(i)->getStage());
        if (stage == Rndr::ShaderStage::Unknown)
        {
            continue;
        }
        Slang::ComPtr<slang::IMetadata> metadata;
        Slang::ComPtr<ISlangBlob> diagnostics;
        if (SLANG_FAILED(linked_program.getEntryPointMetadata(static_cast<SlangInt>(i), 0, metadata.writeRef(), diagnostics.writeRef())) ||
            metadata == nullptr)
        {
            RNDR_LOG_ERROR("{}", *WithDiagnostics("Failed to get which bindings an entry point uses!", diagnostics));
            return Rndr::ErrorCode::ShaderCompilationError;
        }
        auto is_used = [&metadata](Rndr::i32 space, Rndr::i32 binding)
        {
            bool used = false;
            return SLANG_SUCCEEDED(metadata->isParameterLocationUsed(SLANG_PARAMETER_CATEGORY_DESCRIPTOR_TABLE_SLOT, static_cast<SlangUInt>(space),
                                                                     static_cast<SlangUInt>(binding), used)) &&
                   used;
        };
        const Rndr::u8 bit = Rndr::ShaderStageBit(stage);
        for (Rndr::ShaderParameter& parameter : out.parameters)
        {
            const bool has_binding = (parameter.category == Rndr::ParameterCategory::Uniform && parameter.size == 0) ||
                                     parameter.category == Rndr::ParameterCategory::Texture ||
                                     parameter.category == Rndr::ParameterCategory::Sampler ||
                                     parameter.category == Rndr::ParameterCategory::StorageBuffer;
            if (has_binding && is_used(parameter.binding_space, parameter.binding_index))
            {
                parameter.stages = static_cast<Rndr::u8>(parameter.stages | bit);
            }
        }
        if (out.global_uniform_binding_index >= 0 && is_used(out.global_uniform_binding_space, out.global_uniform_binding_index))
        {
            out.global_uniform_stages = static_cast<Rndr::u8>(out.global_uniform_stages | bit);
        }
    }
    return Rndr::ErrorCode::Success;
}

// ---------------------------------------------------------------------------
// Merge parameters helpers.
// ---------------------------------------------------------------------------

bool IsTopLevelResource(const Rndr::ShaderParameter& p)
{
    switch (p.category)
    {
        case Rndr::ParameterCategory::Texture:
        case Rndr::ParameterCategory::Sampler:
        case Rndr::ParameterCategory::StorageBuffer:
            return true;
        case Rndr::ParameterCategory::Uniform:
            return p.size == 0;
        default:
            return false;
    }
}

Rndr::ShaderParameter CloneParameter(const Rndr::ShaderParameter& p)
{
    Rndr::ShaderParameter copy;
    copy.name = p.name.Clone().GetValue();
    copy.binding_index = p.binding_index;
    copy.binding_space = p.binding_space;
    copy.offset = p.offset;
    copy.size = p.size;
    copy.array_element_count = p.array_element_count;
    copy.array_stride = p.array_stride;
    copy.category = p.category;
    copy.type_index = p.type_index;
    copy.texture_shape = p.texture_shape;
    copy.is_combined_sampler = p.is_combined_sampler;
    copy.is_writable = p.is_writable;
    return copy;
}

/** A copy for MergeParameters, whose result has no types array for a type_index to point into. */
Rndr::ShaderParameter CloneForMerge(const Rndr::ShaderParameter& p)
{
    Rndr::ShaderParameter copy = CloneParameter(p);
    copy.type_index = -1;
    return copy;
}

// ---------------------------------------------------------------------------
// GLSL post-processing.
// ---------------------------------------------------------------------------

// Slang lowers SV_InstanceID / SV_VulkanInstanceID to the Vulkan-GLSL builtin gl_InstanceIndex even
// when targeting OpenGL GLSL, but gl_InstanceIndex only exists in Vulkan GLSL - desktop GL has no
// such builtin and the shader fails to compile. The Canvas backend issues only non-base-instance
// instanced draws (glDraw*Instanced), so base instance is always 0 and the OpenGL-core gl_InstanceID
// is an exact equivalent. Rewrite every whole-token occurrence in place.
//
// The replacement is shorter than the token, so we compact into a scratch buffer (always reading from
// the original text) and swap it back, which keeps the token-boundary checks reading unmodified bytes.
void PatchGlslInstanceBuiltin(Opal::DynamicArray<Rndr::u8>& code)
{
    static constexpr char k_from[] = "gl_InstanceIndex";
    static constexpr char k_to[] = "gl_InstanceID";
    constexpr Rndr::u64 from_len = sizeof(k_from) - 1;
    constexpr Rndr::u64 to_len = sizeof(k_to) - 1;

    const Rndr::u64 size = code.GetSize();
    if (size < from_len)
    {
        return;
    }

    const auto is_ident = [](Rndr::u8 c)
    { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_'; };

    const Rndr::u8* src = code.GetData();
    Opal::DynamicArray<Rndr::u8> out;
    if (out.Resize(size) != Opal::ErrorCode::Success)  // The output is never longer than the input.
    {
        RNDR_LOG_ERROR("Out of memory patching gl_InstanceIndex, so the code is left as it was");
        return;
    }
    Rndr::u8* dst = out.GetData();

    Rndr::u64 read = 0;
    Rndr::u64 write = 0;
    while (read < size)
    {
        const bool token_match = read + from_len <= size && memcmp(src + read, k_from, from_len) == 0 &&
                                 (read == 0 || !is_ident(src[read - 1])) &&
                                 (read + from_len == size || !is_ident(src[read + from_len]));
        if (token_match)
        {
            memcpy(dst + write, k_to, to_len);
            write += to_len;
            read += from_len;
        }
        else
        {
            dst[write++] = src[read++];
        }
    }

    (void)out.Resize(write);
    code = std::move(out);
}

}  // namespace

// ---------------------------------------------------------------------------
// ShaderCompiler::Impl
// ---------------------------------------------------------------------------

namespace
{
/**
 * The one Slang global session this process has. Creating it loads Slang's core module, which costs about
 * 650 ms in a debug build - per compile, before this was shared, and it is the same session whatever is
 * being compiled. Sessions and modules stay per compile, since the SPIR-V and GLSL paths configure
 * different targets from it.
 *
 * Not synchronized. Slang does not document IGlobalSession as safe for concurrent use, and nothing in Rndr
 * compiles shaders off the main thread; the day something does, this needs a mutex rather than a comment.
 *
 * Released after main, along with every other static. If Slang's teardown ever turns out to mind that, the
 * fix is an explicit shutdown call rather than leaning harder on static destruction order.
 */
slang::IGlobalSession* GetGlobalSession()
{
    static Slang::ComPtr<slang::IGlobalSession> global_session = []
    {
        Slang::ComPtr<slang::IGlobalSession> session;
        const SlangResult result = slang::createGlobalSession(session.writeRef());
        if (SLANG_FAILED(result))
        {
            RNDR_LOG_ERROR("Failed to create Slang global session, result {}", static_cast<Rndr::i32>(result));
        }
        return session;
    }();
    // A failure is remembered rather than retried. Nothing that makes this fail - a Slang that will not load -
    // gets better between two calls in one process, and retrying would pay the load cost again to find out.
    return global_session.get();
}
}  // namespace

struct Rndr::ShaderCompiler::Impl
{
    Slang::ComPtr<slang::ISession> session;
    slang::IModule* module = nullptr;
    ShaderOutputFormat format = ShaderOutputFormat::SpirV;
};

// ---------------------------------------------------------------------------
// ShaderCompiler
// ---------------------------------------------------------------------------

Rndr::ShaderCompiler::ShaderCompiler() : m_impl(new Impl) {}

Rndr::ShaderCompiler::~ShaderCompiler()
{
    delete m_impl;
}

Rndr::ShaderCompiler::ShaderCompiler(ShaderCompiler&& other) noexcept : m_impl(other.m_impl)
{
    other.m_impl = nullptr;
}

Rndr::ShaderCompiler& Rndr::ShaderCompiler::operator=(ShaderCompiler&& other) noexcept
{
    if (this != &other)
    {
        delete m_impl;
        m_impl = other.m_impl;
        other.m_impl = nullptr;
    }
    return *this;
}

namespace
{
/**
 * A session for the format, with no search paths. A module loaded with a path finds its imports beside that path.
 * @return ErrorCode::Success, or ErrorCode::GraphicsAPIError when Slang could not be started.
 */
Rndr::ErrorCode CreateSession(Rndr::ShaderOutputFormat format, Slang::ComPtr<slang::ISession>& out_session)
{
    using Rndr::ErrorCode;
    using Rndr::ShaderOutputFormat;

    slang::IGlobalSession* global_session_ptr = GetGlobalSession();
    if (global_session_ptr == nullptr)
    {
        return ErrorCode::GraphicsAPIError;
    }
    slang::IGlobalSession& global_session = *global_session_ptr;

    slang::TargetDesc target_desc = {};
    // Preserve original Slang entry-point names in the emitted SPIR-V instead of renaming them
    // all to "main". This lets downstream consumers (e.g. spirv-reflect) look up entry points by
    // their original name. GLSL has no such option - its entry point is always "main".
    //
    // The SPIR-V options here - this one, the spirv_1_5 profile and GENERATE_SPIRV_DIRECTLY below, and the
    // row-major matrix layout - are repeated as slangc flags in RNDR_SLANGC_OPTIONS (cmake/shaders.cmake), which
    // compiles Android's shaders on the host. Change one list and the other has to follow; a [forge] case compares
    // the output. The layout is the session's default already and slangc's opposite, so it is spelled out here.
    slang::CompilerOptionEntry session_options[] = {
        {slang::CompilerOptionName::VulkanUseEntryPointName, {slang::CompilerOptionValueKind::Int, 1, 0, nullptr, nullptr}},
    };

    slang::SessionDesc session_desc = {};
    if (format == ShaderOutputFormat::Glsl)
    {
        // OpenGL-flavoured GLSL (gl_VertexID/gl_InstanceID semantics, layout(binding=...)), targeting
        // GL 4.5. No SPIR-V-specific flags or options are needed here.
        target_desc.format = SLANG_GLSL;
        target_desc.profile = global_session.findProfile("glsl_450");
    }
    else if (format == ShaderOutputFormat::Wgsl)
    {
        // WGSL takes no profile, and entry points keep their names as WGSL functions.
        target_desc.format = SLANG_WGSL;
    }
    else
    {
        target_desc.format = SLANG_SPIRV;
        target_desc.profile = global_session.findProfile(Rndr::k_spirv_profile);
        target_desc.flags = SLANG_TARGET_FLAG_GENERATE_SPIRV_DIRECTLY;
        session_desc.compilerOptionEntries = session_options;
        session_desc.compilerOptionEntryCount = sizeof(session_options) / sizeof(session_options[0]);
    }
    session_desc.targets = &target_desc;
    session_desc.targetCount = 1;
    session_desc.defaultMatrixLayoutMode = SLANG_MATRIX_LAYOUT_ROW_MAJOR;

    const SlangResult result = global_session.createSession(session_desc, out_session.writeRef());
    if (SLANG_FAILED(result))
    {
        RNDR_LOG_ERROR("Failed to create Slang session, result {}", static_cast<Rndr::i32>(result));
        return ErrorCode::GraphicsAPIError;
    }
    return ErrorCode::Success;
}
}  // namespace

Rndr::ErrorCode Rndr::ShaderCompiler::LoadModule(Opal::StringViewUtf8 source_view, ShaderOutputFormat format)
{
    OPAL_TRY_LET(const Opal::StringUtf8 source, source_view.ToString());
    m_impl->format = format;
    m_impl->module = nullptr;

    // No search paths, so the string below is the whole of what Slang sees and hashing it is exact. Setting
    // searchPaths here would let a module pull in a file this never reads, and ShaderCacheKey would go on
    // claiming a hit for a source that changed underneath it.
    const ErrorCode session_status = CreateSession(format, m_impl->session);
    if (session_status != ErrorCode::Success)
    {
        return session_status;
    }

    Slang::ComPtr<ISlangBlob> diagnostics;
    m_impl->module =
        m_impl->session->loadModuleFromSourceString("shader_module", "shader_module.slang", *source, diagnostics.writeRef());
    if (m_impl->module == nullptr)
    {
        RNDR_LOG_ERROR("{}", *WithDiagnostics("Failed to load Slang module!", diagnostics));
        return ErrorCode::ShaderCompilationError;
    }
    return ErrorCode::Success;
}

Rndr::ErrorCode Rndr::ShaderCompiler::LoadModuleFromFile(const Opal::StringUtf8& path, ShaderOutputFormat format)
{
    m_impl->format = format;
    m_impl->module = nullptr;

    if (!Opal::Exists(path))
    {
        RNDR_LOG_ERROR("Shader file does not exist: {}", *path);
        return ErrorCode::FileNotFound;
    }
    Opal::Expected<Opal::StringUtf8, Opal::ErrorCode> source = Opal::ReadFileAsString(path);
    if (!source.HasValue())
    {
        RNDR_LOG_ERROR("Failed to read shader file {}", *path);
        return ErrorCode::FileNotFound;
    }
    Opal::Expected<Opal::StringUtf8, Opal::ErrorCode> name = Opal::Paths::GetStem(path).ToString();
    if (!name.HasValue())
    {
        RNDR_LOG_ERROR("Failed to split the shader path {}", *path);
        return ErrorCode::OutOfMemory;
    }
    const ErrorCode session_status = CreateSession(format, m_impl->session);
    if (session_status != ErrorCode::Success)
    {
        return session_status;
    }

    // From the string rather than loadModule by name, so the module is this file whatever else the directory holds.
    // The path makes Slang's diagnostics and its dependency list name the file, and Slang looks for the module's
    // imports in the path's directory, so no search path is needed.
    Slang::ComPtr<ISlangBlob> diagnostics;
    m_impl->module = m_impl->session->loadModuleFromSourceString(*name.GetValue(), *path, *source.GetValue(), diagnostics.writeRef());
    if (m_impl->module == nullptr)
    {
        RNDR_LOG_ERROR("{}", *WithDiagnostics("Failed to load Slang module!", diagnostics));
        return ErrorCode::ShaderCompilationError;
    }
    return ErrorCode::Success;
}

Opal::Expected<Opal::DynamicArray<Opal::StringUtf8>, Rndr::ErrorCode> Rndr::ShaderCompiler::GetDependencies() const
{
    using Result = Opal::Expected<Opal::DynamicArray<Opal::StringUtf8>, ErrorCode>;

    if (m_impl == nullptr || m_impl->module == nullptr)
    {
        RNDR_LOG_ERROR("Listing dependencies needs a module; call LoadModule first");
        return Result(ErrorCode::InvalidArgument);
    }

    Opal::DynamicArray<Opal::StringUtf8> paths;
    const SlangInt32 count = m_impl->module->getDependencyFileCount();
    for (SlangInt32 i = 0; i < count; ++i)
    {
        const char* dependency = m_impl->module->getDependencyFilePath(i);
        if (dependency != nullptr)
        {
            OPAL_TRY_LET(Opal::StringUtf8 dependency_path, Opal::StringUtf8::Create(dependency));
            OPAL_TRY(paths.PushBack(std::move(dependency_path)));
        }
    }
    return Result(std::move(paths));
}

Opal::Expected<Opal::DynamicArray<Rndr::ShaderConstant>, Rndr::ErrorCode> Rndr::ShaderCompiler::DiscoverConstants() const
{
    using Result = Opal::Expected<Opal::DynamicArray<ShaderConstant>, ErrorCode>;

    if (m_impl == nullptr || m_impl->module == nullptr)
    {
        RNDR_LOG_ERROR("Discovering constants needs a module; call LoadModule first");
        return Result(ErrorCode::InvalidArgument);
    }

    Opal::DynamicArray<ShaderConstant> constants;
    slang::DeclReflection* root = m_impl->module->getModuleReflection();
    if (root == nullptr)
    {
        return Result(std::move(constants));
    }
    for (unsigned i = 0; i < root->getChildrenCount(); ++i)
    {
        slang::DeclReflection* decl = root->getChild(i);
        if (decl == nullptr || decl->getKind() != slang::DeclReflection::Kind::Variable)
        {
            continue;
        }
        slang::VariableReflection* variable = decl->asVariable();
        if (variable == nullptr || variable->findModifier(slang::Modifier::Static) == nullptr ||
            variable->findModifier(slang::Modifier::Const) == nullptr || !variable->hasDefaultValue())
        {
            continue;
        }
        slang::TypeReflection* type = variable->getType();
        if (type == nullptr || type->getKind() != slang::TypeReflection::Kind::Scalar)
        {
            continue;
        }

        ShaderConstant constant;
        OPAL_TRY(constant.name.Assign(variable->getName()));
        constant.scalar_type = FromSlangScalarType(type->getScalarType());
        int64_t integer_value = 0;
        if (SLANG_SUCCEEDED(variable->getDefaultValueInt(&integer_value)))
        {
            constant.is_integer = true;
            constant.integer_value = static_cast<i64>(integer_value);
        }
        else if (SLANG_FAILED(variable->getDefaultValueFloat(&constant.float_value)))
        {
            // An initializer Slang does not evaluate, such as a call. There is no value to hand on.
            continue;
        }
        OPAL_TRY(constants.PushBack(std::move(constant)));
    }
    return Result(std::move(constants));
}

Opal::Expected<Rndr::CompileResult, Rndr::ErrorCode> Rndr::ShaderCompiler::CompileModule() const
{
    using Result = Opal::Expected<CompileResult, ErrorCode>;

    if (m_impl == nullptr || m_impl->module == nullptr)
    {
        RNDR_LOG_ERROR("Compiling a module needs a module; call LoadModule first");
        return Result(ErrorCode::InvalidArgument);
    }
    if (m_impl->format == ShaderOutputFormat::Glsl)
    {
        RNDR_LOG_ERROR("GLSL holds one entry point per source; compile each with CompileEntryPoint");
        return Result(ErrorCode::InvalidArgument);
    }

    const SlangInt32 entry_point_count = m_impl->module->getDefinedEntryPointCount();
    if (entry_point_count == 0)
    {
        RNDR_LOG_ERROR("The module declares no entry point");
        return Result(ErrorCode::ShaderCompilationError);
    }
    // Held raw and released on the way out: ComPtr deletes its address-of operator, which DynamicArray's placement new
    // needs, so the array cannot hold ComPtrs.
    struct EntryPoints
    {
        Opal::DynamicArray<slang::IComponentType*> components;
        ~EntryPoints()
        {
            // The first component is the module, which the session owns.
            for (u64 i = 1; i < components.GetSize(); ++i)
            {
                (*components[i])->release();
            }
        }
    } entry_points;
    Opal::DynamicArray<slang::IComponentType*>& components = entry_points.components;
    OPAL_TRY(components.PushBack(m_impl->module));
    for (SlangInt32 i = 0; i < entry_point_count; ++i)
    {
        slang::IEntryPoint* ep = nullptr;
        m_impl->module->getDefinedEntryPoint(i, &ep);
        if (ep == nullptr)
        {
            RNDR_LOG_ERROR("Failed to get entry point {} of the module", i);
            return Result(ErrorCode::ShaderCompilationError);
        }
        OPAL_TRY(components.PushBack(ep));
    }

    Slang::ComPtr<slang::IComponentType> composite;
    Slang::ComPtr<ISlangBlob> diagnostics;
    SlangResult result = m_impl->session->createCompositeComponentType(components.GetData(), static_cast<SlangInt>(components.GetSize()),
                                                                       composite.writeRef(), diagnostics.writeRef());
    if (SLANG_FAILED(result))
    {
        RNDR_LOG_ERROR("{}", *WithDiagnostics("Failed to compose the Slang module!", diagnostics));
        return Result(ErrorCode::ShaderCompilationError);
    }
    Slang::ComPtr<slang::IComponentType> linked_program;
    result = composite->link(linked_program.writeRef(), diagnostics.writeRef());
    if (SLANG_FAILED(result))
    {
        RNDR_LOG_ERROR("{}", *WithDiagnostics("Failed to link the Slang module!", diagnostics));
        return Result(ErrorCode::ShaderCompilationError);
    }
    Slang::ComPtr<ISlangBlob> code_blob;
    result = linked_program->getTargetCode(0, code_blob.writeRef(), diagnostics.writeRef());
    if (SLANG_FAILED(result) || code_blob == nullptr)
    {
        RNDR_LOG_ERROR("{}", *WithDiagnostics("Failed to get the module's code!", diagnostics));
        return Result(ErrorCode::ShaderCompilationError);
    }

    CompileResult out;
    OPAL_TRY(out.code.Resize(code_blob->getBufferSize()));
    memcpy(out.code.GetData(), code_blob->getBufferPointer(), code_blob->getBufferSize());

    slang::ProgramLayout* layout = linked_program->getLayout();
    if (layout != nullptr)
    {
        ExtractGlobalParameters(layout, out.parameters, out);
        for (SlangUInt i = 0; i < layout->getEntryPointCount(); ++i)
        {
            slang::EntryPointReflection* ep = layout->getEntryPointByIndex(i);
            if (ep->getStage() == SLANG_STAGE_VERTEX && out.vertex_inputs.IsEmpty())
            {
                ExtractVertexInputs(ep, out.vertex_inputs);
            }
            if (ep->getStage() == SLANG_STAGE_COMPUTE)
            {
                ExtractNumThreads(ep, out.num_threads);
            }
        }
        const ErrorCode usage_result = AttachStageUsage(*linked_program, *layout, out);
        if (usage_result != ErrorCode::Success)
        {
            return Result(usage_result);
        }
        AttachSourceLocations(*m_impl->session, out);
    }
    return Result(std::move(out));
}

Opal::Expected<Opal::DynamicArray<Rndr::EntryPointInfo>, Rndr::ErrorCode> Rndr::ShaderCompiler::DiscoverEntryPoints() const
{
    using Result = Opal::Expected<Opal::DynamicArray<EntryPointInfo>, ErrorCode>;

    if (m_impl == nullptr || m_impl->module == nullptr)
    {
        RNDR_LOG_ERROR("Discovering entry points needs a module; call LoadModule first");
        return Result(ErrorCode::InvalidArgument);
    }

    Opal::DynamicArray<EntryPointInfo> entries;

    const SlangInt32 count = m_impl->module->getDefinedEntryPointCount();
    for (SlangInt32 i = 0; i < count; ++i)
    {
        Slang::ComPtr<slang::IEntryPoint> ep;
        m_impl->module->getDefinedEntryPoint(i, ep.writeRef());
        if (ep == nullptr)
        {
            continue;
        }

        slang::IComponentType* components[] = {m_impl->module, ep.get()};
        Slang::ComPtr<slang::IComponentType> linked;
        const SlangResult result = m_impl->session->createCompositeComponentType(components, 2, linked.writeRef(), nullptr);
        if (SLANG_FAILED(result))
        {
            continue;
        }

        slang::ProgramLayout* layout = linked->getLayout();
        if (layout != nullptr && layout->getEntryPointCount() > 0)
        {
            slang::EntryPointReflection* ep_ref = layout->getEntryPointByIndex(0);
            EntryPointInfo info;
            OPAL_TRY(info.name.Assign(ep_ref->getName()));
            info.stage = FromSlangStage(ep_ref->getStage());
            OPAL_TRY(entries.PushBack(std::move(info)));
        }
    }

    return Result(std::move(entries));
}

Opal::Expected<Rndr::CompileResult, Rndr::ErrorCode> Rndr::ShaderCompiler::CompileEntryPoint(Opal::StringViewUtf8 entry_point) const
{
    using Result = Opal::Expected<CompileResult, ErrorCode>;

    if (m_impl == nullptr || m_impl->module == nullptr)
    {
        RNDR_LOG_ERROR("Compiling an entry point needs a module; call LoadModule first");
        return Result(ErrorCode::InvalidArgument);
    }

    Slang::ComPtr<slang::IEntryPoint> ep;
    OPAL_TRY_LET(const Opal::StringUtf8 terminated_entry_point, entry_point.ToString());
    SlangResult result = m_impl->module->findEntryPointByName(*terminated_entry_point, ep.writeRef());
    if (SLANG_FAILED(result))
    {
        RNDR_LOG_ERROR("Failed to find entry point '{}'!", entry_point);
        return Result(ErrorCode::ShaderCompilationError);
    }

    slang::IComponentType* components[] = {m_impl->module, ep};
    Slang::ComPtr<slang::IComponentType> linked_program;
    Slang::ComPtr<ISlangBlob> diagnostics;
    result = m_impl->session->createCompositeComponentType(components, 2, linked_program.writeRef(), diagnostics.writeRef());
    if (SLANG_FAILED(result))
    {
        RNDR_LOG_ERROR("{}", *WithDiagnostics("Failed to link Slang program!", diagnostics));
        return Result(ErrorCode::ShaderCompilationError);
    }

    Slang::ComPtr<ISlangBlob> code_blob;
    result = linked_program->getEntryPointCode(0, 0, code_blob.writeRef(), diagnostics.writeRef());
    if (SLANG_FAILED(result))
    {
        RNDR_LOG_ERROR("{}", *WithDiagnostics("Failed to get entry point code!", diagnostics));
        return Result(ErrorCode::ShaderCompilationError);
    }

    CompileResult out;

    // Copy the compiled code (SPIR-V bytecode or GLSL text) into an owning array.
    const auto* code_data = static_cast<const u8*>(code_blob->getBufferPointer());
    const u64 code_size = code_blob->getBufferSize();
    OPAL_TRY(out.code.Resize(code_size));
    memcpy(out.code.GetData(), code_data, code_size);

    if (m_impl->format == ShaderOutputFormat::Glsl)
    {
        PatchGlslInstanceBuiltin(out.code);
    }

    slang::ProgramLayout* layout = linked_program->getLayout();
    if (layout != nullptr)
    {
        if (layout->getEntryPointCount() > 0)
        {
            slang::EntryPointReflection* ep_reflection = layout->getEntryPointByIndex(0);
            out.stage = FromSlangStage(ep_reflection->getStage());
        }

        ExtractParameters(layout, out);

        if (out.stage == ShaderStage::Vertex)
        {
            ExtractVertexInputs(layout->getEntryPointByIndex(0), out.vertex_inputs);
        }
        if (out.stage == ShaderStage::Compute)
        {
            ExtractNumThreads(layout->getEntryPointByIndex(0), out.num_threads);
        }
    }

    return Result(std::move(out));
}

Opal::Expected<Opal::StringUtf8, Rndr::ErrorCode> Rndr::ShaderCompiler::FindSingleEntryPoint(
    const Opal::DynamicArray<EntryPointInfo>& entries, ShaderStage target_stage, const char* stage_name)
{
    using Result = Opal::Expected<Opal::StringUtf8, ErrorCode>;

    Opal::StringUtf8 found_name;
    int count = 0;
    for (u64 i = 0; i < entries.GetSize(); ++i)
    {
        if (entries[i]->stage == target_stage)
        {
            OPAL_TRY_LET(found_name, entries[i]->name.Clone());
            ++count;
        }
    }

    if (count == 0)
    {
        RNDR_LOG_ERROR("No {} entry point found in shader source!", stage_name);
        return Result(ErrorCode::ShaderCompilationError);
    }
    if (count > 1)
    {
        RNDR_LOG_ERROR("Multiple {} entry points found, expected exactly 1!", stage_name);
        return Result(ErrorCode::ShaderCompilationError);
    }

    return Result(std::move(found_name));
}

Opal::Expected<Opal::DynamicArray<Rndr::ShaderParameter>, Rndr::ErrorCode> Rndr::ShaderCompiler::MergeParameters(
    const Opal::DynamicArray<ShaderParameter>& stage_a_params, const Opal::DynamicArray<ShaderParameter>& stage_b_params)
{
    using Result = Opal::Expected<Opal::DynamicArray<ShaderParameter>, ErrorCode>;

    Opal::DynamicArray<ShaderParameter> merged;

    // Include stage_a parameters, skip VaryingOutput (inter-stage).
    for (u64 i = 0; i < stage_a_params.GetSize(); ++i)
    {
        const ShaderParameter& p = *stage_a_params[i];
        if (p.category != ParameterCategory::VaryingOutput)
        {
            OPAL_TRY(merged.PushBack(CloneForMerge(p)));
        }
    }

    // Include stage_b parameters, skip VaryingInput (inter-stage), check for conflicts.
    for (u64 i = 0; i < stage_b_params.GetSize(); ++i)
    {
        const ShaderParameter& fp = *stage_b_params[i];
        if (fp.category == ParameterCategory::VaryingInput)
        {
            continue;
        }

        bool duplicate = false;
        for (u64 j = 0; j < merged.GetSize(); ++j)
        {
            const ShaderParameter& ep = *merged[j];
            if (ep.name == fp.name)
            {
                if (ep.category != fp.category)
                {
                    RNDR_LOG_ERROR("Parameter '{}' has conflicting types in vertex and fragment stages!", *fp.name);
                    return Result(ErrorCode::ShaderCompilationError);
                }
                duplicate = true;
                break;
            }
        }

        if (!duplicate)
        {
            if (IsTopLevelResource(fp))
            {
                for (u64 j = 0; j < merged.GetSize(); ++j)
                {
                    const ShaderParameter& ep = *merged[j];
                    if (IsTopLevelResource(ep) && ep.binding_index == fp.binding_index && ep.binding_space == fp.binding_space &&
                        ep.category != fp.category)
                    {
                        RNDR_LOG_ERROR("Binding slot conflict between shader stages! Same binding slot used for different types.");
                        return Result(ErrorCode::ShaderCompilationError);
                    }
                }
            }
            OPAL_TRY(merged.PushBack(CloneForMerge(fp)));
        }
    }

    return Result(std::move(merged));
}