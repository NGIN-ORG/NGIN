#pragma once

#include "Frame.hpp"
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
        void Build(const Grove& grove, TriangleSink sink, void* context) const;
        static void BuildSite(Site site, const Grove& grove, TriangleSink sink, void* context);
        [[nodiscard]] auto Floor(float x, float z, float terrain) const -> float;
        [[nodiscard]] auto Lights() const -> const std::array<LanternLight, 3>& { return m_lights; }
        [[nodiscard]] auto Landscape() const -> const NGIN::Scene::Landscape& { return m_landscape; }

    private:
        NGIN::World::Snapshot m_sites;
        NGIN::Scene::Landscape m_landscape;
        std::array<LanternLight, 3> m_lights{};
        struct Walkway
        {
            NGIN::Math::AffineMatrix3D inverse;
            double height;
        };
        NGIN::Containers::Vector<Walkway> m_walkways;
    };
}
