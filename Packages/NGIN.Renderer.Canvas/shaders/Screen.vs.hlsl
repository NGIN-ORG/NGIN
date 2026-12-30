#include "Frame.hlsli"
StructuredBuffer<float4> view : register(t0);
Screen main(uint id : SV_VertexID)
{
    Screen o;
    o.position = float4(id == 1 ? 3 : -1, id == 2 ? 3 : -1, 0, 1);
    o.camera = view[0];
    o.output = view[1];
    [unroll] for (int i = 0; i < 4; ++i) o.lights[i] = view[i+2];
    o.mapping = view[6];
    o.surface = view[7];
    return o;
}
