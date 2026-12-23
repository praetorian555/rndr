#pragma once

#include "opal/container/dynamic-array.h"
#include "opal/container/hash-map.h"
#include "opal/container/in-place-array.h"
#include "opal/container/ref.h"
#include "opal/container/string.h"

#include "rndr/canvas/brush.hpp"
#include "rndr/canvas/buffer.hpp"
#include "rndr/canvas/draw-list.hpp"
#include "rndr/canvas/mesh.hpp"
#include "rndr/canvas/shader.hpp"
#include "rndr/canvas/texture.hpp"
#include "rndr/colors.hpp"
#include "rndr/export.h"
#include "rndr/math.hpp"
#include "rndr/types.hpp"

OPAL_START_EXPORTED_TYPES

namespace Rndr
{

namespace Canvas
{

class Context;

/**
 * Material description for PBR rendering. Texture pointers are optional; when null the
 * corresponding scalar value is used instead. The renderer computes the material_flags
 * bitmask automatically from which textures are set.
 *
 * The albedo and emissive textures hold colors and are expected as SRGBA8, which the sampler
 * decodes to linear. The metallic-roughness, normal, ambient occlusion and opacity textures hold
 * data and are expected as RGBA8, read as they are; Texture::FromFile loads them so with
 * TextureColorSpace::Linear. emissive_color is given in sRGB, albedo_color in linear.
 */
struct PbrMaterialDesc
{
    Opal::StringUtf8 material_name;

    Vector4f albedo_color = Colors::k_pink;
    Vector4f emissive_color = {0, 0, 0, 0};
    Vector4f roughness = {0.6f, 0.6f, 0.0f, 0.0f};
    f32 metallic_factor = 0.2f;
    f32 transparency_factor = 1.0f;
    f32 alpha_test = 0.0f;

    Opal::Ref<const Texture> albedo_texture;
    Opal::Ref<const Texture> emissive_texture;
    Opal::Ref<const Texture> metallic_roughness_texture;
    Opal::Ref<const Texture> normal_texture;
    Opal::Ref<const Texture> ambient_occlusion_texture;
    Opal::Ref<const Texture> opacity_texture;
};

struct DirectionalLight
{
    Vector3f direction;
    Vector4f color;
};

struct PointLight
{
    Point3f position;
    Vector4f color;
};

/**
 * Loaded 3D model with mesh data, material properties, and owned textures.
 * Returned by PbrRenderer::LoadModel. Use PbrRenderer::DrawModel to render.
 */
struct PbrModel
{
    Mesh mesh;

    Opal::StringUtf8 material_name;
    Vector4f albedo_color = Colors::k_pink;
    Vector4f emissive_color = {0, 0, 0, 0};
    Vector4f roughness = {0.6f, 0.6f, 0.0f, 0.0f};
    f32 metallic_factor = 0.2f;
    f32 transparency_factor = 1.0f;
    f32 alpha_test = 0.0f;

    Texture albedo_texture;
    Texture emissive_texture;
    Texture metallic_roughness_texture;
    Texture normal_texture;
    Texture ambient_occlusion_texture;
    Texture opacity_texture;
};

/**
 * Renders 3D meshes with PBR (physically-based rendering) materials. Uses a single shader
 * with a material_flags uniform to dynamically select which textures to sample, avoiding
 * shader permutations.
 *
 * Instances sharing the same geometry and texture set are batched into a single instanced
 * draw call via an SSBO.
 *
 * Usage:
 * @code
 *   auto renderer = PbrRenderer::Create(context).GetValue();
 *   // Each frame:
 *   renderer.BeginFrame();
 *   renderer.SetViewProjection(vp);
 *   renderer.SetCameraPosition(cam_pos);
 *   renderer.AddDirectionalLight({1,1,1}, Colors::k_white);
 *   renderer.DrawCube(transform, material);
 *   renderer.DrawSphere(transform, material);
 *   renderer.DrawMesh("helmet", mesh_data, transform, material);
 *   renderer.Render(draw_list);
 * @endcode
 */
class RNDR_API PbrRenderer
{
public:
    PbrRenderer() = default;

    /**
     * Create the renderer with its shader and dummy texture ready to draw.
     * @param context Context to render with. Has to outlive the renderer.
     * @return The renderer, or whatever creating its shader or dummy texture reports. The reason is
     *         logged at error level.
     */
    [[nodiscard]] static Opal::Expected<PbrRenderer, ErrorCode> Create(Opal::Ref<Context> context);

    ~PbrRenderer();

    PbrRenderer(const PbrRenderer&) = delete;
    PbrRenderer& operator=(const PbrRenderer&) = delete;
    // Not defaulted: every batch brush points at the shader and dummy texture members, so a move has to
    // re-point them.
    PbrRenderer(PbrRenderer&& other) noexcept;
    PbrRenderer& operator=(PbrRenderer&& other) noexcept;

    void Destroy();

