#include "Lighting.hlsli"
SurfaceData main(Vertex v)
{
    return Encode(v);
}
