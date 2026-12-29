#include "../../../Packages/NGIN.Renderer.Lighting/shaders/Reflection.hlsli"
Texture2D<float> depth : register(t1);
Texture2D<float4> scene : register(t2);
Texture2D<float4> normals : register(t3);
Texture2D<float4> haze : register(t4);
SamplerState linearClamp : register(s5);
float4 main(float4 screen:SV_Position,float2 uv:TEXCOORD0,float3 ray:TEXCOORD1,
            nointerpolation float4 eye:TEXCOORD2,nointerpolation float4 fwd:TEXCOORD3,
            nointerpolation float4 right:TEXCOORD4,nointerpolation float4 up:TEXCOORD5) : SV_Target0
{
    uint w,h;
    depth.GetDimensions(w,h);
    int2 dim=int2(w,h),ij=int2(screen.xy);
    float z=.035/max(.0001,depth.Load(int3(ij,0)));
    float4 material=normals.Load(int3(ij,0));
    float3 color=scene.Load(int3(ij,0)).rgb;
    // Reverse-Z is affine on a projected plane. Remove the slope so a
    // floor at grazing incidence does not occlude itself. At a silhouette
    // select the shallower one-sided derivative.
    float center=depth.Load(int3(ij,0));
    float2 low=center-float2(depth.Load(int3(max(0,ij-int2(1,0)),0)),depth.Load(int3(max(0,ij-int2(0,1)),0)));
    float2 high=float2(depth.Load(int3(min(dim-1,ij+int2(1,0)),0)),depth.Load(int3(min(dim-1,ij+int2(0,1)),0)))-center;
    float2 slope=float2(abs(low.x)<abs(high.x)?low.x:high.x,abs(low.y)<abs(high.y)?low.y:high.y);
    float contact=0;
    [unroll] for(int j=0;j<12;j++)
    {
        float r=(j+.5)/12;
        float2 dir=float2(sin(j*2.39996),cos(j*2.39996));
        float2 offset=dir*(1+r*min(36,h*.075/max(.3,z)));
        int2 at=clamp(int2(screen.xy+offset),0,dim-1);
        float expected=.035/max(.0001,center+dot(slope,at-ij));
        float delta=expected-.035/max(.0001,depth.Load(int3(at,0)));
        contact+=smoothstep(.004+.024*r,.021+.057*r,delta)*(1-smoothstep(.09,.31,delta));
    }
    color*=1-contact*(.78/12);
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
            float dz=ds-.035/max(.0001,depth.Load(int3(tc*dim,0)));
            if(dz>0 && dz<.055+.013*i)
            {
                float2 edge=saturate(9*min(tc,1-tc));
                color+=scene.SampleLevel(linearClamp,tc,0).rgb*edge.x*edge.y*fade*fresnel*.48;
                break;
            }
        }
    }
    float4 fog=haze.SampleLevel(linearClamp,uv,0);
    return float4(min(64000,color*fog.a+fog.rgb),1);
}
