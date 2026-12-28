#include "Lighting.hlsli"
float4 main(Vertex v) : SV_Target0
{
    return Illuminate(v.position.xy, v.position.z, Encode(v));
}
