#include "LightGrid.hpp"
#include <NGIN/Renderer/ViewPipeline.hpp>
#include <NGIN/Renderer/IndirectProviders.hpp>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <random>
#include <stdexcept>

namespace
{
    using namespace NGIN::Renderer;
    using namespace NGIN::Renderer::Detail;
    using NGIN::Scene::Light;

    void Check(bool success, const char* message)
    {
        if (!success) throw std::runtime_error(message);
    }

    auto InCluster(const LightGrid& grid, unsigned cell, unsigned i) -> bool
    {
        const auto group = unsigned(grid.data[1][3]) * cell + i / 64;
        return unsigned(grid.data[Masks + group][i / 16 % 4]) & (1u << (i % 16));
    }

    void TestPipeline()
    {
        ViewPipeline p;
        Check(!p.NeedsRays() && !p.ShadowSlots(), "disabled transport must be idle");
        p.local = ParseLocal("clustered");
        Check(!p.NeedsRays() && p.ShadowSlots() == NGIN::Scene::MaxLights, "clustered lights need no ray geometry");
        p.local = ParseLocal("traced");
        Check(p.NeedsRays() && !p.ShadowSlots(), "traced light visibility");
        p.local = ParseLocal("off");
        p.traceReflections = true;
        Check(p.NeedsRays(), "gloss without indirect");
        p.traceReflections = false;
        for (auto mode : {"surface", "probes", "hybrid", "ddgi", "splitrc"})
        {
            p.indirect = ParseIndirect(mode);
            Check(p.NeedsRays(), "indirect without local lights");
        }
        Check(!UseRayQueries(ParseTraversal("auto"), false), "automatic compute fallback");
        Check(UseRayQueries(ParseTraversal("auto"), true), "automatic device selection");
        Check(!UseRayQueries(ParseTraversal("compute"), true), "explicit compute");
        Check(RenderSize(641, ParseAntialias("quality")) == 961 &&
              RenderSize(641, ParseAntialias("ssaa")) == 1282 &&
              RenderSize(641, ParseAntialias("spatial")) == 641, "sample dimensions");
        const auto reject = [](auto request) {
            try { request(); }
            catch (const std::invalid_argument&) { return; }
            catch (const std::runtime_error&) { return; }
            throw std::runtime_error("bad pipeline accepted");
        };
        reject([] { (void)UseRayQueries(ParseTraversal("hardware"), false); });
        reject([] { (void)ParseIndirect("direct"); });
        constexpr auto volume = SelectIndirectProviders({.receivers=true, .architecture=true, .boundedVolume=true, .probes=true});
        constexpr auto open = SelectIndirectProviders({.receivers=true, .architecture=true, .probes=true});
        constexpr auto atlas = SelectIndirectProviders({.atlas=true, .probes=true});
        Check(volume.Supports(IndirectMode::DDGI) && volume.Supports(IndirectMode::SplitRC) &&
              open.Supports(IndirectMode::Hybrid) && !open.Supports(IndirectMode::SplitRC) &&
              !atlas.Supports(IndirectMode::Hybrid) && atlas.Supports(IndirectMode::SurfaceCache), "Receiver capabilities");
        Check(open.Resolve({}).filter == NGIN::Scene::SurfaceFilter::Stable, "Indoor filter default");
        reject([&] { (void)atlas.Resolve(volume.surface); });
        StationaryHistory history;
        for (unsigned i = 0; i < 8; ++i) Check(!history.Advance(true, 32), "Warmup contaminated history");
        for (unsigned i = 1; i <= 40; ++i) Check(history.Advance(true, 32) == std::min(i,32u), "Integration count");
        Check(!history.Advance(false, 32) && !history.Advance(true, 32), "Reused stationary history on motion");
        reject([] { (void)ParseAntialias("invalid"); });
        reject([] { (void)ParseLocal("ambient"); });
        reject([] { (void)ParseTraversal("probes"); });
        reject([] { (void)ViewPipeline{.shadowResolution = 768}.ShadowSlots(); });
        reject([] { (void)ViewPipeline{.shadowBudget = NGIN::Scene::MaxLights + 1}.ShadowSlots(); });
    }

