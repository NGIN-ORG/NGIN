#include "../src/Probes.hpp"
#include <array>
#include <iostream>

int main()
{
    using namespace Forest;
    constexpr auto below = Probe::Index(12, 2, 12), above = Probe::Index(12, 4, 12);
    const auto plane = [](unsigned material) {
        const auto corner = [&](float x, float z) {
            return Vertex{{x,3,z},material,{0,1,0},255};
        };
        const std::array corners{corner(-12,-12), corner(12,-12), corner(-12,12),
                                 corner(12,-12), corner(12,12), corner(-12,12)};
        return BakeProbes(corners);
    };
    const auto roof = plane(1);
    const auto crown = plane(2);
    const auto pond = plane(12);
    const auto empty = BakeProbes({});
    if (roof.Size() != Probe::Count || crown.Size() != Probe::Count || pond.Size() != Probe::Count ||
        empty.Size() != Probe::Count)
        return 1;
    std::cout << "Sky below roof " << roof[below].openness << ", leaves " << crown[below].openness
              << ", clear " << empty[below].openness << ", red bounce " << roof[above].bounce.x << '\n';
    for (const auto& probe : empty)
        if (probe.openness != 1 || probe.bounce.x || probe.bounce.y || probe.bounce.z) return 1;
    if (roof[below].openness >= .5f || roof[above].openness != 1 ||
        crown[below].openness <= roof[below].openness || crown[below].openness >= .95f ||
        pond[below].openness != 1 || roof[above].bounce.x < .1f ||
        roof[above].bounce.y || roof[above].bounce.z) return 1;
    for (const auto& probe : roof)
        if (!(probe.openness >= 0 && probe.openness <= 1 && probe.bounce.x >= 0 && probe.bounce.x <= 1))
            return 1;
    return 0;
}
