// The bake tool's generator on small shaders, without a GPU and without running the tool: the C++ text it writes for
// a module ShaderCompiler compiled to WGSL. Offsets and padding are worked out by hand from WGSL's layout rules, the
// same way the [shader-compiler] cases are. Step 4 compiles what this writes; these cases read it.

#include <cstdlib>
#include <string>
#include <string_view>
#include <utility>

#include <catch2/catch2.hpp>

#include "opal/container/shared-ptr.h"
#include "opal/file-system.h"
#include "opal/logging.h"
#include "opal/paths.h"

#include "rndr/core/shader-bake.hpp"
#include "rndr/core/shader-compiler.hpp"
#include "rndr/log.hpp"

namespace
{

using namespace Rndr;

template <typename T>
T Unwrap(Opal::Expected<T, ErrorCode> result)
{
    if (!result.HasValue())
    {
        FAIL("The bake failed with error code " << static_cast<int>(result.GetError()));
    }
    return std::move(result.GetValue());
}

std::string Text(const Opal::StringUtf8& text)
{
    return {text.GetData(), text.GetSize()};
}

/** Every message logged while it lives, one per line. */
class CapturingSink final : public Opal::LogSink
{
public:
    void Write(Opal::LogLevel, Opal::StringViewUtf8, Opal::StringViewUtf8 message) override
    {
        text.append(message.GetData(), message.GetSize());
        text += '\n';
    }
    void Flush() override {}

    std::string text;
};

struct LogCapture
{
    LogCapture() : sink(Opal::MakeShared<Opal::LogSink, CapturingSink>(nullptr)) { REQUIRE(Rndr::GetLogger().AddSink(sink) == Opal::ErrorCode::Success); }
    ~LogCapture() { Rndr::GetLogger().RemoveSink(sink); }
    LogCapture(const LogCapture&) = delete;
    LogCapture& operator=(const LogCapture&) = delete;

    const std::string& Text() const { return static_cast<const CapturingSink*>(sink.Get())->text; }

    Opal::SharedPtr<Opal::LogSink> sink;
};

/** Where the case that needs a file writes it: RNDR_TEST_DATA_DIR when set, as the Forge suite does, else the build directory. */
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
    const Opal::StringUtf8 directory = Opal::Paths::Combine(*root, "shader-bake-test").GetValue();
    // The root first, since a checkout built elsewhere has no build directory. Already there is the ordinary case and
    // not a failure, so the codes are dropped rather than checked.
    (void)Opal::CreateDirectory(root);
    (void)Opal::CreateDirectory(directory);
    return Opal::Paths::Combine(*directory, file_name).GetValue();
}

ShaderBakeOptions Options(const char* source_path = "shaders/sample.slang")
{
    ShaderBakeOptions options;
    REQUIRE(options.namespace_name.Assign("Rndr::Test::Baked::Sample") == Opal::ErrorCode::Success);
    REQUIRE(options.header_include.Assign("sample.baked.hpp") == Opal::ErrorCode::Success);
    REQUIRE(options.source_path.Assign(source_path) == Opal::ErrorCode::Success);
    return options;
}

/** A loaded module, compiled whole, with what the generator takes besides. */
struct Compiled
{
    CompileResult module;
    Opal::DynamicArray<EntryPointInfo> entry_points;
    Opal::DynamicArray<ShaderConstant> constants;
};

Compiled CompileLoaded(const ShaderCompiler& compiler)
{
    Compiled out;
    out.module = Unwrap(compiler.CompileModule());
    out.entry_points = Unwrap(compiler.DiscoverEntryPoints());
    out.constants = Unwrap(compiler.DiscoverConstants());
    return out;
}

Compiled Compile(const char* source)
{
    ShaderCompiler compiler;
    REQUIRE(compiler.LoadModule(source, ShaderOutputFormat::Wgsl) == ErrorCode::Success);
    return CompileLoaded(compiler);
}

