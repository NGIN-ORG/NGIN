#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace NGIN::Effects
{
    using Id = std::uint32_t;
    inline constexpr std::uint32_t Hz = 60;
    inline constexpr std::uint32_t MaxCapacity = 1u << 20;
    inline constexpr std::size_t MaxBytes = 128u * 1024;

    struct Vec3
    {
        float x{}, y{}, z{};
        auto operator==(const Vec3&) const -> bool = default;
        constexpr auto operator+(Vec3 b) const -> Vec3 { return {x + b.x, y + b.y, z + b.z}; }
        constexpr auto operator-(Vec3 b) const -> Vec3 { return {x - b.x, y - b.y, z - b.z}; }
        constexpr auto operator*(float s) const -> Vec3 { return {x * s, y * s, z * s}; }
    };

    enum class Unit : std::uint32_t { Scalar, Velocity };
    struct Parameter
    {
        Id id{};
        std::string name;
        Unit unit{};
        Vec3 value{}; // Scalar uses x only.
    };

    struct Key
    {
        float age{}, value{};
    };

    struct Curve
    {
        Id id{};
        std::vector<Key> keys;
    };

    enum class Op : std::uint32_t { Gravity, Drag, Flutter, Bounce };
    struct Module
    {
        Id id{};
        Op op{};
        float strength{};
        Id parameter{}; // Drag target velocity or scalar multiplier for gravity / flutter.
    };

    enum class Shape : std::uint32_t { Sprite, Streak, Mesh, Ribbon, Volume };
    struct Output
    {
        Id id{};
        Shape shape{};
        Vec3 color{1, 1, 1}; // Linear RGB
        float power{1}, size{0.1f}, gain{1}; // Diameter in metres
        Id curve{};
    };

    struct Emitter
    {
        Id id{};
        std::string name;
        std::uint32_t capacity{}, rate{}, startTick{}, endTick{}, burst{}, lifeTicks{};
        Vec3 origin{}, extent{}, velocity{}, spread{}; // Box half-extents in m and m/s respectively
        std::vector<Module> update;
        std::vector<Output> outputs;
        Id onContact{}; // Target emitter. Fires its burst on the next tick.
    };

    struct Program
    {
        std::uint32_t seed{1}, duration{240};
        std::vector<Parameter> parameters;
        std::vector<Curve> curves;
        std::vector<Emitter> emitters;
    };

    struct Particle
    {
        std::uint64_t id{}; // Stable request ordinal within this emitter
        Vec3 position{}, previous{}, velocity{};
        std::uint32_t age{}, life{}, contacts{};
        auto operator==(const Particle&) const -> bool = default;
    };

    struct EmitterState
    {
        std::vector<Particle> particles;
        std::uint64_t requested{}, rejected{}, retired{};
        std::uint32_t credit{};
        auto operator==(const EmitterState&) const -> bool = default;
    };

    struct Event
    {
        Id emitter{};
        Vec3 position{}; // Additional offset applied to the emitter origin
        std::uint32_t count{}; // Zero requests the authored burst
        Id producer{}, generation{}, sequence{};
        auto operator==(const Event&) const -> bool = default;
    };

    struct Frame
    {
        std::uint32_t tick{};
        std::vector<EmitterState> emitters;
        std::vector<Event> pending;
        std::uint64_t rejectedEvents{};
        auto operator==(const Frame&) const -> bool = default;
    };

    inline auto Opacity(const Program& program, const Output& output, const Particle& particle) -> float
    {
        const auto curve = std::ranges::find(program.curves, output.curve, &Curve::id);
        if (curve == program.curves.end() || !particle.life) return 0.f;
        const float u = (float(particle.age) + 0.5f) / float(particle.life);
        for (std::size_t i = 1; i < curve->keys.size(); ++i)
        {
            const auto a = curve->keys[i - 1], b = curve->keys[i];
            if (u > b.age) continue;
            const auto t = std::clamp((u - a.age) / (b.age - a.age), 0.f, 1.f);
            return output.gain * std::lerp(a.value, b.value, t * t * (3 - 2 * t));
        }
        return 0.f;
    }
}
