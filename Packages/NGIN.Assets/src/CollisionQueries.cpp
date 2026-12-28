#include <NGIN/Assets/Collision.hpp>

#include <algorithm>
#include <array>
#include <cmath>

namespace NGIN::Assets
{
    namespace
    {
        using Math::Vector3F;
        using V = Math::Vector3D;
        using Math::Dot;
        using Math::Cross;
        using Math::Length;
        using Math::LengthSquared;

        auto Finite(V v) -> bool
        {
            return std::isfinite(v.X()) && std::isfinite(v.Y()) && std::isfinite(v.Z());
        }

        auto Unit(V vector, V fallback = V{0,1,0}) -> V
        {
            const auto length = Length(vector);
            return length > 0 ? vector / length : fallback;
        }

        struct Closest
        {
            V player, obstacle;
            auto Separation() const -> V { return player - obstacle; }

            void Consider(Closest other)
            {
                if (LengthSquared(other.Separation()) < LengthSquared(Separation())) *this = other;
            }
        };

        // The constrained minimum of the two segment parameters is either
        // inside their unit square or on one of its four sides.
        auto ToSegment(V p, V a, V b) -> V
        {
            const auto ab = b - a;
            const auto d = LengthSquared(ab);
            return d == 0 ? a : a + ab * std::clamp(Dot(p - a, ab) / d, 0., 1.);
        }

        auto Segments(V a, V b, V c, V d) -> Closest
        {
            const auto u = b - a, v = d - c, w = c - a;
            const auto n = Cross(u, v);
            const auto denom = LengthSquared(n);
            if (denom > 0)
            {
                const auto t = Dot(Cross(w, v), n) / denom, s = Dot(Cross(w, u), n) / denom;
                if (t >= 0 && t <= 1 && s >= 0 && s <= 1) return {a + u*t, c + v*s};
            }
            Closest pair{a, ToSegment(a, c, d)};
            pair.Consider({b, ToSegment(b, c, d)});
            pair.Consider({ToSegment(c, a, b), c});
            pair.Consider({ToSegment(d, a, b), d});
            return pair;
        }

        auto Triangle(V a, V b, V p, V q, V r, V normal) -> Closest
        {
            const auto inside = [&](V x) {
                return Dot(Cross(q-p, x-p), normal) >= 0 && Dot(Cross(r-q, x-q), normal) >= 0 &&
                       Dot(Cross(p-r, x-r), normal) >= 0;
            };
            const auto h0 = Dot(a-p, normal), h1 = Dot(b-p, normal);
            if ((h0 < 0 && h1 > 0) || (h0 > 0 && h1 < 0))
            {
                const auto x = a + (b-a) * (h0 / (h0-h1));
                if (inside(x)) return {x,x};
            }
            Closest pair = Segments(a,b,p,q);
            pair.Consider(Segments(a,b,q,r));
            pair.Consider(Segments(a,b,r,p));
            if (inside(a)) pair.Consider({a, a-normal*h0});
            if (inside(b)) pair.Consider({b, b-normal*h1});
            return pair;
        }

        struct Sweep
        {
            V a, b, delta;
            double radius;
            CollisionQuery hit{};

            auto Culled(V lo, V hi) const -> bool
            {
                for (UIntSize i = 0; i != 3; ++i)
                    if (std::min(a[i], b[i]) + std::min(delta[i], 0.) > hi[i] + radius ||
                        std::max(a[i], b[i]) + std::max(delta[i], 0.) < lo[i] - radius) return true;
                return false;
            }

            // Distance between two convex sets is bounded below by the gap
            // along the current separating normal. Advance to that plane,
            // then recompute the witness points. No fixed sub-step can miss
            // a thin triangle at high speed. Work in double for grazing hits.
            void Advance(auto closest, double rounding, V fallback)
            {
                double time = 0;
                V previous = fallback;
                for (int step = 0; step < 64; ++step)
                {
                    const auto pair = closest(a + delta*time, b + delta*time);
                    const auto offset = pair.Separation();
                    const auto distance = Length(offset);
                    const auto gap = distance - radius - rounding;
                    if (gap <= 1e-8)
                    {
                        const V normal = distance > 1e-10 ? offset / distance : previous;
                        if (!hit || time < hit->fraction)
                            hit = CollisionHit{F32(time), Vector3F(pair.obstacle + normal*rounding), Vector3F(normal)};
                        return;
                    }
                    previous = offset / distance;
                    const double approach = -Dot(delta, previous);
                    if (approach <= 0) return;
                    time += gap / approach;
                    if (time > 1 + 1e-12 || (hit && time >= hit->fraction)) return;
                    time = std::min(time, 1.);
                }
            }

