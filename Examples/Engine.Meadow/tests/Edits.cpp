// Exercise the real tile workers with a CPU stand-in for the upload.
#include "../src/TileStream.hpp"
#include <NGIN/Renderer/Terrain/Radiance.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <iostream>
#include <map>
#include <stdexcept>

namespace
{
    using namespace Meadow;
    using namespace NGIN::Scene;
    using Clock = std::chrono::steady_clock;

    void Check(bool success, const char* message)
    {
        if (!success)
            throw std::runtime_error(message);
    }

    auto Recipe() -> Landscape
    {
        Landscape recipe;
        recipe.strokes.PushBack({0, 0, 8, 4, .25f, true, Biome::Birch});
        recipe.trees.PushBack({0x1234567800000042ull, 0, 0, Tree::Maple, 1.25f});
        return recipe;
    }

    void Corner()
    {
        const auto edits = Recipe();
        const float peak = BasinHeight(0, 0) + 4;
        Check(BasinHeight(0, 0, edits) == peak, "Edited ground query");
        unsigned planted = 0;
        for (const int z : {-32, 0})
            for (const int x : {-32, 0})
            {
                const Tile tile{float(x), float(z), 32, 0};
                GrassGrid grid;
                Geometry geometry;
                BuildBasin(tile, geometry, &grid, false, &edits);
                const auto& corner = grid.samples[-z][-x];
                Check(corner.height == peak && corner.density == 0, "Brush or grass seam");
                const float a = grid.samples[4][3].height, b = grid.samples[4][4].height, c = grid.samples[5][4].height;
                const float y = BasinHeight(x + 3.75f, z + 4.25f, edits);
                Check(std::abs(y - (.25f * a + .5f * b + .25f * c)) < .0001f, "Ground query missed rendered slope");
                auto empty = edits;
                empty.trees.Clear();
                planted += CountStems(tile, false, false, &edits) - CountStems(tile, false, false, &empty);
            }
        Check(planted == 1, "Manual stem duplicated or lost on tile seam");
    }

    void Planting()
    {
        constexpr Tile tile{0, 0, 32, 0};
        auto edits = Recipe();
        edits.strokes[0] = {0, 16, 120, 0, 0};
        GrassGrid grid;
        Geometry ground;
        BuildBasin(tile, ground, &grid, false, &edits);
        Check(grid.samples[16][0].density == 0 && GrassDensity(0, 16) > .4f, "Cover ignored");
        edits.strokes[0] = {0, 0, 120, 0, 1, true};
        Check(CountStems(tile, false, false, &edits) == 1, "Procedural exclusion changed manual population");
        Check(CountStems({0, 0, 64, 1}, false, false, &edits) == 1, "Manual stem missing from parent");
        Model trunks;
        CanopyGrid field{-16, -16, 32, std::vector<CanopyColumn>(32 * 32)};
        BuildCanopyProxy(tile, &trunks, field, false, false, &edits);
        const auto column = field.columns[16 * 32 + 16];
        Check(!trunks.indices.empty() && column.extinction > 0 && column.top > column.bottom, "Missing canopy");
        Check(field.columns[15 * 32 + 15].extinction > 0 && field.columns[0].extinction == 0,
              "Crown failed to cross owner tile boundary or affected open sky");
        BuildCanopyProxy(tile, nullptr, field, false, false, &edits);
        Check(field.columns[16 * 32 + 16].opticalDepth == 2 * column.opticalDepth, "Overlapping crowns lost density");
        const auto height = [&] {
            Geometry trees;
            CanopyStats stats;
            Check(BuildCanopy(tile, trees, CrownMode::Cluster, false, &stats, false, &edits) == 1 &&
                      stats.individual == 1, "Manual tree missing from near geometry");
            float top = -100;
            for (const auto& model : trees.models)
                for (const auto& v : model.vertices)
                {
                    Check(std::isfinite(v.x + v.y + v.z + v.nx + v.ny + v.nz), "Invalid planted geometry");
                    top = std::max(top, v.y);
                }
            return top;
        };
        const float maple = height();
        edits.trees[0].species = Tree::Birch;
        const float birch = height();
        edits.trees[0].species = Tree::Spruce;
        const float spruce = height();
        Check(maple != birch && birch != spruce && maple != spruce, "Species does not affect the crown");
        edits.trees[0].scale *= 1.5f;
        Check(height() > spruce, "Tree scale ignored");
        edits.trees[0].scale /= 1.5f;
        edits.trees[0].id = 0x42;
        Check(height() != spruce, "Tree identity lost high bits");
        edits.trees.Clear();
        edits.strokes[0] = {16, 16, 400, 0, 1, false, Biome::Meadow};
        const auto meadow = CountStems(tile, false, false, &edits);
        edits.strokes[0].biome = Biome::Spruce;
        Check(CountStems(tile, false, false, &edits) > meadow, "Biome ignored");
    }

    using PageKey = std::array<int, 3>;
    using Pages = std::map<PageKey, std::uint64_t>;

