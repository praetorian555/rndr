#pragma once

#include "opal/container/dynamic-array.h"
#include "opal/container/expected.h"
#include "opal/container/string.h"

#include "rndr/canvas/context.hpp"
#include "rndr/canvas/vertex-layout.hpp"
#include "rndr/core/shader-compiler.hpp"
#include "rndr/export.h"

#if RNDR_WEB
#include "rndr/core/baked-shader.hpp"
#endif

OPAL_START_EXPORTED_TYPES

namespace Rndr
{
namespace Canvas
{

// Backward compatibility — these types moved to Rndr namespace in core/shader-compiler.hpp.
using NumThreads = Rndr::NumThreads;
using ParameterCategory = Rndr::ParameterCategory;
using ShaderParameter = Rndr::ShaderParameter;

/**
 * A compiled GPU shader program. Slang source is compiled to SPIR-V and linked into an OpenGL
 * program.
 *
 * For graphics shaders, the program contains both vertex and fragment stages. Reflection data from
 * both stages is merged. For compute shaders, the program contains a single compute stage.
 *
 * Entry points are auto-discovered from [shader("vertex")], [shader("fragment")], and
 * [shader("compute")] annotations. Single-source factory methods auto-detect whether the source
 * is a graphics shader (exactly one vertex + one fragment entry point) or a compute shader
 * (exactly one compute entry point). Two-source factory methods are graphics-only.
 *
 * On the web there is no shader compiler: a shader is a BakedShader that rndr_bake generated at build time, made with
 * FromBaked, and its parameters are reached through the slots the bake generated rather than by name.
 */
class RNDR_API Shader
{
public:
#if RNDR_WEB
    /**
     * Create a shader from a baked one: its WGSL module, a bind group layout per group from the binding table, and the
     * pipeline layout over them, so that bind groups exist before any pipeline does. The baked shader is referenced,
     * not copied, and must outlive the shader; the generated k_shader constants do.
     * @return The shader, ErrorCode::InvalidArgument for a baked shader with no code or with neither a vertex and a
     *         fragment entry point nor a compute one, ErrorCode::NoGraphicsDevice without a Canvas context, or
     *         ErrorCode::ShaderCompilationError for vertex inputs that map to no Attrib. The reason is logged.
     */
    [[nodiscard]] static Opal::Expected<Shader, ErrorCode> FromBaked(const BakedShader& baked, Opal::StringViewUtf8 debug_name = "");
#else
    /**
     * Create a shader program from a single source file containing both vertex and fragment entry
     * points.
     * @param path Path to the Slang source file.
     * @param debug_name Name used for debug.
     * @return The shader, ErrorCode::FileNotFound when the path names nothing,
     *         ErrorCode::InvalidArgument for an empty file, or whatever compiling the source reports.
     *         The reason is logged at error level.
     */
    [[nodiscard]] static Opal::Expected<Shader, ErrorCode> FromSource(Opal::StringViewUtf8 path, Opal::StringViewUtf8 debug_name = "");

    /**
     * Create a shader program from source code in memory containing both vertex and fragment entry
     * points.
     * @param source Slang shader source code.
     * @param debug_name Name used for debug. Empty by default.
     * @return The shader, ErrorCode::InvalidArgument for empty source,
     *         ErrorCode::ShaderCompilationError when the source does not compile or its entry points do
     *         not line up, or ErrorCode::ShaderLinkingError when the GL program does not link. The
     *         compiler's message goes to the log.
     */
    [[nodiscard]] static Opal::Expected<Shader, ErrorCode> FromSourceInMemory(Opal::StringViewUtf8 source,
                                                                              Opal::StringViewUtf8 debug_name = "");

    /**
     * Create a shader program from two separate source files for vertex and fragment stages.
     * @param vertex_path Path to the vertex stage Slang source file.
     * @param fragment_path Path to the fragment stage Slang source file.
     * @param debug_name Name used for debug. Empty by default.
     * @return The shader, ErrorCode::FileNotFound when either path names nothing,
     *         ErrorCode::InvalidArgument for an empty file, or whatever compiling the sources reports.
     */
    [[nodiscard]] static Opal::Expected<Shader, ErrorCode> FromSources(Opal::StringViewUtf8 vertex_path,
                                                                       Opal::StringViewUtf8 fragment_path,
                                                                       Opal::StringViewUtf8 debug_name = "");

