RWStructuredBuffer<uint> owners : register(u0);

[numthreads(64,1,1)]
void main(uint id : SV_DispatchThreadID)
{
    owners[id]=0xffffffffu;
}
