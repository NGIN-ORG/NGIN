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
#ifdef NGIN_SURFACE
    output.baseColor = surfaces[0].baseColor;
    output.emissionRoughness = surfaces[0].emissionRoughness;
    output.factors = surfaces[0].factors;
    output.maps = surfaces[0].maps;
#endif
    return output;
}
