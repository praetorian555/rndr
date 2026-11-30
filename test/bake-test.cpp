// What rndr_bake generated for test/shaders/bake-test.slang, used as C++ uses it. The layouts are checked by the
// static_asserts in the generated header, which run in every compile of this file. These cases check the rest: that
// the slots, constants and BakedShader say what the shader declares.

#include <cstring>
#include <string_view>

#include <catch2/catch2.hpp>

#include "bake-test.baked.hpp"

namespace
{

namespace Baked = Rndr::Test::Baked::BakeTest;

const Rndr::BakedBinding* FindBinding(Rndr::u32 group, Rndr::u32 binding)
{
    for (Rndr::u64 i = 0; i < Baked::k_shader.binding_count; ++i)
    {
        const Rndr::BakedBinding& entry = Baked::k_shader.bindings[i];
        if (entry.group == group && entry.binding == binding)
        {
            return &entry;
        }
    }
    return nullptr;
}

/** True when the table has the binding, of the kind, under the name. */
bool HasBinding(Rndr::u32 group, Rndr::u32 binding, Rndr::BakedBindingKind kind, std::string_view name)
{
    const Rndr::BakedBinding* entry = FindBinding(group, binding);
    return entry != nullptr && entry->kind == kind && name == entry->name;
}

// The generated structs, as the CPU fills them: the types are the shader's, so a renamed or retyped field breaks this.
Baked::FrameConstants MakeFrame()
{
    Baked::FrameConstants frame{};
    frame.before = 1.0f;
    frame.after_gap = Rndr::Vector4f(1.0f, 2.0f, 3.0f, 4.0f);
    frame.position = Rndr::Vector3f(5.0f, 6.0f, 7.0f);
    frame.right_after = 8.0f;
    frame.cell = Opal::Vector2<Rndr::i32>(-1, 2);
    frame.mask = Opal::Vector4<Rndr::u32>(1u, 2u, 3u, 4u);
    frame.light.color = Rndr::Vector4f(0.5f, 0.5f, 0.5f, 1.0f);
    frame.light.intensity = 2.0f;
    frame.lights[1].intensity = 3.0f;
    frame.tail = 9.0f;
    return frame;
}

}  // namespace

TEST_CASE("A baked shader's structs hold the shader's layout", "[shader-bake]")
{
    // The field offsets are static_asserts in the header; the sizes here are worked out by hand from WGSL's rules.
    STATIC_REQUIRE(sizeof(Baked::Globals) == 80);
    STATIC_REQUIRE(sizeof(Baked::FrameConstants) == 192);
    STATIC_REQUIRE(sizeof(Baked::Light) == 32);
    STATIC_REQUIRE(offsetof(Baked::FrameConstants, cell) == 48);
    STATIC_REQUIRE(offsetof(Baked::FrameConstants, mask) == 64);
    STATIC_REQUIRE(offsetof(Baked::FrameConstants, lights) == 112);
    STATIC_REQUIRE(offsetof(Baked::FrameConstants, tail) == 176);

    // The bytes a buffer upload copies have each value at the offset the shader reads it from.
    const Baked::FrameConstants frame = MakeFrame();
    unsigned char bytes[sizeof(frame)];
    std::memcpy(bytes, &frame, sizeof(frame));
    float tail = 0.0f;
    std::memcpy(&tail, bytes + 176, sizeof(tail));
    CHECK(tail == 9.0f);
    float second_intensity = 0.0f;
    std::memcpy(&second_intensity, bytes + 112 + 32 + 16, sizeof(second_intensity));
    CHECK(second_intensity == 3.0f);
}

