// The final word is the previous exposure, owned by PostAdapt.
RWStructuredBuffer<uint> bins : register(u0);

[numthreads(128,1,1)]
void main(uint index : SV_GroupIndex)
{
    bins[index] = 0;
}
