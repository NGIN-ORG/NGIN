#include "Mist.hlsli"
#include "../../NGIN.Renderer.Lighting/shaders/Reflection.hlsli"
Texture2D<float> depthMap : register(t1);
Texture2D<float4> scene : register(t2);
Texture2D<float4> normals : register(t3);
Texture2D<float4> haze : register(t4);
SamplerState linearClamp : register(s5);
Texture2D<float4> indirect : register(t6);
#include "../../NGIN.Renderer.Lighting/shaders/InteriorOcclusion.hlsli"

// Haze alpha stores the maximum integrated distance, in metres. Reject
// low-resolution samples behind a nearer occluder at the full pixel.
float3 ReconstructMist(float2 uv,float distance,float3 eye,float3 ray,float lift)
{
    uint w,h;
    haze.GetDimensions(w,h);
    float2 at=uv*float2(w,h)-.5;
    float3 sum=0;
    float total=0;
    [unroll] for(int i=0;i<4;i++)
    {
        int2 delta=int2(i%2,i/2);
        int2 coord=clamp(int2(floor(at))+delta,0,int2(w,h)-1);
        float4 tap=haze.Load(int3(coord,0));
        float2 weights=lerp(1-frac(at),frac(at),delta);
        float weight=weights.x*weights.y*exp2(-abs(tap.a-distance)/(.04+.025*distance));
        sum+=tap.rgb*weight;
        total+=weight;
    }
    // Thin foreground details and narrow gaps can miss all four depth
    // taps. Resolve those rays at native depth rather than dropping the
    // fog or borrowing a light from the other side of a silhouette.
    float3 estimate=sum/max(1e-6,total);
    [branch] if(total<.04)
    {
        float3 exact=IntegrateMist(eye,normalize(ray),distance,lift).rgb;
        return lerp(exact,estimate,smoothstep(.005,.04,total));
    }
    return estimate;
}
float4 main(float4 screen:SV_Position,float2 uv:TEXCOORD0,float3 ray:TEXCOORD1,
            nointerpolation float4 eye:TEXCOORD2,nointerpolation float4 fwd:TEXCOORD3,
            nointerpolation float4 right:TEXCOORD4,nointerpolation float4 up:TEXCOORD5,
            nointerpolation float lift:TEXCOORD6,nointerpolation float gtao:TEXCOORD7,nointerpolation float4 divider:TEXCOORD8) : SV_Target0
{
    partitionPlane=divider;
    uint w,h;
    depthMap.GetDimensions(w,h);
    int2 dim=int2(w,h),ij=int2(screen.xy);
    float z=.035/max(.0001,depthMap.Load(int3(ij,0)));
    float4 material=normals.Load(int3(ij,0));
    float4 surface=scene.Load(int3(ij,0));
    float3 color=surface.rgb;
    float3 bounce=indirect.Load(int3(ij,0)).rgb;
    [branch] if(gtao>0 && z<14 && any(bounce>0))
    {
        // Reconstruct a smooth receiver plane from the shallower one-sided
        // derivatives. Brick normal maps must not occlude their own plane.
        float center=depthMap.Load(int3(ij,0));
        float2 low=center-float2(depthMap.Load(int3(max(0,ij-int2(1,0)),0)),depthMap.Load(int3(max(0,ij-int2(0,1)),0)));
        float2 high=float2(depthMap.Load(int3(min(dim-1,ij+int2(1,0)),0)),depthMap.Load(int3(min(dim-1,ij+int2(0,1)),0)))-center;
        float2 slope=float2(abs(low.x)<abs(high.x)?low.x:high.x,abs(low.y)<abs(high.y)?low.y:high.y);
        float3 dx=right.xyz*(2*right.w*fwd.w/w),dy=up.xyz*(-2*fwd.w/h);
        float3 normal=normalize(cross(dy-ray*(slope.y/center),dx-ray*(slope.x/center)));
        float visibility=InteriorVisibility(ij,dim,z,ray,normal,dx,dy,.035);
        // Alpha measures accumulated glass coverage. Attenuate only the
        // transmitted diffuse bounce, leaving emission and gloss untouched.
        color=max(0,color-(1-visibility)*(1-surface.a)*bounce);
    }
    if(up.w && material.a<.42 && z<14)
    {
        float3 v=normalize(ray);
        float3 dir=reflect(v,material.xyz);
        float3 start=z*ray+.015*material.xyz;
        float fade=1-smoothstep(.18,.42,material.a);
        float fresnel=NgFresnel(-dot(v,material.xyz),.045,.845);
        [loop] for(int i=1;i<=26;i++)
        {
            float3 p=start+dir*(.044*i+.009*i*i);
            float ds=dot(p,fwd.xyz);
            if(ds<=.035) break;
            float2 tc=float2(dot(p,right.xyz)/right.w,-dot(p,up.xyz))*(.5/(ds*fwd.w))+.5;
            if(any(tc<=0) || any(tc>=1)) break;
            float dz=ds-.035/max(.0001,depthMap.Load(int3(tc*dim,0)));
            if(dz>0 && dz<.055+.013*i)
            {
                float2 edge=saturate(9*min(tc,1-tc));
                color+=scene.SampleLevel(linearClamp,tc,0).rgb*edge.x*edge.y*fade*fresnel*.48;
                break;
            }
        }
    }
    if(eye.w)
    {
        float distance=min(12,z*length(ray));
        color=color*exp(-.014*distance)+ReconstructMist(uv,distance,eye.xyz,ray,lift);
    }
    return float4(min(64000,color),1);
}