    /**
     * Create a shader program from two separate source strings for vertex and fragment stages.
     * @param vertex_source Slang source code for the vertex stage.
     * @param fragment_source Slang source code for the fragment stage.
     * @param debug_name Name used for debug. Empty by default.
     * @return The shader, ErrorCode::InvalidArgument for empty source,
     *         ErrorCode::ShaderCompilationError when a source does not compile or its entry points do not
     *         line up, or ErrorCode::ShaderLinkingError when the GL program does not link.
     */
    [[nodiscard]] static Opal::Expected<Shader, ErrorCode> FromSourcesInMemory(Opal::StringViewUtf8 vertex_source,
                                                                               Opal::StringViewUtf8 fragment_source,
                                                                               Opal::StringViewUtf8 debug_name = "");
#endif

    Shader() = default;
    ~Shader();

    Shader(const Shader&) = delete;
    Shader& operator=(const Shader&) = delete;
    Shader(Shader&& other) noexcept;
    Shader& operator=(Shader&& other) noexcept;

    /**
     * Create a deep copy by recompiling from the stored source.
     * @return The clone, ErrorCode::InvalidArgument for an invalid shader, or whatever recompiling
     *         reports.
     */
    [[nodiscard]] Opal::Expected<Shader, ErrorCode> Clone() const;

    /** Release the GL program and clear all reflection data. */
    void Destroy();

    /** @return True if this shader holds a valid GL program. */
    [[nodiscard]] bool IsValid() const;

#if RNDR_WEB
    /** @return The baked shader this one was made from, or nullptr for an invalid shader. */
    [[nodiscard]] const BakedShader* GetBaked() const;

    [[nodiscard]] WGPUShaderModule GetNativeModule() const;
    [[nodiscard]] WGPUPipelineLayout GetNativePipelineLayout() const;

    /** Bind groups 0 to GetBindGroupCount() - 1 each have a layout, empty for a group no binding uses. */
    [[nodiscard]] u32 GetBindGroupCount() const;
    [[nodiscard]] WGPUBindGroupLayout GetNativeBindGroupLayout(u32 group) const;
#else
    /** @return The underlying OpenGL program handle. */
    [[nodiscard]] u32 GetNativeHandle() const;

    /**
     * @return All parameters extracted from shader reflection (uniforms, textures, samplers,
     *         storage buffers, and varying inputs/outputs). See ShaderParameter for the layout
     *         conventions.
     */
    [[nodiscard]] const Opal::DynamicArray<ShaderParameter>& GetParameters() const;

    /**
     * Look up a parameter by name.
     * @param name Parameter name as declared in the shader source.
     * @return Pointer to the parameter, or nullptr if not found.
     */
    [[nodiscard]] const ShaderParameter* FindParameter(Opal::StringViewUtf8 name) const;
#endif

    /** @return Vertex layout inferred from shader reflection. Empty for compute shaders. */
    [[nodiscard]] const VertexLayout& GetVertexLayout() const;

    /** @return Compute shader thread group size. All zeros for non-compute shaders. */
    [[nodiscard]] const NumThreads& GetNumThreads() const;

private:
#if RNDR_WEB
    const BakedShader* m_baked = nullptr;
    WebShaderModule m_module;
    Opal::DynamicArray<WebBindGroupLayout> m_bind_group_layouts;
    WebPipelineLayout m_pipeline_layout;
    Opal::StringUtf8 m_debug_name;
#else
    /** OpenGL program handle. 0 means invalid. */
    u32 m_program = 0;

    /** Debug name. */
    Opal::StringUtf8 m_debug_name;

    /** Original Slang source, retained for Clone(). For two-source shaders this is the vertex source. */
    Opal::StringUtf8 m_vertex_source;
    Opal::StringUtf8 m_vertex_entry;

    /** Fragment source, only populated for two-source shaders (FromSources / FromSourcesInMemory). */
    Opal::StringUtf8 m_fragment_source;
    Opal::StringUtf8 m_fragment_entry;

    /** Merged reflection data from all stages. See ShaderParameter for layout conventions. */
    Opal::DynamicArray<ShaderParameter> m_parameters;
#endif

    /** Vertex input layout inferred from reflection. Empty for compute shaders. */
    VertexLayout m_vertex_layout;

    /** Compute thread group size. All zeros for non-compute shaders. */
    NumThreads m_num_threads;
};

}  // namespace Canvas
}  // namespace Rndr

OPAL_END_EXPORTED_TYPES