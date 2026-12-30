#pragma once
#include "Quay.hpp"
#include <NGIN/Platform/Input.hpp>
#include <algorithm>
#include <cmath>

namespace Quay
{
    namespace P = NGIN::Platform;
    using Key = P::Key;

    struct Input
    {
        float forward{}, side{}, turn{}, look{};
        bool interact{};
    };
    struct Walk
    {
        static constexpr float DoorClearance = .452f;
        float x{}, z{5.286f}, yaw{}, pitch{.021f}, door{}, exposure{1};
        bool open{};
        float height{1.586f}, tanHalfFov{.548f};
        struct Bound { float x, z, width, depth; };
        std::vector<Bound> obstacles;

        unsigned tick{};
        auto Reach() const -> bool { return std::abs(x) < 1.86f && std::abs(z) < 2.33f; }
        auto Valid(float a, float b) const -> bool
        {
            if (b > 5.28f + .01f || std::abs(a) > 9.31f)
                return false;
            if (std::abs(b + .094f) < DoorClearance)
            {
                if (std::abs(a) > .695f || a < 1.26f - 2.08f * door)
                    return false;
            }
            if (b < 0)
            {
                if (b < -5.14f || std::abs(a) > 2.94f)
                    return false;
            }
            for (const auto& box : obstacles)
                if (std::abs(a - box.x) < box.width && std::abs(b - box.z) < box.depth)
                    return false;
            return true;
        }
        void Step(Input input)
        {
            const bool occupied = std::abs(z + .094f) < DoorClearance;
            if (input.interact && Reach() && !occupied)
                open = !open;
            // Keep the doorway clear if the player steps back into it
            // while the sliding panel is closing.
            if (!open && occupied)
                open = true;
            door += std::clamp(float(open) - door, -1.f / 48, 1.f / 48);
            yaw += input.turn;
            pitch = std::clamp(pitch + input.look, -1.34f, 1.34f);
            const float stride = .0435f / std::max(1.f, std::hypot(input.forward, input.side));
            float a = x + stride * (input.forward * std::sin(yaw) + input.side * std::cos(yaw));
            float b = z + stride * (-input.forward * std::cos(yaw) + input.side * std::sin(yaw));
            if (Valid(a, z))
                x = a;
            if (Valid(x, b))
                z = b;
            // Exposure follows the camera position in the indoor light zone,
            // with slower adaptation on entry than on return to the sky.
            const float target = 1.f + .74f * std::clamp(-z * .72f + .27f, 0.f, 1.f);
            exposure += (target - exposure) * (target > exposure ? .032f : .073f);
            ++tick;
        }
        auto Camera() const -> Pose
        {
            Pose p{V{x, height, z}, yaw, pitch, tick / 60.f, door, exposure};
            p.tanHalfFov = tanHalfFov;
            return p;
        }
    };

    class Player
    {
        Walk m_start;
        Input m_input;

      public:
        Walk walker;
        Player(const Snapshot& snapshot, const NGIN::Scene::Landscape& landscape)
        {
            if (landscape.camera.Size())
            {
                const auto& camera = landscape.camera[0];
                walker.x = camera.x;
                walker.z = camera.z;
                walker.yaw = camera.yaw;
                walker.pitch = camera.pitch;
                walker.height = camera.y;
                walker.tanHalfFov = std::tan(camera.fov * .5f);
            }
            walker.obstacles.clear();
            for (const auto& item : snapshot.objects)
            {
                float width = 0, depth = 0;
                switch (item.id)
                {
                case 11: width = 1.919f; depth = .81f; break;
                case 13: width = .62f; depth = .95f; break;
                case 14: width = .65f; depth = .749f; break;
                case 16: case 17: width = 1.195f; depth = 1.13f; break;
                default: continue;
                }
                const auto& m = item.current;
                auto radius = [&](unsigned row)
                {
                    return float(std::abs(m(row, 0)) * width + std::abs(m(row, 2)) * depth);
                };
                walker.obstacles.push_back({float(m(0, 3)), float(m(2, 3)), radius(0), radius(2)});
            }
            m_start = walker;
        }

        void Advance(const P::InputFrame& keys, unsigned steps)
        {
            if (!keys.focused)
            {
                m_input = {};
                return;
            }
            if (keys.Pressed(Key::R))
            {
                walker = m_start;
                m_input = {};
                return;
            }
            const auto axis = [&](Key a, Key b) { return float(keys.Down(a)) - float(keys.Down(b)); };
            m_input.forward = axis(Key::W, Key::S);
            m_input.side = axis(Key::D, Key::A);
            m_input.interact |= keys.Pressed(Key::E);
            if (keys.Down(Key::MouseRight))
            {
                m_input.turn += keys.deltaX * .003f;
                m_input.look -= keys.deltaY * .003f;
            }
            for (unsigned i = 0; i < steps; ++i)
            {
                m_input.turn += axis(Key::Right, Key::Left) * .032f;
                m_input.look += axis(Key::Up, Key::Down) * .022f;
                walker.Step(m_input);
                m_input.interact = false;
                m_input.turn = m_input.look = 0;
            }
        }
    };
} // namespace Quay
