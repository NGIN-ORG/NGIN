#include "../shaders/Visibility.hlsli"

StructuredBuffer<uint> evenDepth : register(t0);
StructuredBuffer<uint> oddDepth : register(t1);
RWStructuredBuffer<uint> visible : register(u2);

[numthreads(8, 8, 1)]
void main(uint2 p : SV_DispatchThreadID)
{
    const uint2 size = uint2(evenDepth[4], evenDepth[5]);
    if (any(p >= size)) return;
    const float4 pixel = float4(p, p + 1) / float4(size, size);
    visible[p.y * size.x + p.x] = Occluded(evenDepth, oddDepth, pixel, 0.3) ? 0 : 1;
    if (any(p)) return;
    const float4 whole = float4(0, 0, 1, 1);
    const uint n = size.x * size.y;
    visible[n] = Occluded(evenDepth, oddDepth, whole, 0.4) ? 0 : 1;
    visible[n + 1] = Occluded(evenDepth, oddDepth, whole, 1.0) ? 0 : 1;
    visible[n + 2] = Occluded(evenDepth, oddDepth, whole, 0.499999) ? 0 : 1;
    visible[n + 3] = Occluded(evenDepth, oddDepth, whole, 0.7) ? 0 : 1;
    visible[n + 4] = Occluded(evenDepth, oddDepth, float4(-0.2, 0, 1, 1), 0.2) ? 0 : 1;
    visible[n + 5] = Occluded(evenDepth, oddDepth, float4(0, 0, 0.45, 0.45), 0.2) ? 0 : 1;
}
