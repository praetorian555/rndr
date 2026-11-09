#pragma once

#include "rndr/types.hpp"

/**
 * What the bake tool's generated code is made of. A baked shader is compiled on the host, so a build without a shader
 * compiler - the web build - holds it as code and reflection in constants. Nothing here depends on the compiler, which
 * is why the enums repeat the few values of shader-compiler.hpp that a baked shader needs.
 */
namespace Rndr
{

/** What a binding of a baked shader holds, which decides its bind group layout entry. */
enum class BakedBindingKind : u8
{
    UniformBuffer,
    ReadOnlyStorageBuffer,
    StorageBuffer,
    Texture,
    Sampler,
};

/** The view dimension of a texture binding. None for anything that is not a texture. */
enum class BakedTextureShape : u8
{
    None,
    Texture1D,
    Texture2D,
    Texture3D,
    TextureCube,
};

enum class BakedStage : u8
{
    Vertex,
    Fragment,
    Compute,
};

/** Bits of BakedBinding::stages, one per BakedStage. */
inline constexpr u32 k_baked_stage_vertex = 1u << static_cast<u32>(BakedStage::Vertex);
inline constexpr u32 k_baked_stage_fragment = 1u << static_cast<u32>(BakedStage::Fragment);
inline constexpr u32 k_baked_stage_compute = 1u << static_cast<u32>(BakedStage::Compute);

/** The scalar of a vertex input. */
enum class BakedScalarType : u8
{
    Float32,
    Int32,
    UInt32,
};

/** The binding a TextureSlot has for its sampler when the shader declares the texture alone. */
inline constexpr u32 k_baked_no_binding = 0xFFFFFFFFu;

struct BakedBinding
{
    /** The parameter's name in the shader. Both halves of a Sampler2D carry it. */
    const char* name = nullptr;
    u32 group = 0;
    u32 binding = 0;
    BakedBindingKind kind = BakedBindingKind::UniformBuffer;
    BakedTextureShape texture_shape = BakedTextureShape::None;

    /** The smallest size a buffer bound here may have: the struct of a uniform buffer, one element of a storage buffer. */
    u32 min_size = 0;

    /**
     * The stages whose entry points use the binding, as k_baked_stage_ bits: a bind group layout entry's visibility.
     * WebGPU refuses a writable storage buffer visible to the vertex stage, so visibility cannot be every stage. A binding
     * no stage uses is 0 and stays in the table, since Slang still gives it its place.
     */
    u32 stages = 0;
};

struct BakedEntryPoint
{
    const char* name = nullptr;
    BakedStage stage = BakedStage::Vertex;
};

struct BakedVertexInput
{
    const char* name = nullptr;
    u32 location = 0;
    BakedScalarType scalar_type = BakedScalarType::Float32;
    u32 component_count = 0;
};

/** One compiled module: the code of every entry point in it, and what binding it takes. */
struct BakedShader
{
    /** WGSL text, NUL-terminated. code_size does not count the terminator. */
    const char* code = nullptr;
    u64 code_size = 0;

    const BakedEntryPoint* entry_points = nullptr;
    u64 entry_point_count = 0;

    /** Sorted by group, then binding. */
    const BakedBinding* bindings = nullptr;
    u64 binding_count = 0;

    /** The vertex entry point's inputs, by location. */
    const BakedVertexInput* vertex_inputs = nullptr;
    u64 vertex_input_count = 0;

    /** The compute entry point's thread group size, or zeros when the module has none. */
    u32 num_threads_x = 0;
    u32 num_threads_y = 0;
    u32 num_threads_z = 0;
};

/**
 * The name of the shader's one entry point of the stage, or nullptr when it has none. With more than one, the first.
 */
inline const char* FindBakedEntryPoint(const BakedShader& shader, BakedStage stage)
{
    for (u64 i = 0; i < shader.entry_point_count; ++i)
    {
        if (shader.entry_points[i].stage == stage)
        {
            return shader.entry_points[i].name;
        }
    }
    return nullptr;
}

/** A uniform buffer the shader reads, whose contents are a T. */
template <typename T>
struct UniformSlot
{
    using Type = T;
    u32 group = 0;
    u32 binding = 0;
};

/** A storage buffer the shader reads, or writes when writable, whose elements are each a T. */
template <typename T>
struct StorageSlot
{
    using ElementType = T;
    u32 group = 0;
    u32 binding = 0;
    bool writable = false;
};

/**
 * A texture, and the sampler that goes with it. A Sampler2D or SamplerCube is one parameter in Slang and two bindings
 * in WGSL, the texture's and then the sampler's. A texture declared alone has k_baked_no_binding for its sampler.
 */
struct TextureSlot
{
    u32 group = 0;
    u32 texture_binding = 0;
    u32 sampler_binding = k_baked_no_binding;
};

/** A sampler declared alone. */
struct SamplerSlot
{
    u32 group = 0;
    u32 binding = 0;
};

}  // namespace Rndr
