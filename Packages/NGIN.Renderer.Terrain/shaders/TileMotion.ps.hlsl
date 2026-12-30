#define WORLD_TILE
#define main SurfaceColor
#include "Meadow.ps.hlsl"
#undef main

struct Result
{
    float4 color : SV_Target0;
    float4 motion : SV_Target1;
};

#ifdef GI_RECEIVER
Result GroundColor(Pixel p)
#else
Result main(Pixel p)
#endif
{
    Result o;
    o.color=SurfaceColor(p);
    float z=p.previous.z;
    float2 before=.5+float2(.5,-.5)*p.previous.xy/max(.01,z);
    float2 velocity=before-p.position.xy/p.viewport;
    float coverage=p.emissionMetal.y-p.emissionMetal.x;
    float history=p.surface.x==117?0:.45+.55*coverage;
    // A unit tag above the normal history range marks alpha-tested
    // foliage. Preserve the underlying tile fade weight.
    if(p.surface.x==102 || p.surface.x==114 || p.surface.x==118) history+=1;
    o.motion=z>0?float4(clamp(velocity,-2,2),z,history):0;
    return o;
}
