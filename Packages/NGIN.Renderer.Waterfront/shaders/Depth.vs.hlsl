#include "Place.hlsli"
float4 main(uint id: SV_VertexID):SV_Position
{
    Camera c=view[0];
    float3 world=Place(geometry[id],c);
    return LampView(world,c.lampExposure.xyz);
}
