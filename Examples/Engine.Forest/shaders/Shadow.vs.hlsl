#include "Inputs.hlsli"
#ifdef NGIN_OPENGL
float4 main([[vk::location(1)]] uint id : NGIN_VERTEX_ID) : SV_Position
#else
float4 main(uint id : SV_VertexID) : SV_Position
#endif
{
    return ProjectLight(view[0], Wind(mesh[id], view[0]), false);
}
