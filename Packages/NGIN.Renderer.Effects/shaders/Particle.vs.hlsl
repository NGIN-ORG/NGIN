#include "Particle.hlsli"
StructuredBuffer<View> views : register(t0);
StructuredBuffer<SampleData> samples : register(t1);

Varyings main(uint vertex:SV_VertexID,uint instance:SV_InstanceID)
{
    View v=views[0];
    SampleData s=samples[instance];
    uint shape=uint(s.shape);
    float3 right=v.rightAspect.xyz,up=v.upOrtho.xyz,look=v.forwardTan.xyz;
    float3 center=s.positionSize.xyz;
    float size=s.positionSize.w;
    float2 uv=0;
    float3 world=center;
    float lum=1;
    uint tri=vertex/3;
    if(shape==2)
    {
        // Eight triangles, with consistently oriented normals on each face.
        float a=s.variation*47+s.endAge.w*5.2;
        float3 x=float3(cos(a),0,sin(a)),y=float3(0,1,0),z=cross(x,y);
        float b=s.variation*33+s.endAge.w*8.6;
        float3 l=x*cos(b)+y*sin(b), h=y*cos(b)-x*sin(b);
        float3 u=(tri&1)?l:-l, w=(tri&2)?z:-z, t=(tri&4)?h:-h;
        float3 n=normalize(u+2*w+4*t);
        world+=(vertex%3==0?u:vertex%3==1?w*.5:t*.25)*size*.6;
        lum=.26+1.15*saturate(dot(n,v.sun.xyz))*v.sun.w+pow(saturate(dot(n,normalize(v.sun.xyz-look))),18);
    }
    else
    {
        uint corner=vertex%6;
        uv=float2(corner==1||corner==4||corner==5,corner==2||corner==3||corner==5);
        if(shape==1||shape==3)
        {
            float3 tail=s.endAge.xyz;
            float3 d=center-tail;
            float3 side=cross(d,look);
            side=dot(side,side)<1e-10?right:normalize(side);
            float3 along=dot(d,d)<1e-10?up:normalize(d);
            float len=length(d);
            float t=shape==3?(vertex/6+uv.x)*.25:uv.x;
            float extra=shape==3?0:size*.48;
            world=lerp(tail-along*extra,center+along*extra,t);
            world+=side*((uv.y-.5)*size*(shape==3?lerp(.72,1,t):1));
            if(shape==3)world.y+=t*(1-t)*s.bend*len;
            uv.x=t;
        }
        else world+=((uv.x-.5)*right+(uv.y-.5)*up)*size;
        if(shape!=3&&vertex>=6)world=center;
    }
    float3 delta=world-v.eyeTime.xyz;
    float depth=dot(delta,look);
    float2 xy=float2(dot(delta,right)/v.rightAspect.w,dot(delta,up));
    float4 clip=v.upOrtho.w>0?float4(xy/v.upOrtho.w,.5,1):float4(xy/v.forwardTan.w,.02,depth);
    Varyings o;
    o.clip=clip;o.world=world;o.uvDepth=float3(uv,depth);
    o.rgba=float4(s.colorOpacity.rgb*lum,s.colorOpacity.w);
    o.info=float4(s.shape,size,s.light,v.eyeTime.w);
    o.viewPos=v.eyeTime.xyz;o.pane=v.pane;o.screen=v.size;
    o.linearDepth=v.depth.xy;
    o.variationAge=float2(s.variation,s.endAge.w);
    return o;
}
