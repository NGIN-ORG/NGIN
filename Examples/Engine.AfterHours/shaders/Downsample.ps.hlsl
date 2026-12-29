Texture2D<float4> radiance : register(t1);
SamplerState linearClamp : register(s2);
// Linear HDR reduction before metering. At 2x each tap averages exactly one 2x2 quad.
float4 main(float4 screen:SV_Position,float2 uv:TEXCOORD0) : SV_Target0
{
    return radiance.SampleLevel(linearClamp,uv,0);
}
