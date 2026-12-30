#pragma once

#include "Game.hpp"
#include "WorldEffects.hpp"

#include <algorithm>
#include <cmath>
#include <utility>

namespace Meadow
{
    // Accumulate pointer motion and taps between simulation ticks. Consume
    // them once, even when a single frame advances several fixed steps.
    struct ReachControls
    {
        bool lift{}, jump{};
        float dragTurn{}, dragLook{};
        Controls held{};

        void Read(const NGIN::Platform::InputFrame& input)
        {
            held = ReadInput(input);
            if (input.Down(NGIN::Platform::Key::MouseRight))
            {
                dragTurn += input.deltaX * .09f;
                dragLook -= input.deltaY * .13f;
            }
            lift |= held.lift;
            jump |= held.jump;
        }

        auto Consume() -> Controls
        {
            auto tick = held;
            tick.turn += std::exchange(dragTurn, 0.f);
            tick.look += std::exchange(dragLook, 0.f);
            tick.lift = std::exchange(lift, false);
            tick.jump = std::exchange(jump, false);
            return tick;
        }
    };

    // Free flight and ground navigation for authored worlds and interiors.
    // The host supplies its height source, which can include a baked world.
    struct Navigation
    {
        NGIN::Scene::CameraKey pose;
        bool manual{true}, walking{};
        float stride{};

        void Move(const NGIN::Platform::InputFrame& input, float dt, bool world, float limitX, float limitZ,
                  const auto& floor, WorldEffects* effects, double seconds)
        {
            using Key = NGIN::Platform::Key;
            if (input.Pressed(Key::G))
            {
                stride = 0;
                walking = !walking;
                manual = true;
            }
            auto axis = [&](Key a, Key b) { return float(input.Down(a)) - float(input.Down(b)); };
            const float x = axis(Key::D, Key::A), z = axis(Key::W, Key::S), y = axis(Key::E, Key::Q);
            const float turn = axis(Key::Right, Key::Left), tilt = axis(Key::Up, Key::Down);
            if (x || y || z || turn || tilt || input.Down(Key::MouseRight))
                manual = true;
            if (manual)
            {
                const float speed = dt * (input.Down(Key::Shift) ? (world ? 120.f : 32.f) : walking ? 3.4f : 8.f);
                const float mouse = input.Down(Key::MouseRight) ? .0028f : 0.f;
                pose.yaw += input.deltaX * mouse + turn * dt * 1.3f;
                pose.pitch = std::clamp(pose.pitch - input.deltaY * mouse + tilt * dt, -1.54f, 1.54f);
                const auto before = pose;
                pose.x = std::clamp(pose.x + speed * (x * std::cos(pose.yaw) + z * std::sin(pose.yaw)),
                                    -limitX, limitX);
                pose.z = std::clamp(pose.z + speed * (x * std::sin(pose.yaw) - z * std::cos(pose.yaw)),
                                    -limitZ, limitZ);
                if (effects && walking)
                {
                    stride += std::hypot(pose.x - before.x, pose.z - before.z);
                    if (stride >= 1.65f)
                    {
                        stride = std::fmod(stride, 1.65f);
                        effects->Impact(seconds, pose.x, pose.z);
                    }
                }
                const float ground = floor(pose.x, pose.z);
                pose.y = walking ? ground + 1.62f
                                 : std::clamp(pose.y + y * speed, ground + .32f, world ? 550.f : 215.f);
            }
        }

        auto Forward() const -> std::array<float, 3>
        {
            return {std::sin(pose.yaw) * std::cos(pose.pitch), std::sin(pose.pitch),
                    -std::cos(pose.yaw) * std::cos(pose.pitch)};
        }
    };

    struct LightingChanges
    {
        bool provider{}, contact{}, filter{}, view{}, emission{};
        auto Rebind() const -> bool { return provider || view || emission; }
    };

    inline auto AdjustLighting(const NGIN::Platform::InputFrame& input, float dt, Lighting& lighting,
                               Weather& weather, unsigned& overlay, bool sponza, bool chapel,
                               bool probeRoom = false) -> LightingChanges
    {
        using Key = NGIN::Platform::Key;
        using Mode = NGIN::Renderer::IndirectMode;
        const bool indoor = sponza || chapel;
        LightingChanges changed;
        if ((input.Pressed(Key::P) || (input.Pressed(Key::H) && indoor) ||
             ((input.Pressed(Key::C) || input.Pressed(Key::V)) && sponza)) && !lighting.repair)
        {
            if (input.Pressed(Key::V) && sponza) lighting.indirect = Mode::SplitRC;
            else if (input.Pressed(Key::C) && sponza) lighting.indirect = Mode::DDGI;
            else if (input.Pressed(Key::H) && indoor) lighting.indirect = Mode::Hybrid;
            else lighting.indirect = lighting.indirect == Mode::SurfaceCache
                ? Mode::IrradianceProbes : Mode::SurfaceCache;
            lighting.view = LightingView::Surface;
            lighting.giDiagnostic = overlay = 0;
            changed.provider = true;
        }
        if (input.Pressed(Key::N) && sponza && lighting.indirect == Mode::DDGI &&
            lighting.view == LightingView::Surface && !lighting.giDiagnostic && !overlay)
        {
            weather.contact = Weather::Contact((unsigned(weather.contact) + 1) % (unsigned(Weather::Contact::SSILVB) + 1));
            changed.contact = true;
        }
        if (input.Pressed(Key::B) && indoor && lighting.indirect == Mode::SurfaceCache &&
            lighting.view == LightingView::Surface && !overlay && lighting.adaptiveFilter &&
            lighting.stochasticGather && lighting.history >= 8)
        {
            using Filter = Weather::SurfaceFilter;
            weather.surfaceFilter = weather.surfaceFilter == Filter::Stable ? Filter::Original : Filter::Stable;
            changed.filter = true;
        }
        if (input.Pressed(Key::I))
        {
            lighting.giDiagnostic = overlay = 0;
            lighting.view = LightingView((unsigned(lighting.view) + 1) % 5);
            if (lighting.indirect == Mode::Off) lighting.indirect = Mode::SurfaceCache;
            if ((lighting.indirect == Mode::IrradianceProbes || lighting.indirect == Mode::DDGI ||
                 lighting.indirect == Mode::SplitRC) && lighting.view == LightingView::Patches)
                lighting.view = LightingView::Direct;
            changed.view = true;
        }
        weather.azimuth += dt * 27 * (int(input.Down(Key::K)) - int(input.Down(Key::J)));
        if ((chapel || lighting.sphereEmitters || probeRoom) && input.Pressed(Key::L))
        {
            lighting.emission = lighting.emission > 0 ? 0 : 1;
            if (chapel) lighting.lamps = lighting.emission;
            changed.emission = true;
        }
        return changed;
    }
} // namespace Meadow
