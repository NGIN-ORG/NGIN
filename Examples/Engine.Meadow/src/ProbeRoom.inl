#pragma once

#include "Geometry.hpp"
#include <NGIN/Renderer/Terrain/Radiance.hpp>

#include <NGIN/Scene/Landscape.hpp>

#include <algorithm>

namespace Meadow
{
    using namespace NGIN::Renderer::Terrain;
    namespace
    {
        [[nodiscard]] auto ProbeRoomCamera() -> NGIN::Scene::CameraKey
        {
            return {0, 0.f, 1.65f, 2.45f, 0.f, -.06f, 1.08f};
        }

        // Use the ordinary architecture materials, traversal and receiver path.
        // Winding matters for probe classification even with two-sided rasterization.
        [[nodiscard]] auto ProbeRoom(float door, bool sealed, bool uniform) -> Geometry
        {
            Geometry scene;
            scene.models.resize(sealed ? 1 : 2);
            Model& stone = scene.models.front();
            stone.id = 222;
            stone.worldSpace = true;
            Model& source = scene.models.back();
            if (!sealed)
            {
                source.id = 400;
                source.worldSpace = true;
            }

            const auto face = [](Model& model, Point lo, Point hi, unsigned axis, bool positive, Point colour)
            {
                const unsigned u = (axis + 1) % 3, v = (axis + 2) % 3;
                Point a = lo, b = lo, c = lo, d = lo, n{};
                b[u] = c[u] = hi[u];
                c[v] = d[v] = hi[v];
                if (!positive)
                    std::swap(b, d);
                n[axis] = positive ? 1.f : -1.f;
                const auto vertex = [&](Point p, float s, float t)
                {
                    model.vertices.push_back({p[0], p[1], p[2], n[0], n[1], n[2], s, t,
                                              colour[0], colour[1], colour[2], 0.f});
                };
                const auto base = static_cast<unsigned>(model.vertices.size());
                vertex(a, 0, 0);
                vertex(b, 1, 0);
                vertex(c, 1, 1);
                vertex(d, 0, 1);
                for (unsigned index : {0u, 1u, 2u, 0u, 2u, 3u})
                    model.indices.push_back(base + index);
            };

            // In the uniform case every ray in the receiver's front hemisphere
            // terminates on one of five constant radiance faces. E / pi = 0.4.
            constexpr Point lo{-3, 0, -3}, hi{3, 3.75f, 3};
            constexpr Point neutral{.64f, .64f, .64f}, white{.4f, .4f, .4f}, warm{1.25f, .75f, .38f};
            const bool divider = !sealed && !uniform;
            for (unsigned axis = 0; axis < 3; ++axis)
            {
                Point upper = lo;
                upper[axis] = hi[axis];
                const bool rear = axis == 2;
                const bool lit = rear ? divider : uniform;
                face(lit ? source : stone, lo, hi, axis, true, lit ? (rear ? warm : white) : neutral);
                face(uniform ? source : stone, upper, hi, axis, false, uniform ? white : neutral);
            }
            if (!divider)
                return scene;

            const auto block = [&](Point minCorner, Point maxCorner, Point colour)
            {
                for (unsigned axis = 0; axis < 3; ++axis)
                {
                    Point upper = minCorner;
                    upper[axis] = maxCorner[axis];
                    face(stone, minCorner, maxCorner, axis, false, colour);
                    face(stone, upper, maxCorner, axis, true, colour);
                }
            };
            // 62.5 mm divider with a 1.5 x 2.5 m opening. The sliding leaf
            // overlaps the jambs and lintel when closed, keeping the near room
            // optically sealed. The outer bounds never change with door travel.
            block({-3, 0, -.75f}, {-.75f, 3.75f, -.6875f}, neutral);
            block({.75f, 0, -.75f}, {3, 3.75f, -.6875f}, neutral);
            block({-.75f, 2.5f, -.75f}, {.75f, 3.75f, -.6875f}, neutral);
            const float offset = 1.75f * std::clamp(door, 0.f, 1.f);
            block({offset - .8125f, 0, -.8125f}, {offset + .8125f, 2.5625f, -.75f}, neutral);

            // Contrasting reveals and two low plinths flank the clear central
            // floor strip used to measure transport through the opening.
            constexpr Point trim{.14f, .12f, .09f};
            block({-.8125f, 0, -.6875f}, {-.75f, 2.5f, -.625f}, trim);
            block({.75f, 0, -.6875f}, {.8125f, 2.5f, -.625f}, trim);
            block({-.8125f, 2.5f, -.6875f}, {.8125f, 2.5625f, -.625f}, trim);
            block({-1.8125f, 0, -.4375f}, {-1.0625f, .9375f, .3125f}, {.57f, .12f, .07f});
            block({1.0625f, 0, -.4375f}, {1.8125f, .5625f, .3125f}, {.05f, .32f, .35f});
            return scene;
        }
    } // namespace
} // namespace Meadow
