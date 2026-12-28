#include "Lamp.hlsli"
Texture2D<float4> wetMirror : register(t3);
Texture2D<float4> seaMirror : register(t4);
SamplerState linearClamp : register(s5);

float4 main(Surface p):SV_Target0
{
    float3 d=p.eyeTime.xyz-p.world;
    float distance=max(.001,length(d));
    float3 v=d/distance;
    float2 at=p.world.xz;
    float2 uv=p.position.xy*p.pixelWeather.xy;
    float t=p.eyeTime.w;
    float3 color;
    float3 n=float3(0,1,0);
    if(p.material==13)
    {
        float swell=Noise(at*float2(.54,1.46)+float2(.61,-.593)*t)-.5;
        float chop=Noise(at*float2(1.417,5.731)+float2(-.513,1.346)*t+swell*1.35)-.5;
        float wake=Noise(at*float2(3.616,14.7)+float2(.93,1.89)*t+chop*1.63)-.5;
        float jitter=Noise(at*float2(7.98,44.136)+float2(.93,3.14)*t+wake)-.5;
        float fac=saturate(29/distance);
        float2 slope=float2(.36*chop+.39*swell+.46*wake,.54*swell+.96*chop+.76*wake+.33*jitter*fac);
        n=normalize(float3(.184*slope.x,1,.28*slope.y));
        float2 offset=float2(.035,.138)*slope*fac;
        float4 mirror=seaMirror.SampleLevel(linearClamp,saturate(uv+offset),0);
        float3 ray=reflect(-v,n);
        float3 radiance=mirror.rgb+(1-mirror.a)*Sky(ray,t);
        float fresnel=pow(1-saturate(dot(n,v)),4);
        float3 body=lerp(float3(.009,.051,.056),float3(.013,.083,.124),.52+swell*.65+wake*.33);
        color=lerp(body,radiance*float3(.788,.91,1),.247+.72*fresnel);
        color+=.034*Radiance(p,n,p.tint,.217);
    }
    else
    {
        float2 g=at*float2(2.846,4.663);
        g+=.051*float2(Noise(at*25),Noise(at*31+4));
        g.x+=floor(g.y)*.511;
        float2 id=floor(g);
        float2 side=abs(frac(g)-.5);
        float edge=min(.494-side.x,.499-side.y);
        float bevel=smoothstep(.003,.073,edge);
        float seams=smoothstep(.007,.036,edge);
        float fine=1-smoothstep(.004,.038,length(ddy(at)));
        float fineNoise=Noise(at*143)-.5;
        float rock=Noise(at*22)-.5;
        float grains=(Noise(at*440)-.5)*fine;
        float damp=Noise(at*.886)+.294*Noise(at*4.113)+.104*rock;
        float puddle=smoothstep(.643,.755,damp)*p.pixelWeather.z;
        float variation=Hash(id);
        float3 tile=lerp(float3(.115,.113,.113),float3(.329,.295,.242),variation);
        float3 base=lerp(float3(.035,.029,.024),tile,seams);
        base*=max(.12,1+rock*.54+fineNoise*.65*fine+grains*.61);
        base*=1-p.pixelWeather.z*.397;
        float h=bevel*.005+rock*.0023+fineNoise*.00094*fine+grains*.00037;
        float2 dx=ddx(at),dy=ddy(at);
        float2 grad=dx*ddx(h)/max(dot(dx,dx),1e-7)+dy*ddy(h)/max(dot(dy,dy),1e-7);
        grad*=lerp(.39,.047,puddle);
        n=normalize(float3(-grad.x,1,-grad.y));
        color=Radiance(p,n,base,.751-p.pixelWeather.z*.37-.185*puddle);
        float2 q=uv+float2(-.071,.151)*grad;
        float2 r=float2(.00133,.00861)*(1-puddle*.78);
        float4 mirror=wetMirror.SampleLevel(linearClamp,saturate(q),0)*.5;
        mirror+=wetMirror.SampleLevel(linearClamp,saturate(q-r),0)*.25;
        mirror+=wetMirror.SampleLevel(linearClamp,saturate(q+r),0)*.25;
        float3 sky=lerp(float3(.089,.146,.264),Horizon(-v),.64);
        float3 radiance=mirror.rgb+(1-mirror.a)*sky;
        float fresnel=pow(1-saturate(dot(v,n)),4);
        float factor=(.026+fresnel*.593)*p.pixelWeather.z*(.6+.84*puddle);
        color=lerp(color,radiance,factor);
        float2 local=float2(abs(at.x),at.y);
        float barrels=min(length(local-float2(2.365,.653)),length(local-float2(2.989,1.71)));
        float crates=length(max(abs(local-float2(3.43,.864))-.46,0));
        float wall=length(max(float2(local.x-4.1,local.y-.1),0));
        float occlusion=smoothstep(-.05,.417,min(wall,min(barrels-.3,crates)));
        color*=lerp(.19,1,occlusion);
    }
    return float4(Haze(color,-v,distance*.37),1);
}
