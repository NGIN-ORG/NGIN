#pragma once

#include "Geometry.hpp"
#include <NGIN/World/World.hpp>
#include <string_view>

namespace Meadow
{
    [[nodiscard]] auto LoadRavine(const std::filesystem::path& trees) -> Geometry;
    [[nodiscard]] auto RavineObjects() -> NGIN::World::Snapshot;
    [[nodiscard]] auto RavineCamera(std::string_view shot, float progress = 0.f) -> NGIN::Scene::CameraKey;
    [[nodiscard]] auto RavineGround(float x, float z) -> float;
} // namespace Meadow
