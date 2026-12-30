#pragma once

#include <cstdint>

namespace NGIN::Scene
{
    enum class Biome : std::uint8_t;
}

namespace Meadow
{
    // Logical data shared by the live page evaluator, host cooker and
    // standalone reader. These are not on-disk structures.
    struct WorldTree
    {
        float x{}, y{}, z{};
        unsigned key{};
        NGIN::Scene::Biome biome{};
        float scale{};
        std::uint64_t planted{};
        float slopeX{}, slopeZ{};
        auto operator==(const WorldTree&) const -> bool = default;
    };

    struct WorldVertex
    {
        float height{}, density{}, path{}, soil{}, water{}, waterHeight{}, fern{};
        float nx{}, ny{}, nz{}, red{}, green{}, blue{};
        auto operator==(const WorldVertex&) const -> bool = default;
    };
}
