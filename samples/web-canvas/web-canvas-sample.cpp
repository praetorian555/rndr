// Canvas in a browser, all five renderers: a sky, PBR shapes under a sun and a circling light, and the grid, seen through
// a fly camera, and over them the shape renderer's compass and a row of every shape it has, and the text renderer's title
// and stats. W, A, S and D move, the arrow keys turn, dragging with a mouse button looks around, and the wheel changes the
// speed. See the Web Canvas section of docs/canvas-web-roadmap.md.

#include <cmath>
#include <cstdio>

#include <emscripten/em_js.h>
#include <emscripten/html5.h>

#include "opal/container/scope-ptr.h"

#include "rndr/application.hpp"
#include "rndr/canvas/context.hpp"
#include "rndr/canvas/draw-list.hpp"
#include "rndr/canvas/render-target.hpp"
#include "rndr/canvas/renderers/bitmap-text-renderer.hpp"
#include "rndr/canvas/renderers/cubemap-renderer.hpp"
#include "rndr/canvas/renderers/grid-renderer.hpp"
#include "rndr/canvas/renderers/pbr-renderer.hpp"
#include "rndr/canvas/renderers/shape-renderer.hpp"
#include "rndr/canvas/texture.hpp"
#include "rndr/colors.hpp"
#include "rndr/fly-camera.hpp"
#include "rndr/frames-per-second-counter.hpp"
#include "rndr/generic-window.hpp"
#include "rndr/input-system.hpp"

// On wasm64 a pointer reaches JavaScript as a BigInt, which UTF8ToString does not take.
EM_JS(void, SampleSetStatus, (const char* text), {
    var element = document.getElementById('status');
    if (element)
    {
        element.textContent = UTF8ToString(Number(text));
    }
});

namespace
{

constexpr Rndr::Vector4f k_clear_color = {0.08f, 0.09f, 0.11f, 1.0f};
constexpr Rndr::Vector4f k_panel_color = {0.0f, 0.0f, 0.0f, 0.55f};
constexpr Rndr::Vector4f k_ring_color = {0.75f, 0.75f, 0.78f, 1.0f};
constexpr Rndr::Vector4f k_x_axis_color = {0.9f, 0.2f, 0.2f, 1.0f};
constexpr Rndr::Vector4f k_z_axis_color = {0.25f, 0.4f, 0.95f, 1.0f};
constexpr Rndr::Vector4f k_heading_color = {1.0f, 0.8f, 0.2f, 1.0f};
constexpr Rndr::f32 k_turn_speed = 1.5f;
constexpr Rndr::f32 k_look_speed = 0.004f;
constexpr Rndr::f32 k_min_move_speed = 1.0f;
constexpr Rndr::f32 k_max_move_speed = 64.0f;

/** A 4-sample RGBA8 target, the canvas's format, with a 4-sample depth buffer: the frame before it is resolved. */
Rndr::Canvas::RenderTarget MakeSceneTarget(Rndr::i32 width, Rndr::i32 height)
{
    Rndr::Canvas::TextureDesc color_desc;
    color_desc.width = width;
    color_desc.height = height;
    color_desc.format = Rndr::Canvas::Format::RGBA8;
    color_desc.sample_count = 4;
    Rndr::Canvas::RenderTargetDesc desc;
    desc.AddColor(color_desc).SetDepthStencil(width, height, Rndr::Canvas::Format::D24S8);
    desc.depth_stencil_attachment.sample_count = 4;
    return Rndr::Canvas::RenderTarget::Create(desc, "Scene (4 samples)").GetValue();
}

/** Owns everything a frame uses, since main returns before the first one. The context is declared before the renderers so that it outlives them. */
class WebCanvasSample : public Rndr::FrameHandler
{
public:
    WebCanvasSample(Opal::ScopePtr<Rndr::Application> app, Rndr::GenericWindow& window, Rndr::Canvas::Context context)
        : m_app(std::move(app)),
          m_window(window),
          m_context(std::move(context)),
          m_camera(window.GetSize().x, window.GetSize().y,
                   Rndr::FlyCameraDesc{.start_position = {0.0f, 3.0f, 12.0f}, .start_pitch_radians = -0.25f})
    {
    }

