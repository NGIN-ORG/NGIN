#pragma once

#include "Geometry.hpp"

namespace Meadow
{
    // Crytek atrium in metres. Opaque models 200..221, masked models 300..302.
    [[nodiscard]] auto LoadSponza(const std::filesystem::path& file) -> Geometry;
} // namespace Meadow
