#include <NGIN/Renderer/LightStream.hpp>
#include "LightGrid.hpp"
#include <algorithm>
#include <bitset>
#include <cmath>
#include <limits>
#include <stdexcept>

namespace NGIN::Renderer
{
    namespace
    {
        using Point = std::array<float, 3>;
        constexpr unsigned LeafSize = 8;

        auto Power(const Scene::Light& light) -> float
        {
            return light.intensity * std::ranges::max(light.color);
        }

        // Positive planes face the camera interior. Evaluate the maximum
        // projection over a box of centers, then include the light radius.
        // Leave the actual cone and per-cluster rejection to LightGrid.
        struct Volume
        {
            Point center;
            double radius;
            std::array<std::array<double, 3>, 5> normals{};
            unsigned count{};

            Volume(Point point, float reach, const LightView* camera) : center(point), radius(reach)
            {
                if (!std::isfinite(reach) || reach < 0 ||
                    !std::ranges::all_of(point, [](float v) { return std::isfinite(v); }))
                    throw std::invalid_argument("Invalid light stream region");
                if (!camera) return;
                if (!Detail::ValidLightView(*camera))
                    throw std::invalid_argument("Invalid light stream camera");
                const auto plane = [&](Point axis, double sign, double slope) {
                    auto& normal = normals[count++];
                    for (int i = 0; i < 3; ++i) normal[i] = sign * axis[i] + slope * camera->forward[i];
                    const double length = std::hypot(normal[0], normal[1], normal[2]);
                    for (auto& v : normal) v /= length;
                };
                plane(camera->forward, 1, 0);
                for (int sign : {-1, 1})
                {
                    plane(camera->right, sign, double(camera->tanHalfFov) * camera->aspect);
                    plane(camera->up, sign, camera->tanHalfFov);
                }
            }

            // Negative means outside. Otherwise return squared distance to
            // the nearest possible light center for best-first traversal.
            auto Distance(const Point& low, const Point& high, double range) const -> double
            {
                double d2 = 0;
                for (int axis = 0; axis < 3; ++axis)
                {
                    const double delta = double(std::clamp(center[axis], low[axis], high[axis])) - center[axis];
                    d2 += delta * delta;
                }
                if (d2 > (radius + range) * (radius + range)) return -1;
                for (unsigned i = 0; i < count; ++i)
                {
                    const auto& n = normals[i];
                    double extent = range;
                    for (int axis = 0; axis < 3; ++axis)
                    {
                        const double p = n[axis] >= 0 ? high[axis] : low[axis];
                        extent += (p - center[axis]) * n[axis];
                    }
                    if (extent < 0) return -1;
                }
                return d2;
            }
        };

        // Match the projected influence used by the local shadow scheduler.
        auto Score(double power, double range, double distance2) -> double
        {
            const auto r2 = range * range;
            return power * r2 / (r2 + distance2);
        }
    }

    LightStream::LightStream(std::span<const WorldLight> world)
    {
        if (world.size() > std::numeric_limits<unsigned>::max() / 2)
            throw std::invalid_argument("Too many world lights");
        m_sources.assign(world.begin(), world.end());
        std::ranges::sort(m_sources, {}, &WorldLight::key);
        std::uint64_t last{};
        for (const auto& source : m_sources)
        {
            if (source.key == last || !source.light.Valid())
                throw std::invalid_argument("World lights need unique nonzero keys and valid source lights");
            last = source.key;
        }
        std::erase_if(m_sources, [](const auto& s) { return !s.light.enabled || !Power(s.light); });
        if (!m_sources.empty()) Build(0, unsigned(m_sources.size()));
    }

    auto LightStream::Build(unsigned begin, unsigned end) -> unsigned
    {
        const auto index = unsigned(m_nodes.size());
        m_nodes.emplace_back();
        Node node{m_sources[begin].light.position, m_sources[begin].light.position};
        node.begin = begin;
        node.end = end;
        for (unsigned i = begin; i < end; ++i)
        {
            const auto& light = m_sources[i].light;
            for (int axis = 0; axis < 3; ++axis)
            {
                node.low[axis] = std::min(node.low[axis], light.position[axis]);
                node.high[axis] = std::max(node.high[axis], light.position[axis]);
            }
            node.range = std::max(node.range, light.range);
            node.power = std::max(node.power, Power(light));
        }
        const auto first = m_sources.begin() + begin;
        const auto last = m_sources.begin() + end;
        if (end - begin <= LeafSize)
            std::sort(first, last, [](const auto& a, const auto& b) { return a.key < b.key; });
        else
        {
            int axis = 0;
            for (int i = 1; i < 3; ++i)
                if (node.high[i] - node.low[i] > node.high[axis] - node.low[axis]) axis = i;
            const auto mid = begin + (end - begin) / 2;
            std::nth_element(first, m_sources.begin() + mid, last, [axis](const auto& a, const auto& b) {
                const auto x = a.light.position[axis], y = b.light.position[axis];
                return x < y || (x == y && a.key < b.key);
            });
            node.left = Build(begin, mid);
            node.right = Build(mid, end);
        }
        m_nodes[index] = node;
        return index;
    }

