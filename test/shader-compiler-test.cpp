// ShaderCompiler on its own, without a GPU: what the bake tool takes from it. WGSL output, loading a file that imports
// another, the files a module read, its static constants, and type layouts under WGSL's rules. The layouts are checked
// against offsets worked out by hand from the WGSL specification's alignment and size rules, not against Slang.

#include <cstdlib>
#include <string>
#include <string_view>
#include <utility>

#include <catch2/catch2.hpp>

#include "opal/file-system.h"
#include "opal/paths.h"

#include "rndr/core/shader-compiler.hpp"

namespace
{

using namespace Rndr;

template <typename T>
T Unwrap(Opal::Expected<T, ErrorCode> result)
{
    if (!result.HasValue())
    {
        FAIL("ShaderCompiler failed with error code " << static_cast<int>(result.GetError()));
    }
    return std::move(result.GetValue());
}

std::string_view CodeText(const CompileResult& result)
{
    return {reinterpret_cast<const char*>(result.code.GetData()), result.code.GetSize()};
}

const ShaderParameter& Parameter(const CompileResult& result, const char* name)
{
    for (u64 i = 0; i < result.parameters.GetSize(); ++i)
    {
        if (result.parameters[i]->name == Opal::StringViewUtf8(name))
        {
            return (*result.parameters[i]);
        }
    }
    FAIL("No parameter named " << name);
    return (*result.parameters[0]);
}

const ShaderTypeLayout& Type(const CompileResult& result, i32 index)
{
    REQUIRE(index >= 0);
    REQUIRE(static_cast<u64>(index) < result.types.GetSize());
    return (*result.types[static_cast<u64>(index)]);
}

const ShaderField& Field(const ShaderTypeLayout& type, const char* name)
{
    for (u64 i = 0; i < type.fields.GetSize(); ++i)
    {
        if (type.fields[i]->name == Opal::StringViewUtf8(name))
        {
            return (*type.fields[i]);
        }
    }
    FAIL("No field named " << name);
    return (*type.fields[0]);
}

/** Where the cases that need files write them: RNDR_TEST_DATA_DIR when set, as the Forge suite does, else the build directory. */
Opal::StringUtf8 ScratchPath(const char* file_name)
{
    Opal::StringUtf8 root;
#if defined(_MSC_VER)
    char* value = nullptr;
    size_t size = 0;
    if (_dupenv_s(&value, &size, "RNDR_TEST_DATA_DIR") == 0 && value != nullptr)
    {
        REQUIRE(root.Assign(value) == Opal::ErrorCode::Success);
        free(value);
    }
#else
    const char* value = std::getenv("RNDR_TEST_DATA_DIR");
    if (value != nullptr)
    {
        REQUIRE(root.Assign(value) == Opal::ErrorCode::Success);
    }
#endif
    if (root.IsEmpty())
    {
        REQUIRE(root.Assign(RNDR_CORE_ASSETS_DIR "/../build") == Opal::ErrorCode::Success);
    }
    const Opal::StringUtf8 directory = Opal::Paths::Combine(*root, "shader-compiler-test").GetValue();
    // The root first, since a checkout built elsewhere has no build directory. Already there is the ordinary case and
    // not a failure, so the codes are dropped rather than checked.
    (void)Opal::CreateDirectory(root);
    (void)Opal::CreateDirectory(directory);
    return Opal::Paths::Combine(*directory, file_name).GetValue();
}

void WriteScratch(const Opal::StringUtf8& path, const char* content)
{
    REQUIRE(Opal::WriteStringToFile(path, content) == Opal::ErrorCode::Success);
}

/** True when some dependency is the file of this name, whichever separators the path uses. */
bool DependsOn(const Opal::DynamicArray<Opal::StringUtf8>& dependencies, const char* file_name)
{
    for (u64 i = 0; i < dependencies.GetSize(); ++i)
    {
        std::string path(dependencies[i]->GetData(), dependencies[i]->GetSize());
        for (char& c : path)
        {
            c = c == '\\' ? '/' : c;
        }
        const std::string suffix = std::string("/") + file_name;
        if (path.size() >= suffix.size() && path.compare(path.size() - suffix.size(), suffix.size(), suffix) == 0)
        {
            return true;
        }
    }
    return false;
}

// Every kind of field, in a uniform buffer, a storage buffer and bare globals, with textures and a writable buffer.
constexpr const char* k_layout_source = R"(
struct Inner
{
    float2 a;
    float b;
};

struct Elem
{
    float3 p;
    float q;
    float4x4 m;
    Inner inner;
    float tail;
};

uniform float4x4 mvp;
uniform float tint;

cbuffer FrameConstants
{
    float3 camera_position;
    uint count;
    float before_gap;
    float4 after_gap;
    float arr[4];
    Inner inner;
    float after_inner;
    int signed_value;
};

StructuredBuffer<Elem> elems;
RWStructuredBuffer<uint> out_values;
uniform Sampler2D albedo;
uniform SamplerCube sky;

struct VertexInput
{
    float3 position : POSITION;
    float2 uv : TEXCOORD0;
    uint4 bones : BLENDINDICES;
};

struct VertexOutput
{
    float4 position : SV_Position;
    float2 uv : TEXCOORD0;
    float3 direction : TEXCOORD1;
};

[shader("vertex")]
VertexOutput VertexMain(VertexInput input, uint instance : SV_VulkanInstanceID)
{
    Elem e = elems[instance];
    VertexOutput output;
    output.position = mul(mvp, mul(e.m, float4(input.position + e.p * e.q + camera_position, 1.0))) * tint;
    output.uv = input.uv + e.inner.a * e.inner.b + inner.a * inner.b + float(input.bones.x) + float(signed_value);
    output.direction = float3(arr[count % 4], before_gap, after_inner + e.tail) + after_gap.xyz;
    return output;
}

[shader("fragment")]
float4 FragmentMain(VertexOutput input) : SV_Target
{
    return albedo.Sample(input.uv) * sky.Sample(input.direction);
}

[shader("compute")]
[numthreads(4, 2, 1)]
void ComputeMain(uint3 id : SV_DispatchThreadID)
{
    out_values[id.x] = asuint(elems[id.x].tail);
}
)";

