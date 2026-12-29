#define NGIN_PROBE_VISIBLE(p,q,state) ClearPath(p,q,state)
#include "../../../Packages/NGIN.Renderer.Lighting/shaders/ProbeLookup.hlsli"
#undef NGIN_PROBE_VISIBLE

float3 Bounce(float3 p,float3 n,float door,bool lab,bool smoothProbes)
{
    float3 origin=FieldOrigin(lab), spacing=FieldStep(lab);
    if(any(p<origin-.4) || any(p>origin+Last*spacing+.4)) return 0;
    return ProbeIrradiance(field,p,n,origin,spacing,Last,0,smoothProbes,door);
}
