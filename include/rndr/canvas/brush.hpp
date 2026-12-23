#pragma once

#include "opal/container/dynamic-array.h"
#include "opal/container/string.h"

#include "rndr/canvas/buffer.hpp"
#include "rndr/definitions.hpp"
#include "rndr/export.h"
#include "rndr/types.hpp"

#if RNDR_WEB
#include "rndr/canvas/web.hpp"
#include "rndr/core/baked-shader.hpp"
#endif

#include <cstring>
#include <type_traits>

OPAL_START_EXPORTED_TYPES

namespace Rndr
{
namespace Canvas
{

class Shader;
class Texture;

/** Simplified blend modes for the Canvas API. */
enum class BlendMode : u8
{
    /** No blending, fragment overwrites destination. */
    None,

    /** Standard alpha blending: src * src_a + dst * (1 - src_a). */
    Alpha,

    /** Additive blending: src + dst. */
    Additive,

    /** Multiply blending: src * dst. */
    Multiply,

    EnumCount
};

/** Which faces to cull. */
enum class CullMode : u8
{
    /** No culling, both faces visible. */
    None,

    /** Cull back faces (default for closed geometry). */
    Back,

    /** Cull front faces. */
    Front,

    EnumCount
};

/** How polygons are rasterized. */
enum class FillMode : u8
{
    /** Filled polygons. */
    Solid,

    /** Edge outlines only. */
    Wireframe,

    EnumCount
};

/** Vertex winding order that defines the front face. */
enum class WindingOrder : u8
{
    /** Counter-clockwise winding (OpenGL default). */
    CCW,

    /** Clockwise winding. */
    CW,

    EnumCount
};

/** Comparison function for depth and stencil tests. */
enum class CompareFunc : u8
{
    Less,
    LessEqual,
    Greater,
    GreaterEqual,
    Equal,
    NotEqual,
    Always,
    Never,
    EnumCount
};

/**
 * Describes pipeline state with sensible defaults. All fields except shader, textures, and
 * uniforms live here. Users can construct a BrushDesc, tweak the fields they care about, and
 * pass it to the Brush constructor.
 */
struct BrushDesc
{
    BlendMode blend_mode = BlendMode::None;
    bool depth_test = false;
    bool depth_write = true;
    CompareFunc depth_compare = CompareFunc::Less;
    CullMode cull_mode = CullMode::Back;
    WindingOrder winding_order = WindingOrder::CCW;
    FillMode fill_mode = FillMode::Solid;
    f32 depth_bias_factor = 0.0f;
    f32 depth_bias_units = 0.0f;

    /** When true, fragments outside the scissor rectangle are discarded. */
    bool scissor_test = false;

    /** Scissor rectangle, in window pixels with origin at the lower-left corner. */
    i32 scissor_x = 0;
    i32 scissor_y = 0;
    i32 scissor_width = 0;
    i32 scissor_height = 0;
};

#if !RNDR_WEB
/** A named uniform value stored as raw bytes. */
struct UniformBinding
{
    Opal::StringUtf8 name;
    Opal::DynamicArray<u8> data;
};

/** A named texture binding. */
struct TextureBinding
{
    Opal::StringUtf8 name;
    const Texture* texture = nullptr;
};

/** A named buffer binding (for storage buffers). */
struct BufferBinding
{
    Opal::StringUtf8 name;
    const Buffer* buffer = nullptr;
};

/**
 * A GPU uniform buffer owned by the Brush, paired with a CPU-side staging area.
 *
 * Created automatically by Brush::SetShader() based on shader reflection. One slot is created for
 * each unique UBO binding point that has uniform fields (size > 0). When SetUniform() is called,
 * the value is written into the CPU staging data at the correct offset and the slot is marked
 * dirty. Call UploadUniforms() to push all dirty slots to the GPU.
 */
struct UniformBufferSlot
{
    /** The GPU buffer that will be bound at this UBO slot during rendering. */
    Buffer gpu_buffer;

    /** CPU-side copy of the UBO data. SetUniform() writes here; UploadUniforms() pushes to GPU. */
    Opal::DynamicArray<u8> cpu_data;

    /** The UBO binding point index, matching ShaderParameter::binding_index. */
    i32 binding_index = -1;

    /** The binding space, matching ShaderParameter::binding_space (always 0 for OpenGL). */
    i32 binding_space = 0;

