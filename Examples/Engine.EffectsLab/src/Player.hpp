#pragma once
#include "Shower.hpp"
#include <NGIN/Platform/Input.hpp>
#include <charconv>
#include <memory>

namespace Lab
{
    namespace P = NGIN::Platform;
    using Key = P::Key;
    struct Options
    {
        Shot shot;
        Experiment experiment;
        unsigned width{1600}, height{900}, tick{67}, frames{}, benchmark{}, stride{1};
        Path capture, source, trace;
        bool vulkan{}, validation{}, tour{}, hold{};
        Placement placement;
    };

    inline void Configure(Options &o, const NGIN::Scene::Document &document, const NGIN::World::Snapshot &snapshot)
    {
        const auto &data = document.authoring;
        const auto name = data.Annotation("effectStage");
        constexpr std::array stages{R"("weld")", R"("spillway")", R"("seeds")", R"("dust")", R"("burst")", R"("shower")"};
        const auto stage = std::ranges::find(stages, name);
        if (stage == stages.end()) throw std::invalid_argument("Unknown effects stage in scene");
        auto value = [&](const char *key, unsigned fallback, unsigned limit)
        {
            const auto raw = data.Annotation(key);
            if (raw.empty()) return fallback;
            unsigned n{};
            const auto [end, error] = std::from_chars(raw.data(), raw.data() + raw.size(), n);
            if (error != std::errc{} || end != raw.data() + raw.size() || n > limit)
                throw std::invalid_argument(std::string("Invalid ") + key);
            return n;
        };
        auto flag = [&](const char *key)
        {
            auto raw = data.Annotation(key);
            if (!raw.empty() && raw != "true" && raw != "false")
                throw std::invalid_argument(std::string("Invalid ") + key);
            return raw == "true";
        };
        o.placement = snapshot;
        o.shot.scene = std::min(unsigned(stage - stages.begin()), 4u);
        o.shot.glass = flag("effectGlass");
        o.shot.pole = flag("effectPole");
        o.tour = flag("effectTour");
        o.tick = value("effectTick", 67, 36000);
        o.experiment.requests = value("effectSparks", 0, Fx::MaxCapacity);
        if (flag("effectGrid"))
        {
            if (o.shot.scene != 4 || o.shot.glass)
                throw std::invalid_argument("Density grid requires a burst stage without glass");
            o.shot.smoke = Smoke::Grid;
        }
        const auto &keys = document.landscape.camera;
        if (keys.Size())
        {
            const auto &key = keys[0];
            auto pose = StageOrbit(o.shot.scene);
            pose.azimuth = -key.yaw;
            pose.elevation = -key.pitch;
            pose.tanHalfFov = std::tan(key.fov * .5f);
            pose.target = Vec{key.x, key.y, key.z} + Vec{std::sin(key.yaw) * std::cos(key.pitch), std::sin(key.pitch),
                                                       -std::cos(key.yaw) * std::cos(key.pitch)} * pose.radius;
            o.shot.orbit = pose;
        }
    }

    class Player
    {
        Path m_root;
        Path m_override;
        std::unique_ptr<Fx::Instance> m_instance;
        Fx::Frame m_disabled;
        bool m_document{};

      public:
        Fx::Program program;
        Shot shot;
        bool pause{}, tour{};
        explicit Player(Path root, const Options &o)
            : m_root(std::move(root)), m_override(o.source), shot(o.shot), tour(o.tour)
        {
            m_document = o.placement.has_value();
            Select(shot.scene, o.tick, o.placement);
        }
        void Select(unsigned n, unsigned tick, const Placement &scene = {})
        {
            m_instance.reset();
            shot.scene = n;
            program = Load(m_override.empty() ? m_root / (std::string(Names[n]) + ".fx") : m_override);
            Place(program, scene);
            Seek(std::min(tick, program.duration));
        }
        void Seek(unsigned tick)
        {
            if (shot.off)
            {
                m_disabled.tick = tick;
                m_instance.reset();
                return;
            }
            if (!m_instance)
            {
                m_instance = std::make_unique<Fx::Instance>(program);
            }
            m_instance->Seek(tick);
        }
        auto Frame() const -> const Fx::Frame & { return m_instance ? m_instance->State() : m_disabled; }
        void Advance(unsigned steps)
        {
            for (unsigned i = 0; i < steps; i++)
            {
                if (Frame().tick >= program.duration)
                {
                    Seek(0);
                }
                if (m_instance)
                {
                    m_instance->Step();
                }
                else
                {
                    ++m_disabled.tick;
                }
            }
            if (tour)
            {
                shot.yaw = .54f * std::sin(Frame().tick * .02618f);
            }
        }
        void Input(const P::InputFrame &input, float dt)
        {
            if (input.Pressed(Key::Space))
            {
                pause = !pause;
            }
            if (input.Pressed(Key::R))
            {
                Seek(0);
            }
            if (input.Pressed(Key::Left) || input.Pressed(Key::Right))
            {
                pause = true;
                Seek(unsigned(
                    std::clamp(int(Frame().tick) + (input.Pressed(Key::Right) ? 1 : -1), 0, int(program.duration))));
            }
            if (input.Pressed(Key::T))
            {
                tour = !tour;
            }
            if (input.Pressed(Key::H))
            {
                shot.half = !shot.half;
                shot.smoke = Smoke::Sprites;
            }
            if (input.Pressed(Key::B) && shot.scene == 4 && m_override.empty())
            {
                shot.half = shot.flat = shot.glass = shot.coverage = false;
                shot.smoke = Smoke((unsigned(shot.smoke) + 1) % 4);
            }
            if (input.Pressed(Key::G))
            {
                shot.glass = !shot.glass;
            }
            if (input.Pressed(Key::P))
            {
                shot.pole = !shot.pole;
            }
            if (input.Pressed(Key::V))
            {
                shot.split = !shot.split;
            }
            if (input.Pressed(Key::F))
            {
                shot.flat = !shot.flat;
            }
            if (input.Pressed(Key::C))
            {
                shot.coverage = !shot.coverage;
            }
            if (input.Pressed(Key::O))
            {
                unsigned tick = Frame().tick;
                shot.off = !shot.off;
                Seek(tick);
            }
            if (m_override.empty() && !m_document)
            {
                for (unsigned i = 0; i < Names.size(); i++)
                {
                    if (input.Pressed(Key(unsigned(Key::Digit1) + i)))
                    {
                        shot = Shot{};
                        Select(i, 1);
                        pause = false;
                    }
                }
            }
            if (input.Down(Key::MouseRight))
            {
                tour = false;
                shot.yaw += input.deltaX * .004f;
                shot.pitch = std::clamp(shot.pitch + input.deltaY * .004f, -.21f, 1.1f);
            }
            shot.pan = std::clamp(shot.pan + dt * (input.Down(Key::D) - input.Down(Key::A)) * 2, -3.f, 3.f);
            shot.zoom =
                std::clamp(shot.zoom * std::exp(-.10f * input.wheel + dt * (input.Down(Key::S) - input.Down(Key::W))),
                           .35f, 3.f);
        }
    };

} // namespace Lab
