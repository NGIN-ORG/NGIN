#pragma once

#include <NGIN/Renderer/Terrain/Renderer.hpp>

#include <NGIN/Effects/Runtime.hpp>
#include <NGIN/Renderer/ParticleLayer.hpp>

#include <algorithm>
#include <cmath>
#include <fstream>
#include <functional>
#include <optional>
#include <stdexcept>
#include <utility>

namespace Meadow
{
    using namespace NGIN::Renderer::Terrain;
    namespace Fx = NGIN::Effects;
    namespace Particles = NGIN::Renderer::Particles;

    // Cosmetic state lives in the player. A render, a second view or a streaming
    // eviction cannot advance its clock or add an event to the gameplay snapshot.
    class WorldEffects final : public SceneLayer
    {
        using Floor = std::function<float(float, float)>;

        struct Source
        {
            Fx::Vec3 origin;
            Fx::Fields fields;
            unsigned start;
            Fx::Instance instance;
        };

      public:
        WorldEffects(NGIN::Graphics::Device& gpu, const std::filesystem::path& directory, Floor floor, float wind)
            : m_layer(gpu), m_floor(std::move(floor)), m_wind(wind),
              m_seeds(Load(directory / "seeds.fx")), m_dust(Load(directory / "dust.fx"))
        {
            for (const auto& e : m_seeds.emitters)
                if (e.lifeTicks > 2 * m_seeds.duration)
                    throw std::runtime_error("Seed lifetime exceeds the two overlapping tails");
            for (const auto& e : m_dust.emitters)
                if (e.rate || e.startTick || e.lifeTicks > m_dust.duration)
                    throw std::runtime_error("Expected a single ground impact with a finite tail");
        }

        void Reset()
        {
            m_impacts.clear();
        }

        void Impact(double seconds, float x, float z)
        {
            // Reserve independent origins for simultaneous impacts. Recycle the oldest under pressure.
            if (m_impacts.size() == 8)
                m_impacts.erase(m_impacts.begin());
            m_impacts.push_back(Start(m_dust, x, z, Tick(seconds), Tick(seconds) + unsigned(m_impacts.size())));
        }

        void Draw(NGIN::Graphics::CommandRecorder& cmd, NGIN::Graphics::Texture color,
                  NGIN::Graphics::Texture depth, const View& view) override
        {
            const unsigned tick = Tick(view.frame.elapsed);
            m_samples.clear();

            // Fixed on the road and at the maple, on either side of the zero tile boundary.
            // Start the next cohort without dropping live seeds from the previous two.
            const auto period = m_seeds.duration;
            const auto now = tick + 2 * period;
            const auto cycle = now / period;
            for (unsigned i = cycle - 2; i <= cycle; ++i)
            {
                auto& pair = m_cohorts[i % m_cohorts.size()];
                if (!pair[0] || pair[0]->start != i * period)
                {
                    pair[0] = Start(m_seeds, -13.f, -5.8f, i * period, 2 * i);
                    pair[1] = Start(m_seeds, -2.f, .25f, i * period, 2 * i + 1);
                }
                for (auto& source : pair)
                    Append(*source, m_seeds, now);
            }

            // One scripted strike for repeatable offscreen comparisons.
            constexpr unsigned strike = Fx::Hz / 2;
            if (tick >= strike && tick < strike + m_dust.duration)
            {
                if (!m_opening)
                    m_opening = Start(m_dust, -11.2f, -8.1f, strike, 0);
                Append(*m_opening, m_dust, tick);
            }
            std::erase_if(m_impacts, [&](const Source& s) { return tick < s.start || tick - s.start >= m_dust.duration; });
            for (auto& source : m_impacts)
                Append(source, m_dust, tick);

            // One depth order across both effects, including fading tails.
            const auto distance = [&](const Particles::Sample& s) {
                const auto& p = s.positionSize;
                const auto& f = view.forward;
                const auto& eye = view.eye;
                return (p[0] - eye[0]) * f[0] + (p[1] - eye[1]) * f[1] + (p[2] - eye[2]) * f[2];
            };
            // Fade through the lens instead of filling the screen as the observer walks through the cloud.
            for (auto& sample : m_samples)
            {
                const auto t = std::clamp((distance(sample) - .16f) / .65f, 0.f, 1.f);
                sample.colorOpacity[3] *= t * t * (3.f - 2.f * t);
            }
            std::erase_if(m_samples, [](const auto& s) { return s.colorOpacity[3] <= .00001f; });
            std::stable_sort(m_samples.begin(), m_samples.end(),
                             [&](const auto& a, const auto& b) { return distance(a) > distance(b); });
            Particles::View camera{};
            camera.eyeTime = view.eye;
            camera.forwardTan = view.forward;
            camera.rightAspect = view.right;
            camera.upOrtho = view.up;
            camera.sun = view.sun;
            camera.depth = {view.nearPlane};
            camera.size = {float(view.width), float(view.height), 1.f};
            m_layer.Draw(cmd, camera, color, depth, m_samples);
        }

