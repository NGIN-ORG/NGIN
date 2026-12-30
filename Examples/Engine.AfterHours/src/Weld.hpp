#pragma once

#include <NGIN/Renderer/Interior/Renderer.hpp>
#include <NGIN/Effects/Runtime.hpp>
#include <NGIN/Renderer/ParticleLayer.hpp>
#include <algorithm>
#include <fstream>
#include <stdexcept>
#include <vector>

namespace AfterHours
{
    using namespace NGIN::Renderer::Interior;
    namespace Fx = NGIN::Effects;
    namespace Particles = NGIN::Renderer::Particles;

    class Weld final : public HdrLayer
    {
        // The photographed vice sits on the main repair desk. Scale the entire
        // demonstration, including launch velocities and collision geometry.
        static constexpr Fx::Vec3 Origin{-2.773f, 1.062f, -2.418f};
        static constexpr float Scale = .26f;
        static constexpr std::array<Fx::Patch, 2> Surfaces{{
            {(-2.98f - Origin.x) / Scale, (1.f - Origin.x) / Scale, (-3.26f - Origin.z) / Scale,
             (-2.46f - Origin.z) / Scale, (.792f - Origin.y) / Scale},
            {-.25f, .25f, -.10f, .10f, .05f}}};

        Fx::Program m_program;
        Fx::Instance m_clip, m_tail;
        Particles::Layer m_layer;
        std::vector<Particles::Sample> m_samples;
        double m_elapsed{};

        static auto Load(const std::filesystem::path& directory) -> Fx::Program
        {
            const auto path = directory / "weld.fx";
            std::ifstream in(path, std::ios::binary | std::ios::ate);
            const auto length = in.tellg();
            if (length <= 0 || length > std::streamoff(Fx::MaxBytes))
                throw std::runtime_error("Missing or oversized weld program " + path.string());
            std::string bytes(std::size_t(length), '\0');
            if (!in.seekg(0).read(bytes.data(), length))
                throw std::runtime_error("Failed to read " + path.string());
            auto program = Fx::LoadProgram(bytes);
            std::uint64_t total{};
            for (const auto& e : program.emitters)
            {
                total += e.capacity * e.outputs.size();
                if (e.lifeTicks > program.duration || e.onContact)
                    throw std::runtime_error("Workshop loop needs independent emitters no longer than the clip");
            }
            if (total > 32768) throw std::runtime_error("Workshop weld exceeds 32768 output slots per clip");
            return program;
        }

        void Tick()
        {
            if (m_clip.State().tick == m_program.duration)
            {
                std::swap(m_clip, m_tail);
                m_clip.Reset();
            }
            const Fx::Fields fields{.ground = -Origin.y / Scale, .patches = Surfaces};
            if (m_tail.State().tick)
                m_tail.Advance({m_tail.State().tick + 1, {}, fields});
            m_clip.Advance({m_clip.State().tick + 1, {}, fields});
        }

        static auto Dot(Fx::Vec3 a, Fx::Vec3 b) -> float { return a.x * b.x + a.y * b.y + a.z * b.z; }

        void Extract(const Fx::Frame& frame)
        {
            for (std::size_t i = 0; i < frame.emitters.size(); ++i)
            {
                const auto& source = m_program.emitters[i];
                for (const auto& p : frame.emitters[i].particles)
                {
                    const float age = (p.age + .5f) / p.life;
                    const float phase = float((p.id * 2654435761u + 5521u * source.id) & 65535) / 65536.f;
                    const auto point = Origin + p.position * Scale;
                    const auto previous = Origin + p.previous * Scale;
                    for (const auto& output : source.outputs)
                    {
                        const bool smoke = output.shape == Fx::Shape::Volume;
                        const bool hot = output.shape == Fx::Shape::Streak;
                        const float alpha = Fx::Opacity(m_program, output, p) * (smoke ? .23f : 1.f);
                        auto color = output.color * output.power;
                        auto size = output.size * Scale * (.72f + phase * .56f);
                        if (hot)
                        {
                            size *= .28f + .27f * phase;
                            color = color * (1.7f - 1.14f * age);
                            color.y *= .95f - age * .53f;
                        }
                        if (smoke)
                        {
                            size *= .63f + age * 1.54f;
                            color = color + Fx::Vec3{.37f, .57f, 1} * (.51f / (.17f + Dot(p.position, p.position)));
                        }
                        m_samples.push_back({{point.x, point.y, point.z, size}, {previous.x, previous.y, previous.z, age},
                                             {color.x, color.y, color.z, alpha}, float(output.shape), phase, float(hot), 0});
                    }
                }
            }
        }

      public:
        static constexpr unsigned LightId = 8900;
        static auto Light() -> NGIN::Scene::Light
        {
            // Fixed radiance lets the existing indirect cache reuse the light.
            return {.id = LightId, .circuit = 2, .position = {Origin.x, 1.127f, Origin.z},
                    .color = {.28f, .55f, 1.f}, .intensity = .96f, .range = 1.22f, .radius = .035f};
        }

        Weld(G::Device& gpu, const std::filesystem::path& directory)
            : m_program(Load(directory)), m_clip(m_program), m_tail(m_program), m_layer(gpu)
        {
        }

        void Reset(unsigned tick)
        {
            m_clip.Reset();
            m_tail.Reset();
            m_elapsed = 0;
            if (tick >= m_program.duration)
                tick = m_program.duration + tick % m_program.duration;
            while (tick--) Tick();
        }

        void Step(float dt)
        {
            // Consume completed 60 Hz ticks only. Capture starts at the requested tick.
            while (m_elapsed >= 1)
            {
                Tick();
                m_elapsed -= 1;
            }
            m_elapsed += double(dt) * Fx::Hz;
        }

        void Draw(G::CommandRecorder& cmd, G::Texture color, G::Texture depth, unsigned w, unsigned h,
                  Particles::Vector eyeTime, Particles::Vector forwardTan,
                  Particles::Vector rightAspect, Particles::Vector up) override
        {
            up[3] = 0;
            Particles::View view{eyeTime, forwardTan, rightAspect, up};
            view.depth = {.035f};
            view.size = {float(w), float(h), 1.f, 0.f};
            m_samples.clear();
            Extract(m_tail.State());
            Extract(m_clip.State());
            // The core represents the arc itself, independent of the spark shower.
            m_samples.push_back({{Origin.x, 1.085f, Origin.z, .024f}, {}, {34, 65, 110, 1}, 0, 0, 1, 0});
            m_samples.push_back({{Origin.x, 1.089f, Origin.z, .106f}, {}, {.49f, .97f, 2.92f, .9f}, 0, 0, 1, 0});
            const auto distance = [&](const Particles::Sample& s) {
                const auto& v = s.positionSize;
                return v[0] * forwardTan[0] + v[1] * forwardTan[1] + v[2] * forwardTan[2];
            };
            std::stable_sort(m_samples.begin(), m_samples.end(),
                             [&](const auto& a, const auto& b) { return distance(a) > distance(b); });
            m_layer.Draw(cmd, view, color, depth, m_samples);
        }
    };
} // namespace AfterHours
