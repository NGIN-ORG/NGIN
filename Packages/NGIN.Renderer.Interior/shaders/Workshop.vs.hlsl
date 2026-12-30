#include "Frame.hlsli"
StructuredBuffer<Camera> view : register(t0);
struct Vertex { float4 a,b,tags; };
StructuredBuffer<Vertex> vertices : register(t1);
Surface main(uint index : SV_VertexID)
{
    Vertex v=vertices[index];
    Camera c=view[0];
#ifdef REFLECT_WINDOW
    c.eyeTime.x=2*c.scene.x-c.eyeTime.x;
    c.rightAspect.x=-c.rightAspect.x;
    c.upDoor.x=-c.upDoor.x;
    c.forwardTan.x=-c.forwardTan.x;
#endif
    Surface o;
    o.pos=v.a.xyz+(v.tags.w<0?c.options.xyz:float3(0,c.upDoor.w*v.tags.w,0));
    if(v.tags.w>0)
    {
        // Leave the headbox fixed and roll the slats into its underside.
        o.pos.y=v.tags.w==2?v.a.y:min(2.125,o.pos.y);
    }
    float3 d=o.pos-c.eyeTime.xyz;
    o.screen=float4(dot(d,c.rightAspect.xyz)/(c.forwardTan.w*c.rightAspect.w),
                    dot(d,c.upDoor.xyz)/c.forwardTan.w,.035,dot(d,c.forwardTan.xyz));
    o.inverseViewport=c.target.xy;
    o.normal=float3(v.a.w,v.b.xy);
    o.uv=v.b.zw;
    o.eye=float4(c.eyeTime.xyz,c.upDoor.w);
    o.reflections=c.features.w;
    o.smoothProbes=c.features.y==0?2:uint(c.quality.w);
    o.partition=c.partition;
    o.mirrorX=c.scene.x;
    o.patchMotion=v.tags.w<0?float4(c.options.xyz,1):0;
    o.light=float4(c.bulb[uint(v.tags.y)].rgb*v.tags.z,v.tags.w>0?3:(c.quality.y?4:v.tags.x));
    return o;
}
