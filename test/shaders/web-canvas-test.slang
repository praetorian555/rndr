// What web_canvas_test draws with: a uniform color, a color per instance from a storage buffer, or a sampled texture,
// picked by mode. Each kind of binding the web Brush sets through a slot is here once.

struct VertexInput
{
    float3 position : POSITION;
    float2 uv : TEXCOORD;
};

struct DrawConstants
{
    float4 color;
    // Added to the position once per instance, so that instances land side by side.
    float4 instance_offset;
    // 0: color, 1: instance_colors[instance], 2: albedo.
    uint mode;
};

ConstantBuffer<DrawConstants> constants;
StructuredBuffer<float4> instance_colors;
Sampler2D albedo;

struct VertexOutput
{
    float4 position : SV_Position;
    float4 color : COLOR;
    float2 uv : TEXCOORD;
};

[shader("vertex")]
VertexOutput VertexMain(VertexInput input, uint instance : SV_InstanceID)
{
    VertexOutput output;
    output.position = float4(input.position.xy + constants.instance_offset.xy * float(instance), input.position.z, 1.0);
    output.color = constants.mode == 1 ? instance_colors[instance] : constants.color;
    output.uv = input.uv;
    return output;
}

[shader("fragment")]
float4 FragmentMain(VertexOutput input) : SV_Target
{
    // Sampled before the mode is looked at, since WGSL wants textureSample in uniform control flow.
    float4 texel = albedo.Sample(input.uv);
    return constants.mode == 2 ? texel : input.color;
}
