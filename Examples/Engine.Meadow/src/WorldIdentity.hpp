#pragma once

#include "WorldArchive.hpp"
#include <NGIN/Scene/Landscape.hpp>

namespace Meadow::Archive
{
    // Local projections can omit a referenced object if its footprint
    // is remote. Hash the evaluated inputs directly instead of serializing
    // an invalid partial scene document. Preserve order and every field.
    [[nodiscard]] inline auto Fingerprint(const NGIN::Scene::Landscape& landscape, Digest assets, int x, int z, bool horizon) -> Digest
    {
        const auto& w = landscape.world;
        Bytes b;
        Append(b, Format, Producer, assets, x, z, unsigned(horizon), w.id, w.seed, unsigned(w.base), w.relief);
        Append(b, unsigned(landscape.strokes.Size()));
        for (const auto& s : landscape.strokes)
            Append(b, s.x, s.z, s.radius, s.raise, s.cover, unsigned(s.exclude), unsigned(s.biome));
        Append(b, unsigned(landscape.trees.Size()));
        for (const auto& t : landscape.trees)
            Append(b, t.id, t.x, t.z, unsigned(t.species), t.scale, t.appearance);
        Append(b, unsigned(w.sculpts.Size()));
        for (const auto& s : w.sculpts)
            Append(b, s.id, unsigned(s.mode), s.x, s.z, s.radius, s.value, s.strength);
        Append(b, unsigned(w.routes.Size()));
        for (const auto& r : w.routes)
        {
            Append(b, r.id, unsigned(r.kind), r.width, r.shoulder, r.grade, r.crossfall, unsigned(r.conform),
                   unsigned(r.crossing), r.outlet, unsigned(r.points.Size()));
            for (const auto& a : r.points)
                Append(b, a.id, a.x, a.z, a.y);
        }
        Append(b, unsigned(w.zones.Size()));
        for (const auto& zone : w.zones)
        {
            Append(b, zone.id, unsigned(zone.biome), zone.x, zone.z, zone.radius, zone.falloff, zone.density,
                   zone.moisture, zone.age, zone.priority, zone.spacing, unsigned(zone.fern), zone.ruleVersion,
                   unsigned(zone.rules.Size()));
            for (const auto& r : zone.rules)
                Append(b, r.id, unsigned(r.op), r.a, r.b, r.value);
        }
        Append(b, unsigned(w.protections.Size()));
        for (const auto& p : w.protections)
            Append(b, p.id, p.x, p.z, p.radius, unsigned(p.fixed));
        Append(b, unsigned(w.suppressions.Size()));
        for (const auto& s : w.suppressions)
            Append(b, s.x, s.z, s.slot, s.tree);
        return Hash(b);
    }
}
