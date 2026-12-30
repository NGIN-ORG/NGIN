// Both estimates are irradiance / pi. Keep their histories independent.
// A failed visibility query must not dim a well-supported surface, and a
// dark, well-supported probe is distinct from a missing probe.
float3 HybridLight(ProbeSample probe,float3 patch,float confidence,float detail,
                   out float limited,out float share,bool fixedWeight)
{
    const float3 luma=float3(.2126,.7152,.0722);
    float surfaceY=dot(patch,luma);
    float probeY=dot(probe.light,luma);
    float ceiling=1.28*surfaceY+.003;
    float scale=min(1,ceiling/max(.0001,probeY));
    limited=1-scale;
    float patchSupport=fixedWeight?1:smoothstep(0,.5,confidence);
    // When the two estimators disagree, prefer a supported surface over
    // interpolation across a wall. Restrict changes of hue as well as energy.
    float difference=dot(abs(probe.light-patch),luma)/(.012+max(surfaceY,probeY));
    float agree=1-smoothstep(.12,.55,difference);
    float reliability=probe.validity*lerp(1,agree,patchSupport);
    float guard=saturate(detail*4);
    share=lerp(1,reliability,guard)*(1-detail*patchSupport);
    return lerp(patch,probe.light*lerp(1,scale,guard),share);
}

float3 HybridDebug(ProbeSample probe,float3 patch,float3 mixed,uint view,
                   float limited,float share,float age)
{
    if(view==1) return probe.light;
    if(view==2) return patch;
    if(view==3) return probe.support.xxx;
    if(view==4) return probe.strongest.xxx;
    if(view==5) return probe.rejected.xxx;
    if(view==6) return probe.backfaces.xxx;
    if(view==7) return probe.validity.xxx;
    if(view==8) return saturate(age/96).xxx;
    if(view==9) return limited.xxx;
    if(view==11) return float3(1-share,share,0);
    return mixed;
}
