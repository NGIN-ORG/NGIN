#include <NGIN/Engine/Engine.hpp>
#include <cstdio>
#include <cstdlib>
#include <limits>

using namespace NGIN;
using namespace NGIN::Engine;

#define CHECK(test) do { if (!(test)) { std::fprintf(stderr, "%d: %s\n", __LINE__, #test); std::abort(); } } while (false)

namespace
{
    struct Probe final : Plugin
    {
        const char* name;
        std::string_view dependency;
        bool startSucceeds = true;
        UInt32 starts = 0, stops = 0, ticks = 0;
        Runtime* runtime = nullptr;
        Probe(const char* label, std::string_view required = {}) : name(label), dependency(required) {}
        auto Name() const noexcept -> std::string_view override { return name; }
        auto Dependencies() const noexcept -> std::span<const std::string_view> override
        {
            return {&dependency, dependency.empty() ? 0u : 1u};
        }
        auto Start() noexcept -> bool override
        {
            ++starts;
            return startSucceeds;
        }
        void Stop() noexcept override { ++stops; }
        void Tick(F32) noexcept override
        {
            ++ticks;
            if (runtime) CHECK(!runtime->SetEnabled(name, false));
        }
    };

    void Lifecycle()
    {
        Probe first("A"), second("B", "A"), duplicate("A"), self("Loop", "Loop");
        {
            Runtime runtime, other;
            CHECK(!runtime.Register(self));
            CHECK(!runtime.Register(second));
            CHECK(runtime.Register(first));
            CHECK(!other.Register(first));
            CHECK(!runtime.Register(duplicate));
            CHECK(runtime.Register(second));
            CHECK(!runtime.SetEnabled("Unknown", true));
            CHECK(!runtime.SetEnabled("B", true));
            CHECK(runtime.SetEnabled("A", true));
            CHECK(runtime.SetEnabled("A", true));
            CHECK(first.starts == 1);
            second.startSucceeds = false;
            CHECK(!runtime.SetEnabled("B", true));
            CHECK(!runtime.Enabled("B"));
            second.startSucceeds = true;
            CHECK(runtime.SetEnabled("B", true));
            CHECK(!runtime.SetEnabled("A", false));
            second.runtime = &runtime;
            CHECK(runtime.Advance(std::numeric_limits<F64>::infinity()) == 0);
            CHECK(runtime.Advance(-1) == 0);
            CHECK(runtime.Advance(0.5 * Runtime::FixedSeconds) == 0);
            CHECK(runtime.Advance(0.5 * Runtime::FixedSeconds) == 1);
            CHECK(first.ticks == 1 && second.ticks == 1);
            CHECK(runtime.Advance(1.0) == Runtime::MaxSteps);
            CHECK(runtime.DroppedSeconds() > 0.8);
            runtime.Reset();
            CHECK(runtime.Advance((Runtime::MaxSteps + 1) * Runtime::FixedSeconds) == Runtime::MaxSteps);
            CHECK(std::abs(runtime.DroppedSeconds() - Runtime::FixedSeconds) < 1e-12);
            CHECK(runtime.Advance((Runtime::MaxSteps + 1.5) * Runtime::FixedSeconds) == Runtime::MaxSteps);
            CHECK(runtime.Advance(Runtime::FixedSeconds * 0.5) == 1);
            runtime.Reset();
            CHECK(runtime.TickCount() == 0 && runtime.DroppedSeconds() == 0);
        }
        CHECK(first.stops == 1 && second.stops == 1);
        Runtime next;
        CHECK(next.Register(first));
    }

    void Simulation()
    {
        Physics physics;
        Particles particles;
        Runtime runtime;
        F32 level = 2.f;
        const auto ground = [](F32 x, F32, void* context) { return *static_cast<F32*>(context) + x * 0.1f; };
        physics.SetTerrain(ground, &level);
        particles.SetTerrain(ground, &level);
        particles.SetSource(&physics);
        CHECK(runtime.Register(physics) && runtime.Register(particles));
        CHECK(!physics.Throw(Vec3{}, Vec3{}));
        CHECK(runtime.SetEnabled("Particles", true));
        const auto count = particles.Items().size();
        CHECK(count != 0 && particles.Items().front().position.Y() > 1.f);
        CHECK(runtime.SetEnabled("Physics", true));
        CHECK(!physics.Throw(Vec3{}, Vec3{}, -1));
        CHECK(physics.Throw(Vec3{0, 3, 0}, Vec3{0, -180, 0}));
        runtime.Advance(Runtime::FixedSeconds);
        CHECK(physics.Bodies().front().position.Y() > level);
        CHECK(physics.Bodies().front().velocity.X() < 0);
        CHECK(physics.Bodies().front().velocity.Y() > 0);
        CHECK(physics.Impacts().size() == 1);
        CHECK(particles.Items().size() > count && particles.Items().back().spark);
        CHECK(runtime.SetEnabled("Physics", false));
        CHECK(physics.Bodies().empty() && physics.Impacts().empty());
        for (int i = 0; i < 60; ++i) runtime.Advance(1.0 / 60);
        CHECK(particles.Items().size() == count);
        CHECK(runtime.SetEnabled("Particles", false));
        CHECK(particles.Items().empty());
        CHECK(runtime.SetEnabled("Physics", true));
        CHECK(physics.Throw(Vec3{-0.5f, 4, 0}, Vec3{80, 0, 0}));
        CHECK(physics.Throw(Vec3{0.5f, 4, 0}, Vec3{-80, 0, 0}));
        runtime.Advance(Runtime::FixedSeconds);
        CHECK(physics.Bodies()[0].velocity.X() < 0 && physics.Bodies()[1].velocity.X() > 0);
        for (UIntSize i = 2; i < Physics::Capacity; ++i) CHECK(physics.Throw(Vec3{}, Vec3{}));
        CHECK(!physics.Throw(Vec3{}, Vec3{}));
        runtime.Reset();
        CHECK(physics.Bodies().empty());
        CHECK(runtime.SetEnabled("Particles", true));
        const auto replay = [&](UIntSize frames, F64 delta) {
            runtime.Reset();
            CHECK(physics.Throw(Vec3{0, 7, 0}, Vec3{1, 0, 2}));
            for (UIntSize i = 0; i < frames; ++i) runtime.Advance(delta);
            CHECK(runtime.TickCount() == 600);
            return physics.Bodies().front().position;
        };
        CHECK(replay(300, 1.0 / 60) == replay(150, 1.0 / 30));
    }
}

int main()
{
    Lifecycle();
    Simulation();
}