constexpr const char* k_no_globals_source = R"(
RWStructuredBuffer<uint> out_values;

[shader("compute")]
[numthreads(1, 1, 1)]
void ComputeMain(uint3 id : SV_DispatchThreadID)
{
    out_values[id.x] = id.x;
}
)";

}  // namespace

TEST_CASE("ShaderCompiler compiles a whole module to WGSL", "[shader-compiler]")
{
    ShaderCompiler compiler;
    REQUIRE(compiler.LoadModule(k_layout_source, ShaderOutputFormat::Wgsl) == ErrorCode::Success);
    const CompileResult result = Unwrap(compiler.CompileModule());

    SECTION("One piece of WGSL holds every entry point")
    {
        const std::string_view code = CodeText(result);
        CHECK(result.stage == ShaderStage::Unknown);
        CHECK(code.find("@vertex") != std::string_view::npos);
        CHECK(code.find("fn VertexMain") != std::string_view::npos);
        CHECK(code.find("@fragment") != std::string_view::npos);
        CHECK(code.find("fn FragmentMain") != std::string_view::npos);
        CHECK(code.find("@compute") != std::string_view::npos);
        CHECK(code.find("fn ComputeMain") != std::string_view::npos);
        // WGSL, not SPIR-V's magic number or GLSL's version line.
        CHECK(code.find("#version") == std::string_view::npos);
        CHECK(code.find("@group(0)") != std::string_view::npos);
    }

    SECTION("The vertex inputs and the thread group size come from their entry points")
    {
        REQUIRE(result.vertex_inputs.GetSize() == 3);
        CHECK(result.vertex_inputs[0]->name == Opal::StringUtf8("position"));
        CHECK(result.vertex_inputs[0]->location == 0);
        CHECK(result.vertex_inputs[0]->component_count == 3);
        CHECK(result.vertex_inputs[0]->scalar_type == ScalarType::Float32);
        CHECK(result.vertex_inputs[1]->location == 1);
        CHECK(result.vertex_inputs[1]->component_count == 2);
        CHECK(result.vertex_inputs[2]->location == 2);
        CHECK(result.vertex_inputs[2]->component_count == 4);
        CHECK(result.vertex_inputs[2]->scalar_type == ScalarType::UInt32);
        CHECK(result.num_threads.x == 4);
        CHECK(result.num_threads.y == 2);
        CHECK(result.num_threads.z == 1);
    }

    SECTION("A single entry point still compiles to WGSL on its own")
    {
        const CompileResult fragment = Unwrap(compiler.CompileEntryPoint("FragmentMain"));
        CHECK(fragment.stage == ShaderStage::Fragment);
        CHECK(CodeText(fragment).find("fn FragmentMain") != std::string_view::npos);
        CHECK(CodeText(fragment).find("fn VertexMain") == std::string_view::npos);
    }
}

