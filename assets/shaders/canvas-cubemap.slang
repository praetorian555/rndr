// Cube map shader for Canvas API: one full-screen triangle that samples the sky in the direction of each pixel.

struct VertexInput
{
    float2 position : POSITION;
};

struct VertexOutput
{
    float4 position : SV_POSITION;
    float3 direction : TEXCOORD;
};

uniform float4x4 inverse_vp;

[shader("vertex")]
VertexOutput VertexMain(VertexInput in)
{
    VertexOutput out;
    out.position = float4(in.position, 0.999, 1);
    float4 world_pos = mul(inverse_vp, float4(in.position, 1, 1));
    out.direction = world_pos.xyz / world_pos.w;
    return out;
}

uniform SamplerCube cubemap;

[shader("fragment")]
float4 FragmentMain(VertexOutput in)
{
    return cubemap.Sample(normalize(in.direction));
}
