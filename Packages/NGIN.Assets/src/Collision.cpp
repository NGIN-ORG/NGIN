#include <NGIN/Assets/Collision.hpp>

#include "Format.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <numeric>
#include <set>
#include <unordered_map>

namespace NGIN::Assets
{
    namespace
    {
        using V = Math::Vector3F;
        using D = Math::Vector3D;
        using Math::Cross;
        using Math::Dot;
        using Math::Length;
        using Math::LengthSquared;
        using Kind = CollisionKind;
        using Points = std::vector<V>;
        using Face = std::array<UInt32, 3>;
        using Triangle = std::array<V, 3>;
        using Surface = std::vector<Triangle>;

        constexpr UInt32 HullLimit = 256, PartLimit = 128;

        struct Invalid
        {
            std::string_view message;
        };

        void Check(V p)
        {
            if (!std::isfinite(p.X()) || !std::isfinite(p.Y()) || !std::isfinite(p.Z()))
                throw Invalid{"Non-finite collision position"};
        }

        auto Scale(V p, V factors) -> V
        {
            for (UIntSize i = 0; i < 3; ++i) p[i] *= factors[i];
            Check(p);
            return p;
        }

        void Expand(V& lo, V& hi, V p)
        {
            for (UIntSize i = 0; i < 3; ++i)
            {
                lo[i] = std::min(lo[i], p[i]);
                hi[i] = std::max(hi[i], p[i]);
            }
        }

        auto Bounds(std::span<const V> points) -> std::pair<V,V>
        {
            V lo = points.front(), hi = lo;
            for (V p : points) Expand(lo, hi, p);
            return {lo, hi};
        }

        auto Longest(V lo, V hi) -> UIntSize
        {
            UIntSize axis = 0;
            const auto sizes = D(hi)-D(lo);
            for (UIntSize i = 1; i < 3; ++i)
                if (sizes[i] > sizes[axis]) axis = i;
            return axis;
        }

        struct Input
        {
            Points positions;
            std::vector<UInt32> indices;
            std::vector<Math::Vector2D> uv;

            explicit Input(const MeshView& mesh)
            {
                if (mesh.vertices.size() != UInt64(mesh.vertexCount) * Format::VertexStride ||
                    mesh.indices.size() != UInt64(mesh.indexCount) * sizeof(UInt32))
                    throw Invalid{"Invalid collision mesh view byte counts"};
                positions.reserve(mesh.vertexCount);
                indices.reserve(mesh.indexCount);
                uv.reserve(mesh.vertexCount);
                for (UIntSize i = 0; i < mesh.vertices.size(); i += Format::VertexStride)
                {
                    positions.emplace_back(Format::Read<F32>(mesh.vertices, i), Format::Read<F32>(mesh.vertices, i+4),
                                           Format::Read<F32>(mesh.vertices, i+8));
                    uv.emplace_back(Format::Read<F32>(mesh.vertices, i+12), Format::Read<F32>(mesh.vertices, i+16));
                    if (!std::isfinite(uv.back().X()) || !std::isfinite(uv.back().Y())) throw Invalid{"Invalid mesh UV"};
                }
                for (UIntSize i = 0; i < mesh.indices.size(); i += 4)
                    indices.push_back(Format::Read<UInt32>(mesh.indices, i));
            }

            auto Geometry() const -> IndexedGeometry { return {positions, indices}; }
        };

        void ValidateSource(IndexedGeometry g)
        {
            if (g.positions.empty() || g.indices.empty() || g.indices.size() % 3 ||
                g.positions.size() > UINT32_MAX || g.indices.size() > UINT32_MAX ||
                (!g.materials.empty() && g.materials.size() != g.indices.size()/3))
                throw Invalid{"Invalid collision geometry counts"};
            for (V p : g.positions) Check(p);
            for (auto index : g.indices)
                if (index >= g.positions.size()) throw Invalid{"Collision index out of bounds"};
        }

        auto Normal(V a, V b, V c) -> D
        {
            return Cross(D(b)-D(a), D(c)-D(a));
        }

