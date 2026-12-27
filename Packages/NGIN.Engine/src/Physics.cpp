#include <NGIN/Engine/Engine.hpp>
#include <algorithm>
#include <cmath>

namespace NGIN::Engine
{
    namespace
    {
        // Equal density spheres. Separate overlaps by inverse mass and
        // apply restitution only to approaching bodies.
        void ResolvePair(Body& a, Body& b) noexcept
        {
            const Vec3 delta = b.position - a.position;
            const F32 radius = a.radius + b.radius;
            const F32 distanceSquared = Math::LengthSquared(delta);
            if (distanceSquared >= radius * radius) return;

            const F32 distance = std::sqrt(distanceSquared);
            const Vec3 normal = distance > 0 ? delta / distance : Vec3{1, 0, 0};
            const F32 ma = a.radius * a.radius * a.radius;
            const F32 mb = b.radius * b.radius * b.radius;
            const F32 weightA = mb / (ma + mb), weightB = ma / (ma + mb);
            const Vec3 correction = normal * (radius - distance);
            a.position -= correction * weightA;
            b.position += correction * weightB;
            const F32 relative = Math::Dot(b.velocity - a.velocity, normal);
            if (relative >= 0) return;
            const Vec3 change = normal * (-1.75f * relative);
            a.velocity -= change * weightA;
            b.velocity += change * weightB;
        }
    }

    void Physics::SetTerrain(Terrain terrain, void* context) noexcept
    {
        m_terrain = terrain;
        m_context = context;
    }

    auto Physics::Height(F32 x, F32 z) const noexcept -> F32
    {
        return m_terrain ? m_terrain(x, z, m_context) : 0.f;
    }

    auto Physics::Start() noexcept -> bool
    {
        m_running = true;
        return true;
    }

    void Physics::Stop() noexcept
    {
        m_running = false;
        Reset();
    }

    void Physics::Reset() noexcept
    {
        m_count = m_impactCount = 0;
    }

    auto Physics::Throw(Vec3 position, Vec3 velocity, F32 radius) noexcept -> bool
    {
        if (!m_running || m_count == Capacity || !(radius >= 0.02f && radius <= 10.f) ||
            !std::isfinite(Math::LengthSquared(position)) || !std::isfinite(Math::LengthSquared(velocity))) return false;
        m_bodies[m_count++] = {position, velocity, radius, 0.f};
        return true;
    }

    void Physics::Tick(F32 seconds) noexcept
    {
        m_impactCount = 0;
        F32 maxSpeed = 0.f, minRadius = 10.f;
        for (UIntSize i = 0; i < m_count;)
        {
            auto& body = m_bodies[i];
            body.age += seconds;
            if (body.age >= 12.f)
            {
                body = m_bodies[--m_count];
                continue;
            }
            maxSpeed = std::max(maxSpeed, Math::Length(body.velocity));
            minRadius = std::min(minRadius, body.radius);
            ++i;
        }

        // Aim for ≤ half the smallest radius of travel per substep.
        // Bound worst-case work even when a caller supplies extreme speeds.
        const UInt32 substeps = static_cast<UInt32>(std::clamp(std::ceil(2.f * maxSpeed * seconds / minRadius), 1.f, 16.f));
        const F32 dt = seconds / static_cast<F32>(substeps);
        for (UInt32 step = 0; step < substeps; ++step)
        {
            for (UIntSize i = 0; i < m_count; ++i)
            {
                auto& body = m_bodies[i];
                body.velocity.Y() -= 9.81f * dt;
                body.position += body.velocity * dt;
            }
            for (UIntSize i = 0; i < m_count; ++i)
                for (UIntSize j = i + 1; j < m_count; ++j)
                    ResolvePair(m_bodies[i], m_bodies[j]);

            for (UIntSize i = 0; i < m_count; ++i)
            {
                auto& body = m_bodies[i];
                auto& pos = body.position;
                const F32 floor = Height(pos.X(), pos.Z()) + body.radius;
                if (pos.Y() > floor) continue;
                pos.Y() = floor;
                const F32 h = body.radius * 0.5f;
                const Vec3 normal = Math::Normalize(Vec3{
                    Height(pos.X() - h, pos.Z()) - Height(pos.X() + h, pos.Z()), 2.f * h,
                    Height(pos.X(), pos.Z() - h) - Height(pos.X(), pos.Z() + h)});
                const F32 speed = -Math::Dot(body.velocity, normal);
                if (speed <= 0) continue;
                if (speed > 1.4f && m_impactCount < Capacity)
                    m_impacts[m_impactCount++] = {pos - normal * body.radius, speed};
                const F32 bounce = speed > 0.55f ? 0.66f : 0.f;
                const Vec3 tangent = body.velocity + normal * speed;
                body.velocity = tangent * (bounce > 0 ? 0.88f : 1.f - 4.f * dt) + normal * (speed * bounce);
            }
        }
    }
}
