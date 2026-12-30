#pragma once

#include <NGIN/Scene/Landscape.hpp>

#include <NGIN/Renderer/Terrain/Tiles.hpp>

namespace Meadow
{
    using namespace NGIN::Renderer::Terrain;
    enum class CrownMode
    {
        Cluster,
        Impostor,
        Voxel
    };

    // Both counts include every logical stem assigned to this half-open tile.
    // BuildCanopy returns the same total at every resolution of a region.
    [[nodiscard]] auto CountStems(const Tile& tile, bool stress, bool chapel = false,
                                  const NGIN::Scene::Landscape* edits = nullptr) -> unsigned;
    [[nodiscard]] auto BuildCanopy(const Tile& tile, Geometry& geometry, CrownMode mode, bool stress,
                                   CanopyStats* stats = nullptr, bool chapel = false,
                                   const NGIN::Scene::Landscape* edits = nullptr) -> unsigned;
    void BuildCanopyProxy(const Tile& tile, Model* trunks, CanopyGrid& canopy, bool stress, bool chapel,
                          const NGIN::Scene::Landscape* edits = nullptr);
    // Reconstruct just one planted tree for a CPU query without retaining
    // a second copy of uploaded mesh data on every page.
    void BuildPlantedTree(const Tile& tile, Geometry& geometry, CrownMode mode, const NGIN::Scene::TreePlacement& tree,
                          const NGIN::Scene::Landscape& edits);
} // namespace Meadow
