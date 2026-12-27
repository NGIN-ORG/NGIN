#include "../../NGIN.Renderer/shaders/Geometry.hlsli"
#include "TwoD.hlsli"

Varyings main(uint id : SV_VertexID, uint instance : SV_InstanceID)
{
    Vertex v = vertices[id];
    Varyings output;
    output.uv = float2(v.u, v.v);
    output.material = InstanceMaterial(instance);
    output.position = Project(RelativePosition(v, instance));
    return output;
}
