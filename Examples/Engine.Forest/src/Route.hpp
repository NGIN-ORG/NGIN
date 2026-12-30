#pragma once

#include "Grove.hpp"
#include <NGIN/Renderer/Woodland/Frame.hpp>
#include <NGIN/World/World.hpp>
#include <array>

namespace Forest
{
    // IDs in briar.scene.json and the editor's generated mesh pack.
    enum Site : unsigned { Woodland = 3900, Gate, Crossing, Lantern, Shrine, Brook };
    enum Finish : unsigned { Timber = 9, Bronze, Luminous, Water, FernLeaf, Needles, Masonry };

    auto Deck(float z) -> float;

    class Route
    {
    public:
        explicit Route(const char* path);
        Route(const NGIN::World::Snapshot& snapshot, const NGIN::Scene::Landscape& landscape);
        // When supplied, source receives the owning object ID before each batch.
        void Build(const Grove& grove, TriangleSink sink, void* context, bool includeWoodland = true,
                   NGIN::UInt64* source = nullptr) const;
        static void BuildSite(Site site, const Grove& grove, TriangleSink sink, void* context);
        [[nodiscard]] auto Floor(float x, float z, float terrain) const -> float;
        [[nodiscard]] auto Lights() const -> const Lanterns& { return m_lights; }
        [[nodiscard]] auto WoodlandId() const -> NGIN::UInt64
        {
            for (const auto& site : m_sites.objects)
                if (site.mesh.value == Woodland) return site.id;
            return 0;
        }
        [[nodiscard]] auto BrookSamples() const -> std::span<const Vec3>
        {
            return {m_brook.begin(), m_brook.Size()};
        }
        [[nodiscard]] auto Landscape() const -> const NGIN::Scene::Landscape& { return m_landscape; }

    private:
        void Place();
        NGIN::World::Snapshot m_sites;
        NGIN::Scene::Landscape m_landscape;
        Lanterns m_lights{};
        NGIN::Containers::Vector<Vec3> m_brook;
        struct Walkway
        {
            NGIN::Math::AffineMatrix3D inverse;
            double height;
        };
        NGIN::Containers::Vector<Walkway> m_walkways;
    };
}
