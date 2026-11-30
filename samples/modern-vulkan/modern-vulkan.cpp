#include <chrono>
#include <cmath>
#include <thread>

#include "example-controller.h"
#include "opal/assert.h"
#include "opal/container/dynamic-array.h"
#include "opal/container/in-place-array.h"
#include "opal/container/string-format.h"
#include "opal/math-constants.h"
#include "opal/paths.h"
#include "opal/threading/thread.h"
#include "opal/time.h"

#include "rndr/application.hpp"
#include "rndr/core/shader-cache.hpp"
#include "rndr/file.hpp"
#include "rndr/fly-camera.hpp"
#include "rndr/forge/buffer.hpp"
#include "rndr/forge/command-buffer.hpp"
#include "rndr/forge/debug.hpp"
#include "rndr/forge/descriptor-set.hpp"
#include "rndr/forge/device.hpp"
#include "rndr/forge/frame-context.hpp"
#include "rndr/forge/graphics-context.hpp"
#include "rndr/forge/mesh.hpp"
#include "rndr/forge/physical-device.hpp"
#include "rndr/forge/pipeline.hpp"
#include "rndr/forge/query.hpp"
#include "rndr/forge/shader.hpp"
#include "rndr/forge/swap-chain.hpp"
#include "rndr/forge/synchronization.hpp"
#include "rndr/forge/texture.hpp"
#include "rndr/forge/transfer.hpp"
#include "rndr/generic-window.hpp"
#include "rndr/log.hpp"
#include "rndr/projections.hpp"
#include "rndr/types.hpp"

#if RNDR_ANDROID
#include <android/native_activity.h>

#include "android_native_app_glue.h"

#include "rndr/platform/android-application.hpp"
#endif

using i32 = Rndr::i32;
using u32 = Rndr::u32;
using f32 = Rndr::f32;
using f64 = Rndr::f64;
using u8 = Rndr::u8;

struct PerFrameData
{
    Rndr::Matrix4x4f projection;
    Rndr::Matrix4x4f view;
    Opal::InPlaceArray<Rndr::Matrix4x4f, 3> models;
    Rndr::Vector4f light_position{0, -1, 10, 0};
    u32 selected = 1;
};

void Run(android_app* android_application);

/**
 * Unwrap what a Forge call reported. Forge logs which call failed and why before it hands back a code, so a
 * sample that cannot get through its own setup only has to stop.
 *
 * Stopping is spelled as Opal's contract violation, which prints the message and ends the program. Nothing in
 * Rndr or Opal throws, so there is no exception for main to catch and nothing to unwind to. An application
 * with something to fall back on reads the code instead of calling either of these.
 */
template <typename T>
T Require(Opal::Expected<T, Rndr::ErrorCode>&& result)
{
    if (!result.HasValue())
    {
        Opal::HandleContractViolation("A Forge call failed. The log above says which and why.");
    }
    return std::move(result).GetValue();
}

/** The same for a call that reports a code and nothing else. */
inline void RequireOk(Rndr::ErrorCode status)
{
    if (status != Rndr::ErrorCode::Success)
    {
        Opal::HandleContractViolation("A Forge call failed. The log above says which and why.");
    }
}

/**
 * The swap chain desc for this surface. The desc's default format is B8G8R8A8_SRGB, which desktop drivers offer and
 * Android does not: its surfaces list R8G8B8A8 and nothing in BGR order. The first sRGB format the surface offers is
 * taken, so the shaders write linear colour on either.
 */
Rndr::Forge::SwapChainDesc MakeSwapChainDesc(const Rndr::Forge::Device& device, const Rndr::Forge::Surface& surface)
{
    const Rndr::Forge::SwapChainSupportDetails support = Require(surface.GetSwapChainSupportDetails(device.GetPhysicalDevice()));
    for (const Rndr::PixelFormat candidate : {Rndr::PixelFormat::B8G8R8A8_SRGB, Rndr::PixelFormat::R8G8B8A8_SRGB})
    {
        for (const VkSurfaceFormatKHR& offered : support.formats)
        {
            if (offered.format == Rndr::ToVkFormat(candidate) && offered.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR)
            {
                return {.use_depth = true, .depth_pixel_format = Rndr::PixelFormat::D32_SFLOAT, .pixel_format = candidate};
            }
        }
    }
    Opal::HandleContractViolation("This surface offers neither B8G8R8A8_SRGB nor R8G8B8A8_SRGB.");
}

