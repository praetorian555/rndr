// What the web Canvas blits and makes mip levels with, since WebGPU has neither glBlitFramebuffer nor glGenerateMipmap.
// One triangle covers the viewport, which is the destination region, and samples the source region, given in texture
// coordinates with v = 0 on the source's first row.

struct BlitConstants
{
    // u and v of the region's top-left corner, then of its bottom-right one.
    float4 source_rect;
};

ConstantBuffer<BlitConstants> blit;
Sampler2D source;

struct VertexOutput
{
    float4 position : SV_Position;
    float2 uv : TEXCOORD;
};

[shader("vertex")]
VertexOutput VertexMain(uint vertex : SV_VertexID)
{
    // (-1, -1), (3, -1) and (-1, 3): one triangle over the whole viewport.
    float2 ndc = float2(vertex == 1 ? 3.0 : -1.0, vertex == 2 ? 3.0 : -1.0);
    // 0 to 1 across the viewport, from its top-left corner.
    float2 t = float2((ndc.x + 1.0) * 0.5, (1.0 - ndc.y) * 0.5);
    VertexOutput output;
    output.position = float4(ndc, 0.0, 1.0);
    output.uv = lerp(blit.source_rect.xy, blit.source_rect.zw, t);
    return output;
}

[shader("fragment")]
float4 FragmentMain(VertexOutput input) : SV_Target
{
    return source.SampleLevel(input.uv, 0.0);
}
