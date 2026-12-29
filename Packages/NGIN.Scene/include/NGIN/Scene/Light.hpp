#pragma once

#include <array>
#include <span>

namespace NGIN::Scene
{
    inline constexpr unsigned MaxLights = 512;

    // Positions, cutoff range and emitter radius in world metres. Cones
    // are half angles in degrees about direction. Color is linear RGB.
    struct Light
    {
        unsigned id{1}, circuit{};
        std::array<float, 3> position{}, color{1, 1, 1}, direction{0, -1, 0};
        float intensity{1}, range{5}, radius{.05f}, inner{20}, outer{30};
        bool spot{}, shadow{}, enabled{true};
        auto operator==(const Light&) const -> bool = default;
        [[nodiscard]] auto Valid() const -> bool;
    };

    [[nodiscard]] auto ValidLights(std::span<const Light> lights) -> bool;
}
