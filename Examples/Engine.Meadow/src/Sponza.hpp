#pragma once

#include "Geometry.hpp"
#include "Radiance.hpp"

namespace Meadow
{
    // Crytek atrium in metres. Opaque models 200..221, masked models 300..302.
    [[nodiscard]] auto LoadSponza(const std::filesystem::path& file) -> Geometry;
    void AddSponzaEmitters(Geometry& scene, Lighting& lighting);
} // namespace Meadow
