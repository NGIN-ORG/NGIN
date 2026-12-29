// Convolve the linear tent with a short box. Only the neighbourhood
// of a knot needs a third sample. The weight and its derivative agree
// at both ends of each quadratic shoulder.
static const float Shoulder=.19;
float3 ProbeWeights(float3 t)
{
    float3 d=abs(t);
    float3 edge=max(0,1+Shoulder-d);
    float3 center=max(0,Shoulder-d);
    return lerp(1-d,edge*edge/(4*Shoulder),step(1-Shoulder,d))-center*center/(2*Shoulder);
}

// Report support separately so a black measurement and no measurement
// have distinct meanings. Preserve the legacy result for other callers.
struct ProbeSample
{
    float3 weighted;
    float3 light;
    float support, strongest, rejected, backfaces, validity;
    float3 audit;
};

// Six signed lobes per probe. Each lobe occupies two successive rows
// (irradiance, then variance, confidence and mean distance). Adjacent
// volumes can share an atlas by using a horizontal column offset.
ProbeSample SampleIrradiance(Texture2D<float4> field,float3 p,float3 n,float3 geometric,float3 origin,float3 spacing,
                       int3 last,int firstColumn,bool smoothProbes,float pathState)
{
    float3 g=clamp((p+.17*spacing*geometric-origin)/spacing,0,last);
    ProbeSample result=(ProbeSample)0;
    float candidate=0,accepted=0;
    // A clipped support on a boundary plane is renormalized by the weight sum.
    float radius=smoothProbes?Shoulder:0;
    int3 base=max(0,int3(floor(g-radius)));
    int3 end=min(last,int3(ceil(g+radius)));
    int3 face=int3(0,2,4)+int3(n.x<0,n.y<0,n.z<0);
    float3 total=0;
    float sum=0;
    [loop] for(int z=base.z;z<=end.z;++z)
    [loop] for(int y=base.y;y<=end.y;++y)
    [loop] for(int x=base.x;x<=end.x;++x)
    {
        int3 k=int3(x,y,z);
        float3 t=smoothProbes?ProbeWeights(g-k):1-abs(g-k);
        float3 target=origin+spacing*k;
        float3 delta=target-p;
        float w=t.x*t.y*t.z*saturate(.6+dot(delta,geometric)*2);
        if(w<=0) continue;
#ifdef NGIN_PROBE_VISIBLE
        if(!NGIN_PROBE_VISIBLE(p,target,pathState)) continue;
#endif

        // Blend directional visibility continuously. Selecting only the
        // longest axis changes the occlusion abruptly on cell diagonals.
        int2 uv=int2(firstColumn+k.x+k.z*(last.x+1),k.y*12);
        float3 mean,variance,radiance=0;
        float confidence=1;
        [unroll] for(int axis=0;axis<3;axis++)
        {
            int row=4*axis+2*(delta[axis]>0)+1;
            float3 info=field.Load(int3(uv+int2(0,row),0)).xyz;
            mean[axis]=info.z;
            variance[axis]=info.x;
            confidence=info.y;
            radiance+=field.Load(int3(uv+int2(0,face[axis]*2),0)).rgb*n[axis]*n[axis];
        }
        float d2=dot(delta,delta);
        float3 beyond=max(0,sqrt(d2)-mean);
        float3 vis=variance/(variance+beyond*beyond);
        float visibility=d2>.000001?dot(vis,delta*delta)/d2:1;
        candidate+=w;
        accepted+=w*confidence;
        result.rejected+=w*confidence*(1-visibility);
#ifdef NGIN_PROBE_DIAGNOSTICS
        result.backfaces+=w*field.Load(int3(uv+int2(0,1),0)).w;
#endif
#ifdef NGIN_PROBE_SEGMENT
        // Probability mass attributed to a blocked segment, rejected on
        // a clear segment, or correctly attributed to a clear segment.
        float clear=NGIN_PROBE_SEGMENT(p,target,geometric);
        float estimate=confidence*visibility;
        result.audit+=w*float3((1-clear)*estimate,clear*(1-estimate),clear*estimate);
#endif
        w*=confidence*visibility;
        result.strongest=max(result.strongest,w);
        total+=radiance*w;
        sum+=w;
    }
    result.weighted=total;
    result.light=total/max(1e-6,sum);
    result.support=sum;
    result.strongest/=max(1e-6,sum);
    result.rejected/=max(1e-6,accepted);
    result.backfaces/=max(1e-6,candidate);
    result.audit/=max(1e-6,candidate);
    result.validity=smoothstep(.008,.08,sum)*smoothstep(.15,.55,accepted/max(1e-6,candidate));
    return result;
}

float3 ProbeIrradiance(Texture2D<float4> field,float3 p,float3 n,float3 origin,float3 spacing,
                       int3 last,int firstColumn,bool smoothProbes,float pathState)
{
    ProbeSample probe=SampleIrradiance(field,p,n,n,origin,spacing,last,firstColumn,smoothProbes,pathState);
    return probe.weighted/max(.03,probe.support);
}