    /** Reset per-frame state (draw entries, lights). Call at the start of each frame. */
    void BeginFrame();

    /** Set the combined view-projection matrix for this frame. */
    void SetViewProjection(const Matrix4x4f& view_projection);

    /** Set the camera position in world space (needed for specular lighting). */
    void SetCameraPosition(const Point3f& camera_position);

    void AddDirectionalLight(const Vector3f& direction, const Vector4f& color);
    void AddPointLight(const Point3f& position, const Vector4f& color);

    /**
     * Scale the lit color before the tone curve. 1 by default; raise it for a dim scene, lower it for a bright one.
     * @param exposure Multiplier on the color, emissive included.
     */
    void SetExposure(f32 exposure) { m_exposure = exposure; }

    /**
     * Light that reaches every surface from all around: the sky's color from above and the ground's from below,
     * blended by the surface's normal, and by its reflection for the specular part. Black by default, which leaves a
     * surface no light faces black. The ambient occlusion texture darkens only this light. Kept across frames.
     * @param sky_color Linear color from straight above.
     * @param ground_color Linear color from straight below.
     */
    void SetAmbientLight(const Vector3f& sky_color, const Vector3f& ground_color)
    {
        m_ambient_sky = sky_color;
        m_ambient_ground = ground_color;
    }

    /**
     * Light surfaces from all around with a cube map, in place of the hemisphere of SetAmbientLight: diffuse from its
     * most blurred mips along the normal, specular from a mip that blurs more the rougher the surface, along the
     * reflection. The mips stand in for prefiltering, so give the cube map use_mips. Kept across frames; the ambient
     * occlusion texture darkens it as it does the hemisphere.
     * @param cube_map A cube map that outlives its use here, or null to go back to the hemisphere.
     * @param intensity Multiplier on the map's light.
     * @return ErrorCode::Success, or ErrorCode::InvalidArgument for a texture that is not a cube map, which leaves the
     *         environment as it was. The reason is logged at error level.
     */
    [[nodiscard]] ErrorCode SetEnvironmentMap(Opal::Ref<const Texture> cube_map, f32 intensity = 1.0f);

    void DrawAsUnlit() { m_draw_flags = 0; m_draw_flags = 1; }
    void DrawAsLit() { m_draw_flags = 0; }
    void DrawAsNormals() { m_draw_flags = 0; m_draw_flags = 2; }
    void SetDrawFlags(u32 draw_flags) { m_draw_flags = draw_flags; }

    /**
     * Draw a unit cube centered at the origin, transformed by @p transform.
     * Geometry is generated once and cached.
     * @return ErrorCode::Success, or whatever creating the cached geometry or batch reports.
     */
    [[nodiscard]] ErrorCode DrawCube(const Matrix4x4f& transform, const PbrMaterialDesc& material, f32 u_tiling = 1.0f,
                                     f32 v_tiling = 1.0f);

    /**
     * Draw a unit sphere centered at the origin, transformed by @p transform.
     * Geometry is generated once and cached.
     * @return ErrorCode::Success, or whatever creating the cached geometry or batch reports.
     */
    [[nodiscard]] ErrorCode DrawSphere(const Matrix4x4f& transform, const PbrMaterialDesc& material, f32 u_tiling = 1.0f,
                                       f32 v_tiling = 1.0f, u32 latitude_segments = 32, u32 longitude_segments = 32);

    /**
     * Draw an arbitrary mesh. The mesh is registered under @p key the first time it is seen
     * and looked up by key on subsequent frames. The caller retains ownership of @p mesh; it
     * must outlive any frame that references it.
     * @param key Unique string identifying this geometry (used for caching and batching).
     * @param mesh GPU-resident mesh whose vertex layout matches the PBR shader (position3, normal3, texcoord2).
     * @param transform Model transform.
     * @param material PBR material description.
     * @return ErrorCode::Success, or whatever creating the batch reports.
     */
    [[nodiscard]] ErrorCode DrawMesh(const Opal::StringUtf8& key, const Mesh& mesh, const Matrix4x4f& transform,
                                     const PbrMaterialDesc& material);

    /**
     * Load a 3D model from a file using assimp and load its textures.
     * @param file_path Path to the model file (e.g., .gltf, .obj).
     * @param texture_desc Texture sampling parameters for loaded textures.
     * @param flip_vertically If true, flip textures vertically when loading.
     * @return The model with its mesh, material properties and loaded textures;
     *         ErrorCode::FeatureNotSupported without Assimp support, ErrorCode::CorruptData for a file
     *         Assimp cannot load or one with no meshes, or whatever creating the mesh or loading a
     *         texture reports. The reason is logged at error level.
     */
    [[nodiscard]] Opal::Expected<PbrModel, ErrorCode> LoadModel(const Opal::StringUtf8& file_path, const TextureDesc& texture_desc = {},
                                                                bool flip_vertically = false);

