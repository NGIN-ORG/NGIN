#pragma once

#include "Route.hpp"
#include <NGIN/Containers/Vector.hpp>
#include <algorithm>
#include <cstdint>
#include <type_traits>

namespace Forest
{
    struct Vertex
    {
        Vec3 position;
        unsigned material;
        Vec3 normal;
        unsigned tint;
    };

    // Keep the 1 km world's coordinates at float precision. Packing only the
    // flat normal saves a quarter of the arena and preserves the 128 MiB
    // storage-buffer profile used by software Vulkan.
    struct PackedVertex
    {
        Vec3 position;
        unsigned material, normal, tint;

        explicit PackedVertex(const Vertex& v) : position(v.position), material(v.material), tint(v.tint)
        {
            const auto component = [](float x) {
                return unsigned(int(std::round(std::clamp(x, -1.f, 1.f) * 511))) & 1023u;
            };
            normal = component(v.normal.x) | component(v.normal.y) << 10 | component(v.normal.z) << 20;
        }
    };
    static_assert(sizeof(PackedVertex) == 24);

    struct Group
    {
        Vec3 center;
        unsigned first;
        Vec3 halfExtent;
        unsigned count;
    };
    static_assert(sizeof(Group) == 32 && sizeof(Vertex) == 32);
    constexpr Vec3 MotionMargin{.43f, .22f, .38f};
    inline auto Channel(float s) -> unsigned { return unsigned(std::clamp(s, 0.f, 1.f) * 255 + .5f); }
    inline auto Pack(Vec3 rgb) -> unsigned { return Channel(rgb.x) | Channel(rgb.y) << 8 | Channel(rgb.z) << 16; }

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
        // Diagnostic captures resolve rasterized triangle ordinals back to
        // authored 64-bit IDs after Morton sorting. Ordinary meshes omit them.
        NGIN::Containers::Vector<NGIN::UInt64> owners;
        NGIN::UInt64 woodland{};
        bool wilderness;
        NGIN::Scene::Landscape landscape;

        // The editor keeps the landmark clusters contiguous. Updating these
        // leaves the terrain, probes and streamed page offsets undisturbed.
        enum class Part { World, Landmarks };
        unsigned landmarkVertices{};
        void AppendLandmarks(const Mesh& sites)
        {
            const auto offset = unsigned(vertices.Size());
            for (int i = 0; i < 9; ++i) indices.PopBack();
            for (auto vertex : sites.vertices) vertices.PushBack(vertex);
            for (auto group : sites.groups)
            {
                group.first += offset;
                groups.PushBack(group);
            }
            for (unsigned i = 0; i < sites.indices.Size(); ++i)
                indices.PushBack(sites.indices[i] + (i < sites.vertices.Size() ? offset : 0));
            landmarkVertices = unsigned(sites.vertices.Size());
        }

        explicit Mesh(const Grove &grove, bool voxel, const Route* route = nullptr, Part part = Part::World,
                      bool captureOwners = false)
            : wilderness(!voxel), landscape(grove.Landscape())
        {
            if (captureOwners) Build<true>(grove, voxel, route, part);
            else Build<false>(grove, voxel, route, part);
        }

    private:
        template<bool Capture>
        void Build(const Grove &grove, bool voxel, const Route* route, Part part)
        {
            struct Empty {};
            struct Tagged { NGIN::UInt64 owner{}; };
            struct Triangle : std::conditional_t<Capture, Tagged, Empty>
            {
                Vec3 a, b, c;
                unsigned material, tint, growth, key;
            };
            struct Batch
            {
                NGIN::Containers::Vector<Triangle> triangles;
                NGIN::UInt64 owner{};
            } batch;
            auto& triangles = batch.triangles;
            triangles.Reserve(part == Part::Landmarks ? 8192 : voxel ? 150000 : 300000);
            const auto collect =
                [](void *data, Vec3 a, Vec3 b, Vec3 c, Vec3 rgb, unsigned material, Vec3 growth) {
                    const auto center = (a + b + c) * (1.f / 3.f);
                    const auto cell = [](float x) {
                        return Spread(unsigned(std::clamp((x + 40.f) * 12, 0.f, 1023.f)));
                    };
                    const unsigned tint = Pack(rgb), weights = Pack(growth);
                    const auto key = cell(center.x) | (cell(center.y) << 1) | (cell(center.z) << 2);
                    auto& target = *static_cast<Batch*>(data);
                    Triangle triangle{{}, a, b, c, material, tint, weights, key};
                    if constexpr (Capture) triangle.owner = target.owner;
                    target.triangles.PushBack(triangle);
                };
            if (route && !voxel)
            {
                route->Build(grove, collect, &batch, part == Part::World, Capture ? &batch.owner : nullptr);
                if constexpr (Capture) woodland = route->WoodlandId();
            }
            else grove.BuildGrove(voxel, collect, &batch);
            std::sort(triangles.begin(), triangles.end(), [](const auto &a, const auto &b) { return a.key < b.key; });
            if constexpr (Capture) owners.Reserve(triangles.Size());
            vertices.Reserve(triangles.Size() * 3);
            indices.Reserve(triangles.Size() * 3 + 9);
            for (unsigned first = 0; first < triangles.Size(); first += 64)
            {
                auto low = triangles[first].a, high = low;
                const auto start = unsigned(indices.Size());
                for (unsigned i = first; i < first + 64 && i < triangles.Size(); ++i)
                {
                    const auto &tri = triangles[i];
                    if constexpr (Capture) owners.PushBack(tri.owner);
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
                groups.PushBack({(low + high) * .5f, start, (high - low) * .5f + MotionMargin,
                                 unsigned(indices.Size()) - start});
            }
            for (unsigned index : {0, 1, 2, 0, 1, 2, 2, 1, 3})
                indices.PushBack(index);
        }
    };
}
