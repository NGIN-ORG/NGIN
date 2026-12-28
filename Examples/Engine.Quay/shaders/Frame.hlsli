struct Camera
{
    float4 eyeTime;
    float4 forwardTan;
    float4 rightAspect;
    float4 upDoor;
    float4 lampExposure;
    float4 pixelWeather;
};
struct Vertex
{
    float4 positionMotion;
    float4 normalMaterial;
    float4 color;
};
struct Surface
{
    float4 position : SV_Position;
    float3 world : TEXCOORD0;
    float3 local : TEXCOORD1;
    float3 n : TEXCOORD2;
    float3 tint : TEXCOORD3;
    nointerpolation float material : TEXCOORD4;
    nointerpolation float4 eyeTime : TEXCOORD5;
    nointerpolation float4 lampDoor : TEXCOORD6;
    nointerpolation float4 pixelWeather : TEXCOORD7;
    nointerpolation float level : TEXCOORD8;
};
float4 LampView(float3 p, float3 lamp)
{
    float3 d=p-lamp;
    return float4(d.xz/2.5, .095, -d.y);
}
