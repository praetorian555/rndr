// Shape shader for Canvas API: 2D shapes with a color per vertex.

struct VertexInput
{
    float2 position : POSITION;
    float4 color : COLOR;
};

struct VertexOutput
{
    float4 position : SV_POSITION;
    float4 color : COLOR;
};

uniform float4x4 mvp;

[shader("vertex")]
VertexOutput VertexMain(VertexInput in)
{
    VertexOutput out;
    out.position = mul(mvp, float4(in.position, 0, 1));
    out.color = in.color;
    return out;
}

[shader("fragment")]
float4 FragmentMain(VertexOutput in)
{
    return in.color;
}
