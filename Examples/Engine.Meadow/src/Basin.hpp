#pragma once

#include <NGIN/Scene/Landscape.hpp>
#include <string_view>

#include <NGIN/Renderer/Terrain/Tiles.hpp>

namespace Meadow
{
    using namespace NGIN::Renderer::Terrain;
    // Y up in metres. The river surface lies at zero, above the actual bed.
    [[nodiscard]] auto BasinHeight(float x, float z) -> float;
    // Sample the edited one-metre terrain triangles for placement and walking.
    [[nodiscard]] auto BasinHeight(float x, float z, const NGIN::Scene::Landscape& edits) -> float;
    [[nodiscard]] auto BasinWoods(float x, float z) -> float;
    [[nodiscard]] auto BasinWoods(float x, float z, float& height) -> float;
    [[nodiscard]] auto BasinWoods(float x, float z, float& height, const NGIN::Scene::Surface& edit) -> float;
    [[nodiscard]] auto BasinCamera(std::string_view shot, float progress, bool large) -> NGIN::Scene::CameraKey;
    [[nodiscard]] auto GrassDensity(float x, float z) -> float;
    void BuildBasin(const Tile& tile, Geometry& geometry, GrassGrid* grid = nullptr, bool chapel = false,
                    const NGIN::Scene::Landscape* edits = nullptr);
    void GrassMap(Model& model);
} // namespace Meadow
