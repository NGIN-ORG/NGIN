#pragma once

#include "Weld.hpp"
#include <NGIN/Platform/Input.hpp>
#include <NGIN/Scene/Document.hpp>
#include <algorithm>
#include <cmath>
#include <optional>
#include <utility>
#include <vector>

namespace AfterHours
{
    namespace P = NGIN::Platform;
    namespace S = NGIN::Scene;
    using Key = P::Key;
    inline constexpr float Lift = 2.45f;
    inline constexpr unsigned Warmup = 8;
    enum class Power
    {
        Normal,
        Blackout,
        Emergency
    };

    inline auto Motion(bool lab, float ballX, std::span<const S::Light> lights) -> Vec
    {
        if (lab)
        {
            // Slide around the polished sphere, leaving 1 cm clearance.
            const float dx = ballX - .88f;
            const float dz = std::sqrt(std::max(0.f, 1.18f * 1.18f - dx * dx - .07f * .07f));
            return {ballX + .52f, 0, std::max(0.f, dz - 1.04f)};
        }
        for (const auto& light : lights)
            if (light.id == 5)
                return {light.position[0] - 2.19f, light.position[1] - 1.14f, light.position[2] + 5.24f};
        return {};
    }

    struct PlayOptions
    {
        unsigned width{1600}, height{900}, benchmark{}, stress{};
        bool overlap{}, tour{}, showcase{}, bench{};
        Power power{};
        std::optional<unsigned> shot;
        std::optional<float> lamp;
        std::vector<unsigned> off;
        std::filesystem::path effects;
        float ballX{-.52f};
        Frame frame;
        Settings settings;
        NGIN::Renderer::ViewPipeline pipeline{.indirect = NGIN::Renderer::IndirectMode::IrradianceProbes,
                                          .local = NGIN::Renderer::LocalMode::Clustered};
    };

    inline auto Forward(const S::CameraKey& pose) -> Vec
    {
        const auto c = std::cos(pose.pitch);
        return {c * std::sin(pose.yaw), std::sin(pose.pitch), -c * std::cos(pose.yaw)};
    }

    inline void Fly(S::CameraKey& p, const P::InputFrame& input, float dt)
    {
        auto axis = [&](Key a, Key b) { return float(input.Down(a)) - float(input.Down(b)); };
        p.yaw += axis(Key::Right, Key::Left) * dt * 1.6f;
        p.pitch += axis(Key::Up, Key::Down) * dt * 1.2f;
        if (input.Down(Key::MouseRight))
        {
            p.yaw += input.deltaX * .003f;
            p.pitch -= input.deltaY * .003f;
        }
        p.pitch = std::clamp(p.pitch, -1.54f, 1.54f);
        const auto f = Forward(p);
        const float stride = (input.Down(Key::Shift) ? 4.5f : 1.6f) * dt;
        const float ahead = stride * axis(Key::W, Key::S), side = stride * axis(Key::D, Key::A);
        p.x += ahead * f[0] + side * std::cos(p.yaw);
        p.y += ahead * f[1] + stride * axis(Key::E, Key::Q);
        p.z += ahead * f[2] + side * std::sin(p.yaw);
    }

    // Equal numbers of coloured points on a reproducible camera-relative grid.
    // Overlap keeps their order and hues but concentrates them in the same tiles.
    inline void Stress(std::vector<S::Light>& lights, unsigned count, bool overlap, const S::CameraKey& pose, float aspect)
    {
        constexpr Vec colors[]{{1, .2f, .07f}, {.05f, .65f, 1}, {.65f, .1f, 1}, {.1f, 1, .5f}};
        const auto f = Forward(pose);
        const Vec right{std::cos(pose.yaw), 0, std::sin(pose.yaw)};
        const Vec up{-std::sin(pose.pitch) * right[2], std::cos(pose.pitch), std::sin(pose.pitch) * right[0]};
        const Vec eye{pose.x, pose.y, pose.z};
        const unsigned rows = count == 32 ? 4 : (count == 128 ? 8 : 16);
        const float scale = std::tan(.5f * pose.fov) * (overlap ? .055f : .91f);
        lights.resize(count);
        for (unsigned i = 0; i < count; ++i)
        {
            auto& light = lights[i];
            light.id = 1000 + i;
            light.circuit = i % 5 + 1;
            light.color = colors[i % 4];
            light.range = overlap ? 4.5f : 1.2f;
            light.intensity = (overlap ? 3.f : 18.f) / count;
            light.shadow = true;
            const float depth = 1.25f + float((i * 13) % 17) / 8;
            const float x = scale * aspect * ((float(i % (rows * 2)) + .5f) / rows - 1);
            const float y = scale * ((float(i / (rows * 2)) * 2 + 1) / rows - 1);
            for (unsigned n = 0; n < 3; ++n)
                light.position[n] = eye[n] + depth * (f[n] + x * right[n] + y * up[n]);
        }
    }

    struct Player
    {
        PlayOptions options;
        S::Document scene;
        S::CameraKey camera{};
        std::vector<S::Light> lamps, active;
        std::size_t selected{};
        Power power{};
        float lift{}, target{}, clock{};
        double tick{};
        bool tour{}, moved{}, cut{true};
        Antialias aa{};

        std::unique_ptr<Weld> weld;

        Player(const PlayOptions& o, const S::Document& document, G::Device& gpu) : options(o), scene(document)
        {
            if (!scene.landscape.camera.Size()) throw std::runtime_error("After Hours needs at least one camera key");
            if (!o.effects.empty()) weld = std::make_unique<Weld>(gpu, o.effects);
            Reset();
        }