    auto LightStream::Camera(ActiveLights& active, const LightView& view, float radius,
                             LightStreamBudget budget) const -> LightStreamStats
    {
        return Query(active, view.eye, radius, &view, budget);
    }

    auto LightStream::Region(ActiveLights& active, Point center, float radius,
                             LightStreamBudget budget) const -> LightStreamStats
    {
        return Query(active, center, radius, nullptr, budget);
    }

    auto LightStream::Query(ActiveLights& active, Point center, float radius, const LightView* camera,
                            LightStreamBudget budget) const -> LightStreamStats
    {
        if (!budget.capacity || budget.capacity > Scene::MaxLights || !budget.nodeTests || !budget.lightTests ||
            !(budget.retention >= 1 && std::isfinite(budget.retention)))
            throw std::invalid_argument("Invalid light stream budget");
        const Volume volume(center, radius, camera);
        auto& pending = active.m_queue;
        auto& candidates = active.m_candidates;
        pending.clear();
        candidates.clear();
        const auto better = [](const auto& a, const auto& b) {
            return a.score > b.score || (a.score == b.score && a.key < b.key);
        };
        const auto lower = [&](const auto& a, const auto& b) { return better(b, a); };

        LightStreamStats stats{.indexed = unsigned(m_sources.size())};
        stats.unvisited = stats.indexed;
        const auto enqueue = [&](unsigned index) {
            if (stats.nodeTests == budget.nodeTests) return;
            ++stats.nodeTests;
            const auto& node = m_nodes[index];
            const auto d2 = volume.Distance(node.low, node.high, node.range);
            if (d2 < 0)
            {
                stats.unvisited -= node.end - node.begin;
                return;
            }
            pending.push_back({Score(node.power, node.range, d2), node.begin, index});
            std::push_heap(pending.begin(), pending.end(), lower);
        };
        if (stats.indexed) enqueue(0);
        while (!pending.empty() && stats.lightTests < budget.lightTests)
        {
            std::pop_heap(pending.begin(), pending.end(), lower);
            const auto& node = m_nodes[pending.back().index];
            pending.pop_back();
            if (node.left)
            {
                enqueue(node.left);
                enqueue(node.right);
                continue;
            }
            for (unsigned i = node.begin; i < node.end && stats.lightTests < budget.lightTests; ++i)
            {
                --stats.unvisited;
                ++stats.lightTests;
                const auto& [key, light] = m_sources[i];
                const auto d2 = volume.Distance(light.position, light.position, light.range);
                if (d2 < 0) continue;
                const auto score = Score(Power(light), light.range, d2);
                const bool incumbent = std::ranges::binary_search(active.m_keys, key);
                candidates.push_back({incumbent ? score * budget.retention : score, key, i});
            }
        }
        stats.eligible = unsigned(candidates.size());
        if (stats.eligible > budget.capacity)
        {
            stats.overflow = stats.eligible - budget.capacity;
            std::nth_element(candidates.begin(), candidates.begin() + budget.capacity, candidates.end(), better);
            candidates.resize(budget.capacity);
        }
        std::ranges::sort(candidates, {}, &ActiveLights::Rank::key);

        // Reserve every old ID until the handoff is complete. An incoming
        // light must not inherit the outgoing light's shadow residency.
        std::bitset<65536> reserved;
        for (const auto& light : active.m_lights) reserved.set(light.id);
        std::array<unsigned, Scene::MaxLights> ids{};
        unsigned old{};
        for (unsigned i = 0; i < candidates.size(); ++i)
        {
            const auto key = candidates[i].key;
            while (old < active.m_keys.size() && active.m_keys[old] < key) ++old;
            if (old < active.m_keys.size() && active.m_keys[old] == key)
            {
                ids[i] = active.m_lights[old].id;
                ++stats.retained;
            }
            else
            {
                while (reserved[active.m_nextId]) active.m_nextId = active.m_nextId % 65535 + 1;
                ids[i] = active.m_nextId;
                active.m_nextId = active.m_nextId % 65535 + 1;
            }
        }
        active.m_keys.resize(candidates.size());
        active.m_lights.resize(candidates.size());
        for (unsigned i = 0; i < candidates.size(); ++i)
        {
            active.m_keys[i] = candidates[i].key;
            active.m_lights[i] = m_sources[candidates[i].index].light;
            active.m_lights[i].id = ids[i];
        }
        return stats;
    }
}
