#include "Partition.hlsli"
#include "../../../Packages/NGIN.Renderer.Lighting/shaders/Lighting.hlsli"

// Integrate one finite light in ray distance. With u=atan((t-foot)/width),
// dt/(distance^2+radius^2) becomes du/width. The bins stay attached to
// the light when the back wall changes. Only the last bin is shortened.
float3 ScatterLight(uint index,float3 eye,float3 d,float end)
{
    uint offset=256+4*index;
    float4 pos=NgLightRow(offset);
    float3 delta=pos.xyz-eye;
    float foot=dot(delta,d);
    float3 across=delta-foot*d;
    float miss2=dot(across,across);
    float range2=pos.w*pos.w;
    if(miss2>=range2) return 0;
    float reach=sqrt(range2-miss2);
    float first=max(0,foot-reach);
    float last=min(end,foot+reach);
    if(last<=first) return 0;

    float4 source=NgLightRow(offset+1);
    float4 axis=NgLightRow(offset+2);
    float4 options=NgLightRow(offset+3);
    float width=sqrt(max(.0001,miss2+source.w*source.w));
    float arc=atan(reach/width);
    float lo=atan((first-foot)/width);
    float hi=atan((last-foot)/width);
    const int count=24;
    float du=2*arc/count;
    float integral=0;
    [loop] for(int i=0;i<count;i++)
    {
        float a=max(lo,i*du-arc), b=min(hi,(i+1)*du-arc);
        if(b<=a) continue;
        float t=foot+width*tan((a+b)*.5);
        float3 p=eye+t*d;
        if(!ClearPath(p,pos.xyz,opening)) continue;
        float3 v=pos.xyz-p;
        float r2=dot(v,v);
        float3 l=v*rsqrt(max(1e-10,r2));
        float cone=axis.w<-.5?1:smoothstep(axis.w,options.x,-dot(axis.xyz,l));
        if(cone<=0) continue;
        float visibility=NgShadow(-v,0,l,uint(options.y),uint(options.z),options.w,true);
        const float g=.22;
        float phase=rsqrt(max(1e-5,1+g*g-2*g*dot(l,d)));
        float fade=1-(r2/range2)*(r2/range2);
        integral+=(b-a)*visibility*cone*fade*fade*exp(-.014*t)*(.07957747*(1-g*g))*phase*phase*phase;
    }
    return source.rgb*(integral/width);
}

float4 IntegrateMist(float3 eye,float3 d,float end,float lift)
{
    opening=lift;
    // Roller slats sit on both sides of the partition. Clamp the view
    // segment as well as each light segment to the analytic opening.
    if(!ClearPath(eye,eye+d*end,opening))
        end=max(0,(-3.45-eye.z)/d.z-.0005);
    float3 light=0;
    uint count=uint(NgLightRow(0).w);
    if(count<=32)
    {
        [loop] for(uint j=0;j<count;j++) light+=ScatterLight(j,eye,d,end);
    }
    else
    {
        // Bound the synthetic many-light workload using the existing grid.
        // Fixed world lengths also avoid rescaling every tap at depth edges.
        [loop] for(int i=0;i<32;i++)
        {
            float a=i*.375;
            float b=min(end,a+.375);
            if(a>=b) break;
            float t=(a+b)*.5;
            light+=FogScattering(eye+d*t,-d)*(b-a)*exp(-.014*t);
        }
    }
    return float4(min(64000,light*.007),end);
}