        auto Bench() const -> S::CameraKey
        {
            return scene.landscape.CameraAt(0);
        }

        auto End() const -> double
        {
            const auto& route = scene.landscape.camera;
            return double(route[route.Size() - 1].tick);
        }

        void Reset()
        {
            tick = options.shot.value_or(0);
            camera = options.bench ? Bench() : scene.landscape.CameraAt(tick);
            if (weld) weld->Reset(options.shot.value_or(112));
            clock = float(tick / 60);
            tour = options.tour;
            aa = options.frame.aa;
            cut = true;
            power = options.power;
            target = lift = options.frame.shutter;
            selected = 0;
            moved = false;
            lamps.clear();
            if (options.stress)
                Stress(lamps, options.stress, options.overlap, camera, float(options.width) / options.height);
            else
                for (auto light : scene.lights)
                    lamps.push_back(light);
            if (weld)
            {
                if (lamps.size() >= 512 || std::ranges::any_of(lamps, [](auto l) { return l.id == Weld::LightId; }))
                    throw std::runtime_error("Workshop weld requires one free light slot and reserved ID 8900");
                lamps.push_back(Weld::Light());
            }
            for (auto& light : lamps)
            {
                if (std::ranges::find(options.off, light.circuit) != options.off.end())
                    light.enabled = false;
                if (light.id == 5 && options.lamp)
                    light.position[0] = *options.lamp;
            }
        }

        void Input(const P::InputFrame& input, float dt)
        {
            if (input.Pressed(Key::R))
            {
                Reset();
                return;
            }
            if (input.Pressed(Key::T))
            {
                tour = !tour;
                if (tour)
                {
                    cut = true;
                    tick = 0;
                }
            }
            if (input.Pressed(Key::F4))
                aa = aa == Antialias::Supersample ? Antialias::Off : Antialias(unsigned(aa) + 1);
            if (!options.settings.lab && input.Pressed(Key::O))
                target = target > Lift / 2 ? 0 : Lift;
            if (input.Pressed(Key::L))
                moved = !moved;
            if (input.Pressed(Key::B))
                power = power == Power::Blackout ? Power::Normal : Power::Blackout;
            if (input.Pressed(Key::M))
                power = power == Power::Emergency ? Power::Normal : Power::Emergency;
            for (unsigned i = 1; i <= 5; ++i)
                if (input.Pressed(Key(unsigned(Key::Digit0) + i)))
                {
                    const auto onCircuit = [=](const auto& light) { return light.circuit == i; };
                    const bool on =
                        std::ranges::any_of(lamps, [&](const auto& l) { return onCircuit(l) && l.enabled; });
                    for (auto& light : lamps)
                        if (onCircuit(light))
                            light.enabled = !on;
                }
            if (!lamps.empty())
            {
                if (input.Pressed(Key::Tab))
                    selected = (selected + (input.Down(Key::Shift) ? lamps.size() - 1 : 1)) % lamps.size();
                if (input.Pressed(Key::Space))
                    lamps[selected].enabled = !lamps[selected].enabled;
            }
            if (!tour)
                Fly(camera, input, dt);
        }

        auto Next(float dt, float aspect, unsigned index) -> Frame
        {
            const bool animate = options.showcase && (tour || options.benchmark);
            if (options.benchmark)
            {
                const double progress = double(index > Warmup ? index - Warmup : 0) / (options.benchmark - 1);
                tick = options.shot ? *options.shot : progress * End();
                camera = options.bench ? Bench() : scene.landscape.CameraAt(tick);
                clock = float(tick / 60);
            }
            else
            {
                if (tour)
                {
                    camera = scene.landscape.CameraAt(tick);
                    if (tick >= End())
                        tour = false;
                    tick += dt * 60;
                }
                lift += std::clamp(target - lift, -dt * 1.5f, dt * 1.5f);
            }
            Frame frame = options.frame;
            frame.aa = aa;

            frame.eye = {camera.x, camera.y, camera.z};
            frame.forward = Forward(camera);
            frame.tanHalfFov = std::tan(.5f * camera.fov);
            frame.time = clock;
            frame.shutter = lift;
            frame.display.elapsed = dt;
            frame.display.cut = std::exchange(cut, false);
            clock += dt;
            if (options.stress)
                Stress(lamps, options.stress, options.overlap, camera, aspect);
            active = lamps;
            for (auto& l : active)
            {
                if (power == Power::Blackout || (power == Power::Emergency && l.circuit != 3))
                    l.enabled = false;
                if (!options.settings.lab && moved && l.id == 5)
                    l.position[0] += 1.4f;
            }
            if (animate)
            {
                const auto slide = [t = float(camera.tick)](float begin, float end) {
                    const float x = std::clamp((t - begin) / (end - begin), 0.f, 1.f);
                    return x * x * (3 - 2 * x);
                };
                frame.shutter = Lift * (slide(566, 669) - slide(833, 919));
                for (auto& light : active)
                {
                    if (light.id == 5)
                        light.position[0] += 1.14f * (slide(690, 765) - slide(872, 920));
                    if (camera.tick >= 1028 && camera.tick < 1080 && light.circuit == 1)
                        light.enabled = false;
                    if (camera.tick >= 1240 && camera.tick < 1326 && light.circuit != 3)
                        light.enabled = false;
                }
            }
            if (weld)
            {
                weld->Step(dt);
                if (active.back().enabled) frame.layer = weld.get();
            }
            if (options.pipeline.local != NGIN::Renderer::LocalMode::Off)
                frame.lights = active;
            frame.motion = Motion(options.settings.lab, moved ? -options.ballX : options.ballX, active);
            return frame;
        }
    };
} // namespace AfterHours
