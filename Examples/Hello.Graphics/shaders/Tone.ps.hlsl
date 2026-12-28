Texture2D<float4> radiance : register(t0);
float4 main(float4 at : SV_Position) : SV_Target0
{
    float4 value = radiance.Load(int3(at.xy, 0));
    return float4(sqrt(value.rgb / (1 + value.rgb)), value.a);
}