#if RNDR_ANDROID
/**
 * Turn rates for a touch drag. The desktop's rate is a mouse's; at a phone's pixel density it turns a centimetre of drag
 * into most of a right angle, and since a landscape window spans half the angle upright that it does across, the
 * wobble in a sideways drag shows as pitch twice the size of the yaw it rides on.
 *
 * Pitch keeps the scene under the finger: the angle the projection spans upright, over the pixels it spans. Yaw turns
 * a full circle across the width of the window instead, since keeping the scene under the finger there would take
 * four or five drags to look behind.
 */
void MatchTouchToView(ExampleController& controller, i32 width, i32 height)
{
    const Rndr::Matrix4x4f projection = controller.GetProjectionTransform();
    controller.SetYawSpeed(2.0f * Opal::k_pi<f32> / static_cast<f32>(width));
    controller.SetPitchSpeed(2.0f * std::atan(1.0f / std::abs(projection.elements[1][1])) / static_cast<f32>(height));
}

// rndr defines no entry point on any platform. On Android this is the one NativeActivity's glue calls, on a thread
// of its own, every time the activity is created.
void android_main(android_app* app)
{
    Run(app);
}
#else
int main()
{
    Run(nullptr);
    return 0;
}
#endif

void Run(android_app* android_application)
{
    constexpr i32 k_frames_in_flight = 2;
    /** How often the window title is rewritten. A figure that changes every frame cannot be read. */
    constexpr f64 k_title_update_period_seconds = 0.25;

    auto rndr_app = Require(Rndr::Application::Create({.enable_input_system = true, .android_application = android_application}));
    // Landscape on a phone, either way up, at 120 Hz where the display offers it and the system agrees; a desktop
    // window has no orientation and no say in the display's rate, and records both.
    auto window = Require(
        rndr_app->CreateGenericWindow({.orientation = Rndr::ScreenOrientation::Landscape, .preferred_refresh_rate = 120.0f}));

    // Where the model and its textures are read from. On Android the APK's assets are copied out to the app's
    // own storage first, so that the loaders open them by path there the way they do here; the compiled shaders
    // ride along with them.
#if RNDR_ANDROID
    const Opal::StringUtf8 model_directory = Opal::Format("{}/assets", android_application->activity->internalDataPath).GetValue();
    RequireOk(Rndr::AndroidApplication::Get()->ExtractAssets("", model_directory));
#else
    const Opal::StringUtf8 model_directory = Opal::Paths::Combine(RNDR_CORE_ASSETS_DIR, "sample-models", "Suzanne", "glTF").GetValue();
#endif

    Rndr::Forge::GraphicsContext graphics_context = Require(Rndr::Forge::GraphicsContext::Create({.collect_debug_messages = true}));
    Rndr::Forge::Surface surface = Require(Rndr::Forge::Surface::Create(graphics_context, *window));

    // Picks the best device that can do everything the desc asks for, rather than whichever one the driver
    // listed first, which on a laptop is as likely to be the integrated GPU as the discrete one.
    const Rndr::Forge::DeviceDesc device_desc{.surface = surface};
    auto physical_devices = Require(graphics_context.EnumeratePhysicalDevices());
    Rndr::Forge::Device device = Require(Rndr::Forge::Device::Create(
        Require(Rndr::Forge::SelectPhysicalDevice(physical_devices, device_desc)), graphics_context, device_desc));
    Rndr::Forge::DeviceQueue& graphics_queue = Require(device.GetQueue(Rndr::Forge::QueueFamily::Graphics));
    Rndr::Forge::DeviceQueue& present_queue = Require(device.GetQueue(Rndr::Forge::QueueFamily::Present));

    Rndr::Forge::SwapChain swap_chain =
        Require(Rndr::Forge::SwapChain::Create(device, surface, MakeSwapChainDesc(device, surface)));

    const Opal::StringUtf8 mesh_path = Opal::Paths::Combine(model_directory, "Suzanne.gltf").GetValue();
    Rndr::Forge::Mesh mesh;
    RequireOk(Rndr::Forge::LoadMesh(mesh_path, mesh));
    Opal::DynamicArray<Rndr::u8> combined_vertex_index_data;
    RNDR_LOG_IF_FAILED(combined_vertex_index_data.Append(mesh.vertices));
    RNDR_LOG_IF_FAILED(combined_vertex_index_data.Append(mesh.indices));
    const Rndr::Forge::Buffer mesh_buffer = Require(
        Rndr::Forge::Buffer::Create(device,
                                    {.size = combined_vertex_index_data.GetSize(),
                                     .usage = Rndr::Forge::BufferUsageBits::VertexBuffer | Rndr::Forge::BufferUsageBits::IndexBuffer,
                                     .keep_memory_mapped = false},
                                    combined_vertex_index_data));

    Opal::InPlaceArray<Rndr::Forge::Buffer, k_frames_in_flight> m_per_frame_buffers;
    for (i32 i = 0; i < k_frames_in_flight; i++)
    {
        *m_per_frame_buffers[i] = Require(Rndr::Forge::Buffer::Create(device, {.size = sizeof(PerFrameData),
                                                                              .usage = Rndr::Forge::BufferUsageBits::None,
                                                                              .keep_memory_mapped = true,
                                                                              .use_device_address = true}));
    }

    // Owns the frames in flight: a fence, a command buffer and the semaphores on both sides of the swap chain
    // for each, plus the order acquire, submit and present have to happen in.
    Rndr::Forge::FrameContext frame_context = Require(
        Rndr::Forge::FrameContext::Create(device, swap_chain, graphics_queue, present_queue, {.frames_in_flight = k_frames_in_flight}));

    // One pool per frame in flight, two timestamps each: one at the top of the frame and one at the bottom.
    // Per frame rather than shared, because the frame that reads a result must not be the frame writing it.
    Opal::InPlaceArray<Rndr::Forge::TimestampQueryPool, k_frames_in_flight> gpu_timers;
    for (i32 i = 0; i < k_frames_in_flight; i++)
    {
        *gpu_timers[i] = Require(Rndr::Forge::TimestampQueryPool::Create(device, {.query_count = 2}));
    }
    RequireOk(Rndr::Forge::ImmediateSubmit(device, graphics_queue,
                                           [&](Rndr::Forge::CommandBuffer& command_buffer)
                                           {
                                               for (i32 i = 0; i < k_frames_in_flight; i++)
                                               {
                                                   RequireOk(command_buffer.CmdResetQueryPool(*gpu_timers[i]));
                                               }
                                           }));

    const Opal::StringUtf8 albedo_texture_path = Opal::Paths::Combine(model_directory, "Suzanne_BaseColor.png").GetValue();
    const Opal::StringUtf8 metallic_roughness_texture_path =
        Opal::Paths::Combine(model_directory, "Suzanne_MetallicRoughness.png").GetValue();
    const Rndr::Bitmap albedo_bitmap = Require(Rndr::File::LoadImage(albedo_texture_path, true, true));
    const Rndr::Bitmap mr_bitmap = Require(Rndr::File::LoadImage(metallic_roughness_texture_path, true, true));
    const Rndr::Forge::Texture albedo_texture = Require(Rndr::Forge::Texture::Create(device, graphics_queue, albedo_bitmap));
    const Rndr::Forge::Texture mr_texture = Require(Rndr::Forge::Texture::Create(device, graphics_queue, mr_bitmap));
    const Rndr::Forge::Sampler albedo_sampler =
        Require(Rndr::Forge::Sampler::Create(device, {.max_anisotropy = 8.0f, .max_lod = static_cast<f32>(albedo_bitmap.GetMipCount())}));
    const Rndr::Forge::Sampler mr_sampler =
        Require(Rndr::Forge::Sampler::Create(device, {.max_anisotropy = 8.0f, .max_lod = static_cast<f32>(mr_bitmap.GetMipCount())}));

    // Setup descriptor pool
    Rndr::Forge::DescriptorPoolDesc descriptor_pool_desc;
    RequireOk(descriptor_pool_desc.Add(Rndr::Forge::DescriptorType::CombinedImageSampler, 100));
    descriptor_pool_desc.max_sets = k_frames_in_flight;
    const Rndr::Forge::DescriptorPool descriptor_pool = Require(Rndr::Forge::DescriptorPool::Create(device, descriptor_pool_desc));

#if RNDR_ANDROID
    // No Slang on the device: the build compiled both entry points on the host (rndr_compile_shader).
    const Rndr::Forge::Shader vertex_shader = Require(Rndr::Forge::Shader::FromSpirvFile(
        device, Opal::Paths::Combine(model_directory, "modern-vulkan.main_vertex.spv").GetValue(), {.entry_point = "main_vertex"}));
    const Rndr::Forge::Shader fragment_shader = Require(Rndr::Forge::Shader::FromSpirvFile(
        device, Opal::Paths::Combine(model_directory, "modern-vulkan.main_fragment.spv").GetValue(), {.entry_point = "main_fragment"}));
#else
    // Slang is the whole of this sample's startup cost - seconds for these two entry points, against
    // milliseconds for everything built out of them. Cached, a second run reads two files instead.
    Rndr::ShaderCache shader_cache{RNDR_CORE_ASSETS_DIR "/../build/shader-cache"};
    const Opal::StringUtf8 shader_path = Opal::Paths::Combine(RNDR_CORE_ASSETS_DIR, "shaders", "modern-vulkan.slang").GetValue();
    const Rndr::Forge::Shader vertex_shader =
        Require(Rndr::Forge::Shader::FromSource(device, shader_path, {.entry_point = "main_vertex", .cache = shader_cache}));
    const Rndr::Forge::Shader fragment_shader =
        Require(Rndr::Forge::Shader::FromSource(device, shader_path, {.entry_point = "main_fragment", .cache = shader_cache}));
#endif
    const Opal::Ref<const Rndr::Forge::Shader> pipeline_shaders[] = {vertex_shader, fragment_shader};

    // Setup the descriptor set layout. It has two bindings and both are textures with samplers. Naming the
    // shaders has the layout checked against what they declare, and gives each binding the name the shader
    // uses - which is what lets the set be filled by name below.
    Rndr::Forge::DescriptorSetLayoutDesc layout_desc;
    layout_desc.shaders = Opal::DynamicArray<Opal::Ref<const Rndr::Forge::Shader>>::Create({Opal::Ref<const Rndr::Forge::Shader>(vertex_shader), Opal::Ref<const Rndr::Forge::Shader>(fragment_shader)}).GetValue();
    RequireOk(layout_desc.AddBinding(0, Rndr::Forge::DescriptorType::CombinedImageSampler, 1, Rndr::ShaderTypeBits::Fragment));
    RequireOk(layout_desc.AddBinding(1, Rndr::Forge::DescriptorType::CombinedImageSampler, 1, Rndr::ShaderTypeBits::Fragment));
    Rndr::Forge::DescriptorSetLayout descriptor_set_layout = Require(Rndr::Forge::DescriptorSetLayout::Create(device, layout_desc));

    // Allocate descriptor set from the descriptor pool and fill it with concrete data.
    Rndr::Forge::DescriptorSet descriptor_set = Require(Rndr::Forge::DescriptorSet::Create(descriptor_pool, descriptor_set_layout));
    RequireOk(descriptor_set.Update("albedo_texture", albedo_texture, albedo_sampler));
    // By index rather than by name, because the fragment shader declares this texture and never samples it -
    // so it is not in the SPIR-V for reflection to name. Sampling it would give it a name here too.
    RequireOk(descriptor_set.Update(1, mr_texture, mr_sampler));

    // The attributes and the push constant block are the shader's to declare, so neither is written out
    // here. The mesh is packed the way FromShader assumes - position, normal, uv, in that order and with no
    // padding - and the pipeline checks the result against the shader either way.
    Rndr::Forge::VertexInputDesc vertex_input_desc = Require(Rndr::Forge::VertexInputDesc::FromShader(vertex_shader));
    RNDR_ASSERT(vertex_input_desc.bindings[0]->stride == mesh.vertex_size, "Mesh is not packed the way the shader reads it");
    const Opal::DynamicArray<Rndr::Forge::PushConstantRange> push_constant_ranges =
        Rndr::Forge::PushConstantRangesFromShaders({pipeline_shaders, 2});

    Rndr::Forge::ColorBlendDesc color_blend_desc;
    const Rndr::Forge::GraphicsPipelineDesc pipeline_desc{
        .vertex_input = std::move(vertex_input_desc),
        .vertex_shader = vertex_shader,
        .fragment_shader = fragment_shader,
        .descriptor_set_layouts =
            Opal::DynamicArray<Opal::Ref<const Rndr::Forge::DescriptorSetLayout>>::Create(
                {Opal::Ref<const Rndr::Forge::DescriptorSetLayout>(descriptor_set_layout)})
                .GetValue(),
        .push_constant_ranges = push_constant_ranges.Clone().GetValue(),
        .depth_stencil = {.depth_test_enabled = true, .depth_write_enabled = true, .depth_comparator = Rndr::Comparator::LessEqual},
        .color_blend_attachments = Opal::DynamicArray<Rndr::Forge::ColorBlendDesc>::Create({color_blend_desc}).GetValue(),
        .color_attachment_formats = Opal::DynamicArray<Rndr::PixelFormat>::Create({swap_chain.GetDesc().pixel_format}).GetValue(),
        .depth_attachment_format = swap_chain.GetDesc().depth_pixel_format};
    const Rndr::Forge::Pipeline pipeline = Require(Rndr::Forge::Pipeline::Create(device, pipeline_desc));

    Rndr::Forge::SetDebugName(device, mesh_buffer, "suzanne mesh");
    Rndr::Forge::SetDebugName(device, albedo_texture, "suzanne albedo");
    Rndr::Forge::SetDebugName(device, mr_texture, "suzanne metallic roughness");
    Rndr::Forge::SetDebugName(device, albedo_sampler, "albedo sampler");
    Rndr::Forge::SetDebugName(device, mr_sampler, "metallic roughness sampler");
    Rndr::Forge::SetDebugName(device, descriptor_set_layout, "material layout");
    Rndr::Forge::SetDebugName(device, descriptor_set, "material set");
    Rndr::Forge::SetDebugName(device, pipeline, "forward pipeline");
    Rndr::Forge::SetDebugName(device, swap_chain, "swap chain");
    Rndr::Forge::SetDebugName(device, frame_context, "frame");
    for (i32 i = 0; i < k_frames_in_flight; ++i)
    {
        Rndr::Forge::SetDebugName(device, *m_per_frame_buffers[i], "per frame shader data");
        Rndr::Forge::SetDebugName(device, *gpu_timers[i], "frame timing");
    }

    // Android takes the activity's window away in the background and hands back a new one, and a surface is
    // built over one window. Everything built on the surface goes with it, and comes back over the new window.
    // Only reported on Android; nothing on the desktop ever calls this. Held through one pointer, since a
    // delegate keeps its callable inline and a capture of each of these would not fit.
    struct Presentation
    {
        Rndr::Forge::GraphicsContext& graphics_context;
        Rndr::Forge::Device& device;
        Rndr::Forge::DeviceQueue& graphics_queue;
        Rndr::Forge::DeviceQueue& present_queue;
        Rndr::Forge::Surface& surface;
        Rndr::Forge::SwapChain& swap_chain;
        Rndr::Forge::FrameContext& frame_context;
    };
    Presentation presentation{graphics_context, device, graphics_queue, present_queue, surface, swap_chain, frame_context};
    rndr_app->on_window_native_handle_change.Bind(
        [p = &presentation](const Rndr::GenericWindow& changed_window)
        {
            (void)p->device.WaitForAll();
            p->frame_context.Destroy();
            p->swap_chain.Destroy();
            p->surface.Destroy();
            if (changed_window.GetNativeHandle() == nullptr)
            {
                return;
            }
            p->surface = Require(Rndr::Forge::Surface::Create(p->graphics_context, changed_window));
            p->swap_chain = Require(Rndr::Forge::SwapChain::Create(p->device, p->surface, MakeSwapChainDesc(p->device, p->surface)));
            p->frame_context = Require(Rndr::Forge::FrameContext::Create(p->device, p->swap_chain, p->graphics_queue, p->present_queue,
                                                                         {.frames_in_flight = k_frames_in_flight}));
        });

    Rndr::Vector2i window_size = window->GetSize();
    const i32 window_width = window_size.x;
    const i32 window_height = window_size.y;

    // Grab the base context before the controller pushes its own on top of the stack: the F1
    // toggle below has to stay reachable while the controller's context is disabled.
    Rndr::InputContext& base_input_context = rndr_app->GetInputSystemChecked().GetCurrentContext();
    base_input_context
        .AddAction("Exit").GetValue()
        .Bind(Rndr::Key::Escape, Rndr::Trigger::Pressed)
        .OnButton([&window](Rndr::Trigger, bool) { window->RequestClose(); });
    // F2 asks for text - on a phone that shows the on-screen keyboard - and what is typed builds a line, which Enter
    // writes to the log and ends the text input with. Not a letter key, since that would type itself into the line.
    Opal::StringUtf32 typed_line;
    base_input_context
        .AddAction("Start Text Input").GetValue()
        .Bind(Rndr::Key::F2, Rndr::Trigger::Pressed)
        .OnButton([&rndr_app](Rndr::Trigger, bool) { RequireOk(rndr_app->StartTextInput()); });
    base_input_context
        .AddAction("Type").GetValue()
        .BindText()
        .OnText(
            [&rndr_app, &typed_line](Rndr::uchar32 character)
            {
                if (!rndr_app->IsTextInputActive())
                {
                    return;
                }
                if (character == '\r')
                {
                    Opal::StringUtf8 line;
                    (void)Opal::Transcode(typed_line, line);
                    RNDR_LOG_INFO("Typed: {}", line.GetData());
                    typed_line.Clear();
                    RequireOk(rndr_app->StopTextInput());
                }
                else if (character == '\b')
                {
                    if (!typed_line.IsEmpty())
                    {
                        RNDR_LOG_IF_FAILED(typed_line.PopBack());
                    }
                }
                else if (character >= 0x20)
                {
                    RNDR_LOG_IF_FAILED(typed_line.Append(character));
                }
            });
    // Turns a phone between landscape and portrait. A desktop window records it and stays as it is.
    base_input_context
        .AddAction("Toggle Orientation").GetValue()
        .Bind(Rndr::Key::O, Rndr::Trigger::Pressed)
        .OnButton(
            [&window](Rndr::Trigger, bool)
            {
                const Rndr::ScreenOrientation next = window->GetOrientation() == Rndr::ScreenOrientation::Portrait
                                                         ? Rndr::ScreenOrientation::Landscape
                                                         : Rndr::ScreenOrientation::Portrait;
                RequireOk(window->SetOrientation(next));
            });
    const Rndr::FlyCameraDesc fly_camera_desc{.start_position = {0.0f, 1.0f, 10.0f},
                                              .start_yaw_radians = 0,
                                              .projection_desc = {.near = 0.1f, .far = 32.0f, .complexity = Rndr::ApiComplexity::Advanced}};
    ExampleController controller(*rndr_app, window_width, window_height, fly_camera_desc, 10.0f, 0.005f, 0.005f);
#if RNDR_ANDROID
    // A touch drag is mouse motion, and there is no F1 to press on a phone, so the camera starts out steerable.
    controller.Enable(true);
    MatchTouchToView(controller, window_width, window_height);
#else
    controller.Enable(false);
#endif

    bool fps_mode = false;
    window->EnableHighPrecisionCursorMode(true);
    rndr_app->ShowCursor(true);
    window->SetCursorPositionMode(Rndr::CursorPositionMode::Normal);
    base_input_context
        .AddAction("FPS Mode").GetValue()
        .Bind(Rndr::Key::F1, Rndr::Trigger::Pressed)
        .OnButton(
            [&rndr_app, &window, &fps_mode, &controller](Rndr::Trigger, bool)
            {
                if (fps_mode)
                {
                    rndr_app->ShowCursor(true);
                    window->SetCursorPositionMode(Rndr::CursorPositionMode::Normal);
                    controller.Enable(false);
                }
                else
                {
                    rndr_app->ShowCursor(false);
                    window->SetCursorPositionMode(Rndr::CursorPositionMode::ResetToCenter);
                    controller.Enable(true);
                }
                fps_mode = !fps_mode;
            });

    Rndr::f32 delta_seconds = 0.016f;
    f64 gpu_milliseconds = 0.0;
    f64 last_title_update_seconds = 0.0;
    while (!window->IsClosed())
    {
        auto start_time = Opal::GetSeconds();

        // With nothing to render into - the activity is in the background - there is nothing to do until the OS
        // says something, so wait for it rather than spin.
        rndr_app->ProcessSystemEvents(frame_context.IsValid() ? 0 : Rndr::Application::k_infinite_timeout);
        if (!frame_context.IsValid())
        {
            continue;
        }
        rndr_app->GetInputSystemChecked().ProcessSystemEvents(delta_seconds);

        const Rndr::Vector2i new_window_size = window->GetSize();
        if (new_window_size != window_size)
        {
            window_size = new_window_size;
            controller.SetScreenSize(window_size.x, window_size.y);
#if RNDR_ANDROID
            MatchTouchToView(controller, window_size.x, window_size.y);
#endif
        }
        controller.Tick(delta_seconds);

        // Waits for this frame's slot, acquires a texture, and begins its command buffer.
        if (Require(frame_context.BeginFrame()) != Rndr::Forge::SwapChainStatus::Success)
        {
            if (!swap_chain.IsValid())
            {
                // The window has no client area, so there is nothing to render into.
                std::this_thread::sleep_for(std::chrono::milliseconds(16));
            }
            const auto skipped_end_time = Opal::GetSeconds();
            delta_seconds = static_cast<f32>(skipped_end_time - start_time);
            continue;
        }
        const u32 frame_index = frame_context.GetFrameIndex();

        // BeginFrame has already waited on the fence of this slot, so the timestamps this pool holds are the
        // ones written k_frames_in_flight frames ago and are there to read without stalling. Read them
        // before the reset below throws them away. The first frames have nothing in the pool yet and say so.
        const Rndr::Forge::TimestampQueryPool& gpu_timer = *gpu_timers[frame_index];
        f64 measured_gpu_ms = 0.0;
        if (gpu_timer.TryGetElapsedMilliseconds(0, 1, measured_gpu_ms).GetValueOr(false))
        {
            gpu_milliseconds = measured_gpu_ms;
        }

        // Everything is rendered at the size of the swap chain, which can lag a frame behind the size of the window.
        const Rndr::Vector2i render_size = frame_context.GetRenderSize();
        const f32 render_width = static_cast<f32>(render_size.x);
        const f32 render_height = static_cast<f32>(render_size.y);

        // Update shader data
        PerFrameData shader_data;
        // The camera projects for the window; on a phone held sideways the swap chain textures are the other way
        // round, and the pre-rotation turns the frame to match them.
        shader_data.projection = swap_chain.GetPreRotation() * controller.GetProjectionTransform();
        shader_data.view = controller.GetViewTransform();
        for (i32 i = 0; i < 3; i++)
        {
            *shader_data.models[i] = Opal::Translate(Rndr::Point3f{(static_cast<f32>(i) - 1) * 3.0f, 0.0f, 0.0f});
        }
        RequireOk(m_per_frame_buffers[frame_index]->Update(Opal::AsBytes(shader_data)));

        auto& command_buffer = Require(frame_context.GetCommandBuffer());

        // A pool holds undefined values until it is reset, so the reset comes first every frame, and the two
        // timestamps around the frame's work measure the span between them: from the moment the device
        // reaches the top of this command buffer to the moment everything in it has finished.
        RequireOk(command_buffer.CmdResetQueryPool(gpu_timer));
        RequireOk(command_buffer.CmdWriteTimestamp(gpu_timer, 0, Rndr::Forge::PipelineStageBits::PipelineStart));

        // Make sure our color and depth attachment are ready and in proper layout. Neither says what it is
        // coming from: the swap chain texture is undefined again after every acquire, and the depth texture
        // remembers the attachment layout the previous frame left it in.
        const Rndr::Forge::TextureBarrier barriers[2] = {
            Require(Rndr::Forge::TextureBarrier::ToColorAttachment(Require(frame_context.GetColorTexture()))),
            Require(Rndr::Forge::TextureBarrier::ToDepthStencilAttachment(swap_chain.GetDepthTexture()))};
        RequireOk(command_buffer.CmdTextureBarriers({barriers, 2}));

        // Configure attachments, what happens when they are loaded and how they are stored after rendering
        // Do the actual draw calls
        const Rndr::Forge::RenderingDesc rendering_desc{
            .render_area_extent = render_size,
            .color_attachments = Opal::DynamicArray<Rndr::Forge::RenderingAttachmentDesc>::Create(
                                     {Rndr::Forge::RenderingAttachmentDesc{.texture = Require(frame_context.GetColorTexture()),
                                                                           .load_operation = Rndr::Forge::AttachmentLoadOperation::Clear,
                                                                           .store_operation = Rndr::Forge::AttachmentStoreOperation::Store,
                                                                           .clear_value = Rndr::Vector4f{0.0f, 0.0f, 0.2f, 1.0f}}})
                                     .GetValue(),
            .depth_attachment =
                Rndr::Forge::RenderingAttachmentDesc{.texture = swap_chain.GetDepthTexture(),
                                                     .load_operation = Rndr::Forge::AttachmentLoadOperation::Clear,
                                                     .store_operation = Rndr::Forge::AttachmentStoreOperation::DontCare,
                                                     .clear_value = Rndr::Forge::DepthStencilClearValue{.depth = 1.0f, .stencil = 0}}};
        {
            // A capture shows everything between the two braces as one collapsible "forward pass" instead of
            // as a run of loose draws. The guard closes the region even if something below throws.
            const Rndr::Forge::ScopedDebugLabel forward_pass(command_buffer, "forward pass", {0.2f, 0.6f, 1.0f, 1.0f});
            RequireOk(command_buffer.CmdBeginRendering(rendering_desc));
            RequireOk(command_buffer.CmdSetViewport(Rndr::Vector2f::Zero(), {render_width, render_height}));
            RequireOk(command_buffer.CmdSetScissor(Rndr::Vector2i::Zero(), render_size));
            RequireOk(command_buffer.CmdBindVertexBuffer(mesh_buffer, 0));
            RequireOk(command_buffer.CmdBindIndexBuffer(mesh_buffer, mesh.vertex_count * mesh.vertex_size, Rndr::IndexSize::uint32));
            RequireOk(command_buffer.CmdBindPipeline(pipeline));
            RequireOk(command_buffer.CmdBindDescriptorSet(pipeline, descriptor_set));
            VkDeviceAddress device_address = m_per_frame_buffers[frame_index]->GetNativeDeviceAddress();
            RequireOk(command_buffer.CmdPushConstants(pipeline, Rndr::ShaderTypeBits::Vertex, Opal::AsBytes(device_address)));
            RequireOk(command_buffer.CmdDrawIndexed(mesh.index_count, 3));
            RequireOk(command_buffer.CmdEndRendering());
        }

        // The closing half of the span. PipelineEnd waits for everything recorded above to finish, so the
        // difference from the first timestamp covers the whole frame rather than a slice of it.
        RequireOk(command_buffer.CmdWriteTimestamp(gpu_timer, 1, Rndr::Forge::PipelineStageBits::PipelineEnd));

        // Transitions the texture to Present, ends the command buffer, submits it and presents.
        (void)Require(frame_context.EndFrame());

        auto end_time = Opal::GetSeconds();
        delta_seconds = static_cast<f32>(end_time - start_time);

        if (end_time - last_title_update_seconds > k_title_update_period_seconds)
        {
            last_title_update_seconds = end_time;
            char title[128] = {};
            snprintf(title, sizeof(title), "Forge - modern-vulkan - CPU %.2f ms - GPU %.3f ms - %d Hz", static_cast<f64>(delta_seconds) * 1000.0,
                     gpu_milliseconds, rndr_app->GetMonitorForWindow(*window).refresh_rate);
#if RNDR_ANDROID
            // An activity has no title bar to put it in.
            static f64 s_last_log_seconds = 0.0;
            if (end_time - s_last_log_seconds > 2.0)
            {
                s_last_log_seconds = end_time;
                RNDR_LOG_INFO("{}", title);
            }
#else
            window->SetTitle(title);
#endif
        }
    }

    // On the way out, with the window already closed: nothing here can act on a wait that failed.
    (void)device.WaitForAll();
}