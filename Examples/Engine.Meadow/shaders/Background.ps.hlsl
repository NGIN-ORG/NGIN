Texture2D<float4> atmosphere : register(t0);
SamplerState linearClamp : register(s1);
float4 main(float4 position : SV_Position, float2 uv : TEXCOORD0) : SV_Target0
{
    return atmosphere.SampleLevel(linearClamp,uv,0);
}
