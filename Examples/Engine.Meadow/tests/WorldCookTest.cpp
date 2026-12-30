#include "WorldArchive.hpp"
#include "WorldCook.hpp"
#include "WorldInputs.hpp"
#include "WorldPage.hpp"
#include "TileStream.hpp"

#include <chrono>
#include <fstream>
#include <iostream>
#include <limits>
#include <map>
#include <set>
#include <stdexcept>
#include <thread>

namespace
{
    namespace fs = std::filesystem;
    using namespace Meadow;
    using namespace NGIN::Scene;
    using Clock = std::chrono::steady_clock;

    void Check(bool success, const char* cause)
    {
        if (!success) throw std::runtime_error(cause);
    }

    void Reject(auto operation)
    {
        try { operation(); }
        catch (const std::exception&) { return; }
        throw std::runtime_error("Expected failure");
    }

    auto Bytes(const fs::path& path) -> Archive::Bytes
    {
        std::ifstream input(path, std::ios::binary);
        Archive::Bytes data(fs::file_size(path));
        Check(bool(input.read(reinterpret_cast<char*>(data.data()), data.size())), "Read fixture");
        return data;
    }

    void Flip(const fs::path& path)
    {
        std::fstream file(path, std::ios::binary | std::ios::in | std::ios::out);
        const auto first = file.get();
        Check(first != EOF && bool(file.seekp(0).put(char(first ^ 1))), "Corrupt fixture");
    }

    auto Fixture() -> Landscape
    {
        Landscape s;
        auto& world = s.world;
        world.id = 1101;
        world.seed = 321;
        world.base = BaseTerrain::Level;
        world.sculpts.PushBack({1, SculptMode::Raise, 0, 0, 8, 4, 1});
        world.zones.PushBack({2, Biome::Birch, 0, 0, 64, 10, .82f});
        world.zones[0].spacing = 2.5f;
        world.suppressions.PushBack({0, 0, 0, 900});
        s.trees.PushBack({900, .25f, .25f, Tree::Spruce, .8f, 256});
        world.protections.PushBack({900, .25f, .25f, 1, false});
        Check(s.Valid(), "Directed world fixture");
        return s;
    }

    void Inputs()
    {
        const auto a = Fixture();
        const Tile home{0, 0, 32, 0}, far{256, 256, 32, 0};
        auto b = a;
        b.world.zones[0].rules.PushBack({3, RuleOp::Density});
        Check(!SameInputs(PageInputs(home, a), PageInputs(home, b)), "Rule graph dependency");
        Check(SameInputs(PageInputs(far, a), PageInputs(far, b)), "Unrelated zone");
        b = a;
        b.world.sculpts[0].x = b.world.sculpts[0].z = 270;
        for (auto tile : {home, far})
            Check(!SameInputs(PageInputs(tile, a), PageInputs(tile, b)), "Old and new sculpt footprints");
        b = a;
        b.world.seed++;
        Check(!SameInputs(PageInputs(far, a), PageInputs(far, b)), "Global seed dependency");
        b = a;
        Route route{5, RouteKind::Road};
        for (unsigned i = 0; i < 6; ++i)
            route.points.PushBack({i + 1, float(i * 64), 25, 0});
        b.world.routes.PushBack(route);
        auto c = b;
        c.world.routes[0].points[5].z = 27;
        Check(SameInputs(PageInputs(home, b), PageInputs(home, c)), "Unrelated road endpoint");
        b.world.routes[0].kind = RouteKind::River;
        b.world.routes[0].outlet = 6;
        route.id = 6;
        route.kind = RouteKind::Lake;
        route.points = {{1, 320, 10}, {2, 336, 25}, {3, 320, 40}};
        b.world.routes.PushBack(route);
        c = b;
        c.world.routes[1].points[1].z = 27;
        Check(b.Valid() && c.Valid(), "Remote outlet inputs");
        Check(!SameInputs(PageInputs(home, b), PageInputs(home, c)), "Connected basin");
        Check(b.world.routes[1].points.Size() == 3, "Copy assignment moved route anchors from the source");
        c.world.routes[0].outlet = 0;
        Check(!SameInputs(PageInputs({320, 0, 32, 0}, b), PageInputs({320, 0, 32, 0}, c)), "Former outlet");
        c = a;
        c.wind = .5f;
        c.camera.PushBack({1});
        Check(SameInputs(a, c) && RevisionOf(a, false, 1) == RevisionOf(c, false, 1), "Playback changed cook");
    }