    /**
     * Draw a previously loaded model.
     * @param key Unique string identifying this geometry (for caching).
     * @param model The loaded model.
     * @param transform Model transform.
     * @return ErrorCode::Success, or whatever creating the batch reports.
     */
    [[nodiscard]] ErrorCode DrawModel(const Opal::StringUtf8& key, const PbrModel& model, const Matrix4x4f& transform);

    /**
     * Record all draw commands into the draw list. Lit color is scaled by the exposure and tone mapped with ACES. The
     * output is linear for a target that encodes to sRGB itself (SRGBA8, SRGB8) or holds floats, and encoded to sRGB by
     * the shader for an RGBA8 or RGB8 target, the default context's included. The target is the one the draw list has
     * set when this is called.
     */
    void Render(DrawList& draw_list);

private:
    static constexpr u32 k_max_instance_count = 100'000;
    static constexpr u32 k_max_light_count = 4;

    static constexpr u32 k_flag_albedo_texture = 1 << 0;
    static constexpr u32 k_flag_emissive_texture = 1 << 1;
    static constexpr u32 k_flag_metallic_roughness_texture = 1 << 2;
    static constexpr u32 k_flag_normal_texture = 1 << 3;
    static constexpr u32 k_flag_ambient_occlusion_texture = 1 << 4;
    static constexpr u32 k_flag_opacity_texture = 1 << 5;

    struct InstanceData
    {
        Matrix4x4f model_transform;
        Matrix4x4f normal_transform;
        Vector4f albedo_color;
        Vector4f emissive_color;
        Vector4f roughness;
        f32 metallic_factor;
        f32 transparency_factor;
        f32 alpha_test;
        u32 material_flags;
    };

    /** Key for grouping draw calls: same geometry + same texture set. */
    struct BatchKey : Opal::ClonableBase<BatchKey>
    {
        Opal::StringUtf8 geometry_key;
        Opal::InPlaceArray<Opal::Ref<const Texture>, 6> textures;
        OPAL_CLONE_FIELDS(geometry_key, textures);

        bool operator==(const BatchKey& other) const;

        friend struct Opal::Hasher<BatchKey>;
    };

    friend struct Opal::Hasher<BatchKey>;

    struct BatchData
    {
        Opal::DynamicArray<InstanceData> instances;
        Brush brush;
        Buffer instance_buffer;
    };

    static u32 ComputeMaterialFlags(const PbrMaterialDesc& material);
    InstanceData MakeInstanceData(const Matrix4x4f& transform, const PbrMaterialDesc& material);
    [[nodiscard]] ErrorCode EnsureGeometry(const Opal::StringUtf8& key, const Opal::ArrayView<const u8>& vertex_data,
                        const Opal::ArrayView<const u8>& index_data);
    [[nodiscard]] ErrorCode AddDrawEntry(const Opal::StringUtf8& geometry_key, const Matrix4x4f& transform,
                                         const PbrMaterialDesc& material);
    void BindTextures(Brush& brush, const BatchKey& key);
    void BindEnvironment(Brush& brush);

    static void GenerateCube(Opal::DynamicArray<u8>& out_vertex_data, Opal::DynamicArray<u8>& out_index_data, f32 u_tiling, f32 v_tiling);
    static void GenerateSphere(Opal::DynamicArray<u8>& out_vertex_data, Opal::DynamicArray<u8>& out_index_data, u32 latitude_segments,
                               u32 longitude_segments, f32 u_tiling, f32 v_tiling);

    Opal::Ref<Context> m_context;
    Shader m_shader;
    Texture m_dummy_texture;
    Texture m_dummy_cube_map;
    u32 m_draw_flags = 0;
    f32 m_exposure = 1.0f;
    Vector3f m_ambient_sky = Vector3f(0, 0, 0);
    Vector3f m_ambient_ground = Vector3f(0, 0, 0);
    Opal::Ref<const Texture> m_environment;
    f32 m_environment_intensity = 1.0f;

    Matrix4x4f m_view_projection;
    Point3f m_camera_position;
    Opal::DynamicArray<DirectionalLight> m_directional_lights;
    Opal::DynamicArray<PointLight> m_point_lights;

    /** Owned procedural geometry (cubes, spheres) generated on demand. */
    Opal::HashMap<Opal::StringUtf8, Mesh> m_geometry_cache;
    /** Non-owning references to externally-supplied meshes registered via DrawMesh. */
    Opal::HashMap<Opal::StringUtf8, Opal::Ref<const Mesh>> m_external_geometry;
    Opal::HashMap<BatchKey, BatchData> m_batches;
};

}  // namespace Canvas
}  // namespace Rndr

namespace Opal
{
template <>
struct Hasher<Rndr::Canvas::PbrRenderer::BatchKey>
{
    u64 operator()(const Rndr::Canvas::PbrRenderer::BatchKey& key) const;
};
}  // namespace Opal

OPAL_END_EXPORTED_TYPES
