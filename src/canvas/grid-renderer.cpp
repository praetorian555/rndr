#include "rndr/canvas/renderers/grid-renderer.hpp"

#include "rndr/canvas/check.hpp"
#include "rndr/canvas/context.hpp"
#include "rndr/trace.hpp"

// The web has no shader compiler: the shader is the one rndr_bake made of the same file, and its uniforms are set through
// the bake's slot. The caller's projection has to be WebGPU's there.
#if RNDR_WEB
#include "canvas-grid.baked.hpp"
#else
#include "opal/paths.h"
#endif

Opal::Expected<Rndr::Canvas::GridRenderer, Rndr::ErrorCode> Rndr::Canvas::GridRenderer::Create(Opal::Ref<Context> context)
{
    using ResultType = Opal::Expected<GridRenderer, ErrorCode>;
    GridRenderer renderer;
    renderer.m_context = std::move(context);

#if RNDR_WEB
    auto shader_result = Shader::FromBaked(Baked::CanvasGrid::k_shader, "Grid Renderer Shader");
#else
    const Opal::StringUtf8 shader_path = Opal::Paths::Combine(RNDR_CORE_ASSETS_DIR, "shaders", "canvas-grid.slang").GetValue();
    auto shader_result = Shader::FromSource(shader_path, "Grid Renderer Shader");
#endif
    RNDR_CANVAS_CHECK_EXPECTED(shader_result.GetErrorOr(ErrorCode::Success), ResultType);
    renderer.m_shader = std::move(shader_result).GetValue();

    const VertexLayout vertex_layout = renderer.m_shader.GetVertexLayout().Clone();

    // Large ground-plane quad on the XZ plane (two triangles).
    struct Vertex
    {
        Point3f pos;
    };
    constexpr f32 k_extent = 1000.0f;
    constexpr Vertex k_vertices[4] = {
        {.pos = {-k_extent, 0, -k_extent}},
        {.pos = { k_extent, 0, -k_extent}},
        {.pos = { k_extent, 0,  k_extent}},
        {.pos = {-k_extent, 0,  k_extent}},
    };
    const u32 indices[6] = {2, 0, 3, 0, 2, 1};
    auto mesh_result = Mesh::Create(vertex_layout, Opal::AsBytes(k_vertices), Opal::AsBytes(indices), "GridRenderer Mesh");
    RNDR_CANVAS_CHECK_EXPECTED(mesh_result.GetErrorOr(ErrorCode::Success), ResultType);
    renderer.m_mesh = std::move(mesh_result).GetValue();

    renderer.m_brush =
        Brush(BrushDesc{.blend_mode = BlendMode::Alpha, .depth_test = true, .cull_mode = CullMode::None}, "Grid Renderer Brush");
    RNDR_CANVAS_CHECK_EXPECTED(renderer.m_brush.SetShader(renderer.m_shader), ResultType);
    return ResultType(std::move(renderer));
}

Rndr::Canvas::GridRenderer::GridRenderer(GridRenderer&& other) noexcept
    : m_context(std::move(other.m_context)),
      m_shader(std::move(other.m_shader)),
      m_brush(std::move(other.m_brush)),
      m_mesh(std::move(other.m_mesh))
{
    m_brush.RebindShader(m_shader);
}

Rndr::Canvas::GridRenderer& Rndr::Canvas::GridRenderer::operator=(GridRenderer&& other) noexcept
{
    if (this != &other)
    {
        m_context = std::move(other.m_context);
        m_shader = std::move(other.m_shader);
        m_brush = std::move(other.m_brush);
        m_mesh = std::move(other.m_mesh);
        m_brush.RebindShader(m_shader);
    }
    return *this;
}

Rndr::Canvas::GridRenderer::~GridRenderer()
{
    Destroy();
}

void Rndr::Canvas::GridRenderer::Destroy()
{
    m_mesh.Destroy();
    m_shader.Destroy();
}

void Rndr::Canvas::GridRenderer::Render(DrawList& draw_list, const Matrix4x4f& view, const Matrix4x4f& projection)
{
    draw_list.BeginEvent("GridRenderer::Render");
#if RNDR_WEB
    const Baked::CanvasGrid::FrameConstants constants{view, projection};
    (void)m_brush.Set(Baked::CanvasGrid::k_frame_constants, constants);
#else
    (void)m_brush.SetUniform("view", view);
    (void)m_brush.SetUniform("projection", projection);
#endif
    draw_list.Draw(m_mesh, m_brush);
    draw_list.EndEvent("GridRenderer::Render");
}
