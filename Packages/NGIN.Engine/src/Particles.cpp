#include <NGIN/Engine/Engine.hpp>
#include <algorithm>
#include <cmath>

namespace NGIN::Engine
{
    void Particles::SetTerrain(Terrain terrain, void* context) noexcept
    {
        m_terrain = terrain;
        m_context = context;
    }

    auto Particles::Start() noexcept -> bool
    {
        Reset();
        return true;
    }

    void Particles::Stop() noexcept
    {
        m_count = 0;
    }

    void Particles::Reset() noexcept
    {
        m_count = Fireflies;
        m_time = 0;
        m_seed = 1;
        UpdateFireflies();
    }

    auto Particles::Random() noexcept -> F32
    {
        m_seed = m_seed * 1664525u + 1013904223u;
        return static_cast<F32>(m_seed >> 8) * (1.f / 16777216.f);
    }

    void Particles::UpdateFireflies() noexcept
    {
        // Wrap in world space with a soft edge. Moving the observer does
        // not drag nearby particles through the scene.
        for (UIntSize i = 0; i < Fireflies; ++i)
        {
            const F32 k = static_cast<F32>(i);
            const F32 phase = k * 5.41f + m_time * (0.53f + static_cast<F32>(i % 7) * 0.06f);
            const F32 dx = std::remainder(k * 14.49f + 1.7f * std::sin(phase) - m_origin.X(), 35.f);
            const F32 dz = std::remainder(k * 21.63f + 1.3f * std::cos(phase * 0.73f) - m_origin.Z(), 35.f);
            const F32 x = m_origin.X() + dx, z = m_origin.Z() + dz;
            const F32 ground = m_terrain ? m_terrain(x, z, m_context) : 0.f;
            const F32 y = ground + 0.55f + 0.31f * static_cast<F32>(i % 11) + 0.32f * std::sin(phase * 1.65f);
            const F32 fade = std::clamp((17.5f - std::max(std::abs(dx), std::abs(dz))) * 0.4f, 0.f, 1.f);
            const F32 pulse = 0.5f + 0.5f * std::sin(phase * 2.3f);
            m_items[i] = {Vec3{x, y, z}, 0.023f + 0.022f * pulse, fade * (0.08f + 0.92f * pulse * pulse), false};
        }
    }

    void Particles::Tick(F32 seconds) noexcept
    {
        m_time += seconds;
        UpdateFireflies();
        for (UIntSize i = Fireflies; i < m_count;)
        {
            auto& item = m_items[i];
            auto& spark = m_sparks[i - Fireflies];
            spark.life -= seconds;
            if (spark.life <= 0)
            {
                item = m_items[--m_count];
                spark = m_sparks[m_count - Fireflies];
                continue;
            }
            spark.velocity.Y() -= 6.f * seconds;
            item.position += spark.velocity * seconds;
            item.brightness = std::min(1.f, spark.life * 4.f);
            ++i;
        }
        if (!m_source) return;
        for (const auto& impact : m_source->Impacts())
        {
            const F32 scale = std::min(1.f, impact.speed * 0.12f);
            for (UIntSize i = 0; i < 16 && m_count < Capacity; ++i)
            {
                const F32 angle = Random() * 6.2831853f;
                const F32 speed = 0.8f + Random() * scale * 4.f;
                const Vec3 velocity{speed * std::cos(angle), 0.75f + Random() * 2.6f, speed * std::sin(angle)};
                m_sparks[m_count - Fireflies] = {velocity, 0.18f + Random() * 0.46f};
                m_items[m_count++] = {impact.position, 0.015f + 0.025f * Random(), 1.f, true};
            }
        }
    }
}
