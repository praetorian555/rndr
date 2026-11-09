// What web_canvas_test dispatches: each thread writes input * multiplier + its index, which the CPU works out too.

struct ComputeConstants
{
    uint multiplier;
};

ConstantBuffer<ComputeConstants> constants;
StructuredBuffer<uint> input;
RWStructuredBuffer<uint> output;

[shader("compute")]
[numthreads(64, 1, 1)]
void ComputeMain(uint3 id : SV_DispatchThreadID)
{
    output[id.x] = input[id.x] * constants.multiplier + id.x;
}