    /** @return False when a renderer could not be created or the sky not loaded, which the log explains. */
    bool Start()
    {
        using ContextRef = Opal::Ref<Rndr::Canvas::Context>;
        Rndr::Canvas::BitmapTextRendererDesc text_desc;
        text_desc.font_file_path = Opal::StringUtf8::Create(RNDR_CORE_ASSETS_DIR "/OpenSans.ttf").GetValue();
        text_desc.font_size = 18.0f * static_cast<Rndr::f32>(emscripten_get_device_pixel_ratio());
        auto sky = Rndr::Canvas::CubemapRenderer::Create(ContextRef(m_context));
        auto grid = Rndr::Canvas::GridRenderer::Create(ContextRef(m_context));
        auto shapes = Rndr::Canvas::ShapeRenderer::Create(ContextRef(m_context));
        auto text = Rndr::Canvas::BitmapTextRenderer::Create(ContextRef(m_context), text_desc);
        auto pbr = Rndr::Canvas::PbrRenderer::Create(ContextRef(m_context));
        const Rndr::Canvas::TextureDesc checker_desc{.wrap_u = Rndr::Canvas::TextureWrap::Repeat, .wrap_v = Rndr::Canvas::TextureWrap::Repeat};
        auto checker = Rndr::Canvas::Texture::FromFile(Opal::StringUtf8::Create(RNDR_CORE_ASSETS_DIR "/default-texture.png").GetValue(), checker_desc, true);
        if (!sky.HasValue() || !grid.HasValue() || !shapes.HasValue() || !text.HasValue() || !pbr.HasValue() || !checker.HasValue())
        {
            return false;
        }
        m_sky = std::move(sky.GetValue());
        m_grid = std::move(grid.GetValue());
        m_shapes = std::move(shapes.GetValue());
        m_text = std::move(text.GetValue());
        m_pbr = std::move(pbr.GetValue());
        m_checker = std::move(checker.GetValue());

        // The sky is turned into a cube map on the CPU, and its mip levels made on the GPU. It is drawn behind
        // everything, and lights the PBR objects from all around.
        Rndr::Canvas::TextureDesc sky_desc;
        sky_desc.use_mips = true;
        auto sky_texture = Rndr::Canvas::Texture::FromEquirectangular(Opal::StringUtf8::Create(RNDR_CORE_ASSETS_DIR "/Panorama_Sky_04-512x512.png").GetValue(), 0, sky_desc);
        if (!sky_texture.HasValue())
        {
            return false;
        }
        m_sky_texture = std::move(sky_texture.GetValue());
        m_sky.SetCubemap(m_sky_texture);
        if (m_pbr.SetEnvironmentMap(Opal::Ref<const Rndr::Canvas::Texture>(m_sky_texture)) != Rndr::ErrorCode::Success)
        {
            return false;
        }

        m_scene_target = MakeSceneTarget(m_window.GetSize().x, m_window.GetSize().y);
        m_app->on_window_resize.Bind(
            [this](const Rndr::GenericWindow&, int width, int height)
            {
                m_context.Resize(width, height);
                m_camera.SetScreenSize(width, height);
                if (width > 0 && height > 0)
                {
                    m_scene_target = MakeSceneTarget(width, height);
                }
            });
        BindInput();
        std::printf("WebGPU device ready. W A S D move, arrows turn, drag with a mouse button to look, the wheel sets the speed.\n");
        return true;
    }

