#pragma once

#include "Geometry.hpp"

namespace NGIN::Renderer::Interior
{
    // One world-space, conservative range mask per 1.5 m cell. Unlike
    // forward shading the receiver can be outside the camera frustum.
    struct ProbeGrid
    {
        static constexpr unsigned Capacity = 512, Cells = 9 * 3 * 8;
        struct Packet
        {
            std::array<Row, 4 * Capacity> sources{};
            std::array<std::array<unsigned, Capacity / 32>, Cells> masks{};
        };
        Packet packet{};
        unsigned peak{}, clipped{}, used{};
        std::vector<NGIN::Scene::Light> active;
        unsigned limit{};

        auto Update(std::span<const NGIN::Scene::Light> lights, unsigned budget) -> bool;
    };
} // namespace NGIN::Renderer::Interior