    /** True if cpu_data has been modified since the last UploadUniforms() call. */
    bool dirty = false;
};
#endif

/**
 * Collects all rendering state: shader, blend mode, depth test, etc. Named after the Canvas
 * metaphor — "how you paint", not "what you paint on".
 *
 * ## Uniform buffer management
 *
 * When a Shader is assigned via SetShader(), the Brush inspects the shader's reflection data and
 * automatically creates GPU uniform buffers (UniformBufferSlot) for each UBO binding point. This
 * covers both explicit `ConstantBuffer<T>` declarations and standalone global uniforms (which
 * Slang wraps into an implicit default UBO).
 *
 * The typical workflow is:
 *   1. `brush.SetShader(shader);`    — creates UBO slots from reflection.
 *   2. `brush.SetUniform("mvp", m);` — writes into the correct UBO's CPU staging data.
 *   3. `brush.UploadUniforms();`     — pushes all dirty UBOs to the GPU.
 *
 * If SetUniform() is called with a name that does not match any shader parameter (or if no shader
 * is set), the value is stored in a fallback list (GetUniforms()) for later manual handling.
 *
 * Textures and storage buffers are bound by name and stored as non-owning pointers — the user is
 * responsible for keeping those resources alive.
 *
 * ## On the web
 *
 * The shader comes from Shader::FromBaked, and the brush binds through the slots the bake generated instead of by
 * name: Set(UniformSlot<T>, const T&) writes a whole uniform struct, Set(StorageSlot<T>, const Buffer&) binds a
 * storage buffer, and Set(TextureSlot, const Texture&) binds a texture and, for a Sampler2D or SamplerCube, the
 * texture's own sampler. The brush owns a uniform buffer for each uniform binding, zeroed until set, and a bind group
 * for each group. Values are still read when the draw list executes, not when the draw is recorded. A draw whose brush
 * leaves a storage buffer, texture or sampler binding unset is skipped and logged, since WebGPU would refuse the whole
 * render pass. FillMode::Wireframe has no WebGPU equivalent: a draw with it is skipped and logged.
 */
class RNDR_API Brush
{
public:
    Brush() = default;
    explicit Brush(const BrushDesc& desc);
    Brush(const BrushDesc& desc, Opal::StringViewUtf8 debug_name);
    ~Brush();

    Brush(const Brush&) = delete;
    Brush& operator=(const Brush&) = delete;
    Brush(Brush&& other) noexcept;
    Brush& operator=(Brush&& other) noexcept;

/**
     * Copy this brush, cloning its uniform staging data and GPU uniform buffers.
     * @return The clone, or whatever cloning a uniform buffer reports.
     */
    [[nodiscard]] Opal::Expected<Brush, ErrorCode> Clone() const;

    /**
     * Set the shader program used for rendering. This also inspects the shader's reflection data
     * and creates GPU uniform buffers (UniformBufferSlot) for each UBO binding point that has
     * uniform fields. Any previously created UBO slots are destroyed and replaced.
     *
     * Requires an active OpenGL context (since it creates GPU buffers).
     */
/**
     * Assign the shader and rebuild the uniform buffer slots its reflection describes.
     * @return ErrorCode::Success, or whatever creating a uniform buffer reports.
     */
    [[nodiscard]] ErrorCode SetShader(const Shader& shader);

    /**
     * Re-point the brush at a shader that moved to a new address. The uniform slots SetShader built stay
     * valid, since they mirror the shader's reflection rather than its address; a shader with different
     * parameters goes through SetShader instead. What the renderers' move operations use, since each owns
     * both its brush and the shader member the brush points at.
     */
    void RebindShader(const Shader& shader) { m_shader = &shader; }

    /** @return Currently bound shader, or nullptr if none. */
    [[nodiscard]] const Shader* GetShader() const;

    /** Set the blend mode. */
    void SetBlendMode(BlendMode mode);

    /** Enable or disable depth testing. */
    void SetDepthTest(bool enabled);

    /** Enable or disable depth writing. Depth test must be enabled for this to have effect. */
    void SetDepthWrite(bool enabled);

    /** Set the depth comparison function. */
    void SetDepthCompare(CompareFunc func);

    /** Set the face culling mode. */
    void SetCullMode(CullMode mode);

    /** Set the front-face winding order. */
    void SetWindingOrder(WindingOrder order);

    /** Set the polygon fill mode. */
    void SetFillMode(FillMode mode);

    /**
     * Set depth bias to avoid z-fighting / shadow acne.
     * @param factor Scale factor applied to the slope of the polygon.
     * @param units Constant depth offset in units of the minimum resolvable depth difference.
     */
    void SetDepthBias(f32 factor, f32 units);

    /**
     * Enable or disable the scissor test. When enabled, fragments outside the rectangle set via
     * SetScissor() are discarded. The rectangle must be configured for the test to be meaningful.
     */
    void SetScissorTest(bool enabled);

    /**
     * Set the scissor rectangle. Coordinates are in window pixels with the origin at the lower-left
     * corner, matching OpenGL conventions. This does not implicitly enable the scissor test; call
     * SetScissorTest(true) as well.
     * @param x Left edge of the rectangle, in pixels.
     * @param y Bottom edge of the rectangle, in pixels.
     * @param width Width of the rectangle, in pixels. Must be non-negative.
     * @param height Height of the rectangle, in pixels. Must be non-negative.
     */
/** @return ErrorCode::Success, or ErrorCode::InvalidArgument for a negative width or height. */
    [[nodiscard]] ErrorCode SetScissor(i32 x, i32 y, i32 width, i32 height);