    bool Frame(Rndr::f32 delta_seconds) override
    {
        m_app->ProcessSystemEvents();
        m_app->GetInputSystemChecked().ProcessSystemEvents(delta_seconds);
        m_seconds += delta_seconds;
        m_fps.Update(delta_seconds);

        MoveCamera(delta_seconds);

        Rndr::Canvas::DrawList list;
        list.SetRenderTarget(m_scene_target);
        list.Clear(k_clear_color, 1.0f);
        // The sky is infinitely far, so it turns with the camera and never moves with it.
        Rndr::Matrix4x4f rotation = m_camera.FromWorldToCamera();
        rotation.elements[0][3] = 0;
        rotation.elements[1][3] = 0;
        rotation.elements[2][3] = 0;
        const auto inverse_vp = Opal::Inverse(m_camera.FromCameraToNDC() * rotation);
        if (inverse_vp.HasValue())
        {
            m_sky.Render(list, inverse_vp.GetValue());
        }
        DrawScene();
        m_pbr.Render(list);
        m_grid.Render(list, m_camera.FromWorldToCamera(), m_camera.FromCameraToNDC());
        m_shapes.BeginFrame();
        m_text.BeginFrame();
        DrawOverlay();
        m_shapes.Render(list);
        m_text.Render(list);
        list.Blit(m_scene_target, m_context);
        list.Execute();
        m_context.Present();

        ReportStatus(delta_seconds);
        return true;
    }

private:
    /** A green cube, a checkered sphere, and a row of white spheres from rough to smooth and from dielectric to metal. */
    void DrawScene()
    {
        m_pbr.BeginFrame();
        m_pbr.SetViewProjection(m_camera.FromCameraToNDC() * m_camera.FromWorldToCamera());
        m_pbr.SetCameraPosition(m_camera.GetPosition());
        m_pbr.AddDirectionalLight(Rndr::Vector3f(0.4f, 1.0f, 0.6f), Rndr::Vector4f(1.0f, 0.95f, 0.85f, 1.0f));
        const Rndr::f32 angle = m_seconds * 0.8f;
        m_pbr.AddPointLight(Rndr::Point3f(6.0f * std::cos(angle), 3.0f, 6.0f * std::sin(angle)), Rndr::Vector4f(1.0f, 0.4f, 0.2f, 1.0f));

        Rndr::Canvas::PbrMaterialDesc green{.material_name = "Green", .albedo_color = Rndr::Colors::k_green};
        (void)m_pbr.DrawCube(Opal::Translate(Rndr::Vector3f{-2.5f, 1.0f, 0.0f}) * Opal::RotateY(m_seconds * 20.0f), green);

        Rndr::Canvas::PbrMaterialDesc checkered{.material_name = "Checkered",
                                                .albedo_texture = Opal::Ref<const Rndr::Canvas::Texture>(m_checker)};
        (void)m_pbr.DrawSphere(Opal::Translate(Rndr::Vector3f{2.5f, 1.0f, 0.0f}), checkered, 2.0f, 2.0f);

        constexpr Rndr::i32 k_count = 5;
        for (Rndr::i32 i = 0; i < k_count; ++i)
        {
            const Rndr::f32 t = static_cast<Rndr::f32>(i) / (k_count - 1);
            Rndr::Canvas::PbrMaterialDesc material{.material_name = "Row",
                                                   .albedo_color = Rndr::Vector4f(0.9f, 0.9f, 0.9f, 1.0f),
                                                   .roughness = Rndr::Vector4f(1.0f - 0.9f * t, 1.0f - 0.9f * t, 0.0f, 0.0f),
                                                   .metallic_factor = t};
            const Rndr::Matrix4x4f transform = Opal::Translate(Rndr::Vector3f{(static_cast<Rndr::f32>(i) - 2.0f) * 1.6f, 0.6f, -4.0f}) *
                                               Opal::Scale(0.6f);
            (void)m_pbr.DrawSphere(transform, material);
        }
    }

