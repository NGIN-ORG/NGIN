#include "Radiance.hpp"
#include "Geometry.hpp"
#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>

namespace NGIN::Renderer::Terrain
{
    namespace
    {
        auto Position(const Vertex& v) -> Point
        {
            return {v.x, v.y, v.z};
        }

        auto Minus(Point a, Point b) -> Point
        {
            return {a[0] - b[0], a[1] - b[1], a[2] - b[2]};
        }

        // A small stratified footprint keeps GI hit shading independent of
        // the display mips. The raster pass retains the full material.
        auto Reflectance(const Model& m, const Vertex& a, const Vertex& b, const Vertex& c) -> Point
        {
            Point tint{(a.r + b.r + c.r) / 3, (a.g + b.g + c.g) / 3, (a.b + b.b + c.b) / 3};
            // Directed ground carries material weights, not reflected RGB.
            if (m.id == 115 && a.u >= 1.5f)
            {
                const float stone = tint[0], bank = tint[1], dry = tint[2];
                const float path = std::clamp((a.u + b.u + c.u) / 3 - 2, 0.f, 1.f);
                const float litter = (a.v + b.v + c.v) / 3;
                tint = {.034f + .047f * dry, .076f + .037f * dry, .012f + .005f * dry};
                auto blend = [&](Point color, float weight) {
                    for (int i = 0; i < 3; ++i) tint[i] = std::lerp(tint[i], color[i], weight);
                };
                blend({.078f, .05f, .023f}, litter);
                blend({.112f, .07f, .031f}, path);
                blend({.11f, .087f, .06f}, bank);
                blend({.135f, .129f, .12f}, stone);
            }
            if (m.albedo.empty())
                return tint;
            if (m.albedo.size() != 512 * 512 * 4)
                throw std::runtime_error("Invalid ray material");
            static const auto linear = []
            {
                std::array<float, 256> result{};
                for (unsigned i = 0; i < 256; ++i)
                {
                    const float x = float(i) / 255;
                    result[i] = x <= .04045f ? x / 12.92f : std::pow((x + .055f) / 1.055f, 2.4f);
                }
                return result;
            }();
            const auto wrap = [](float x) { return std::min(511u, unsigned((x - std::floor(x)) * 512)); };
            Point color{};
            for (auto v : {&a, &b, &c})
            {
                const auto x = wrap((a.u + b.u + c.u + 3 * v->u) / 6);
                const auto y = wrap((a.v + b.v + c.v + 3 * v->v) / 6);
                for (unsigned i = 0; i < 3; ++i)
                    color[i] += tint[i] * linear[m.albedo[4 * (x + y * 512) + i]] / 3;
            }
            return color;
        }

        void Subdivide(RayScene& scene, unsigned first, unsigned end)
        {
            RayNode node{};
            node.lower.fill(std::numeric_limits<float>::max());
            node.upper.fill(std::numeric_limits<float>::lowest());
            for (unsigned i = first; i < end; ++i)
            {
                const auto& t = scene.triangles[i];
                for (unsigned j = 0; j < 3; ++j)
                {
                    node.lower[j] = std::min(node.lower[j], t.a[j] + std::min({0.f, t.edge1[j], t.edge2[j]}) - .0001f);
                    node.upper[j] = std::max(node.upper[j], t.a[j] + std::max({0.f, t.edge1[j], t.edge2[j]}) + .0001f);
                }
            }
            const auto index = scene.nodes.size();
            node.first = first;
            scene.nodes.push_back(node);
            if (end - first > 4)
            {
                const auto extent = Minus(node.upper, node.lower);
                const auto axis = std::max_element(extent.begin(), extent.end()) - extent.begin();
                const auto center = [axis](const RayTriangle& t)
                { return t.a[axis] + (t.edge1[axis] + t.edge2[axis]) / 3; };
                const unsigned mid = first + (end - first) / 2;
                auto it = scene.triangles.begin();
                std::nth_element(it + first, it + mid, it + end,
                                 [&](auto& a, auto& b) { return center(a) < center(b); });
                Subdivide(scene, first, mid);
                Subdivide(scene, mid, end);
            }
            // Low three bits store the leaf size, zero denotes an interior node.
            scene.nodes[index].next = (unsigned(scene.nodes.size()) << 3) | (end - first > 4 ? 0u : end - first);
        }
    } // namespace

    void RayScene::Append(const Geometry& geometry)
    {
        for (const auto& m : geometry.models)
        {
            if (!m.worldSpace || (m.id >= 300 && m.id < 400))
                continue;
            if (m.indices.size() % 3)
                throw std::runtime_error("Incomplete ray triangle");
            for (std::size_t i = 0; i < m.indices.size(); i += 3)
            {
                const auto& a = m.vertices.at(m.indices[i]);
                const auto& b = m.vertices.at(m.indices[i + 1]);
                const auto& c = m.vertices.at(m.indices[i + 2]);
                const auto u = Minus(Position(b), Position(a)), v = Minus(Position(c), Position(a));
                Point n{u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2], u[0] * v[1] - u[1] * v[0]};
                const float length = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
                if (length < 1.e-8f)
                    continue;
                if (!std::isfinite(length))
                    throw std::runtime_error("Non-finite ray triangle");
                for (auto& d : n)
                    d /= length;
                auto rgb = Reflectance(m, a, b, c);
                triangles.push_back({Position(a), m.id >= 400 ? 1.f : 0.f, u, rgb[0], v, rgb[1], n, rgb[2]});
            }
        }
    }

    void RayScene::Build()
    {
        if (triangles.empty() || triangles.size() > 4000000)
            throw std::runtime_error("Invalid GI triangle count");
        nodes.clear();
        nodes.reserve(triangles.size());
        Subdivide(*this, 0, unsigned(triangles.size()));
    }

    auto RayScene::Vertices() const -> std::vector<Point>
    {
        std::vector<Point> result;
        result.reserve(triangles.size() * 3);
        for (const auto& t : triangles)
        {
            result.push_back(t.a);
            for (const auto& edge : {t.edge1, t.edge2})
                result.push_back({t.a[0] + edge[0], t.a[1] + edge[1], t.a[2] + edge[2]});
        }
        return result;
    }
} // namespace NGIN::Renderer::Terrain
