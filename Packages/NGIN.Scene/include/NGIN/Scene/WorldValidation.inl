#pragma once

namespace NGIN::Scene
{
    namespace FieldDetail
    {
        template<class Items>
        inline auto Unique(const Items& items) -> bool
        {
            Containers::Vector<UInt64> ids;
            ids.Reserve(items.Size());
            for (const auto& item : items)
            {
                if (!item.id) return false;
                ids.PushBack(item.id);
            }
            if (ids.Size() < 2) return true;
            std::ranges::sort(ids);
            return std::ranges::adjacent_find(ids) == ids.end();
        }

        inline auto Coordinate(F32 x, F32 z) -> bool
        {
            return std::abs(x) <= 1536 && std::abs(z) <= 2560;
        }

        inline auto ValidZone(const Zone& zone) -> bool
        {
            if (!(Coordinate(zone.x, zone.z) && zone.biome <= Biome::Autumn &&
                  zone.radius >= .05f && zone.radius <= 4096 && zone.falloff >= 0 && zone.falloff <= zone.radius &&
                  zone.density >= 0 && zone.density <= 1 && zone.moisture >= 0 && zone.moisture <= 1 &&
                  zone.age >= .25f && zone.age <= 2.5f && zone.spacing >= 0 && zone.spacing <= 3 &&
                  zone.priority >= -4096 && zone.priority <= 4096 && zone.rules.Size() <= 32 && Unique(zone.rules)))
                return false;
            for (UIntSize i = 0; i < zone.rules.Size(); ++i)
            {
                const auto& rule = zone.rules[i];
                const auto earlier = [&](UInt32 ref) {
                    for (UIntSize j = 0; j < i; ++j) if (zone.rules[j].id == ref) return true;
                    return false;
                };
                const bool unary = rule.op == RuleOp::Invert || rule.op == RuleOp::Threshold ||
                                   rule.op == RuleOp::Smoothstep;
                const bool binary = rule.op >= RuleOp::Multiply && rule.op <= RuleOp::Minimum;
                if (!(rule.op <= RuleOp::Smoothstep && rule.value >= 0 && rule.value <= 1 &&
                      (rule.op != RuleOp::Smoothstep || rule.value < 1) &&
                      ((unary || binary) ? earlier(rule.a) : !rule.a) && (binary ? earlier(rule.b) : !rule.b)))
                    return false;
            }
            return true;
        }

        inline auto SegmentsMeet(const Anchor& a, const Anchor& b, const Anchor& c, const Anchor& d) -> bool
        {
            if (std::min(a.x, b.x) > std::max(c.x, d.x) || std::min(c.x, d.x) > std::max(a.x, b.x) ||
                std::min(a.z, b.z) > std::max(c.z, d.z) || std::min(c.z, d.z) > std::max(a.z, b.z))
                return false;
            const auto side = [](const Anchor& p, const Anchor& q, const Anchor& r) {
                return (F64(q.x) - p.x) * (F64(r.z) - p.z) - (F64(q.z) - p.z) * (F64(r.x) - p.x);
            };
            return side(a, b, c) * side(a, b, d) <= 0 && side(c, d, a) * side(c, d, b) <= 0;
        }

        inline auto RouteError(const Route& route) -> std::string_view
        {
            const auto& points = route.points;
            const bool road = route.kind == RouteKind::Road, lake = route.kind == RouteKind::Lake;
            if (!(route.kind <= RouteKind::Lake && route.width >= .25f && route.width <= 256 &&
                  route.shoulder >= 0 && route.shoulder <= 128 && route.grade >= 0 && route.grade <= 2 &&
                  std::abs(route.crossfall) <= .5f && points.Size() >= (lake ? 3 : 2) && points.Size() <= 128 &&
                  Unique(points) && (!road || !route.outlet)))
                return "Invalid route profile or anchor IDs";
            F64 area = 0;
            for (UIntSize i = 0; i < points.Size(); ++i)
            {
                const auto& b = points[i];
                if (!(Coordinate(b.x, b.z) && std::abs(b.y) <= 4096)) return "Anchor outside world bounds";
                if (!lake && !i) continue;
                const auto& a = points[i ? i - 1 : points.Size() - 1];
                const auto span = std::hypot(b.x - a.x, b.z - a.z);
                if (span < .05f) return "Adjacent anchors must be distinct";
                if (road && !route.conform && std::abs(b.y - a.y) > span * route.grade)
                    return "Road exceeds its grade limit";
                if (route.kind == RouteKind::River && b.y > a.y)
                    return "River must descend towards its outlet";
                if (lake && b.y != a.y) return "Lake surface must be level";
                if (lake)
                    for (UIntSize j = i + 2; j < points.Size(); ++j)
                    {
                        if (!i && j == points.Size() - 1) continue; // Shared end of the closing edge.
                        if (SegmentsMeet(a, b, points[j - 1], points[j])) return "Lake boundary crosses itself";
                    }
                area += F64(a.x) * b.z - F64(b.x) * a.z;
            }
            if (lake && std::abs(area) < .01) return "Lake must enclose a surface";
            return {};
        }

