Texture2D<float4> radiance : register(t1);
SamplerState linearClamp : register(s2);
// Sample at the common corner of each 2x2 quad, before the exposure meter.
float4 main(float4 screen:SV_Position,float2 uv:TEXCOORD0) : SV_Target0
{
    return radiance.SampleLevel(linearClamp,uv,0);
}
