// Independent CPU player. Link only BakedWorld.cpp. No renderer, evaluator,
// NGIN.Scene, editor, source scene or .ngap is needed to traverse the pages.
#include "BakedWorld.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <iostream>
#include <stdexcept>
#include <string_view>

namespace
{
    auto Metres(std::string_view input) -> float
    {
        float value{};
        const auto end = input.data() + input.size();
        const auto result = std::from_chars(input.data(), end, value);
        if (result.ec != std::errc{} || result.ptr != end || !std::isfinite(value))
            throw std::runtime_error("Expected a finite coordinate in metres");
        return value;
    }
}

int main(int argc, char** argv)
try
{
    if (argc != 2 && argc != 4)
        throw std::runtime_error("Usage: BakedPlayer file.ngworld [x z]");
    const auto world = Meadow::BakedWorld::Open(argv[1]);
    world.Validate();
    const float x = argc == 4 ? Metres(argv[2]) : 0, z = argc == 4 ? Metres(argv[3]) : 0;
    const auto height = world.Height(x, z);
    const auto page = world.Read(int(std::floor(double(x) / 32)) * 32, int(std::floor(double(z) / 32)) * 32, 0);
    const auto authored = std::ranges::count_if(page.trees, [](const auto& t) { return t.planted != 0; });
    std::cout << "World " << world.Revision().world << " at (" << x << ", " << z << ") height " << height
              << " m, " << page.trees.size() << " trees in leaf, " << authored << " authored\n";
    return 0;
}
catch (const std::exception& e)
{
    std::cerr << e.what() << '\n';
    return 1;
}
