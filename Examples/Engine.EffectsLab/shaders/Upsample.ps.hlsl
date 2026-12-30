Texture2D<float4> puffs:register(t1);
Texture2D<float> depth:register(t2);
float4 main(float4 at:SV_Position,float2 uv:TEXCOORD0,float3 ray:TEXCOORD1,
      nointerpolation float4 eye:TEXCOORD2,nointerpolation float4 options:TEXCOORD3,
      nointerpolation float4 pane:TEXCOORD4,nointerpolation float4 dims:TEXCOORD5,
      nointerpolation float4 ortho:TEXCOORD6):SV_Target
{
    int2 last=int2(dims.xy)-1;
    float z=depth.Load(int3(int2(at.xy),0));
    float2 pos=at.xy*.5-.5;
    float2 fraction=frac(pos);
    float4 sum=0;
    float total=0;
    [unroll]for(int i=0;i<4;i++)
    {
        int2 delta=int2(i%2,i/2);
        int2 q=clamp(int2(floor(pos))+delta,0,last/2);
        float neighbor=depth.Load(int3(min(2*q+1,last),0));
        float2 bilinear=lerp(1-fraction,fraction,delta);
        float weight=bilinear.x*bilinear.y*exp2(-12*abs(neighbor-z));
        sum+=puffs.Load(int3(q,0))*weight;
        total+=weight;
    }
    return sum/max(total,.001);
}
