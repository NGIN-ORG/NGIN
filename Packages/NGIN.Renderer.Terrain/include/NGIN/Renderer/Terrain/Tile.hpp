#pragma once

#include "Geometry.hpp"
#include <cstdint>

namespace NGIN::Renderer::Terrain
{
    // One world-space square, metres, half-open to the east and south.
    // 32 m leaves. Level five is a 1024 m root.
    struct Tile
    {
        float x, z, size;
        unsigned level;
    };

    struct TileVertex
    {
        Vertex v;
        unsigned material;
    };
    static_assert(sizeof(TileVertex) == 52);
} // namespace NGIN::Renderer::Terrain
