#include "../src/Stream.hpp"
#include "../src/Foliage.hpp"
#include "../src/SurfaceTile.hpp"
#include "../src/Butterfly.hpp"
#include <bit>
#include <chrono>
#include <cstdio>
#include <stdexcept>
#include <string_view>
#include <thread>

namespace
{
    using namespace Forest;
    void Check(bool success, const char* message)
    {
        if (!success) throw std::runtime_error(message);
    }

    void Foliage()
    {
        const FoliageTile tile;
        const SurfaceTile surface;
        const auto average = surface[FoliageTile::Levels-1][0];
        Check(average[0] > 80 && average[1] > 80 && average[3] > 5 && average[3] < 130,
              "Incorrect bark or forest floor mip tail");
        for (auto mask : {1, 3})
        {
            double base = 0;
            for (unsigned level = 0; level < FoliageTile::Levels; ++level)
            {
                const auto& image = tile[level];
                auto side = FoliageTile::Side >> level;
                Check(image.Size() == side * side, "Missing foliage mip");
                unsigned hits = 0;
                for (const auto& pixel : image) hits += pixel[mask] >= 128;
                auto fraction = double(hits) / double(image.Size());
                if (!level) base = fraction;
                if (level <= 4) Check(std::abs(fraction - base) < .08, "Leaf mask density changed with distance");
            }
            Check(base > .25 && base < .9, "Leaf masks should have visible negative space");
        }
    }

    struct Terrain
    {
        std::array<Vec3, 32 * 32 * 6> points{};
        unsigned vertices{}, triangles{};
        static void Visit(void* data, Vec3 a, Vec3 b, Vec3 c, Vec3, unsigned material, Vec3)
        {
            auto& out = *static_cast<Terrain*>(data);
            ++out.triangles;
            if (material != 0) return;
            Check(Cross(b - a, c - a).y > 0, "Inverted terrain");
            for (auto v : {a, b, c}) out.points.at(out.vertices++) = v;
        }
    };

    void Borders()
    {
        Grove grove;
        Terrain fine, coarse, adjacent;
        const auto first = Grow({-3, 1}, true, Terrain::Visit, &fine);
        const auto next = Grow({-3, 1}, false, Terrain::Visit, &coarse);
        Grow({-4, 1}, false, Terrain::Visit, &adjacent);
        Check(first.trees == next.trees && first.trees == 13 && first.clumps > 1000 && !next.clumps,
              "Understorey did not refine");
        Check(fine.vertices == fine.points.size() && coarse.vertices == fine.vertices, "Incomplete terrain");
        unsigned border = 0;
        for (unsigned i = 0; i < fine.vertices; ++i)
        {
            const auto v = fine.points[i];
            const auto low = coarse.points[i];
            Check(v.x == low.x && v.y == low.y && v.z == low.z && v.y == grove.Ground(v.x, v.z),
                  "LOD boundary or collision mismatch");
            if (v.x == -48)
            {
                ++border;
                Check(std::ranges::any_of(adjacent.points, [&](Vec3 p) {
                    return p.x == v.x && p.z == v.z && p.y == v.y;
                }), "Unmatched seam vertex");
            }
        }
        Check(border >= 33, "Missing shared border");
        for (Cell cell : {Cell{0, 0}, Cell{-2, 1}, Cell{32, 0}, Cell{2, -33}})
            Check(!Grow(cell, true, Terrain::Visit, &fine).trees, "Cell overwrote the route or left the world");
    }

    void StableLayers()
    {
        struct Signature
        {
            unsigned hash{2166136261u}, detail{};
        };
        const auto inspect = [](void* data, Vec3 a, Vec3 b, Vec3 c, Vec3 rgb, unsigned surface, Vec3 weights) {
            auto& out = *static_cast<Signature*>(data);
            if (surface & Detail)
            {
                ++out.detail;
                const auto unwrap = [](unsigned packed, float v) {
                    const auto root = float(packed & 255) / 16;
                    return root + 16 * std::round((v - root) / 16);
                };
                for (auto v : {b, c})
                    Check(unwrap(surface >> 8, a.x) == unwrap(surface >> 8, v.x) &&
                          unwrap(surface >> 16, a.y) == unwrap(surface >> 16, v.y) &&
                          unwrap(surface >> 24, a.z) == unwrap(surface >> 24, v.z),
                          "A primitive crossed its morph origin period");
                return;
            }
            out.hash = (out.hash ^ surface) * 16777619u;
            for (auto v : {a, b, c, rgb, weights})
                for (const float channel : {v.x, v.y, v.z})
                    out.hash = (out.hash ^ std::bit_cast<unsigned>(channel)) * 16777619u;
        };
        for (Cell cell : {Cell{-32, 31}, Cell{9, -7}, Cell{-9, 15}, Cell{-2, 2}, Cell{30, -32}})
        {
            Signature coarse, fine;
            Grow(cell, false, inspect, &coarse);
            Grow(cell, true, inspect, &fine);
            Check(coarse.hash == fine.hash && !coarse.detail && fine.detail > 5000,
                  "Refinement changed a permanent surface or tree silhouette");
        }
    }

