#define WORLD_TILE
#include "Geometry.hlsli"
#include "Surface.hlsli"

struct TileVertex
{
    Vertex v;
    uint material;
};
StructuredBuffer<TileVertex> tileVertices : register(t1);
StructuredBuffer<float4> tileDraws : register(t2);

float3 TilePosition(TileVertex tv,Camera c)
{
    Instance m=(Instance)0;
    m.rowX.x=m.rowY.y=m.rowZ.z=1;
    uint id=tv.material&255;
    m.surface.x=id;
    float3 pos=Place(tv.v,m,c.eyeTime.w*c.params.w);
    if(id==106 || id==107)
    {
        float height=id==106?tv.v.wind:tv.v.u;
        pos.y-=height*smoothstep(18,45,length(pos-tileDraws[0].xyz));
    }
    return pos;
}

Pixel ProjectTile(uint index)
{
    Camera c=view[0];
    TileVertex tv=tileVertices[index];
    Vertex v=tv.v;
    uint model=tv.material&255;
    float3 world=TilePosition(tv,c);
    float3 delta=world-c.eyeTime.xyz;
    float2 xy=float2(dot(c.rightAspect.xyz,delta)/c.rightAspect.w,dot(c.upDebug.xyz,delta));
    Pixel o;
    o.position=float4(xy/c.forwardTan.w,.045,dot(c.forwardTan.xyz,delta));
    if(c.params.y>0 && (model==117 || model==106 || model==107)) o.position=float4(0,0,-1,1);
    o.world=world;
    o.normal=float3(v.nx,v.ny,v.nz);
    o.uv=float2(v.u,v.v);
    o.color=float4(v.r,v.g,v.b,1);
    o.camera=float4(c.eyeTime.xyz,c.upDebug.w);
    bool masked=model==114 || model==102 || model==106;
    o.surface=float4(model,masked?.68:.84,0,masked?.43:.001);
    o.emissionMetal=tileDraws[tv.material>>8];
    o.localWind=float4(v.x,v.y,v.z,v.wind);
    o.climate=ToClimate(c);
    o.viewport=c.resolution.xy*c.resolution.z;
    o.forwardTan=c.forwardTan;
    return o;
}
