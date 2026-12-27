#include "Inputs.hlsli"
float4 main(uint id : SV_VertexID) : SV_Position
{
    return ProjectLight(view[0], Wind(mesh[id], view[0]));
}
