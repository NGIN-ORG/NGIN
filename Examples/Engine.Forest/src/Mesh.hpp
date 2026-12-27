#pragma once

#include "Route.hpp"
#include <NGIN/Containers/Vector.hpp>
#include <algorithm>
#include <cstdint>

namespace Forest
{
    struct Vertex
    {
        Vec3 position;
        unsigned material;
        Vec3 normal;
        unsigned tint;
    };

    struct Group
    {
        Vec3 center;
        unsigned first;
        Vec3 halfExtent;
        unsigned count;
    };
    static_assert(sizeof(Group) == 32 && sizeof(Vertex) == 32);

    // Morton order keeps nearby triangles together across different vegetation generators.
    inline auto Spread(unsigned n) -> unsigned
    {
        n = (n | n << 16) & 0x030000ff;
        n = (n | n << 8) & 0x0300f00f;
        n = (n | n << 4) & 0x030c30c3;
        return (n | n << 2) & 0x09249249;
    }

    struct Mesh
    {
        NGIN::Containers::Vector<Vertex> vertices;
        NGIN::Containers::Vector<unsigned> indices;
        NGIN::Containers::Vector<Group> groups;

        explicit Mesh(const Grove &grove, bool voxel, const Route* route = nullptr)
        {
            struct Triangle
            {
                Vec3 a, b, c;
                unsigned material, tint, growth, key;
            };
            NGIN::Containers::Vector<Triangle> triangles;
            triangles.Reserve(voxel ? 150000 : 300000);
            const auto collect =
                [](void *data, Vec3 a, Vec3 b, Vec3 c, Vec3 rgb, unsigned material, Vec3 growth) {
                    const auto center = (a + b + c) * (1.f / 3.f);
                    const auto cell = [](float x) {
                        return Spread(unsigned(std::clamp((x + 40.f) * 12, 0.f, 1023.f)));
                    };
                    const auto channel = [](float s) { return unsigned(std::clamp(s, 0.f, 1.f) * 255 + .5f); };
                    const unsigned tint = channel(rgb.x) | channel(rgb.y) << 8 | channel(rgb.z) << 16;
                    const unsigned weights = channel(growth.x) | channel(growth.y) << 8 | channel(growth.z) << 16;
                    const auto key = cell(center.x) | (cell(center.y) << 1) | (cell(center.z) << 2);
                    static_cast<NGIN::Containers::Vector<Triangle> *>(data)->PushBack({a, b, c, material, tint, weights, key});
                };
            if (route && !voxel) route->Build(grove, collect, &triangles);
            else grove.BuildGrove(voxel, collect, &triangles);
            std::sort(triangles.begin(), triangles.end(), [](const auto &a, const auto &b) { return a.key < b.key; });
            vertices.Reserve(triangles.Size() * 3);
            indices.Reserve(triangles.Size() * 3 + 9);
            for (unsigned first = 0; first < triangles.Size(); first += 64)
            {
                auto low = triangles[first].a, high = low;
                const auto start = unsigned(indices.Size());
                for (unsigned i = first; i < first + 64 && i < triangles.Size(); ++i)
                {
                    const auto &tri = triangles[i];
                    const auto normal = Unit(Cross(tri.b - tri.a, tri.c - tri.a));
                    auto growth = tri.growth;
                    for (auto v : {tri.a, tri.b, tri.c})
                    {
                        low = {std::min(low.x, v.x), std::min(low.y, v.y), std::min(low.z, v.z)};
                        high = {std::max(high.x, v.x), std::max(high.y, v.y), std::max(high.z, v.z)};
                        indices.PushBack(unsigned(vertices.Size()));
                        vertices.PushBack({v, tri.material, normal, tri.tint | (growth << 24)});
                        growth >>= 8;
                    }
                }
                // Wind displaces vegetation in x and z, including in the shadow pass.
                groups.PushBack({(low + high) * .5f, start, (high - low) * .5f + Vec3{.25f, .01f, .12f},
                                 unsigned(indices.Size()) - start});
            }
            for (unsigned index : {0, 1, 2, 0, 1, 2, 2, 1, 3})
                indices.PushBack(index);
        }
    };
}
