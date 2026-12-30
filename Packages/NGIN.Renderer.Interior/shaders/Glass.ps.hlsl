#include "Material.hlsli"
Texture2D<float4> mirror:register(t6);
float4 main(Surface p) : SV_Target0
{
    partitionPlane=p.partition;
    opening=p.eye.w;
    float3 v=normalize(p.eye.xyz-p.pos);
    float3 geom=float3(v.x>0?1:-1,0,0);
    float3 n=Bump(p,geom,.71);
    float streak=paint.Sample(wrapMap,p.uv).a;
    float rough=clamp(packed.Sample(wrapMap,p.uv).g,.09,.38);
    float fresnel=NgFresnel(dot(n,v),.048,.808);
    float3 light=LocalLighting(p.pos,n,geom,p.eye.xyz,.007,rough,0);
    // The reflected camera has the same viewport and a mirrored basis.
    // Sample by pixel centre, independent of the distance to the pane.
    // Only the room-facing sheet contributes the planar specular lobe.
    // The outside sheet transmits and carries the wet film.
    bool inner=abs(p.pos.x-p.mirrorX)<.001;
    float2 tc=p.screen.xy*p.inverseViewport+n.zy*float2(.016,-.026);
    float2 edge=saturate(30*min(tc,1-tc));
    float3 planar=mirror.SampleLevel(linearClamp,tc,0).rgb;
    float3 env=p.reflections?Environment(p.pos,reflect(-v,n),rough,false):0;
    float coverage=edge.x*edge.y;
    env=NgPlanar(env,float4(planar*coverage,coverage));
    float attenuation=.026+.12*streak;
    float reflectance=inner?fresnel:0;
    float alpha=reflectance+(1-reflectance)*attenuation;
    return float4((inner?light:0)+env*reflectance,alpha);
}