    void DensePage()
    {
        std::size_t largest = 0;
        for (auto biome : {Biome::Autumn, Biome::Birch, Biome::Spruce})
        {
            Landscape dense;
            dense.world.id = 11;
            dense.world.base = BaseTerrain::Level;
            dense.world.zones.PushBack({1, biome, 0, 0, 128, 0, 1, 1, 2.5f});
            dense.world.zones.PushBack({2, Biome::Natural, 0, 0, 128, 0, 1});
            dense.world.zones[1].fern = true;
            const auto tree = biome == Biome::Spruce ? Tree::Spruce : biome == Biome::Birch ? Tree::Birch : Tree::Maple;
            for (int z = 0; z < 64; z += 8)
                for (int x = 0; x < 64; x += 4)
                    dense.trees.PushBack({dense.trees.Size() + 1, x + .2f, z + .3f, tree, 2.5f});
            Check(dense.Valid(), "Dense test inputs");
            for (unsigned level : {0u, 1u})
            {
                Tile tile{0, 0, float(32 << level), level};
                Geometry geometry;
                BuildBasin(tile, geometry, nullptr, false, &dense);
                const auto count = BuildCanopy(tile, geometry, CrownMode::Cluster, false, nullptr, false, &dense);
                Check(count == (level ? 384 : 96), "Worst case did not saturate the placement quota");
                std::size_t bytes = 0;
                for (const auto& model : geometry.models)
                    bytes += model.vertices.size() * sizeof(TileVertex) + model.indices.size() * sizeof(unsigned);
                largest = std::max(largest, bytes);
            }
        }
        std::cout << "Largest dense page " << largest << " bytes\n";
        Check(largest <= 32 * 1024 * 1024, "Maximum age and fern density exceed the stream page bound");
    }

    void Crossing()
    {
        Landscape old;
        old.world.id = 9701;
        old.trees.PushBack({9821, .25f, .25f, Tree::Maple, 1.08f});
        old.world.protections.PushBack({9821, .25f, .25f, 1.5f});
        old.world.protections.PushBack({8002, 17, 3, 1.5f, true});
        Route road{120, RouteKind::Road};
        road.points = {{1, -32, -13}, {2, -14, -8}, {3, 0, -9}, {4, 14, -7}, {5, 32, -13}};
        old.world.routes.PushBack(road);
        auto moved = old;
        moved.world.routes[0].points[2].z = 9;
        Check(old.Valid() && moved.Valid(), "M9 crossing inputs");
        for (int z = -96; z < 96; z += 32)
            for (int x = -96; x < 96; x += 32)
            {
                Tile tile{float(x), float(z), 32, 0};
                const auto a = PageInputs(tile, old), b = PageInputs(tile, moved);
                const bool changed = (x == -32 || x == 0) && (z == -32 || z == 0);
                Check(SameInputs(a, b) != changed && SameInputs(b, a) != changed, "M9 bend invalidation area");
                for (int i = x; i <= x + 32; ++i)
                    for (int j = z; j <= z + 32; ++j)
                        Check(SampleGround(float(i), float(j), a) == SampleGround(float(i), float(j), old) &&
                              SampleGround(float(i), float(j), b) == SampleGround(float(i), float(j), moved),
                              "Clipped route differs from full-world sampling");
            }
    }