    /** @return Current pipeline state descriptor. */
    [[nodiscard]] const BrushDesc& GetDesc() const;

#if RNDR_WEB
    /**
     * Write the whole uniform struct at @p slot, to be uploaded when a draw list executes.
     * @return ErrorCode::Success, or ErrorCode::InvalidArgument when no shader is set or the slot is not a uniform
     *         buffer of the shader's of T's size.
     */
    template <typename T>
    [[nodiscard]] ErrorCode Set(UniformSlot<T> slot, const T& value)
    {
        static_assert(std::is_trivially_copyable_v<T>, "Uniform value must be trivially copyable!");
        return SetUniformBytes(slot.group, slot.binding, &value, sizeof(T));
    }

    /**
     * Bind a storage buffer, which must outlive the brush's draws.
     * @return ErrorCode::Success, or ErrorCode::InvalidArgument when no shader is set, the slot is not a storage
     *         buffer of the shader's, or the buffer is invalid, not a storage buffer, or smaller than one element.
     */
    template <typename T>
    [[nodiscard]] ErrorCode Set(StorageSlot<T> slot, const Buffer& buffer)
    {
        return SetStorageBuffer(slot.group, slot.binding, buffer, sizeof(T));
    }

    /**
     * Bind a texture, and for a Sampler2D or SamplerCube the sampler its desc describes. It must outlive the brush's
     * draws.
     * @return ErrorCode::Success, or ErrorCode::InvalidArgument when no shader is set, the slot is not a texture of
     *         the shader's, or the texture is invalid, multi-sample, or of another shape than the slot.
     */
    [[nodiscard]] ErrorCode Set(TextureSlot slot, const Texture& texture);

    /** Bind the sampler @p texture's desc describes to a sampler the shader declares alone. Reports as Set(TextureSlot). */
    [[nodiscard]] ErrorCode Set(SamplerSlot slot, const Texture& texture);

    /**
     * What the draw list calls before a draw: upload the uniforms that changed, and make again each bind group whose
     * buffers, views or samplers changed.
     * @return ErrorCode::Success, or ErrorCode::InvalidArgument with the unset binding logged.
     */
    [[nodiscard]] ErrorCode PrepareBindGroups();

    /** The bind group PrepareBindGroups made for @p group, or null. */
    [[nodiscard]] WGPUBindGroup GetNativeBindGroup(u32 group) const;
#else
    /**
     * Bind a texture by name. The name must match a texture parameter declared in the shader.
     * @param name Binding name as declared in the shader.
     * @param texture Texture to bind.
     */
    void SetTexture(const char* name, const Texture& texture);

    /**
     * Bind a buffer by name. The name must match a storage buffer parameter declared in the shader.
     * @param name Binding name as declared in the shader.
     * @param buffer Buffer to bind.
     */
    void SetBuffer(const char* name, const Buffer& buffer);

    /**
     * Set a uniform value by name. If a shader is set and the name matches a reflected uniform
     * parameter, the value is written directly into the appropriate UniformBufferSlot's CPU staging
     * data at the correct byte offset (determined by shader reflection). The slot is marked dirty
     * and will be uploaded on the next UploadUniforms() call.
     *
     * If the name does not match any reflected parameter, or if no shader is set, the value is
     * stored in the fallback uniform bindings list (accessible via GetUniforms()).
     *
     * @param name Uniform name as declared in the shader (e.g. "mvp", "tint_color").
     * @param value Value to set. Must be a trivially copyable type matching the shader declaration.
     */
    template<typename T>
    [[nodiscard]] ErrorCode SetUniform(const char* name, const T& value);

    /**
     * Set a uniform array element by base name and index.
     * @param name Array uniform name as declared in the shader (e.g. "light_colors").
     * @param index Array element index.
     * @param value Value to set.
     */
    template<typename T>
    [[nodiscard]] ErrorCode SetUniform(const char* name, i32 index, const T& value);

    /** @return Fallback uniform bindings for values that did not match any shader parameter. */
    [[nodiscard]] const Opal::DynamicArray<UniformBinding>& GetUniforms() const;

    /** @return All texture bindings. */
    [[nodiscard]] const Opal::DynamicArray<TextureBinding>& GetTextures() const;

    /** @return All buffer bindings. */
    [[nodiscard]] const Opal::DynamicArray<BufferBinding>& GetBuffers() const;

    /** Upload all dirty uniform buffers to the GPU. */
/** @return ErrorCode::Success, or whatever updating a dirty uniform buffer reports. */
    [[nodiscard]] ErrorCode UploadUniforms();

