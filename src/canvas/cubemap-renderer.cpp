#include "../../include/rndr/canvas/renderers/cubemap-renderer.hpp"

#include "opal/paths.h"

#include "rndr/canvas/context.hpp"
#include "rndr/canvas/gl-result.hpp"

Opal::Expected<Rndr::Canvas::CubemapRenderer, Rndr::ErrorCode> Rndr::Canvas::CubemapRenderer::Create(Opal::Ref<Context> context)
{
    using ResultType = Opal::Expected<CubemapRenderer, ErrorCode>;
    CubemapRenderer renderer;
    renderer.m_context = std::move(context);

    const Opal::StringUtf8 shader_path = Opal::Paths::Combine(RNDR_CORE_ASSETS_DIR, "shaders", "canvas-cubemap.slang").GetValue();
    auto shader_result = Shader::FromSource(shader_path, "Cube Map Renderer");
    RNDR_CANVAS_CHECK_EXPECTED(shader_result.GetErrorOr(ErrorCode::Success), ResultType);
    renderer.m_shader = std::move(shader_result).GetValue();

    const VertexLayout vertex_layout = renderer.m_shader.GetVertexLayout().Clone();

    // Full-screen triangle in NDC. Vertex positions extend beyond [-1,1] so that a single
    // triangle covers the entire screen after clipping.
    struct Vertex
    {
        Point2f pos;
    };
    const Vertex vertices[3] = {
        {.pos = {-1, -1}},
        {.pos = { 3, -1}},
        {.pos = {-1,  3}},
    };
    const u32 indices[3] = {0, 1, 2};
    auto mesh_result = Mesh::Create(vertex_layout, Opal::AsBytes(vertices), Opal::AsBytes(indices), "CubemapRenderer Mesh");
    RNDR_CANVAS_CHECK_EXPECTED(mesh_result.GetErrorOr(ErrorCode::Success), ResultType);
    renderer.m_mesh = std::move(mesh_result).GetValue();

    renderer.m_brush = Brush(BrushDesc{.depth_test = false, .depth_write = false, .cull_mode = CullMode::None});
    RNDR_CANVAS_CHECK_EXPECTED(renderer.m_brush.SetShader(renderer.m_shader), ResultType);
    return ResultType(std::move(renderer));
}

Rndr::Canvas::CubemapRenderer::CubemapRenderer(CubemapRenderer&& other) noexcept
    : m_context(std::move(other.m_context)),
      m_shader(std::move(other.m_shader)),
      m_brush(std::move(other.m_brush)),
      m_mesh(std::move(other.m_mesh)),
      m_owned_cubemap(std::move(other.m_owned_cubemap))
{
    m_brush.RebindShader(m_shader);
    if (m_owned_cubemap.IsValid())
    {
        m_brush.SetTexture("cubemap", m_owned_cubemap);
    }
}

Rndr::Canvas::CubemapRenderer& Rndr::Canvas::CubemapRenderer::operator=(CubemapRenderer&& other) noexcept
{
    if (this != &other)
    {
        m_context = std::move(other.m_context);
        m_shader = std::move(other.m_shader);
        m_brush = std::move(other.m_brush);
        m_mesh = std::move(other.m_mesh);
        m_owned_cubemap = std::move(other.m_owned_cubemap);
        m_brush.RebindShader(m_shader);
        if (m_owned_cubemap.IsValid())
        {
            m_brush.SetTexture("cubemap", m_owned_cubemap);
        }
    }
    return *this;
}

Rndr::Canvas::CubemapRenderer::~CubemapRenderer()
{
    Destroy();
}

void Rndr::Canvas::CubemapRenderer::Destroy()
{
    m_mesh.Destroy();
    m_shader.Destroy();
}

void Rndr::Canvas::CubemapRenderer::SetCubemap(const Texture& cubemap)
{
    m_brush.SetTexture("cubemap", cubemap);
}

Rndr::ErrorCode Rndr::Canvas::CubemapRenderer::SetEquirectangular(const Opal::StringUtf8& file_path, i32 face_size, TextureDesc desc)
{
    auto cubemap_result = Texture::FromEquirectangular(file_path, face_size, desc);
    RNDR_CANVAS_CHECK(cubemap_result.GetErrorOr(ErrorCode::Success));
    m_owned_cubemap = std::move(cubemap_result).GetValue();
    m_brush.SetTexture("cubemap", m_owned_cubemap);
    return ErrorCode::Success;
}

void Rndr::Canvas::CubemapRenderer::Render(DrawList& draw_list, const Matrix4x4f& inverse_vp)
{
    (void)m_brush.SetUniform("inverse_vp", inverse_vp);
    draw_list.Draw(m_mesh, m_brush);
}
