#include "Transform.hlsli"
#ifdef NGIN_OPENGL
Varyings main([[vk::location(1)]] uint id : NGIN_VERTEX_ID)
#else
Varyings main(uint id : SV_VertexID)
#endif
{
    return Transform(id, false);
}
