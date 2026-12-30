#pragma once

#include "Geometry.hpp"
#include <NGIN/Renderer/Terrain/Radiance.hpp>

namespace Meadow
{
    using namespace NGIN::Renderer::Terrain;
    // Crytek atrium in metres. Opaque models 200..221, masked models 300..302.
    [[nodiscard]] auto LoadSponza(const std::filesystem::path& file) -> Geometry;
    void AddSponzaEmitters(Geometry& scene, Lighting& lighting);
} // namespace Meadow
