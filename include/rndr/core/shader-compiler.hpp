#pragma once

#include "opal/container/dynamic-array.h"
#include "opal/container/expected.h"
#include "opal/container/string.h"

#include "rndr/error-codes.hpp"
#include "rndr/export.h"
#include "rndr/types.hpp"

OPAL_START_EXPORTED_TYPES

namespace Rndr
{

/** Shader stage type. */
enum class ShaderStage : u8
{
    Vertex,
    Fragment,
    Compute,
    Unknown,
};

/** Output format the Slang module is compiled to. */
enum class ShaderOutputFormat : u8
{
    /** SPIR-V bytecode, consumed directly by the Forge (Vulkan) backend. */
    SpirV,

    /** OpenGL GLSL source text, consumed by the Canvas (OpenGL) backend via glShaderSource. */
    Glsl,

    /**
     * WGSL source text, which a browser's createShaderModule takes. Compiled on the host by the bake tool, since there
     * is no Slang in a web build. Layouts in the reflection follow WGSL's rules.
     */
    Wgsl,
};

/**
 * The SPIR-V version ShaderCompiler emits, as a Slang profile name: 1.5, or 1.4 in a RNDR_FORGE_VULKAN_1_1 build,
 * the newest Vulkan 1.1 takes through VK_KHR_spirv_1_4. 1.3 would need no extension, but Slang writes some
 * specialization constant arithmetic in a form SPIR-V only allows from 1.4. RNDR_SLANGC_OPTIONS follows the same flag.
 */
#if defined(RNDR_FORGE_VULKAN_1_1)
inline constexpr const char* k_spirv_profile = "spirv_1_4";
#else
inline constexpr const char* k_spirv_profile = "spirv_1_5";
#endif

/** Compute shader thread group size, extracted from shader reflection. */
struct NumThreads
{
    u32 x = 0;
    u32 y = 0;
    u32 z = 0;
};

/** Scalar type of a vertex input attribute, or of a value in a type layout. */
enum class ScalarType : u8
{
    Unknown,
    Float32,
    Int32,
    UInt32,
    Bool,
};

/** The shape of a texture parameter. */
enum class TextureShape : u8
{
    None,
    Texture1D,
    Texture2D,
    Texture3D,
    TextureCube,
};

/** What a ShaderTypeLayout describes. */
enum class ShaderTypeKind : u8
{
    Scalar,
    Vector,
    Matrix,
    Array,
    Struct,

    /** A texture, a sampler, a buffer or anything else with no layout of its own in memory. */
    Other,
};

/** A field of a struct ShaderTypeLayout. */
struct ShaderField
{
    Opal::StringUtf8 name;

    /** Byte offset from the start of the struct. */
    u32 offset = 0;

    /** Index into CompileResult::types. */
    i32 type_index = -1;

    /**
     * Where the field is declared, for a message about it: the file, and its line counted from 1. Empty and 0 when
     * unknown. Only CompileModule fills them in.
     */
    Opal::StringUtf8 source_path;
    u32 source_line = 0;
};

/**
 * The memory layout of a type, as reflection gives it under the output format's rules: WGSL's for Wgsl. Types refer to
 * each other by index into the CompileResult::types array that holds them, so a nested struct or an array of structs is
 * a chain of indices rather than a tree.
 */
struct ShaderTypeLayout
{
    ShaderTypeKind kind = ShaderTypeKind::Other;

    /** The struct's name, empty for any other kind and for the struct inside a cbuffer, which has none. */
    Opal::StringUtf8 name;

    /** The scalar of a scalar, vector or matrix. */
    ScalarType scalar_type = ScalarType::Unknown;

    /** 1 and 1 for a scalar, 1 and the component count for a vector, rows and columns for a matrix. */
    u32 rows = 0;
    u32 columns = 0;

    /** For an array: the element count, 0 when unbounded, the byte stride between elements, and the element's type. */
    u32 element_count = 0;
    u32 stride = 0;
    i32 element_type_index = -1;

    /** Size and alignment in bytes. Both 0 for Other. */
    u32 size = 0;
    u32 alignment = 0;

    /** The fields of a struct, in declaration order. */
    Opal::DynamicArray<ShaderField> fields;
};

/** A `static const` value the module declares, such as a flag the CPU sets to match it. */
struct ShaderConstant
{
    Opal::StringUtf8 name;

    /** Float32, Int32, UInt32 or Bool. */
    ScalarType scalar_type = ScalarType::Unknown;