        // The closest points on two non-intersecting planar segments must
        // include an endpoint. Also check for a crossing between samples.
        inline auto Crosses(const Route& road, const Route& water) -> bool
        {
            const auto limit = (road.width + water.width) * .5f;
            // All interpolated points lie in their anchor bounds. Disjoint
            // spans need no tessellation, even on a long water network.
            const auto x = std::ranges::minmax(water.points, {}, &Anchor::x);
            const auto z = std::ranges::minmax(water.points, {}, &Anchor::z);
            for (const auto& a : water.points)
                if (Project(road, a.x, a.z, limit).distance < limit) return true;
            const auto edgeCount = water.points.Size() - (water.kind == RouteKind::Lake ? 0 : 1);
            for (UIntSize i = 1; i < road.points.Size(); ++i)
            {
                const auto& p = road.points[i - 1];
                const auto& q = road.points[i];
                if (std::max(p.x, q.x) + limit < x.min.x || std::min(p.x, q.x) - limit > x.max.x ||
                    std::max(p.z, q.z) + limit < z.min.z || std::min(p.z, q.z) - limit > z.max.z)
                    continue;
                if (Project(water, p.x, p.z, limit).distance < limit) return true;
                bool overlap = false;
                Pieces(p, q, road.kind, [&](const Anchor& a, const Anchor& b) {
                    if (overlap || Project(water, b.x, b.z, limit).distance < limit)
                    {
                        overlap = true;
                        return;
                    }
                    for (UIntSize j = 0; j < edgeCount; ++j)
                    {
                        const auto& c = water.points[j];
                        const auto& d = water.points[(j + 1) % water.points.Size()];
                        if (SegmentsMeet(a, b, c, d))
                        {
                            overlap = true;
                            return;
                        }
                    }
                });
                if (overlap) return true;
            }
            return false;
        }
    }

    inline auto DirectedWorld::Diagnostic() const -> std::string_view
    {
        if (!id) return *this == DirectedWorld{} ? "" : "A directed world needs a nonzero ID";
        if (!(base <= BaseTerrain::Level && relief >= 0 && relief <= 8 && sculpts.Size() <= 1024 &&
              zones.Size() <= 128 && routes.Size() <= 128 && protections.Size() <= 256 && suppressions.Size() <= 4096))
            return "Invalid terrain parameters or too many layers";
        if (!FieldDetail::Unique(sculpts) || !FieldDetail::Unique(routes) || !FieldDetail::Unique(zones))
            return "Missing or duplicate layer ID";
        for (const auto& s : sculpts)
            if (!(FieldDetail::Coordinate(s.x, s.z) && s.mode <= SculptMode::Grass && s.radius >= .05f &&
                  s.radius <= 4096 && std::abs(s.value) <= 4096 && s.strength >= 0 && s.strength <= 1))
                return "Invalid sculpt layer";
        for (const auto& z : zones)
        {
            if (z.ruleVersion != 1) return "Unsupported habitat rule version";
            if (!FieldDetail::ValidZone(z))
                return "Invalid habitat or rule graph. Inputs must reference earlier nodes";
        }
        for (UIntSize i = 0; i < protections.Size(); ++i)
        {
            const auto& a = protections[i];
            if (!(a.id && FieldDetail::Coordinate(a.x, a.z) && a.radius >= .05f && a.radius <= 4096))
                return "Invalid protected landmark";
            for (UIntSize j = 0; j < i; ++j)
                if (protections[j].id == a.id && protections[j].fixed == a.fixed)
                    return "Duplicate protected landmark";
        }
        UIntSize anchors = 0;
        for (const auto& route : routes)
        {
            if ((anchors += route.points.Size()) > 1024) return "More than 1024 route anchors";
            if (auto error = FieldDetail::RouteError(route); !error.empty()) return error;
            for (const auto& p : protections)
                if (Clearance(route, p) < 0) return "Route overlaps a protected landmark";
        }
        for (const auto& route : routes)
        {
            if (route.kind == RouteKind::Road && !route.crossing)
                for (const auto& water : routes)
                    if (water.kind != RouteKind::Road && FieldDetail::Crosses(route, water))
                        return "Road crosses water without a crossing decision";
            auto source = &route;
            for (UIntSize hops = 0; source->outlet; ++hops)
            {
                if (hops >= routes.Size()) return "Drainage cycle";
                const auto target = std::ranges::find(routes, source->outlet, &Route::id);
                if (target == routes.end() || target->kind == RouteKind::Road) return "Missing water outlet";
                const auto& terminal = source->points[source->points.Size() - 1];
                const auto join = FieldDetail::Project(*target, terminal.x, terminal.z);
                if (join.distance > target->width * .5f || terminal.y < join.height)
                    return "Water outlet must join a connected reach at or below its elevation";
                source = &*target;
            }
        }
        if (suppressions.Size())
        {
            Containers::Vector<SiteAddress> keys;
            Containers::Vector<UInt64> replacements;
            keys.Reserve(suppressions.Size());
            for (const auto& s : suppressions)
            {
                if (!(s.x >= -384 && s.x < 384 && s.z >= -640 && s.z < 640))
                    return "Suppressed site outside world bounds";
                keys.PushBack(SiteAddress::Canopy(id, s.x, s.z, s.slot));
                if (s.tree) replacements.PushBack(s.tree);
            }
            std::ranges::sort(keys);
            if (std::ranges::adjacent_find(keys) != keys.end()) return "Duplicate suppression";
            if (replacements.Size() > 1)
            {
                std::ranges::sort(replacements);
                if (std::ranges::adjacent_find(replacements) != replacements.end())
                    return "Duplicate promoted tree";
            }
        }
        return {};
    }
}
