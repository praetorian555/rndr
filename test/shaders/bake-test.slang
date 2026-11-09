// Every case the bake supports, baked into the BakeTest module by rndr_bake. The cases in test/bake-test.cpp use what
// it generates, and the static_asserts in the generated header run in every compile of them.

import bake_test_shared;

static const uint k_flag_shadow = 1 << 3;
static const int k_offset = -3;
static const float k_scale = 0.5;

// Bare globals, which become the struct Globals.
uniform float4x4 view_projection;
uniform float exposure;

// Padding before a float4, none between a float3 and a float, integer vectors, an imported struct and an array of it.
cbuffer FrameConstants
{
    float before;
    float4 after_gap;
    float3 position;
    float right_after;
    int2 cell;
    uint4 mask;
    Light light;
    Light lights[2];
    float tail;
};

// The same struct as a storage buffer's element, where it keeps its size and offsets.
StructuredBuffer<Light> light_list;
RWStructuredBuffer<uint> out_values;
Sampler2D albedo;
SamplerCube sky;
Texture2D<float4> detail;
SamplerState detail_sampler;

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
    float3 direction : TEXCOORD1;
};

[shader("vertex")]
VertexOutput VertexMain(VertexInput input)
{
    VertexOutput output;
    Light instance_light = light_list[input.material];
    output.position = mul(view_projection, float4(input.position + position, 1.0)) * exposure;
    output.uv = input.uv * k_scale;
    output.direction = float3(input.uv, 1.0) * instance_light.intensity;
    return output;
}

[shader("fragment")]
float4 FragmentMain(VertexOutput input) : SV_Target
{
    float4 lit = light.color * light.intensity + lights[0].color * lights[1].intensity;
    return albedo.Sample(input.uv) * sky.Sample(input.direction) * detail.Sample(detail_sampler, input.uv) * lit * after_gap +
           before + right_after;
}

[shader("compute")]
[numthreads(8, 4, 1)]
void ComputeMain(uint3 id : SV_DispatchThreadID)
{
    out_values[id.x] = k_flag_shadow + uint(cell.x + k_offset) + mask.y + asuint(tail);
}
