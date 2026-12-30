#pragma once

namespace NGIN::Scene
{
    namespace FieldDetail
    {
        inline auto Ease(F32 t) -> F32 { return t * t * (3 - 2 * t); }

        inline auto Disc(F32 x, F32 z, F32 radius, F32 falloff) -> F32
        {
            const F32 d2 = x * x + z * z;
            if (d2 >= radius * radius) return 0;
            if (falloff == 0) return 1;
            return std::min(1.f, (radius - std::sqrt(d2)) / falloff);
        }

        struct Projection
        {
            F32 distance{std::numeric_limits<F32>::infinity()}, height{};
        };

        // The major component advances linearly. Smoothstep on the other
        // component gives editable bends that cannot overshoot either end.
        // River and lake boundaries are polylines. All consumers use the
        // same fixed subdivision independent of camera or page resolution.
        template<class Visit>
        inline void Pieces(const Anchor& a, const Anchor& b, RouteKind kind, Visit&& visit)
        {
            const auto dx = b.x - a.x, dz = b.z - a.z;
            if (kind != RouteKind::Road || dx == 0 || dz == 0)
            {
                visit(a, b);
                return;
            }
            const bool alongX = std::abs(dx) * 2 >= std::abs(dz);
            // Progress measured along the straight chord is monotone and
            // cannot exceed distance travelled. The anchor grade bound
            // therefore holds even at the tightest part of a curved span.
            const F32 xWeight = dx * dx / (dx * dx + dz * dz);
            Anchor p = a;
            constexpr int Steps = 24;
            for (int i = 1; i <= Steps; ++i)
            {
                const F32 t = F32(i) / Steps, e = Ease(t);
                const F32 u = alongX ? t : e, v = alongX ? e : t;
                const Anchor q{i == Steps ? b.id : 0, std::lerp(a.x, b.x, u), std::lerp(a.z, b.z, v),
                               std::lerp(a.y, b.y, std::lerp(v, u, xWeight))};
                visit(p, q);
                p = q;
            }
        }

        inline auto Project(const Route& route, F32 x, F32 z,
                            F32 limit = std::numeric_limits<F32>::infinity()) -> Projection
        {
            Projection result;
            F32 best = limit * limit;
            bool inside = false;
            const bool lake = route.kind == RouteKind::Lake;
            const auto count = route.points.Size();
            if (count < 2) return result;
            for (UIntSize i = 1; i < count + lake; ++i)
            {
                const auto& a = route.points[i - 1];
                const auto& b = route.points[i == count ? 0 : i];
                if (lake && (a.z > z) != (b.z > z) && x < (b.x - a.x) * (z - a.z) / (b.z - a.z) + a.x)
                    inside = !inside;
                if (x + limit < std::min(a.x, b.x) || z + limit < std::min(a.z, b.z) ||
                    x - limit > std::max(a.x, b.x) || z - limit > std::max(a.z, b.z))
                    continue;
                Pieces(a, b, route.kind, [&](const Anchor& p, const Anchor& q) {
                    const F32 dx = q.x - p.x, dz = q.z - p.z, d2 = dx * dx + dz * dz;
                    if (d2 == 0) return;
                    const F32 t = std::clamp(((x - p.x) * dx + (z - p.z) * dz) / d2, 0.f, 1.f);
                    const F32 ex = p.x + t * dx - x, ez = p.z + t * dz - z;
                    const F32 dd = ex * ex + ez * ez;
                    if (dd <= best)
                    {
                        best = dd;
                        result.distance = std::sqrt(dd);
                        result.height = std::lerp(p.y, q.y, t);
                    }
                });
            }
            if (inside) return {0.f, route.points[0].y};
            return result;
        }
    }

    template<class Visit>
    inline void Route::VisitSegments(Visit&& visit) const
    {
        for (UIntSize i = 1; i < points.Size(); ++i)
            FieldDetail::Pieces(points[i - 1], points[i], kind, visit);
        if (kind == RouteKind::Lake && points.Size() > 2)
            visit(points[points.Size() - 1], points[0]);
    }

    inline auto Route::Distance(F32 x, F32 z) const -> F32
    {
        return FieldDetail::Project(*this, x, z).distance;
    }

