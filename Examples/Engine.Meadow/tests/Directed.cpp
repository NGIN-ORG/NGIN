#include "WorldInputs.hpp"
#include "WorldPage.hpp"
#include <NGIN/Scene/Document.hpp>
#include <NGIN/Scene/Placement.hpp>

#include <array>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <stdexcept>

namespace
{
    using namespace Meadow;
    using namespace NGIN::Scene;

    void Check(bool success, const char* message)
    {
        if (!success) throw std::runtime_error(message);
    }

    auto Read(const char* path) -> Document
    {
        std::ifstream input(path);
        const std::string bytes{std::istreambuf_iterator<char>(input), {}};
        auto doc = Parse(bytes);
        if (!doc) throw std::runtime_error(doc.error().CStr());
        return std::move(*doc);
    }

    // One side uses a trimmed recipe like a worker, the other evaluates
    // the complete document, shuffles the records and assembles like a player.
    void Compare(Tile tile, const Landscape& all)
    {
        auto local = PageInputs(tile, all);
        Geometry live, baked;
        GrassGrid a{}, b{};
        BuildBasin(tile, live, &a, false, &local);
        const auto count = BuildCanopy(tile, live, CrownMode::Voxel, false, nullptr, false, &local);
        Check(count == CountStems(tile, false, false, &all), "Owner count");
        std::array<WorldVertex, 1089> samples;
        for (int j = 0; j <= 32; ++j)
            for (int i = 0; i <= 32; ++i)
            {
                const float x = tile.x + i * tile.size / 32, z = tile.z + j * tile.size / 32;
                const auto s = SampleGround(x, z, all);
                Check(s == SampleGround(x, z, local), "Halo or normal mismatch");
                Check(s.height == BasinHeight(x, z, all), "Walking height at vertex");
                samples[j * 33 + i] = s;
            }
        BuildWorldGround(tile, baked, &b, samples);
        Check(!std::memcmp(&a, &b, sizeof(a)), "Cover grid");
        std::vector<WorldTree> trees;
        for (int j = int(tile.z) / 4; j < (tile.z + tile.size) / 4; ++j)
            for (int i = int(tile.x) / 4; i < (tile.x + tile.size) / 4; ++i)
            {
                const auto site = SampleTree(i, j, all);
                if (!site.scale) continue;
                Check(site.y == BasinHeight(site.x, site.z, all), "Root elevation");
                trees.push_back(site);
            }
        for (const auto& t : all.trees) trees.push_back(PlantedTree(t, all));
        std::ranges::reverse(trees);
        Check(count == BuildWorldCanopy(tile, baked, CrownMode::Voxel, nullptr, trees), "Baked count");
        Check(live.models.size() == baked.models.size(), "Layer count");
        for (std::size_t i = 0; i < live.models.size(); ++i)
        {
            const auto& l = live.models[i];
            const auto& r = baked.models[i];
            Check(l.id == r.id && l.indices == r.indices && l.vertices.size() == r.vertices.size(), "Topology");
            Check(!std::memcmp(l.vertices.data(), r.vertices.data(), l.vertices.size() * sizeof(Vertex)), "Vertices");
        }
    }

    void Test(const Document& scene)
    {
        const auto& original = scene.landscape;
        Check(original.world.id && original.Valid(), "Mere recipe");
        auto text = Serialize(scene);
        Check(bool(text), "Roundtrip serialize");
        auto reload = Parse(text->CStr());
        Check(reload && SameInputs(original, reload->landscape), "Reload");
        auto changed = original;
        auto& road = changed.world.routes[0];
        auto& anchor = *std::ranges::find(road.points, 3, &Anchor::id);
        anchor.z = 0;
        Check(!changed.Valid(), "Blocked maple clearance");
        anchor.z = 9;
        Check(changed.Valid(), "Northern bend");
        Check(SampleGround(0, -9, original).path == 1 && SampleGround(0, -9, changed).path == 0, "Verge restoration");
        Check(original.Sample(2, 8).fern > 0 && !changed.Sample(2, 8).fern, "Fern mask");
        Check(SameInputs(PageInputs({384, 384, 32, 0}, original), PageInputs({384, 384, 32, 0}, changed)),
              "Remote control");
        for (float z : {-32.f, 0.f})
            for (float x : {-32.f, 0.f})
            {
                Compare({x, z, 32, 0}, original);
                Compare({x, z, 32, 0}, changed);
                changed = original;
                Compare({x, z, 32, 0}, changed);
                std::ranges::find(changed.world.routes[0].points, 3, &Anchor::id)->z = 9;
            }
        Compare({0, 32, 32, 0}, original);
        Compare({0, 0, 128, 2}, original);
        Compare({-256, 0, 256, 3}, original);
        float minimum = 1e6f;
        for (NGIN::UInt64 tick = 0; tick <= original.camera[original.camera.Size() - 1].tick; ++tick)
        {
            const auto key = original.CameraAt(double(tick));
            minimum = std::min(minimum, key.y - BasinHeight(key.x, key.z, original));
        }
        std::printf("Oak height %.3f, first camera ground %.3f, minimum flight clearance %.3f m\n",
                    BasinHeight(17, 3, original), BasinHeight(-15, -8, original), minimum);
        Check(minimum > 1, "Camera intersects landscape");
    }
}

int main()
{
    try
    {
        Test(Read("Examples/Engine.Meadow/content/kit/mere.scene.json"));
        std::puts("Mere: matched terrain, normals, cover, canopy and topology on 15 live and record-driven pages.");
        return 0;
    }
    catch (const std::exception& e)
    {
        std::fprintf(stderr, "%s\n", e.what());
        return 1;
    }
}