    void MoveCamera(Rndr::f32 delta_seconds)
    {
        const auto axis = [](bool positive, bool negative) { return (positive ? 1.0f : 0.0f) - (negative ? 1.0f : 0.0f); };
        m_camera.MoveForward(m_move_speed * axis(m_keys.forward, m_keys.back));
        m_camera.MoveRight(m_move_speed * axis(m_keys.right, m_keys.left));
        m_camera.AddYaw(k_turn_speed * delta_seconds * axis(m_keys.turn_left, m_keys.turn_right));
        m_camera.AddPitch(k_turn_speed * delta_seconds * axis(m_keys.look_up, m_keys.look_down));
        m_camera.Tick(delta_seconds);
    }

    /** The title and stats in the top-left corner, the compass in the lower-left, a row of every shape beside it, and a crosshair while looking around. */
    void DrawOverlay()
    {
        const Rndr::f32 scale = static_cast<Rndr::f32>(emscripten_get_device_pixel_ratio());
        const Rndr::Vector2i size = m_window.GetSize();

        const Rndr::f32 top = static_cast<Rndr::f32>(size.y);
        m_shapes.DrawRect(Rndr::Point2f(4 * scale, top - 60 * scale), Rndr::Vector2f(380 * scale, 56 * scale), k_panel_color);
        m_text.DrawText("rndr Canvas on WebGPU", Rndr::Vector2f(12 * scale, top - 26 * scale), Rndr::Colors::k_white);
        const Rndr::Point3f position = m_camera.GetPosition();
        char stats[128];
        std::snprintf(stats, sizeof(stats), "%.0f fps   camera %.1f, %.1f, %.1f   speed %.0f", static_cast<double>(m_fps.GetFramesPerSecond()),
                      static_cast<double>(position.x), static_cast<double>(position.y), static_cast<double>(position.z),
                      static_cast<double>(m_move_speed));
        m_text.DrawText(stats, Rndr::Vector2f(12 * scale, top - 50 * scale), k_ring_color);

        // Seen from above: world x to the right, world z down, as the grid's red and blue axes run.
        const Rndr::Point2f center(64 * scale, 64 * scale);
        m_shapes.DrawCircle(center, 52 * scale, k_ring_color, 48);
        m_shapes.DrawCircle(center, 48 * scale, k_panel_color, 48);
        m_shapes.DrawLine(center + Rndr::Vector2f(30 * scale, 0), center + Rndr::Vector2f(46 * scale, 0), k_x_axis_color, 3 * scale);
        m_shapes.DrawLine(center - Rndr::Vector2f(0, 30 * scale), center - Rndr::Vector2f(0, 46 * scale), k_z_axis_color, 3 * scale);
        const Rndr::Vector3f forward = m_camera.GetRotation() * Rndr::Vector3f(0, 0, -1);
        const Rndr::Vector2f heading(forward.x, -forward.z);
        if (heading.x * heading.x + heading.y * heading.y > 0.0001f)
        {
            m_shapes.DrawArrow(center, heading, k_heading_color, 40 * scale, 3 * scale, 12 * scale);
        }
        m_shapes.DrawCircle(center, 4 * scale, k_ring_color);

        // One of each shape, the circle breathing so that a stalled frame loop shows.
        const Rndr::f32 y = 64 * scale;
        Rndr::f32 x = 140 * scale;
        const Rndr::f32 step = 64 * scale;
        m_shapes.DrawRect(Rndr::Point2f(x - 20 * scale, y - 20 * scale), Rndr::Vector2f(40 * scale, 40 * scale), Rndr::Colors::k_red);
        x += step;
        m_shapes.DrawTriangle(Rndr::Point2f(x - 22 * scale, y - 20 * scale), Rndr::Point2f(x + 22 * scale, y - 20 * scale),
                              Rndr::Point2f(x, y + 22 * scale), Rndr::Colors::k_green);
        x += step;
        const Rndr::f32 radius = (16 + 5 * std::sin(m_seconds * 3.0f)) * scale;
        m_shapes.DrawCircle(Rndr::Point2f(x, y), radius, Rndr::Colors::k_blue, 32);
        x += step;
        m_shapes.DrawLine(Rndr::Point2f(x - 20 * scale, y - 20 * scale), Rndr::Point2f(x + 20 * scale, y + 20 * scale),
                          Rndr::Colors::k_yellow, 4 * scale);
        x += step;
        m_shapes.DrawBezierSquare(Rndr::Point2f(x - 22 * scale, y - 18 * scale), Rndr::Point2f(x, y + 40 * scale),
                                  Rndr::Point2f(x + 22 * scale, y - 18 * scale), Rndr::Colors::k_pink, 3 * scale, 16);
        x += step;
        m_shapes.DrawBezierCubic(Rndr::Point2f(x - 24 * scale, y), Rndr::Point2f(x - 8 * scale, y + 36 * scale),
                                 Rndr::Point2f(x + 8 * scale, y - 36 * scale), Rndr::Point2f(x + 24 * scale, y), Rndr::Colors::k_white,
                                 3 * scale, 16);

        if (m_is_looking)
        {
            const Rndr::Point2f middle(static_cast<Rndr::f32>(size.x) / 2, static_cast<Rndr::f32>(size.y) / 2);
            m_shapes.DrawLine(middle - Rndr::Vector2f(10 * scale, 0), middle + Rndr::Vector2f(10 * scale, 0), Rndr::Colors::k_white,
                              2 * scale);
            m_shapes.DrawLine(middle - Rndr::Vector2f(0, 10 * scale), middle + Rndr::Vector2f(0, 10 * scale), Rndr::Colors::k_white,
                              2 * scale);
        }
    }

