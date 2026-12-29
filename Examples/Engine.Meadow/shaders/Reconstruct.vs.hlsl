#include "Daylight.hlsli"
StructuredBuffer<Camera> view : register(t5);
StructuredBuffer<float4> draws : register(t6);

float4 main(uint id : SV_VertexID,out float3 previousSky : TEXCOORD0,
            nointerpolation out float2 controls : TEXCOORD1) : SV_Position
{
    float2 xy=float2(id==1 ? 3 : -1,id==2 ? 3 : -1);
    Camera c=view[0];
    controls=draws[5].zw;
    float3 ray=c.forwardTan.xyz+c.forwardTan.w*(xy.x*c.rightAspect.w*c.rightAspect.xyz+xy.y*c.upDebug.xyz);
    float4 forward=draws[2],right=draws[3],up=draws[4];
    // At infinity only orientation affects reprojection. An invalid previous
    // camera (including cuts) leaves the vector at zero.
    previousSky=0;
    if(forward.w>0)
        previousSky=float3(dot(ray,right.xyz)/right.w,dot(ray,up.xyz),dot(ray,forward.xyz)*forward.w);
    return float4(xy,0,1);
}
