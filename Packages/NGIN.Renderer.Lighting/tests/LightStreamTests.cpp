#include <NGIN/Renderer/LightStream.hpp>
#include "LightGrid.hpp"
#include <algorithm>
#include <bitset>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <limits>
#include <stdexcept>
#include <string_view>

namespace
{
    using namespace NGIN::Renderer;
    using Point = std::array<float, 3>;
    using Key = std::uint64_t;
    using Clock = std::chrono::steady_clock;

    void Check(bool success, const char* message)
    {
        if (!success) throw std::runtime_error(message);
    }

    void Invalid(auto operation)
    {
        try { operation(); }
        catch (const std::invalid_argument&) { return; }
        throw std::runtime_error("Expected invalid stream input to be rejected");
    }

    auto Lamp(Key key, Point position = {}, float power = 1, float range = 1) -> WorldLight
    {
        return {key, {.position = position, .intensity = power, .range = range}};
    }

    void FrustumAndValidity()
    {
        std::array lamps{
            Lamp(9, {0, 0, -10}), Lamp(8, {0, 0, -12}), Lamp(7, {0, 0, 4}),
            Lamp(6, {6, 0, -5}), Lamp(5, {7, 0, -5}), Lamp(4, {0, -7, -5}),
            Lamp(3, {0, 0, -11}), Lamp(2), Lamp(1), Lamp(10)};
        lamps[7].light.enabled = false;
        lamps[8].light.color = {};
        lamps[9].light.intensity = 0;
        LightStream world(lamps);
        ActiveLights active;
        const auto stats = world.Camera(active, {}, 10);
        Check(stats.indexed == 7 && !stats.unvisited && stats.eligible == 3, "Frustum eligibility");
        Check(std::ranges::equal(active.Keys(), std::array<Key, 3>{3, 6, 9}),
              "Include influence crossing the edge and far sphere, exclude behind and above");
        Check(NGIN::Scene::ValidLights(active.Lights()), "Duplicate authored IDs must be remapped");
        Check(world.Region(active, {0, 0, 5}, 0).eligible == 1 && active.Keys()[0] == 7, "Point region");
        Invalid([&] { (void)world.Region(active, {}, -1); });
        Invalid([&] { (void)world.Camera(active, {.forward = {0, 1, 0}}, 1); });
        Invalid([&] { (void)world.Camera(active, {}, 10, {.capacity = 513}); });
        Invalid([&] { (void)world.Camera(active, {}, 10, {.nodeTests = 0}); });
        Invalid([&] { (void)world.Region(active, {}, 10, {.retention = std::numeric_limits<float>::infinity()}); });
        Check(active.Keys().size() == 1 && active.Keys()[0] == 7, "Invalid query changed previous state");
        lamps[8].key = 10;
        Invalid([&] { LightStream duplicate(lamps); });
        lamps[8].key = 0;
        Invalid([&] { LightStream zero(lamps); });
        lamps[8].key = 1;
        lamps[0].light.range = std::numeric_limits<float>::quiet_NaN();
        Invalid([&] { LightStream malformed(lamps); });
        Check(LightStream({}).Region(active, {}, 0).indexed == 0 && active.Lights().empty(), "Empty reset");
    }

    void Residency()
    {
        constexpr Key distant = (Key(18) << 32) + 2;
        std::array lamps{Lamp(distant, {}, 7), Lamp(1, {}, 6), Lamp(3, {}, 1)};
        const auto select = [&](ActiveLights& active) {
            const LightStream world(lamps);
            return world.Region(active, {}, 0, {.capacity = 2});
        };
        ActiveLights a, b;
        Check(select(a).overflow == 1 && a.Keys()[1] == distant, "64-bit key and overflow");
        const auto id = a.Lights()[1].id;
        lamps[2].light.intensity = 6.3f;
        Check(select(a).retained == 2 && a.Keys()[0] == 1, "Small score wobble displaced an incumbent");
        Check(select(b).retained == 0 && b.Keys()[0] == 3, "Camera states leaked");
        lamps[2].light.intensity = 12;
        const auto oldId = a.Lights()[0].id;
        std::reverse(lamps.begin(), lamps.end());
        Check(select(a).retained == 1 && a.Keys()[0] == 3 && a.Lights()[0].id != oldId,
              "Brighter replacement inherited expired ID");
        Check(a.Lights()[1].id == id && a.Keys()[1] == distant, "Stable ID lost on reindex");
        lamps[0].light.enabled = false;
        Check(select(a).retained == 1 && a.Keys()[0] == 1, "Disabled lamp stayed resident");
    }

    auto Population(unsigned count, bool dense = false) -> std::vector<WorldLight>
    {
        const int edge = int(std::ceil(std::sqrt(double(count))));
        std::vector<WorldLight> world;
        world.reserve(count);
        for (unsigned i = 0; i < count; ++i)
        {
            const float x = 6.f * (int(i) % edge - edge / 2);
            const float z = 6.f * (int(i) / edge - edge / 2);
            const Key key = (Key(42) << 32) + i + 1;
            world.push_back(dense ? Lamp(key) :
                Lamp(key, {x, float(i % 5), z}, 2.f + float(i % 16), 5.f + float(i % 7)));
        }
        return world;
    }

