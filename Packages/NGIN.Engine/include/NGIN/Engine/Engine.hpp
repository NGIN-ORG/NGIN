#pragma once

#include <NGIN/Engine/Runtime.hpp>
#include <NGIN/Math/Vector.hpp>

namespace NGIN::Engine
{
    using Vec3 = Math::Vector3<F32>;
    // Returns a finite world-space Y in metres. The context is borrowed.
    using Terrain = F32 (*)(F32 x, F32 z, void* context);

    struct Body
    {
        Vec3 position, velocity;
        F32 radius;
        F32 age;
    };

    struct Impact
    {
        Vec3 position;
        F32 speed;
    };

    class Physics final : public Plugin
    {
    public:
        static constexpr UIntSize Capacity = 32;
        auto Name() const noexcept -> std::string_view override { return "Physics"; }
        void SetTerrain(Terrain terrain, void* context = nullptr) noexcept;
        auto Throw(Vec3 position, Vec3 velocity, F32 radius = 0.16f) noexcept -> bool;
        [[nodiscard]] auto Bodies() const noexcept -> std::span<const Body> { return {m_bodies, m_count}; }
        [[nodiscard]] auto Impacts() const noexcept -> std::span<const Impact> { return {m_impacts, m_impactCount}; }

    private:
        auto Start() noexcept -> bool override;
        void Stop() noexcept override;
        void Reset() noexcept override;
        void Tick(F32 seconds) noexcept override;
        [[nodiscard]] auto Height(F32 x, F32 z) const noexcept -> F32;

        Terrain m_terrain = nullptr;
        void* m_context = nullptr;
        Body m_bodies[Capacity]{};
        Impact m_impacts[Capacity]{};
        UIntSize m_count = 0, m_impactCount = 0;
        bool m_running = false;
    };

    struct Particle
    {
        Vec3 position;
        F32 radius;
        F32 brightness;
        bool spark;
    };

    class Particles final : public Plugin
    {
    public:
        static constexpr UIntSize Capacity = 256;
        auto Name() const noexcept -> std::string_view override { return "Particles"; }
        void SetTerrain(Terrain terrain, void* context = nullptr) noexcept;
        void SetOrigin(Vec3 origin) noexcept { m_origin = origin; }
        // Optional. Register the source before this plugin in the same runtime.
        void SetSource(const Physics* source) noexcept { m_source = source; }
        [[nodiscard]] auto Items() const noexcept -> std::span<const Particle> { return {m_items, m_count}; }

    private:
        auto Start() noexcept -> bool override;
        void Stop() noexcept override;
        void Reset() noexcept override;
        void Tick(F32 seconds) noexcept override;
        void UpdateFireflies() noexcept;
        [[nodiscard]] auto Random() noexcept -> F32;

        struct Spark
        {
            Vec3 velocity;
            F32 life;
        };
        static constexpr UIntSize Fireflies = 112;
        Terrain m_terrain = nullptr;
        void* m_context = nullptr;
        const Physics* m_source = nullptr;
        Vec3 m_origin;
        Particle m_items[Capacity]{};
        Spark m_sparks[Capacity - Fireflies]{};
        UIntSize m_count = 0;
        UInt32 m_seed = 1;
        F32 m_time = 0;
    };
}
