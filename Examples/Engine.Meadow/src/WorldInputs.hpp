#pragma once

#include <NGIN/Renderer/Terrain/Tile.hpp>
#include <NGIN/Scene/Landscape.hpp>
#include <algorithm>
#include <utility>
#include <vector>

namespace Meadow
{
    using namespace NGIN::Renderer::Terrain;
    // Both the live stream and the cooker consume this ordered projection of
    // one immutable document. Wind and the camera path are playback state.
    [[nodiscard]] inline auto SameInputs(const NGIN::Scene::Landscape& a, const NGIN::Scene::Landscape& b) -> bool
    {
        return a.world == b.world && std::ranges::equal(a.strokes, b.strokes) && std::ranges::equal(a.trees, b.trees);
    }

    [[nodiscard]] inline auto PageInputs(Tile tile, const NGIN::Scene::Landscape& source) -> NGIN::Scene::Landscape
    {
        using namespace NGIN::Scene;
        // Legacy scatter samples beyond the edge for flares, branches and
        // rocks. Directed roots use only their local ground triangle and
        // smoothing reads only the immutable base. One 4 m site bounds a
        // 3 m spacing comparison plus a 1 m normal stencil. This halo grants
        // read access only. Emission still obeys half-open page ownership.
        const float margin = source.world.id ? 4.f : 16.f;
        const auto intersects = [&](float x0, float z0, float x1, float z1, float radius) {
            const float extent = radius + margin;
            return x1 + extent >= tile.x && x0 - extent <= tile.x + tile.size &&
                   z1 + extent >= tile.z && z0 - extent <= tile.z + tile.size;
        };
        const auto disk = [&](const auto& s) { return intersects(s.x, s.z, s.x, s.z, s.radius); };
        Landscape local;
        for (const auto& stroke : source.strokes)
            if (disk(stroke))
                local.strokes.PushBack(stroke);
        for (const auto& tree : source.trees)
            if (intersects(tree.x, tree.z, tree.x, tree.z, 0))
                local.trees.PushBack(tree);

        const auto& world = source.world;
        auto& out = local.world;
        out.id = world.id;
        out.seed = world.seed;
        out.base = world.base;
        out.relief = world.relief;
        for (const auto& s : world.sculpts)
            if (disk(s))
                out.sculpts.PushBack(s);
        for (const auto& zone : world.zones)
            if (disk(zone))
                out.zones.PushBack(zone);
        for (const auto& pad : world.protections)
            if (disk(pad))
                out.protections.PushBack(pad);
        for (const auto& s : world.suppressions)
            if (intersects(4.f * s.x, 4.f * s.z, 4.f * s.x + 4, 4.f * s.z + 4, 0))
                out.suppressions.PushBack(s);

        // Bound each road/river span separately. A lake also owns its
        // interior, even if none of its banks intersect the current page.
        const auto spans = [&](const Route& route) -> std::pair<std::size_t, std::size_t> {
            const auto radius = .5f * route.width + route.shoulder;
            const auto& points = route.points;
            if (points.Size() < 2)
                return {};
            if (route.kind == RouteKind::Lake)
            {
                const auto x = std::ranges::minmax(points, {}, &Anchor::x);
                const auto z = std::ranges::minmax(points, {}, &Anchor::z);
                return {0, intersects(x.min.x, z.min.z, x.max.x, z.max.z, radius) ? points.Size() : 0};
            }
            std::size_t first = points.Size(), last = 0;
            for (std::size_t i = 1; i < points.Size(); ++i)
            {
                const auto& a = points[i - 1];
                const auto& b = points[i];
                if (intersects(std::min(a.x, b.x), std::min(a.z, b.z), std::max(a.x, b.x), std::max(a.z, b.z),
                               radius))
                {
                    first = std::min(first, i - 1);
                    last = i + 1;
                }
            }
            return {first, last};
        };
        // Follow outlet references both ways. Comparing this closure on
        // both snapshots also invalidates the former drainage basin.
        const auto& routes = world.routes;
        std::vector<unsigned char> used(routes.Size());
        std::vector<std::size_t> queue;
        for (std::size_t i = 0; i < routes.Size(); ++i)
            if (spans(routes[i]).second)
            {
                used[i] = 1;
                queue.push_back(i);
            }
        for (std::size_t n = 0; n < queue.size(); ++n)
        {
            const auto& from = routes[queue[n]];
            for (std::size_t i = 0; i < routes.Size(); ++i)
                if (!used[i] && (routes[i].outlet == from.id || from.outlet == routes[i].id))
                {
                    used[i] = 1;
                    queue.push_back(i);
                }
        }
        for (std::size_t i = 0; i < routes.Size(); ++i)
            if (used[i])
            {
                const auto& route = routes[i];
                out.routes.PushBack(route);
                // A polyline road only reads the nearest segment. Include
                // intervening spans on hairpins to avoid making a shortcut.
                // Connected watercourses keep the complete upstream profile.
                if (route.kind == RouteKind::Road && !route.outlet)
                {
                    const auto [first, last] = spans(route);
                    if (last && last - first < route.points.Size())
                    {
                        auto& points = out.routes[out.routes.Size() - 1].points;
                        points.Clear();
                        for (auto k = first; k < last; ++k)
                            points.PushBack(route.points[k]);
                    }
                }
            }
        return local;
    }
}