        auto Inspect(IndexedGeometry g, std::span<const Math::Vector2D> uv = {}) -> MeshInspection
        {
            ValidateSource(g);
            const auto [lo, hi] = Bounds(g.positions);
            MeshInspection result{lo, hi, UInt32(g.positions.size()), UInt32(g.indices.size()/3)};
            result.materials = g.materials.empty() ? 1 : UInt32(std::set<UInt64>(g.materials.begin(), g.materials.end()).size());
            result.bytes = g.indices.size_bytes() + (uv.empty() ? g.positions.size_bytes() : g.positions.size() * Format::VertexStride)
                           + g.materials.size_bytes();
            struct Edge { UInt32 count{}, forward{}; };
            std::unordered_map<UInt64, Edge> edges;
            for (UIntSize i = 0; i < g.indices.size(); i += 3)
            {
                const auto* face = g.indices.data() + i;
                if (LengthSquared(Normal(g.positions[face[0]], g.positions[face[1]], g.positions[face[2]])) == 0)
                    ++result.degenerateTriangles;
                if (!uv.empty())
                {
                    const auto u = uv[face[1]] - uv[face[0]], v = uv[face[2]] - uv[face[0]];
                    if (u.X()*v.Y() == u.Y()*v.X()) ++result.uvDegenerates;
                }
                for (int j = 0; j < 3; ++j)
                {
                    const auto a = face[j], b = face[(j+1)%3];
                    auto& edge = edges[(UInt64(std::min(a,b)) << 32) | std::max(a,b)];
                    ++edge.count;
                    edge.forward += (a < b);
                }
            }
            for (const auto& [key, edge] : edges)
            {
                if (edge.count == 1) ++result.boundaryEdges;
                else if (edge.count > 2) ++result.nonManifoldEdges;
                else if (edge.forward != 1) ++result.inconsistentEdges;
            }
            const auto extent = D(hi)-D(lo);
            const auto axis = Longest(lo, hi);
            if (extent.X() == 0 || extent.Y() == 0 || extent.Z() == 0)
                result.suggested = Kind::Triangles;
            else if (extent[axis] > 2 * std::max(extent[(axis+1)%3], extent[(axis+2)%3]))
                result.suggested = Kind::Capsule;
            else if (result.vertices > 8 && result.vertices <= 64 && !result.boundaryEdges)
            {
                result.suggested = Kind::Hull;
                // A face cutting the object interior would get filled in by
                // one hull. Check this only for the small single-hull case.
                for (UIntSize i = 0; i < g.indices.size(); i += 3)
                {
                    const auto* f = g.indices.data() + i;
                    const V a = g.positions[f[0]];
                    const auto normal = Normal(a,g.positions[f[1]],g.positions[f[2]]);
                    const auto tolerance = Length(normal)*Length(extent)*1e-6;
                    bool positive = false, negative = false;
                    for (auto v : g.positions)
                    {
                        const auto d = Dot(D(v)-D(a),normal);
                        positive |= d > tolerance;
                        negative |= d < -tolerance;
                    }
                    if (positive && negative) { result.suggested = Kind::Compound; break; }
                }
            }
            return result;
        }

        auto UnitNormal(V a, V b, V c) -> D
        {
            const D n = Normal(a,b,c);
            const auto len = Length(n);
            if (!len) throw Invalid{"Degenerate collision triangle"};
            return n / len;
        }

        void CheckHull(IndexedGeometry g);

