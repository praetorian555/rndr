#pragma once

#include "stb_truetype/stb_truetype.h"

#include "opal/clonable-base.h"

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

struct BitmapTextRendererDesc : Opal::ClonableBase<BitmapTextRendererDesc>
{
    Opal::StringUtf8 font_file_path;
    f32 font_size = 64.0f;
    i32 first_code_point = 32;  // ASCII
    i32 code_point_count = 95;
    i32 max_char_render_count = 1024;
    u32 oversample_h = 0;  // If left as zero it will be equal to 2 if font_size is less then 36 or 1 otherwise
    u32 oversample_v = 1;
    f32 alpha_multiplier = 1.0f;

    OPAL_CLONE_FIELDS(font_file_path, font_size, first_code_point, code_point_count, max_char_render_count, oversample_h, oversample_v,
                      alpha_multiplier);
};

class RNDR_API BitmapTextRenderer
{
public:
    BitmapTextRenderer() = default;

    BitmapTextRenderer(const BitmapTextRenderer&) = delete;
    BitmapTextRenderer& operator=(const BitmapTextRenderer&) = delete;
    // Not defaulted: the brush points at the shader member, so a move has to re-point it.
    BitmapTextRenderer(BitmapTextRenderer&& other) noexcept;
    BitmapTextRenderer& operator=(BitmapTextRenderer&& other) noexcept;
    ~BitmapTextRenderer() = default;

    /**
     * Create the renderer: rasterize the font atlas and build the shader, mesh and brush.
     * @param context Context to render with. Has to outlive the renderer.
     * @param desc Font file, size and atlas parameters.
     * @return The renderer, ErrorCode::FileNotFound when the font file cannot be read,
     *         ErrorCode::CorruptData when it holds no fonts, or whatever creating the GPU resources
     *         reports. The reason is logged at error level.
     */
    [[nodiscard]] static Opal::Expected<BitmapTextRenderer, ErrorCode> Create(Opal::Ref<Context> context,
                                                                             const BitmapTextRendererDesc& desc);

    void Destroy();

    /** @return ErrorCode::Success, or whatever rebuilding the font atlas reports. */
    [[nodiscard]] ErrorCode UpdateFontSize(f32 font_size);

    /** @return ErrorCode::Success, or whatever rebuilding the font atlas reports. */
    [[nodiscard]] ErrorCode UpdateFontOversampling(u32 oversample_h, u32 oversample_v);

    /** @return ErrorCode::Success, or whatever rebuilding the font atlas reports. */
    [[nodiscard]] ErrorCode SetAlphaMultiplier(f32 alpha_multiplier);

    bool DrawText(Opal::StringViewUtf8 text, const Vector2f& position, const Vector4f& color);

    void BeginFrame();
    void Render(DrawList& draw_list);

private:
    [[nodiscard]] ErrorCode UpdateFontAtlas();

    struct RNDR_ALIGN(16) VertexData
    {
        Point2f pos;
        Point2f uv;
        Vector4f color;
    };

    constexpr static i32 k_atlas_width = 1024;
    constexpr static i32 k_atlas_height = 1024;
    constexpr static i32 k_char_vertex_count = 4;
    constexpr static i32 k_char_index_count = 6;

    Opal::Ref<Context> m_context;
    Shader m_shader;
    Brush m_brush;
    Mesh m_mesh;
    Texture m_glyph_atlas;

    BitmapTextRendererDesc m_desc;
    Opal::DynamicArray<u8> m_font_contents;
    stbtt_fontinfo m_font_info = {};
    Opal::DynamicArray<u8> m_atlas_data;
    Opal::DynamicArray<stbtt_packedchar> m_packed_chars;
    Opal::DynamicArray<stbtt_aligned_quad> m_aligned_quads;
};

}  // namespace Rndr::Canvas

OPAL_END_EXPORTED_TYPES