    void Wildlife()
    {
        struct Survey
        {
            unsigned bodies{}, left{}, right{}, signature{};
            static void Visit(void* data, Vec3 a, Vec3 b, Vec3 c, Vec3 tint, unsigned material, Vec3)
            {
                auto& out = *static_cast<Survey*>(data);
                const auto kind = material & SurfaceMask;
                if (kind < Butterfly::Body) return;
                Check((material & Detail) && kind <= Butterfly::Hindwing, "Unexpected wildlife material");
                const auto normal = Cross(b-a,c-a);
                Check(std::abs(normal.x) + std::abs(normal.y) + std::abs(normal.z) > 1e-8f,
                      "Degenerate butterfly geometry");
                if (kind == Butterfly::Body) ++out.bodies;
                else
                {
                    if (a.x < b.x) ++out.right;
                    else ++out.left;
                    const float joint = std::abs(a.x * 16 - std::round(a.x * 16)) / 16;
                    Check(std::abs(joint - .003f) < .00004f && (DetailRoot(a) | kind) == material,
                          "Wing joint detached from the body");
                }
                for (auto v : {a,b,c,tint})
                    for (auto x : {v.x,v.y,v.z})
                        out.signature = (out.signature ^ std::bit_cast<unsigned>(x)) * 16777619u;
            }
        };
        Survey insect, trail, repeated, wild, distant, cleared;
        Butterfly::Build(Survey::Visit, &insect, {511.32f, 4.12f, -511.88f}, 19);
        Check(insect.bodies == 10 && insect.left == 18 && insect.right == insect.left, "Incomplete wing pair");
        Grow({0,0}, true, Survey::Visit, &trail, {}, true);
        Grow({0,0}, true, Survey::Visit, &repeated, {}, true);
        Grow({12,-8}, true, Survey::Visit, &wild);
        Grow({12,-8}, false, Survey::Visit, &distant);
        Check(trail.bodies && wild.bodies && !distant.bodies && trail.signature == repeated.signature,
              "Missing or unstable wildlife on detail pages");
        NGIN::Scene::Landscape land;
        land.strokes.PushBack({0, 0, 32, 0, 1, true});
        Grow({0,0}, true, Survey::Visit, &cleared, land, true);
        Check(!cleared.bodies && !cleared.left && !cleared.right, "Exclusion stroke left scattered butterflies");
    }