    void CellHandoff()
    {
        auto cells = Population(1024, true);
        for (unsigned i = 512; i < cells.size(); ++i) cells[i].light.position[0] = 50;
        const LightStream world(cells);
        ActiveLights active;
        // More than 65,535 assignments. Reusing an old ID must never alias
        // another currently active source, or inherit the last view's slot.
        std::bitset<65536> previous;
        for (unsigned i = 0; i < 132; ++i)
        {
            const auto stats = world.Region(active, {i % 2 ? 50.f : 0.f, 0, 0}, 0);
            Check(!stats.retained && active.Lights().size() == 512 &&
                  NGIN::Scene::ValidLights(active.Lights()), "Active IDs wrapped incorrectly");
            for (const auto& light : active.Lights()) Check(!previous[light.id], "Live ID reused on replacement");
            previous.reset();
            for (const auto& light : active.Lights()) previous.set(light.id);
        }
    }

    void Spatial()
    {
        auto sources = Population(100000);
        LightStream world(sources);
        ActiveLights active;
        for (int i = -10; i <= 10; ++i)
        {
            const Point center{float(i) * 9.1f, 1, float(i) * -16.f};
            const auto stats = world.Region(active, center, 42);
            std::vector<Key> expected;
            for (const auto& [key, light] : sources)
            {
                double d2{};
                for (unsigned j = 0; j < 3; ++j)
                {
                    const double d = double(light.position[j]) - center[j];
                    d2 += d * d;
                }
                if (d2 <= (42. + light.range) * (42. + light.range)) expected.push_back(key);
            }
            Check(!stats.overflow && !stats.unvisited && stats.lightTests < 1000, "Sparse query work");
            Check(std::ranges::equal(active.Keys(), expected), "BVH disagreed with full scan");
        }

        sources = Population(100000, true);
        std::ranges::reverse(sources);
        LightStream dense(sources);
        const auto saturated = dense.Region(active, {}, 0);
        Check(saturated.lightTests == 4096 && saturated.nodeTests <= 4096 &&
              saturated.overflow == 4096 - 512 && saturated.unvisited == 100000 - 4096, "Dense work cap");
        Check(active.Lights().size() == 512 && NGIN::Scene::ValidLights(active.Lights()), "Invalid active set");
        Check(active.Keys()[0] == (Key(42) << 32) + 1, "Unstable score tie");
        Check(dense.Region(active, {}, 0).retained == 512, "Static dense selection churn");
        Detail::LightGrid grid;
        grid.Build(active.Lights(), {}, 0, false);
        Check(grid.stats.lights == 512, "Streamed set rejected by cluster builder");
        const auto limited = dense.Region(active, {}, 0, {.nodeTests = 1});
        Check(limited.nodeTests == 1 && limited.unvisited == 100000 && !limited.lightTests, "Node cap");
        const auto exact = dense.Region(active, {}, 0, {.nodeTests = 100000, .lightTests = 100000});
        Check(!exact.unvisited && exact.overflow == 100000 - 512, "Full dense overflow count");
    }

    void Measure(unsigned count, bool dense)
    {
        const auto sources = Population(count, dense);
        const auto start = Clock::now();
        LightStream world(sources);
        const double buildMs = std::chrono::duration<double, std::milli>(Clock::now() - start).count();
        ActiveLights active;
        std::array<double, 240> us;
        unsigned nodes{}, tests{}, selected{}, overflow{}, pending{};
        for (int i = -30; i < int(us.size()); ++i)
        {
            const float t = i * .025f;
            LightView view{.eye = {54 * std::cos(t), 1.6f, 54 * std::sin(t)},
                           .forward = {-std::cos(t), 0, -std::sin(t)},
                           .right = {std::sin(t), 0, -std::cos(t)}, .tanHalfFov = .7f, .aspect = 16.f / 9};
            const auto before = Clock::now();
            const auto stats = world.Camera(active, view, 96);
            const auto after = Clock::now();
            if (i < 0) continue;
            us[i] = std::chrono::duration<double, std::micro>(after - before).count();
            nodes += stats.nodeTests;
            tests += stats.lightTests;
            selected += unsigned(active.Lights().size());
            overflow += stats.overflow;
            pending += stats.unvisited;
        }
        std::ranges::sort(us);
        std::printf("%u %s build=%.2f ms median=%.2f us p95=%.2f us mean nodes=%.1f lights=%.1f "
                    "active=%.1f overflow=%.1f unresolved=%.1f\n", count, dense ? "dense" : "grid",
                    buildMs, (us[119] + us[120]) * .5, us[227], nodes / 240., tests / 240.,
                    selected / 240., overflow / 240., pending / 240.);
    }
}

int main(int argc, char** argv)
try
{
    FrustumAndValidity();
    Residency();
    CellHandoff();
    Spatial();
    if (argc == 2 && std::string_view(argv[1]) == "--measure")
    {
        Measure(10000, false);
        Measure(100000, false);
        Measure(100000, true);
    }
    return 0;
}
catch (const std::exception& error)
{
    std::fprintf(stderr, "%s\n", error.what());
    return 1;
}
