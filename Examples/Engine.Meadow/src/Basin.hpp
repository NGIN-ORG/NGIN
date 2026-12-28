#pragma once

#include <NGIN/Scene/Landscape.hpp>
#include <string_view>

namespace Meadow
{
    struct Model;
    struct Tile;
    struct Geometry;

    // Y up in metres. The river surface lies at zero, above the actual bed.
    [[nodiscard]] auto BasinHeight(float x, float z) -> float;
    [[nodiscard]] auto BasinWoods(float x, float z) -> float;
    [[nodiscard]] auto BasinWoods(float x, float z, float& height) -> float;
    [[nodiscard]] auto BasinCamera(std::string_view shot, float progress, bool large) -> NGIN::Scene::CameraKey;
    void BuildBasin(const Tile& tile, Geometry& geometry);
    void GrassMap(Model& model);
} // namespace Meadow