    void TestSelection(unsigned count)
    {
        std::mt19937 rng{1121};
        const auto rnd = [&] { return std::uniform_real_distribution<float>(-1, 1)(rng); };
        const LightView view{{3, 5, -2}, {.8f, 0, -.6f}, {.6f, 0, .8f}, {0, 1, 0}, .64f, 1.8f};
        const auto sample = [&](float x, float y, float z) {
            Point p = view.eye;
            for (unsigned j = 0; j < 3; ++j)
                p[j] += z * (view.forward[j] + view.tanHalfFov * (view.right[j] * view.aspect * x + view.up[j] * y));
            return p;
        };
        std::vector<Light> lights(count);
        for (unsigned j = 0; j < count; ++j)
        {
            lights[j].id = j + 1;
            lights[j].position = sample(1.3f * rnd(), 1.3f * rnd(), 12 + 15 * rnd());
            lights[j].range = 2.5f + 2.4f * rnd();
            lights[j].spot = j % 3 == 0;
        }
        LightGrid grid;
        grid.Build(lights, view, 0, false);
        unsigned hits = 0;
        for (unsigned cell = 0; cell < Cells; ++cell)
        {
            const auto layer = cell / (TilesX * TilesY);
            for (unsigned k = 0; k < 4; ++k)
            {
                const auto x = 2 * (cell % TilesX + (k ? .5f + .5f * rnd() : 0)) / TilesX - 1;
                const auto y = 2 * (cell / TilesX % TilesY + (k ? .5f + .5f * rnd() : 0)) / TilesY - 1;
                auto depth = std::exp2((layer - 5.f + (k ? .5f + .5f * rnd() : 0)) * .5f);
                if (k == 3 && !layer) depth = .035f;
                if (k == 3 && layer == Slices - 1) depth = 60;
                const auto p = sample(x, y, depth);
                // The cluster may contain extra candidates, but no receiver may
                // miss a light that passed the brute-force distance test.
                for (unsigned i = 0; i < count; ++i)
                {
                    float d2 = 0;
                    for (unsigned j = 0; j < 3; ++j)
                    {
                        const float d = p[j] - lights[i].position[j];
                        d2 += d * d;
                    }
                    if (d2 >= lights[i].range * lights[i].range) continue;
                    ++hits;
                    Check(InCluster(grid, cell, i), "cluster missed a light");
                }
            }
        }
        Check(hits > 0 && grid.stats.memberships < Cells * count / 2, "ineffective culling");
        Check(grid.stats.maskBytes == 16 * Cells * ((count + 63) / 64), "bad mask size");
        std::printf("%u lights, %u memberships, %u occupied, peak %u, %u inside tests\n",
                    count, grid.stats.memberships, grid.stats.occupied, grid.stats.peak, hits);

        for (auto& light : lights)
        {
            light.position = view.eye;
            light.range = 80;
        }
        grid.Build(lights, view, 0, false);
        Check(grid.stats.occupied == Cells && grid.stats.peak == count, "overlap overflow");
        for (unsigned i = 0; i < count; ++i) Check(InCluster(grid, 41, i), "dropped overlapping light");
    }

