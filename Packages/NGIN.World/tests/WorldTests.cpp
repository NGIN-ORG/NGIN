#include <NGIN/World/World.hpp>

#include <cmath>
#include <iostream>
#include <limits>
#include <stdexcept>

namespace
{
    using namespace NGIN;
    using Simulation = World::World;

    void Check(bool success, const char* message)
    {
        if (!success) throw std::runtime_error(message);
    }

    auto Hierarchy() -> Scene::Document
    {
        // Children precede their parents. The scaled root has no mesh.
        Scene::Document scene;
        scene.objects.PushBack({.id = 14, .parent = 90, .mesh = {102}});
        scene.objects.PushBack({.id = 7, .parent = 14, .mesh = {101}});
        scene.objects.PushBack({.id = 90});
        scene.objects.PushBack({.id = 20, .mesh = {103}});
        scene.objects[0].local(0, 3) = 3;
        scene.objects[1].local(0, 3) = 1;
        scene.objects[1].tint = {{.85f, .4f, .1f, 1.f}};
        scene.objects[2].local(0, 0) = 2;
        scene.objects[2].local(0, 3) = 5;
        scene.objects[3].local(0, 0) = 0;
        return scene;
    }

    void IndependentWorlds()
    {
        Simulation first(Hierarchy()), second(Hierarchy());
        const auto initial = first.Extract();
        Check(initial.tick == 0 && initial.objects.Size() == 3, "Initial extraction");
        const auto& child = initial.objects[0];
        Check(child.tint.channels[1] == .4f && initial.objects[1].tint == Scene::Tint{}, "Wrong extracted material");
        Check(child.id == 7 && child.mesh.value == 101 && initial.objects[1].id == 14 &&
              initial.objects[2].id == 20, "Stable instance order");
        Check(child.current == child.previous && child.current(0, 3) == 13, "Parent-first composition");
        Check(first.SetVelocity(90, Math::Vector3D{60, 0, 0}), "Move root");
        Check(first.Advance(1.0 / 30) == 2, "Two substeps");
        const auto moved = first.Extract();
        Check(first.LocalTransform(90)->Translation().X() == 7 && first.LocalTransform(14)->Translation().X() == 3,
              "Transform-only parent and child local poses");
        Check(moved.objects[0].previous(0, 3) == 14 && moved.objects[0].current(0, 3) == 15,
              "History must advance once per tick");
        Check(initial == second.Extract(), "Snapshot and other world changed");
        Check(first.DestroySubtree(90) && !first.DestroySubtree(90), "Delete once");
        Check(!first.LocalTransform(90) && !first.LocalTransform(7), "Deleted pose leaked");
        Check(!first.SetVelocity(7, {}) && !first.Reparent(20, 7), "Deleted ID reused");
        first.Step();
        const auto remaining = first.Extract();
        Check(remaining.objects.Size() == 1 && remaining.objects[0].id == 20, "Despawn subtree");
        Check(moved.objects[0].current(0, 3) == 15 && initial == second.Extract(), "Stale snapshot");
    }

    void EmptyWorld()
    {
        Simulation empty(Scene::Document{});
        empty.Step();
        Check(empty.Tick() == 1 && empty.Extract().objects.Size() == 0, "Empty scene did not tick");
        Simulation cleared(Hierarchy());
        Check(cleared.DestroySubtree(90) && cleared.DestroySubtree(20), "Remove all entities");
        cleared.Step();
        Check(cleared.Extract() == empty.Extract(), "Deleted entities leaked into extraction");
    }

    void Edits()
    {
        Simulation world(Hierarchy());
        const auto before = world.Extract();
        Check(!world.Reparent(90, 7) && !world.Reparent(7, 7), "Accepted hierarchy cycle");
        Check(!world.Reparent(7, 20), "Accepted singular parent");
        Check(!world.Reparent(7, 25) && !world.Reparent(25, 7), "Accepted absent object");
        Check(!world.SetVelocity(7, Math::Vector3D{0, std::numeric_limits<F64>::infinity(), 0}),
              "Accepted non-finite motion");
        Check(world.Extract() == before, "Failed edit changed state");
        Check(world.Reparent(7, 0).has_value(), "Detach");
        Check(world.SetVelocity(90, Math::Vector3D{60, 0, 0}), "Move old parent");
        world.Step();
        Check(world.Extract().objects[0].current == before.objects[0].current, "Detach changed pose");
        Check(world.Reparent(7, 90).has_value(), "Attach under scaled root");
        world.Step();
        const auto after = world.Extract();
        Check(after.objects[0].previous == before.objects[0].current &&
              after.objects[0].current(0, 3) == 14 && after.objects[0].current(0, 0) == 2,
              "Reparent lost world-space pose");

        auto invalid = Hierarchy();
        invalid.objects[2].parent = 14;
        try
        {
            Simulation cycle(invalid);
            throw std::runtime_error("Instantiated cyclic scene");
        }
        catch (const std::invalid_argument&) {}
    }

    void Clock()
    {
        Simulation world(Hierarchy());
        const auto half = Simulation::FixedSeconds * 0.5;
        Check(world.Advance(half) == 0 && world.Advance(half) == 1, "Fractional time lost");
        Check(world.Advance(0.25) == Simulation::MaxCatchUpSteps, "Unbounded catch-up");
        const auto pending = world.BacklogSeconds();
        Check(pending > Simulation::FixedSeconds, "Backlog dropped");
        world.SetPaused(true);
        const auto tick = world.Tick();
        Check(world.Advance(10) == 0 && world.Tick() == tick, "Paused world advanced");
        world.Step();
        Check(world.Tick() == tick + 1 && std::abs(world.BacklogSeconds() - pending) < 1e-12,
              "Single step consumed pending time");
        Check(world.Advance(0.1) == 0, "Single step resumed paused world");
        world.SetPaused(false);
        Check(world.Advance(0) == 7 && world.Tick() == 17, "Resume lost backlog");
        try
        {
            world.Advance(-1.0);
            throw std::runtime_error("Accepted negative delta");
        }
        catch (const std::invalid_argument&) {}
    }

    auto Replay(bool batch) -> World::Snapshot
    {
        Simulation world(Hierarchy());
        for (UInt64 tick = 0; tick < 600; tick += batch ? 2 : 1)
        {
            if (tick % 150 == 0)
                Check(world.SetVelocity(90, Math::Vector3D{tick < 450 ? 60 : -60, 0, 0}), "Set replay input");
            if (batch) world.Advance(Simulation::FixedSeconds * 2);
            else world.Step();
        }
        return world.Extract();
    }
}

int main()
{
    try
    {
        IndependentWorlds();
        EmptyWorld();
        Edits();
        Clock();
        const auto replay = Replay(false);
        Check(replay.tick == 600 && replay.objects[0].current(0, 3) == 313, "Replay motion");
        Check(replay == Replay(true), "Replay depends on frame grouping");
        return 0;
    }
    catch (const std::exception& error)
    {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
