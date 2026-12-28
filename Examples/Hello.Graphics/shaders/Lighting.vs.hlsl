#include "Lighting.hlsli"
StructuredBuffer<float4> vertices : register(t0);
StructuredBuffer<float4> placements : register(t1);

#ifdef NGIN_OPENGL
Vertex main([[vk::location(0)]] uint vertex : NGIN_VERTEX_ID,
            [[vk::location(1)]] uint instance : NGIN_INSTANCE_ID)
#else
Vertex main(uint vertex : SV_VertexID, uint instance : SV_InstanceID)
#endif
{
    float4 v = vertices[vertex];
    float4 tree = placements[instance];
    float depth = .93 - (instance / 128) * .014 + v.z * .05;
    Vertex result;
    result.position = float4(tree.xy + v.xy * tree.zw, depth, 1);
    result.normal = float3(v.x, .55, (v.z - .5) * 4);
    result.albedo = float3(.06, v.w, .1) + float(instance % 8) * .0125;
    return result;
}
