Texture2D<float> depthMap : register(t1);
Texture2D<float4> normalMap : register(t2);
Texture2D<float4> albedo : register(t3);
Texture2D<float4> direct : register(t4);
Texture2D<float4> irradiance : register(t5);

float4 main(float4 position : SV_Position,nointerpolation float4 info : TEXCOORD0,
            nointerpolation float3 ambient : TEXCOORD1) : SV_Target0
{
    int2 pixel=int2(position.xy);
    float4 response=albedo.Load(int3(pixel,0));
    float3 base=direct.Load(int3(pixel,0)).rgb;
    if(info.z==5) return float4(base+response.rgb*response.a*irradiance.Load(int3(pixel,0)).rgb,1);
    if(response.a==0) return float4(info.z==1 || info.z==4?base:0,1);
    float z=.045/max(depthMap.Load(int3(pixel,0)),1e-8);
    float4 normal=normalMap.Load(int3(pixel,0));
    float3 n=normal.xyz*2-1;
    float3 sum=0;
    float weight=0;
    int2 last=int2(info.xy)-1;
    int2 center=pixel/2;
    [unroll] for(int y=-1;y<=1;++y)
    [unroll] for(int x=-1;x<=1;++x)
    {
        int2 h=clamp(center+int2(x,y),int2(0,0),last/2);
        int2 q=min(2*h+1,last);
        float4 v=irradiance.Load(int3(h,0));
        float3 other=normalMap.Load(int3(q,0)).xyz*2-1;
        float difference=abs(z-v.w)/(.028+z*info.w*10/info.y);
        float w=saturate(1-difference)*saturate((dot(n,other)-.55)*2.3);
        float2 delta=float2(q-pixel);
        w/=1+.34*dot(delta,delta);
        sum+=w*v.rgb;
        weight+=w;
    }
    float3 fallback=info.z==4?0:ambient*(normal.w<.75?.57:.22)*(.74+.26*n.y);
    float3 light=weight>.001?sum/max(.001,weight):fallback;
    if(info.z==3) return float4(irradiance.Load(int3(center,0)).rgb,1);
    if(info.z==2) return float4(light,1);
    return float4(base+response.rgb*response.a*light,1);
}
