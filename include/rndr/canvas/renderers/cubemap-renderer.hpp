#pragma once

#include "opal/container/ref.h"

#include "rndr/canvas/brush.hpp"
#include "rndr/canvas/draw-list.hpp"
#include "rndr/canvas/mesh.hpp"
#include "rndr/canvas/shader.hpp"
#include "rndr/canvas/texture.hpp"
#include "rndr/export.h"
#include "rndr/math.hpp"
#include "rndr/types.hpp"

OPAL_START_EXPORTED_TYPES

namespace Rndr::Canvas
{

class Context;

/**
 * Renders a cubemap as a skybox by drawing a full-screen triangle and sampling the cubemap
 * using world-space directions derived from the inverse view-projection matrix.
 */
class RNDR_API CubemapRenderer
{
public:
    CubemapRenderer() = default;

    /**
     * Create the renderer with its shader, mesh and brush ready to draw.
     * @param context Context to render with. Has to outlive the renderer.
     * @return The renderer, or whatever creating its shader, mesh or brush reports. The reason is logged
     *         at error level.
     */
    [[nodiscard]] static Opal::Expected<CubemapRenderer, ErrorCode> Create(Opal::Ref<Context> context);

    ~CubemapRenderer();

    CubemapRenderer(const CubemapRenderer&) = delete;
    CubemapRenderer& operator=(const CubemapRenderer&) = delete;
    // Not defaulted: the brush points at the shader member and at the owned cubemap, so a move has to
    // re-point both.
    CubemapRenderer(CubemapRenderer&& other) noexcept;
    CubemapRenderer& operator=(CubemapRenderer&& other) noexcept;

    void Destroy();

    /**
     * Set the cubemap texture to render.
     * @param cubemap Cubemap texture. Must outlive this renderer or until replaced.
     */
    void SetCubemap(const Texture& cubemap);

    /**
     * Load an equirectangular image and convert it to a cubemap. The resulting cubemap is owned
     * by this renderer.
     * @param file_path Path to the equirectangular image file (PNG, JPEG, HDR).
     * @param face_size Size of each cubemap face in pixels. If 0, as Texture::FromEquirectangular picks it.
     * @param desc Texture descriptor for sampling parameters.
     * @return ErrorCode::Success, or whatever loading and creating the cubemap texture reports.
     */
    [[nodiscard]] ErrorCode SetEquirectangular(const Opal::StringUtf8& file_path, i32 face_size = 0, TextureDesc desc = {});

    /**
     * Record draw commands into the draw list. The sample is linear; the shader encodes it to sRGB when the draw list's
     * target stores what it is given (DrawList::TargetNeedsSrgbEncode), and leaves it to a target that encodes itself.
     * @param draw_list Draw list to record into.
     * @param inverse_vp Inverse of the view-projection matrix (with translation removed for skybox).
     */
    void Render(DrawList& draw_list, const Matrix4x4f& inverse_vp);

private:
    /** Bind @p cubemap to the brush's cube map slot: by name on the desktop, through the bake's slot on the web. */
    void BindCubemap(const Texture& cubemap);

    Opal::Ref<Context> m_context;
    Shader m_shader;
    Brush m_brush;
    Mesh m_mesh;
    Texture m_owned_cubemap;
};

}  // namespace Rndr::Canvas

OPAL_END_EXPORTED_TYPES
