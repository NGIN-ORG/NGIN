RWStructuredBuffer<uint> owners : register(u0);
RWStructuredBuffer<uint> winners : register(u1);

[numthreads(64,1,1)]
void main(uint id : SV_DispatchThreadID)
{
    owners[id*2]=0;
    owners[id*2+1]=0xffffffffu;
    if((id&1)==0) winners[id/2]=0xffffffffu;
}
