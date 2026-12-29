#pragma once

#include "Renderer.hpp"
#include <vector>

namespace AfterHours
{
    using Row = std::array<float, 4>;
    struct Material
    {
        unsigned width{}, height{};
        std::array<std::vector<unsigned char>, 3> maps;
    };
    struct Vertex
    {
        Vec position, normal;
        float u, v;
        Row tags; // Surface, fixture ID, emission scale, motion (cart -1, slats 1, frame 2).
    };
    struct Batch
    {
        unsigned first, count, material;
        Vec center;
    };
    struct Hit
    {
        Row normalAndFixture, albedoAndEmission;
    };
    struct Shop
    {
        std::vector<Material> materials;
        std::vector<Vertex> vertices;
        std::vector<unsigned> indices;
        std::vector<Batch> opaque, glass;
        std::vector<Vec> casters, triangles, cartTriangles;
        std::vector<Hit> hits;
        unsigned shutterStart{}, cartStart{};
        explicit Shop(const std::filesystem::path& directory, Settings settings);
    };
} // namespace AfterHours
