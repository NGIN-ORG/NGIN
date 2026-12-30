#include "Frame.hlsli"
#include "Dusk.hlsli"
Texture2D<float> depthMap : register(t2);

float Shadow(float3 p,float3 n,float3 source)
{
    float4 clipPos=LampView(p+n*.0075,source);
    float2 uv=clipPos.xy/max(.02,clipPos.w)*float2(.5,-.5)+.5;
    if(clipPos.w<.14||any(abs(uv-.5)>.498))return 0;
    float z=clipPos.z/clipPos.w+.00027;
    float value=0;
    [unroll]for(int i=-1;i<=1;i++)
    [unroll]for(int j=-1;j<=1;j++)
        value+=step(depthMap.Load(int3(int2(uv*1024)+int2(i,j),0)),z);
    return value/9*(1-smoothstep(.344,.494,max(abs(uv.x-.5),abs(uv.y-.5))));
}
float3 Light(float3 source,float3 intensity,float3 p,float3 n,float3 v,float3 base,float rough,
             float radius=.41231, float reach=10000)
{
    float3 l=source-p;
    float range=dot(l,l);
    l*=rsqrt(max(range,.0001));
    float ndl=saturate(dot(n,l));
    float3 h=normalize(l+v);
    float nh=saturate(dot(n,h)),vh=saturate(dot(v,h));
    float a=max(.003,rough*rough*rough*rough);
    float den=1+(a-1)*nh*nh;
    float spec=a/(den*den)*(.012+.23*pow(1-vh,5));
    float fade=saturate(1-range/max(reach*reach,.0001));
    return intensity*(ndl/(range+max(radius*radius,.0001)))*(base+min(4,spec))*fade*fade;
}

// Transmission of a single source through the workshop wall. The opening
// tracks the same panel and width as the collision test and depth pass.
float Portal(float3 a,float3 b,float opening)
{
    float f=-a.z/(b.z-a.z);
    float2 q=lerp(a.xy,b.xy,saturate(f));
    float door=step(max(-.96,1-2.08*opening),q.x)*step(q.x,.96)*step(q.y,2.49);
    float panes=step(1.48,abs(q.x))*step(abs(q.x),3.48)*step(.96,q.y)*step(q.y,2.5);
    return max(door,panes*.64);
}
float3 Radiance(Surface p,float3 n,float3 base,float rough)
{
    float3 w=p.world, source=p.lampDoor.xyz;
    float3 v=normalize(p.eyeTime.xyz-w);
    bool workshop=p.pendant.z>0;
    bool inside=workshop&&w.z<-.023&&abs(w.x)<4.03&&w.y<3.86;
    float nearFloor=workshop?smoothstep(0,.39,max(w.y,0)):1;
    float3 outside=lerp(float3(.029,.044,.086),float3(.154,.244,.44),.5+.5*n.y);
    float3 ambient=outside;
    float3 warm=float3(1,.446,.173);
    float bounce=p.pixelWeather.w;
    float3 color=0;
    if(inside)
    {
        float portalLight=saturate(1+w.z*.213);
        float ceiling=saturate((3.91-w.y)*.87);
        ambient=float3(.034,.031,.034)+outside*portalLight*.425;
        // Low frequency bounce from a bright bench and rear wall, attenuated
        // toward the corners and ceiling. No history or ray queries.
        float3 delta=w-p.workshopBench.xyz;
        ambient+=p.pendantColor.rgb/5.68*(.312*p.workshopBench.w/(1+.24*dot(delta,delta))+.079*ceiling)*bounce;
        float3 d=w-float3(0,2.73,-6.f);
        ambient+=warm*.32/(1+dot(d,d))*bounce;
        color+=Light(float3(0,2.69,-5.868),warm*1.14,w,n,v,base,rough);
    }
    else if(workshop)
    {
        ambient+=float3(.117,.056,.025)*saturate(n.z*.62-n.x*.26+.16)*bounce;
        float wall=saturate(1-max(abs(w.x)-4,0));
        ambient*=1-.38*wall*saturate(1-abs(w.z)*.76);
        if(w.z>0&&abs(w.x)<4)
            ambient+=warm*.109*exp(-w.z)*bounce;
    }
    ambient*=lerp(.59,1,nearFloor+(1-nearFloor)*saturate(n.y));
    color+=ambient*base;
    if(!workshop||(abs(w.x)<6&&w.z<7))
    {
        float3 d=w-source;
        float cone=saturate((-d.y-.17)*2.1)*saturate(-d.y*3.1*rsqrt(max(.01,dot(d,d))));
        float pass=inside||!workshop?1:Portal(w,source,p.lampDoor.w);
        if(cone*pass>0) color+=Light(source,p.pendantColor.rgb,w,n,v,base,rough,p.pendant.x,p.pendantColor.w)
            *pass*cone*(p.pendant.y>0 ? Shadow(w,n,source) : 1);
    }
    [unroll]for(int i=-1;i<=1;i+=2)
    {
        float4 placement=i<0?p.leftPos:p.rightPos;
        float4 fixture=i<0?p.leftColor:p.rightColor;
        float3 bulb=placement.xyz;
        float power=saturate((bulb.y+.302-w.y)*2.87)*saturate(1-abs(w.x-bulb.x)*.163);
        if(inside) power*=Portal(w,bulb,p.lampDoor.w)*.47;
        else if(workshop&&w.z<.1) power*=smoothstep(-.097,.094,w.z);
        color+=Light(bulb,fixture.rgb,w,n,v,base,rough,placement.w,fixture.w)*power;
        if(workshop&&!inside)
        {
            color+=Light(float3(4.5*i,3.713,5.86),float3(5.2,2.983,1.32),w,n,v,base,rough);
            color+=Light(float3(14*i,3.713,5.86),float3(6.7,3.74,2.11),w,n,v,base,rough);
        }
    }
    return color;
}