        auto SampleCount() const -> std::size_t { return m_samples.size(); }

      private:
        Particles::Layer m_layer;
        Floor m_floor;
        float m_wind;
        Fx::Program m_seeds, m_dust;
        std::array<std::array<std::optional<Source>, 2>, 3> m_cohorts;
        std::optional<Source> m_opening;
        std::vector<Source> m_impacts;
        std::vector<Particles::Sample> m_samples;

        static auto Tick(double seconds) -> unsigned
        {
            return unsigned(std::round(seconds * Fx::Hz));
        }

        static auto Load(const std::filesystem::path& file) -> Fx::Program
        {
            std::ifstream in(file, std::ios::binary);
            if (!in || std::filesystem::file_size(file) > Fx::MaxBytes * 4)
                throw std::runtime_error("Missing or oversized effect " + file.string());
            auto program = Fx::LoadProgram(std::string(std::istreambuf_iterator<char>(in), {}));
            unsigned slots{};
            for (const auto& e : program.emitters)
                slots += e.capacity;
            if (slots > 4096 || program.duration > 600)
                throw std::runtime_error("World effect exceeds 4096 slots or 10 seconds per source");
            return program;
        }

        auto Start(Fx::Program program, float x, float z, unsigned tick, unsigned variation) const -> Source
        {
            // Walk and baked captures use the same height provider. Use the local tangent
            // plane for short-range bounces, in emitter-relative coordinates.
            const float dx = m_floor(x + .5f, z) - m_floor(x - .5f, z);
            const float dz = m_floor(x, z + .5f) - m_floor(x, z - .5f);
            Fx::Fields fields{.slopeX = std::clamp(dx, -10.f, 10.f), .slopeZ = std::clamp(dz, -10.f, 10.f)};
            for (auto& parameter : program.parameters)
                if (parameter.unit == Fx::Unit::Velocity)
                {
                    parameter.value.x *= m_wind;
                    parameter.value.z *= m_wind;
                }
            program.seed = std::max(1u, program.seed + 2654435761u * variation);
            return {{x, m_floor(x, z), z}, fields, tick, Fx::Instance(program)};
        }

        void Append(Source& source, const Fx::Program& program, unsigned now)
        {
            const auto age = now - source.start;
            auto& simulation = source.instance;
            if (age < simulation.State().tick)
                simulation.Reset();
            while (simulation.State().tick < age)
            {
                const auto t = simulation.State().tick + 1;
                const float gust = m_wind * std::sin((source.start + t) * (.93f / Fx::Hz) + source.origin.z * .16f);
                source.fields.wind = {gust * .64f, gust * .09f, gust * .23f};
                simulation.Advance({t, {}, source.fields});
            }
            for (std::size_t i = 0; i < program.emitters.size(); ++i)
            {
                for (const auto& p : simulation.State().emitters[i].particles)
                {
                    const auto pos = source.origin + p.position;
                    const auto tail = source.origin + p.previous;
                    const float phase = (p.age + .5f) / p.life;
                    const float variation = float((p.id * 2654435761u + 5521u * i) & 65535u) / 65536.f;
                    for (const auto& out : program.emitters[i].outputs)
                    {
                        const bool volume = out.shape == Fx::Shape::Volume;
                        const float alpha = Fx::Opacity(program, out, p) * (volume ? .58f : 1.f);
                        if (alpha <= .00001f)
                            continue;
                        const float size = out.size * (.75f + variation * .5f) *
                                           (volume ? .72f + 1.9f * phase : 1.f);
                        const auto rgb = out.color * out.power;
                        if (m_samples.size() == Fx::MaxCapacity)
                            throw std::runtime_error("World particle draw limit exceeded");
                        m_samples.push_back({{pos.x, pos.y, pos.z, size}, {tail.x, tail.y, tail.z, phase},
                                             {rgb.x, rgb.y, rgb.z, alpha}, float(out.shape), variation, 0, 0});
                    }
                }
            }
        }
    };
} // namespace Meadow
