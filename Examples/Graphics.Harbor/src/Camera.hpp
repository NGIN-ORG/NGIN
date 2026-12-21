#pragma once

#include "Scene.hpp"
#include <algorithm>
#include <cmath>

namespace Harbor
{
    struct Shot { Vec3 eye, target; };

    // A closed Catmull-Rom rail, with a second curve for the point of interest.
    // Positions are in metres. Time is in seconds.
    inline auto Flythrough(float seconds, float yaw = 0, float pitch = 0, float zoom = 0) -> Shot
    {
        constexpr std::array keys{
            Shot{{ 12, 10.5f, 34}, { 0, 5.2f,  0}},
            Shot{{  3,  6.0f, 26}, {-4, 5.2f,  0}},
            Shot{{-12,  8.5f, 22}, {-6, 7.6f, -1}},
            Shot{{-17, 12.5f, 29}, {-1, 5.6f, -1}},
            Shot{{ -6, 14.5f, 40}, { 1, 4.1f,  0}},
            Shot{{ 10,  8.0f, 29}, { 5, 4.6f,  0}},
            Shot{{ 15,  5.0f, 18}, { 6, 4.5f,  2}},
            Shot{{ 19, 12.0f, 27}, { 3, 4.5f,  0}}};
        const auto t = std::fmod(seconds, 40.f) / 5.f;
        const auto k = static_cast<std::size_t>(t);
        const auto f = t - static_cast<float>(k);
        const auto curve = [&](Vec3 Shot::* member) {
            const Vec3 a = keys[(k + keys.size() - 1) % keys.size()].*member;
            const Vec3 b = keys[k].*member;
            const Vec3 c = keys[(k + 1) % keys.size()].*member;
            const Vec3 d = keys[(k + 2) % keys.size()].*member;
            return b + ((c - a) + ((a * 2.f - b * 5.f + c * 4.f - d) +
                   (b * 3.f - a - c * 3.f + d) * f) * f) * (0.5f * f);
        };
        auto target = curve(&Shot::target);
        const auto delta = curve(&Shot::eye) - target;
        const auto distance = std::sqrt(delta.x * delta.x + delta.y * delta.y + delta.z * delta.z);
        const auto azimuth = std::atan2(delta.x, delta.z) + yaw;
        const auto elevation = std::clamp(std::asin(delta.y / distance) + pitch, -0.10f, 1.33f);
        const auto radius = std::clamp(distance + zoom, 7.f, 68.f);
        const auto horizontal = std::cos(elevation) * radius;
        auto eye = target + Vec3{std::sin(azimuth) * horizontal, std::sin(elevation) * radius,
                                std::cos(azimuth) * horizontal};
        eye.y = std::max(eye.y, 1.3f);
        return {eye, target};
    }

    struct Row { Vec3 xyz; float w; };
    struct View
    {
        Row eyeTime, forwardTan, rightAspect, upGroups, sunShadow, lightRight, lightUp;
        std::array<float, 4> viewport;
    };
    static_assert(sizeof(View) == 128);

    inline auto MakeView(Shot camera, float time, bool shadows, float aspect, float width, float height,
                         std::uint32_t groupCount) -> View
    {
        const auto forward = Unit(camera.target - camera.eye);
        const Vec3 top{0, 1, 0};
        const auto right = Unit(Cross(forward, top));
        const auto sun = Unit(Vec3{-0.68f + 0.18f * std::sin(time * 0.15707963f), 0.8f, 0.53f});
        const auto lightRight = Unit(Cross(top, sun));
        const auto lightUp = Cross(sun, lightRight);
        return {{camera.eye, time}, {forward, std::tan(0.41015237f)}, {right, aspect},
                {Cross(right, forward), static_cast<float>(groupCount)}, {sun, shadows ? 1.f : 0.f},
                {lightRight, 1.f / 23.f}, {lightUp, 1.f / 23.f}, {width, height, 1.f / width, 1.f / height}};
    }
}
