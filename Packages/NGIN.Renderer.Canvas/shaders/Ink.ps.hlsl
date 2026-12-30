float4 main(float4 position : SV_Position, nointerpolation float4 color : TEXCOORD0) : SV_Target0
{
    return float4(color.rgb * color.a, color.a);
}
