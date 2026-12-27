// Match Probe::Index. Coordinates sample the rest pose so tiny gusts and
// head motion cannot move the indirect lighting around a stable branch.
StructuredBuffer<float4> irradiance : register(t5);

float4 Horizontal(uint offset, float2 uv)
{
    float4 a = lerp(irradiance[offset], irradiance[offset + 1], uv.x);
    float4 b = lerp(irradiance[offset + 25], irradiance[offset + 26], uv.x);
    return lerp(a, b, uv.y);
}

float4 Indirect(float3 world, float active)
{
    const float4 openAir = float4(0,0,0,1);
    // A small vertical bias keeps terrain samples clear of the ground.
    float3 q = (world + float3(24,3.55,24)) * .5;
    float3 margin = min(q,float3(24,8,24)-q);
    float weight = active * saturate(min(min(margin.x,margin.z)*.4,margin.y));
    if (weight <= 0) return openAir;
    uint3 cell = min(uint3(q),uint3(23,7,23));
    float3 f = q - cell;
    uint offset = cell.x + 25 * (cell.z + 25 * cell.y);
    float4 light = lerp(Horizontal(offset,f.xz), Horizontal(offset + 625,f.xz), f.y);
    return lerp(openAir, light, weight);
}