ShaderBakeOutput Bake(const char* source)
{
    const Compiled compiled = Compile(source);
    return Unwrap(GenerateBakedShader(compiled.module, compiled.entry_points, compiled.constants, Options()));
}

size_t CountOf(const std::string& text, const std::string& needle)
{
    size_t count = 0;
    for (size_t at = text.find(needle); at != std::string::npos; at = text.find(needle, at + needle.size()))
    {
        ++count;
    }
    return count;
}

// A float before a float4, a float3 and a float with nothing between, a nested struct and an array of them, and the
// same struct as a storage buffer's element, where it aligns to 8 rather than 16 but keeps its size and offsets.
constexpr const char* k_layout_source = R"(
struct Inner
{
    float2 a;
    float b;
};

cbuffer Frame
{
    float before;
    float4 after_gap;
    float3 position;
    float right_after;
    Inner inner;
    Inner inners[2];
    float tail;
};

StructuredBuffer<Inner> items;
RWStructuredBuffer<float> out_values;

[shader("compute")]
[numthreads(1, 1, 1)]
void ComputeMain(uint3 id : SV_DispatchThreadID)
{
    Inner item = items[id.x];
    out_values[id.x] = before + after_gap.x + position.y + right_after + inner.a.x + inners[1].b + tail + item.a.y + item.b;
}
)";

// One of each binding, bare globals, constants of each scalar type, vertex inputs and three stages.
constexpr const char* k_slots_source = R"(
static const uint k_flag_shadow = 1 << 3;
static const int k_offset = -3;
static const float k_scale = 0.5;
static const float k_one = 1.0;

uniform float4x4 view_projection;
uniform float exposure;

cbuffer MaterialConstants
{
    float4 tint;
};

StructuredBuffer<float4> positions;
RWStructuredBuffer<uint> outValues;
Sampler2D albedo;
SamplerCube sky;
Texture2D<float4> HDRMask;
SamplerState mask_sampler;

struct VertexInput
{
    float3 position : POSITION;
    float2 uv : TEXCOORD0;
    uint material : MATERIAL;
};

struct VertexOutput
{
    float4 position : SV_Position;
    float2 uv : TEXCOORD0;
};

[shader("vertex")]
VertexOutput VertexMain(VertexInput input)
{
    VertexOutput output;
    output.position = mul(view_projection, float4(input.position, 1.0) + positions[input.material]) * exposure;
    output.uv = input.uv * k_scale;
    return output;
}

[shader("fragment")]
float4 FragmentMain(VertexOutput input) : SV_Target
{
    float3 direction = float3(input.uv, 1.0);
    return albedo.Sample(input.uv) * sky.Sample(direction) * HDRMask.Sample(mask_sampler, input.uv) * tint;
}

[shader("compute")]
[numthreads(8, 4, 1)]
void ComputeMain(uint3 id : SV_DispatchThreadID)
{
    outValues[id.x] = k_flag_shadow + uint(k_offset + 3);
}
)";

// Every field the generator refuses, with each on a line of its own so that a message can be told apart by its line.
constexpr const char* k_refused_source = R"(
struct Flags
{
    bool enabled;
};

struct Small
{
    float value;
};

cbuffer Refused
{
    Flags flags;
    float3x3 rotation;
    float weights[4];
    Small small;
};

StructuredBuffer<Small> smalls;
StructuredBuffer<float3> directions;
ByteAddressBuffer raw;
RWStructuredBuffer<float> out_values;
uniform bool use_fog;

[shader("compute")]
[numthreads(1, 1, 1)]
void ComputeMain(uint3 id : SV_DispatchThreadID)
{
    float total = float(flags.enabled) + rotation[0].x + weights[2] + small.value + smalls[id.x].value + directions[id.x].z;
    out_values[id.x] = total + asfloat(raw.Load(0)) + float(use_fog);
}
)";

// Bindings used by one stage, by two, and by none, the bare globals among them.
constexpr const char* k_stages_source = R"(
uniform float scale;

