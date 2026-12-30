#pragma once

#include <NGIN/Renderer/Lighting.hpp>
#include <vector>

namespace NGIN::Renderer
{
    // The persistent world key is independent of the light's source-local
    // scene ID. Distinct cells may legitimately have the same source IDs.
    struct WorldLight
    {
        std::uint64_t key;
        Scene::Light light;
    };

    struct LightStreamBudget
    {
        unsigned capacity{Scene::MaxLights};
        unsigned nodeTests{4096}, lightTests{4096};
        float retention{1.2f}; // Multiplicative score bonus for the previous set.
    };

    struct LightStreamStats
    {
        unsigned indexed{}, nodeTests{}, lightTests{}, eligible{}, retained{};
        unsigned overflow{};  // Tested, intersecting sources outside capacity.
        unsigned unvisited{}; // Bounded work left this many sources unresolved.
    };

    // Own one selection per view. Reuse across frames and index replacements.
    // The two spans have matching indices and last until the next query.
    class ActiveLights
    {
      public:
        [[nodiscard]] auto Lights() const noexcept -> std::span<const Scene::Light> { return m_lights; }
        [[nodiscard]] auto Keys() const noexcept -> std::span<const std::uint64_t> { return m_keys; }

      private:
        friend class LightStream;
        struct Rank
        {
            double score;
            std::uint64_t key;
            unsigned index;
        };
        std::vector<Rank> m_queue, m_candidates;
        std::vector<Scene::Light> m_lights;
        std::vector<std::uint64_t> m_keys;
        unsigned m_nextId{1};
    };

    // A read-only BVH of a world snapshot. Build once as content changes,
    // then query from any number of views with independent ActiveLights.
    class LightStream
    {
      public:
        explicit LightStream(std::span<const WorldLight> world);
        [[nodiscard]] auto Camera(ActiveLights& active, const LightView& view, float radius,
                                  LightStreamBudget budget = {}) const -> LightStreamStats;
        [[nodiscard]] auto Region(ActiveLights& active, std::array<float, 3> center, float radius,
                                  LightStreamBudget budget = {}) const -> LightStreamStats;

      private:
        using Point = std::array<float, 3>;
        struct Node
        {
            Point low, high;
            float range{}, power{};
            unsigned begin{}, end{}, left{}, right{};
        };

        std::vector<WorldLight> m_sources;
        std::vector<Node> m_nodes;
        auto Build(unsigned begin, unsigned end) -> unsigned;
        auto Query(ActiveLights& active, Point center, float radius, const LightView* camera,
                   LightStreamBudget budget) const -> LightStreamStats;
    };
}
