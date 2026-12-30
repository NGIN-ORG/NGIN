Texture2D<float> atlas:register(t1);
Texture2D<float> depth:register(t2);
SamplerState bilinearClamp:register(s3);
float Slice(float2 xy,int z)
{
    float2 tile=float2(z%8,z/8);
    return atlas.SampleLevel(bilinearClamp,(tile*32+clamp(xy,.5,31.5))/float2(256,128),0);
}
float DensityAt(float3 p)
{
    float3 cell=(p+float3(4,.5,4))*4;
    if(any(cell<0)||any(cell>32))return 0;
    float z=clamp(cell.z-.5,0,31);
    return lerp(Slice(cell.xy,int(z)),Slice(cell.xy,min(31,int(z)+1)),frac(z));
}
float3 Light(float3 p,float power)
{
    float3 tint=float3(.39,.31,.25)*(.48+saturate(p.y*.35));
    return tint+float3(1,.29,.04)*(power*4.5/(1+.43*dot(p,p)));
}
float4 main(float4 at:SV_Position,float2 uv:TEXCOORD0,float3 ray:TEXCOORD1,
      nointerpolation float4 eye:TEXCOORD2,nointerpolation float4 options:TEXCOORD3,
      nointerpolation float4 pane:TEXCOORD4,nointerpolation float4 dims:TEXCOORD5,
      nointerpolation float4 ortho:TEXCOORD6):SV_Target
{
    float limit=depth.Load(int3(int2(at.xy),0));
    if(dims.z==3)
    {
        float t=-eye.z/(ray.z+1e-8);
        float3 p=eye.xyz+t*ray;
        float2 xy=(p.xy+float2(4,.5))*4;
        if(t<=0||t>=limit||any(xy<0)||any(xy>=32))return 0;
        float a=1-exp(-Slice(xy,0));
        return float4(Light(p,options.y)*a,a);
    }
    float3 inv=1/(ray+1e-8);
    float3 a=(float3(-4,-.5,-4)-eye.xyz)*inv;
    float3 b=(float3(4,7.5,4)-eye.xyz)*inv;
    float3 lo=min(a,b),hi=max(a,b);
    float first=max(0,max(lo.x,max(lo.y,lo.z)));
    float last=min(limit,min(hi.x,min(hi.y,hi.z)));
    if(last<=first)return 0;
    float dt=(last-first)/40;
    float cells=dt*length(ray)*4;
    float4 sum=0;
    [loop]for(int j=0;j<40;j++)
    {
        float3 pos=eye.xyz+(first+(j+.5)*dt)*ray;
        // World-space erosion moves with the rising plume and has no screen history.
        float3 phase=pos*6-float3(.5,1.03,.15)*eye.w*6;
        float3 eddy=sin(phase.yzx+sin(phase.zxy*1.6));
        pos+=.074*eddy;
        float rho=DensityAt(pos);
        if(rho<.0001)continue;
        float opacity=1-exp(-rho*cells*(1+.34*eddy.x*eddy.y));
        float sky=exp(-6*DensityAt(pos+float3(-.2,.43,.13)));
        float flash=exp(-5*DensityAt(lerp(pos,float3(0,1.2,0),.24)));
        float3 lit=Light(pos,0)*(.23+.91*sky)+(Light(pos,options.y)-Light(pos,0))*(.2+.8*flash);
        sum+=float4(lit,1)*((1-sum.a)*opacity);
        if(sum.a>.998)break;
    }
    return sum;
}