    void ReportStatus(Rndr::f32 delta_seconds)
    {
        m_seconds_since_status += delta_seconds;
        if (m_seconds_since_status < 0.5f)
        {
            return;
        }
        m_seconds_since_status = 0.0f;
        const Rndr::Point3f position = m_camera.GetPosition();
        char status[192];
        std::snprintf(status, sizeof(status), "%.0f fps, %d x %d device pixels, camera at %.1f, %.1f, %.1f, speed %.0f",
                      static_cast<double>(m_fps.GetFramesPerSecond()), m_window.GetSize().x, m_window.GetSize().y,
                      static_cast<double>(position.x), static_cast<double>(position.y), static_cast<double>(position.z),
                      static_cast<double>(m_move_speed));
        SampleSetStatus(status);
    }

    void BindKey(Rndr::InputContext& context, const char* name, Rndr::Key key, bool& held)
    {
        context.AddAction(name)
            .GetValue()
            .Bind(key, Rndr::Trigger::Pressed)
            .Bind(key, Rndr::Trigger::Released)
            .OnButton([&held](Rndr::Trigger trigger, bool) { held = trigger == Rndr::Trigger::Pressed; });
    }

    void BindInput()
    {
        Rndr::InputContext& context = m_app->GetInputSystemChecked().GetCurrentContext();
        BindKey(context, "forward", Rndr::Key::W, m_keys.forward);
        BindKey(context, "back", Rndr::Key::S, m_keys.back);
        BindKey(context, "left", Rndr::Key::A, m_keys.left);
        BindKey(context, "right", Rndr::Key::D, m_keys.right);
        BindKey(context, "turn left", Rndr::Key::LeftArrow, m_keys.turn_left);
        BindKey(context, "turn right", Rndr::Key::RightArrow, m_keys.turn_right);
        BindKey(context, "look up", Rndr::Key::UpArrow, m_keys.look_up);
        BindKey(context, "look down", Rndr::Key::DownArrow, m_keys.look_down);

        Rndr::InputActionBuilder buttons = context.AddAction("look").GetValue();
        for (Rndr::MouseButton button : {Rndr::MouseButton::Left, Rndr::MouseButton::Right, Rndr::MouseButton::Middle})
        {
            buttons.Bind(button, Rndr::Trigger::Pressed).Bind(button, Rndr::Trigger::Released);
        }
        buttons.OnMouseButton([this](Rndr::MouseButton, Rndr::Trigger trigger, const Rndr::Vector2i&)
                              { m_is_looking = trigger == Rndr::Trigger::Pressed; });

        context.AddAction("look around")
            .GetValue()
            .Bind(Rndr::MouseAxis::X)
            .Bind(Rndr::MouseAxis::Y)
            .OnMousePosition(
                [this](Rndr::MouseAxis axis, Rndr::f32 delta)
                {
                    if (!m_is_looking)
                    {
                        return;
                    }
                    if (axis == Rndr::MouseAxis::X)
                    {
                        m_camera.AddYaw(-k_look_speed * delta);
                    }
                    else
                    {
                        m_camera.AddPitch(-k_look_speed * delta);
                    }
                });

        context.AddAction("speed")
            .GetValue()
            .Bind(Rndr::MouseAxis::WheelY)
            .OnMouseWheel(
                [this](Rndr::f32, Rndr::f32 delta_y)
                {
                    const Rndr::f32 speed = m_move_speed * std::pow(1.25f, delta_y);
                    m_move_speed = speed < k_min_move_speed ? k_min_move_speed : (speed > k_max_move_speed ? k_max_move_speed : speed);
                });
    }

