#pragma once

#include <NGIN/Scene/Landscape.hpp>
#include <cmath>

namespace Forest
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

    auto Trail(float z) -> float;
    auto River(float x) -> float;
    auto ChannelZ(float x, float z) -> float;
    auto Waterline(float x) -> float;
    auto Height(float x, float z, const NGIN::Scene::Landscape& landscape) noexcept -> float;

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

    // Independent of the mutable voxel field. Safe to evaluate off thread.
    auto Grow(Cell cell, bool detailed, TriangleSink sink, void* context,
              const NGIN::Scene::Landscape& landscape = {}, bool includeFringe = false, bool horizon = false) -> Population;

    void PlantedTree(const NGIN::Scene::TreePlacement& tree, const NGIN::Scene::Landscape& landscape,
                     TriangleSink sink, void* context, bool horizon = false);

    class Grove
    {
    public:
        explicit Grove(const NGIN::Scene::Landscape& landscape = {});
        [[nodiscard]] auto Landscape() const -> const NGIN::Scene::Landscape& { return m_landscape; }
        void BuildGrove(bool voxel, TriangleSink sink, void* context) const;
        [[nodiscard]] auto Ground(float x, float z, bool voxel = false) const -> float;

        // Edit the first occupied block on a ray, or place on its entering face.
        auto EditVoxel(Vec3 eye, Vec3 direction, bool place) -> bool;
        auto Undo() -> bool;
        auto Redo() -> bool;
        void ResetVoxels();

    private:
        static constexpr int Width = 96, Height = 48, History = 512;
        NGIN::Scene::Landscape m_landscape;
        struct Change
        {
            int index;
            unsigned char before, after;
        };
        unsigned char m_blocks[Width * Height * Width];
        Change m_edits[History]{};
        int m_cursor = 0, m_count = 0;

        static auto Index(int x, int y, int z) -> int;
        auto Block(int x, int y, int z) const -> unsigned char;
    };
}
