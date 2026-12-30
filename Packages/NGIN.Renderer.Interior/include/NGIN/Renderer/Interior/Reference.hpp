#pragma once

#include "Geometry.hpp"
#include <algorithm>
#include <cmath>
#include <numbers>
#include <stdexcept>

namespace NGIN::Renderer::Interior::Reference
{
    // Offline diffuse reference. No GPU readback, transport cache, probe grid,
    // shadow maps or temporal filtering enter the estimate.
    struct Pixel
    {
        Vec direct{}, first{}, second{};
        // Control only. Same first-hit paths with SurfaceSolve's contribution cap.
        Vec firstLimited{};
    };

    class Integrator
    {
        static constexpr float Pi = std::numbers::pi_v<float>;
        static auto Add(Vec a, Vec b) -> Vec { return {a[0] + b[0], a[1] + b[1], a[2] + b[2]}; }
        static auto Sub(Vec a, Vec b) -> Vec { return {a[0] - b[0], a[1] - b[1], a[2] - b[2]}; }
        static auto Mul(Vec a, Vec b) -> Vec { return {a[0] * b[0], a[1] * b[1], a[2] * b[2]}; }
        static auto Scale(Vec a, float b) -> Vec { return {a[0] * b, a[1] * b, a[2] * b}; }
        static auto Dot(Vec a, Vec b) -> float { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
        static auto Unit(Vec a) -> Vec { return Scale(a, 1.f / std::sqrt(std::max(1e-30f, Dot(a, a)))); }
        static auto Cross(Vec a, Vec b) -> Vec
        {
            return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
        }

        struct Triangle
        {
            Vec center;
            unsigned first, material;
        };
        struct Node
        {
            Vec low{1e30f, 1e30f, 1e30f}, high{-1e30f, -1e30f, -1e30f};
            unsigned first{}, count{}, right{}, axis{};

            void Expand(Vec p)
            {
                for (unsigned i = 0; i < 3; ++i)
                {
                    low[i] = std::min(low[i], p[i]);
                    high[i] = std::max(high[i], p[i]);
                }
            }
        };
        struct Ray
        {
            Vec origin, direction, inverse;

            Ray(Vec from, Vec toward) : origin(from), direction(toward)
            {
                for (int i = 0; i < 3; ++i)
                    inverse[i] = std::abs(toward[i]) < 1e-25f ? std::copysign(1e25f, toward[i]) : 1.f / toward[i];
            }

            auto Overlaps(const Node &box, float far) const -> bool
            {
                float near = 0;
                for (unsigned k = 0; k < 3; ++k)
                {
                    const float a = (box.low[k] - origin[k]) * inverse[k];
                    const float b = (box.high[k] - origin[k]) * inverse[k];
                    near = std::max(near, std::min(a, b));
                    far = std::min(far, std::max(a, b));
                }
                return near <= far;
            }
        };
        struct Intersection
        {
            float t, u{}, v{};
            const Triangle *hit{};
        };
        struct Surface
        {
            Vec position, normal, albedo;
            const Triangle *primitive;
        };
        struct Source
        {
            Vec position, power, direction;
            float radius, range, inner, outer;
        };

        const Geometry &m_geometry;
        std::vector<Vec> m_positions;
        std::vector<Triangle> m_triangles;
        std::vector<Node> m_nodes;
        std::vector<Source> m_sources;
        std::array<float, 256> m_linear{};

        auto Point(unsigned i) const -> Vec { return m_positions[m_geometry.indices[i]]; }

        auto Build(unsigned first, unsigned end) -> unsigned
        {
            Node box;
            Node centroids;
            for (unsigned i = first; i < end; ++i)
            {
                const auto &t = m_triangles[i];
                centroids.Expand(t.center);
                for (unsigned k = 0; k < 3; ++k)
                    box.Expand(Point(t.first + k));
            }
            const unsigned id = unsigned(m_nodes.size());
            m_nodes.emplace_back();
            if (end - first <= 6)
            {
                box.first = first;
                box.count = end - first;
            }
            else
            {
                const auto extent = Sub(centroids.high, centroids.low);
                const unsigned axis = unsigned(std::max_element(extent.begin(), extent.end()) - extent.begin());
                const unsigned mid = first + (end - first) / 2;
                auto begin = m_triangles.begin();
                std::nth_element(begin + first, begin + mid, begin + end, [axis](const Triangle &a, const Triangle &b) {
                    return a.center[axis] < b.center[axis];
                });
                box.axis = axis;
                box.first = Build(first, mid);
                box.right = Build(mid, end);
            }
            m_nodes[id] = box;
            return id;
        }

        template <bool Any> auto Trace(const Ray &ray, float limit) const -> Intersection
        {
            Intersection result{limit};
            // A median split of a 32-bit triangle count has at most 32 levels.
            unsigned stack[33]{}, top = 1;
            while (top)
            {
                const auto &node = m_nodes[stack[--top]];
                if (!ray.Overlaps(node, result.t))
                    continue;
                if (!node.count)
                {
                    const bool ordered = ray.direction[node.axis] >= 0;
                    stack[top++] = ordered ? node.right : node.first;
                    stack[top++] = ordered ? node.first : node.right;
                    continue;
                }
                for (unsigned i = node.first; i < node.first + node.count; ++i)
                {
                    const auto &tri = m_triangles[i];
                    const auto a = Point(tri.first);
                    const auto e = Sub(Point(tri.first + 1), a), f = Sub(Point(tri.first + 2), a);
                    const auto p = Cross(ray.direction, f);
                    const float det = Dot(e, p);
                    if (std::abs(det) < 1e-11f)
                        continue;
                    const auto delta = Sub(ray.origin, a);
                    const float u = Dot(delta, p) / det;
                    if (u < 0 || u > 1)
                        continue;
                    const auto q = Cross(delta, e);
                    const float v = Dot(ray.direction, q) / det;
                    if (v < 0 || u + v > 1)
                        continue;
                    const float t = Dot(f, q) / det;
                    if (t <= .0001f || t >= result.t)
                        continue;
                    result = {t, u, v, &tri};
                    if constexpr (Any)
                        return result;
                }
            }
            return result;
        }

        auto Sample(const Material &material, float u, float v, bool primary) const -> Vec
        {
            // Bilinear base-level sampling at the actual hit UV. A single
            // centroid colour per triangle would repeat one cache approximation.
            const float x = (u - std::floor(u)) * material.width - .5f;
            const float y = (v - std::floor(v)) * material.height - .5f;
            const int ix = int(std::floor(x)), iy = int(std::floor(y));
            Row filtered{};
            float ao = 0;
            for (int j = 0; j < 2; ++j)
                for (int i = 0; i < 2; ++i)
                {
                    const auto col = unsigned(ix + i + int(material.width)) % material.width;
                    const auto row = unsigned(iy + j + int(material.height)) % material.height;
                    const auto p = 4 * (std::size_t(row) * material.width + col);
                    const float w = (i ? x - ix : 1 - (x - ix)) * (j ? y - iy : 1 - (y - iy));
                    for (int c = 0; c < 3; ++c)
                        filtered[c] += w * m_linear[material.maps[0][p + c]];
                    filtered[3] += w * (material.maps[2][p + 2] / 255.f);
                    ao += w * (material.maps[2][p] / 255.f);
                }
            const auto base = Vec{filtered[0], filtered[1], filtered[2]};
            if (!primary)
                return Scale(base, 1 - filtered[3]);
            Vec diffuse{};
            for (int j = 0; j < 3; ++j)
            {
                const float f0 = std::lerp(.04f, base[j], filtered[3]);
                diffuse[j] = base[j] * (1 - f0) * (1 - filtered[3]) * ao;
            }
            return diffuse;
        }

        auto SurfaceAt(const Ray &ray, Surface &out, bool primary) const -> bool
        {
            const auto hit = Trace<false>(ray, 1e30f);
            if (!hit.hit)
                return false;
            const auto &t = *hit.hit;
            const auto vertex = [&](unsigned k) -> const Vertex & {
                return m_geometry.vertices[m_geometry.indices[t.first + k]];
            };
            const auto &a = vertex(0);
            const auto &b = vertex(1);
            const auto &c = vertex(2);
            const float w = 1 - hit.u - hit.v;
            auto normal = Unit(Add(Scale(a.normal, w), Add(Scale(b.normal, hit.u), Scale(c.normal, hit.v))));
            if (Dot(normal, ray.direction) > 0)
                normal = Scale(normal, -1);
            const Vec position = Add(ray.origin, Scale(ray.direction, hit.t));
            const Vec color = Sample(m_geometry.materials[t.material], w * a.u + hit.u * b.u + hit.v * c.u,
                                     w * a.v + hit.u * b.v + hit.v * c.v, primary);
            out = {Add(position, Scale(normal, .0005f)), normal, color, hit.hit};
            return true;
        }

        auto Direct(const Surface &surface) const -> Vec
        {
            Vec result{};
            for (const auto &source : m_sources)
            {
                const Vec to = Sub(source.position, surface.position);
                const auto r2 = Dot(to, to);
                if (r2 < 1e-8f || r2 >= source.range * source.range || Dot(to, surface.normal) <= 0)
                    continue;
                const auto r = std::sqrt(r2);
                const Vec d = Scale(to, 1 / r);
                float cone = 1;
                if (source.outer > -1)
                {
                    const auto cosine = -Dot(d, source.direction);
                    if (cosine <= source.outer)
                        continue;
                    const auto a = std::clamp((cosine - source.outer) / (source.inner - source.outer), 0.f, 1.f);
                    cone = a * a * (3 - 2 * a);
                }
                if (Trace<true>(Ray(surface.position, d), r - .0005f).hit)
                    continue;
                const auto q = r2 / (source.range * source.range);
                const float falloff = 1 - q * q;
                result = Add(result, Scale(source.power, Dot(d, surface.normal) * cone * falloff * falloff /
                                                             (Pi * (r2 + source.radius * source.radius))));
            }
            return Mul(result, surface.albedo);
        }

        static auto RadicalInverse(unsigned i, unsigned base) -> float
        {
            float value = 0, stride = 1.f / base;
            while (i)
            {
                value += (i % base) * stride;
                i /= base;
                stride /= base;
            }
            return value;
        }

        static auto Direction(Vec normal, float u, float v) -> Vec
        {
            const Vec axis = std::abs(normal[1]) < .9f ? Vec{0, 1, 0} : Vec{1, 0, 0};
            const Vec tangent = Unit(Cross(axis, normal));
            const Vec bitangent = Cross(normal, tangent);
            const float radius = std::sqrt(u), angle = 2 * Pi * v;
            return Add(Scale(normal, std::sqrt(1 - u)),
                       Add(Scale(tangent, radius * std::cos(angle)), Scale(bitangent, radius * std::sin(angle))));
        }

      public:
        // Geometry must stay alive and immutable throughout the experiment.
        // Supply the same per-frame cart or lab sphere translation as the view.
        Integrator(const Geometry &geometry, const Frame &frame, Vec displacement = {}) : m_geometry(geometry)
        {
            for (unsigned k = 0; k < 256; ++k)
            {
                const auto x = k / 255.f;
                m_linear[k] = x <= .04045f ? x / 12.92f : std::pow((x + .055f) / 1.055f, 2.4f);
            }
            m_positions.reserve(geometry.vertices.size());
            for (const auto &vertex : geometry.vertices)
            {
                auto p = vertex.position;
                if (vertex.tags[3] < 0)
                    p = Add(p, displacement);
                if (vertex.tags[3] == 1)
                    p[1] = std::min(p[1] + frame.shutter, 2.125f);
                m_positions.push_back(p);
            }
            m_triangles.reserve(geometry.indices.size() / 3);
            for (const auto &batch : geometry.opaque)
            {
                if (batch.material >= geometry.materials.size() || batch.count % 3 ||
                    batch.first > geometry.indices.size() || batch.count > geometry.indices.size() - batch.first)
                    throw std::invalid_argument("Invalid reference triangle batch");
                const auto &m = geometry.materials[batch.material];
                if (!m.width || !m.height || m.maps[0].size() != std::size_t(m.width) * m.height * 4 ||
                    m.maps[2].size() != m.maps[0].size())
                    throw std::invalid_argument("Invalid reference material");
                for (unsigned i = 0; i < batch.count; i += 3)
                {
                    const unsigned j = batch.first + i;
                    for (int k = 0; k < 3; ++k)
                        if (geometry.indices[j + k] >= m_positions.size())
                            throw std::invalid_argument("Invalid reference index");
                    const auto center = Scale(Add(Point(j), Add(Point(j + 1), Point(j + 2))), 1.f / 3);
                    m_triangles.push_back({center, j, batch.material});
                }
            }
            if (m_triangles.empty())
                throw std::invalid_argument("No opaque reference geometry");
            m_nodes.reserve(m_triangles.size() * 2 / 3 + 1);
            Build(0, unsigned(m_triangles.size()));
            for (const auto &l : frame.lights)
                if (l.enabled && l.intensity > 0)
                    m_sources.push_back({l.position, Scale(l.color, l.intensity), Unit(l.direction), l.radius, l.range,
                                         std::cos(l.inner * Pi / 180), l.spot ? std::cos(l.outer * Pi / 180) : -1.f});
        }

        // Camera-centre ray per pixel, diffuse paths sampled with a randomly
        // shifted four-dimensional Halton sequence. The cosine PDF cancels
        // the BRDF and cosine factors, leaving one albedo per path vertex.
        auto Estimate(Vec eye, Vec direction, unsigned count, unsigned seed, Vec dx = {}, Vec dy = {}) const -> Pixel
        {
            if (!count)
                throw std::invalid_argument("Reference sample count is zero");
            Surface surface;
            if (!SurfaceAt(Ray(eye, Unit(direction)), surface, true))
                return {};
            // Approximate the primary texture footprint without moving the
            // shading point across silhouette or material boundaries.
            if (dx != Vec{} || dy != Vec{})
            {
                Vec sum{};
                unsigned accepted = 0;
                for (int j = 0; j < 4; ++j)
                    for (int i = 0; i < 4; ++i)
                    {
                        const Vec sub = Add(Scale(dx, (i - 1.5f) * .25f), Scale(dy, (j - 1.5f) * .25f));
                        Surface tap;
                        if (SurfaceAt(Ray(eye, Unit(Add(direction, sub))), tap, true) &&
                            tap.primitive == surface.primitive)
                        {
                            sum = Add(sum, tap.albedo);
                            ++accepted;
                        }
                    }
                if (accepted)
                    surface.albedo = Scale(sum, 1.f / accepted);
            }
            Pixel pixel{Direct(surface)};
            Row shift;
            for (auto &s : shift)
            {
                seed = 1664525u * seed + 1013904223u;
                s = float(seed >> 8) / 16777216;
            }
            for (unsigned i = 0; i < count; ++i)
            {
                const auto sample = [&](unsigned k, unsigned base) {
                    const float x = RadicalInverse(i, base) + shift[k];
                    return x - std::floor(x);
                };
                Surface first, second;
                const Vec d = Direction(surface.normal, sample(0, 2), sample(1, 3));
                if (!SurfaceAt(Ray(surface.position, d), first, false))
                    continue;
                const Vec direct = Direct(first);
                pixel.first = Add(pixel.first, direct);
                for (int k = 0; k < 3; ++k)
                    pixel.firstLimited[k] += std::min(direct[k], 4.f);
                const Vec bounce = Direction(first.normal, sample(2, 5), sample(3, 7));
                if (SurfaceAt(Ray(first.position, bounce), second, false))
                    pixel.second = Add(pixel.second, Mul(first.albedo, Direct(second)));
            }
            pixel.first = Mul(surface.albedo, Scale(pixel.first, 1.f / count));
            pixel.firstLimited = Mul(surface.albedo, Scale(pixel.firstLimited, 1.f / count));
            pixel.second = Mul(surface.albedo, Scale(pixel.second, 1.f / count));
            return pixel;
        }

        auto PixelAt(const Frame &frame, unsigned x, unsigned y, unsigned width, unsigned height, unsigned count,
                     unsigned seed) const -> Pixel
        {
            if (x >= width || y >= height)
                throw std::out_of_range("Reference pixel outside image");
            const auto v = frame.forward;
            const auto right = std::hypot(v[0], v[2]) < 1e-6f ? Vec{1, 0, 0} : Unit(Cross(v, {0, 1, 0}));
            const auto up = Cross(right, v);
            const auto u = (2.f * x + 1 - width) * frame.tanHalfFov / height;
            const auto w = (height - 1.f - 2.f * y) * frame.tanHalfFov / height;
            const auto ray = Add(v, Add(Scale(right, u), Scale(up, w)));
            // Mix neighbours before generating per-pixel shifts.
            unsigned state = seed + x + width * y;
            state = (state ^ (state >> 16)) * 0x7feb352du;
            state = (state ^ (state >> 15)) * 0x846ca68bu;
            const float size = 2 * frame.tanHalfFov / height;
            return Estimate(frame.eye, ray, count, state ^ (state >> 16), Scale(right, size), Scale(up, size));
        }
    };
} // namespace NGIN::Renderer::Interior::Reference
