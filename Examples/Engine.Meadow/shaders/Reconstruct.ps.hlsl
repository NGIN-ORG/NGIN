Texture2D<float4> radiance : register(t0);
Texture2D<float> depth : register(t1);
Texture2D<float4> vectors : register(t2);
Texture2D<float4> previous : register(t3);
SamplerState linearClamp : register(s4);

float4 main(float4 at : SV_Position) : SV_Target0
{
    uint w,h;
    radiance.GetDimensions(w,h);
    int2 pixel=int2(at.xy);
    float4 motion=vectors.Load(int3(pixel,0));
    float3 center=radiance.Load(int3(pixel,0)).rgb;
    float z=.045/max(depth.Load(int3(pixel,0)),.000001);
    float2 uv=at.xy/float2(w,h)+motion.xy;
    // The alpha channel holds the depth of the surface at this tap on
    // the previous frame. Rejected samples start a fresh accumulation.
    if(motion.w<=0 || any(uv<=0) || any(uv>=1))
        return float4(center,z);
    float4 last=previous.SampleLevel(linearClamp,uv,0);
    float confidence=1-smoothstep(.008,.045,abs(last.w-motion.z)/max(.4,motion.z));
    float speed=length(motion.xy*float2(w,h));
    // At a stationary silhouette, jitter alternates which of two surfaces
    // covers the pixel. Reuse its resolved coverage only if the previous
    // depth is still represented locally. Motion and cuts keep strict tests.
    float edge=0;
    float3 lo=center, hi=center,mean=0;
    [unroll] for(int y=-1;y<=1;++y)
    [unroll] for(int x=-1;x<=1;++x)
    {
        int2 ix=clamp(pixel+int2(x,y),0,int2(w,h)-1);
        float3 c=radiance.Load(int3(ix,0)).rgb;
        if(confidence<1 && speed<.35)
        {
            float neighbor=.045/max(depth.Load(int3(ix,0)),.000001);
            edge=max(edge,1-smoothstep(.01,.04,abs(last.w-neighbor)/max(.4,neighbor)));
        }
        lo=min(lo,c);
        hi=max(hi,c);
        mean+=c/9;
    }
    float3 extent=max(.004,.48*(hi-lo));
    float3 safe=clamp(last.rgb,max(lo,mean-extent),min(hi,mean+extent));
    edge*=1-smoothstep(.05,.35,speed);
    safe=lerp(safe,clamp(last.rgb,lo,hi),edge);
    confidence=max(confidence,.96*edge);
    float weight=lerp(.9,.37,smoothstep(.35,28,speed))*confidence*motion.w;
    return float4(lerp(center,safe,weight),z);
}
