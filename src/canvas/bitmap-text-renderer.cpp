#include "../../include/rndr/canvas/renderers/bitmap-text-renderer.hpp"

#include "rndr/canvas/check.hpp"
#include "rndr/canvas/context.hpp"
#include "rndr/file.hpp"
#include "rndr/log.hpp"
#include "rndr/projections.hpp"

// The web has no shader compiler: the shader is the one rndr_bake made of the same file, and its uniform and atlas are
// set through the bake's slots. Everything else is shared.
#if RNDR_WEB
#include "bitmap-text-render.baked.hpp"
#else
#include "opal/paths.h"
#endif

Rndr::Canvas::BitmapTextRenderer::BitmapTextRenderer(BitmapTextRenderer&& other) noexcept
    : m_context(std::move(other.m_context)),
      m_shader(std::move(other.m_shader)),
      m_brush(std::move(other.m_brush)),
      m_mesh(std::move(other.m_mesh)),
      m_glyph_atlas(std::move(other.m_glyph_atlas)),
      m_desc(std::move(other.m_desc)),
      m_font_contents(std::move(other.m_font_contents)),
      m_font_info(other.m_font_info),
      m_atlas_data(std::move(other.m_atlas_data)),
      m_packed_chars(std::move(other.m_packed_chars)),
      m_aligned_quads(std::move(other.m_aligned_quads))
{
    m_brush.RebindShader(m_shader);
}

Rndr::Canvas::BitmapTextRenderer& Rndr::Canvas::BitmapTextRenderer::operator=(BitmapTextRenderer&& other) noexcept
{
    if (this != &other)
    {
        m_context = std::move(other.m_context);
        m_shader = std::move(other.m_shader);
        m_brush = std::move(other.m_brush);
        m_mesh = std::move(other.m_mesh);
        m_glyph_atlas = std::move(other.m_glyph_atlas);
        m_desc = std::move(other.m_desc);
        m_font_contents = std::move(other.m_font_contents);
        m_font_info = other.m_font_info;
        m_atlas_data = std::move(other.m_atlas_data);
        m_packed_chars = std::move(other.m_packed_chars);
        m_aligned_quads = std::move(other.m_aligned_quads);
        m_brush.RebindShader(m_shader);
    }
    return *this;
}

Opal::Expected<Rndr::Canvas::BitmapTextRenderer, Rndr::ErrorCode> Rndr::Canvas::BitmapTextRenderer::Create(
    Opal::Ref<Context> context, const BitmapTextRendererDesc& desc)
{
    using ResultType = Opal::Expected<BitmapTextRenderer, ErrorCode>;
    BitmapTextRenderer renderer;
    renderer.m_context = std::move(context);
    OPAL_TRY_LET(renderer.m_desc, desc.Clone());
    if (renderer.m_desc.oversample_h == 0)
    {
        renderer.m_desc.oversample_h = renderer.m_desc.font_size < 36.0f ? 2 : 1;
    }

    RNDR_CANVAS_CHECK_EXPECTED(renderer.UpdateFontAtlas(), ResultType);

#if RNDR_WEB
    auto shader_result = Shader::FromBaked(Baked::BitmapTextRender::k_shader, "Bitmap Text Renderer");
#else
    const Opal::StringUtf8 shader_path = Opal::Paths::Combine(RNDR_CORE_ASSETS_DIR, "shaders", "bitmap-text-render.slang").GetValue();
    auto shader_result = Shader::FromSource(shader_path, "Bitmap Text Renderer");
#endif
    RNDR_CANVAS_CHECK_EXPECTED(shader_result.GetErrorOr(ErrorCode::Success), ResultType);
    renderer.m_shader = std::move(shader_result).GetValue();

    const VertexLayout vertex_layout = renderer.m_shader.GetVertexLayout().Clone();
    auto mesh_result = Mesh::Create(vertex_layout, renderer.m_desc.max_char_render_count * k_char_vertex_count,
                                    renderer.m_desc.max_char_render_count * k_char_index_count, "Bitmap Text Renderer Mesh");
    RNDR_CANVAS_CHECK_EXPECTED(mesh_result.GetErrorOr(ErrorCode::Success), ResultType);
    renderer.m_mesh = std::move(mesh_result).GetValue();

    renderer.m_brush = Brush(BrushDesc{});
    RNDR_CANVAS_CHECK_EXPECTED(renderer.m_brush.SetShader(renderer.m_shader), ResultType);
    renderer.m_brush.SetBlendMode(BlendMode::Alpha);

    return ResultType(std::move(renderer));
}

