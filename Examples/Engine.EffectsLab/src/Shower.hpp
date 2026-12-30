#pragma once
#include "Clips.hpp"
#include <NGIN/Renderer/Ballistics.hpp>
#include <iostream>

namespace Lab
{
    struct Experiment
    {
        unsigned requests{}, emitters{1}, limit{Fx::MaxCapacity};
        bool compute{true}, noCompute{}, audit{};
    };

    // Additional additive detail with a restricted, explicitly validated program.
    // The emitters are batched together. Equal-work sweeps vary launch fan-out independently.
    class Shower
    {
        std::vector<Particles::Birth> m_births;
        std::vector<Particles::Sample> m_cpu;
        std::unique_ptr<Particles::Ballistics> m_gpu;
        Experiment m_options;
        void EvaluateCPU(unsigned tick)
        {
            m_cpu.clear();
            for (auto &b : m_births)
            {
                auto age = tick - unsigned(b.originTick[3]);
                if (age >= unsigned(b.velocityLife[3]))
                {
                    continue;
                }
                Fx::Particle birth{};
                birth.position = XYZ(b.originTick);
                birth.velocity = XYZ(b.velocityLife);
                auto p = Fx::EvaluateBallistic(birth, {0, -b.gravity, 0}, age);
                auto t = (age + .5f) / b.velocityLife[3];
                float q = t < b.peak ? t / b.peak : (1 - t) / (1 - b.peak);
                m_cpu.push_back({XYZW(p.position, b.colorSize[3]), XYZW(p.previous, t),
                                 XYZW(XYZ(b.colorSize), b.gain * q * q * (3 - 2 * q)), 1, b.variation, 1, 0});
            }
        }
        void Compare(unsigned tick)
        {
            EvaluateCPU(tick);
            const auto checked = m_gpu->Inspect();
            const auto n = std::min(size_t(m_options.limit), m_cpu.size());
            if (checked.samples.size() != n || checked.active != m_cpu.size() || checked.clipped != m_cpu.size() - n)
            {
                throw std::runtime_error("Compacted GPU count differs from the CPU");
            }
            float worst = 0;
            for (size_t i = 0; i < n; ++i)
            {
                const auto &a = checked.samples[i];
                const auto &b = m_cpu[i];
                if (a.variation != b.variation || a.shape != 1 || a.light != 1)
                {
                    throw std::runtime_error("Invalid stable rank");
                }
                auto compare = [&](auto x, auto y)
                {
                    for (int j = 0; j < 4; ++j)
                    {
                        float diff = std::abs(x[j] - y[j]);
                        if (!(diff <= .0001f))
                        {
                            throw std::runtime_error("Ballistics outside tolerance");
                        }
                        worst = std::max(worst, diff);
                    }
                };
                compare(a.positionSize, b.positionSize);
                compare(a.endAge, b.endAge);
                compare(a.colorOpacity, b.colorOpacity);
            }
            std::cout << "checked tick=" << tick << " active=" << checked.active << " clipped=" << checked.clipped
                      << " maxDelta=" << worst << '\n';
        }

      public:
        Shower(G::Device &gpu, const Path &root, Experiment options, const Placement &scene = {}) : m_options(options)
        {
            if (!options.requests)
            {
                return;
            }
            if (options.emitters > options.requests)
            {
                throw std::invalid_argument("More emitters than sparks");
            }
            auto program = Load(root / "shower.fx");
            if (!Place(program, scene, ShowerBase)) return;
            if (program.emitters.size() != 1 || program.curves.size() != 1)
            {
                throw std::invalid_argument("Ballistic demo requires one emitter and one curve");
            }
            const auto &e = program.emitters[0];
            const auto &keys = program.curves[0].keys;
            if (e.rate || !e.burst || e.burst > e.capacity || e.startTick || e.onContact || e.update.size() != 1 ||
                e.update[0].op != Fx::Op::Gravity || e.update[0].parameter || e.outputs.size() != 1 ||
                e.outputs[0].shape != Fx::Shape::Streak || keys.size() != 3 || keys[0].value || keys[2].value ||
                keys[1].value != 1)
            {
                throw std::invalid_argument("Unsupported ballistic demo variant");
            }
            const auto &o = e.outputs[0];
            m_births.reserve(options.requests);
            for (unsigned emitter = 0; emitter < options.emitters; emitter++)
            {
                unsigned remaining =
                    options.requests / options.emitters + unsigned(emitter < options.requests % options.emitters);
                while (remaining)
                {
                    program.emitters[0].burst = std::min(remaining, e.capacity);
                    Fx::Instance launch(program);
                    launch.Step();
                    const auto &births = launch.State().emitters[0].particles;
                    if (births.empty())
                    {
                        throw std::logic_error("Expected a burst at tick one");
                    }
                    for (auto &p : births)
                    {
                        const auto v = float((m_births.size() * 2654435761u) & 0xffffffu) / 16777216.f;
                        m_births.push_back({XYZW(p.position, 1), XYZW(p.velocity, float(p.life)),
                                            XYZW(o.color * o.power, o.size * (.75f + v * .5f)), e.update[0].strength,
                                            o.gain, keys[1].age, v});
                    }
                    remaining -= unsigned(births.size());
                    ++program.seed;
                }
            }
            if (options.compute && !options.noCompute && gpu.Info().maxDrawCount)
            {
                m_gpu = std::make_unique<Particles::Ballistics>(gpu, m_births, options.limit);
            }
            if (options.audit && !m_gpu)
            {
                throw std::invalid_argument("GPU audit requires a compute provider");
            }
            if (!m_gpu || options.audit)
            {
                m_cpu.reserve(options.requests);
            }
            std::cout << "Shower "
                      << (m_gpu             ? "compute"
                          : options.compute ? "CPU fallback"
                                            : "CPU analytic")
                      << " requests=" << options.requests << " emitters=" << options.emitters
                      << " limit=" << options.limit << '\n';
        }
        auto Evaluate(unsigned tick) -> Particles::Stream
        {
            if (!m_gpu)
            {
                EvaluateCPU(tick);
                if (m_cpu.size() > m_options.limit)
                {
                    m_cpu.resize(m_options.limit);
                }
                return {};
            }
            auto stream = m_gpu->Evaluate(tick);
            if (m_options.audit)
            {
                Compare(tick);
            }
            return stream;
        }
        auto Cpu() const -> std::span<const Particles::Sample>
        {
            return m_gpu ? std::span<const Particles::Sample>{} : m_cpu;
        }
    };
} // namespace Lab
