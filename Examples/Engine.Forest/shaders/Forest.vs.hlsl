#include "Canopy.hlsli"
#ifdef NGIN_OPENGL
// Pull the ordinal for mesh (t1) from a matching integer attribute. This
// avoids the Mesa D3D12 indirect draw rewrite for system vertex IDs.
Surface main([[vk::location(1)]] uint id : NGIN_VERTEX_ID)
#else
Surface main(uint id : SV_VertexID)
#endif
{
    return ShadeVertex(id);
}
