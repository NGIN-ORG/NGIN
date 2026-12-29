#include "SurfaceCache.hlsli"

float4 main(uint id : SV_VertexID,out nointerpolation float4 info : TEXCOORD0,
            out nointerpolation float3 ambient : TEXCOORD1, out float3 ray : TEXCOORD2,
            out nointerpolation float3 dx : TEXCOORD3, out nointerpolation float3 dy : TEXCOORD4,
            nointerpolation out uint shift : TEXCOORD5,
            nointerpolation out float4 sun : TEXCOORD6,
            nointerpolation out float3 power : TEXCOORD7) : SV_Position
{
    skyView=settings[0].camera;
    sun=float4(dot(Sun,skyView.rightAspect.xyz),dot(Sun,skyView.upDebug.xyz),
               dot(Sun,skyView.forwardTan.xyz),skyView.effects.w);
    power=SunlightColor();
    shift=GridShift();
    info=float4(Extent(),settings[0].strengths.z,skyView.forwardTan.w);
    ambient=AmbientSky();
    float2 pos=float2(id==1 ? 3 : -1,id==2 ? 3 : -1);
    float3 right=skyView.rightAspect.xyz*skyView.rightAspect.w*info.w;
    float3 up=skyView.upDebug.xyz*info.w;
    ray=skyView.forwardTan.xyz+pos.x*right+pos.y*up;
    dx=2*right/info.x;
    dy=-2*up/info.y;
    return float4(pos,0,1);
}
