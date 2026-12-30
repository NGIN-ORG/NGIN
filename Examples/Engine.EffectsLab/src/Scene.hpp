#pragma once
#include <NGIN/Effects/Runtime.hpp>
#include <NGIN/Renderer/ParticleLayer.hpp>
#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <vector>

namespace Lab
{
    namespace G = NGIN::Graphics;
    namespace Fx = NGIN::Effects;
    namespace Particles = NGIN::Renderer::Particles;
    using Vec = Fx::Vec3;
    using V4 = Particles::Vector;
    using Path = std::filesystem::path;
    constexpr std::array Names{"weld", "spillway", "seeds", "dust", "burst"};
    inline auto Dot(Vec a, Vec b) -> float
    {
        return a.x * b.x + a.y * b.y + a.z * b.z;
    }
    inline auto XYZW(Vec a, float w) -> V4
    {
        return {a.x, a.y, a.z, w};
    }
    inline auto XYZ(V4 a) -> Vec
    {
        return {a[0], a[1], a[2]};
    }

    enum class Smoke
    {
        Sprites,
        Grid,
        Baked,
        Flipbook
    };
    struct Shot
    {
        unsigned scene{};
        Smoke smoke{};
        float yaw{}, pitch{}, zoom{1}, exposure{1}, pan{};
        bool flat{}, glass{}, pole{}, off{}, coverage{}, split{}, half{};
    };

    struct Camera
    {
        Particles::View view;
        V4 options;
    };

    inline auto MakeCamera(const Shot &s, unsigned w, unsigned h, unsigned tick, bool second = false) -> Camera
    {
        constexpr std::array height{.72f, 2.1f, 1.55f, .52f, 1.46f};
        constexpr std::array radius{4.15f, 8.43f, 5.7f, 3.2f, 8.6f};
        constexpr std::array azimuth{-.18f, -.24f, -.21f, .31f, -.15f};
        float a = s.yaw + azimuth.at(s.scene) + (second ? 1.13f : 0.f);
        float b = std::clamp(s.pitch + (s.scene == 1 ? .118f : .145f) + (second ? .21f : 0), -.05f, 1.46f);
        const Vec fwd{-std::sin(a) * std::cos(b), -std::sin(b), -std::cos(a) * std::cos(b)};
        const Vec right{std::cos(a), 0, -std::sin(a)};
        const Vec up{-std::sin(a) * std::sin(b), std::cos(b), -std::cos(a) * std::sin(b)};
        const Vec target{s.pan, height[s.scene], 0};
        const auto dist = radius[s.scene] * s.zoom;
        Camera c{};
        c.view.eyeTime = XYZW(target - fwd * dist, tick / 60.f);
        c.view.forwardTan = XYZW(fwd, .374f);
        c.view.rightAspect = XYZW(right, float(w) / h);
        c.view.upOrtho = XYZW(up, s.flat ? dist * .374f : 0);
        if (s.glass && !s.flat)
        {
            c.view.pane = {.08f, 1.14f, -.023f, 1.74f};
        }
        c.view.size = {float(w), float(h), 1.f, float(s.coverage)};
        float light = s.off ? 0.f : s.scene == 4 ? std::exp(-float(tick) * .04f) * 4.f : 1.f;
        c.options = {float(s.scene), light, float(s.pole), s.exposure};
        return c;
    }

    inline auto Load(const Path &path) -> Fx::Program
    {
        std::ifstream in(path, std::ios::binary);
        if (!in || std::filesystem::file_size(path) > Fx::MaxBytes * 4)
        {
            throw std::runtime_error("Missing or oversized effect: " + path.string());
        }
        return Fx::LoadProgram(std::string(std::istreambuf_iterator<char>(in), {}));
    }

    // One stream can have several outputs. Keep the stable emitter and birth order on depth ties.
    inline auto Extract(const Fx::Program &program, const Fx::Frame &frame, const Shot &shot, const Camera &camera)
        -> std::vector<Particles::Sample>
    {
        std::vector<Particles::Sample> data;
        if (shot.off)
        {
            return data;
        }
        auto depth = [&](Vec p) { return Dot(p - XYZ(camera.view.eyeTime), XYZ(camera.view.forwardTan)); };
        for (size_t i = 0; i < program.emitters.size(); i++)
        {
            const auto &source = program.emitters[i];
            for (const auto &p : frame.emitters.at(i).particles)
            {
                const auto random = float((p.id * 2654435761u + source.id * 5521u) & 65535u) / 65536.f;
                const float age = (p.age + .5f) / p.life;
                for (const auto &o : source.outputs)
                {
                    float alpha = Fx::Opacity(program, o, p);
                    if (alpha <= .00001f)
                    {
                        continue;
                    }
                    float size = o.size * (.75f + random * .5f);
                    auto tail = p.previous;
                    if (o.shape == Fx::Shape::Ribbon)
                    {
                        tail = p.position + (tail - p.position) * std::min(7.f, float(p.age));
                    }
                    if (o.shape == Fx::Shape::Volume)
                    {
                        size *= .72f + 1.9f * age;
                    }
                    if (depth(p.position) < -size && depth(tail) < -size)
                    {
                        continue;
                    }
                    auto pos = p.position;
                    if (shot.flat)
                    {
                        pos.z = 0;
                        tail.z = 0;
                    }
                    auto color = o.color * o.power;
                    if (o.shape == Fx::Shape::Volume)
                    {
                        const float r2 = Dot(pos, pos);
                        if (shot.scene == 0)
                        {
                            alpha *= .34f;
                        }
                        if (shot.scene == 4)
                        {
                            alpha *= .39f;
                        }
                        if (shot.scene == 3)
                        {
                            alpha *= .58f;
                        }
                        if (shot.scene == 0)
                        {
                            color = color + Vec{1, .28f, .06f} * (1.1f / (.12f + r2));
                        }
                        if (shot.scene == 4)
                        {
                            color = color + Vec{1, .29f, .04f} * (camera.options[1] * 3.8f);
                        }
                    }
                    if (o.shape == Fx::Shape::Ribbon)
                    {
                        alpha *= .44f;
                    }
                    const float light = (o.shape == Fx::Shape::Streak && o.power > 1.5f) ? 1.f : 0.f;
                    if (data.size() >= Fx::MaxCapacity)
                    {
                        throw std::runtime_error("Particle draw limit exceeded");
                    }
                    data.push_back(
                        {XYZW(pos, size), XYZW(tail, age), XYZW(color, alpha), float(o.shape), random, light, .12f});
                }
            }
        }
        std::stable_sort(data.begin(), data.end(), [&](const auto &a, const auto &b)
                         { return depth(XYZ(a.positionSize)) > depth(XYZ(b.positionSize)); });
        return data;
    }
} // namespace Lab
