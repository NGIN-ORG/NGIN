#pragma once

#include "TileMesh.hpp"
#include "Radiance.hpp"
#include <NGIN/Scene/Landscape.hpp>
#include <functional>
#include <memory>

namespace NGIN::Renderer::Terrain
{
    struct GrassSample
    {
        float height, density;
    };

    // Row-major [z][x] at tile.size / 32 m intervals, including both edges.
    // Use the terrain diagonal (0,0) to (1,1) for sub-cell interpolation.
    // Cells over unsupported river ledges have zero density on coarse tiles.
    struct GrassGrid
    {
        GrassSample samples[33][33];
    };

    struct CanopyStats
    {
        unsigned individual{}; // Explicit stems, not instances of a group proxy.
        unsigned proxies{};    // Groups or occupied voxels, not their source population.
    };

    struct StreamEye
    {
        std::array<float, 3> eye;
        float pixelsPerRadian;
    };

    struct TilePayload
    {
        std::vector<TileVertex> vertices;
        std::vector<unsigned> indices;
        TileMesh mesh;
        std::unique_ptr<GrassGrid> grass;
        Tile area{};
        std::array<float, 3> center{}, half{};
        unsigned stems{};
        CanopyStats canopy{};
        bool water{};

        [[nodiscard]] auto Bytes() const -> std::uint64_t
        {
            return vertices.size() * sizeof(TileVertex) + (indices.size() + mesh.words.size()) * sizeof(unsigned) +
                   (grass ? sizeof(GrassGrid) : 0);
        }
    };

    // The stream controls residency. The graphics backend retains submitted
    // resources through its own fences when a page leaves this set.
    struct TileStorage
    {
        virtual ~TileStorage() = default;
    };

    struct TileView
    {
        const TileStorage* storage;
        unsigned index;
        float lower, upper;
        unsigned level;
        float error;
    };

    struct StreamStats
    {
        std::uint64_t revision{};
        std::uint64_t surfaceBytes{}, grassTriangles{};
        std::uint64_t resident{}, peak{}, uploaded{}, peakUpload{}, draws{}, submitted{};
        unsigned pending{}, peakPending{}, loads{}, evictions{}, stale{}, denied{}, transitions{}, selected{},
            logical{}, pages{}, individual{}, proxies{}, fallback{}, peakFallback{}, meshGroups{}, visible{};
        std::array<unsigned, 6> levels{};
    };

    // The host chooses how to generate or load tiles. The provider owns their GPU storage.
    class TileProvider
    {
      public:
        using Install = std::function<std::unique_ptr<TileStorage>(const TilePayload&)>;
        virtual ~TileProvider() = default;
        // Compare geometry inputs only. Workers retain an immutable snapshot.
        virtual auto SetLandscape(const NGIN::Scene::Landscape& edits) -> bool = 0;
        virtual auto Landscape() const -> std::shared_ptr<const NGIN::Scene::Landscape> = 0;
        // Last submitted terrain recipe, at rest. Unit ray in world space.
        [[nodiscard]] virtual auto PickTree(const std::array<double, 3>& origin, const std::array<double, 3>& direction,
                                    std::array<double, 3>& position) const -> std::uint64_t = 0;
        // Wait-free selection. A parent is always retained when children
        // are absent. First arrival and camera cuts may settle explicitly.
        virtual auto Step(std::span<const StreamEye> views, float dt, const Install& install, bool settle) -> bool = 0;
        // For explicit settlement only. Normal interactive traversal never waits.
        virtual void WaitForPage() = 0;
        virtual auto Draws() const -> std::span<const TileView> = 0;
        virtual auto Stats() const -> StreamStats = 0;
        virtual auto Capacity() const -> unsigned = 0;

    };

    // The occluder function may run on a worker and outlive a view. Capture immutable inputs by value.
    using Occluders = std::function<void(const Tile&, Geometry*, CanopyGrid&, const NGIN::Scene::Landscape*)>;
    struct StreamConfig
    {
        bool mesh{}, cold{}, authored{}, temporal{true};
        unsigned textureMiB{164};
        float grass{1.f};
        bool dynamicArchitecture{}, reactive{true}, leafAA{};
        unsigned historyView{};
        Occluders occluders;
    };
}