            void Face(V p, V q, V r)
            {
                for (UIntSize i = 0; i != 3; ++i)
                    if (std::min(a[i], b[i]) + std::min(delta[i], 0.) > std::max({p[i],q[i],r[i]}) + radius ||
                        std::max(a[i], b[i]) + std::max(delta[i], 0.) < std::min({p[i],q[i],r[i]}) - radius) return;
                const auto cross = Cross(q-p, r-p);
                if (LengthSquared(cross) == 0) return;
                const auto normal = Unit(cross);
                Advance([&](V x, V y) { return Triangle(x,y,p,q,r,normal); },
                        0, Dot(delta, normal) > 0 ? -normal : normal);
            }

            void Box(V lo, V hi)
            {
                if (a.X() >= lo.X() && a.X() <= hi.X() && a.Y() >= lo.Y() && a.Y() <= hi.Y() &&
                    a.Z() >= lo.Z() && a.Z() <= hi.Z())
                {
                    V normal{};
                    double nearest = INFINITY;
                    for (UIntSize axis = 0; axis < 3; ++axis)
                    {
                        const auto below = a[axis] - lo[axis], above = hi[axis] - a[axis];
                        if (std::min(below, above) >= nearest) continue;
                        nearest = std::min(below, above);
                        normal = {};
                        normal[axis] = below < above ? -1 : 1;
                    }
                    hit = CollisionHit{0, Vector3F(a + normal*nearest), Vector3F(normal)};
                    return;
                }
                for (UIntSize axis = 0; axis < 3; ++axis)
                {
                    const auto u = (axis+1)%3, v = (axis+2)%3;
                    for (double side : {lo[axis], hi[axis]})
                    {
                        V p = lo, q = lo, r = hi, s = lo;
                        p[axis] = q[axis] = r[axis] = s[axis] = side;
                        q[u] = hi[u];
                        s[v] = hi[v];
                        Face(p,q,r);
                        Face(p,r,s);
                    }
                }
            }

            void Polygon(const CollisionShape& shape)
            {
                bool inside = shape.kind == CollisionKind::Hull && !shape.indices.empty();
                double nearest = INFINITY;
                V normal{};
                for (UIntSize i = 0; i+2 < shape.indices.size(); i += 3)
                {
                    const auto* idx = shape.indices.data() + i;
                    for (int j = 0; j < 3; ++j)
                        if (idx[j] >= shape.vertices.size()) { hit.reset(); return; }
                    const V p(shape.vertices[idx[0]]), q(shape.vertices[idx[1]]), r(shape.vertices[idx[2]]);
                    if (inside)
                    {
                        const V n = Unit(Cross(q-p, r-p));
                        const auto distance = Dot(p-a, n);
                        if (distance < 0) inside = false;
                        else if (distance < nearest) { nearest = distance; normal = n; }
                    }
                    Face(p,q,r);
                }
                if (inside && std::isfinite(nearest))
                    hit = CollisionHit{0, Vector3F(a + normal*nearest), Vector3F(normal)};
            }
        };
    }

    auto SweepCapsule(const CollisionShape& shape, Vector3F a, Vector3F b, F32 radius,
                      Vector3F delta, CollisionFilter filter) -> CollisionQuery
    {
        if (!shape.enabled || !(shape.layer & filter.layerMask) || (shape.trigger && !filter.includeTriggers) ||
            !std::isfinite(radius) || radius < 0 || !Finite(V(a)) || !Finite(V(b)) || !Finite(V(delta))) return {};
        Sweep sweep{V(a), V(b), V(delta), radius};
        if (sweep.Culled(V(shape.minimum), V(shape.maximum))) return {};
        switch (shape.kind)
        {
        case CollisionKind::Sphere:
        case CollisionKind::Capsule:
            sweep.Advance([&](V p, V q) { return Segments(p, q, V(shape.a), V(shape.b)); },
                          shape.radius, Unit(-V(delta)));
            break;
        case CollisionKind::Box: sweep.Box(V(shape.minimum), V(shape.maximum)); break;
        case CollisionKind::Hull:
        case CollisionKind::Triangles: sweep.Polygon(shape); break;
        default: break;
        }
        return sweep.hit;
    }

    auto SweepCapsule(const Collision& set, Vector3F a, Vector3F b, F32 radius,
                      Vector3F delta, CollisionFilter filter) -> CollisionQuery
    {
        CollisionQuery first;
        for (UIntSize i = 0; i < set.shapes.size(); ++i)
        {
            auto hit = SweepCapsule(set.shapes[i], a, b, radius, delta, filter);
            if (hit && (!first || hit->fraction < first->fraction))
            {
                first = hit;
                first->shape = UInt32(i);
            }
        }
        return first;
    }

    auto Raycast(const CollisionShape& shape, Vector3F origin, Vector3F delta, CollisionFilter filter) -> CollisionQuery
    {
        return SweepCapsule(shape, origin, origin, 0, delta, filter);
    }

    auto Raycast(const Collision& set, Vector3F origin, Vector3F delta, CollisionFilter filter) -> CollisionQuery
    {
        return SweepCapsule(set, origin, origin, 0, delta, filter);
    }
}