    void CompareStreams(const Landscape& original, const Landscape& edited, const fs::path& path)
    {
        using Page = std::array<int, 3>;
        using Hashes = std::map<Page, std::array<Archive::Digest, 3>>;
        const auto run = [&](std::shared_ptr<const BakedWorld> baked) {
            TileStream stream({.authored = true, .baked = baked});
            Hashes hashes;
            const auto install = [&](const TilePayload& page) {
                const auto digest = [](auto data) {
                    return Archive::Hash({reinterpret_cast<const unsigned char*>(data.data()), data.size_bytes()});
                };
                const auto& t = page.area;
                hashes[{int(t.x), int(t.z), int(t.level)}] =
                    {digest(std::span(page.vertices)), digest(std::span(page.indices)),
                     page.grass ? digest(std::span(page.grass->samples)) : 0};
                return std::make_unique<TileStorage>();
            };
            const std::array eyes{StreamEye{{0, 40, 0}, 550}};
            if (!baked)
            {
                Check(stream.SetLandscape(original), "Initial live scene");
                stream.Step(eyes, 0, install, true);
            }
            Check(stream.SetLandscape(edited), "Edited scene");
            auto start = Clock::now();
            while (!stream.Step(eyes, 0, install, true))
            {
                Check(Clock::now() - start < std::chrono::seconds(60), "World stream timeout");
                stream.WaitForPage();
            }
            Check(hashes.contains({0, 0, 0}), "Missing centre leaf");
            if (baked)
                Reject([&] { (void)stream.SetLandscape(original); });
            else
                Check(stream.Stats().stale > 0, "Live revision accepted a stale job");
            return hashes;
        };
        const auto live = run({});
        const auto baked = run(std::make_shared<BakedWorld>(BakedWorld::Open(path)));
        Check(live == baked, "Baked and live geometry disagree");
        std::cout << "Live and baked vertices, indices and grass agree for " << live.size() << " pages\n";
    }

