#include "Material.hlsli"
Texture2D<float4> mirror:register(t6);
float4 main(Surface p) : SV_Target0
{
    opening=p.eye.w;
    float3 v=normalize(p.eye.xyz-p.pos);
    float3 geom=float3(v.x>0?1:-1,0,0);
    float3 n=Bump(p,geom,.71);
    float streak=paint.Sample(wrapMap,p.uv).a;
    float rough=clamp(packed.Sample(wrapMap,p.uv).g,.09,.38);
    float fresnel=NgFresnel(dot(n,v),.048,.808);
    float3 light=LocalLighting(p.pos,n,geom,p.eye.xyz,.007,rough,0);
    // Both layers use the same planar capture. Perturb the sample
    // using the measured wet normals and keep probe coverage at the edge.
    float2 tc=p.ndc*p.screen.w*float2(.5,-.5)+.5+n.zy*float2(.034,-.056);
    float2 edge=saturate(30*min(tc,1-tc));
    float3 planar=mirror.SampleLevel(linearClamp,tc,0).rgb;
    float3 env=p.reflections?Environment(p.pos,reflect(-v,n),rough,false):0;
    float coverage=edge.x*edge.y;
    env=NgPlanar(env,float4(planar*coverage,coverage));
    float alpha=saturate(fresnel+.052+.16*streak);
    return float4(light+env*fresnel,alpha);
}
