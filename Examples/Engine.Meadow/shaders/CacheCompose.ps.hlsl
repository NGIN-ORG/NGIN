Texture2D<float> depthMap : register(t1);
Texture2D<float4> normalMap : register(t2);
Texture2D<float4> albedo : register(t3);
Texture2D<float4> direct : register(t4);
Texture2D<float4> irradiance : register(t5);
#ifdef RESOLVE_LOCAL
Texture2D<float4> local : register(t6);
#endif

float4 main(float4 position : SV_Position,nointerpolation float4 info : TEXCOORD0,
            nointerpolation float3 ambient : TEXCOORD1, float3 ray : TEXCOORD2,
            nointerpolation float3 dx : TEXCOORD3,nointerpolation float3 dy : TEXCOORD4,
            nointerpolation uint shift : TEXCOORD5) : SV_Target0
{
    int2 pixel=int2(position.xy);
    float4 response=albedo.Load(int3(pixel,0));
    float3 base=direct.Load(int3(pixel,0)).rgb;
    if(info.z==5) return float4(base+response.rgb*response.a*irradiance.Load(int3(pixel,0)).rgb,1);
    if(response.a==0) return float4(info.z==1 || info.z==4?base:0,1);
    int2 center=pixel>>shift;
    if(info.z==3) return float4(irradiance.Load(int3(center,0)).rgb,1);
    float z=.045/max(depthMap.Load(int3(pixel,0)),1e-8);
    float4 normal=normalMap.Load(int3(pixel,0));
    float3 n=normalize(normal.xyz*2-1);
    float4 basis=float4(1,n);
    float3 sum=0;
    float weight=0;
#ifdef RESOLVE_LOCAL
    float4 lamps=0;
#endif
    int2 last=int2(info.xy)-1;
    int2 plane=int2(0,(last.y>>shift)+1);
    int radius=int(1u<<(shift-1));
    // Linear depth diverges at grazing angles. Two consecutive samples
    // can still lie on exactly the same plane. Test that plane before
    // discarding a neighbor, especially on the alternating half-rate rows.
    [unroll] for(int y=-1;y<=1;++y)
    [unroll] for(int x=-1;x<=1;++x)
    {
        int2 h=clamp(center+int2(x,y),int2(0,0),last>>shift);
        int2 q=min((h<<shift)+radius,last);
        float4 red=irradiance.Load(int3(h,0));
        float otherZ=.045/max(depthMap.Load(int3(q,0)),1e-8);
        float3 other=normalMap.Load(int3(q,0)).xyz*2-1;
        float2 delta=float2(q-pixel);
        float3 d=(otherZ-z)*ray+otherZ*(delta.x*dx+delta.y*dy);
        float tolerance=.012+z*info.w*(6*radius)/info.y+.08*abs(otherZ-z);
        float error=abs(dot(n,d))/tolerance;
        float w=rcp(1+error*error*3)*saturate((dot(n,other)-.55)*2.3);
        w*=abs(otherZ-z)<.15+.12*z;
#ifdef RESOLVE_LOCAL
        // A narrow reconstruction preserves slivers of light under curtains.
        // A missing indirect patch must not hide a valid local-light sample.
        float2 kernel=saturate(1-(.45/radius)*abs(delta));
        lamps+=local.Load(int3(h,0))*(kernel.x*kernel.y*w);
#endif
        w*=red.x>=0;
        w/=1+(.55/(radius*radius))*dot(delta,delta);
        float4 green=irradiance.Load(int3(h+plane,0));
        float4 blue=irradiance.Load(int3(h+plane*2,0));
        sum+=w*float3(dot(red,basis),dot(green,basis),dot(blue,basis));
        weight+=w;
    }
    float3 fallback=info.z==4?0:ambient*(normal.w<.75?.57:.22)*(.74+.26*n.y);
    float3 light=weight>.001?max(0,sum/max(.001,weight)):fallback;
    if(info.z==2) return float4(light,1);
#ifdef RESOLVE_LOCAL
    light+=lamps.rgb/max(.001,lamps.a);
#endif
    return float4(base+response.rgb*response.a*light,1);
}
