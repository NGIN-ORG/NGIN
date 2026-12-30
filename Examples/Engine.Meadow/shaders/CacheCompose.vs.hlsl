#include "SurfaceCache.hlsli"

float4 main(uint id : SV_VertexID,out nointerpolation float4 info : TEXCOORD0,
            out nointerpolation float3 ambient : TEXCOORD1, out float3 ray : TEXCOORD2,
            out nointerpolation float3 dx : TEXCOORD3, out nointerpolation float3 dy : TEXCOORD4,
            nointerpolation out uint shift : TEXCOORD5,
            nointerpolation out float4 sun : TEXCOORD6,
            nointerpolation out float4 power : TEXCOORD7,
            out nointerpolation float3 origin : TEXCOORD8,
#ifdef PROBE_FIELD
            out nointerpolation float4 roomOrigin : TEXCOORD9,
            out nointerpolation float4 roomStep : TEXCOORD10,
            out nointerpolation float4 outerOrigin : TEXCOORD11,
            out nointerpolation float4 probeCounts : TEXCOORD12,
            out nointerpolation float leafTransmission : TEXCOORD13) : SV_Position
#else
            out nointerpolation float4 displacement : TEXCOORD9,
            out nointerpolation float4 oldF : TEXCOORD10,
            out nointerpolation float4 oldR : TEXCOORD11,
            out nointerpolation float3 oldU : TEXCOORD12
#ifdef HYBRID_GI
            ,out nointerpolation float4 roomOrigin : TEXCOORD13,
            out nointerpolation float4 roomStep : TEXCOORD14,
            out nointerpolation float4 probeCounts : TEXCOORD15
#endif
            ) : SV_Position
#endif
{
    skyView=settings[0].camera;
    uint features=uint(skyView.effects.w);
    sun=float4(dot(Sun,skyView.rightAspect.xyz),dot(Sun,skyView.upDebug.xyz),
               dot(Sun,skyView.forwardTan.xyz),float(features&1u));
    power=float4(SunlightColor(),float((features>>1)&1u));
    shift=GridShift();
    info=float4(Extent(),settings[0].strengths.z,skyView.forwardTan.w);
    ambient=AmbientSky();
    origin=skyView.eyeTime.xyz;
#ifdef PROBE_FIELD
    roomOrigin=settings[0].roomOrigin;
    roomStep=settings[0].roomStep;
    outerOrigin=settings[0].outerOrigin;
    probeCounts=settings[0].probeCounts;
    leafTransmission=settings[0].cascade[7].w;
    // Use the same jitter correction as ReadSurface for terrain receivers.
    roomOrigin.w=settings[0].jitter.x;
    roomStep.w=settings[0].jitter.y;
#else
#ifdef HYBRID_GI
    roomOrigin=settings[0].roomOrigin;
    roomStep=settings[0].roomStep;
    probeCounts=settings[0].probeCounts;
    // Hybrid samples the building only. Keep the terrain marker for pure probes.
    probeCounts.w=settings[0].cascade[7].y;
    roomStep.w=settings[0].cascade[7].z;
#endif
    displacement=settings[0].displacement;
    oldF=settings[0].oldForward;
    oldR=settings[0].oldRight;
    oldU=settings[0].oldUp.xyz;
#endif
    float2 pos=float2(id==1 ? 3 : -1,id==2 ? 3 : -1);
    float3 right=skyView.rightAspect.xyz*skyView.rightAspect.w*info.w;
    float3 up=skyView.upDebug.xyz*info.w;
    ray=skyView.forwardTan.xyz+pos.x*right+pos.y*up;
    dx=2*right/info.x;
    dy=-2*up/info.y;
    return float4(pos,0,1);
}