    void Streaming()
    {
        Stream stream(123);
        const auto upload = [](void*, unsigned first, std::span<const PackedVertex> vertices) {
            Check(first >= 123 && first + vertices.size() <= 123 + Stream::Vertices, "Page crossed arena boundary");
        };
        Vec3 eye{141, 2, -110};
        Check(stream.Update(eye, upload, nullptr), "Cold stream did not initialize");
        const auto start = stream.Stats();
        Check(start.active == Stream::FarPages && start.refined == Stream::NearPages &&
              start.trees == Stream::FarPages * 13, "Missing startup cells");
        Check(!stream.Update(eye, upload, nullptr), "Stationary view uploaded cells");
        // Request a column and reverse before publishing any results.
        stream.Update(eye + Vec3{16, 0, 0}, upload, nullptr);
        stream.Update(eye, upload, nullptr);
        const auto settle = [&] {
            for (int attempt = 0; attempt < 3000 && stream.Stats().pending; ++attempt)
            {
                stream.Update(eye, upload, nullptr);
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
            Check(!stream.Stats().pending && !stream.Stats().missed, "Stream failed to converge or exposed a hole");
            Check(stream.Stats().peakUpload <= Stream::ByteLimit,
                  "Upload frame budget exceeded");
        };
        settle();
        Check(stream.Stats().stale && stream.Stats().triangles == start.triangles, "Stale page reached active ring");
        for (int i = 0; i < 13; ++i)
        {
            eye = eye + Vec3{16, 0, 16};
            stream.Update(eye, upload, nullptr);
            settle();
            Check(stream.Stats().active == Stream::FarPages && stream.Stats().refined == Stream::NearPages,
                  "Incomplete diagonal stream");
            for (auto& group : stream.Batches())
                Check(group.count && std::abs(group.center.x - eye.x) < 100 && std::abs(group.center.z - eye.z) < 100,
                      "Aliased ring slot");
        }
        Check(stream.Cut({0, 0, 10}), "Distant teleport bypassed prewarm");
        Stream trail(123);
        trail.Update({0, 0, 10}, upload, nullptr);
        Check(!trail.Cut({0, 0, -18}) && !trail.Update({0, 0, -18}, upload, nullptr) &&
              !trail.Update({0, 0, 10}, upload, nullptr), "Trail restart regenerated wilderness");
    }

    void Strokes()
    {
        NGIN::Scene::Landscape land;
        land.strokes.PushBack({32, 8, 24, 2, 0, true});
        Grove game(land);
        Terrain west, east, original;
        const auto culled = Grow({2, 0}, true, Terrain::Visit, &east, land);
        Grow({2, 0}, true, Terrain::Visit, &original);
        Grow({1, 0}, true, Terrain::Visit, &west, land);
        Check(!west.vertices && !culled.trees && !culled.clumps && east.triangles == 2048,
              "Brush modified an authored cell or failed to exclude scatter");
        bool seam = false;
        for (unsigned i = 0; i < east.vertices; ++i)
        {
            const auto v = east.points[i];
            Check(v.y == game.Ground(v.x, v.z), "Collision ignored a brush stroke");
            if (v.x == 32 && v.z == 8)
            {
                Check(std::abs(v.y - original.points[i].y - 2) < .0001f, "Raise missed shared lattice point");
                seam = true;
            }
        }
        Check(seam, "Missing cell boundary after sculpting");
        land.strokes.Clear();
        land.strokes.PushBack({40, 8, 64, 0, 0, false});
        Terrain sparse;
        const auto low = Grow({2, 0}, true, Terrain::Visit, &sparse, land);
        Check(low.trees == 13 && low.clumps < 30, "Cover modified the wrong population");
    }

    void Valley()
    {
        struct Flora { unsigned water{}, blooms{}, granite{}, spears{}; };
        const auto inspect = [](void* data, Vec3 a, Vec3 b, Vec3 c, Vec3, unsigned material, Vec3) {
            auto& out = *static_cast<Flora*>(data);
            switch (material & SurfaceMask)
            {
                case Water:
                    Check(Cross(b-a,c-a).y > 0 && !(material & Detail), "Invalid stream ribbon");
                    ++out.water;
                    break;
                case 17: ++out.spears; break;
                case 4: ++out.granite; break;
                case 5: ++out.blooms; break;
            }
        };
        Flora bank, verge;
        Grow({12,-8}, true, inspect, &bank);
        Check(bank.water && bank.blooms && bank.granite && bank.spears, "Missing riverbank habitat");
        Grow({1,1}, true, inspect, &verge, {}, true);
        Check(!verge.water && verge.spears && verge.blooms, "Missing cover beyond the authored path");
    }

    void Survey()
    {
        using Clock = std::chrono::steady_clock;
        const auto start = Clock::now();
        unsigned cells = 0, trees = 0, clumps = 0, peak = 0, coarsePeak = 0;
        NGIN::UInt64 triangles = 0;
        const auto count = [](void* data, Vec3, Vec3, Vec3, Vec3, unsigned, Vec3) {
            ++*static_cast<unsigned*>(data);
        };
        for (int j = -Cell::Radius; j < Cell::Radius; ++j)
            for (int i = -Cell::Radius; i < Cell::Radius; ++i)
            {
                unsigned fine = 0, distant = 0;
                const auto population = Grow({i, j}, true, count, &fine);
                if (!fine) continue;
                Grow({i, j}, false, count, &distant);
                ++cells;
                trees += population.trees;
                clumps += population.clumps;
                peak = std::max(peak, fine - distant);
                coarsePeak = std::max(coarsePeak, distant);
                triangles += fine;
            }
        std::printf("%d m square, %u wilderness cells, %u trees, %u clumps, %llu detailed triangles, "
                    "peak %u additive and %u fallback triangles/cell, %zu arena bytes, %.3f seconds\n",
                    2 * Cell::Side * Cell::Radius, cells, trees, clumps, static_cast<unsigned long long>(triangles),
                    peak, coarsePeak, Stream::Vertices * (sizeof(PackedVertex) + sizeof(unsigned)),
                    std::chrono::duration<double>(Clock::now() - start).count());
        Check(cells == 4080 && trees >= 50000 && clumps >= 5000000, "World population target missed");
        Check(3 * peak <= Stream::NearCapacity && 3 * coarsePeak <= Stream::FarCapacity, "Arena slot too small");
    }
}

int main(int argc, char** argv)
{
    try
    {
        Foliage();
        Borders();
        StableLayers();
        Strokes();
        Valley();
        Wildlife();
        Streaming();
        if (argc == 2 && std::string_view(argv[1]) == "--survey") Survey();
    }
    catch (const std::exception& e)
    {
        std::fprintf(stderr, "%s\n", e.what());
        return 1;
    }
}
