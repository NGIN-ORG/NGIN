#pragma once

#include <NGIN/Scene/Landscape.hpp>
#include <NGIN/Scene/Site.hpp>
#include <string_view>

namespace NGIN::Scene
{
    struct PlacementDecision
    {
        SiteCandidate site{};
        Tree species{};
        float scale{1}, probability{};
        bool accepted{};
        std::string_view reason{};
    };

    // Horizontal occupancy is independent of page residency. Resolve the
    // triangle underneath a winning stem only when materializing its pose.
    [[nodiscard]] inline auto EvaluateSite(const Landscape& landscape, int i, int j) -> PlacementDecision
    {
        const auto& world = landscape.world;
        const auto address = SiteAddress::Canopy(world.id, i, j);
        const auto site = CanopySite(address, world.seed);
        auto evaluate = [&](SiteAddress a, SiteCandidate point, float& spacing) {
            PlacementDecision d{point};
            if (!world.id || a.x < -384 || a.x >= 384 || a.z < -640 || a.z >= 640)
                d.reason = "outside directed world";
            else if (world.Suppressed(a.x, a.z))
                d.reason = "suppressed";
            else
            {
                const auto e = landscape.Sample(point.x, point.z);
                if (e.exclude)
                {
                    d.reason = e.road > 0 ? "road" : e.water > 0 ? "water" : "protected or excluded";
                    return d;
                }
                const float grove = std::sin(point.x * .053f + point.z * .021f) +
                                    std::sin(point.z * .081f - point.x * .017f) +
                                    .48f * std::sin((point.z + point.x) * .19f);
                const float natural = std::clamp(.42f + .37f * grove, 0.f, .92f);
                const float target = e.biome == Biome::Meadow ? 0.f : e.forestZone ? e.score : .82f;
                d.probability = std::clamp(e.cover * std::lerp(natural, target, e.biomeWeight), 0.f, 1.f);
                d.scale = std::clamp(e.age, .25f, 2.5f);
                const auto type = e.biomeWeight >= point.species ? e.biome : Biome::Natural;
                d.species = type == Biome::Autumn ? Tree::Maple : type == Biome::Spruce ? Tree::Spruce :
                            type == Biome::Birch ? Tree::Birch : point.species < .025f ? Tree::Maple :
                            point.species < .28f ? Tree::Spruce : Tree::Birch;
                spacing = e.spacing;
                d.accepted = point.chance < d.probability;
                d.reason = d.accepted ? "accepted" : e.biome == Biome::Meadow ? "clearing" : "density";
            }
            return d;
        };
        float spacing{};
        auto decision = evaluate(address, site, spacing);
        if (decision.accepted && !WinsSpacing(address, world.seed, site, spacing, [&](auto a, auto p) {
                float unused{};
                return evaluate(a, p, unused).accepted;
            }))
        {
            decision.accepted = false;
            decision.reason = "spacing";
        }
        return decision;
    }
}