Rndr::ErrorCode Rndr::Canvas::BitmapTextRenderer::UpdateFontAtlas()
{
    if (m_font_contents.IsEmpty())
    {
        m_font_contents = Rndr::File::ReadEntireFile(m_desc.font_file_path);
        if (m_font_contents.IsEmpty())
        {
            RNDR_LOG_ERROR("Canvas: Failed to read font file or file is empty: {}", *m_desc.font_file_path);
            return ErrorCode::FileNotFound;
        }
        const i32 font_count = stbtt_GetNumberOfFonts(m_font_contents.GetData());
        if (font_count == 0)
        {
            RNDR_LOG_ERROR("Canvas: No fonts in the font file: {}", *m_desc.font_file_path);
            return ErrorCode::CorruptData;
        }
        OPAL_TRY(m_packed_chars.Resize(m_desc.code_point_count));
        OPAL_TRY(m_aligned_quads.Resize(m_desc.code_point_count));
        stbtt_InitFont(&m_font_info, m_font_contents.GetData(), stbtt_GetFontOffsetForIndex(m_font_contents.GetData(), 0));
    }

    OPAL_TRY_LET(m_atlas_data, Opal::DynamicArray<u8>::Create(k_atlas_height * k_atlas_width));

    // Render font into the atlas
    stbtt_pack_context pack_context{};
    stbtt_PackBegin(&pack_context, m_atlas_data.GetData(), k_atlas_width, k_atlas_height, k_atlas_width, 1, nullptr);
    stbtt_PackSetOversampling(&pack_context, m_desc.oversample_h, m_desc.oversample_v);
    stbtt_PackFontRange(&pack_context, m_font_contents.GetData(), 0, m_desc.font_size, m_desc.first_code_point, m_desc.code_point_count,
                        m_packed_chars.GetData());
    for (i32 code_point_idx = 0; code_point_idx < m_desc.code_point_count; ++code_point_idx)
    {
        f32 x = 0;
        f32 y = 0;
        stbtt_GetPackedQuad(m_packed_chars.GetData(), k_atlas_width, k_atlas_height, code_point_idx, &x, &y,
                            &*m_aligned_quads[code_point_idx], 0);
    }
    for (u8& pixel : m_atlas_data)
    {
        u32 val = pixel;
        val = static_cast<u32>(static_cast<f32>(val) * m_desc.alpha_multiplier);
        pixel = val > 255 ? 255 : val & 0x000000ff;
    }

#if !RNDR_WEB
    // Useful for debugging to dump rasterized atlas
    const auto bitmap_result =
        Rndr::Bitmap::Create(k_atlas_width, k_atlas_height, 1, Rndr::PixelFormat::R8_UNORM, 1, Opal::AsWritableBytes(m_atlas_data));
    if (bitmap_result.HasValue())
    {
        Rndr::File::SaveImage(bitmap_result.GetValue(), "atlas.png");
    }
#endif

    const TextureDesc k_texture_desc{
        .width = k_atlas_width, .height = k_atlas_height, .type = TextureType::Texture2D, .format = Format::R8};
    auto atlas_result = Texture::Create(k_texture_desc, Opal::AsBytes(m_atlas_data), "Glyph Atlas");
    RNDR_CANVAS_CHECK(atlas_result.GetErrorOr(ErrorCode::Success));
    m_glyph_atlas = std::move(atlas_result).GetValue();
    return ErrorCode::Success;
}

void Rndr::Canvas::BitmapTextRenderer::Destroy()
{
    m_glyph_atlas.Destroy();
    m_mesh.Destroy();
    m_shader.Destroy();
}

Rndr::ErrorCode Rndr::Canvas::BitmapTextRenderer::UpdateFontSize(f32 font_size)
{
    if (font_size != m_desc.font_size)
    {
        m_desc.font_size = font_size;
        return UpdateFontAtlas();
    }
    return ErrorCode::Success;
}

Rndr::ErrorCode Rndr::Canvas::BitmapTextRenderer::UpdateFontOversampling(u32 oversample_h, u32 oversample_v)
{
    if (oversample_h == 0)
    {
        oversample_h = m_desc.font_size < 36 ? 2 : 1;
    }

    if (m_desc.oversample_h != oversample_h || m_desc.oversample_v != oversample_v)
    {
        m_desc.oversample_h = oversample_h;
        m_desc.oversample_v = oversample_v;
        return UpdateFontAtlas();
    }
    return ErrorCode::Success;
}

