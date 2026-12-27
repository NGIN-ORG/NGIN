#pragma once

#include "Drawing.hpp"

namespace Moss
{
    void Verify(G::Device& device, const Assets::PackView& pack, const Level& level);
    void Benchmark(G::Device& device, const Assets::PackView& pack, unsigned samples);
}
