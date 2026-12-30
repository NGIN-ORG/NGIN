#pragma once

#include <NGIN/Scene/Landscape.hpp>
#include <filesystem>
#include <span>
#include <string_view>
#include <vector>

#include <NGIN/Renderer/Terrain/Tiles.hpp>

namespace Meadow
{
    using namespace NGIN::Renderer::Terrain;
    // The foundation on the eastern meadow stands clear of the highest corner of the site.
    inline constexpr float ChapelX = 263.f, ChapelY = 68.82f, ChapelZ = 256.f;

    [[nodiscard]] constexpr auto ChapelFootprint(float x, float z, float margin = 0) -> bool
    {
        return x >= ChapelX - 5.35f - margin && x <= ChapelX + 5.35f + margin && z >= ChapelZ - 9.2f - margin &&
               z <= ChapelZ + 9.2f + margin;
    }

    [[nodiscard]] inline auto ChapelCamera(std::string_view shot) -> NGIN::Scene::CameraKey
    {
        if (shot == "exterior")
            return {0, 273.1f, 72.12f, 277.95f, -.471f, .164f, 1.105f};
        if (shot == "door")
            return {0, 263.8f, 70.42f, 258.f, -3.015f, .066f, 1.06f};
        return {0, 262.55f, 70.54f, 262.8f, .042f, .135f, 1.08f};
    }

    [[nodiscard]] auto BuildChapel(const std::filesystem::path& directory, float door) -> Geometry;
    struct ArchitecturePose;
    struct ArchitectureRange;
    // In authored scenes an empty list means the user removed every movable part.
    [[nodiscard]] auto BuildChapel(const std::filesystem::path& directory, float door,
                                   std::span<const ArchitecturePose> poses,
                                   std::vector<ArchitectureRange>* ranges = nullptr) -> Geometry;
} // namespace Meadow
