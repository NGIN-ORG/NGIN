#pragma once

#include <NGIN/Scene/Landscape.hpp>
#include <string_view>

namespace Meadow
{
    struct Model;
    struct Tile;
    struct Geometry;

    struct GrassSample
    {
        float height, density;
    };

    // Row-major [z][x] at tile.size / 32 m intervals, including both edges.
    // Use the terrain diagonal (0,0) to (1,1) for sub-cell interpolation.
    // Cells over unsupported river ledges have zero density on coarse tiles.
    struct GrassGrid
    {
        GrassSample samples[33][33];
    };

    // Y up in metres. The river surface lies at zero, above the actual bed.
    [[nodiscard]] auto BasinHeight(float x, float z) -> float;
    [[nodiscard]] auto BasinWoods(float x, float z) -> float;
    [[nodiscard]] auto BasinWoods(float x, float z, float& height) -> float;
    [[nodiscard]] auto BasinCamera(std::string_view shot, float progress, bool large) -> NGIN::Scene::CameraKey;
    [[nodiscard]] auto GrassDensity(float x, float z) -> float;
    void BuildBasin(const Tile& tile, Geometry& geometry, GrassGrid* grid = nullptr, bool chapel = false);
    void GrassMap(Model& model);
} // namespace Meadow
