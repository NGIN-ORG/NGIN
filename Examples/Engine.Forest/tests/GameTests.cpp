#include "../src/Benchmark.hpp"
#include "../src/Game.hpp"
#include "../src/Mesh.hpp"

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
        game.Update(game.TrailInput(), 0);
        Check(game.Collected() == 0 && game.Ticks() == 0, "Restart did not reset the trail");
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
        Game game;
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
        Traverse(game);
        P::InputFrame look;
        look.Set(K::MouseLeft, true);
        look.dragY = 138;
        game.Update(look, 0);
        Check(Tap(game, K::B) && Tap(game, K::Z) && Tap(game, K::Y), "Edit history did not invalidate mesh");
        Check(Tap(game, K::V) && !game.Voxel(), "Cannot return to grove");
        Check(!Tap(game, K::X), "Edited forest as blocks");

        const Mesh mesh(game.World(), false);
        unsigned first = 0;
        for (const auto &group : mesh.groups)
        {
            Check(group.first == first && group.count && group.count <= 192 && !(group.count % 3), "Invalid cluster");
            for (unsigned i = 0; i < group.count; ++i)
            {
                const auto p = mesh.vertices[mesh.indices[first + i]].position - group.center;
                Check(std::abs(p.x) <= group.halfExtent.x && std::abs(p.y) <= group.halfExtent.y &&
                          std::abs(p.z) <= group.halfExtent.z,
                      "Non-conservative cluster");
            }
            first += group.count;
        }
        Check(first == mesh.vertices.Size() && first + 9 == mesh.indices.Size(), "Geometry was lost");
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
