#pragma once

#include <NGIN/Scene/Landscape.hpp>
#include <cmath>

namespace NGIN::Renderer::Woodland
{
    // XYZ values and RGB tints share the renderer's three-float wire format.
    struct Vec3
    {
        float x, y, z;
    };

    constexpr auto operator+(Vec3 a, Vec3 b) -> Vec3 { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
    constexpr auto operator-(Vec3 a, Vec3 b) -> Vec3 { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
    constexpr auto operator*(Vec3 a, float b) -> Vec3 { return {a.x * b, a.y * b, a.z * b}; }

    constexpr auto Cross(Vec3 a, Vec3 b) -> Vec3
    {
        return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
    }

    inline auto Unit(Vec3 a) -> Vec3
    {
        const float length = std::sqrt(a.x * a.x + a.y * a.y + a.z * a.z);
        return length > 0.f ? a * (1.f / length) : Vec3{};
    }

    // Growth stores one root-to-tip weight for each corner of the triangle.
    using TriangleSink = void (*)(void* context, Vec3 a, Vec3 b, Vec3 c, Vec3 srgb, unsigned material, Vec3 growth);

    struct Cell
    {
        int x{}, z{};
        static constexpr int Side = 16, Radius = 32;
        auto operator==(const Cell&) const -> bool = default;
        [[nodiscard]] auto Within() const -> bool
        {
            return x >= -Radius && x < Radius && z >= -Radius && z < Radius;
        }
        // The middle four-by-four cells belong to the hand-authored route.
        [[nodiscard]] auto Wild() const -> bool
        {
            return Within() && (x < -2 || x >= 2 || z < -2 || z >= 2);
        }
    };

    struct Population
    {
        unsigned trees{}, clumps{};
    };

    // High bits of an additive detail material encode its shared root on
    // a 1/16 m lattice. Every vertex must be within 8 m of that root.
    constexpr unsigned Detail = 0x80;
    constexpr unsigned SurfaceMask = Detail - 1;
    inline auto DetailRoot(Vec3 p) -> unsigned
    {
        const auto axis = [](float v) { return unsigned(int(std::round(v * 16))) & 255; };
        return Detail | axis(p.x) << 8 | axis(p.y) << 16 | axis(p.z) << 24;
    }

    struct Residency
    {
        unsigned active{}, refined{}, trees{}, clumps{}, triangles{}, pending{}, stale{}, uploaded{};
        unsigned peakActive{}, peakUpload{}, missed{};
        unsigned long long totalBytes{}, arenaBytes{};
        unsigned workers{}, stagingBytes{}, peakPending{}, maxRequestFrames{};
        unsigned coldCuts{}, preparedCuts{};
        unsigned long long preparedBytes{};
    };

    // Called on worker threads with the immutable landscape snapshot.
    using CellGenerator = Population (*)(Cell, bool, TriangleSink, void*, const NGIN::Scene::Landscape&, bool, bool);
}
