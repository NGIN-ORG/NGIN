#include "Route.hpp"
#include <NGIN/Effects/WorldAdapter.hpp>
#include <NGIN/Effects/Compiler.hpp>
#include "../Read.hpp"

int main(int argc, char** argv)
{
    using namespace NGIN::Effects;
    try
    {
        if (argc != 2) throw std::runtime_error("Pass the impact dust fixture");
        auto program = LoadProgram(Cook(ParseSource(Read(argv[1]))));
        for (auto& e : program.emitters) e.endTick = 0;
        const auto control = Route::Baseline();
        for (unsigned count : {74u, 17u})
        {
            Instance instance(program);
            const auto trial = Route::Run([&](const auto& world, const auto& steps, unsigned size) {
                std::array<Event, 2> events{};
                for (unsigned i = 0; i < size; ++i)
                {
                    const auto& e = steps[i];
                    events[i] = {27, {float(e.x), 0, float(e.z)}, count, e.actor, e.generation, e.sequence};
                }
                AdvanceWorld(instance, world, std::span(events).first(size));
                const auto viewA = instance.Publish(), viewB = instance.Publish();
                if (viewA != viewB || viewA.tick != world.Tick()) throw std::runtime_error("Views advanced simulation");
            });
            for (unsigned i = 0; i < trial.size(); ++i)
                if (trial[i] != control[i]) throw std::runtime_error("First divergent World tick " + std::to_string(i + 1));
            if (instance.State().emitters.front().requested != 23 * count)
                throw std::runtime_error("Lost cosmetic event");
        }
        Route::Report(control.back());
        return 0;
    }
    catch (const std::exception& e) { std::cerr << e.what() << '\n'; return 1; }
}
