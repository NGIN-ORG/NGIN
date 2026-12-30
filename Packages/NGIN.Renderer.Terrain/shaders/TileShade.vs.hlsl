#include "TileVertex.hlsli"
struct Caster
{
    float4 position : SV_Position;
    float2 uv : TEXCOORD0;
    nointerpolation float3 mask : TEXCOORD1;
};

Caster main(uint index : SV_VertexID)
{
    Camera c=view[0];
    TileVertex tv=tileVertices[index];
    Caster o;
    o.position=float4(SunProjection(TilePosition(tv,c,tileDraws[0].xyz),c.sun.xyz,c.shadow,c.resolution.w,c.cascades.y),1);
    o.uv=float2(tv.v.u,tv.v.v);
    o.mask=float3(tileDraws[6+(tv.material>>8)].xy,tv.material&255);
    if ((tv.material&255)==117) o.position=float4(0,0,-1,1);
    return o;
}
