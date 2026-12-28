#include "Frame.hlsli"
StructuredBuffer<Camera> view : register(t0);
float4 main(uint id: SV_VertexID,out float4 direction : TEXCOORD0): SV_Position
{
    Camera c=view[0];
    float2 xy=float2(id==1?3:-1,id==2?3:-1);
    direction=float4(c.forwardTan.xyz+c.forwardTan.w*(xy.x*c.rightAspect.w*c.rightAspect.xyz+xy.y*c.upDoor.xyz), c.eyeTime.w);
    return float4(xy,0,1);
}
