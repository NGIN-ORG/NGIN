#pragma once

#include "Geometry.hpp"
#include <array>
#include <span>

namespace NGIN::Renderer::Woodland
{
    // Two-metre spacing. The static route occupies the middle four cells
    // per axis. The first probe centre is (-31, -3, -31).
    struct Probe
    {
        Vec3 bounce{};
        float openness{};
        static constexpr unsigned Side = 32, Height = 9;
        static constexpr unsigned Count = Side * Side * Height;
        static constexpr auto Index(unsigned x, unsigned y, unsigned z) -> unsigned
        {
            return x + Side * (z + y * Side);
        }
    };
    static_assert(sizeof(Probe) == 16);
    auto BakeProbes(std::span<const Vertex> corners) -> NGIN::Containers::Vector<Probe>;

    // Each streamed cell starts with a float4 tag (cell X, base Y, cell Z,
    // valid). The shader checks it before reading a recycled page.
    struct ProbePage
    {
        static constexpr unsigned Side = Cell::Side / 2, Height = 8;
        static constexpr unsigned Count = 1 + Side * Side * Height;
        std::array<Probe, Count> samples;

        static constexpr auto Index(unsigned x, unsigned y, unsigned z) -> unsigned
        {
            return 1 + x + Side * (z + y * Side);
        }
        static constexpr auto Offset(unsigned page) -> unsigned { return Probe::Count + page * Count; }
        void Bake(Cell cell, std::span<const PackedVertex> corners);
    };
    static_assert(Probe::Count == 9216 && ProbePage::Count == 513);
    static_assert(sizeof(ProbePage) == ProbePage::Count * sizeof(Probe));
}