cbuffer Shared
{
    float4 tint;
};

cbuffer Unused
{
    float4 nothing;
};

StructuredBuffer<float4> offsets;
RWStructuredBuffer<float> results;
Sampler2D albedo;

struct VertexOutput
{
    float4 position : SV_Position;
    float2 uv : TEXCOORD0;
};

[shader("vertex")]
VertexOutput VertexMain(uint vertex_id : SV_VertexID)
{
    VertexOutput output;
    output.position = offsets[vertex_id] * tint.x;
    output.uv = float2(0.0, 0.0);
    return output;
}

[shader("fragment")]
float4 FragmentMain(VertexOutput input) : SV_Target
{
    return albedo.Sample(input.uv) * tint * scale;
}

[shader("compute")]
[numthreads(1, 1, 1)]
void ComputeMain(uint3 id : SV_DispatchThreadID)
{
    results[id.x] = offsets[id.x].y;
}
)";

/** A type for a module built by hand, for what no shader the compiler accepts would give the generator. */
ShaderTypeLayout HandType(ShaderTypeKind kind, u32 size, u32 alignment)
{
    ShaderTypeLayout type;
    type.kind = kind;
    type.size = size;
    type.alignment = alignment;
    if (kind == ShaderTypeKind::Scalar)
    {
        type.scalar_type = ScalarType::Float32;
        type.rows = 1;
        type.columns = 1;
    }
    else if (kind == ShaderTypeKind::Vector)
    {
        type.scalar_type = ScalarType::Float32;
        type.rows = 1;
        type.columns = size / 4;
    }
    return type;
}

ShaderField HandField(const char* name, u32 offset, i32 type_index)
{
    ShaderField field;
    REQUIRE(field.name.Assign(name) == Opal::ErrorCode::Success);
    field.offset = offset;
    field.type_index = type_index;
    return field;
}

ShaderParameter HandBuffer(const char* name, i32 space, i32 binding, i32 type_index)
{
    ShaderParameter parameter;
    REQUIRE(parameter.name.Assign(name) == Opal::ErrorCode::Success);
    parameter.binding_space = space;
    parameter.binding_index = binding;
    parameter.category = ParameterCategory::Uniform;
    parameter.type_index = type_index;
    return parameter;
}

}  // namespace

