#pragma once

#include <array>
#include <cstdint>

namespace Grove
{
    struct Vector { float x, y, z, w; };

    struct Conifer
    {
        std::array<Vector, 28> vertices;
        std::array<std::uint32_t, 72> indices;

        Conifer()
        {
            // Four hexagonal crowns, with local triangle indices shared by both geometry paths.
            constexpr float x[] = {1, .5f, -.5f, -1, -.5f, .5f};
            constexpr float z[] = {0, 1, 1, 0, -1, -1};
            for (std::uint32_t layer = 0; layer < 4; ++layer)
            {
                const auto base = layer * 7;
                const auto y = -1.f + .4375f * layer;
                const auto green = .25f + .125f * layer;
                vertices[base + 6] = {0, y + .6875f, .5f, green};
                for (std::uint32_t i = 0; i < 6; ++i)
                {
                    vertices[base + i] = {x[i] * (1.f - .1875f * layer), y, .5f + z[i] * .25f, green};
                    const auto face = 3 * (layer * 6 + i);
                    indices[face] = base + i;
                    indices[face + 1] = base + (i + 1) % 6;
                    indices[face + 2] = base + 6;
                }
            }
        }
    };
}
