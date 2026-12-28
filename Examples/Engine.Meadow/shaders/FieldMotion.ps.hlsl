#define main FieldColor
#include "Field.ps.hlsl"
#undef main
struct FieldResult
{
    float4 color : SV_Target0;
    float4 motion : SV_Target1;
};

#ifdef GI_RECEIVER
FieldResult GrassColor(GrassPixel p)
#else
FieldResult main(GrassPixel p)
#endif
{
    FieldResult o;
    o.color=FieldColor(p);
    float z=p.previous.z;
    float2 before=.5+float2(.5,-.5)*p.previous.xy/max(.01,z);
    float2 velocity=before-p.position.xy/p.viewport;
    float weight=.4+.53*(p.mask.y-p.mask.x);
    o.motion=z>0?float4(clamp(velocity,-2,2),z,weight):0;
    return o;
}