        // Grow an oriented tetrahedron across each visible horizon. Support
        // planes and source order resolve ties independently of hash order.
        auto Hull(std::span<const V> points, UInt32 budget) -> CollisionShape
        {
            const auto [lo, hi] = Bounds(points);
            const UIntSize axis = Longest(lo,hi);
            const double tolerance = (double(hi[axis])-lo[axis]) * 1e-7;
            auto furthest = [&](auto score) {
                UInt32 best{};
                double maximum = -INFINITY;
                for (UIntSize i = 0; i < points.size(); ++i)
                    if (const auto d = score(points[i]); d > maximum) { best = UInt32(i); maximum = d; }
                return best;
            };
            const auto i = furthest([&](V p) { return -p[axis]; });
            const auto j = furthest([&](V p) { return p[axis]; });
            const D a(points[i]), b(points[j]);
            const auto k = furthest([&](V p) { return LengthSquared(Cross(b-a, D(p)-a)); });
            const auto normal = UnitNormal(points[i], points[j], points[k]);
            const auto l = furthest([&](V p) { return std::abs(Dot(normal, D(p)-a)); });
            if (std::abs(Dot(normal, D(points[l])-a)) <= tolerance)
                throw Invalid{"A convex hull requires non-coplanar positions"};
            const auto interior = (a + b + D(points[k]) + D(points[l])) / 4.;
            struct Plane
            {
                Face corners;
                D n;
                UInt32 outside;
                bool visible{};
            };
            std::vector<Plane> planes;
            auto add = [&](UInt32 u, UInt32 v, UInt32 w) {
                D n = UnitNormal(points[u], points[v], points[w]);
                if (Dot(interior-D(points[u]), n) > 0) { n = -n; std::swap(v,w); }
                // A surviving plane keeps the same support point throughout.
                // Cache it so we scan the source only for new horizon faces.
                const auto outside = furthest([&](V p) { return Dot(n, D(p)-D(points[u])); });
                planes.push_back({{u,v,w}, n, outside});
            };
            add(i,j,k);
            add(i,l,j);
            add(j,l,k);
            add(k,l,i);
            const auto distance = [&](const Plane& plane, V p) {
                return Dot(plane.n, D(p)-D(points[plane.corners[0]]));
            };
            UInt32 expansions{};
            for (;;)
            {
                UInt32 next{};
                bool found = false;
                for (const auto& plane : planes)
                {
                    if (distance(plane, points[plane.outside]) <= tolerance) continue;
                    next = plane.outside;
                    found = true;
                    break;
                }
                if (!found) break;
                if (++expansions > budget * 4 || planes.size() > budget * 4)
                    throw Invalid{"Convex hull exceeds the working vertex budget"};
                std::set<std::pair<UInt32,UInt32>> horizon;
                for (auto& plane : planes)
                {
                    if (distance(plane, points[next]) <= tolerance) continue;
                    plane.visible = true;
                    for (int v = 0; v < 3; ++v)
                    {
                        const auto x = plane.corners[v], y = plane.corners[(v+1)%3];
                        if (!horizon.erase({y,x})) horizon.emplace(x,y);
                    }
                }
                std::erase_if(planes, [](const Plane& p) { return p.visible; });
                for (const auto& [x,y] : horizon) add(x,y,next);
            }
            CollisionShape hull{.kind=Kind::Hull, .minimum=lo, .maximum=hi};
            std::map<UInt32,UInt32> ids;
            for (const auto& plane : planes)
                for (auto v : plane.corners)
                {
                    const auto [it, fresh] = ids.emplace(v, UInt32(ids.size()));
                    if (fresh) hull.vertices.push_back(points[v]);
                    hull.indices.push_back(it->second);
                }
            if (hull.vertices.size() > budget) throw Invalid{"Convex hull exceeds the vertex budget"};
            CheckHull({hull.vertices,hull.indices});
            return hull;
        }

        // Split an indexed solid along an actual re-entrant face. Clip
        // crossing triangles on both sides, then let each hull close its cut.
        // Never silently bridge a remaining opening when the budget runs out.
        void Decompose(const Surface& surface, Collision& output, const CollisionOptions& options)
        {
            if (output.shapes.size() >= options.maxHulls)
                throw Invalid{"Convex decomposition exceeds the hull budget"};
            Points vertices;
            vertices.reserve(surface.size()*3);
            for (const auto& face : surface) vertices.insert(vertices.end(), face.begin(), face.end());
            const auto [lo, hi] = Bounds(vertices);
            const auto tolerance = Length(D(hi)-D(lo)) * 1e-6;
            for (const auto& face : surface)
            {
                const D origin(face[0]);
                const D n = UnitNormal(face[0],face[1],face[2]);
                const auto height = [&](V x) {
                    const auto h = Dot(D(x)-origin,n);
                    return std::abs(h) <= tolerance ? 0. : h;
                };
                bool above = false, below = false;
                for (auto p : vertices)
                {
                    const auto h = height(p);
                    above |= h > 0;
                    below |= h < 0;
                    if (above && below) break;
                }
                if (!above || !below) continue;
                if (options.maxHulls < 2) throw Invalid{"Convex decomposition exceeds the hull budget"};
                Surface halves[2];
                for (const auto& triangle : surface)
                {
                    const double h[] = {height(triangle[0]), height(triangle[1]), height(triangle[2])};
                    if (h[0] == 0 && h[1] == 0 && h[2] == 0) continue;
                    for (int side : {0,1})
                    {
                        V polygon[4];
                        UIntSize count = 0;
                        for (int i = 0; i < 3; ++i)
                        {
                            const int j = (i+1)%3;
                            if (side ? h[i] >= 0 : h[i] <= 0) polygon[count++] = triangle[i];
                            if (h[i]*h[j] < 0)
                            {
                                const D a(triangle[i]), b(triangle[j]);
                                polygon[count++] = V(a + (b-a) * (h[i] / (h[i]-h[j])));
                            }
                        }
                        for (UIntSize i = 2; i < count; ++i)
                            if (LengthSquared(Normal(polygon[0],polygon[i-1],polygon[i])) > 0)
                                halves[side].push_back({polygon[0],polygon[i-1],polygon[i]});
                    }
                }
                auto child = options;
                --child.maxHulls;
                for (const auto& half : halves)
                {
                    if (half.empty() || half.size() > 8192)
                        throw Invalid{"Convex split out of range, supply simpler collision geometry"};
                    Decompose(half, output, child);
                    child.maxHulls = options.maxHulls;
                }
                return;
            }
            output.shapes.push_back(Hull(vertices, options.maxVertices));
        }

