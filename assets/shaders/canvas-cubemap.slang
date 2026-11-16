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

// 1 when the target stores what it is given, so the shader encodes the linear sample to sRGB; 0 when the target encodes.
uniform uint encode_srgb;

float3 LinearToSrgb(float3 c)
{
    return select(c <= float3(0.0031308), c * 12.92, 1.055 * pow(c, float3(1.0 / 2.4)) - 0.055);
}

[shader("fragment")]
float4 FragmentMain(VertexOutput in)
{
    float4 c = cubemap.Sample(normalize(in.direction));
    return float4(encode_srgb != 0 ? LinearToSrgb(saturate(c.rgb)) : c.rgb, c.a);
}
