float4 main(float4 position : SV_Position, nointerpolation float3 albedo : COLOR0) : SV_Target0
{
    // Include raster depth in the comparison along with the material.
    return float4(albedo, position.z);
}
