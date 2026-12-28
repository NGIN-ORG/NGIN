#include "../src/Benchmark.hpp"
#include "../src/Game.hpp"
#include "../src/Mesh.hpp"
#include "../src/Selection.hpp"

#include <iostream>

namespace
{
    using namespace Forest;
    using K = P::Key;

    void Check(bool success, const char *message)
    {
        if (!success) throw std::runtime_error(message);
    }

    auto Tap(Game &game, K key) -> bool
    {
        P::InputFrame input;
        input.Set(key, true);
        return game.Update(input, 0);
    }

    void Traverse(Game &game)
    {
        // Steer only via the same action and pointer input as the native host.
        for (int i = 0; i < 900 && game.Collected() < 5; ++i)
            game.Update(game.TrailInput(), 1.f / 60);
        Check(game.Collected() == 5, "Cannot complete the trail");
        Check(game.Extract(640, 360).amber.intensity == 0, "Collected amber still emits light");
        game.Update(game.TrailInput(), 0);
        Check(game.Collected() == 0 && game.Ticks() == 0, "Restart did not reset the trail");
        const auto start = game.Extract(640, 360);
        Check(start.amber.intensity > 0 && !start.sprites.empty(), "Missing trail light");
        const auto offset = start.amber.position - start.sprites.front().position;
        Check(offset.x == 0 && offset.y == 0 && offset.z == 0, "Light detached from amber");
    }

    void CheckLandmarkTint()
    {
        NGIN::World::Snapshot crowd;
        crowd.objects.PushBack({1, {Woodland}});
        for (unsigned i = 0; i < 32; ++i) crowd.objects.PushBack({i+2, {Lantern}});
        Check(Pack(Route(crowd,{}).Lights().back().tint) != 0, "Last lantern missing");
        crowd.objects.PushBack({34, {Lantern}});
        bool rejected = false;
        try { (void)Route(crowd,{}); }
        catch (const std::runtime_error&) { rejected = true; }
        Check(rejected, "Light grid overflow ignored");
        const Route route("tint.scene.json");
        const Game game(false, &route);
        const auto& lamps = route.Lights();
        Check(lamps[0].position.x == -4 && lamps[0].tint.x == 0 && lamps[0].tint.y == 1 &&
              lamps[0].tint.z == .25f && !Pack(lamps[1].tint), "Visible or hidden lantern emitted the wrong color");
        const Mesh mesh(game.World(), false, &route);
        bool gate = false, lantern = false;
        for (const auto& v : mesh.vertices)
        {
            Check(v.material != Water, "Zero-opacity brook is still present");
            if (v.material != Luminous) continue;
            if (v.position.x < -3)
            {
                Check(!(v.tint & 255) && (v.tint & 0xff00), "Child lantern inherited its parent tint");
                lantern = true;
            }
            else
            {
                Check(v.position.x < 3, "Hidden lantern still has geometry");
                // Linear 25% red is encoded at half amplitude before squaring.
                Check((v.tint & 0xffffff) == 0x470080, "Incorrect gate color or cutout boundary");
                gate = true;
            }
        }
        Check(gate && lantern, "Tinted landmark geometry missing");
    }

