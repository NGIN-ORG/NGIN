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

float3 TilePosition(TileVertex tv,Camera c,float3 eye)
{
    Instance m=(Instance)0;
    m.rowX.x=m.rowY.y=m.rowZ.z=1;
    uint id=tv.material&255;
    m.surface.x=id;
    float3 pos=Place(tv.v,m,c.eyeTime.w*c.params.w);
    if(id==107)
    {
        float height=tv.v.u;
        float distance=length(pos-eye);
        pos.y-=height*smoothstep(38,88,distance)+.45*smoothstep(64,88,distance);
    }
    return pos;
}

Pixel ProjectTile(uint index)
{
    Camera c=view[0];
    TileVertex tv=tileVertices[index];
    Vertex v=tv.v;
    uint model=tv.material&255;
    float3 world=TilePosition(tv,c,tileDraws[0].xyz);
    float3 delta=world-c.eyeTime.xyz;
    float2 xy=float2(dot(c.rightAspect.xyz,delta)/c.rightAspect.w,dot(c.upDebug.xyz,delta));
    Pixel o;
    o.position=float4(xy/c.forwardTan.w,.045,dot(c.forwardTan.xyz,delta));
    if(c.params.y>0 && (model==117 || model==107)) o.position=float4(0,0,-1,1);
    // Interpolate close leaves near zero so adjacent pixels retain the
    // sub-millimetre differences needed to recover the shadow slope.
    o.world=CrownModel(model) ? delta : world;
    o.normal=float3(v.nx,v.ny,v.nz);
    o.uv=float2(v.u,v.v);
    o.color=float4(v.r,v.g,v.b,1);
    o.camera=float4(c.eyeTime.xyz,c.upDebug.w);
    bool masked=model==114 || model==102 || model==118 || model==120;
    o.surface=float4(model,masked?.68:.84,tileDraws[0].w,masked?.43:.001);
    o.emissionMetal=tileDraws[6+(tv.material>>8)];
    o.localWind=float4(v.x,v.y,v.z,v.wind);
    o.climate=ToClimate(c);
    o.viewport=c.resolution.xy*c.resolution.z;
    o.forwardTan=c.forwardTan;
    o.previous=0;
    if(c.params.y<=0)
    {
        float4 pattern=tileDraws[5];
        o.position.xy+=pattern.xy*o.position.w;
        Camera prior=c;
        prior.eyeTime=tileDraws[1];
        prior.forwardTan=tileDraws[2];
        prior.rightAspect=tileDraws[3];
        prior.upDebug=tileDraws[4];
        if(prior.forwardTan.w>0)
        {
            float3 old=TilePosition(tv,prior,prior.eyeTime.xyz)-prior.eyeTime.xyz;
            float z=dot(old,prior.forwardTan.xyz);
            float2 projected=float2(dot(old,prior.rightAspect.xyz)/prior.rightAspect.w,dot(old,prior.upDebug.xyz));
            // Reproject to the resolved pixel grid. Subtracting the current
            // screen position in TileMotion must cancel sampling jitter.
            o.previous=float3(projected/prior.forwardTan.w+pattern.xy*z,z);
        }
    }
    return o;
}
