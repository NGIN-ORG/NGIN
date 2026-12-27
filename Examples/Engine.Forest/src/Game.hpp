#pragma once

#include "Frame.hpp"
#include <NGIN/Containers/Vector.hpp>
#include <NGIN/Engine/Engine.hpp>
#include <NGIN/Platform/Input.hpp>

namespace Forest
{
    namespace E = NGIN::Engine;
    namespace P = NGIN::Platform;

    class Game
    {
      public:
        explicit Game(bool voxel = false);
        // A true result invalidates the static mesh. The host chooses when to upload it.
        auto Update(const P::InputFrame &input, float dt) -> bool;
        // Replay the trail using game actions. A completed run restarts on the next step.
        auto TrailInput() const -> P::InputFrame;
        auto Extract(unsigned width, unsigned height) -> Frame;
        auto World() const -> const Grove & { return m_world; }
        auto Voxel() const -> bool { return m_voxel; }
        auto Collected() const -> unsigned { return m_collected; }
        auto Ticks() const -> NGIN::UInt64 { return m_runtime.TickCount(); }

      private:
        Grove m_world;
        E::Physics m_physics;
        E::Particles m_particles;
        E::Runtime m_runtime;
        Vec3 m_eye{};
        float m_yaw{}, m_pitch{}, m_time{}, m_vertical{}, m_zoom = .59f;
        bool m_voxel, m_fly{}, m_paused{}, m_shadows = true, m_wind = true, m_day = true;
        bool m_help = false, m_hud = true;
        unsigned m_collected{};
        float m_flash{};
        NGIN::Containers::Vector<Sprite> m_sprites;
        NGIN::Containers::Vector<Glyph> m_glyphs;

        auto Forward() const -> Vec3;
        void Restart();
        void Overlay(unsigned width, unsigned height);
    };
}
