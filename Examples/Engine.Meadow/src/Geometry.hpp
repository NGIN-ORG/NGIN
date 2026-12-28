#pragma once

#include <filesystem>
#include <vector>

namespace Meadow
{
    // Metres, right-handed Y-up. Vertex colour is linear. Wind is normalized.
    struct Vertex
    {
        float x, y, z, nx, ny, nz, u, v, r, g, b, wind;
    };

    struct Model
    {
        unsigned id{};
        std::vector<Vertex> vertices;
        std::vector<unsigned> indices;
        std::vector<unsigned char> albedo, normal; // 512x512 RGBA8, sRGB albedo, linear tangent normal
        bool worldSpace{};                         // Single, identity-placed landscape surface
    };

    struct Geometry
    {
        std::vector<Model> models;
    };

    [[nodiscard]] auto LoadGeometry(const std::filesystem::path& file) -> Geometry;
    [[nodiscard]] auto TreeKit(const std::filesystem::path& file) -> Geometry;
    [[nodiscard]] auto Ground(float x, float z) -> float;
} // namespace Meadow
