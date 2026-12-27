#include "Meshlet.hlsli"
#include "ThreeD.hlsli"

struct Vertex { float x, y, z, u, v; };
StructuredBuffer<Vertex> vertices : register(t0);
StructuredBuffer<View> views : register(t1);
// t2 and s3 belong to the stock lighting shader.
StructuredBuffer<Object> objects : register(t4);
struct Ref { uint vertex, bin, detail; };
StructuredBuffer<Ref> remap : register(t5);
StructuredBuffer<uint> visible : register(t6);

Varyings main(uint id : SV_VertexID, uint instance : SV_InstanceID)
{
    Ref ref = remap[id];
    View view = views[0];
    Object object = objects[visible[ref.bin * view.instances + instance]];
    Vertex v = vertices[ref.vertex];
    float4 p = float4(v.x,v.y,v.z,1);
    Varyings output;
    output.relative = float3(dot(object.x,p), dot(object.y,p), dot(object.z,p));
    output.position = mul(view.projection, float4(output.relative,1));
    output.uv = float2(v.u,v.v);
    output.material = object.material;
    if (view.flags & 4)
        output.material.rgb = ref.detail == 0 ? float3(.5,1,.65) :
                              ref.detail == 1 ? float3(1,.54,.24) : float3(.7,.19,1);
    return output;
}