TEST_CASE("ShaderCompiler reflects layouts under WGSL's rules", "[shader-compiler]")
{
    ShaderCompiler compiler;
    REQUIRE(compiler.LoadModule(k_layout_source, ShaderOutputFormat::Wgsl) == ErrorCode::Success);
    const CompileResult result = Unwrap(compiler.CompileModule());

    SECTION("Bindings, in declaration order, with the bare globals' buffer first")
    {
        CHECK(result.global_uniform_binding_index == 0);
        CHECK(result.global_uniform_binding_space == 0);
        CHECK(Parameter(result, "FrameConstants").binding_index == 1);
        CHECK(Parameter(result, "elems").binding_index == 2);
        CHECK(Parameter(result, "out_values").binding_index == 3);
        // A combined texture and sampler takes two bindings, so the next resource is two along.
        CHECK(Parameter(result, "albedo").binding_index == 4);
        CHECK(Parameter(result, "sky").binding_index == 6);
    }

    SECTION("Resources say what they are")
    {
        const ShaderParameter& albedo = Parameter(result, "albedo");
        CHECK(albedo.category == ParameterCategory::Texture);
        CHECK(albedo.texture_shape == TextureShape::Texture2D);
        CHECK(albedo.is_combined_sampler);
        CHECK(albedo.type_index == -1);
        CHECK(Parameter(result, "sky").texture_shape == TextureShape::TextureCube);
        CHECK(Parameter(result, "sky").is_combined_sampler);

        const ShaderParameter& elems = Parameter(result, "elems");
        CHECK(elems.category == ParameterCategory::StorageBuffer);
        CHECK(!elems.is_writable);
        const ShaderParameter& out_values = Parameter(result, "out_values");
        CHECK(out_values.category == ParameterCategory::StorageBuffer);
        CHECK(out_values.is_writable);
        const ShaderTypeLayout& out_element = Type(result, out_values.type_index);
        CHECK(out_element.kind == ShaderTypeKind::Scalar);
        CHECK(out_element.scalar_type == ScalarType::UInt32);
    }

    SECTION("A uniform buffer: vec3 aligns to 16, scalars pack after it, arrays and structs round to 16")
    {
        const ShaderParameter& buffer = Parameter(result, "FrameConstants");
        CHECK(buffer.size == 0);
        const ShaderTypeLayout& frame = Type(result, buffer.type_index);
        REQUIRE(frame.kind == ShaderTypeKind::Struct);
        CHECK(frame.name.IsEmpty());
        REQUIRE(frame.fields.GetSize() == 8);

        // vec3<f32>: align 16, size 12, so a u32 fits in the last four bytes.
        CHECK(Field(frame, "camera_position").offset == 0);
        const ShaderTypeLayout& vec3 = Type(result, Field(frame, "camera_position").type_index);
        CHECK(vec3.kind == ShaderTypeKind::Vector);
        CHECK(vec3.rows == 1);
        CHECK(vec3.columns == 3);
        CHECK(vec3.size == 12);
        CHECK(vec3.alignment == 16);
        CHECK(Field(frame, "count").offset == 12);
        CHECK(Type(result, Field(frame, "count").type_index).scalar_type == ScalarType::UInt32);
        // A float, then a vec4 aligned to 16: 12 bytes of padding.
        CHECK(Field(frame, "before_gap").offset == 16);
        CHECK(Field(frame, "after_gap").offset == 32);
        // array<f32, 4> in the uniform address space: stride rounded up to 16.
        CHECK(Field(frame, "arr").offset == 48);
        const ShaderTypeLayout& arr = Type(result, Field(frame, "arr").type_index);
        CHECK(arr.kind == ShaderTypeKind::Array);
        CHECK(arr.element_count == 4);
        CHECK(arr.stride == 16);
        CHECK(arr.size == 64);
        CHECK(Type(result, arr.element_type_index).kind == ShaderTypeKind::Scalar);
        // A struct in the uniform address space aligns to 16.
        CHECK(Field(frame, "inner").offset == 112);
        const ShaderTypeLayout& inner = Type(result, Field(frame, "inner").type_index);
        CHECK(inner.kind == ShaderTypeKind::Struct);
        CHECK(inner.name == Opal::StringUtf8("Inner"));
        CHECK(inner.alignment == 16);
        CHECK(inner.size == 16);
        CHECK(Field(inner, "a").offset == 0);
        CHECK(Field(inner, "b").offset == 8);
        CHECK(Field(frame, "after_inner").offset == 128);
        CHECK(Field(frame, "signed_value").offset == 132);
        CHECK(Type(result, Field(frame, "signed_value").type_index).scalar_type == ScalarType::Int32);
        // 136 bytes of fields, rounded up to the struct's alignment of 16.
        CHECK(frame.size == 144);
    }

    SECTION("A storage buffer: the same struct aligns to its largest member, not to 16")
    {
        const ShaderTypeLayout& elem = Type(result, Parameter(result, "elems").type_index);
        REQUIRE(elem.kind == ShaderTypeKind::Struct);
        CHECK(elem.name == Opal::StringUtf8("Elem"));
        CHECK(Field(elem, "p").offset == 0);
        CHECK(Field(elem, "q").offset == 12);
        CHECK(Field(elem, "m").offset == 16);
        const ShaderTypeLayout& matrix = Type(result, Field(elem, "m").type_index);
        CHECK(matrix.kind == ShaderTypeKind::Matrix);
        CHECK(matrix.rows == 4);
        CHECK(matrix.columns == 4);
        CHECK(matrix.scalar_type == ScalarType::Float32);
        CHECK(matrix.size == 64);
        CHECK(Field(elem, "inner").offset == 80);
        const ShaderTypeLayout& inner = Type(result, Field(elem, "inner").type_index);
        CHECK(inner.alignment == 8);
        CHECK(inner.size == 16);
        CHECK(Field(elem, "tail").offset == 96);
        // 100 bytes, rounded up to the alignment of the matrix and the vec3.
        CHECK(elem.size == 112);
        CHECK(elem.alignment == 16);
    }

    SECTION("Bare globals are one struct, each also a parameter whose binding index is its offset")
    {
        const ShaderTypeLayout& globals = Type(result, result.global_uniform_type_index);
        REQUIRE(globals.kind == ShaderTypeKind::Struct);
        REQUIRE(globals.fields.GetSize() == 2);
        CHECK(Field(globals, "mvp").offset == 0);
        CHECK(Field(globals, "tint").offset == 64);
        CHECK(Parameter(result, "tint").offset == 64);
        CHECK(Parameter(result, "tint").size == 4);
        CHECK(Type(result, Parameter(result, "mvp").type_index).kind == ShaderTypeKind::Matrix);
    }
}

