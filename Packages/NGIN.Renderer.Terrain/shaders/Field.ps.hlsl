#include "Field.hlsli"
#include "TileMask.hlsli"
Texture2D<float4> tuft : register(t3);
SamplerState bladeSampler : register(s4);
Texture2D<float> shadowMap : register(t6);
Texture2D<float> ridgeMap : register(t7);
Texture2D<float4> cloudMap : register(t8);
SamplerState clampLinear : register(s10);
#include "SunVisibility.hlsli"

float4 main(GrassPixel p) : SV_Target0
{
    skyView=FromClimate(p.climate);
    TileMask(p.position.xy,p.mask.xy);
    float dist=length(p.climate.eyeTime.xyz-p.world);
    float3 base=p.color.rgb;
    if (p.mask.z>0)
    {
        float4 tex=tuft.Sample(bladeSampler,p.uv);
        float grain=frac(52.982*frac(dot(floor(p.position.yx),float2(.06711056,.00583715))));
        float far=smoothstep(4,38,dist);
        clip(tex.a-.43-far*(grain-.19)*.81);
        base*=lerp(tex.rgb,float3(.69,.78,.70),far);
    }
    if(p.mask.w>0 && p.mask.w<5) return float4(p.overlay,1);
    float h=p.color.a;
    float3 n=normalize(p.normal);
    float3 v=normalize(p.climate.eyeTime.xyz-p.world);
    float facing=dot(n,Sun);
    float through=pow(saturate(-dot(v,Sun)),4);
    float visibility=Visibility(p.world,float3(0,1,0));
    if(p.mask.w>=5) return float4(visibility.xxx,1);
    float direct=visibility*CloudLight(p.world);
    float ao=lerp(.24+.76*sqrt(h),.87,smoothstep(8,51,dist));
    float3 transmission=float3(1,.95,.46)*(.23+.56*through)*saturate(.49-.61*facing);
    float3 ambient=AmbientSky()*(.56+.31*n.y)*lerp(.72,1,direct);
    base*=lerp(float3(.58,.68,.71),float3(1.23,1.16,.94),h);
    float wet=skyView.weather.z;
#ifdef GI_RECEIVER
    ambient*=1-Receiver(n,base*ao*(1-.35*wet),dist,true);
#endif
    float3 radiance=base*ao*(1-.35*wet)*(ambient+direct*SunlightColor()*(.34+.56*saturate(facing)+transmission));
    float glint=pow(saturate(dot(n,normalize(v+Sun))),24);
    radiance+=direct*(.008+.019*wet)*glint*h;
#ifdef NGIN_LOCAL_LIGHTING
    radiance+=LocalLighting(p.world,n,n,p.climate.eyeTime.xyz,base*ao*(1-.35*wet),.8,0);
#endif
    return float4(ApplyAir(radiance,p.climate.eyeTime.xyz,p.world),direct*(.34+.56*saturate(facing)));
}
