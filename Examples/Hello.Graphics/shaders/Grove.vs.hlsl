#include "Grove.hlsli"
StructuredBuffer<uint> visible : register(t1);

#ifdef NGIN_OPENGL
Surface main([[vk::location(0)]] uint vertex : NGIN_VERTEX_ID,
             [[vk::location(1)]] uint instance : NGIN_INSTANCE_ID)
#else
Surface main(uint vertex : SV_VertexID, uint instance : SV_InstanceID)
#endif
{
    return Project(visible[instance + 1], vertex);
}
