#include <cstring>

#include "opal/paths.h"
#include "opal/process.h"
#include "opal/time.h"

#include "../../include/rndr/canvas/renderers/cubemap-renderer.hpp"
#include "../../include/rndr/canvas/renderers/grid-renderer.hpp"
#include "../../include/rndr/canvas/renderers/pbr-renderer.hpp"
#include "rndr/application.hpp"
#include "rndr/bitmap.hpp"
#include "rndr/canvas/context.hpp"
#include "rndr/canvas/draw-list.hpp"
#include "rndr/canvas/render-target.hpp"
#include "rndr/file.hpp"
#include "rndr/projections.hpp"
#include "rndr/canvas/texture.hpp"
#include "rndr/fly-camera.hpp"
#include "rndr/frames-per-second-counter.hpp"
#include "rndr/imgui-system.hpp"
#include "rndr/log.hpp"
#include "rndr/types.hpp"

#include "example-controller.h"
#include "imgui.h"
#include "opal/rng.h"

void SetupFlyCameraControls(Rndr::Application& app, Rndr::FlyCamera& camera);

void DrawScene(Rndr::Canvas::PbrRenderer& renderer, const Rndr::Canvas::Texture& default_albedo_texture,
               const Rndr::Canvas::PbrModel& helmet_model);

/** A 4-sample RGBA8 target with a 4-sample depth buffer, for the scene before it is resolved into the window. */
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