    void Test()
    {
        NGIN::Containers::Vector<double> intervals;
        for (unsigned i = 100; i; --i) intervals.PushBack(i);
        const auto stats = Summarize(intervals);
        Check(stats.p50 == 50 && stats.p95 == 95 && stats.p99 == 99 && stats.worst == 100 &&
              std::abs(stats.fps - 1000.0 / 50.5) < 1e-6, "Incorrect frame statistics");
        intervals.Clear();
        intervals.PushBack(10);
        Check(Summarize(intervals).fps == 100, "Single-frame statistics");
        const Route route("briar.scene.json");
        const auto lamp = route.Lights()[0];
        Check(std::abs(lamp.position.y - 1.98f) < .001f && std::abs(lamp.position.x - 1.58f) < .002f,
              "Lantern detached from the gate's parent transform");
        Check(std::abs(route.Floor(-2.16f, -7, -1) - .48f) < .001f, "Bridge origin did not support the player");
        Check(route.Floor(0.f, -7, -1) == -1, "Deck extends beyond the handrail");
        Game game(false, &route);
        Check(!game.FirstCameraCut(), "Continuous route allocated a cut view");
        {
            const Route review("review.scene.json");
            Game tour(false, &review);
            const auto cut = tour.FirstCameraCut();
            Check(cut && cut->x == -344 && tour.Camera(640, 360, 3239.8).eye.x == 298 &&
                  tour.Camera(640, 360, 3240).eye.x == -344, "Camera interpolated across a cut");
            Check(tour.Camera(640, 360, 5400).eye.x == tour.Camera(640, 360, 0).eye.x,
                  "Review tour did not return");
        }
        const auto picked = Select(game.World(),route,lamp.position+Vec3{0,0,1},{0,0,-1});
        Check(picked.object == 11 && !picked.tree, "Preview lost authored ID on a nested lantern");
        NGIN::Scene::Landscape land;
        land.trees.PushBack({702,152,-104,NGIN::Scene::Tree::Birch,1});
        land.strokes.PushBack({152,-104,12,0,1,true});
        const auto planted = NGIN::Memory::MakeScoped<Grove>(land);
        const auto h = planted->Ground(152,-104);
        const auto branch = Select(*planted,route,{152,h+1,-102},{0,0,-1});
        Check(!branch.object && branch.tree == 702, "Planted tree could not be selected");
        Check(!Select(*planted,route,{152,h-1,-104},{0,1,0}).tree, "Selection crossed opaque terrain");
        for (auto k : {K::Digit3,K::Digit4,K::Digit5,K::Digit6,K::Digit7})
        {
            Check(!Tap(game,k), "Viewpoint change rebuilt the world");
            auto p = game.Extract(640,360).eye;
            Check(std::abs(p.x) > 100 && p.y >= game.World().Ground(p.x,p.z) + 1.64f,
                  "Lookout did not move above the forest floor");
        }
        Tap(game,K::R);
        Check(game.Extract(640,360).eye.z == 10, "Lookout return failed");
        const auto key = game.Camera(640, 360, 345);
        Check(std::abs(key.eye.y - 2.16f) < .001f && std::abs(key.eye.z + 7.34f) < .001f &&
              key.forward.z < -.9f && key.forward.x > 0 && key.forward.y < 0 && !key.amber.intensity &&
              key.sprites.empty() && key.hud.empty(), "Camera key or presentation mismatch");
        const auto tween = game.Camera(640, 360, 311);
        Check(std::abs(tween.eye.y - 2.24f) < .001f && std::abs(tween.seconds - 311.f / 60) < .0001f,
              "Incorrect camera interpolation");
        Check(Pack(game.Extract(640, 360).lamps[2].tint) == 0xffffff, "Default lantern tint changed");
        CheckLandmarkTint();
        Traverse(game);
        Tap(game, K::Digit2);
        Check(game.Extract(640, 360).sprites.size() == 1, "Particles stayed active");
        Tap(game, K::Enter);
        Check(game.Extract(640, 360).sprites.size() == 2, "Throw did not spawn a body");
        Tap(game, K::Digit1);
        Check(game.Extract(640, 360).sprites.size() == 1, "Physics did not release its bodies");
        Tap(game, K::P);
        game.Update({}, .1f);
        Check(game.Ticks() == 0, "Paused world advanced");
        Check(Tap(game, K::V) && game.Voxel(), "Cannot switch world");
        bool rejected = false;
        try { game.Camera(640, 360, 10); }
        catch (const std::runtime_error&) { rejected = true; }
        Check(rejected, "Camera track was applied to the voxel world");
        Check(!Pack(game.Extract(640, 360).lamps[0].tint), "Lanterns leaked into block world");
        Traverse(game);
        P::InputFrame look;
        look.Set(K::MouseLeft, true);
        look.dragY = 138;
        game.Update(look, 0);
        Check(Tap(game, K::B) && Tap(game, K::Z) && Tap(game, K::Y), "Edit history did not invalidate mesh");
        Check(Tap(game, K::V) && !game.Voxel(), "Cannot return to grove");
        Check(!Tap(game, K::X), "Edited forest as blocks");

        const Mesh mesh(game.World(), false, &route);
        Check(mesh.vertices.Size() < 300000 * 3, "Reference route exceeds triangle budget");
        unsigned first = 0, roots = 0, tips = 0;
        for (const auto &group : mesh.groups)
        {
            Check(group.first == first && group.count && group.count <= 192 && !(group.count % 3), "Invalid cluster");
            for (unsigned i = 0; i < group.count; ++i)
            {
                const auto &v = mesh.vertices[mesh.indices[first + i]];
                const auto p = v.position - group.center;
                if (v.material == 3)
                {
                    if (!(v.tint >> 24)) ++roots;
                    if ((v.tint >> 24) == 255) ++tips;
                }
                Check(std::abs(p.x) <= group.halfExtent.x && std::abs(p.y) <= group.halfExtent.y &&
                          std::abs(p.z) <= group.halfExtent.z,
                      "Non-conservative cluster");
            }
            first += group.count;
        }
        Check(first == mesh.vertices.Size() && first + 9 == mesh.indices.Size(), "Geometry was lost");
        Check(roots && tips, "Missing packed vegetation weights");
    }
}

int main()
{
    try
    {
        Test();
    }
    catch (const std::exception &e)
    {
        std::cerr << e.what() << '\n';
        return 1;
    }
    return 0;
}
