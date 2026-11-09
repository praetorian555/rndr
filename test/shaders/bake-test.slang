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

// Every field of every buffer, and what each texture holds, copied as bits into out_values in the order web_bake_test
// expects them. A field the CPU wrote at another offset than this reads it from comes back as another field's value.
void CopyLight(Light value, inout uint at)
{
    for (int i = 0; i < 4; ++i)
    {
        out_values[at++] = asuint(value.color[i]);
    }
    out_values[at++] = asuint(value.intensity);
}

void CopyFloat4(float4 value, inout uint at)
{
    for (int i = 0; i < 4; ++i)
    {
        out_values[at++] = asuint(value[i]);
    }
}

[shader("compute")]
[numthreads(8, 4, 1)]
void ComputeMain(uint3 id : SV_DispatchThreadID)
{
    if (id.x != 0 || id.y != 0)
    {
        return;
    }
    uint at = 0;

    // Globals, the matrix element by element: row r, column c.
    for (int r = 0; r < 4; ++r)
    {
        for (int c = 0; c < 4; ++c)
        {
            out_values[at++] = asuint(view_projection[r][c]);
        }
    }
    out_values[at++] = asuint(exposure);

    // FrameConstants.
    out_values[at++] = asuint(before);
    CopyFloat4(after_gap, at);
    for (int i = 0; i < 3; ++i)
    {
        out_values[at++] = asuint(position[i]);
    }
    out_values[at++] = asuint(right_after);
    out_values[at++] = asuint(cell.x);
    out_values[at++] = asuint(cell.y);
    for (int i = 0; i < 4; ++i)
    {
        out_values[at++] = mask[i];
    }
    CopyLight(light, at);
    CopyLight(lights[0], at);
    CopyLight(lights[1], at);
    out_values[at++] = asuint(tail);

    // The storage buffer's two elements.
    CopyLight(light_list[0], at);
    CopyLight(light_list[1], at);

    // Each texture's one texel, through its sampler.
    CopyFloat4(albedo.SampleLevel(float2(0.5, 0.5), 0.0), at);
    CopyFloat4(sky.SampleLevel(float3(1.0, 0.0, 0.0), 0.0), at);
    CopyFloat4(detail.SampleLevel(detail_sampler, float2(0.5, 0.5), 0.0), at);

    // How many values were written, last, so a shorter copy cannot pass.
    out_values[at] = at;
}
