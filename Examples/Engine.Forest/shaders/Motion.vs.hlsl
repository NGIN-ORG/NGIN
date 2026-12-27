#include "Motion.hlsli"
#ifdef NGIN_OPENGL
Surface main([[vk::location(1)]] uint id : NGIN_VERTEX_ID)
#else
Surface main(uint id : SV_VertexID)
#endif
{
    return ShadeVertex(id);
}