int main()
{
    using namespace Rndr;

    const ApplicationDesc app_desc{.enable_input_system = true};
    auto app_result = Application::Create(app_desc);
    RNDR_ASSERT(app_result.HasValue(), "Failed to create Rndr app!");
    Opal::ScopePtr<Application> app = std::move(app_result.GetValue());

    const GenericWindowDesc window_desc{.name = "Window Sample"};
    auto window_result = app->CreateGenericWindow(window_desc);
    RNDR_ASSERT(window_result.HasValue(), "Failed to create a window!");
    Opal::Ref<GenericWindow> window = std::move(window_result.GetValue());
    window->EnableHighPrecisionCursorMode(true);

    auto context_result = Canvas::Context::CreateContext(window.Clone());
    RNDR_ASSERT(context_result.HasValue(), "Failed to create Canvas context!");
    Canvas::Context context = std::move(context_result).GetValue();

    Rndr::ImGuiContext imgui_context(*app, window.Clone());

    auto grid_renderer_result = Canvas::GridRenderer::Create(Opal::Ref{context});
    RNDR_ASSERT(grid_renderer_result.HasValue(), "Failed to create grid renderer!");
    Canvas::GridRenderer grid_renderer = std::move(grid_renderer_result).GetValue();
    auto pbr_renderer_result = Canvas::PbrRenderer::Create(Opal::Ref{context});
    RNDR_ASSERT(pbr_renderer_result.HasValue(), "Failed to create PBR renderer!");
    Canvas::PbrRenderer pbr_renderer = std::move(pbr_renderer_result).GetValue();
    auto cubemap_renderer_result = Canvas::CubemapRenderer::Create(Opal::Ref{context});
    RNDR_ASSERT(cubemap_renderer_result.HasValue(), "Failed to create cubemap renderer!");
    Canvas::CubemapRenderer cubemap_renderer = std::move(cubemap_renderer_result).GetValue();

    // The sky, with mips: drawn behind everything, and lighting the PBR objects from all around.
    const Opal::StringUtf8 skybox_path = Opal::Paths::Combine(RNDR_CORE_ASSETS_DIR, "Panorama_Sky_04-512x512.png").GetValue();
    Canvas::TextureDesc skybox_desc;
    skybox_desc.use_mips = true;
    auto skybox_result = Canvas::Texture::FromEquirectangular(skybox_path, 0, skybox_desc);
    RNDR_ASSERT(skybox_result.HasValue(), "Failed to load skybox!");
    const Canvas::Texture skybox = std::move(skybox_result).GetValue();
    cubemap_renderer.SetCubemap(skybox);
    const Rndr::ErrorCode environment_code = pbr_renderer.SetEnvironmentMap(Opal::Ref<const Canvas::Texture>(skybox));
    RNDR_ASSERT(environment_code == Rndr::ErrorCode::Success, "Failed to light the scene with the skybox!");

    // Load helmet model (mesh + material + textures).
    const Canvas::TextureDesc tex_desc{
        .wrap_u = Canvas::TextureWrap::Repeat,
        .wrap_v = Canvas::TextureWrap::Repeat,
    };
    const Opal::StringUtf8 helmet_path =
        Opal::Paths::Combine(RNDR_CORE_ASSETS_DIR, "sample-models", "DamagedHelmet", "gltf", "DamagedHelmet.gltf").GetValue();
    auto helmet_model_result = pbr_renderer.LoadModel(helmet_path, tex_desc, true);
    RNDR_ASSERT(helmet_model_result.HasValue(), "Failed to load helmet model!");
    Canvas::PbrModel helmet_model = std::move(helmet_model_result).GetValue();

    // Load default albedo texture for simple shapes.
    Opal::StringUtf8 default_albedo_path = Opal::Paths::Combine(RNDR_CORE_ASSETS_DIR, "default-texture.png").GetValue();
    default_albedo_path = Opal::Paths::NormalizePath(std::move(default_albedo_path)).GetValue();
    auto default_albedo_result = Canvas::Texture::FromFile(default_albedo_path, tex_desc, true);
    RNDR_ASSERT(default_albedo_result.HasValue(), "Failed to load default albedo texture!");
    Canvas::Texture default_albedo_texture = std::move(default_albedo_result).GetValue();

    // Fly camera.
    const i32 window_width = window->GetSize().x;
    const i32 window_height = window->GetSize().y;
    const FlyCameraDesc fly_camera_desc{.start_position = {0.0f, 1.0f, 0.0f}, .start_yaw_radians = 0};
    ExampleController controller(*app, window_width, window_height, fly_camera_desc, 10.0f, 0.005f, 0.005f);
    controller.Enable(false);

    // The scene is drawn with 4 samples a pixel into this target and resolved into the window, which anti-aliases edges.
    Canvas::RenderTarget scene_target = MakeSceneTarget(window_width, window_height);

    app->on_window_resize.Bind(
        [&context, &window, &controller, &scene_target](const GenericWindow& w, i32 width, i32 height)
        {
            if (window.GetPtr() == &w)
            {
                context.Resize(width, height);
                controller.SetScreenSize(width, height);
                if (width > 0 && height > 0)
                {
                    scene_target = MakeSceneTarget(width, height);
                }
            }
        });

    app->GetInputSystemChecked()
        .GetContextByName("Default").GetValue()
        .AddAction("Switch display mode").GetValue()
        .Bind(Key::F2, Trigger::Pressed)
        .OnButton(
            [&window](Trigger, bool is_repeated)
            {
                if (!is_repeated)
                {
                    const GenericWindowMode current_mode = window->GetMode();
                    window->SetMode(current_mode == GenericWindowMode::Windowed ? GenericWindowMode::BorderlessFullscreen
                                                                                : GenericWindowMode::Windowed);
                }
            });

    app->GetInputSystemChecked()
        .GetContextByName("Default").GetValue()
        .AddAction("Toggle movement controls").GetValue()
        .Bind(Key::F1, Trigger::Pressed)
        .OnButton(
            [&app, &window, &controller](Trigger, bool is_repeated)
            {
                if (!is_repeated)
                {
                    const CursorPositionMode mode = window->GetCursorPositionMode();
                    if (mode == CursorPositionMode::Normal)
                    {
                        app->ShowCursor(false);
                        window->SetCursorPositionMode(CursorPositionMode::ResetToCenter);
                    }
                    else
                    {
                        app->ShowCursor(true);
                        window->SetCursorPositionMode(CursorPositionMode::Normal);
                    }
                    controller.Enable(!controller.IsEnabled());
                }
            });

    app->GetInputSystemChecked()
        .GetContextByName("Default").GetValue()
        .AddAction("Exit").GetValue()
        .Bind(Key::Escape, Trigger::Pressed)
        .OnButton([&window](Trigger, bool) { window->RequestClose(); });

    u32 draw_flags = 0;
    app->GetInputSystemChecked()
        .GetContextByName("Default").GetValue()
        .AddAction("Lighting Options").GetValue()
        .Bind(Key::F3, Trigger::Pressed)
        .OnButton(
            [&draw_flags](Trigger, bool)
            {
                draw_flags++;
                draw_flags %= 3;
            });

    // Gamepad. The bindings carry no gamepad index, so they match whichever slot the pad shows up on.
    f32 gamepad_left_stick_x = 0.0f;
    f32 gamepad_left_stick_y = 0.0f;

    app->on_gamepad_connection_change.Bind([](u8 gamepad_index, bool is_connected)
                                           { RNDR_LOG_INFO("Gamepad {} {}", static_cast<u32>(gamepad_index), is_connected ? "connected" : "disconnected"); });

    app->GetInputSystemChecked()
        .GetContextByName("Default").GetValue()
        .AddAction("Gamepad switch display mode").GetValue()
        .Bind(GamepadButton::Start, Trigger::Pressed)
        .OnGamepadButton(
            [&window](GamepadButton, Trigger, u8)
            {
                const GenericWindowMode current_mode = window->GetMode();
                window->SetMode(current_mode == GenericWindowMode::Windowed ? GenericWindowMode::BorderlessFullscreen
                                                                            : GenericWindowMode::Windowed);
            });

    app->GetInputSystemChecked()
        .GetContextByName("Default").GetValue()
        .AddAction("Gamepad exit").GetValue()
        .Bind(GamepadButton::Back, Trigger::Pressed)
        .OnGamepadButton([&window](GamepadButton, Trigger, u8) { window->RequestClose(); });

    app->GetInputSystemChecked()
        .GetContextByName("Default").GetValue()
        .AddAction("Gamepad left stick").GetValue()
        .Bind(GamepadAxis::LeftStickX)
        .Bind(GamepadAxis::LeftStickY)
        .OnGamepadAxis(
            [&gamepad_left_stick_x, &gamepad_left_stick_y](GamepadAxis axis, f32 value, u8)
            {
                if (axis == GamepadAxis::LeftStickX)
                {
                    gamepad_left_stick_x = value;
                }
                else
                {
                    gamepad_left_stick_y = value;
                }
            });

    // RNDR_SAMPLE_SCREENSHOT names a PNG: the scene is drawn offscreen, saved there after a few frames, and the sample
    // exits. ImGui still draws to the window, so it is not in the image.
    Opal::StringUtf8 screenshot_path;
    if (Opal::Expected<Opal::StringUtf8, Opal::ErrorCode> variable = Opal::GetEnvironmentVariable("RNDR_SAMPLE_SCREENSHOT"); variable.HasValue())
    {
        screenshot_path = std::move(variable.GetValue());
    }
    const bool take_screenshot = !screenshot_path.IsEmpty();
    Canvas::RenderTarget screenshot_target;
    if (take_screenshot)
    {
        Canvas::RenderTargetDesc screenshot_desc;
        screenshot_desc.AddColor(window_width, window_height, Canvas::Format::RGBA8)
            .SetDepthStencil(window_width, window_height, Canvas::Format::D24S8);
        screenshot_target = Canvas::RenderTarget::Create(screenshot_desc, "Screenshot").GetValue();
    }
    i32 frame_index = 0;

    FramesPerSecondCounter fps_counter;
    bool stats_window = true;
    f32 delta_seconds = 0.016f;
    f32 angle_radians = 0.0f;
    bool use_light = true;
    while (!window->IsClosed())
    {
        const f64 start_seconds = Opal::GetSeconds();

        fps_counter.Update(delta_seconds);

        app->ProcessSystemEvents();
        app->GetInputSystemChecked().ProcessSystemEvents(delta_seconds);
        controller.Tick(delta_seconds);

        Canvas::DrawList draw_list;
        draw_list.SetRenderTarget(scene_target);
        draw_list.Clear(Colors::k_black, 1.0f);

        const Matrix4x4f vp = controller.GetProjectionTransform() * controller.GetViewTransform();

        // Skybox (rendered first, no depth write).
        const Matrix4x4f inverse_vp = Opal::Inverse(vp).GetValue();
        cubemap_renderer.Render(draw_list, inverse_vp);

        pbr_renderer.BeginFrame();
        pbr_renderer.SetViewProjection(vp);
        pbr_renderer.SetCameraPosition(controller.GetCameraPosition());
        pbr_renderer.SetDrawFlags(draw_flags);

        if (use_light)
        {
            constexpr Rndr::Point3f red_light_position(-20, 5, 0);
            pbr_renderer.AddPointLight(Opal::RotateY(Opal::Degrees(angle_radians)) * red_light_position, Rndr::Colors::k_white);
        }

        DrawScene(pbr_renderer, default_albedo_texture, helmet_model);

        pbr_renderer.Render(draw_list);

        grid_renderer.Render(draw_list, controller.GetViewTransform(), controller.GetProjectionTransform());

        if (take_screenshot)
        {
            draw_list.Blit(scene_target, screenshot_target);
        }
        else
        {
            draw_list.Blit(scene_target, context);
        }
        draw_list.Execute();

        if (take_screenshot && ++frame_index == 10)
        {
            // OpenGL reads the bottom row first, and an image file starts at the top.
            Opal::DynamicArray<u8> pixels = screenshot_target.GetColorAttachment(0).Read().GetValue();
            const u64 row_size = static_cast<u64>(window_width) * 4;
            Opal::DynamicArray<u8> flipped = Opal::DynamicArray<u8>::Create(pixels.GetSize()).GetValue();
            for (i32 row = 0; row < window_height; ++row)
            {
                std::memcpy(flipped.GetData() + row * row_size, pixels.GetData() + (window_height - 1 - row) * row_size, row_size);
            }
            auto bitmap = Bitmap::Create(window_width, window_height, 1, PixelFormat::R8G8B8A8_UNORM, 1, Opal::AsWritableBytes(flipped));
            const bool saved = bitmap.HasValue() && File::SaveImage(bitmap.GetValue(), screenshot_path);
            RNDR_LOG_INFO("Screenshot {} {}", saved ? "saved to" : "could not be saved to", screenshot_path.GetData());
            break;
        }

        imgui_context.StartFrame();
        ImGui::Begin("Stats", &stats_window);
        const auto window_size = window->GetSize();
        ImGui::Text("Window Resolution: %dx%d", window_size.x, window_size.y);
        ImGui::Text("FPS: %.2f", fps_counter.GetFramesPerSecond());
        ImGui::Text("Frame Time: %.2f ms", (1 / fps_counter.GetFramesPerSecond()) * 1000.0f);
        ImGui::Text("Controls:");
        ImGui::Text("F1 - Toggle camera controls");
        ImGui::Text("F2 - Toggle fullscreen");
        ImGui::Text("Gamepad Start - Toggle fullscreen, Back - Exit");
        ImGui::Text("Gamepad slot 0: %s", app->IsGamepadConnected(0) ? "connected" : "disconnected");
        ImGui::Text("Gamepad left stick: %.2f, %.2f", gamepad_left_stick_x, gamepad_left_stick_y);
        ImGui::SliderAngle("Position of the light", &angle_radians, 0, 360);
        ImGui::Checkbox("Use light", &use_light);
        if (ImGui::CollapsingHeader("Window Decorations"))
        {
            bool has_title_bar = window->HasTitleBar();
            if (ImGui::Checkbox("Title bar", &has_title_bar))
            {
                window->SetTitleBarVisible(has_title_bar);
            }
            bool has_border = window->HasBorder();
            if (ImGui::Checkbox("Border", &has_border))
            {
                window->SetBorderVisible(has_border);
            }
            bool is_resizable = window->IsResizable();
            if (ImGui::Checkbox("Resizable", &is_resizable))
            {
                window->SetResizable(is_resizable);
            }
            bool supports_minimize = window->IsMinimizeSupported();
            if (ImGui::Checkbox("Minimize button", &supports_minimize))
            {
                window->SetMinimizeSupported(supports_minimize);
            }
            bool supports_maximize = window->IsMaximizeSupported();
            if (ImGui::Checkbox("Maximize button", &supports_maximize))
            {
                window->SetMaximizeSupported(supports_maximize);
            }
            bool supports_close = window->IsCloseSupported();
            if (ImGui::Checkbox("Close button", &supports_close))
            {
                window->SetCloseSupported(supports_close);
            }
            bool show_in_taskbar = window->IsVisibleInTaskbar();
            if (ImGui::Checkbox("Show in task bar", &show_in_taskbar))
            {
                window->SetVisibleInTaskbar(show_in_taskbar);
            }
            bool always_on_top = window->IsAlwaysOnTop();
            if (ImGui::Checkbox("Always on top", &always_on_top))
            {
                window->SetAlwaysOnTop(always_on_top);
            }
        }
        ImGui::End();
        imgui_context.EndFrame();

        context.Present();

        const f64 end_seconds = Opal::GetSeconds();
        delta_seconds = static_cast<f32>(end_seconds - start_seconds);
    }

    return 0;
}