    void TestLimits()
    {
        LightGrid grid;
        std::vector<Light> lights(10);
        for (unsigned i = 0; i < lights.size(); ++i)
        {
            lights[i].id = i + 1;
            lights[i].shadow = true;
        }
        lights[0].enabled = false;
        lights[1].intensity = 0;
        lights[2].spot = lights[3].spot = true;
        lights[2].direction = {0, 0, -3};
        lights[3].outer = 70;
        grid.Build(lights, {}, 2, false);
        Check(grid.stats.lights == 8 && grid.stats.faces == 7 && grid.stats.shadowed == 2 &&
              grid.stats.unshadowed == 6, "wrong shadow overflow or inactive count");
        Check(grid.faces[0].Rect().width == 1024 && grid.faces[1].Rect().width == 512, "bad spot resolution");
        const Bounds blocker{{0, 0, -2}, {.2f, .2f, .2f}, 0, 3};
        Check(blocker.Visible(grid.faces[0]) && !blocker.Visible(grid.faces[0], {0, 4, 0}), "shutter bounds");
        Check(blocker.Visible(grid.faces[6]) && !blocker.Visible(grid.faces[5]), "cube orientation");
        Check(!blocker.Visible(grid.faces[6], {3, 0, 0}) && blocker.Visible(grid.faces[1], {3, 0, 0}) &&
              blocker.Visible(grid.faces[5], {0, 0, 4}) && !blocker.Visible(grid.faces[5], {0, 0, 9}),
              "translated caster bounds");
        LightView high{};
        high.shadowResolution = 2048;
        high.contactHardening = true;
        grid.Build(lights, high, 1, false);
        Check(grid.faces[0].Rect().width == 2048 && grid.atlasWidth == 6144 && grid.atlasHeight == 4096,
              "single light high resolution layout");
        grid.Build(lights, high, 2, false);
        Check(grid.stats.shadowResolution == 1024 && grid.faces.size() == 7 &&
              grid.data[Records + 3][3] == lights[2].radius, "packed quality or source size");
        for (unsigned i = 0; i < grid.faces.size(); ++i)
        {
            const auto r = grid.faces[i].Rect();
            Check(r.x + r.width <= grid.atlasWidth && r.y + r.height <= grid.atlasHeight, "outside atlas");
            for (unsigned j = 0; j < i; ++j)
            {
                const auto t = grid.faces[j].Rect();
                Check(r.x != t.x || r.y != t.y, "packed atlas overlap");
            }
        }
        auto mixed = lights;
        for (auto& light : mixed)
        {
            light.enabled = true;
            light.intensity = 1;
            light.spot = true;
            light.direction = {0, 0, -1};
            light.outer = 45;
        }
        mixed.resize(7);
        mixed.front().spot = false;
        high.shadowResolution = 1024;
        grid.Build(mixed, high, 8, false);
        Check(grid.faces.size() == 12 && grid.atlasWidth == 4096 && grid.atlasHeight == 3072,
              "mixed point and spot packing");
        mixed.front().enabled = false;
        grid.Build(mixed, high, 8, false);
        Check(grid.faces.size() == 6 && grid.atlasWidth == 4096 && grid.atlasHeight == 3072,
              "switching a circuit resized the atlas");
        grid.Build(lights, high, 8, false);
        Check(grid.stats.shadowResolution == 512 && grid.faces[0].Rect().width == 1024, "over-budget fallback");
        grid.Build(lights, {}, 0, true);
        Check(grid.faces.empty() && grid.stats.unshadowed == 8 && grid.data[4][0] == 1, "off and brute");
        grid.Build({}, {}, 0, false);
        Check(!grid.stats.lights && !grid.stats.peak && !grid.stats.maskBytes, "stale lights");

        const auto reject = [&](LightView view, unsigned budget) {
            try { grid.Build(lights, view, budget, false); }
            catch (const std::invalid_argument&) { return; }
            throw std::runtime_error("invalid input accepted");
        };
        reject({}, NGIN::Scene::MaxLights + 1);
        reject({.shadowResolution = 768}, 2);
        reject({.up = {1, 0, 0}}, 1);
        lights.resize(NGIN::Scene::MaxLights + 1);
        for (unsigned i = 0; i < lights.size(); ++i) lights[i].id = i + 1;
        reject({}, 1);
    }

