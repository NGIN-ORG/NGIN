#include "TileVertex.hlsli"

Pixel main(uint id : SV_VertexID)
{
    return ProjectTile(id);
}