TEST_CASE("ShaderCompiler reports no bare globals buffer when there is none", "[shader-compiler]")
{
    ShaderCompiler compiler;
    REQUIRE(compiler.LoadModule(k_no_globals_source, ShaderOutputFormat::Wgsl) == ErrorCode::Success);
    const CompileResult result = Unwrap(compiler.CompileModule());
    CHECK(result.global_uniform_binding_index == -1);
    CHECK(result.global_uniform_type_index == -1);
    CHECK(Parameter(result, "out_values").binding_index == 0);
}

TEST_CASE("ShaderCompiler loads a file that imports another", "[shader-compiler]")
{
    const Opal::StringUtf8 shared_path = ScratchPath("bake-shared.slang");
    const Opal::StringUtf8 main_path = ScratchPath("bake-main.slang");
    WriteScratch(shared_path, R"(
module bake_shared;

public struct Light
{
    public float4 color;
    public float intensity;
};
)");
    WriteScratch(main_path, R"(
import bake_shared;

cbuffer Lights
{
    Light light;
};

RWStructuredBuffer<float> out_values;

[shader("compute")]
[numthreads(1, 1, 1)]
void ComputeMain(uint3 id : SV_DispatchThreadID)
{
    out_values[id.x] = light.color.x * light.intensity;
}
)");

    ShaderCompiler compiler;
    REQUIRE(compiler.LoadModuleFromFile(main_path, ShaderOutputFormat::Wgsl) == ErrorCode::Success);

    SECTION("The dependencies name the file and the one it imports")
    {
        const Opal::DynamicArray<Opal::StringUtf8> dependencies = Unwrap(compiler.GetDependencies());
        CHECK(dependencies.GetSize() == 2);
        CHECK(DependsOn(dependencies, "bake-main.slang"));
        CHECK(DependsOn(dependencies, "bake-shared.slang"));
    }

    SECTION("The imported struct is in the layout")
    {
        const CompileResult result = Unwrap(compiler.CompileModule());
        const ShaderTypeLayout& lights = Type(result, Parameter(result, "Lights").type_index);
        const ShaderTypeLayout& light = Type(result, Field(lights, "light").type_index);
        CHECK(light.name == Opal::StringUtf8("Light"));
        CHECK(Field(light, "intensity").offset == 16);
        CHECK(light.size == 32);
    }

    SECTION("Fields say where they are declared, in either file")
    {
        const CompileResult result = Unwrap(compiler.CompileModule());
        const ShaderTypeLayout& lights = Type(result, Parameter(result, "Lights").type_index);
        const ShaderField& light_field = Field(lights, "light");
        const ShaderTypeLayout& light = Type(result, light_field.type_index);
        const ShaderField& intensity = Field(light, "intensity");

        Opal::DynamicArray<Opal::StringUtf8> paths;
        REQUIRE(paths.PushBack(light_field.source_path.Clone().GetValue()) == Opal::ErrorCode::Success);
        CHECK(DependsOn(paths, "bake-main.slang"));
        CHECK(light_field.source_line == 6);
        paths.Clear();
        REQUIRE(paths.PushBack(intensity.source_path.Clone().GetValue()) == Opal::ErrorCode::Success);
        CHECK(DependsOn(paths, "bake-shared.slang"));
        CHECK(intensity.source_line == 7);
    }
}

