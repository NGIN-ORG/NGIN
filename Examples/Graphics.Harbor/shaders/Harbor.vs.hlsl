#include "Transform.hlsli"
Varyings main(uint id : SV_VertexID)
{
    return Transform(id, false);
}