    struct HeldKeys
    {
        bool forward = false;
        bool back = false;
        bool left = false;
        bool right = false;
        bool turn_left = false;
        bool turn_right = false;
        bool look_up = false;
        bool look_down = false;
    };

    Opal::ScopePtr<Rndr::Application> m_app;
    Rndr::GenericWindow& m_window;
    Rndr::Canvas::Context m_context;
    // Everything is drawn with 4 samples a pixel into this target, then resolved onto the canvas.
    Rndr::Canvas::RenderTarget m_scene_target;
    // Declared before the renderers that bind it, so that it outlives them.
    Rndr::Canvas::Texture m_sky_texture;
    Rndr::Canvas::CubemapRenderer m_sky;
    Rndr::Canvas::Texture m_checker;
    Rndr::Canvas::PbrRenderer m_pbr;
    Rndr::Canvas::GridRenderer m_grid;
    Rndr::Canvas::ShapeRenderer m_shapes;
    Rndr::Canvas::BitmapTextRenderer m_text;
    Rndr::FlyCamera m_camera;
    Rndr::FramesPerSecondCounter m_fps{0.5f};
    HeldKeys m_keys;
    bool m_is_looking = false;
    Rndr::f32 m_move_speed = 8.0f;
    Rndr::f32 m_seconds = 0.0f;
    Rndr::f32 m_seconds_since_status = 1.0f;
};

}  // namespace

int main()
{
    auto app = Rndr::Application::Create(Rndr::ApplicationDesc{.enable_input_system = true});
    if (!app.HasValue())
    {
        std::printf("Application::Create failed\n");
        return 1;
    }
    Opal::ScopePtr<Rndr::Application> owned = std::move(app.GetValue());
    auto window = owned->CreateGenericWindow(Rndr::GenericWindowDesc{});
    if (!window.HasValue())
    {
        std::printf("The page has no canvas for the window\n");
        return 1;
    }
    Opal::Ref<Rndr::GenericWindow> window_ref = window.GetValue().Clone();
    auto context = Rndr::Canvas::Context::CreateContext(window_ref.Clone());
    if (!context.HasValue())
    {
        SampleSetStatus("no WebGPU: this browser cannot run Canvas");
        std::printf("No Canvas context, so nothing is drawn: the browser has no WebGPU, or no adapter for it\n");
        return 1;
    }
    Opal::ScopePtr<Rndr::FrameHandler> sample = Opal::MakeScoped<Rndr::FrameHandler, WebCanvasSample>(
        Opal::GetDefaultAllocator(), std::move(owned), window_ref.Get(), std::move(context.GetValue()));
    if (!sample.IsValid() || !static_cast<WebCanvasSample*>(sample.Get())->Start())
    {
        SampleSetStatus("the renderers could not be created, see the output");
        return 1;
    }
    Rndr::Application::RunFrames(std::move(sample));
    return 0;
}
