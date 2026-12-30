#pragma once

#include <NGIN/Primitives.hpp>
#include <algorithm>
#include <cmath>
#include <compare>

namespace NGIN::Scene
{
    // Signed home cells remain stable when their output is regrouped for streaming.
    // Equality is always checked on the complete address, never the jitter seed.
    struct SiteAddress
    {
        UInt64 world{}, generator{}, layer{};
        Int32 x{}, z{};
        UInt32 slot{};
        auto operator<=>(const SiteAddress&) const = default;

        static constexpr auto Canopy(UInt64 worldId, Int32 i, Int32 j, UInt32 index = 0) -> SiteAddress
        {
            return {worldId, 1, 1, i, j, index};
        }
    };

    [[nodiscard]] inline auto HomeCell(double metres, double width = 4) -> Int32
    {
        return static_cast<Int32>(std::floor(metres / width));
    }

    namespace SiteDetail
    {
        constexpr auto Mix(UInt32 n) -> UInt32
        {
            n ^= n >> 16;
            n *= 0x7feb352du;
            n ^= n >> 15;
            n *= 0x846ca68bu;
            return n ^ (n >> 16);
        }

        constexpr auto Prefix(SiteAddress a, UInt32 seed) -> UInt32
        {
            for (const auto id : {a.world, a.generator, a.layer})
            {
                seed = Mix(seed + UInt32(id) + 0x9e3779b9u);
                seed = Mix(seed ^ UInt32(id >> 32));
            }
            return Mix(Mix(Mix(seed ^ UInt32(a.x)) ^ UInt32(a.z)) + a.slot);
        }
    }

    [[nodiscard]] constexpr auto SiteRandom(SiteAddress a, UInt32 seed, UInt32 stream) -> UInt32
    {
        return SiteDetail::Mix(SiteDetail::Prefix(a, seed) + stream * 0x9e3779b9u);
    }

    struct SiteCandidate
    {
        float x{}, z{}, chance{}, species{};
        UInt32 appearance{};
        float priority{};
        auto operator==(const SiteCandidate&) const -> bool = default;
    };

    [[nodiscard]] constexpr auto CanopySite(SiteAddress address, UInt32 seed) -> SiteCandidate
    {
        const auto prefix = SiteDetail::Prefix(address, seed);
        auto value = [prefix](UInt32 stream) { return SiteDetail::Mix(prefix + stream * 0x9e3779b9u); };
        auto unit = [&](UInt32 stream) { return float(value(stream) >> 8) * (1.f / 16777216.f); };
        return {4.f * address.x + .32f + 3.36f * unit(1), 4.f * address.z + .32f + 3.36f * unit(2),
                unit(3), unit(4), value(5) | 1u, unit(6)};
    }

    // One local maximum among eligible sites. A rejected neighbour cannot
    // trigger a chain of replacements across the rest of the world.
    template <class Eligible>
    [[nodiscard]] auto WinsSpacing(SiteAddress address, UInt32 seed, const SiteCandidate& site,
                                   float spacing, Eligible&& eligible) -> bool
    {
        if (spacing <= 0) return true;
        const auto cells = int(std::ceil(spacing / 4));
        for (int j = -cells; j <= cells; ++j)
            for (int i = -cells; i <= cells; ++i)
            {
                auto neighbour = address;
                neighbour.x += i;
                neighbour.z += j;
                const auto other = CanopySite(neighbour, seed);
                if (other.priority < site.priority || (other.priority == site.priority && neighbour <= address))
                    continue;
                const float dx = other.x - site.x, dz = other.z - site.z;
                if (dx * dx + dz * dz < spacing * spacing && eligible(neighbour, other))
                    return false;
            }
        return true;
    }

    // A broad glacial floor surrounded by folded ridges. No dependence on
    // local tile bounds, render detail, or the order in which samples arrive.
    [[nodiscard]] inline auto WorldElevation(UInt32 seed, float relief, float x, float z) -> float
    {
        auto ease = [](float t) { return t * t * (3 - 2 * t); };
        auto noise = [&](float u, float v) {
            const auto i = HomeCell(u, 1), j = HomeCell(v, 1);
            const float a = ease(u - i), b = ease(v - j);
            auto at = [&](int p, int q) {
                const auto n = SiteDetail::Mix(SiteDetail::Mix(seed + UInt32(p)) + UInt32(q));
                return float(n >> 8) * (2.f / 16777216.f) - 1.f;
            };
            return std::lerp(std::lerp(at(i, j), at(i + 1, j), a), std::lerp(at(i, j + 1), at(i + 1, j + 1), a), b);
        };
        const float u = .82f * x - .57f * z, v = .57f * x + .82f * z;
        const float rise = ease(std::clamp((std::abs(z) + .25f * std::abs(x) - 48) / 380, 0.f, 1.f));
        const float ridge = 1 - std::abs(noise(u / 390, v / 235));
        const float rolling = 6 * noise(x / 92, z / 85) + 1.3f * noise(u / 26, v / 24) + .17f * noise(x / 7, z / 7);
        return 12 + relief * (rolling + rise * (43 + 109 * ridge * ridge + 35 * noise(x / 139, z / 127)));
    }
}