        void Compound(IndexedGeometry g, Collision& output, const CollisionOptions& options)
        {
            if (g.indices.size() / 3 > 8192)
                throw Invalid{"Compound input exceeds 8192 triangles, use a simplified collision source"};
            // Preserve disconnected parts, even if they happen to have the
            // same supporting planes. Weld render splits at exact positions.
            std::vector<UInt32> parents(g.positions.size());
            std::iota(parents.begin(), parents.end(), UInt32{});
            const auto root = [&](UInt32 v) {
                while (v != parents[v]) v = parents[v] = parents[parents[v]];
                return v;
            };
            std::map<std::array<F32,3>, UInt32> positions;
            for (auto ix : g.indices)
            {
                const V p = g.positions[ix];
                const auto it = positions.try_emplace(std::array{p.X(),p.Y(),p.Z()}, ix).first;
                parents[root(ix)] = root(it->second);
            }
            for (UIntSize i = 0; i < g.indices.size(); i += 3)
                for (UIntSize j : {1,2}) parents[root(g.indices[i+j])] = root(g.indices[i]);
            std::map<UInt32,Surface> parts;
            for (UIntSize i = 0; i < g.indices.size(); i += 3)
            {
                const auto* f = g.indices.data() + i;
                parts[root(f[0])].push_back({g.positions[f[0]],g.positions[f[1]],g.positions[f[2]]});
            }
            for (const auto& [id,part] : parts) Decompose(part, output, options);
        }

        auto Radius(double exact) -> F32
        {
            F32 radius = F32(exact);
            if (radius < exact) radius = std::nextafter(radius, INFINITY);
            if (!std::isfinite(radius) || !(radius > 0)) throw Invalid{"Invalid collision radius"};
            return radius;
        }

        auto RoundFit(std::span<const V> points, bool capsule) -> CollisionShape
        {
            const auto [lo,hi] = Bounds(points);
            const V center((D(lo)+D(hi))*.5);
            const auto axis = Longest(lo, hi);
            double distance{};
            for (auto p : points)
            {
                D offset = D(p)-D(center);
                if (capsule) offset[axis] = 0;
                distance = std::max(distance,LengthSquared(offset));
            }
            const auto radius = Radius(std::sqrt(distance));
            if (!capsule) return CollisionSphere(center, radius);
            V a = center, b = center;
            // Each point contributes an interval of acceptable cap centres.
            // Shorten the axis as far as containment of every point allows.
            for (auto p : points)
            {
                auto offset = D(p)-D(center);
                offset[axis] = 0;
                const double margin = std::sqrt(std::max(0., double(radius)*radius - LengthSquared(offset)));
                a[axis] = std::min(a[axis], F32(double(p[axis])+margin));
                b[axis] = std::max(b[axis], F32(double(p[axis])-margin));
            }
            return CollisionCapsule(a,b,radius);
        }

        auto Clearance(const CollisionShape& shape, V point) -> double
        {
            if (shape.kind == Kind::Sphere || shape.kind == Kind::Capsule)
            {
                const auto ab = D(shape.b) - D(shape.a);
                const auto ap = D(point) - D(shape.a);
                const auto t = LengthSquared(ab) == 0 ? 0. : std::clamp(Dot(ab,ap)/LengthSquared(ab), 0., 1.);
                return shape.radius - Length(ap-ab*t);
            }
            double d = INFINITY;
            if (shape.kind == Kind::Box)
            {
                for (UIntSize axis = 0; axis < 3; ++axis)
                    d = std::min({d, double(point[axis])-shape.minimum[axis], double(shape.maximum[axis])-point[axis]});
            }
            else if (shape.kind == Kind::Hull)
            {
                for (UIntSize i = 0; i < shape.indices.size(); i += 3)
                {
                    const auto* ix = shape.indices.data() + i;
                    const V p = shape.vertices[ix[0]], q = shape.vertices[ix[1]], r = shape.vertices[ix[2]];
                    d = std::min(d, Dot(UnitNormal(p,q,r), D(p)-D(point)));
                }
            }
            else return 0;
            return d;
        }

