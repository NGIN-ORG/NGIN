#pragma once

// This header also builds with no effects package in the target.
#include <NGIN/World/World.hpp>
#include <array>
#include <bit>
#include <cstdint>
#include <iostream>
#include <stdexcept>

namespace Route
{
    struct Stamp
    {
        std::uint64_t state{14695981039346656037ull}, events{14695981039346656037ull};
        unsigned count{};
        auto operator==(const Stamp&) const -> bool = default;
    };

    inline void Append(std::uint64_t& hash, std::uint64_t value)
    {
        for (int i = 0; i < 8; ++i)
        {
            hash = (hash ^ (value & 255)) * 1099511628211ull;
            value >>= 8;
        }
    }

    struct Footstep
    {
        unsigned actor{}, generation{}, sequence{};
        double x{}, z{};
    };

    template<class Consumer>
    auto Run(Consumer consume)
    {
        using namespace NGIN;
        Scene::Document scene;
        scene.objects.PushBack({.id = 1, .mesh = {101}});
        scene.objects.PushBack({.id = 2, .mesh = {101}});
        World::World world(scene);
        unsigned health = 100, generation = 1;
        std::array<Stamp, 600> tape;
        Stamp digest;
        for (unsigned index = 0; index < tape.size(); ++index)
        {
            // Identical 600-tick input changes to the Engine.Replay example.
            if (index % 120 == 0 || index == 540)
            {
                const double dx = index == 0 || index == 480 ? 3 : (index == 240 ? -3 : 0);
                const double dz = index == 120 ? -3 : (index == 360 ? 3 : 0);
                if (!world.SetVelocity(1, Math::Vector3D{dx, 0, dz}))
                    throw std::runtime_error("Missing actor");
            }
            if (index == 300)
            {
                if (!world.DestroySubtree(2)) throw std::runtime_error("Owner already destroyed");
                ++generation;
            }
            world.Step();
            const auto view = world.Extract();
            const auto& t = view.objects[0].current;
            std::array<Footstep, 2> steps{};
            unsigned count{};
            if (world.Tick() % 30 == 0 && world.Tick() <= 540)
                steps[count++] = {1, 1, index, t(0, 3), t(2, 3)};
            if (world.Tick() % 120 == 0)
            {
                // A new game producer uses a fresh generation after teardown.
                --health;
                steps[count++] = {2, generation, index, t(0, 3) + .25, t(2, 3)};
            }
            Append(digest.state, world.Tick());
            Append(digest.state, generation);
            Append(digest.state, health);
            for (const auto& actor : view.objects)
            {
                Append(digest.state, actor.id);
                for (int row = 0; row < 3; ++row)
                    for (int col = 0; col < 4; ++col)
                        Append(digest.state, std::bit_cast<std::uint64_t>(double(actor.current(row, col))));
            }
            digest.count += count;
            for (unsigned i = 0; i < count; ++i)
            {
                const auto& e = steps[i];
                Append(digest.events, world.Tick());
                Append(digest.events, e.actor);
                Append(digest.events, e.generation);
                Append(digest.events, e.sequence);
                Append(digest.events, std::bit_cast<std::uint64_t>(e.x));
                Append(digest.events, std::bit_cast<std::uint64_t>(e.z));
            }
            consume(static_cast<const World::World&>(world), steps, count);
            tape[index] = digest;
        }
        if (digest.count != 23) throw std::runtime_error("Unexpected event count");
        return tape;
    }

    inline auto Baseline()
    {
        return Run([](const auto&, const auto&, unsigned) {});
    }

    inline void Report(const Stamp& stamp)
    {
        std::cout << "600 ticks, " << stamp.count << " authoritative events, state " << std::hex
                  << stamp.state << ", events " << stamp.events << '\n';
    }
}
