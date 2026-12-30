#pragma once

#include <NGIN/Renderer/Woodland/Types.hpp>

namespace Forest
{
    using namespace NGIN::Renderer::Woodland;

    auto Trail(float z) -> float;
    auto River(float x) -> float;
    auto ChannelZ(float x, float z) -> float;
    auto Waterline(float x) -> float;
    auto Height(float x, float z, const NGIN::Scene::Landscape& landscape) noexcept -> float;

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