        void Summarize(Collision& model)
        {
            for (auto& shape : model.shapes)
            {
                Check(shape.minimum);
                Check(shape.maximum);
                if (shape.kind == Kind::Box)
                    for (UIntSize axis = 0; axis < 3; ++axis)
                        if (!(shape.minimum[axis] < shape.maximum[axis]))
                            throw Invalid{"Zero box extent at this scale"};
                if (!shape.layer) throw Invalid{"Collision layer mask cannot be zero"};
                if (shape.vertices.size() > UINT32_MAX-model.stats.vertices ||
                    shape.indices.size()/3 > UINT32_MAX-model.stats.triangles)
                    throw Invalid{"Collision output exceeds index range"};
                model.stats.vertices += UInt32(shape.vertices.size());
                model.stats.triangles += UInt32(shape.indices.size()/3);
                model.stats.bytes += sizeof(CollisionShape) + sizeof(V)*shape.vertices.size() + sizeof(UInt32)*shape.indices.size();
            }
        }

        void CheckHull(IndexedGeometry g)
        {
            if (g.positions.size() < 4 || g.positions.size() > HullLimit || g.indices.size() != 6*(g.positions.size()-2))
                throw Invalid{"Invalid collision hull counts"};
            const auto checked = Inspect(g);
            if (checked.boundaryEdges || checked.nonManifoldEdges || checked.inconsistentEdges)
                throw Invalid{"A collision hull must be a closed oriented surface"};
            const double tolerance = Length(D(checked.maximum)-D(checked.minimum)) * 1e-6;
            bool solid = false;
            for (UIntSize i = 0; i < g.indices.size(); i += 3)
            {
                const V a = g.positions[g.indices[i]], b = g.positions[g.indices[i+1]], c = g.positions[g.indices[i+2]];
                const D n = UnitNormal(a,b,c);
                for (auto v : g.positions)
                {
                    const auto h = Dot(D(v)-D(a),n);
                    if (h > tolerance) throw Invalid{"Concave or inward-facing collision hull"};
                    if (h < -tolerance) solid = true;
                }
            }
            if (!solid) throw Invalid{"Flat collision hull"};
        }

        auto Polygon(Kind kind, Points points, std::vector<UInt32> indices) -> CollisionShape
        {
            ValidateSource({points, indices});
            if (kind == Kind::Hull) CheckHull({points,indices});
            const auto [lo,hi] = Bounds(points);
            for (UIntSize i = 0; i < indices.size(); i += 3)
                (void)UnitNormal(points[indices[i]],points[indices[i+1]],points[indices[i+2]]);
            return {.kind=kind, .minimum=lo, .maximum=hi, .vertices=std::move(points), .indices=std::move(indices)};
        }

        struct Transform
        {
            const Math::AffineMatrix3D& matrix;
            bool reverse{}, diagonal{true};
            double stretch{};

            explicit Transform(const Math::AffineMatrix3D& m) : matrix(m)
            {
                const auto linear = m.Linear();
                const auto det = Math::Determinant(linear);
                if (det == 0 || !std::isfinite(det)) throw Invalid{"Singular collision transform"};
                reverse = det < 0;
                // Largest absolute row sum of A^T A bounds its top eigenvalue.
                // This is tight for orthogonal columns (rotation plus scale).
                for (UIntSize i = 0; i < 3; ++i)
                {
                    double row{};
                    for (UIntSize j = 0; j < 3; ++j)
                    {
                        if (i != j && m(i,j) != 0) diagonal = false;
                        double dot{};
                        for (UIntSize k = 0; k < 3; ++k) dot += m(k,i)*m(k,j);
                        row += std::abs(dot);
                    }
                    stretch = std::max(stretch,std::sqrt(row));
                }
            }

            auto Point(V p) const -> V
            {
                V q(Math::TransformPoint(matrix,D(p)));
                Check(q);
                return q;
            }

            auto Shape(const CollisionShape& input) const -> CollisionShape
            {
                if (input.kind == Kind::Box)
                {
                    const V lo = input.minimum, hi = input.maximum;
                    for (UIntSize i = 0; i < 3; ++i)
                        if (!(lo[i] < hi[i])) throw Invalid{"Custom box must have positive extents"};
                    if (diagonal)
                    {
                        V min = Point(lo), max = min;
                        Expand(min,max,Point(hi));
                        return CollisionBox(min,max);
                    }
                    std::array<V,8> corners;
                    for (int mask = 0; mask < 8; ++mask)
                        corners[mask] = Point(V{mask&1 ? hi.X() : lo.X(), mask&2 ? hi.Y() : lo.Y(), mask&4 ? hi.Z() : lo.Z()});
                    return Hull(corners,8);
                }
                if (input.kind == Kind::Sphere) return CollisionSphere(Point(input.a), Radius(input.radius*stretch));
                if (input.kind == Kind::Capsule) return CollisionCapsule(Point(input.a), Point(input.b), Radius(input.radius*stretch));
                if (input.kind != Kind::Hull && input.kind != Kind::Triangles)
                    throw Invalid{"Custom collision cannot nest compound shapes"};
                auto vertices = input.vertices;
                auto indices = input.indices;
                for (auto& p : vertices) p = Point(p);
                if (reverse)
                    for (UIntSize i = 2; i < indices.size(); i += 3) std::swap(indices[i-1],indices[i]);
                return Polygon(input.kind, std::move(vertices), std::move(indices));
            }
        };

