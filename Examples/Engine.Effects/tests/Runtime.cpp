#include <NGIN/Effects/Compiler.hpp>
#include "../Read.hpp"
#include <iostream>

namespace
{
    using namespace NGIN::Effects;

    void Check(bool ok, const char* message)
    {
        if (!ok) throw std::logic_error(message);
    }

    template<class Test>
    void NoChange(Instance& instance, Test test)
    {
        const auto before = instance.Publish();
        try { test(); }
        catch (const std::runtime_error&)
        {
            Check(before == instance.State(), "Failed operation mutated state");
            return;
        }
        throw std::logic_error("Expected rejection");
    }

    void RoundTrip(const Program& p)
    {
        Instance instance(p);
        instance.Seek(112);
        const auto saved = instance.Capture();
        const auto image = instance.Publish();
        instance.Seek(240);
        const auto expected = instance.Publish();
        instance.Restore(saved);
        Check(instance.State() == image && saved.Tick() == 112, "Checkpoint lost live data");
        instance.Seek(240);
        Check(instance.State() == expected, "Restore diverged");
        instance.Seek(60);
        instance.Seek(240);
        Check(instance.State() == expected, "Reverse scrub diverged");
        for (const auto& layer : expected.emitters)
            Check(layer.requested == layer.rejected + layer.retired + layer.particles.size(), "Lost requests");
        auto visual = p;
        visual.curves[0].keys[1].age = .62f;
        Instance preview(visual);
        preview.Restore(saved);
        Check(preview.State() == image, "Display-only edit lost simulation");
        auto motion = p;
        motion.emitters[0].velocity.x += 1;
        Instance invalid(motion);
        NoChange(invalid, [&] { invalid.Restore(saved); });
        NoChange(instance, [&] { instance.Advance({240}); });
        NoChange(instance, [&] { instance.Advance({242}); });
        NoChange(instance, [&] { instance.Seek(241); });
        const auto& output = p.emitters[0].outputs[0];
        const Particle mid{.age = 50, .life = 100};
        Check(Opacity(p, output, mid) != Opacity(visual, output, mid), "Output edit didn't affect opacity");
    }

    void Pressure(Program p)
    {
        p.emitters.resize(1);
        auto& e = p.emitters[0];
        e.update.clear();
        e.capacity = 1;
        e.rate = 120;
        e.lifeTicks = 1;
        Instance trial(p);
        e.capacity = 32;
        Instance control(p);
        for (unsigned tick = 0; tick < 240; ++tick)
        {
            trial.Step();
            control.Step();
            const auto& a = trial.State().emitters[0];
            const auto& b = control.State().emitters[0];
            Check(a.requested == 2 * (tick + 1) && a.rejected == tick + 1 && a.retired == tick, "Wrong retirement order");
            Check(a.particles.size() == 1 && a.particles.front() == b.particles.front(),
                  "A dropped birth changed subsequent samples");
        }
        e.rate = 0;
        Instance empty(p);
        empty.Seek(240);
        Check(empty.State().emitters[0].requested == 0, "Zero rate emitted particles");
        e.rate = 61;
        e.startTick = 90;
        Instance delayed(p);
        delayed.Seek(90);
        Check(delayed.State().emitters[0].requested == 0, "Emitted before first interval");
        delayed.Seek(210);
        Check(delayed.State().emitters[0].requested == 122, "Rate credit drifted");
    }

    void Events(Program p)
    {
        auto& first = p.emitters[0];
        first.rate = 0;
        const Event a{first.id, {1, 0, 0}, 3, 7, 1, 13}, b{first.id, {-1, 0, 0}, 8, 7, 2, 1};
        const std::array forward{a, b}, reverse{b, a}, duplicate{b, b};
        Instance left(p), right(p);
        left.Step(forward);
        right.Step(reverse);
        Check(left.State() == right.State(), "Event arrival order leaked into replay");
        Check(left.State().emitters[0].requested == 11, "Simultaneous event lost");
        NoChange(left, [&] { left.Step(duplicate); });
        NoChange(left, [&] { left.Step(std::array{Event{9000}}); });
        NoChange(left, [&] { left.Seek(0); });
        NoChange(left, [&] { left.Step(std::vector<Event>(MaxEvents + 1)); });
        left.Reset();
        left.Step(std::array{b});
        const auto& after = right.State().emitters[0].particles;
        const auto& original = left.State().emitters[0].particles;
        for (std::size_t i = 0; i < original.size(); ++i)
            Check(original[i].velocity == after[i + a.count].velocity, "Independent event resampled");
    }

    void Analytic(Program p)
    {
        p.emitters.resize(1);
        auto& e = p.emitters[0];
        e.update.resize(1);
        e.lifeTicks = 240;
        e.rate = 0;
        e.burst = 256;
        Instance instance(p);
        instance.Step();
        const auto births = instance.State().emitters[0].particles;
        instance.Seek(61);
        float maxError{};
        for (const auto& b : births)
        {
            const auto predicted = EvaluateBallistic(b, {0, -9.81f, 0}, 60);
            const auto delta = instance.State().emitters[0].particles[b.id].position - predicted.position;
            maxError = (std::max)(maxError, std::sqrt(Detail::Dot(delta, delta)));
        }
        Check(maxError < .01f, "Position diverged by more than 1 cm");
        std::cout << births.size() << " ballistic records at 60 ticks, max error " << maxError << " m\n";
    }
}

int main(int argc, char** argv)
{
    try
    {
        if (argc != 6) throw std::runtime_error("Need all five fixtures, weld first");
        for (int i = 1; i < argc; ++i) RoundTrip(LoadProgram(Cook(ParseSource(Read(argv[i])))));
        const auto p = ParseSource(Read(argv[1]));
        Pressure(p);
        Events(p);
        Analytic(p);
        return 0;
    }
    catch (const std::exception& e) { std::cerr << e.what() << '\n'; return 1; }
}