TEST_CASE("ShaderCompiler lists no import for a module from a string", "[shader-compiler]")
{
    ShaderCompiler compiler;
    REQUIRE(compiler.LoadModule(k_no_globals_source, ShaderOutputFormat::Wgsl) == ErrorCode::Success);
    const Opal::DynamicArray<Opal::StringUtf8> dependencies = Unwrap(compiler.GetDependencies());
    CHECK(dependencies.GetSize() <= 1);
}

TEST_CASE("ShaderCompiler reports a shader file it cannot use", "[shader-compiler]")
{
    ShaderCompiler compiler;

    SECTION("A path that names nothing")
    {
        CHECK(compiler.LoadModuleFromFile(ScratchPath("no-such-shader.slang"), ShaderOutputFormat::Wgsl) == ErrorCode::FileNotFound);
        CHECK(compiler.GetDependencies().GetError() == ErrorCode::InvalidArgument);
    }

    SECTION("A file that does not compile")
    {
        const Opal::StringUtf8 path = ScratchPath("bake-broken.slang");
        WriteScratch(path, "struct Broken { float a }\n");
        CHECK(compiler.LoadModuleFromFile(path, ShaderOutputFormat::Wgsl) == ErrorCode::ShaderCompilationError);
        CHECK(compiler.CompileModule().GetError() == ErrorCode::InvalidArgument);
    }

    SECTION("A file that imports a module that is not there")
    {
        const Opal::StringUtf8 path = ScratchPath("bake-missing-import.slang");
        WriteScratch(path, "import bake_no_such_module;\n");
        CHECK(compiler.LoadModuleFromFile(path, ShaderOutputFormat::Wgsl) == ErrorCode::ShaderCompilationError);
    }
}

