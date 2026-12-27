#include "../../NGIN.Renderer/shaders/Geometry.hlsli"
#include "ThreeD.hlsli"

Varyings main(uint id : SV_VertexID, uint instance : SV_InstanceID)
{
    Vertex v = vertices[id];
    float4 relative = RelativePosition(v, instance);
    Varyings output;
    output.position = Project(relative);
    output.relative = relative.xyz;
    output.uv = float2(v.u, v.v);
    output.material = InstanceMaterial(instance);
    return output;
}
