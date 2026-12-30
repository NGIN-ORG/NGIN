#include "Birth.hlsli"
RWStructuredBuffer<uint> ranks : register(u2);
RWStructuredBuffer<uint> counts : register(u3);
groupshared uint scan[256];

[numthreads(256,1,1)]
void main(uint id:SV_DispatchThreadID, uint local:SV_GroupIndex,uint group:SV_GroupID)
{
    uint4 info=dispatchInfo[0];
    uint alive=0;
    if(id<info.y)
    {
        Birth b=source[id];
        uint age=info.x-uint(b.originTick.w);
        alive=uint(age<uint(b.velocityLife.w));
    }
    scan[local]=alive;
    GroupMemoryBarrierWithGroupSync();
    [unroll]for(uint stride=1;stride<256;stride*=2)
    {
        uint addend=local>=stride?scan[local-stride]:0;
        GroupMemoryBarrierWithGroupSync();
        scan[local]+=addend;
        GroupMemoryBarrierWithGroupSync();
    }
    if(id<info.y)ranks[id]=alive?scan[local]:0;
    if(local==255)counts[group]=scan[255];
}