        auto TransformSet(std::span<const CollisionShape> input, const Math::AffineMatrix3D& matrix,
                          bool moving = false) -> Collision
        {
            if (input.empty() || input.size() > PartLimit) throw Invalid{"Invalid collision part count"};
            Transform transform(matrix);
            Collision model;
            std::set<UInt64> ids;
            for (const auto& part : input)
            {
                if (part.id && !ids.insert(part.id).second) throw Invalid{"Duplicate custom collision part id"};
                if (moving && part.kind == Kind::Triangles) throw Invalid{"Moving triangle meshes require a convex compound"};
                auto& shape = model.shapes.emplace_back(transform.Shape(part));
                shape.id = part.id;
                shape.layer = part.layer;
                shape.trigger = part.trigger;
                shape.enabled = part.enabled;
            }
            Summarize(model);
            return model;
        }

        auto Assemble(IndexedGeometry g, CollisionOptions options) -> Collision
        {
            ValidateSource(g);
            Check(options.scale);
            if (options.scale.X() == 0 || options.scale.Y() == 0 || options.scale.Z() == 0)
                throw Invalid{"Collision scale may not collapse an axis"};
            if (!options.maxHulls || options.maxHulls > PartLimit || options.maxVertices < 4 || options.maxVertices > HullLimit)
                throw Invalid{"Collision limits must be 1..128 hulls and 4..256 vertices per hull"};
            if (options.kind == Kind::Triangles && options.moving)
                throw Invalid{"Moving triangle meshes require a convex compound"};
            Points vertices;
            vertices.reserve(g.positions.size());
            for (auto p : g.positions) vertices.push_back(Scale(p,options.scale));
            for (UIntSize i = 0; i < g.indices.size(); i += 3)
            {
                const auto* f = g.indices.data() + i;
                if (LengthSquared(Normal(vertices[f[0]],vertices[f[1]],vertices[f[2]])) == 0)
                    throw Invalid{"Degenerate collision triangle"};
            }
            Collision model;
            switch (options.kind)
            {
            case Kind::Box:
            {
                auto [lo,hi] = Bounds(vertices);
                for (UIntSize i = 0; i < 3; ++i)
                    if (hi[i] == lo[i]) { lo[i] -= .0005f; hi[i] += .0005f; }
                model.shapes.push_back(CollisionBox(lo,hi));
                break;
            }
            case Kind::Sphere:
            case Kind::Capsule:
                model.shapes.push_back(RoundFit(vertices, options.kind == Kind::Capsule));
                break;
            case Kind::Hull:
                model.shapes.push_back(Hull(vertices, options.maxVertices));
                break;
            case Kind::Compound:
                Compound({vertices,g.indices},model,options);
                break;
            case Kind::Triangles:
            {
                std::vector<UInt32> indices(g.indices.begin(),g.indices.end());
                if (double(options.scale.X())*options.scale.Y()*options.scale.Z() < 0)
                    for (UIntSize i = 2; i < indices.size(); i += 3) std::swap(indices[i-1],indices[i]);
                model.shapes.push_back(Polygon(Kind::Triangles,std::move(vertices),std::move(indices)));
                break;
            }
            case Kind::Custom:
            {
                Math::AffineMatrix3D matrix;
                for (UIntSize i = 0; i < 3; ++i) matrix(i,i) = options.scale[i];
                if (options.custom.size() > options.maxHulls)
                    throw Invalid{"Custom collision exceeds the part budget"};
                for (const auto& shape : options.custom)
                    if (shape.kind == Kind::Hull && shape.vertices.size() > options.maxVertices)
                        throw Invalid{"Custom hull exceeds the vertex budget"};
                return TransformSet(options.custom,matrix,options.moving);
            }
            default: throw Invalid{"Unknown collision mode"};
            }
            for (auto& shape : model.shapes)
            {
                shape.layer = options.layer;
                shape.trigger = options.trigger;
            }
            Summarize(model);
            if (model.shapes.size() == 1 && options.kind != Kind::Triangles)
            {
                for (V p : vertices)
                    model.stats.fitError = std::max(model.stats.fitError,F32(Clearance(model.shapes[0],p)));
                for (UIntSize i = 0; i < g.indices.size(); i += 3)
                {
                    const auto* f = g.indices.data() + i;
                    const V center((D(vertices[f[0]]) + D(vertices[f[1]]) + D(vertices[f[2]])) / 3.);
                    model.stats.fitError = std::max(model.stats.fitError,F32(Clearance(model.shapes[0],center)));
                }
            }
            return model;
        }
    }

