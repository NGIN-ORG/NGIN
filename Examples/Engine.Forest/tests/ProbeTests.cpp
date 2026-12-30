#include <NGIN/Renderer/Woodland/Probes.hpp>
#include <array>
#include <iostream>

int main()
{
    using namespace NGIN::Renderer::Woodland;
    constexpr auto below = Probe::Index(16, 2, 16), above = Probe::Index(16, 4, 16);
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
    // Recycle one torus slot across a negative world cell and a positive
    // alias. Both geometry and absolute height must follow the new tag.
    ProbePage page;
    auto publish = [&](Cell cell, int height, unsigned material) {
        const auto corner = [&](float x, float y, float z) {
            return PackedVertex({{x + cell.x * 16, y + height, z + cell.z * 16}, material, {0,1,0}, 255});
        };
        const std::array corners{corner(0,3,0), corner(16,3,0), corner(0,3,16),
                                 corner(16,3,0), corner(16,3,16), corner(0,3,16),
                                 corner(0,0,0), corner(1,0,0), corner(0,0,1)};
        page.Bake(cell, corners);
        const auto& tag = page.samples[0];
        return tag.bounce.x == cell.x && tag.bounce.z == cell.z && tag.bounce.y == height - 1 && tag.openness == 1;
    };
    constexpr auto under = ProbePage::Index(3, 1, 3), over = ProbePage::Index(3, 3, 3);
    if (!publish({-6,-8}, -12, 1) || page.samples[under].openness >= .5f ||
        page.samples[over].openness != 1 || page.samples[over].bounce.x < .1f) return 1;
    const auto shaded = page.samples[under].openness;
    if (!publish({7,5}, 42, 12) || page.samples[under].openness != 1 || page.samples[over].bounce.x) return 1;
    if (!publish({7,5}, 42, 1) || page.samples[under].openness != shaded) return 1;
    if (!publish({7,5}, 42, 2) || page.samples[under].openness <= shaded ||
        page.samples[under].openness >= 1) return 1;
    if (ProbePage::Offset(0) != Probe::Count || ProbePage::Offset(1) - Probe::Count != page.samples.size())
        return 1;
    return 0;
}
