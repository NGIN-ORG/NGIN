StructuredBuffer<uint4> dispatchInfo : register(t0);
StructuredBuffer<uint> counts : register(t1);
RWStructuredBuffer<uint> offsets : register(u2);
RWStructuredBuffer<uint> args : register(u3);
RWStructuredBuffer<uint> draws : register(u4);
// One workgroup handles up to 4096 block totals in contiguous chunks.
groupshared uint scan[256];
[numthreads(256,1,1)]
void main(uint i:SV_GroupIndex)
{
    uint4 info=dispatchInfo[0];
    uint block=(info.w+255)/256,start=i*block,end=min(start+block,info.w);
    uint sum=0;
    for(uint j=start;j<end;++j)sum+=counts[j];
    scan[i]=sum;
    GroupMemoryBarrierWithGroupSync();
    [unroll]for(uint step=1;step<256;step*=2)
    {
        uint delta=i>=step?scan[i-step]:0;
        GroupMemoryBarrierWithGroupSync();
        scan[i]+=delta;
        GroupMemoryBarrierWithGroupSync();
    }
    uint base=scan[i]-sum;
    for(uint k=start;k<end;++k)
    {
        offsets[k]=base;
        base+=counts[k];
    }
    if(i==255)
    {
        uint total=scan[i];
        args[0]=24;args[1]=min(total,info.z);args[2]=0;args[3]=0;args[4]=0;
        draws[0]=uint(total>0);draws[1]=total;draws[2]=total-min(total,info.z);
    }
}