    /**
     * Apply all rendering state to the current OpenGL context. This is the method that translates
     * the Brush's high-level state into actual GL calls. Intended to be called by the DrawList
     * before issuing draw commands.
     *
     * Performs the following, in order:
     *   1. Binds the shader program (glUseProgram).
     *   2. Configures depth state (test, write, compare func).
     *   3. Configures blend state from BlendMode.
     *   4. Configures rasterizer state (cull mode, fill mode, depth bias, scissor test).
     *   5. Uploads dirty uniform buffers to the GPU (UploadUniforms).
     *   6. Binds UBOs to their respective binding points (glBindBufferBase).
     *   7. Binds textures to their respective texture units (glBindTextureUnit).
     *   8. Binds storage buffers to their respective binding points (glBindBufferBase).
     *
     * Requires a valid shader (IsValid() must be true) and an active OpenGL context.
     */
/** @return ErrorCode::Success, or whatever uploading the dirty uniform buffers reports. */
    [[nodiscard]] ErrorCode Apply();

    /** @return All uniform buffer slots created from shader reflection. */
    [[nodiscard]] const Opal::DynamicArray<UniformBufferSlot>& GetUniformBufferSlots() const;
#endif

    /** @return Debug name of this brush. */
    [[nodiscard]] const Opal::StringUtf8& GetDebugName() const;

    /** @return True if a shader has been assigned. */
    [[nodiscard]] bool IsValid() const;

private:
#if RNDR_WEB
    /** What is bound at one entry of the shader's binding table, kept at the same index. */
    struct WebBinding
    {
        /** A storage buffer the caller owns. */
        const Buffer* buffer = nullptr;

        /** A texture the caller owns, or the texture whose sampler a sampler binding takes. */
        const Texture* texture = nullptr;

        /** The brush's own buffer of a uniform binding, and what is written into it next. */
        Buffer uniform;
        Opal::DynamicArray<u8> staging;
        bool dirty = false;
    };

    /** A bind group, and the WebGPU objects it was made from, which decide when it is made again. */
    struct WebGroup
    {
        WebBindGroup bind_group;
        Opal::DynamicArray<const void*> made_from;
    };

    /** The index in the shader's binding table of @p group and @p binding, or -1 with the error logged. */
    [[nodiscard]] i64 FindBinding(u32 group, u32 binding, const char* what) const;
    [[nodiscard]] ErrorCode SetUniformBytes(u32 group, u32 binding, const void* data, u64 size);
    [[nodiscard]] ErrorCode SetStorageBuffer(u32 group, u32 binding, const Buffer& buffer, u64 element_size);
    [[nodiscard]] ErrorCode SetTextureBinding(u32 group, u32 binding, const Texture& texture, bool as_sampler);

    Opal::StringUtf8 m_debug_name;
    const Shader* m_shader = nullptr;
    BrushDesc m_desc;
    Opal::DynamicArray<WebBinding> m_web_bindings;
    Opal::DynamicArray<WebGroup> m_web_groups;
#else
    /** Non-template core of SetUniform. Routes data to the matching UBO slot or fallback list. */
    [[nodiscard]] ErrorCode SetUniformRaw(const char* name, const void* data, u64 size);

    /** Non-template core of SetUniform for array elements. */
    [[nodiscard]] ErrorCode SetUniformRaw(const char* name, i32 index, const void* data, u64 size);

    /**
     * Scan the current shader's parameters and create one UniformBufferSlot for each unique UBO
     * binding point that has uniform fields (size > 0). Called automatically by SetShader().
     */
    [[nodiscard]] ErrorCode CreateUniformBufferSlots();
    Opal::StringUtf8 m_debug_name;
    const Shader* m_shader = nullptr;
    BrushDesc m_desc;
    Opal::DynamicArray<UniformBinding> m_uniforms;
    Opal::DynamicArray<TextureBinding> m_textures;
    Opal::DynamicArray<BufferBinding> m_buffers;
    Opal::DynamicArray<UniformBufferSlot> m_uniform_buffer_slots;
#endif
};

#if !RNDR_WEB
template<typename T>
Rndr::ErrorCode Brush::SetUniform(const char* name, const T& value)
{
    static_assert(std::is_trivially_copyable_v<T>, "Uniform value must be trivially copyable!");
    return SetUniformRaw(name, &value, sizeof(T));
}

template<typename T>
Rndr::ErrorCode Brush::SetUniform(const char* name, i32 index, const T& value)
{
    static_assert(std::is_trivially_copyable_v<T>, "Uniform value must be trivially copyable!");
    return SetUniformRaw(name, index, &value, sizeof(T));
}
#endif

}  // namespace Canvas
}  // namespace Rndr

OPAL_END_EXPORTED_TYPES