    auto Record(Pages& pages) -> TileStream::Install
    {
        return [&pages](const TilePayload& data) {
            const auto t = data.area;
            std::uint64_t hash = 14695981039346656037ull;
            auto append = [&](auto samples) {
                for (const auto byte : std::as_bytes(samples))
                    hash = (hash ^ std::to_integer<unsigned>(byte)) * 1099511628211ull;
            };
            append(std::span(data.vertices));
            append(std::span(data.indices));
            if (data.grass)
                append(std::span(data.grass->samples));
            pages[{int(t.x), int(t.z), int(t.size)}] = hash;
            return std::make_unique<TileStorage>();
        };
    }

    constexpr std::array Eye{StreamEye{{0, 32, 0}, 1200}};

    void Settle(TileStream& stream, const TileStream::Install& install)
    {
        const auto start = Clock::now();
        while (!stream.Step(Eye, 0, install, true))
        {
            Check(Clock::now() - start < std::chrono::seconds(30), "Timed out waiting for revised pages");
            stream.WaitForPage();
        }
        Check(!stream.Draws().empty() && !stream.Stats().pending, "Missing revised coverage");
    }

    void Streaming()
    {
        const StreamSettings settings{.authored = true};
        TileStream stream(settings);
        Pages pages;
        const auto install = Record(pages);
        Settle(stream, install);
        const auto original = pages;
        const auto before = stream.Stats();
        auto recipe = Recipe();
        Check(stream.SetLandscape(recipe), "First recipe ignored");
        recipe.wind = .5f;
        Check(!stream.SetLandscape(recipe), "Wind-only change rebuilt geometry");
        // Change the caller's document while workers still own the old recipe.
        recipe.trees.Clear();
        Settle(stream, install);
        const auto updated = stream.Stats();
        Check(updated.revision == 1 && updated.loads - before.loads < before.pages, "Global invalidation");
        Check(stream.Landscape()->trees.Size() == 1, "Stream borrowed caller's document");
        const auto eye = std::array<double, 3>{0, BasinHeight(0, 0) + 4.5, -6};
        std::array<double, 3> hit{};
        const auto picked = stream.PickTree(eye, {0, 0, 1}, hit);
        Check(picked == 0x1234567800000042ull && std::abs(hit[2]) < 1.5,
              "Tree pick lost committed ID or location");
        Check(!stream.PickTree(eye, {0, 0, -1}, hit), "Picked a tree behind the camera");
        unsigned changed = 0;
        for (auto [key, hash] : original)
        {
            const auto [x, z, size] = key;
            if (size == 32 && (x == -32 || x == 0) && (z == -32 || z == 0))
                changed += pages.at(key) != hash;
            if (x + size < -24 || x > 24 || z + size < -24 || z > 24)
                Check(pages.at(key) == hash, "Distant page changed");
        }
        Check(changed == 4, "Missing leaf edit across four-way seam");

        TileStream clean(settings);
        Pages reopened;
        // Start old jobs and invalidate their input before publication.
        clean.Step(Eye, 0, Record(reopened), true);
        clean.SetLandscape(Recipe());
        Settle(clean, Record(reopened));
        Check(clean.Stats().stale > 0, "Old job published against a new recipe");
        Check(clean.Stats().logical == updated.logical && reopened == pages, "Local rebuild differs from clean cook");
        stream.SetLandscape({});
        Settle(stream, install);
        Check(!stream.PickTree(eye, {0, 0, 1}, hit), "Undo left a stale tree in picker");
        Check(pages == original && stream.Stats().logical == before.logical && stream.Stats().resident == before.resident,
              "Undo failed to restore page contents or accounting");
        stream.SetLandscape(Recipe());
        Settle(stream, install);
        Check(reopened == pages && stream.Stats().revision == 3, "Redo diverged");
        const auto upload = [](const TilePayload&) { return std::make_unique<TileStorage>(); };
        auto blocked = Recipe();
        blocked.strokes.PushBack({0, -3, 1.5f, 8});
        stream.SetLandscape(blocked);
        Settle(stream, upload);
        Check(!stream.PickTree(eye, {0, 0, 1}, hit), "Tree pick passed through raised terrain");
        stream.SetLandscape(Recipe());
        Settle(stream, upload);

        std::array<double, 20> ms;
        const auto change = Recipe();
        const Landscape clear;
        for (unsigned i = 0; i < ms.size(); ++i)
        {
            const auto start = Clock::now();
            stream.SetLandscape(i % 2 ? change : clear);
            Settle(stream, upload);
            ms[i] = std::chrono::duration<double, std::milli>(Clock::now() - start).count();
        }
        std::ranges::sort(ms);
        std::cout << "CPU regeneration with worker wake, no GPU | " << updated.loads - before.loads << '/'
                  << before.pages << " pages, 20 revision changes, p50 " << ms[9] << " ms, p95 " << ms[18] << " ms\n";
        TileStream stress({.size = LandscapeSize::Stress, .authored = true});
        try
        {
            stress.SetLandscape(change);
        }
        catch (const std::runtime_error&)
        {
            return;
        }
        throw std::runtime_error("Edited the fixed synthetic population");
    }
}

int main()
try
{
    Corner();
    Planting();
    Streaming();
    std::cout << "Basin edit checks passed\n";
}
catch (const std::exception& e)
{
    std::cerr << e.what() << '\n';
    return 1;
}
