#pragma once

#include <NGIN/Scene/DirectedWorld.hpp>
#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>

namespace NGIN::Scene
{
    enum class Tree : UInt8 { Spruce, Birch, Maple };

    struct TreePlacement
    {
        UInt64 id{};
        F32 x{}, z{};
        Tree species{};
        F32 scale{1};
        UInt32 appearance{};
        auto operator==(const TreePlacement&) const -> bool = default;
    };

    // World-space XZ disk. Height and density have smooth shoulders. Exclusion
    // removes procedural scatter inside the disk without affecting authored IDs.
    struct Stroke
    {
        F32 x{}, z{}, radius{1}, raise{}, cover{1};
        bool exclude{};
        Biome biome{};
        auto operator==(const Stroke&) const -> bool = default;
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
        Containers::Vector<TreePlacement> trees;
        DirectedWorld world;

        [[nodiscard]] auto Valid() const -> bool
        {
            if (!world.Valid() || !(wind >= 0 && wind <= 2) || strokes.Size() > 4096 || camera.Size() > 4096 ||
                trees.Size() > 4096) return false;
            for (const auto& s : strokes)
                if (!(std::abs(s.x) <= 1e6f && std::abs(s.z) <= 1e6f && s.radius >= .05f && s.radius <= 4096 &&
                      std::abs(s.raise) <= 8 && s.cover >= 0 && s.cover <= 2 && s.biome <= Biome::Autumn)) return false;
            if (trees.Size())
            {
                Containers::Vector<UInt64> ids;
                ids.Reserve(trees.Size());
                Containers::Vector<UInt32> cells;
                cells.Reserve(trees.Size());
                const F32 extentX = world.id ? 1536.f : 512.f, extentZ = world.id ? 2560.f : 512.f;
                for (const auto& t : trees)
                {
                    if (!(t.id && (world.id || !t.appearance) && t.x >= -extentX && t.x < extentX &&
                          t.z >= -extentZ && t.z < extentZ &&
                          t.species <= Tree::Maple && t.scale >= .25f && t.scale <= 2.5f)) return false;
                    cells.PushBack(UInt32(HomeCell(t.z, 16) + 160) * 192 + UInt32(HomeCell(t.x, 16) + 96));
                    ids.PushBack(t.id);
                }
                std::ranges::sort(ids);
                if (std::ranges::adjacent_find(ids) != ids.end()) return false;
                std::ranges::sort(cells);
                for (UIntSize i = 8; i < cells.Size(); ++i) if (cells[i] == cells[i - 8]) return false;
            }
            for (const auto& p : world.protections)
                if (!p.fixed)
                {
                    const auto tree = std::ranges::find(trees, p.id, &TreePlacement::id);
                    if (tree == trees.end() || tree->x != p.x || tree->z != p.z) return false;
                }
            for (const auto& s : world.suppressions)
                if (s.tree && std::ranges::find(trees, s.tree, &TreePlacement::id) == trees.end()) return false;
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

        [[nodiscard]] auto Sample(F32 x, F32 z, F32 baseHeight = 0,
                                  F32 smoothHeight = std::numeric_limits<F32>::quiet_NaN()) const -> Surface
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
                if (s.biome != Biome::Natural)
                {
                    if (sample.biome == s.biome) sample.biomeWeight = std::max(sample.biomeWeight, weight);
                    else
                    {
                        sample.biome = s.biome;
                        sample.biomeWeight = weight;
                    }
                }
            }
            if (world.id) world.Apply(sample, x, z, baseHeight, smoothHeight);
            return sample;
        }

        // The plan, height query and cooker must smooth against the same
        // unmodified terrain, regardless of the resolution of their grids.
        template<class Height>
        [[nodiscard]] auto SampleWorld(F32 x, F32 z, Height&& base, F32* elevation = nullptr) const -> Surface
        {
            const F32 h = base(x, z);
            F32 average = h;
            for (const auto& layer : world.sculpts)
                if ((layer.mode == SculptMode::Smooth || layer.mode == SculptMode::Erode) &&
                    std::abs(x - layer.x) <= layer.radius && std::abs(z - layer.z) <= layer.radius)
                {
                    average = .25f * (base(x - 2, z) + base(x + 2, z) + base(x, z - 2) + base(x, z + 2));
                    break;
                }
            const auto result = Sample(x, z, h, average);
            if (elevation) *elevation = h + result.raise;
            return result;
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