    auto CollisionBox(V minimum, V maximum) -> CollisionShape
    {
        return {.kind=Kind::Box, .minimum=minimum, .maximum=maximum};
    }

    auto CollisionCapsule(V a, V b, F32 radius) -> CollisionShape
    {
        V lo = a, hi = a;
        Expand(lo,hi,b);
        const V r{radius,radius,radius};
        return {.kind=Kind::Capsule, .minimum=lo-r, .maximum=hi+r, .a=a, .b=b, .radius=radius};
    }

    auto CollisionSphere(V center, F32 radius) -> CollisionShape
    {
        auto shape = CollisionCapsule(center,center,radius);
        shape.kind = Kind::Sphere;
        return shape;
    }

    auto InspectMesh(IndexedGeometry geometry) -> InspectionResult
    {
        try { return Inspect(geometry); }
        catch (Invalid e) { return Utilities::Unexpected(e.message); }
    }

    auto InspectMesh(const MeshView& mesh) -> InspectionResult
    {
        try
        {
            Input input(mesh);
            return Inspect(input.Geometry(), input.uv);
        }
        catch (Invalid e) { return Utilities::Unexpected(e.message); }
    }

    auto BuildCollision(IndexedGeometry geometry, CollisionOptions options) -> CollisionResult
    {
        try { return Assemble(geometry,options); }
        catch (Invalid e) { return Utilities::Unexpected(e.message); }
    }

    auto BuildCollision(const MeshView& mesh, CollisionOptions options) -> CollisionResult
    {
        try { return Assemble(Input(mesh).Geometry(),options); }
        catch (Invalid e) { return Utilities::Unexpected(e.message); }
    }

    auto TransformCollision(const Collision& source, const Math::AffineMatrix3D& world) -> CollisionResult
    {
        try { return TransformSet(source.shapes,world); }
        catch (Invalid e) { return Utilities::Unexpected(e.message); }
    }

    auto TransformCollision(const Collision& source, const Math::AffineMatrix3F& world) -> CollisionResult
    {
        return TransformCollision(source, Math::AffineMatrix3D{Math::Matrix3D(world.Linear()), D(world.Translation())});
    }

    namespace
    {
        constexpr UInt32 Magic = 0x4c43474e; // NGCL
        constexpr UInt32 Version = 1;

        struct Writer
        {
            std::vector<Byte> bytes;

            template<class T>
            void Put(T value)
            {
                const auto offset = bytes.size();
                bytes.resize(offset + sizeof(T));
                std::memcpy(bytes.data()+offset,&value,sizeof(T));
            }

            void Point(V p) { Put(p.X()); Put(p.Y()); Put(p.Z()); }

            void Shape(const CollisionShape& shape)
            {
                Put(UInt32(shape.kind));
                Put(shape.id);
                Put(shape.layer);
                Put(UInt32(shape.enabled) | (UInt32(shape.trigger) << 1));
                switch (shape.kind)
                {
                case Kind::Box:
                    Point(shape.minimum);
                    Point(shape.maximum);
                    break;
                case Kind::Sphere: case Kind::Capsule:
                    Point(shape.a);
                    if (shape.kind == Kind::Capsule) Point(shape.b);
                    Put(shape.radius);
                    break;
                case Kind::Hull: case Kind::Triangles:
                    Put(UInt32(shape.vertices.size()));
                    Put(UInt32(shape.indices.size()));
                    for (auto v : shape.vertices) Point(v);
                    for (auto index : shape.indices) Put(index);
                    break;
                default: throw Invalid{"Unsupported collision shape"};
                }
            }
        };

        struct Reader
        {
            std::span<const Byte> bytes;

            template<typename T>
            auto Take() -> T
            {
                if (bytes.size() < sizeof(T)) throw Invalid{"Truncated collision sidecar"};
                auto value = Format::Read<T>(bytes,0);
                bytes = bytes.subspan(sizeof(T));
                return value;
            }