TEST_CASE("ShaderCompiler discovers the module's static constants", "[shader-compiler]")
{
    constexpr const char* source = R"(
static const uint k_flag_albedo = 1 << 0;
static const uint k_flag_normal = 1 << 3;
static const int k_offset = -2;
static const float k_pi = 3.25;
static const float3 k_up = float3(0, 1, 0);
static uint s_counter = 0;
uniform float scale;

RWStructuredBuffer<float> out_values;

[shader("compute")]
[numthreads(1, 1, 1)]
void ComputeMain(uint3 id : SV_DispatchThreadID)
{
    out_values[id.x] = scale * k_pi + float(k_flag_albedo + k_flag_normal) + float(k_offset) + k_up.y;
}
)";
    ShaderCompiler compiler;
    REQUIRE(compiler.LoadModule(source, ShaderOutputFormat::Wgsl) == ErrorCode::Success);
    const Opal::DynamicArray<ShaderConstant> constants = Unwrap(compiler.DiscoverConstants());

    // Scalars only, in declaration order: not the vector, the mutable static or the uniform.
    REQUIRE(constants.GetSize() == 4);
    CHECK(constants[0]->name == Opal::StringUtf8("k_flag_albedo"));
    CHECK(constants[0]->scalar_type == ScalarType::UInt32);
    CHECK(constants[0]->is_integer);
    CHECK(constants[0]->integer_value == 1);
    CHECK(constants[1]->name == Opal::StringUtf8("k_flag_normal"));
    CHECK(constants[1]->integer_value == 8);
    CHECK(constants[2]->name == Opal::StringUtf8("k_offset"));
    CHECK(constants[2]->scalar_type == ScalarType::Int32);
    CHECK(constants[2]->integer_value == -2);
    CHECK(constants[3]->name == Opal::StringUtf8("k_pi"));
    CHECK(constants[3]->scalar_type == ScalarType::Float32);
    CHECK(!constants[3]->is_integer);
    CHECK(constants[3]->float_value == 3.25f);
}

TEST_CASE("ShaderCompiler merges two stages without type indices", "[shader-compiler]")
{
    // Each stage's indices point into its own types, so a merged parameter cannot keep one.
    ShaderCompiler compiler;
    REQUIRE(compiler.LoadModule(k_layout_source, ShaderOutputFormat::Wgsl) == ErrorCode::Success);
    const CompileResult vertex = Unwrap(compiler.CompileEntryPoint("VertexMain"));
    const CompileResult fragment = Unwrap(compiler.CompileEntryPoint("FragmentMain"));
    CHECK(Parameter(vertex, "elems").type_index >= 0);
    const Opal::DynamicArray<ShaderParameter> merged = Unwrap(ShaderCompiler::MergeParameters(vertex.parameters, fragment.parameters));
    REQUIRE(!merged.IsEmpty());
    for (u64 i = 0; i < merged.GetSize(); ++i)
    {
        CHECK(merged[i]->type_index == -1);
    }
}

TEST_CASE("ShaderCompiler refuses a whole-module compile it cannot do", "[shader-compiler]")
{
    ShaderCompiler compiler;

    SECTION("Before a module is loaded")
    {
        CHECK(compiler.CompileModule().GetError() == ErrorCode::InvalidArgument);
        CHECK(compiler.DiscoverConstants().GetError() == ErrorCode::InvalidArgument);
    }

    SECTION("GLSL, which holds one entry point per source")
    {
        REQUIRE(compiler.LoadModule(k_layout_source, ShaderOutputFormat::Glsl) == ErrorCode::Success);
        CHECK(compiler.CompileModule().GetError() == ErrorCode::InvalidArgument);
    }

    SECTION("A module with no entry point")
    {
        REQUIRE(compiler.LoadModule("struct Nothing { float a; };\n", ShaderOutputFormat::Wgsl) == ErrorCode::Success);
        CHECK(compiler.CompileModule().GetError() == ErrorCode::ShaderCompilationError);
    }
}
