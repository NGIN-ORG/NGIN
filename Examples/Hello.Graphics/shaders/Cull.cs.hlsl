// Inputs are clip-space centers and half extents. One slot per candidate
// guarantees that even the all-visible case fits in the compacted buffer.
StructuredBuffer<float4> instances : register(t0);
RWStructuredBuffer<uint> visible : register(u1);
RWStructuredBuffer<uint> arguments : register(u2);
RWStructuredBuffer<uint> drawCount : register(u3);

[numthreads(64, 1, 1)]
void main(uint id : SV_DispatchThreadID)
{
    // One workgroup lane initializes the non-atomic fields. The upload pass
    // zeros the instance and draw counters before any lane enters this pass.
    if (id == 0)
    {
        arguments[0] = 6;
        arguments[2] = 0;
        arguments[3] = 0;
        arguments[4] = 0;
    }
    float4 box = instances[id];
    if (all(abs(box.xy) <= 1 + box.zw))
    {
        uint slot;
        InterlockedAdd(arguments[1], 1, slot);
        visible[slot] = id;
        if (slot == 0)
            drawCount[0] = 1;
    }
}