            auto Point() -> V
            {
                V p{Take<F32>(),Take<F32>(),Take<F32>()};
                Check(p);
                return p;
            }

            auto Geometry(Kind kind) -> CollisionShape
            {
                if (kind == Kind::Box)
                {
                    const V lo = Point(), hi = Point();
                    for (UIntSize i = 0; i < 3; ++i)
                        if (hi[i] <= lo[i]) throw Invalid{"Non-positive box extent"};
                    return CollisionBox(lo,hi);
                }
                if (kind == Kind::Sphere || kind == Kind::Capsule)
                {
                    const V a = Point();
                    if (kind == Kind::Sphere) return CollisionSphere(a,Radius(Take<F32>()));
                    const V b = Point();
                    return CollisionCapsule(a,b,Radius(Take<F32>()));
                }
                if (kind != Kind::Hull && kind != Kind::Triangles) throw Invalid{"Unknown stored collision kind"};
                const UInt32 count = Take<UInt32>(), indexCount = Take<UInt32>();
                if (!count || !indexCount || indexCount%3 || UInt64(count)*12 + UInt64(indexCount)*4 > bytes.size())
                    throw Invalid{"Invalid collision mesh payload"};
                Points points(count);
                std::vector<UInt32> indices(indexCount);
                for (auto& p : points) p = Point();
                for (auto& index : indices) index = Take<UInt32>();
                return Polygon(kind,std::move(points),std::move(indices));
            }
        };
    }

    auto CookCollision(const PackView& pack, AssetId id, CollisionOptions options)
        -> Utilities::Expected<std::vector<Byte>, std::string_view>
    {
        const auto mesh = pack.Mesh(id);
        if (!mesh) return Utilities::Unexpected<std::string_view>("Expected a mesh asset ID");
        try
        {
            const auto model = Assemble(Input(*mesh).Geometry(),options);
            Writer writer;
            writer.Put(Magic);
            writer.Put(Version);
            writer.Put(UInt32{});
            writer.Put(id.value);
            writer.Put(mesh->revision);
            writer.Put(UInt32(model.shapes.size()));
            writer.Put(model.stats.fitError);
            for (const auto& shape : model.shapes) writer.Shape(shape);
            const auto checksum = Format::Checksum(std::span<const Byte>(writer.bytes).subspan(12));
            std::memcpy(writer.bytes.data()+8,&checksum,sizeof(checksum));
            return std::move(writer.bytes);
        }
        catch (Invalid e) { return Utilities::Unexpected(e.message); }
    }

    auto ReadCollision(const PackView& pack, AssetId id, std::span<const Byte> bytes) -> CollisionResult
    {
        const auto mesh = pack.Mesh(id);
        if (!mesh) return Utilities::Unexpected<std::string_view>("Expected a mesh asset ID");
        try
        {
            Reader reader{bytes};
            if (reader.Take<UInt32>() != Magic || reader.Take<UInt32>() != Version)
                throw Invalid{"Unknown collision sidecar format"};
            const auto checksum = reader.Take<UInt32>();
            if (Format::Checksum(reader.bytes) != checksum) throw Invalid{"Collision sidecar checksum failed"};
            if (reader.Take<UInt64>() != id.value || reader.Take<UInt64>() != mesh->revision)
                throw Invalid{"Collision sidecar does not match mesh id or revision"};
            const auto count = reader.Take<UInt32>();
            if (!count || count > PartLimit) throw Invalid{"Invalid collision part count"};
            Collision model;
            model.stats.fitError = reader.Take<F32>();
            if (!std::isfinite(model.stats.fitError) || model.stats.fitError < 0)
                throw Invalid{"Invalid collision fit error"};
            std::set<UInt64> ids;
            for (UInt32 i = 0; i < count; ++i)
            {
                const auto kind = Kind(reader.Take<UInt32>());
                const auto partId = reader.Take<UInt64>();
                if (partId && !ids.insert(partId).second) throw Invalid{"Duplicate collision part"};
                const auto layer = reader.Take<UInt32>(), flags = reader.Take<UInt32>();
                if (flags > 3) throw Invalid{"Unknown collision part flags"};
                auto& shape = model.shapes.emplace_back(reader.Geometry(kind));
                shape.id = partId;
                shape.layer = layer;
                shape.enabled = (flags & 1) != 0;
                shape.trigger = (flags & 2) != 0;
            }
            if (!reader.bytes.empty()) throw Invalid{"Trailing collision sidecar data"};
            Summarize(model);
            return model;
        }
        catch (Invalid e) { return Utilities::Unexpected(e.message); }
    }
}
