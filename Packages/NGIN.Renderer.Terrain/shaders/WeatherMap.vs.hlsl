#include "Daylight.hlsli"
StructuredBuffer<Camera> view : register(t0);
struct Output
{
    float4 position : SV_Position;
    float2 uv : TEXCOORD0;
    Climate climate;
};
Output main(uint id : SV_VertexID)
{
    float2 xy=float2(id==1 ? 3 : -1,id==2 ? 3 : -1);
    Output o;
    o.position=float4(xy,0,1);
    o.uv=xy * float2(0.5,-0.5) + 0.5;
    o.climate=ToClimate(view[0]);
    return o;
}
