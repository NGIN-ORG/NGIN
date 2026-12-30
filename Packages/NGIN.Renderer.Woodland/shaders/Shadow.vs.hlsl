#include "Shadow.hlsli"
#ifdef NGIN_OPENGL
Caster main([[vk::location(1)]] uint id : NGIN_VERTEX_ID)
#else
Caster main(uint id : SV_VertexID)
#endif
{
    return Cast(id, false);
}
