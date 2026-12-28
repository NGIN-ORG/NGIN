#pragma once

namespace Meadow
{
    struct Tile;
    struct Geometry;

    enum class CrownMode
    {
        Cluster,
        Impostor,
        Voxel
    };

    struct CanopyStats
    {
        unsigned individual{}; // Explicit stems, not instances of a group proxy.
        unsigned proxies{};    // Groups or occupied voxels, not their source population.
    };

    // Both counts include every logical stem assigned to this half-open tile.
    // BuildCanopy returns the same total at every resolution of a region.
    [[nodiscard]] auto CountStems(const Tile& tile, bool stress) -> unsigned;
    [[nodiscard]] auto BuildCanopy(const Tile& tile, Geometry& geometry, CrownMode mode, bool stress,
                                   CanopyStats* stats = nullptr) -> unsigned;
} // namespace Meadow
