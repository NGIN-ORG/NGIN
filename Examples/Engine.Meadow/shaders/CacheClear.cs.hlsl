RWStructuredBuffer<uint> owners : register(u0);

[numthreads(64,1,1)]
void main(uint id : SV_DispatchThreadID)
{
    owners[id*2]=0;
    owners[id*2+1]=0xffffffffu;
}
