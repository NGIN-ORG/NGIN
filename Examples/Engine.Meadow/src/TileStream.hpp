#pragma once

#include <NGIN/Renderer/Terrain/Tile.hpp>
#include "Canopy.hpp"
#include <NGIN/Renderer/Terrain/TileMesh.hpp>
#include "Basin.hpp"
#include <array>
#include <functional>
#include <memory>
#include <span>

namespace Meadow
{
    using namespace NGIN::Renderer::Terrain;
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

    class TileStream final : public TileProvider
    {
      public:
        explicit TileStream(StreamSettings settings);
        ~TileStream() override;
        // Compare geometry inputs only. Workers retain an immutable snapshot.
        auto SetLandscape(const NGIN::Scene::Landscape& edits) -> bool override;
        auto Landscape() const -> std::shared_ptr<const NGIN::Scene::Landscape> override;
        // Last submitted terrain recipe, at rest. Unit ray in world space.
        [[nodiscard]] auto PickTree(const std::array<double, 3>& origin, const std::array<double, 3>& direction,
                                    std::array<double, 3>& position) const -> std::uint64_t override;
        // Wait-free selection. A parent is always retained when children
        // are absent. First arrival and camera cuts may settle explicitly.
        auto Step(std::span<const StreamEye> views, float dt, const Install& install, bool settle) -> bool override;
        // For explicit settlement only. Normal interactive traversal never waits.
        void WaitForPage() override;
        auto Draws() const -> std::span<const TileView> override;
        auto Stats() const -> StreamStats override;
        auto Capacity() const -> unsigned override;

      private:
        struct Impl;
        std::unique_ptr<Impl> m_impl;
    };
} // namespace Meadow
