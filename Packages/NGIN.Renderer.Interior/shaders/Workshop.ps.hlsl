#include "Material.hlsli"
#ifdef SURFACE_GI
#define NGIN_PATCH_SLOT t11
#define NGIN_PATCH_VISIBLE(a,b,d) ClearPath(a,b,d)
#include "../../NGIN.Renderer.Lighting/shaders/SurfaceAtlas.hlsli"
#endif
struct Result
{
    float4 color : SV_Target0;
#ifndef REFLECT_WINDOW
    float4 normal : SV_Target1;
    float4 indirect : SV_Target2;
#endif
};
Result main(Surface p)
{
#ifdef REFLECT_WINDOW
    clip(p.mirrorX-.02-p.pos.x);
#endif
    float3 v=normalize(p.eye.xyz-p.pos);
    float3 geom=normalize(p.normal);
    if(dot(geom,v)<0) geom=-geom;
    float3 base=paint.Sample(wrapMap,p.uv).rgb;
    float4 arm=packed.Sample(wrapMap,p.uv);
    float wet=p.light.w==1?smoothstep(1.75,4.2,p.pos.x+.5*arm.r):0;
    float3 n=Bump(p,geom,lerp(.83,.24,wet));
    float grain=clamp(dot(ddx(n),ddx(n))+dot(ddy(n),ddy(n)),0,.12);
    float rough=sqrt(saturate(pow(max(.115,lerp(arm.g,.11+.14*arm.g,wet)),2)+.54*grain));
    base*=1-.44*wet;
    partitionPlane=p.partition;
    opening=p.eye.w;
    float3 receiver=p.pos;
    // Shading points interpolated on the partition can lie a few ulps
    // either side of it. Sample on the visible side of the solid surface.
    if(partitionPlane.z>0 && abs(p.pos.z-partitionPlane.x)<.0002) receiver.z=partitionPlane.x+sign(p.eye.z-partitionPlane.x)*.001;
    if(partitionPlane.z>0 && p.light.w==3) receiver.z=partitionPlane.x+sign(p.eye.z-partitionPlane.x)*.04;
    float3 direct=LocalLighting(receiver,n,geom,p.eye.xyz,base,rough,arm.b);
    float3 irradiance=0;
    [branch] if(p.smoothProbes!=2)
    {
#ifdef SURFACE_GI
        irradiance=LookupSurface(receiver,geom,p.eye.w,p.patchMotion);
#else
        irradiance=Bounce(receiver,n,p.eye.w,p.light.w==4,p.smoothProbes!=0);
#endif
    }
    float3 f0=lerp(.04,base,arm.b);
    float3 grazing=max(1-rough,f0);
    float3 spec=f0+(grazing-f0)*pow(1-saturate(dot(n,v)),5);
    float3 diffuse=(1-spec)*base*(1-arm.b)*irradiance;
    // Cross-fade filtered directional radiance into the broad irradiance
    // lobe. The weights sum to one even at intermediate roughness.
    float broad=smoothstep(.31,.88,rough);
    float3 reflected=irradiance;
    if(p.reflections && broad<1)
        reflected=lerp(Environment(receiver,reflect(-v,n),rough,p.light.w==4),irradiance,broad);
    reflected*=spec*p.reflections;
    Result o;
    o.color=float4(min(64000,p.light.rgb*arm.a+direct+(diffuse+reflected)*arm.r),1);
#ifndef REFLECT_WINDOW
    // The later premultiplied glass pass accumulates its opacity in alpha.
    o.color.a=0;
    o.indirect=float4(diffuse*arm.r,0);
    o.normal=float4(n,rough);
#endif
    return o;
}