    /** True when integer_value holds the value; otherwise float_value does. */
    bool is_integer = false;
    i64 integer_value = 0;
    f32 float_value = 0.0f;
};

/**
 * Describes what kind of resource a shader parameter represents. Extracted from Slang reflection
 * and used to decide how to bind the resource (e.g., as a UBO, texture, or SSBO).
 */
enum class ParameterCategory : u8
{
    /** Uniform buffer data. Top-level declarations (ConstantBuffer/ParameterBlock) have size == 0.
     *  Individual fields within a UBO, or standalone global uniforms, have size > 0 and a valid
     *  offset within their parent UBO. */
    Uniform,

    /** Sampled texture (e.g., Texture2D, Sampler2D). */
    Texture,

    /** Sampler state (e.g., SamplerState). */
    Sampler,

    /** Read-write storage buffer (e.g., RWStructuredBuffer). */
    StorageBuffer,

    /** Vertex stage input (e.g., struct fields marked as vertex attributes). */
    VaryingInput,

    /** Inter-stage output (e.g., vertex-to-fragment varyings). */
    VaryingOutput,

    EnumCount,
};

/**
 * A single shader parameter extracted from Slang reflection. Parameters are organized as follows:
 *
 * **Explicit ConstantBuffer / ParameterBlock:**
 *   A top-level entry with `size == 0` acts as a UBO declaration (identified by binding_index).
 *   Its individual fields are separate ShaderParameter entries with `size > 0`, sharing the same
 *   binding_index. The offset is the byte offset of that field within the UBO.
 *
 *   Example: `ConstantBuffer<Material> material;` produces:
 *     - { name="material", binding_index=0, size=0 }  (top-level UBO declaration)
 *     - { name="color",    binding_index=0, size=16, offset=0  }  (field)
 *     - { name="roughness",binding_index=0, size=4,  offset=16 }  (field)
 *
 * **Standalone global uniforms:**
 *   Globals like `float4x4 mvp;` are implicitly wrapped into a default UBO by Slang. Each appears
 *   as a ShaderParameter with `size > 0` and a valid offset. Multiple standalone globals share the
 *   same binding_index (the implicit default UBO).
 *
 *   Example: `float4x4 mvp; float4 tint_color;` produces:
 *     - { name="mvp",        binding_index=0, size=64, offset=0  }
 *     - { name="tint_color", binding_index=0, size=16, offset=64 }
 */
struct ShaderParameter
{
    /** Parameter name as declared in the shader source. */
    Opal::StringUtf8 name;

    /** GPU binding slot index (e.g., UBO binding point, texture unit). */
    i32 binding_index = -1;

    /** Binding space / descriptor set (always 0 for OpenGL). */
    i32 binding_space = 0;

    /** Byte offset within the parent UBO. Only meaningful for Uniform params with size > 0. */
    i32 offset = 0;

    /** Size in bytes. Zero for top-level UBO declarations and non-uniform params. */
    i32 size = 0;

    /** Number of elements if this parameter is an array. Zero means it is not an array. */
    i32 array_element_count = 0;

    /** Byte stride between consecutive array elements. Only meaningful when array_element_count > 0. */
    i32 array_stride = 0;

    /** What kind of resource this parameter represents. */
    ParameterCategory category = ParameterCategory::EnumCount;

    /**
     * Index into CompileResult::types of what this parameter holds, or -1 when it holds no data: a texture or a
     * sampler. A uniform field or a bare global points at its own type, a top-level uniform buffer at the struct
     * inside it, and a structured buffer at its element.
     */
    i32 type_index = -1;

    /** The texture's shape, for a Texture parameter. */
    TextureShape texture_shape = TextureShape::None;

    /** True for a texture and sampler declared as one, such as Sampler2D, which WGSL splits into two bindings. */
    bool is_combined_sampler = false;

    /** True for a storage buffer the shader may write, such as RWStructuredBuffer. */
    bool is_writable = false;

    /**
     * The stages whose entry points use the binding, as ShaderStageBit values ORed together. 0 for a binding no entry
     * point uses, and for the fields of a uniform buffer and the bare globals, which have no binding of their own. Only
     * CompileModule fills it in.
     */
    u8 stages = 0;
};

/** @return The bit of @p stage in ShaderParameter::stages. */
constexpr u8 ShaderStageBit(ShaderStage stage)
{
    return static_cast<u8>(1u << static_cast<u8>(stage));
}

/**
 * Describes a single vertex input attribute extracted from shader reflection.
 * For struct vertex inputs, each field is a separate VertexInputAttribute.
 */
struct VertexInputAttribute
{
    /** Attribute name as declared in the shader source (e.g., "position", "uv"). */
    Opal::StringUtf8 name;

