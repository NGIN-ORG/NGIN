#pragma once

#include <NGIN/Containers/Vector.hpp>
#include <algorithm>
#include <cmath>
#include <numbers>

namespace NGIN::Scene
{
    // World-space XZ disk. Height and density have smooth shoulders. Exclusion
    // removes procedural scatter inside the disk without affecting authored IDs.
    struct Stroke
    {
        F32 x{}, z{}, radius{1}, raise{}, cover{1};
        bool exclude{};
        auto operator==(const Stroke&) const -> bool = default;
    };

    struct Surface
    {
        F32 raise{}, cover{1};
        bool exclude{};
    };

    // 60 Hz. Y up, yaw zero toward -Z, positive yaw toward +X. Radians.
    struct CameraKey
    {
        UInt64 tick{};
        F32 x{}, y{}, z{}, yaw{}, pitch{}, fov{1.066068f};
        auto operator==(const CameraKey&) const -> bool = default;
    };

    struct Landscape
    {
        F32 wind{1};
        Containers::Vector<Stroke> strokes;
        Containers::Vector<CameraKey> camera;

        [[nodiscard]] auto Valid() const -> bool
        {
            if (!(wind >= 0 && wind <= 2) || strokes.Size() > 4096 || camera.Size() > 4096) return false;
            for (const auto& s : strokes)
                if (!(std::abs(s.x) <= 1e6f && std::abs(s.z) <= 1e6f && s.radius >= .05f && s.radius <= 4096 &&
                      std::abs(s.raise) <= 8 && s.cover >= 0 && s.cover <= 2)) return false;
            for (UIntSize i = 0; i < camera.Size(); ++i)
            {
                const auto& k = camera[i];
                if ((i && camera[i - 1].tick >= k.tick) || k.tick > 5184000 ||
                    !(std::abs(k.x) <= 1e6f && std::abs(k.y) <= 1e6f && std::abs(k.z) <= 1e6f &&
                      std::abs(k.yaw) <= 1e6f && std::abs(k.pitch) <= 1.52f && k.fov >= .1f && k.fov <= 3.f))
                    return false;
            }
            return true;
        }

        [[nodiscard]] auto Sample(F32 x, F32 z) const -> Surface
        {
            Surface sample;
            for (const auto& s : strokes)
            {
                const auto dx = x - s.x, dz = z - s.z;
                const auto d2 = dx * dx + dz * dz;
                if (d2 >= s.radius * s.radius) continue;
                const auto t = 1 - d2 / (s.radius * s.radius);
                const auto weight = t * t * (3 - 2 * t);
                sample.raise = std::clamp(sample.raise + weight * s.raise, -8.f, 8.f);
                if (s.cover != 1) sample.cover = std::lerp(sample.cover, s.cover, weight);
                sample.exclude |= s.exclude;
            }
            return sample;
        }

        [[nodiscard]] auto CameraAt(F64 tick) const -> CameraKey
        {
            if (!camera.Size()) return {};
            if (!(tick > camera[0].tick)) return camera[0];
            const auto upper = std::ranges::lower_bound(camera, tick, {}, &CameraKey::tick);
            if (upper == camera.end()) return camera[camera.Size() - 1];
            const auto& b = *upper;
            const auto& a = *(upper - 1);
            const auto t = F32((tick - a.tick) / (b.tick - a.tick));
            const auto turn = std::remainder(b.yaw - a.yaw, 2 * std::numbers::pi_v<F32>);
            return {UInt64(tick), std::lerp(a.x, b.x, t), std::lerp(a.y, b.y, t), std::lerp(a.z, b.z, t),
                    a.yaw + t * turn, std::lerp(a.pitch, b.pitch, t), std::lerp(a.fov, b.fov, t)};
        }
    };
}
