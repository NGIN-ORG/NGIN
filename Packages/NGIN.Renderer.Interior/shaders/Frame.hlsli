struct Camera
{
    float4 eyeTime, forwardTan, rightAspect, upDoor;
    float4 region, features, options, quality;
    float4 bulb[16];
    float4 target, partition, refinement, scene;
};
struct Surface
{
    float4 screen : SV_Position;
    float3 pos : TEXCOORD0;
    float3 normal : TEXCOORD1;
    float2 uv : TEXCOORD2;
    nointerpolation float2 inverseViewport : TEXCOORD5;
    nointerpolation float4 light : TEXCOORD3;
    nointerpolation float4 eye : TEXCOORD4;
    nointerpolation float reflections : TEXCOORD6;
    nointerpolation uint smoothProbes : TEXCOORD7;
    nointerpolation float4 patchMotion : TEXCOORD8;
    nointerpolation float4 partition : TEXCOORD9;
    nointerpolation float mirrorX : TEXCOORD10;
};

float3 Ray(float2 uv,Camera c)
{
    float2 s=(uv*2-1)*float2(c.rightAspect.w,-1)*c.forwardTan.w;
    return c.forwardTan.xyz+c.rightAspect.xyz*s.x+c.upDoor.xyz*s.y;
}
// Cover the authored bounds with the same number of probes in both
// scenes, leaving clearance from the shell on each side.
float3 FieldOrigin(bool lab)
{
    return lab?float3(-1.90,.035,-1.92):float3(-4.25,.25,-6.75);
}
float3 FieldStep(bool lab)
{
    return lab?float3(3.8/17,3.43/7,3.84/23):.5;
}
static const int3 Last=int3(17,7,23);
float3 ProbeCenter(uint i, bool lab)
{
    if(lab) return float3((int)(i%3)-1,1.52,(int)(i/3)-1);
    return float3((int)(i%3)*3-3,1.52,(int)(i/3)*3-2.25);
}
