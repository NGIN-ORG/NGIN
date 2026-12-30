#include "Frame.hlsli"
StructuredBuffer<Camera> view : register(t0);
StructuredBuffer<Vertex> geometry : register(t1);

float3 Place(Vertex v, Camera c)
{
    float3 p=v.positionMotion.xyz;
    uint id=(uint)v.positionMotion.w;
    if(id==1) p.x-=2.08*c.upDoor.w;
    if(id==2)
    {
        float swing=saturate((c.pendantPos.y+2.38-p.y)/2.28);
        p+=swing*(c.lampExposure.xyz-c.pendantPos.xyz);
    }
    if(id>2) p.y+=.043*sin(1.48*c.eyeTime.w+id*1.63);
    return p;
}

Surface Project(uint id, float level, bool reflected=true)
{
    Camera c=view[0];
    Vertex v=geometry[id];
    Surface o;
    float3 p=Place(v,c);
    o.world=p;
    o.local=v.positionMotion.xyz;
    o.tint=v.color.rgb;
    o.n=v.normalMaterial.xyz;
    o.material=v.normalMaterial.w;
    o.eyeTime=c.eyeTime;
    o.lampDoor=float4(c.lampExposure.xyz,c.upDoor.w);
    o.pixelWeather=c.pixelWeather;
    o.pendantColor=c.pendantColor;
    o.leftPos=c.leftPos;
    o.leftColor=c.leftColor;
    o.rightPos=c.rightPos;
    o.rightColor=c.rightColor;
    o.pendant=float3(c.pendantPos.w,c.rig.x,c.rig.w);
    o.workshopBench=c.workshopBench;
    o.level=reflected ? level : -1e30;
    if(reflected)
    {
        p.y=2*level-p.y;
        o.eyeTime.y=2*level-o.eyeTime.y;
    }
    float3 delta=p-c.eyeTime.xyz;
    o.position=float4(float2(dot(c.rightAspect.xyz,delta)/c.rightAspect.w,dot(c.upDoor.xyz,delta))/c.forwardTan.w,
                      .04,dot(delta,c.forwardTan.xyz));
    return o;
}
