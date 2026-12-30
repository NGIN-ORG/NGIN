#pragma once

#include "Types.hpp"
#include <iterator>

namespace NGIN::Renderer::Woodland::Butterfly
{
    constexpr unsigned Body = 18, Forewing = 19, Hindwing = 20;
    // Conservative range of Flight in Butterfly.hlsli, including the wings.
    constexpr Vec3 Reach{1.35f, .52f, 1.35f};

    // Every part of an insect shares one exactly representable hinge. This
    // keeps the spans symmetrical even at the outer edge of the forest.
    inline void Build(TriangleSink emit, void* context, Vec3 point, unsigned seed)
    {
        const auto snap = [](float v) { return std::round(v * 16) / 16; };
        const Vec3 origin{snap(point.x), snap(point.y), snap(point.z)};
        const unsigned root = DetailRoot(origin);
        const float span = .044f + .003f * float(seed % 5);
        const auto at = [&](Vec3 p) { return origin + p * span; };
        constexpr Vec3 brown{.24f,.13f,.08f}, black{.093f,.066f,.042f};
        constexpr Vec3 scales[]{{1,.55f,.13f}, {.26f,.75f,1}, {1,.94f,.57f}, {1,.36f,.14f}};
        const auto tint = scales[(seed >> 3) % 4];
        const auto body = [&](Vec3 a, Vec3 b, Vec3 c, Vec3 color) {
            emit(context, at(a), at(b), at(c), color, Body | root, {});
        };
        // The thorax is widest at the wing joints, tapering into the abdomen.
        constexpr Vec3 head{0,.023f,.26f}, tail{0,-.044f,-.57f};
        constexpr Vec3 top{0,.078f,.069f}, bottom{0,-.078f,.069f};
        for (float side : {-1.f, 1.f})
        {
            const Vec3 joint{.003f*side / span, 0, .057f};
            body(head, joint, top, black);
            body(head, bottom, joint, brown);
            body(tail, top, joint, brown);
            body(tail, joint, bottom, black);
            body(head, {.027f*side,.047f,.21f}, {.21f*side,.19f,.56f}, black);

            // Each fan runs from a shared wing joint to a scalloped edge.
            // The shader uses these three corner roles to draw veins.
            const auto wing = [&](unsigned type, const auto& outline, Vec3 color) {
                for (unsigned i = 1; i < std::size(outline); ++i)
                {
                    const auto rim = [&](Vec3 v) { return at({side*v.x, v.y, v.z}); };
                    emit(context, at(joint), rim(outline[i-1]), rim(outline[i]), color, root | type, {});
                }
            };
            constexpr Vec3 front[]{
                {.37f,.052f,.39f}, {.72f,.055f,.57f}, {.96f,.022f,.60f}, {1,.01f,.51f},
                {.94f,.006f,.32f}, {.91f,.01f,.16f}, {.82f,.022f,.022f}, {.69f,.044f,-.14f},
                {.39f,.033f,-.09f}, {.13f,.01f,-.026f}};
            constexpr Vec3 rear[]{
                {.52f,-.031f,.022f}, {.68f,-.024f,-.066f}, {.77f,-.03f,-.24f}, {.68f,-.04f,-.40f},
                {.62f,-.048f,-.53f}, {.48f,-.061f,-.59f}, {.33f,-.074f,-.65f}, {.24f,-.063f,-.56f},
                {.14f,-.052f,-.47f}, {.055f,-.03f,-.26f}};
            wing(Forewing, front, tint);
            wing(Hindwing, rear, tint * .91f);
        }
    }
}
