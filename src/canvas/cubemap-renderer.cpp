#include "../../include/rndr/canvas/renderers/cubemap-renderer.hpp"

#include "rndr/canvas/check.hpp"
#include "rndr/canvas/context.hpp"

// The web has no shader compiler: the shader is the one rndr_bake made of the same file, and its uniform and texture are
// set through the bake's slots. The caller's inverse view-projection has to be of WebGPU's projection there.
#if RNDR_WEB
#include "canvas-cubemap.baked.hpp"
#else
#include "opal/paths.h"
#endif

Opal::Expected<Rndr::Canvas::CubemapRenderer, Rndr::ErrorCode> Rndr::Canvas::CubemapRenderer::Create(Opal::Ref<Context> context)
{
    using ResultType = Opal::Expected<CubemapRenderer, ErrorCode>;
    CubemapRenderer renderer;
    renderer.m_context = std::move(context);

#if RNDR_WEB
    auto shader_result = Shader::FromBaked(Baked::CanvasCubemap::k_shader, "Cube Map Renderer");
#else
    const Opal::StringUtf8 shader_path = Opal::Paths::Combine(RNDR_CORE_ASSETS_DIR, "shaders", "canvas-cubemap.slang").GetValue();
    auto shader_result = Shader::FromSource(shader_path, "Cube Map Renderer");
#endif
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
        BindCubemap(m_owned_cubemap);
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
            BindCubemap(m_owned_cubemap);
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
    BindCubemap(cubemap);
}

Rndr::ErrorCode Rndr::Canvas::CubemapRenderer::SetEquirectangular(const Opal::StringUtf8& file_path, i32 face_size, TextureDesc desc)
{
    auto cubemap_result = Texture::FromEquirectangular(file_path, face_size, desc);
    RNDR_CANVAS_CHECK(cubemap_result.GetErrorOr(ErrorCode::Success));
    m_owned_cubemap = std::move(cubemap_result).GetValue();
    BindCubemap(m_owned_cubemap);
    return ErrorCode::Success;
}

void Rndr::Canvas::CubemapRenderer::Render(DrawList& draw_list, const Matrix4x4f& inverse_vp)
{
    const u32 encode_srgb = draw_list.TargetNeedsSrgbEncode() ? 1 : 0;
#if RNDR_WEB
    Baked::CanvasCubemap::Globals globals{};
    globals.inverse_vp = inverse_vp;
    globals.encode_srgb = encode_srgb;
    (void)m_brush.Set(Baked::CanvasCubemap::k_globals, globals);
#else
    (void)m_brush.SetUniform("inverse_vp", inverse_vp);
    (void)m_brush.SetUniform("encode_srgb", encode_srgb);
#endif
    draw_list.Draw(m_mesh, m_brush);
}

void Rndr::Canvas::CubemapRenderer::BindCubemap(const Texture& cubemap)
{
#if RNDR_WEB
    (void)m_brush.Set(Baked::CanvasCubemap::k_cubemap, cubemap);
#else
    m_brush.SetTexture("cubemap", cubemap);
#endif
}
