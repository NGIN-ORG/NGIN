#pragma once

#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

namespace NGIN::Renderer::Harbor
{
    struct Vec3
    {
        float x, y, z;
    };

    constexpr auto operator+(Vec3 a, Vec3 b) -> Vec3 { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
    constexpr auto operator-(Vec3 a, Vec3 b) -> Vec3 { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
    constexpr auto operator*(Vec3 a, float b) -> Vec3 { return {a.x * b, a.y * b, a.z * b}; }

    inline auto Unit(Vec3 a) -> Vec3
    {
        return a * (1.f / std::sqrt(a.x * a.x + a.y * a.y + a.z * a.z));
    }

    constexpr auto Cross(Vec3 a, Vec3 b) -> Vec3
    {
        return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
    }

    // The first eight surfaces have streamable detail maps. Vertex tints are sRGB.
    enum class Surface : std::uint32_t
    {
        Plaster, Roof, Stone, Wood, Leaf, Rock, Fabric, Metal,
        Water, Glass, Glow, Foam, Gull
    };
    constexpr std::size_t MapCount = 8;

    struct Vertex
    {
        Vec3 position;
        float u;
        Vec3 normal;
        float v;
        Vec3 tint;
        Surface surface;
        Vec3 boatPivot{};
        float boatPhase{};
    };
    static_assert(sizeof(Vertex) == 64);

    struct Scene
    {
        std::vector<Vertex> vertices;
        std::vector<std::uint32_t> indices;
        std::uint32_t shadowIndexCount{};
    };

    struct Shot { Vec3 eye, target; };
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