    /** Number of vector components (1-4). */
    u8 component_count = 0;

    /** Scalar type of the attribute. */
    ScalarType scalar_type = ScalarType::Unknown;

    /** The attribute's location, @location in WGSL. */
    u32 location = 0;
};

/** Information about a discovered entry point. */
struct EntryPointInfo
{
    Opal::StringUtf8 name;
    ShaderStage stage = ShaderStage::Unknown;
};

/** Result of compiling a single entry point, or a whole module through CompileModule. */
struct CompileResult
{
    /** Compiled code: SPIR-V bytecode, or GLSL or WGSL source text, depending on the
     *  ShaderOutputFormat the module was loaded with. */
    Opal::DynamicArray<u8> code;

    /** Detected shader stage. Unknown for a whole module. */
    ShaderStage stage = ShaderStage::Unknown;

    /** Reflection parameters extracted from the compiled program. A whole module's are its global ones alone. */
    Opal::DynamicArray<ShaderParameter> parameters;

    /** Vertex input attributes, of the vertex stage entry point or of a whole module's one vertex entry point. */
    Opal::DynamicArray<VertexInputAttribute> vertex_inputs;

    /** Compute thread group size, of the compute stage entry point or of a whole module's one compute entry point. */
    NumThreads num_threads;

    /** The type layouts the parameters' type_index refer to. */
    Opal::DynamicArray<ShaderTypeLayout> types;

    /**
     * Where Slang put the buffer that holds the bare `uniform` globals, and the struct of them in types. Each global is
     * also a parameter of its own, whose binding_index is then its byte offset in this buffer rather than a binding.
     * -1 and -1 when the module declares no bare globals.
     */
    i32 global_uniform_binding_index = -1;
    i32 global_uniform_binding_space = 0;
    i32 global_uniform_type_index = -1;

    /** The stages that use the buffer of bare globals, as ShaderParameter::stages. Only CompileModule fills it in. */
    u8 global_uniform_stages = 0;
};

/**
 * Compiles Slang shader source to SPIR-V (Forge/Vulkan), GLSL (Canvas/OpenGL) or WGSL (the bake tool, for Canvas on the
 * web) and extracts reflection data. This is the shared compilation layer used by both APIs; the desired output
 * format is selected when the module is loaded.
 *
 * Nothing here throws. Every call that can fail reports a Rndr::ErrorCode and writes the detail - which Slang
 * diagnostic, which entry point - to the log, the same way Forge, Canvas and the audio subsystem do. What a
 * caller gets back is a code it can switch on rather than a message it has to parse.
 *
 * Usage:
 * @code
 *   ShaderCompiler compiler;
 *   if (compiler.LoadModule(slang_source, ShaderOutputFormat::Glsl) != ErrorCode::Success) { ... }
 *   auto entries = compiler.DiscoverEntryPoints();
 *   auto vs_name = ShaderCompiler::FindSingleEntryPoint(entries.GetValue(), ShaderStage::Vertex, "vertex");
 *   auto result = compiler.CompileEntryPoint(vs_name.GetValue());
 *   // result.GetValue().code contains the compiled code (GLSL text here)
 *   // result.GetValue().parameters contains reflection data
 * @endcode
 */
class RNDR_SHADER_COMPILER_API ShaderCompiler
{
public:
    ShaderCompiler();
    ~ShaderCompiler();

    ShaderCompiler(const ShaderCompiler&) = delete;
    ShaderCompiler& operator=(const ShaderCompiler&) = delete;
    ShaderCompiler(ShaderCompiler&& other) noexcept;
    ShaderCompiler& operator=(ShaderCompiler&& other) noexcept;

    /**
     * Load a Slang module from source code in memory, targeting the given output format. Every other call on
     * this object needs a module, so a failure here is the end of the sequence rather than something to
     * continue past.
     * @return ErrorCode::Success, ErrorCode::GraphicsAPIError when Slang itself could not be started, or
     *         ErrorCode::ShaderCompilationError when the source did not compile - the Slang diagnostic is
     *         logged.
     */
    [[nodiscard]] ErrorCode LoadModule(Opal::StringViewUtf8 source, ShaderOutputFormat format = ShaderOutputFormat::SpirV);

