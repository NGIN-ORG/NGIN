#pragma once

#include <NGIN/Renderer/Terrain/Geometry.hpp>
#include "Ground.hpp"

namespace Meadow
{
    using namespace NGIN::Renderer::Terrain;
    [[nodiscard]] auto LoadGeometry(const std::filesystem::path& file) -> Geometry;
    [[nodiscard]] auto TreeKit(const std::filesystem::path& file) -> Geometry;
} // namespace Meadow
