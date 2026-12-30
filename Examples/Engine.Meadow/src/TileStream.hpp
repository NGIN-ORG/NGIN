#pragma once

#include "Tile.hpp"
#include "Canopy.hpp"
#include "TileMesh.hpp"
#include "Basin.hpp"
#include <array>
#include <functional>
#include <memory>
#include <span>

namespace Meadow
{
    class BakedWorld;

    enum class LandscapeSize
    {
        Sector,
        Reach,
        Stress
    };

    struct StreamSettings
    {
        LandscapeSize size{LandscapeSize::Sector};
        CrownMode crowns{CrownMode::Cluster};
        unsigned budgetMiB{768};
        float detail{1};
        bool mesh{}, cold{};
        bool authored{}, temporal{true};
        unsigned textureMiB{164};
        float grass{1.f};
        bool chapel{};
        bool reactive{true};
        bool leafAA{};
        unsigned historyView{};
        std::shared_ptr<const BakedWorld> baked;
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

        [[nodiscard]] auto Bytes() const -> std::uint64_t;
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

    class TileStream
    {
      public:
        using Install = std::function<std::unique_ptr<TileStorage>(const TilePayload&)>;
        explicit TileStream(StreamSettings settings);
        ~TileStream();
        // Compare geometry inputs only. Workers retain an immutable snapshot.
        auto SetLandscape(const NGIN::Scene::Landscape& edits) -> bool;
        auto Landscape() const -> std::shared_ptr<const NGIN::Scene::Landscape>;
        // Last submitted terrain recipe, at rest. Unit ray in world space.
        [[nodiscard]] auto PickTree(const std::array<double, 3>& origin, const std::array<double, 3>& direction,
                                    std::array<double, 3>& position) const -> std::uint64_t;
        // Wait-free selection. A parent is always retained when children
        // are absent. First arrival and camera cuts may settle explicitly.
        auto Step(std::span<const StreamEye> views, float dt, const Install& install, bool settle) -> bool;
        // For explicit settlement only. Normal interactive traversal never waits.
        void WaitForPage();
        auto Draws() const -> std::span<const TileView>;
        auto Stats() const -> StreamStats;
        auto Capacity() const -> unsigned;

      private:
        struct Impl;
        std::unique_ptr<Impl> m_impl;
    };
} // namespace Meadow