    void TestAtlas()
    {
        std::vector<Light> lights(NGIN::Scene::MaxLights);
        for (unsigned i = 0; i < lights.size(); ++i)
        {
            lights[i].id = i + 1;
            lights[i].shadow = true;
        }
        for (unsigned mode : {0u, 1u, 2u})
        {
            for (auto& light : lights) light.spot = mode == 1 || (mode == 2 && light.id % 2);
            LightGrid grid;
            for (unsigned size : {512u, 1024u, 2048u})
            {
                grid.Build(lights, {.shadowResolution = size, .shadowPolicy = ShadowPolicy::Resolution}, ShadowLimit, false);
                const auto expected = AtlasPixels / (size * size) / (mode == 1 ? 1u : 6u);
                Check(grid.stats.shadowed == expected && grid.stats.unshadowed == lights.size() - expected,
                      "fixed-resolution policy lost its priority budget");
                Check(grid.atlasWidth * grid.atlasHeight <= AtlasPixels, "fixed atlas exceeded budget");
                for (const auto& face : grid.faces)
                    Check(face.Rect().width == size, "fixed-resolution face shrank");
            }
            for (unsigned count : {1u, 6u, 9u, 16u, 17u, 24u, 32u, 64u, 128u, 256u, 512u})
            {
                grid.Build(std::span(lights).first(count), {.shadowResolution = 2048}, ShadowLimit, false);
                Check(grid.stats.shadowed == count && !grid.stats.unshadowed, "lost shadow requests");
                Check(grid.atlasWidth * grid.atlasHeight <= AtlasPixels, "depth atlas exceeded its budget");
                Check(grid.data.size() % Width == 0 && grid.data.size() <= Width * Height, "light table overflow");
                Check(grid.stats.shadowResolution >= 64, "shadow face too small");
                unsigned cursor = Masks + Cells * ((count + 63) / 64);
                for (unsigned i = 0; i < count; ++i)
                {
                    Check(grid.data[Records + 4 * i + 3][1] == cursor, "bad face table address");
                    cursor += lights[i].spot ? 3 : 18;
                }
                Check(cursor <= grid.data.size(), "shadow rows past table end");
                std::vector<bool> used(MaxFaces);
                for (unsigned i = 0; i < grid.faces.size(); ++i)
                {
                    const auto r = grid.faces[i].Rect();
                    Check(r.x + r.width <= grid.atlasWidth && r.y + r.height <= grid.atlasHeight,
                          "atlas bounds exceeded");
                    Check(grid.faceSlots[i] < MaxFaces && !used[grid.faceSlots[i]], "cache alias");
                    used[grid.faceSlots[i]] = true;
                    for (unsigned j = 0; j < i; ++j)
                    {
                        const auto t = grid.faces[j].Rect();
                        Check(r.x + r.width <= t.x || t.x + t.width <= r.x ||
                              r.y + r.height <= t.y || t.y + t.height <= r.y, "tiles overlap");
                    }
                }
            }
        }

        LightGrid grid;
        auto pair = std::span(lights).first(2);
        pair[0].position = {0, 0, -5};
        pair[1].position = {0, 0, -20};
        grid.Build(pair, {}, 1, false);
        Check(grid.residentIds.front() == 1, "distant light outranked nearby light");
        pair[1].position[2] = -4.9f;
        grid.Build(pair, {}, 1, false);
        Check(grid.residentIds.front() == 1, "tiny rank change evicted resident shadow");
        pair[1].position[2] = -1;
        grid.Build(pair, {}, 1, false);
        Check(grid.residentIds.front() == 2, "large priority change failed to evict a shadow");
        pair[1].enabled = false;
        grid.Build(pair, {}, 1, false);
        Check(grid.residentIds.front() == 1, "inactive light consumed a shadow slot");
    }
}

int main()
{
    try
    {
        TestPipeline();
        TestSelection(32);
        TestSelection(128);
        TestSelection(512);
        TestLimits();
        TestAtlas();
        return 0;
    }
    catch (const std::exception& error)
    {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
}
