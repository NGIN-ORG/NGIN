RWStructuredBuffer<uint2> hits : register(u1);

[numthreads(3, 1, 1)]
void main(uint i : SV_DispatchThreadID)
{
    hits[i] = uint2(0xffffffff, 0xffffffff);
}
