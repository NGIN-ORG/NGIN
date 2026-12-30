#pragma once
#include "Scene.hpp"
namespace NGIN::Renderer::EffectStage
{
    // One fixed industrial burst in an eight-metre cube. A slice occupies a
    // 32x32 tile. Keep the CPU and shader addressing in agreement.
    class Density
    {
        static constexpr int N = 32;
        using Grid = std::vector<float>;
        std::vector<Grid> m_keys;
        Smoke m_mode{};
        static auto Index(int x, int y, int z) -> size_t { return x + N * (z % 8) + 256 * (y + N * (z / 8)); }
        static auto Deposit(const Fx::Program &program, const Fx::Frame &f) -> Grid
        {
            Grid grid(N * N * N);
            for (size_t i = 0; i < program.emitters.size(); i++)
            {
                const auto &source = program.emitters[i];
                for (const auto &o : source.outputs)
                {
                    if (o.shape != Fx::Shape::Volume)
                    {
                        continue;
                    }
                    for (const auto &p : f.emitters.at(i).particles)
                    {
                        const Vec center = (p.position + Vec{4, .5f, 4}) * 4.f - Vec{.5f, .5f, .5f};
                        float age = (p.age + .5f) / p.life;
                        float r = 2.f * o.size * (.72f + 1.9f * age);
                        float weight = .85f * Fx::Opacity(program, o, p) / std::max(r, .25f);
                        auto start = [&](float v) { return std::max(0, int(std::ceil(v - r))); };
                        auto end = [&](float v) { return std::min(N - 1, int(std::floor(v + r))); };
                        for (int z = start(center.z); z <= end(center.z); ++z)
                        {
                            for (int y = start(center.y); y <= end(center.y); ++y)
                            {
                                for (int x = start(center.x); x <= end(center.x); ++x)
                                {
                                    Vec d = Vec{float(x), float(y), float(z)} - center;
                                    float kernel = std::max(0.f, 1.f - Dot(d, d) / (r * r));
                                    grid[Index(x, y, z)] += kernel * kernel * weight;
                                }
                            }
                        }
                    }
                }
            }
            return grid;
        }

      public:
        auto Sample(const Fx::Program &program, const Fx::Frame &f, Smoke mode) -> Grid
        {
            if (mode == Smoke::Grid)
            {
                return Deposit(program, f);
            }
            if (m_keys.empty() || mode != m_mode)
            {
                m_keys.clear();
                m_mode = mode;
                Fx::Instance clip(program);
                for (unsigned t = 0; t <= 240; t += 8)
                {
                    auto grid = Deposit(program, clip.State());
                    if (mode == Smoke::Flipbook)
                    {
                        Grid sheet(N * N);
                        for (int z = 0; z < N; z++)
                        {
                            for (int y = 0; y < N; y++)
                            {
                                for (int x = 0; x < N; x++)
                                {
                                    sheet[y * N + x] += grid[Index(x, y, z)];
                                }
                            }
                        }
                        m_keys.push_back(std::move(sheet));
                    }
                    else
                    {
                        m_keys.push_back(std::move(grid));
                    }
                    if (t < 240)
                    {
                        for (int j = 0; j < 8; ++j)
                        {
                            clip.Step();
                        }
                    }
                }
            }
            auto &a = m_keys.at(f.tick / 8);
            auto &b = m_keys.at(std::min<size_t>(f.tick / 8 + 1, m_keys.size() - 1));
            Grid result(N * N * N);
            for (size_t i = 0; i < a.size(); ++i)
            {
                size_t index = mode == Smoke::Flipbook ? Index(i % N, i / N, 0) : i;
                result[index] = std::lerp(a[i], b[i], (f.tick % 8) * .125f);
            }
            return result;
        }
    };
} // namespace NGIN::Renderer::EffectStage