Rndr::ErrorCode Rndr::Canvas::BitmapTextRenderer::SetAlphaMultiplier(f32 alpha_multiplier)
{
    if (m_desc.alpha_multiplier != alpha_multiplier)
    {
        m_desc.alpha_multiplier = alpha_multiplier;
        return UpdateFontAtlas();
    }
    return ErrorCode::Success;
}

bool Rndr::Canvas::BitmapTextRenderer::DrawText(Opal::StringViewUtf8 text, const Vector2f& in_position, const Vector4f& color)
{
    Point2f curr_position = {in_position.x, in_position.y};
    curr_position = Opal::Floor(curr_position);
    char next_c = 0;
    for (i32 i = 0; i < text.GetSize(); i++)
    {
        const char c = *text[i];
        if (i < text.GetSize() - 1)
        {
            next_c = *text[i + 1];
        }
        const stbtt_packedchar* packed_char = &*m_packed_chars[c - m_desc.first_code_point];
        const stbtt_aligned_quad* aligned_quad = &*m_aligned_quads[c - m_desc.first_code_point];
        Vector2f glyph_size;
        glyph_size.x = static_cast<f32>(aligned_quad->x1 - aligned_quad->x0);
        glyph_size.y = static_cast<f32>(aligned_quad->y1 - aligned_quad->y0);

        Point2f glyph_bottom_left;
        // Discard position remainder
        glyph_bottom_left.x = Opal::Floor(curr_position.x + packed_char->xoff);
        glyph_bottom_left.y = Opal::Floor(curr_position.y - (packed_char->yoff + glyph_size.y));

        const VertexData glyph_vertices[4] = {
            {.pos = {glyph_bottom_left.x, glyph_bottom_left.y}, .uv = {aligned_quad->s0, aligned_quad->t1}, .color = color},
            {.pos = {glyph_bottom_left.x + glyph_size.x, glyph_bottom_left.y}, .uv = {aligned_quad->s1, aligned_quad->t1}, .color = color},
            {.pos = {glyph_bottom_left.x + glyph_size.x, glyph_bottom_left.y + glyph_size.y},
             .uv = {aligned_quad->s1, aligned_quad->t0},
             .color = color},
            {.pos = {glyph_bottom_left.x, glyph_bottom_left.y + glyph_size.y}, .uv = {aligned_quad->s0, aligned_quad->t0}, .color = color}};
        const u32 first_vertex_idx = m_mesh.GetVertexCount();
        const u32 glyph_indices[6] = {first_vertex_idx + 0, first_vertex_idx + 2, first_vertex_idx + 3,
                                      first_vertex_idx + 0, first_vertex_idx + 1, first_vertex_idx + 2};
        m_mesh.Append(Opal::AsBytes(glyph_vertices), Opal::AsBytes(glyph_indices));

        const f32 scale = stbtt_ScaleForPixelHeight(&m_font_info, m_desc.font_size);
        i32 kern = 0;
        if (next_c != 0)
        {
            kern = stbtt_GetCodepointKernAdvance(&m_font_info, c, next_c);
        }
        const f32 kern_scaled = static_cast<f32>(kern) * scale;

        // Snap the position to the closest integer
        curr_position.x += Opal::Round(packed_char->xadvance + kern_scaled);
    }

    return true;
}

void Rndr::Canvas::BitmapTextRenderer::BeginFrame()
{
    m_mesh.Clear();
}

void Rndr::Canvas::BitmapTextRenderer::Render(DrawList& draw_list)
{
    const f32 width = static_cast<f32>(m_context->GetWidth());
    const f32 height = static_cast<f32>(m_context->GetHeight());
#if RNDR_WEB
    const Baked::BitmapTextRender::Globals globals{OrthographicWebGPU(0, width, 0, height, -1.0f, 1.0f)};
    (void)m_brush.Set(Baked::BitmapTextRender::k_globals, globals);
    (void)m_brush.Set(Baked::BitmapTextRender::k_glyph_atlas, m_glyph_atlas);
#else
    const Matrix4x4f mvp = OrthographicOpenGL(0, width, 0, height, -1.0f, 1.0f);

    (void)m_brush.SetUniform("mvp", mvp);
    m_brush.SetTexture("glyph_atlas", m_glyph_atlas);
#endif

    draw_list.Draw(m_mesh, m_brush);
}
