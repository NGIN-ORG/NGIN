struct Surface
{
    float4 position : SV_Position;
    nointerpolation float3 albedo : COLOR0;
};

StructuredBuffer<float4> instances : register(t0);
StructuredBuffer<float4> vertices : register(t2);

Surface Project(uint tree, uint vertex)
{
    const float4 local = vertices[vertex];
    const float4 placement = instances[tree];
    Surface output;
    output.position = float4(placement.xy + local.xy * placement.zw, local.z, 1);
    output.albedo = float3(0.06, local.w, 0.1) + float(tree % 8) * 0.0125;
    return output;
}
