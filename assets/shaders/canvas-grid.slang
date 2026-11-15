// Grid shader for Canvas API: an anti-aliased ground grid on the XZ plane, a thicker line every k_major_spacing units,
// with the X axis red and the Z axis blue.
//
// The lines follow Ben Golus's "pristine grid": a line covers as much of a pixel as its width does, never drawn thinner
// than a pixel but dimmed to match, and where a cell shrinks toward a pixel the lines fade to the grid's average
// coverage rather than alias. Each line has one color, and its coverage goes to alpha. Widths are in world units.

static const float k_line_width = 0.02;
static const float k_major_spacing = 10.0;
static const float k_major_line_width = 0.04;
static const float k_axis_width = 0.04;
static const float3 k_line_color = float3(1, 1, 1);
static const float3 k_x_axis_color = float3(1, 0, 0);
static const float3 k_z_axis_color = float3(0, 0, 1);

struct VertexInput
{
    float3 position : POSITION;
};

struct VertexOutput
{
    float4 position : SV_POSITION;
    float3 world_position : TEXCOORD0;
};

cbuffer FrameConstants
{
    uniform float4x4 view;
    uniform float4x4 projection;
};

[shader("vertex")]
VertexOutput VertexMain(VertexInput in)
{
    VertexOutput out;
    out.position = mul(projection, mul(view, float4(in.position, 1)));
    out.world_position = in.position;
    return out;
}

// How much of the pixel a line covers along each axis. distance is 0 on the line and 1 a cell's width away, and
// line_width is the line's width in cells.
float2 LineCoverage(float2 distance, float2 uv_deriv, float line_width)
{
    float2 draw_width = clamp(float2(line_width), uv_deriv, float2(0.5));
    float2 line_aa = max(uv_deriv, float2(0.000001)) * 1.5;
    float2 coverage = 1.0 - smoothstep(draw_width - line_aa, draw_width + line_aa, distance);
    return coverage * saturate(line_width / draw_width);
}

// How much of the pixel the lines at the whole numbers of uv cover, both directions together. uv is in cells, and
// line_width in cells too.
float GridCoverage(float2 uv, float2 uv_deriv, float line_width)
{
    // 0 at whole numbers, 1 halfway between.
    float2 grid_distance = 1.0 - abs(frac(uv) * 2.0 - 1.0);
    float2 grid2 = LineCoverage(grid_distance, uv_deriv, line_width);
    grid2 = lerp(grid2, float2(line_width), saturate(uv_deriv * 2.0 - 1.0));
    return lerp(grid2.x, 1.0, grid2.y);
}

// Premultiplied color over premultiplied color.
float4 Over(float4 under, float3 color, float coverage)
{
    return float4(color * coverage + under.rgb * (1.0 - coverage), coverage + under.a * (1.0 - coverage));
}

[shader("fragment")]
float4 FragmentMain(VertexOutput in)
{
    float2 uv = in.world_position.xz;
    float4 uv_ddxy = float4(ddx(uv), ddy(uv));
    float2 uv_deriv = float2(length(uv_ddxy.xz), length(uv_ddxy.yw));

    float minor = GridCoverage(uv, uv_deriv, k_line_width);
    float major = GridCoverage(uv / k_major_spacing, uv_deriv / k_major_spacing, k_major_line_width / k_major_spacing);
    float grid = lerp(minor, 1.0, major);

    float2 axis2 = LineCoverage(abs(uv) * 2.0, uv_deriv, k_axis_width);

    float4 color = float4(k_line_color * grid, grid);
    color = Over(color, k_x_axis_color, axis2.y);
    color = Over(color, k_z_axis_color, axis2.x);
    return float4(color.rgb / max(color.a, 0.000001), color.a);
}
