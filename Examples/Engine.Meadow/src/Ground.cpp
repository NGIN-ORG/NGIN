#include "Geometry.hpp"
#include <algorithm>
#include <cmath>

namespace Meadow
{
    auto Ground(float x, float z) -> float
    {
        float u = std::abs(x), v = std::abs(z);
        float near = .19f * std::sin(x * .48f) * std::cos(z * .39f) +
                     std::max(0.f, u - 3) * (.12f + .09f * std::sin(z * .28f + x * .13f)) +
                     std::max(0.f, v - 13) * .11f;
        const float h = std::max(u, v);
        const float far =
            h * (.107f + .051f * std::sin(.057f * x + .031f * z) + .039f * std::cos(.067f * z - .023f * x)) +
            2.91f * std::cos(x * .101f) * std::sin(z * .077f);
        return std::lerp(near, far, std::clamp((h - 23) / 23.f, 0.f, 1.f));
    }
} // namespace Meadow
