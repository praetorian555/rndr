#include "rndr/canvas/renderers/shape-renderer.hpp"

#include "rndr/canvas/check.hpp"
#include "rndr/canvas/context.hpp"
#include "rndr/projections.hpp"

// The web has no shader compiler: the shader is the one rndr_bake made of the same file, and its uniform is set through
// the bake's slot. Everything else is shared.
#if RNDR_WEB
#include "canvas-shape.baked.hpp"
#else
#include "opal/paths.h"
#endif

Opal::Expected<Rndr::Canvas::ShapeRenderer, Rndr::ErrorCode> Rndr::Canvas::ShapeRenderer::Create(Opal::Ref<Context> context)
{
    using ResultType = Opal::Expected<ShapeRenderer, ErrorCode>;
    ShapeRenderer renderer;
    renderer.m_context = std::move(context);

#if RNDR_WEB
    auto shader_result = Shader::FromBaked(Baked::CanvasShape::k_shader, "Shape Renderer");
#else
    const Opal::StringUtf8 shader_path = Opal::Paths::Combine(RNDR_CORE_ASSETS_DIR, "shaders", "canvas-shape.slang").GetValue();
    auto shader_result = Shader::FromSource(shader_path, "Shape Renderer");
#endif
    RNDR_CANVAS_CHECK_EXPECTED(shader_result.GetErrorOr(ErrorCode::Success), ResultType);
    renderer.m_shader = std::move(shader_result).GetValue();

    const VertexLayout vertex_layout = renderer.m_shader.GetVertexLayout().Clone();
    auto mesh_result = Mesh::Create(vertex_layout, k_max_vertex_count, k_max_index_count, "ShapeRenderer Mesh");
    RNDR_CANVAS_CHECK_EXPECTED(mesh_result.GetErrorOr(ErrorCode::Success), ResultType);
    renderer.m_mesh = std::move(mesh_result).GetValue();

    renderer.m_brush = Brush(BrushDesc{.cull_mode = CullMode::None});
    RNDR_CANVAS_CHECK_EXPECTED(renderer.m_brush.SetShader(renderer.m_shader), ResultType);
    return ResultType(std::move(renderer));
}

Rndr::Canvas::ShapeRenderer::ShapeRenderer(ShapeRenderer&& other) noexcept
    : m_context(std::move(other.m_context)),
      m_shader(std::move(other.m_shader)),
      m_brush(std::move(other.m_brush)),
      m_mesh(std::move(other.m_mesh))
{
    m_brush.RebindShader(m_shader);
}

Rndr::Canvas::ShapeRenderer& Rndr::Canvas::ShapeRenderer::operator=(ShapeRenderer&& other) noexcept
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

Rndr::Canvas::ShapeRenderer::~ShapeRenderer()
{
    Destroy();
}

void Rndr::Canvas::ShapeRenderer::Destroy()
{
    m_mesh.Destroy();
    m_shader.Destroy();
}

void Rndr::Canvas::ShapeRenderer::BeginFrame()
{
    m_mesh.Clear();
}

void Rndr::Canvas::ShapeRenderer::Render(DrawList& draw_list)
{
    const f32 width = static_cast<f32>(m_context->GetWidth());
    const f32 height = static_cast<f32>(m_context->GetHeight());
#if RNDR_WEB
    const Baked::CanvasShape::Globals globals{OrthographicWebGPU(0, width, 0, height, -1.0f, 1.0f)};
    (void)m_brush.Set(Baked::CanvasShape::k_globals, globals);
#else
    const Matrix4x4f mvp = OrthographicOpenGL(0, width, 0, height, -1.0f, 1.0f);

    (void)m_brush.SetUniform("mvp", mvp);
#endif

    draw_list.Draw(m_mesh, m_brush);
}

void Rndr::Canvas::ShapeRenderer::DrawTriangle(const Point2f& a, const Point2f& b, const Point2f& c, const Vector4f& color)
{
    const u32 base = m_mesh.GetVertexCount();
    const VertexData vertices[3] = {
        {.pos = a, .color = color},
        {.pos = b, .color = color},
        {.pos = c, .color = color},
    };
    const u32 indices[3] = {base + 0, base + 1, base + 2};
    m_mesh.Append(Opal::AsBytes(vertices), Opal::AsBytes(indices));
}

void Rndr::Canvas::ShapeRenderer::DrawRect(const Point2f& bottom_left, const Vector2f& size, const Vector4f& color)
{
    const u32 base = m_mesh.GetVertexCount();
    const VertexData vertices[4] = {
        {.pos = bottom_left, .color = color},
        {.pos = bottom_left + Vector2f{size.x, 0}, .color = color},
        {.pos = bottom_left + Vector2f{size.x, size.y}, .color = color},
        {.pos = bottom_left + Vector2f{0, size.y}, .color = color},
    };
    const u32 indices[6] = {base + 0, base + 1, base + 2, base + 0, base + 2, base + 3};
    m_mesh.Append(Opal::AsBytes(vertices), Opal::AsBytes(indices));
}