TEST_CASE("The bake lays out structs with explicit padding", "[shader-bake]")
{
    const ShaderBakeOutput output = Bake(k_layout_source);
    const std::string header = Text(output.header);
    INFO(header);

    SECTION("A gap before a float4 is padding, and a float3 and a float sit together")
    {
        CHECK(header.find(R"(struct Frame
{
    Rndr::f32 before;
    Rndr::u8 padding_0[12];
    Rndr::Vector4f after_gap;
    Rndr::Vector3f position;
    Rndr::f32 right_after;
    Inner inner;
    Inner inners[2];
    Rndr::f32 tail;
    Rndr::u8 padding_1[12];
};
static_assert(sizeof(Frame) == 112);
static_assert(offsetof(Frame, before) == 0);
static_assert(offsetof(Frame, after_gap) == 16);
static_assert(offsetof(Frame, position) == 32);
static_assert(offsetof(Frame, right_after) == 44);
static_assert(offsetof(Frame, inner) == 48);
static_assert(offsetof(Frame, inners) == 64);
static_assert(offsetof(Frame, tail) == 96);
)") != std::string::npos);
    }

    SECTION("A nested struct comes first, once, with its tail padded to its size")
    {
        CHECK(header.find(R"(struct Inner
{
    Rndr::Vector2f a;
    Rndr::f32 b;
    Rndr::u8 padding_0[4];
};
static_assert(sizeof(Inner) == 16);
static_assert(offsetof(Inner, a) == 0);
static_assert(offsetof(Inner, b) == 8);
)") != std::string::npos);
        CHECK(CountOf(header, "struct Inner\n") == 1);
        CHECK(header.find("struct Inner\n") < header.find("struct Frame\n"));
    }

    SECTION("Buffers become slots named in snake case")
    {
        CHECK(header.find("inline constexpr Rndr::UniformSlot<Frame> k_frame{0, 0};\n") != std::string::npos);
        CHECK(header.find("inline constexpr Rndr::StorageSlot<Inner> k_items{0, 1, false};\n") != std::string::npos);
        CHECK(header.find("inline constexpr Rndr::StorageSlot<Rndr::f32> k_out_values{0, 2, true};\n") != std::string::npos);
    }

    SECTION("The header is a header in the namespace asked for")
    {
        CHECK(header.rfind("// Generated by rndr_bake from sample.slang. Do not edit.\n#pragma once\n", 0) == 0);
        CHECK(header.find("#include \"rndr/core/baked-shader.hpp\"\n") != std::string::npos);
        CHECK(header.find("\nnamespace Rndr::Test::Baked::Sample\n{\n") != std::string::npos);
        CHECK(header.find("extern const Rndr::BakedShader k_shader;\n") != std::string::npos);
        // A shader with no static const and no vertex stage has neither.
        CHECK(header.find("k_vertex_inputs") == std::string::npos);
    }
}

TEST_CASE("The bake gives every binding a slot and a table entry", "[shader-bake]")
{
    const ShaderBakeOutput output = Bake(k_slots_source);
    const std::string header = Text(output.header);
    const std::string source = Text(output.source);
    INFO(header);
    INFO(source);

    SECTION("Bare globals are a struct named Globals, in the buffer before every other binding")
    {
        CHECK(header.find(R"(struct Globals
{
    Rndr::Matrix4x4f view_projection;
    Rndr::f32 exposure;
    Rndr::u8 padding_0[12];
};
static_assert(sizeof(Globals) == 80);
)") != std::string::npos);
        CHECK(header.find("inline constexpr Rndr::UniformSlot<Globals> k_globals{0, 0};\n") != std::string::npos);
    }

    SECTION("Each resource has its slot, and a Sampler2D's sampler takes the binding after its texture")
    {
        CHECK(header.find(R"(inline constexpr Rndr::UniformSlot<Globals> k_globals{0, 0};
inline constexpr Rndr::UniformSlot<MaterialConstants> k_material_constants{0, 1};
inline constexpr Rndr::StorageSlot<Rndr::Vector4f> k_positions{0, 2, false};
inline constexpr Rndr::StorageSlot<Rndr::u32> k_out_values{0, 3, true};
inline constexpr Rndr::TextureSlot k_albedo{0, 4, 5};
inline constexpr Rndr::TextureSlot k_sky{0, 6, 7};
inline constexpr Rndr::TextureSlot k_hdr_mask{0, 8, Rndr::k_baked_no_binding};
inline constexpr Rndr::SamplerSlot k_mask_sampler{0, 9};
)") != std::string::npos);
    }

    SECTION("The binding table lists each binding, both halves of a Sampler2D apart, with the stages that use it")
    {
        CHECK(source.find(R"(constexpr Rndr::BakedBinding k_bindings[] = {
    {"globals", 0, 0, Rndr::BakedBindingKind::UniformBuffer, Rndr::BakedTextureShape::None, 80, Rndr::k_baked_stage_vertex},
    {"MaterialConstants", 0, 1, Rndr::BakedBindingKind::UniformBuffer, Rndr::BakedTextureShape::None, 16, Rndr::k_baked_stage_fragment},
    {"positions", 0, 2, Rndr::BakedBindingKind::ReadOnlyStorageBuffer, Rndr::BakedTextureShape::None, 16, Rndr::k_baked_stage_vertex},
    {"outValues", 0, 3, Rndr::BakedBindingKind::StorageBuffer, Rndr::BakedTextureShape::None, 4, Rndr::k_baked_stage_compute},
    {"albedo", 0, 4, Rndr::BakedBindingKind::Texture, Rndr::BakedTextureShape::Texture2D, 0, Rndr::k_baked_stage_fragment},
    {"albedo", 0, 5, Rndr::BakedBindingKind::Sampler, Rndr::BakedTextureShape::None, 0, Rndr::k_baked_stage_fragment},
    {"sky", 0, 6, Rndr::BakedBindingKind::Texture, Rndr::BakedTextureShape::TextureCube, 0, Rndr::k_baked_stage_fragment},
    {"sky", 0, 7, Rndr::BakedBindingKind::Sampler, Rndr::BakedTextureShape::None, 0, Rndr::k_baked_stage_fragment},
    {"HDRMask", 0, 8, Rndr::BakedBindingKind::Texture, Rndr::BakedTextureShape::Texture2D, 0, Rndr::k_baked_stage_fragment},
    {"mask_sampler", 0, 9, Rndr::BakedBindingKind::Sampler, Rndr::BakedTextureShape::None, 0, Rndr::k_baked_stage_fragment},
};
)") != std::string::npos);
    }

    SECTION("Static consts keep their names and types")
    {
        CHECK(header.find(R"(inline constexpr Rndr::u32 k_flag_shadow = 8u;
inline constexpr Rndr::i32 k_offset = -3;
inline constexpr Rndr::f32 k_scale = 0.5f;
inline constexpr Rndr::f32 k_one = 1.0f;
)") != std::string::npos);
    }

    SECTION("The vertex inputs have their locations and formats")
    {
        CHECK(header.find(R"(inline constexpr Rndr::BakedVertexInput k_vertex_inputs[] = {
    {"position", 0, Rndr::BakedScalarType::Float32, 3},
    {"uv", 1, Rndr::BakedScalarType::Float32, 2},
    {"material", 2, Rndr::BakedScalarType::UInt32, 1},
};
)") != std::string::npos);
    }

    SECTION("The shader names its entry points, its tables and its thread group size")
    {
        CHECK(source.find(R"(constexpr Rndr::BakedEntryPoint k_entry_points[] = {
    {"VertexMain", Rndr::BakedStage::Vertex},
    {"FragmentMain", Rndr::BakedStage::Fragment},
    {"ComputeMain", Rndr::BakedStage::Compute},
};
)") != std::string::npos);
        CHECK(source.find(R"(    k_entry_points,
    3,
    k_bindings,
    10,
    k_vertex_inputs,
    3,
    8,
    4,
    1,
};
)") != std::string::npos);
    }
}

TEST_CASE("The bake gives each binding the stages that use it", "[shader-bake]")
{
    const Compiled compiled = Compile(k_stages_source);
    const ShaderBakeOutput output = Unwrap(GenerateBakedShader(compiled.module, compiled.entry_points, compiled.constants, Options()));
    const std::string source = Text(output.source);
    INFO(source);

    CHECK(source.find(R"(constexpr Rndr::BakedBinding k_bindings[] = {
    {"globals", 0, 0, Rndr::BakedBindingKind::UniformBuffer, Rndr::BakedTextureShape::None, 16, Rndr::k_baked_stage_fragment},
    {"Shared", 0, 1, Rndr::BakedBindingKind::UniformBuffer, Rndr::BakedTextureShape::None, 16, Rndr::k_baked_stage_vertex | Rndr::k_baked_stage_fragment},
    {"Unused", 0, 2, Rndr::BakedBindingKind::UniformBuffer, Rndr::BakedTextureShape::None, 16, 0},
    {"offsets", 0, 3, Rndr::BakedBindingKind::ReadOnlyStorageBuffer, Rndr::BakedTextureShape::None, 16, Rndr::k_baked_stage_vertex | Rndr::k_baked_stage_compute},
    {"results", 0, 4, Rndr::BakedBindingKind::StorageBuffer, Rndr::BakedTextureShape::None, 4, Rndr::k_baked_stage_compute},
    {"albedo", 0, 5, Rndr::BakedBindingKind::Texture, Rndr::BakedTextureShape::Texture2D, 0, Rndr::k_baked_stage_fragment},
    {"albedo", 0, 6, Rndr::BakedBindingKind::Sampler, Rndr::BakedTextureShape::None, 0, Rndr::k_baked_stage_fragment},
};
)") != std::string::npos);

    // The compiler's own record, which the table is written from: the buffer of bare globals, and a field of a cbuffer,
    // which has no binding of its own.
    CHECK(compiled.module.global_uniform_stages == ShaderStageBit(ShaderStage::Fragment));
    for (const ShaderParameter& parameter : compiled.module.parameters)
    {
        if (parameter.category == ParameterCategory::Uniform && parameter.size > 0)
        {
            INFO(parameter.name.GetData());
            CHECK(parameter.stages == 0);
        }
    }
}

TEST_CASE("The bake holds the code as characters, the same on every run", "[shader-bake]")
{
    const Compiled compiled = Compile(k_slots_source);
    const ShaderBakeOutput first = Unwrap(GenerateBakedShader(compiled.module, compiled.entry_points, compiled.constants, Options()));
    const ShaderBakeOutput second = Unwrap(GenerateBakedShader(compiled.module, compiled.entry_points, compiled.constants, Options()));
    CHECK(first.header == second.header);
    CHECK(first.source == second.source);

    std::string code(reinterpret_cast<const char*>(compiled.module.code.GetData()), compiled.module.code.GetSize());
    while (!code.empty() && code.back() == '\0')
    {
        code.pop_back();
    }
    REQUIRE(code.size() > 16);

    // The characters in order, sixteen to a line, back to the code they were made from.
    const std::string source = Text(first.source);
    const size_t begin = source.find("constexpr char k_code[] = {\n");
    REQUIRE(begin != std::string::npos);
    const size_t end = source.find("'\\0'};\n", begin);
    REQUIRE(end != std::string::npos);
    std::string decoded;
    for (size_t at = source.find('\'', begin); at != std::string::npos && at < end; at = source.find('\'', at))
    {
        const size_t close = source.find("',", at + 2);
        REQUIRE(close != std::string::npos);
        const std::string literal = source.substr(at + 1, close - at - 1);
        if (literal == "\\n")
        {
            decoded += '\n';
        }
        else if (literal == "\\t")
        {
            decoded += '\t';
        }
        else if (literal == "\\r")
        {
            decoded += '\r';
        }
        else if (literal == "\\'")
        {
            decoded += '\'';
        }
        else if (literal == "\\\\")
        {
            decoded += '\\';
        }
        else if (literal.size() == 4 && literal[0] == '\\' && literal[1] == 'x')
        {
            decoded += static_cast<char>(std::stoi(literal.substr(2), nullptr, 16));
        }
        else
        {
            REQUIRE(literal.size() == 1);
            decoded += literal[0];
        }
        at = close + 2;
    }
    CHECK(decoded == code);
    CHECK(source.find("const Rndr::BakedShader k_shader = {\n    k_code,\n    " + std::to_string(code.size()) + ",\n") != std::string::npos);
    CHECK(source.rfind("// Generated by rndr_bake from sample.slang. Do not edit.\n#include \"sample.baked.hpp\"\n", 0) == 0);
}

TEST_CASE("The bake refuses what C++ cannot mirror, at the file and line", "[shader-bake]")
{
    const Opal::StringUtf8 path = ScratchPath("bake-refused.slang");
    REQUIRE(Opal::WriteStringToFile(path, k_refused_source) == Opal::ErrorCode::Success);
    ShaderCompiler compiler;
    REQUIRE(compiler.LoadModuleFromFile(path, ShaderOutputFormat::Wgsl) == ErrorCode::Success);
    const Compiled compiled = CompileLoaded(compiler);

    LogCapture log;
    const Opal::Expected<ShaderBakeOutput, ErrorCode> result =
        GenerateBakedShader(compiled.module, compiled.entry_points, compiled.constants, Options(*path));
    REQUIRE(!result.HasValue());
    CHECK(result.GetError() == ErrorCode::ShaderCompilationError);

    const std::string& text = log.Text();
    INFO(text);
    CHECK(text.find("bake-refused.slang:4: Flags.enabled: a bool has no layout in a WGSL buffer; use uint") != std::string::npos);
    CHECK(text.find("bake-refused.slang:15: Refused.rotation: WGSL pads each column of a float3x3 to 16 bytes; use float4x4") !=
          std::string::npos);
    CHECK(text.find("bake-refused.slang:16: Refused.weights: its elements are 16 bytes apart and 4 bytes long") != std::string::npos);
    CHECK(text.find("bake-refused.slang:9: Small: is laid out two ways, 16 bytes in one buffer and 4 in another") != std::string::npos);
    CHECK(text.find("bake-refused.slang: directions: its elements are 12 bytes long and aligned to 16") != std::string::npos);
    CHECK(text.find("bake-refused.slang: raw: a storage buffer with no element type") != std::string::npos);
    CHECK(text.find("bake-refused.slang:24: Globals.use_fog: a bool has no layout in a WGSL buffer; use uint") != std::string::npos);
    CHECK(text.find("bake-refused.slang: 7 refused, as logged above") != std::string::npos);
}

TEST_CASE("The bake refuses a struct laid out two ways with the same size", "[shader-bake]")
{
    // Two buffers of a struct named Pair, 32 bytes in both, that differ only inside. No shader gives this, since what
    // moves a field in WGSL grows the struct too, but the generator does not rely on that.
    CompileResult module;
    REQUIRE(module.types.PushBack(HandType(ShaderTypeKind::Scalar, 4, 4)) == Opal::ErrorCode::Success);
    REQUIRE(module.types.PushBack(HandType(ShaderTypeKind::Vector, 16, 16)) == Opal::ErrorCode::Success);
    ShaderTypeLayout first = HandType(ShaderTypeKind::Struct, 32, 16);
    first.name = "Pair";
    REQUIRE(first.fields.PushBack(HandField("a", 0, 0)) == Opal::ErrorCode::Success);
    REQUIRE(first.fields.PushBack(HandField("b", 16, 1)) == Opal::ErrorCode::Success);
    ShaderTypeLayout second = HandType(ShaderTypeKind::Struct, 32, 16);
    second.name = "Pair";
    REQUIRE(second.fields.PushBack(HandField("a", 0, 0)) == Opal::ErrorCode::Success);

    SECTION("By a field's offset")
    {
        REQUIRE(second.fields.PushBack(HandField("b", 8, 1)) == Opal::ErrorCode::Success);
    }
    SECTION("By a field's size")
    {
        REQUIRE(second.fields.PushBack(HandField("b", 16, 0)) == Opal::ErrorCode::Success);
    }

    REQUIRE(module.types.PushBack(std::move(first)) == Opal::ErrorCode::Success);
    REQUIRE(module.types.PushBack(std::move(second)) == Opal::ErrorCode::Success);
    REQUIRE(module.parameters.PushBack(HandBuffer("First", 0, 0, 2)) == Opal::ErrorCode::Success);
    REQUIRE(module.parameters.PushBack(HandBuffer("Second", 0, 1, 3)) == Opal::ErrorCode::Success);

    LogCapture log;
    const Opal::Expected<ShaderBakeOutput, ErrorCode> result = GenerateBakedShader(module, {}, {}, Options());
    INFO(log.Text());
    REQUIRE(!result.HasValue());
    CHECK(result.GetError() == ErrorCode::ShaderCompilationError);
    CHECK(log.Text().find("sample.slang: Pair: is laid out two ways, 32 bytes in one buffer and 32 in another") != std::string::npos);
}

TEST_CASE("The bake sorts bindings and escapes any character of the code", "[shader-bake]")
{
    CompileResult module;
    ShaderTypeLayout block = HandType(ShaderTypeKind::Struct, 16, 16);
    block.name = "Block";
    REQUIRE(block.fields.PushBack(HandField("value", 0, 1)) == Opal::ErrorCode::Success);
    REQUIRE(module.types.PushBack(std::move(block)) == Opal::ErrorCode::Success);
    REQUIRE(module.types.PushBack(HandType(ShaderTypeKind::Vector, 16, 16)) == Opal::ErrorCode::Success);
    REQUIRE(module.parameters.PushBack(HandBuffer("late", 0, 3, 0)) == Opal::ErrorCode::Success);
    REQUIRE(module.parameters.PushBack(HandBuffer("other_group", 1, 0, 0)) == Opal::ErrorCode::Success);
    REQUIRE(module.parameters.PushBack(HandBuffer("early", 0, 1, 0)) == Opal::ErrorCode::Success);
    const char code[] = "a'b\\c\n\t\r\x01\x7F\0\0";
    for (const char c : std::string_view(code, sizeof(code) - 1))
    {
        REQUIRE(module.code.PushBack(static_cast<u8>(c)) == Opal::ErrorCode::Success);
    }

    const ShaderBakeOutput output = Unwrap(GenerateBakedShader(module, {}, {}, Options()));
    const std::string source = Text(output.source);
    INFO(source);
    CHECK(source.find(R"(constexpr Rndr::BakedBinding k_bindings[] = {
    {"early", 0, 1, Rndr::BakedBindingKind::UniformBuffer, Rndr::BakedTextureShape::None, 16, 0},
    {"late", 0, 3, Rndr::BakedBindingKind::UniformBuffer, Rndr::BakedTextureShape::None, 16, 0},
    {"other_group", 1, 0, Rndr::BakedBindingKind::UniformBuffer, Rndr::BakedTextureShape::None, 16, 0},
};
)") != std::string::npos);
    // The trailing NULs are dropped, and the array ends in one of its own that code_size does not count.
    CHECK(source.find(R"(constexpr char k_code[] = {
    'a', '\'', 'b', '\\', 'c', '\n', '\t', '\r', '\x01', '\x7F',
    '\0'};
)") != std::string::npos);
    CHECK(source.find("    k_code,\n    10,\n    nullptr,\n    0,\n    k_bindings,\n    3,\n    nullptr,\n    0,\n") != std::string::npos);
    CHECK(Text(output.header).find("inline constexpr Rndr::UniformSlot<Block> k_other_group{1, 0};\n") != std::string::npos);
}

TEST_CASE("The bake refuses options that would break the text", "[shader-bake]")
{
    const Compiled compiled = Compile(k_layout_source);
    ShaderBakeOptions options = Options();

    SECTION("A namespace that is not identifiers joined by ::")
    {
        options.namespace_name = "Rndr::Bad Name";
        const Opal::Expected<ShaderBakeOutput, ErrorCode> result =
            GenerateBakedShader(compiled.module, compiled.entry_points, compiled.constants, options);
        REQUIRE(!result.HasValue());
        CHECK(result.GetError() == ErrorCode::InvalidArgument);
    }

    SECTION("An empty namespace part")
    {
        options.namespace_name = "Rndr::::Sample";
        const Opal::Expected<ShaderBakeOutput, ErrorCode> result =
            GenerateBakedShader(compiled.module, compiled.entry_points, compiled.constants, options);
        REQUIRE(!result.HasValue());
        CHECK(result.GetError() == ErrorCode::InvalidArgument);
    }

    SECTION("No header to include")
    {
        options.header_include = "";
        const Opal::Expected<ShaderBakeOutput, ErrorCode> result =
            GenerateBakedShader(compiled.module, compiled.entry_points, compiled.constants, options);
        REQUIRE(!result.HasValue());
        CHECK(result.GetError() == ErrorCode::InvalidArgument);
    }
}
