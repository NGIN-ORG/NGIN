StructuredBuffer<uint> inputs : register(t0);
RWStructuredBuffer<uint> outputs : register(u1);

[numthreads(1, 1, 1)]
void main(uint id : SV_DispatchThreadID)
{
    outputs[id] = inputs[id] + 1;
}