    /**
     * Load a Slang module from a file. Slang looks for its imports in the file's directory, so the module may `import`
     * others beside it. What the bake tool uses. A run-time compile goes through LoadModule instead, whose source is
     * the whole of what Slang sees, so that a shader cache keyed by the source cannot miss an imported file's change.
     * @return ErrorCode::Success, ErrorCode::FileNotFound when the path names nothing or cannot be read,
     *         ErrorCode::GraphicsAPIError when Slang itself could not be started, or ErrorCode::ShaderCompilationError
     *         when the source or a module it imports did not compile - the Slang diagnostic is logged.
     */
    [[nodiscard]] ErrorCode LoadModuleFromFile(const Opal::StringUtf8& path, ShaderOutputFormat format = ShaderOutputFormat::SpirV);

    /**
     * The files the loaded module was built from: its own and every one it imports, as absolute paths, for a build
     * step's depfile. A module from LoadModule lists the name Slang gave its source, which is no file.
     * @return The paths, or ErrorCode::InvalidArgument when no module has been loaded.
     */
    [[nodiscard]] Opal::Expected<Opal::DynamicArray<Opal::StringUtf8>, ErrorCode> GetDependencies() const;

    /**
     * The `static const` values of a scalar type the loaded module declares at its top level, in declaration order. An
     * integer comes back as one even when it would also read as a float.
     * @return The constants, or ErrorCode::InvalidArgument when no module has been loaded.
     */
    [[nodiscard]] Opal::Expected<Opal::DynamicArray<ShaderConstant>, ErrorCode> DiscoverConstants() const;

    /**
     * Compile every entry point of the loaded module into one piece of code, with the global parameters' reflection,
     * the vertex inputs of its one vertex entry point and the thread group size of its one compute entry point. A WGSL
     * module holds all of them, so a browser creates one shader module from it. Struct fields carry where they are
     * declared.
     * @return The code and its reflection, ErrorCode::InvalidArgument when no module has been loaded or it was loaded as
     *         GLSL, which holds a single entry point, or ErrorCode::ShaderCompilationError when the module declares no
     *         entry point or Slang refused to compile it.
     */
    [[nodiscard]] Opal::Expected<CompileResult, ErrorCode> CompileModule() const;

    /**
     * Discover all annotated entry points in the loaded module. An entry point Slang refuses to lay out is
     * skipped rather than reported, so an empty array means the source declares none.
     * @return The entry points, or ErrorCode::InvalidArgument when no module has been loaded.
     */
    [[nodiscard]] Opal::Expected<Opal::DynamicArray<EntryPointInfo>, ErrorCode> DiscoverEntryPoints() const;

    /**
     * Compile a specific entry point to the loaded output format and extract reflection data.
     * @return The compiled code and its reflection, ErrorCode::InvalidArgument when no module has been
     *         loaded, or ErrorCode::ShaderCompilationError when Slang refused the entry point.
     */
    [[nodiscard]] Opal::Expected<CompileResult, ErrorCode> CompileEntryPoint(Opal::StringViewUtf8 entry_point) const;

    /**
     * Find exactly one entry point of the given stage.
     * @return The name, or ErrorCode::ShaderCompilationError when the source declares none of that stage or
     *         more than one - neither leaves a caller a choice about what to compile.
     */
    [[nodiscard]] static Opal::Expected<Opal::StringUtf8, ErrorCode> FindSingleEntryPoint(
        const Opal::DynamicArray<EntryPointInfo>& entries, ShaderStage target_stage, const char* stage_name);

    /**
     * Merge parameters from two shader stages, resolving duplicates and checking for conflicts.
     * Skips VaryingOutput from stage_a and VaryingInput from stage_b (inter-stage varyings). The merged parameters
     * have a type_index of -1, since each stage's indices point into that stage's own types.
     * @return The merged parameters, or ErrorCode::ShaderCompilationError when the two stages disagree about
     *         what a name means or share a binding slot between different kinds of resource.
     */
    [[nodiscard]] static Opal::Expected<Opal::DynamicArray<ShaderParameter>, ErrorCode> MergeParameters(
        const Opal::DynamicArray<ShaderParameter>& stage_a_params,
        const Opal::DynamicArray<ShaderParameter>& stage_b_params);

private:
    struct Impl;
    Impl* m_impl = nullptr;
};

}  // namespace Rndr

OPAL_END_EXPORTED_TYPES