void DrawScene(Rndr::Canvas::PbrRenderer& renderer, const Rndr::Canvas::Texture& default_albedo_texture,
               const Rndr::Canvas::PbrModel& helmet_model)
{

    // Green cube.
    const Rndr::Canvas::PbrMaterialDesc green_material{.material_name = "Green Material", .albedo_color = Rndr::Colors::k_green};
    const Rndr::Matrix4x4f cube_transform = Opal::Translate(Rndr::Vector3f{-2.0f, 0.0f, -10.0f});
    (void)renderer.DrawCube(cube_transform, green_material);

    // Textured sphere.
    const Rndr::Canvas::PbrMaterialDesc default_material{.material_name = "Default Material",
                                                         .albedo_texture = Opal::Ref<const Rndr::Canvas::Texture>(default_albedo_texture)};
    const Rndr::Matrix4x4f sphere_transform = Opal::Translate(Rndr::Vector3f{2.0f, 0.0f, -10.0f});
    (void)renderer.DrawSphere(sphere_transform, default_material, 2.0f, 2.0f, 32, 32);

    // Helmet.
    const Rndr::Matrix4x4f helmet_transform = Opal::Translate(Rndr::Vector3f{0.0f, 2.0f, -20.0f}) * Opal::RotateX(90.0f);
    (void)renderer.DrawModel("DamagedHelmet", helmet_model, helmet_transform);

    // Grid of white spheres.
    const Rndr::Canvas::PbrMaterialDesc white_material{.material_name = "White Material", .albedo_color = Rndr::Colors::k_white};
    constexpr Rndr::i32 k_cube_size = 10;
    const Rndr::Point3f start_position = {0.0f, 0.0f, 10.0f};
    for (Rndr::i32 x = 0; x < k_cube_size; ++x)
    {
        for (Rndr::i32 y = 0; y < k_cube_size; ++y)
        {
            for (Rndr::i32 z = 0; z < k_cube_size; ++z)
            {
                constexpr Rndr::f32 k_distance = 5.0f;
                const Rndr::Point3f draw_location = start_position + Rndr::Vector3f{x * k_distance, y * k_distance, z * k_distance};
                (void)renderer.DrawSphere(Opal::Translate(draw_location), white_material);
            }
        }
    }
}