TEST_CASE("A baked shader's slots match its binding table", "[shader-bake]")
{
    using Kind = Rndr::BakedBindingKind;

    STATIC_REQUIRE(Baked::k_globals.binding == 0);
    STATIC_REQUIRE(Baked::k_frame_constants.binding == 1);
    STATIC_REQUIRE(!Baked::k_light_list.writable);
    STATIC_REQUIRE(Baked::k_out_values.writable);
    STATIC_REQUIRE(Baked::k_detail.sampler_binding == Rndr::k_baked_no_binding);

    CHECK(Baked::k_shader.binding_count == 10);
    CHECK(HasBinding(Baked::k_globals.group, Baked::k_globals.binding, Kind::UniformBuffer, "globals"));
    CHECK(HasBinding(Baked::k_frame_constants.group, Baked::k_frame_constants.binding, Kind::UniformBuffer, "FrameConstants"));
    CHECK(HasBinding(Baked::k_light_list.group, Baked::k_light_list.binding, Kind::ReadOnlyStorageBuffer, "light_list"));
    CHECK(HasBinding(Baked::k_out_values.group, Baked::k_out_values.binding, Kind::StorageBuffer, "out_values"));
    CHECK(HasBinding(Baked::k_albedo.group, Baked::k_albedo.texture_binding, Kind::Texture, "albedo"));
    CHECK(HasBinding(Baked::k_albedo.group, Baked::k_albedo.sampler_binding, Kind::Sampler, "albedo"));
    CHECK(HasBinding(Baked::k_sky.group, Baked::k_sky.texture_binding, Kind::Texture, "sky"));
    CHECK(HasBinding(Baked::k_sky.group, Baked::k_sky.sampler_binding, Kind::Sampler, "sky"));
    CHECK(HasBinding(Baked::k_detail.group, Baked::k_detail.texture_binding, Kind::Texture, "detail"));
    CHECK(HasBinding(Baked::k_detail_sampler.group, Baked::k_detail_sampler.binding, Kind::Sampler, "detail_sampler"));

    const Rndr::BakedBinding* frame_constants = FindBinding(0, 1);
    const Rndr::BakedBinding* light_list = FindBinding(0, 2);
    const Rndr::BakedBinding* sky = FindBinding(0, 6);
    REQUIRE(frame_constants != nullptr);
    REQUIRE(light_list != nullptr);
    REQUIRE(sky != nullptr);
    CHECK(frame_constants->min_size == sizeof(Baked::FrameConstants));
    CHECK(light_list->min_size == sizeof(Baked::Light));
    CHECK(sky->texture_shape == Rndr::BakedTextureShape::TextureCube);
}

TEST_CASE("A baked shader holds its code, entry points, constants and vertex inputs", "[shader-bake]")
{
    STATIC_REQUIRE(Baked::k_flag_shadow == 8u);
    STATIC_REQUIRE(Baked::k_offset == -3);
    STATIC_REQUIRE(Baked::k_scale == 0.5f);

    const std::string_view code(Baked::k_shader.code, Baked::k_shader.code_size);
    CHECK(std::strlen(Baked::k_shader.code) == Baked::k_shader.code_size);
    CHECK(code.find("@vertex") != std::string_view::npos);
    CHECK(code.find("@fragment") != std::string_view::npos);
    CHECK(code.find("@compute") != std::string_view::npos);

    CHECK(std::string_view(Rndr::FindBakedEntryPoint(Baked::k_shader, Rndr::BakedStage::Vertex)) == "VertexMain");
    CHECK(std::string_view(Rndr::FindBakedEntryPoint(Baked::k_shader, Rndr::BakedStage::Fragment)) == "FragmentMain");
    CHECK(std::string_view(Rndr::FindBakedEntryPoint(Baked::k_shader, Rndr::BakedStage::Compute)) == "ComputeMain");
    CHECK(Baked::k_shader.num_threads_x == 8);
    CHECK(Baked::k_shader.num_threads_y == 4);
    CHECK(Baked::k_shader.num_threads_z == 1);

    REQUIRE(Baked::k_shader.vertex_input_count == 3);
    CHECK(Baked::k_shader.vertex_inputs == Baked::k_vertex_inputs);
    CHECK(std::string_view(Baked::k_vertex_inputs[2].name) == "material");
    CHECK(Baked::k_vertex_inputs[2].location == 2);
    CHECK(Baked::k_vertex_inputs[2].scalar_type == Rndr::BakedScalarType::UInt32);
    CHECK(Baked::k_vertex_inputs[0].component_count == 3);
}
