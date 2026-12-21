#include "Inputs.hlsli"
float4 main(uint id : SV_VertexID) : SV_Position
{
    Vertex vertex = mesh[id];
    Animate(vertex, view[0].eyeTime.w);
    return ProjectLight(view[0], vertex.position);
}
