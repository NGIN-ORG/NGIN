#pragma once

#include <NGIN/Scene/Landscape.hpp>

namespace Meadow
{
    struct Tile;
    struct Geometry;
    struct Model;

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
    [[nodiscard]] auto CountStems(const Tile& tile, bool stress, bool chapel = false,
                                  const NGIN::Scene::Landscape* edits = nullptr) -> unsigned;
    [[nodiscard]] auto BuildCanopy(const Tile& tile, Geometry& geometry, CrownMode mode, bool stress,
                                   CanopyStats* stats = nullptr, bool chapel = false,
                                   const NGIN::Scene::Landscape* edits = nullptr) -> unsigned;
    void BuildCanopyProxy(const Tile& tile, Model& trunks, Model& crowns, bool stress, bool chapel,
                          const NGIN::Scene::Landscape* edits = nullptr);
} // namespace Meadow
