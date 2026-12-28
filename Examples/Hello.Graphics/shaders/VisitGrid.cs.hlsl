RWStructuredBuffer<uint> visits : register(u0);

[numthreads(1, 1, 1)]
void main(uint3 group : SV_GroupID)
{
    if (any(group >= uint3(2, 3, 4))) return;
    uint cell = group.x + 2 * group.y + 6 * group.z;
    visits[cell] += cell + 1;
}
