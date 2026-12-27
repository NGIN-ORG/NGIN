#pragma once

#include "Mesh.hpp"
#include <span>

namespace Forest
{
    // One static field around the authored route. The matching HLSL lookup
    // uses two-metre spacing with probe centres at (-24, -3, -24) and up.
    struct Probe
    {
        Vec3 bounce{};
        float openness{};
        static constexpr unsigned Side = 25, Height = 9;
        static constexpr unsigned Count = Side * Side * Height;
        static constexpr auto Index(unsigned x, unsigned y, unsigned z) -> unsigned
        {
            return x + Side * (z + y * Side);
        }
    };
    static_assert(sizeof(Probe) == 16);
    auto BakeProbes(std::span<const Vertex> corners) -> NGIN::Containers::Vector<Probe>;
}
