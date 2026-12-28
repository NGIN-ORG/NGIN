#include "SurfaceCache.hlsli"

float4 main(uint id : SV_VertexID,out nointerpolation float4 info : TEXCOORD0,
            out nointerpolation float3 ambient : TEXCOORD1) : SV_Position
{
    skyView=settings[0].camera;
    info=float4(Extent(),settings[0].strengths.z,skyView.forwardTan.w);
    ambient=AmbientSky();
    return float4(id==1 ? 3 : -1,id==2 ? 3 : -1,0,1);
}
