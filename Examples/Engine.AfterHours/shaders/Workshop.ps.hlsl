#include "Material.hlsli"
struct Result
{
    float4 color : SV_Target0;
#ifndef REFLECT_WINDOW
    float4 normal : SV_Target1;
#endif
};
Result main(Surface p)
{
#ifdef REFLECT_WINDOW
    clip(4.40-p.pos.x);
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
    opening=p.eye.w;
    float3 receiver=p.pos;
    // Shading points interpolated on the partition can lie a few ulps
    // either side of it. Sample on the visible side of the solid surface.
    if(abs(p.pos.z+3.45)<.0002) receiver.z=p.eye.z>-3.45?-3.449:-3.451;
    if(p.light.w==3) receiver.z=p.eye.z>-3.45?-3.41:-3.49;
    float3 direct=LocalLighting(receiver,n,geom,p.eye.xyz,base,rough,arm.b);
    float3 irradiance=Bounce(receiver,n,p.eye.w);
    float3 diffuse=base*(1-arm.b)*irradiance;
    float3 f0=lerp(.04,base,arm.b);
    float3 spec=f0+(1-f0)*pow(1-saturate(dot(n,v)),5);
    // Rough conductors reflect a broad lobe. Keep the low frequency
    // energy when the sharp reflection fades out.
    float3 reflected=spec*irradiance*smoothstep(.22,.82,rough);
    if(rough<.83)
        reflected+=spec*Environment(receiver,reflect(-v,n),rough)*(1-smoothstep(.33,.83,rough));
    Result o;
    o.color=float4(min(64000,p.light.rgb*arm.a+direct+(diffuse+reflected)*arm.r),1);
#ifndef REFLECT_WINDOW
    o.normal=float4(n,rough);
#endif
    return o;
}