    void Exercise(const fs::path& folder)
    {
        Inputs();
        Crossing();
        DensePage();
        const auto original = Fixture();
        const auto path = folder / "test.ngworld", clean = folder / "clean.ngworld";
        constexpr auto assets = 51ull;
        auto timed = [&](const char* label, const auto& dest, const auto& scene, unsigned workers) {
            const auto start = Clock::now();
            const auto result = CookWorld(dest, scene, false, assets, {.workers = workers});
            const auto ms = std::chrono::duration<double, std::milli>(Clock::now() - start).count();
            std::cout << label << " | " << workers << " workers | " << ms << " ms including validation\n";
            return result;
        };
        const auto first = timed("Clean", path, original, 1);
        Check(first.evaluated == 1032 && !first.reused && first.chunks == 72, "Complete sector with horizon");
        const auto before = BakedWorld::Open(path);
        Check(before.Revision() == RevisionOf(original, false, assets), "Published revision");
        for (const float x : {-2.25f, -.3f, -std::numeric_limits<float>::denorm_min(), .3f, 1.5f})
            for (const float z : {-1.25f, -.5f, .5f, 2.75f})
                Check(before.Height(x, z) == BasinHeight(x, z, original), "Live and baked height disagree");
        Check(before.Height(0, 0) == 4, "Expected hill");
        Reject([&] { (void)before.Read(1, 0, 0); });
        Reject([&] { (void)before.Height(0, 514); });
        for (unsigned level = 0; level <= 5; ++level)
        {
            const int origin = level == 5 ? -512 : 0;
            const auto page = before.Read(origin, origin, level);
            for (int j = 0; j <= 32; ++j)
                for (int i = 0; i <= 32; ++i)
                    Check(page.ground[33 * j + i] == SampleGround(float(origin + (i << level)),
                                                                  float(origin + (j << level)), original),
                          "Live and baked surface disagree");
            Check(std::ranges::count(page.trees, 900, &WorldTree::planted) == 1, "Planted owner missing or duplicated");
            for (const auto& t : page.trees)
                Check(t == (t.planted ? PlantedTree(original.trees[0], original)
                                      : SampleTree(HomeCell(t.x), HomeCell(t.z), original)), "Live tree mismatch");
        }
        auto edited = original;
        edited.world.sculpts[0].value = 5;
        auto increment = timed("Edited", path, edited, 3);
        Check(increment.evaluated == 4 && increment.reused == 1028, "Unexpected local footprint");
        Check(before.Height(0, 0) == 4 && BakedWorld::Open(path).Height(0, 0) == 5, "Readers mixed revisions");
        const auto rebuilt = timed("Independent clean", clean, edited, 2);
        const auto expected = Bytes(clean);
        Check(rebuilt.digest == increment.digest && Bytes(path) == expected, "Incremental index differs from clean");
        const auto a = Archive::Load(path), b = Archive::Load(clean);
        for (const auto& chunk : a.chunks)
            Check(Bytes(chunk.File(a.folder)) == Bytes(chunk.File(b.folder)), "Incremental chunk differs from clean");
        const auto undo = CookWorld(path, original, false, assets);
        Check(undo.digest == first.digest && undo.newBytes == 0, "Undo did not reproduce first generation");
        const auto redo = CookWorld(path, edited, false, assets);
        Check(redo.digest == increment.digest && redo.newBytes == 0, "Redo did not reproduce edited generation");
        Check(CookWorld(path, edited, false, assets).evaluated == 0, "No-op cook");
        CompareStreams(original, edited, path);
        std::stop_source cancelled;
        cancelled.request_stop();
        Reject([&] { (void)CookWorld(path, original, false, assets, {.cancel = cancelled.get_token()}); });
        const auto files = [&] {
            std::set<fs::path> result;
            for (const auto& entry : fs::directory_iterator(a.folder))
                if (entry.path().extension() == ".page")
                    result.insert(entry.path());
            return result;
        };
        const auto retained = files();
        {
            // Cancel a global invalidation after its first immutable chunk
            // reaches disk, exercising rollback rather than preflight alone.
            std::stop_source active;
            std::jthread observer([&](std::stop_token stop) {
                while (!stop.stop_requested())
                {
                    if (files().size() > retained.size())
                    {
                        active.request_stop();
                        break;
                    }
                    std::this_thread::sleep_for(std::chrono::milliseconds(2));
                }
            });
            auto changed = edited;
            changed.world.seed++;
            Reject([&] {
                (void)CookWorld(path, changed, false, assets, {.workers = 1, .cancel = active.get_token()});
            });
            Check(active.stop_requested() && files() == retained, "Cancelled bake leaked chunks or lost old content");
        }
        Reject([&] { (void)CookWorld(path, original, false, assets, {.budgetMiB = 1}); });
        Reject([&] { (void)CookWorld(path, edited, false, 0); });
        Reject([&] { (void)CookWorld(path, edited, true, assets); });
        Check(Bytes(path) == expected, "Failed cook replaced the published index");
        const auto victim = b.chunks[0].File(b.folder);
        Flip(victim);
        Reject([&] { BakedWorld::Open(clean).Validate(); });
        Reject([&] { (void)CookWorld(clean, original, false, assets); });
        Check(Bytes(clean) == expected, "Corrupt cook replaced the index");
        Flip(victim);
        fs::resize_file(victim, 100);
        Reject([&] { BakedWorld::Open(clean).Validate(); });
        Flip(clean);
        Reject([&] { (void)BakedWorld::Open(clean); });
        Check(before.Height(0, 0) == 4, "Invalid reload broke existing reader");
        std::cout << "World archive passed. Edit regenerated " << increment.evaluated << " pages, reused "
                  << increment.reused << ", wrote " << increment.newBytes << " / " << increment.publishedBytes
                  << " bytes. Digest " << std::hex << increment.digest << '\n';
    }
}

int main(int argc, char** argv)
try
{
    if (argc != 2 || !fs::create_directory(argv[1]))
        throw std::runtime_error("Pass a unique, new test directory");
    Exercise(argv[1]);
    return 0;
}
catch (const std::exception& e)
{
    std::cerr << e.what() << '\n';
    return 1;
}