    inline auto Zone::Evaluate(F32 px, F32 pz, F32* values) const -> F32
    {
        if (ruleVersion != 1) return 0;
        const F32 weight = FieldDetail::Disc(px - x, pz - z, radius, falloff);
        if (!rules.Size()) return weight * density * moisture;
        if (rules.Size() > 32) return 0;
        F32 local[32];
        if (!values) values = local;
        for (UIntSize i = 0; i < rules.Size(); ++i)
        {
            const auto& r = rules[i];
            const auto read = [&](UInt32 source) {
                for (UIntSize j = 0; j < i; ++j)
                    if (rules[j].id == source) return values[j];
                return 0.f;
            };
            F32 result = 0;
            switch (r.op)
            {
                case RuleOp::Constant: result = r.value; break;
                case RuleOp::Density: result = density; break;
                case RuleOp::Moisture: result = moisture; break;
                case RuleOp::Falloff: result = weight; break;
                case RuleOp::Multiply: result = read(r.a) * read(r.b); break;
                case RuleOp::Maximum: result = std::max(read(r.a), read(r.b)); break;
                case RuleOp::Minimum: result = std::min(read(r.a), read(r.b)); break;
                case RuleOp::Invert: result = 1 - read(r.a); break;
                case RuleOp::Threshold: result = read(r.a) >= r.value ? 1.f : 0.f; break;
                case RuleOp::Smoothstep:
                    if (r.value < 1)
                        result = FieldDetail::Ease(std::clamp((read(r.a) - r.value) / (1 - r.value), 0.f, 1.f));
                    break;
            }
            values[i] = result;
        }
        return weight > 0 ? values[rules.Size() - 1] : 0;
    }

    inline void DirectedWorld::Apply(Surface& s, F32 x, F32 z, F32 baseHeight, F32 smoothHeight) const
    {
        for (const auto& layer : sculpts)
        {
            const F32 w = layer.strength * FieldDetail::Ease(
                FieldDetail::Disc(x - layer.x, z - layer.z, layer.radius, layer.radius));
            if (w == 0) continue;
            switch (layer.mode)
            {
                case SculptMode::Raise: s.raise += layer.value * w; break;
                case SculptMode::Flatten: s.raise = std::lerp(s.raise, layer.value - baseHeight, w); break;
                case SculptMode::Smooth:
                case SculptMode::Erode:
                    if (std::isfinite(smoothHeight))
                    {
                        F32 delta = smoothHeight - baseHeight - s.raise;
                        if (layer.mode == SculptMode::Erode)
                            delta = std::min(0.f, delta + std::abs(layer.value));
                        s.raise += w * delta;
                    }
                    break;
                case SculptMode::Soil:
                case SculptMode::Rock:
                case SculptMode::Grass:
                    s.soil = std::lerp(s.soil, F32(layer.mode == SculptMode::Soil), w);
                    s.rock = std::lerp(s.rock, F32(layer.mode == SculptMode::Rock), w);
                    s.grass = std::lerp(s.grass, F32(layer.mode == SculptMode::Grass), w);
                    break;
            }
        }
        const Zone *forest = nullptr, *fern = nullptr;
        for (const auto& area : zones)
        {
            auto& winner = area.fern ? fern : forest;
            if (winner && area.priority < winner->priority) continue;
            const F32 dx = x - area.x, dz = z - area.z;
            if (dx * dx + dz * dz < area.radius * area.radius) winner = &area;
        }
        if (fern)
        {
            s.zone = s.fernZone = fern->id;
            s.moisture = fern->moisture;
            s.score = s.fern = fern->Evaluate(x, z);
        }
        if (forest)
        {
            s.zone = s.forestZone = forest->id;
            s.moisture = forest->moisture;
            s.score = forest->Evaluate(x, z);
            s.biomeWeight = FieldDetail::Disc(x - forest->x, z - forest->z, forest->radius, forest->falloff);
            s.age = std::lerp(1.f, forest->age, s.biomeWeight);
            s.spacing = forest->spacing;
            s.biome = forest->biome;
        }
        // Water establishes the bed first. A conforming crossing raises
        // its centre to a shallow ford. Explicit profiles retain their Y.
        // Order within each group still resolves overlapping edits.
        const auto applyPath = [&](const Route& path) {
            const F32 halfWidth = path.width * .5f, limit = halfWidth + path.shoulder;
            const auto p = FieldDetail::Project(path, x, z, limit);
            if (p.distance > limit) return;
            const F32 weight = p.distance <= halfWidth ? 1.f :
                FieldDetail::Ease((limit - p.distance) / path.shoulder);
            if (weight <= 0) return;
            s.exclude = true;
            s.fern = 0;
            s.route = path.id;
            if (path.kind == RouteKind::Road)
            {
                s.road = std::max(s.road, weight);
                F32 centre = path.conform ? s.raise : p.height - baseHeight;
                if (path.conform && path.crossing && s.water > 0)
                    centre = std::lerp(centre, s.waterHeight - .1f - baseHeight, s.water);
                s.raise = std::lerp(s.raise, centre - p.distance * path.crossfall, weight);
            }
            else
            {
                s.water = std::max(s.water, weight);
                s.waterHeight = p.height;
                const F32 bed = p.height - std::clamp(path.width * .15f, .35f, 4.f);
                s.raise = std::lerp(s.raise, bed - baseHeight, weight);
            }
        };
        for (const auto& path : routes) if (path.kind != RouteKind::Road) applyPath(path);
        for (const auto& path : routes) if (path.kind == RouteKind::Road) applyPath(path);
        for (const auto& p : protections)
        {
            const F32 dx = p.x - x, dz = p.z - z;
            if (dx * dx + dz * dz > p.radius * p.radius) continue;
            s.exclude = true;
            s.fern = 0;
            if (p.fixed) s.raise = 0;
        }
    }
}
