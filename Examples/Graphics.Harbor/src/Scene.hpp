#pragma once

#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

namespace Harbor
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

    auto BuildScene() -> Scene;
}
