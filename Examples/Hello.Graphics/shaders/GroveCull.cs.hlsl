StructuredBuffer<float4> instances : register(t0);
RWStructuredBuffer<uint> visible : register(u1);
RWStructuredBuffer<uint> indexed : register(u2);
RWStructuredBuffer<uint> meshGrid : register(u3);
RWStructuredBuffer<uint> taskGrid : register(u4);
RWStructuredBuffer<uint> drawCount : register(u5);

[numthreads(64, 1, 1)]
void main(uint tree : SV_DispatchThreadID)
{
    const float4 bounds = instances[tree];
    if (any(abs(bounds.xy) > 1 + bounds.zw)) return;
    uint slot;
    InterlockedAdd(visible[0], 1, slot);
    visible[slot + 1] = tree;
    InterlockedAdd(indexed[1], 1);
    InterlockedAdd(meshGrid[0], 1);
    if ((slot & 31) == 0) InterlockedAdd(taskGrid[0], 1);
    if (slot == 0) drawCount[0] = 1;
}
