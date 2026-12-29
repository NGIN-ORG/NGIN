// One group per diffuse probe. No screen history, sample jitter or
// dependence on the camera. Six lobes carry irradiance/pi and distance moments.
groupshared float4 energy[64];
groupshared float3 moments[64];
// Each caller supplies TraceProbe(p,d,sampleIndex,distance,inside) and
// an RGBA32F atlas named cache. All 64 lanes must enter together.
void IntegrateProbe(uint2 group,uint lane,float3 p,uint count)
{
    float4 flux[6];
    float2 dist[6];
    float backfaces=0;
    [unroll] for(int k=0;k<6;k++){flux[k]=0;dist[k]=0;}
    [loop] for(uint i=lane;i<count;i+=64)
    {
        float z=1-2*(i+.5)/count;
        float a=2.39996323*i;
        float3 dir=float3(float2(cos(a),sin(a))*sqrt(saturate(1-z*z)),z);
        float distance,inside;
        float3 L=TraceProbe(p,dir,i,distance,inside);
        backfaces+=inside;
        [unroll] for(int j=0;j<6;j++)
        {
            float w=saturate(dir[j/2]*((j&1)?-1:1));
            flux[j]+=float4(min(L,4),1)*w;
            dist[j]+=float2(distance,distance*distance)*w;
        }
    }
    [loop] for(int face=0;face<6;face++)
    {
        energy[lane]=flux[face];
        moments[lane]=float3(dist[face],backfaces);
        GroupMemoryBarrierWithGroupSync();
        [unroll] for(int stride=32;stride>0;stride>>=1)
        {
            if(lane<stride)
            {
                energy[lane]+=energy[lane+stride];
                moments[lane]+=moments[lane+stride];
            }
            GroupMemoryBarrierWithGroupSync();
        }
        if(lane==0)
        {
            float norm=rcp(max(.0001,energy[0].w));
            uint2 uv=uint2(group.x,group.y*12+face*2);
            cache[uv]=float4(energy[0].rgb*norm,1);
            float confidence=1-smoothstep(.57,.84,moments[0].z/max(1,count));
            float mean=moments[0].x*norm;
            // Compute variance once per refresh, shared by every receiver.
            float variance=max(.001,moments[0].y*norm-mean*mean);
            cache[uv+uint2(0,1)]=float4(variance,confidence,mean,moments[0].z/max(1,count));
        }
        GroupMemoryBarrierWithGroupSync();
    }
}
