struct Emitter
{
    float4 positionRange, powerRadius, axisOuter, inner;
};
struct Camera
{
    float4 eyeTime, forwardTan, rightAspect, upDoor;
    float4 region, features, options;
    float4 bulb[16];
    Emitter sources[8];
};
struct Surface
{
    float4 screen : SV_Position;
    float3 pos : TEXCOORD0;
    float3 normal : TEXCOORD1;
    float2 uv : TEXCOORD2;
    float2 ndc : TEXCOORD5;
    nointerpolation float4 light : TEXCOORD3;
    nointerpolation float4 eye : TEXCOORD4;
};

float3 Ray(float2 uv,Camera c)
{
    float2 s=(uv*2-1)*float2(c.rightAspect.w,-1)*c.forwardTan.w;
    return c.forwardTan.xyz+c.rightAspect.xyz*s.x+c.upDoor.xyz*s.y;
}
static const float3 Origin=float3(-4.25,.25,-6.75);
static const int3 Last=int3(17,7,23);
float3 ProbeCenter(uint i)
{
    return float3((int)(i%3)*3-3,1.52,(int)(i/3)*3-2.25);
}
float2 OctWrap(float2 xy)
{
    return (1-abs(xy.yx))*float2(xy.x>=0?1:-1,xy.y>=0?1:-1);
}