void Rndr::Canvas::ShapeRenderer::DrawLine(const Point2f& start, const Point2f& end, const Vector4f& color, f32 thickness)
{
    Vector2f dir = end - start;
    dir = Opal::Normalize(dir);
    const Vector2f perp(-dir.y, dir.x);

    const u32 base = m_mesh.GetVertexCount();
    const VertexData vertices[4] = {
        {.pos = start + 0.5f * thickness * perp, .color = color},
        {.pos = start - 0.5f * thickness * perp, .color = color},
        {.pos = end - 0.5f * thickness * perp, .color = color},
        {.pos = end + 0.5f * thickness * perp, .color = color},
    };
    const u32 indices[6] = {base + 0, base + 1, base + 2, base + 0, base + 2, base + 3};
    m_mesh.Append(Opal::AsBytes(vertices), Opal::AsBytes(indices));
}

void Rndr::Canvas::ShapeRenderer::DrawArrow(const Point2f& start, const Vector2f& direction, const Vector4f& color, f32 length,
                                            f32 body_thickness, f32 head_thickness, f32 body_to_head_ratio)
{
    RNDR_ASSERT(body_to_head_ratio > 0,
                "Body to head ratio needs to be larger then one! For example if its 3 then total length is divided in 4 parts and 3 are "
                "used for body.");
    const f32 body_length = body_to_head_ratio * length / (body_to_head_ratio + 1);
    const f32 head_length = length / (body_to_head_ratio + 1);

    const Vector2f dir = Opal::Normalize(direction);
    const Point2f body_end = start + body_length * dir;
    DrawLine(start, body_end, color, body_thickness);

    const Vector2f perp(-dir.y, dir.x);
    DrawTriangle(body_end + (head_thickness / 2.0f) * perp, body_end - (head_thickness / 2.0f) * perp, body_end + head_length * dir, color);
}

void Rndr::Canvas::ShapeRenderer::DrawBezierSquare(const Point2f& start, const Point2f& control, const Point2f& end,
                                                   const Vector4f& color, f32 thickness, i32 segment_count)
{
    Point2f curr_start = start;
    for (i32 segment_idx = 0; segment_idx < segment_count; ++segment_idx)
    {
        const f32 t = static_cast<f32>(segment_idx + 1) * (1.0f / static_cast<f32>(segment_count));
        Point2f curr_end = Point2f::Zero();
        curr_end.x = (1 - t) * (1 - t) * start.x + 2 * (1 - t) * t * control.x + t * t * end.x;
        curr_end.y = (1 - t) * (1 - t) * start.y + 2 * (1 - t) * t * control.y + t * t * end.y;
        DrawLine(curr_start, curr_end, color, thickness);
        curr_start = curr_end;
    }
}

void Rndr::Canvas::ShapeRenderer::DrawBezierCubic(const Point2f& start, const Point2f& control0, const Point2f& control1,
                                                  const Point2f& end, const Vector4f& color, f32 thickness, i32 segment_count)
{
    Point2f curr_start = start;
    for (i32 segment_idx = 0; segment_idx < segment_count; ++segment_idx)
    {
        const f32 t = static_cast<f32>(segment_idx + 1) * (1.0f / static_cast<f32>(segment_count));
        Point2f curr_end = Point2f::Zero();
        curr_end.x = (1 - t) * (1 - t) * (1 - t) * start.x + 3 * (1 - t) * (1 - t) * t * control0.x + 3 * (1 - t) * t * t * control1.x +
                     t * t * t * end.x;
        curr_end.y = (1 - t) * (1 - t) * (1 - t) * start.y + 3 * (1 - t) * (1 - t) * t * control0.y + 3 * (1 - t) * t * t * control1.y +
                     t * t * t * end.y;
        DrawLine(curr_start, curr_end, color, thickness);
        curr_start = curr_end;
    }
}

void Rndr::Canvas::ShapeRenderer::DrawCircle(const Point2f& center, f32 radius, const Vector4f& color, i32 segment_count)
{
    Point2f curr_start = center + Vector2f{radius, 0};
    for (i32 segment_idx = 0; segment_idx < segment_count; ++segment_idx)
    {
        const f32 step = 360.0f / static_cast<f32>(segment_count);
        const f32 curr_step_radians = Opal::Radians(static_cast<f32>(segment_idx + 1) * step);
        Point2f curr_end{radius * Opal::Cos(curr_step_radians), radius * Opal::Sin(curr_step_radians)};
        curr_end += Vector2f{center.x, center.y};
        DrawTriangle(curr_start, curr_end, center, color);
        curr_start = curr_end;
    }
}
