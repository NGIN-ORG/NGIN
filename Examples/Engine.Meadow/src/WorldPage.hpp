#pragma once

#include "Basin.hpp"
#include "Canopy.hpp"
#include "WorldData.hpp"
#include <span>

namespace Meadow
{
    // The local plane uses exactly the same diagonal as the one-metre ground mesh.
    struct GroundPlane
    {
        float height, slopeX, slopeZ;
    };
    [[nodiscard]] auto GroundAt(float x, float z, const NGIN::Scene::Landscape& edits) -> GroundPlane;
    [[nodiscard]] auto SampleTree(int i, int j, const NGIN::Scene::Landscape& edits) -> WorldTree;
    [[nodiscard]] auto PlantedTree(const NGIN::Scene::TreePlacement& tree,
                                   const NGIN::Scene::Landscape& edits) -> WorldTree;
    [[nodiscard]] auto SampleGround(float x, float z, const NGIN::Scene::Landscape& edits) -> WorldVertex;
    void BuildWorldGround(const Tile& tile, Geometry& geometry, GrassGrid* grid, std::span<const WorldVertex> vertices);
    void BuildWorldProxy(const Tile& tile, Model* trunks, CanopyGrid& canopy, std::span<const WorldTree> trees);
    [[nodiscard]] auto BuildWorldCanopy(const Tile& tile, Geometry& geometry, CrownMode mode, CanopyStats* stats,
                                        std::span<const WorldTree> trees) -> unsigned;
}
