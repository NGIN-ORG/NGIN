#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <span>
#include <vector>

namespace Timber
{
    constexpr unsigned Side = 512, Pixels = Side * Side;
    struct Point { float x, y, z; };
    using Mesh = std::vector<Point>;

    // A reproducible 128 m stand with a winding clearing. Every tree has one trunk
    // and three octagonal crowns. Wind moves the crowns without changing topology.
    inline auto Forest(float wind) -> Mesh
    {
        Mesh vertices;
        const auto triangle = [&](Point a, Point b, Point c) {
            vertices.push_back(a);
            vertices.push_back(b);
            vertices.push_back(c);
        };
        for (int z = 0; z < 32; ++z)
            for (int x = 0; x < 32; ++x)
            {
                if (std::abs(x - 16.f - 4.f * std::sin(z * .26f)) < 1.f) continue;
                const float phase = float(117 * x + 153 * z);
                const float centerX = x * 4 + 2 + std::sin(phase) * .75f;
                const float centerZ = z * 4 + 2 + std::cos(phase * 2) * .75f;
                const float height = 8.f + 2.f * std::sin(phase * 1.7f);
                const auto point = [=](float u, float t, float v) {
                    const float bend = wind * t * t * (1.f + .35f * std::sin(centerZ * .4f));
                    return Point{centerX + u + bend, .05f + height * t, centerZ + v + .25f * bend};
                };
                for (int i = 0; i < 8; ++i)
                {
                    const float a = i * .7853981634f, b = (i + 1) * .7853981634f;
                    const auto rim = [&](float angle, float radius, float t) {
                        return point(radius * std::cos(angle), t, radius * std::sin(angle));
                    };
                    const auto low = rim(a, .16f, 0);
                    const auto high = rim(b, .1f, .8f);
                    triangle(low, rim(b, .16f, 0), high);
                    triangle(low, high, rim(a, .1f, .8f));
                    for (int crown = 0; crown < 3; ++crown)
                    {
                        const float radius = 1.45f - .35f * crown;
                        const float t = .25f + .2f * crown;
                        triangle(rim(a, radius, t), rim(b, radius, t), point(0, t + .35f, 0));
                    }
                }
            }
        return vertices;
    }

    struct Mask
    {
        std::vector<bool> shadow = std::vector<bool>(Pixels);
        std::vector<bool> edge = std::vector<bool>(Pixels);
    };

    // Independent CPU reference. Project each triangle along the sunlight vector
    // onto the ground, then rasterize pixel centers in double precision.
    inline auto Reference(std::span<const Point> triangles) -> Mask
    {
        struct Pixel { double x, z; };
        const auto project = [](Point p) { return Pixel{4. * (p.x - .375 * p.y), 4. * (p.z - .25 * p.y)}; };
        const auto edge = [](Pixel a, Pixel b, Pixel p) {
            return (b.x - a.x) * (p.z - a.z) - (b.z - a.z) * (p.x - a.x);
        };
        Mask result;
        for (std::size_t i = 0; i < triangles.size(); i += 3)
        {
            const auto a = project(triangles[i]), b = project(triangles[i + 1]), c = project(triangles[i + 2]);
            const double area = edge(a, b, c);
            if (std::abs(area) < 1e-10) continue;
            const int left = std::max(0, int(std::floor(std::min({a.x, b.x, c.x}))));
            const int top = std::max(0, int(std::floor(std::min({a.z, b.z, c.z}))));
            const int right = std::min(int(Side), int(std::ceil(std::max({a.x, b.x, c.x}))));
            const int bottom = std::min(int(Side), int(std::ceil(std::max({a.z, b.z, c.z}))));
            for (int z = top; z < bottom; ++z)
                for (int x = left; x < right; ++x)
                {
                    const Pixel p{x + .5, z + .5};
                    const auto weight = std::min({edge(a, b, p) / area, edge(b, c, p) / area, edge(c, a, p) / area});
                    const auto index = z * Side + x;
                    if (weight >= 0) result.shadow[index] = true;
                    if (std::abs(weight) < 1e-4) result.edge[index] = true;
                }
        }
        return result;
    }
}
