#include "../../../Packages/NGIN.Renderer.Lighting/shaders/Reflection.hlsli"

// Weathering follows strata in metres. The projection uses a different
// horizontal axis on the return faces of a cliff to avoid vertical streaks.
void Outcrop(inout float3 base,inout float3 normal,float3 pos,float3 dx,float3 dy,float footprint)
{
#ifdef WORLD_TILE
    // A continuous, oblique projection keeps strata coherent around bends.
    float2 at=float2(.78*pos.x+.62*pos.z+.11*pos.y,
                     pos.y+.044*pos.x+.082*pos.z);
    at.x+=1.3*Noise(pos.xz*.53);
#else
    float2 at=float2(abs(normal.z)>abs(normal.x) ? pos.x+.31*pos.z : pos.z-.23*pos.x,
                     pos.y+.044*pos.x+.082*pos.z);
#endif
    float warp=Noise(at*.27)-.5;
    at.y+=warp*.43+.078*Noise(at*1.14);
    float layers=Noise(at*float2(.35,2.1));
    float stone=Noise(at*1.61+layers);
    float joints=Noise(at*float2(2.2,.23)+.24*stone);
    float seam=1-smoothstep(.0,.105,abs(layers-.38));
    float crack=1-smoothstep(.0,.069,abs(joints-.51));
    float relief=Noise(at*10.2+stone)-.5;
#ifdef WORLD_TILE
    relief*=1-smoothstep(.025,.11,footprint);
    crack*=1-smoothstep(.06,.29,footprint);
    seam*=1-smoothstep(.1,.42,footprint);
#endif
    float grit=(Noise(at*48.1)-.5)*(1-smoothstep(.012,.065,footprint));
    float height=(layers+stone-.28*crack-.29*seam)*.063+relief*.023+grit*.004;
    float3 grain=(dx*ddx(height)+dy*ddy(height))/max(.000001,footprint*footprint);
    normal=normalize(normal-grain);
    base*=lerp(float3(.64,.70,.81),float3(1.16,1.02,.92),stone);
    base*=max(.15,.83+.4*layers-.26*crack-.28*seam+.39*relief+.43*grit);
    float moss=saturate((normal.y+warp*1.6-.42)*2.8);
#ifdef WORLD_TILE
    moss*=1-smoothstep(121,208,pos.y);
#endif
    base=lerp(base,base*float3(.37,.63,.23),moss);
    base*=.56+.44*smoothstep(.03,.44,pos.y);
}

float4 River(Pixel p,float3 eye,float distance)
{
    float seconds=skyView.eyeTime.w;
    float2 flow=float2(p.uv.y,p.uv.x*6);
    float depth=max(.01,p.color.r);
    float current=clamp(p.color.b,.58,1.6);
    float2 w=flow*float2(1.5,3.8) - float2(seconds*1.24,.26*seconds);
    float swell=Noise(w*.41+Noise(flow*.56));
    float tiny=1-smoothstep(12,75,distance);
    float ripples=Noise(w*2.7+float2(-seconds,0)+swell);
    float wave=.044*(swell-.5)+.01*(ripples-.5)+.003*tiny*(Noise(w*6+2*ripples)-.5);
    float2 d=float2(ddx(wave),ddy(wave));
    float3 dx=ddx(p.world),dy=ddy(p.world);
    float3 slope=dx*d.x/max(1e-8,dot(dx,dx))+dy*d.y/max(1e-8,dot(dy,dy));
    float3 n=normalize(float3(0,1,0)-slope*current);
    float3 bounce=reflect(-eye,n);
    float visibility=Visibility(p.world,float3(0,1,0))*CloudLight(p.world);
    float3 spec=SkyLight(bounce);
    // Reuse the primary cloud integration for reflected rays in the sky frustum.
    // Blend to the analytic sky where the camera has no samples.
    float3 f=p.forwardTan.xyz;
    float3 right=abs(f.y)>.999999 ? float3(1,0,0) : normalize(float3(-f.z,0,f.x));
    float3 up=cross(right,f);
    float projected=dot(bounce,f)*p.forwardTan.w;
    float2 st=.5+.5*float2(dot(bounce,right)*p.viewport.y/p.viewport.x,-dot(bounce,up))/max(.001,projected);
    float2 edge=min(st,1-st);
    spec=lerp(spec,skyMap.SampleLevel(clampLinear,st,0).rgb,
              smoothstep(0,.08,min(edge.x,edge.y))*step(.001,projected));
    // The planar capture is mirrored about sea level only.
    if(skyView.params.y==0 && abs(p.world.y)<.001)
    {
        float2 uv=p.position.xy/p.viewport + float2(n.x,n.z)*float2(.048,.15);
        float4 mirror=reflectionMap.SampleLevel(clampLinear,uv,0);
        spec=NgPlanar(spec,mirror);
    }
    float fresnel=NgFresnel(dot(n,eye),.022,1);
    float3 transmit=exp(-depth*float3(1.8,.78,.62)/max(.37,eye.y));
    float3 gravel=float3(.22,.19,.108)*(.49+.76*Noise(flow*5.1+ripples));
    float3 indirect=AmbientSky()*.62+SunlightColor()*visibility*saturate(dot(n,Sun));
    float3 lit=lerp(float3(.009,.049,.043),gravel,transmit)*indirect;
    float glint=pow(saturate(dot(bounce,Sun)),640);
    float3 water=lerp(lit,spec,fresnel)+SunlightColor()*glint*3.4*visibility;
    float eddy=Noise(float2(flow.x*.69,flow.y*.78)+swell);
    float froth=smoothstep(.65,.97,ripples+.29*swell)*(.16+.84*smoothstep(.4,.96,eddy))*
        saturate(p.color.g*.79+.46*(1-smoothstep(.02,.28,depth)));
    return float4(ApplyAir(lerp(water,indirect*.68,froth),p.camera.xyz,p.world),1);
}
