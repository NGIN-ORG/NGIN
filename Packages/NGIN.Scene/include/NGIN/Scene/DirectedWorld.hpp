#pragma once

#include <NGIN/Containers/Vector.hpp>
#include <NGIN/Scene/Site.hpp>
#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <string_view>

namespace NGIN::Scene
{
    enum class Biome : UInt8 { Natural, Meadow, Spruce, Birch, Autumn };
    enum class BaseTerrain : UInt8 { Basin, Hills, Level };
    enum class SculptMode : UInt8 { Raise, Smooth, Flatten, Erode, Soil, Rock, Grass };
    enum class RouteKind : UInt8 { Road, River, Lake };
    enum class RuleOp : UInt8
    {
        Constant, Density, Moisture, Falloff, Multiply, Maximum, Minimum, Invert, Threshold, Smoothstep
    };

    struct Sculpt
    {
        UInt64 id{};
        SculptMode mode{};
        F32 x{}, z{}, radius{8}, value{1}, strength{1};
        auto operator==(const Sculpt&) const -> bool = default;
    };

    struct Anchor
    {
        UInt64 id{};
        F32 x{}, z{}, y{};
        auto operator==(const Anchor&) const -> bool = default;
    };

    struct Route
    {
        UInt64 id{};
        RouteKind kind{};
        F32 width{4}, shoulder{1}, grade{.15f}, crossfall{};
        bool conform{true}, crossing{};
        UInt64 outlet{};
        Containers::Vector<Anchor> points;
        auto operator==(const Route& b) const -> bool
        {
            return id == b.id && kind == b.kind && width == b.width && shoulder == b.shoulder &&
                   grade == b.grade && crossfall == b.crossfall && conform == b.conform &&
                   crossing == b.crossing && outlet == b.outlet && std::ranges::equal(points, b.points);
        }
        // The same centreline used for projection, including the closing edge of a lake.
        // Synthetic subdivision points have no persistent ID.
        template<class Visit>
        void VisitSegments(Visit&& visit) const;
        [[nodiscard]] auto Distance(F32 x, F32 z) const -> F32;
    };

    struct Rule
    {
        UInt32 id{};
        RuleOp op{};
        UInt32 a{}, b{};
        F32 value{};
        auto operator==(const Rule&) const -> bool = default;
    };

    struct Zone
    {
        UInt64 id{};
        Biome biome{};
        F32 x{}, z{}, radius{12}, falloff{}, density{1}, moisture{1}, age{1};
        Int32 priority{};
        Containers::Vector<Rule> rules;
        F32 spacing{};
        bool fern{};
        UInt32 ruleVersion{1};
        auto operator==(const Zone& b) const -> bool
        {
            return id == b.id && biome == b.biome && x == b.x && z == b.z && radius == b.radius &&
                   falloff == b.falloff && density == b.density && moisture == b.moisture &&
                   age == b.age && priority == b.priority && spacing == b.spacing && fern == b.fern &&
                   ruleVersion == b.ruleVersion && std::ranges::equal(rules, b.rules);
        }
        // Optional scratch holds one value per node in topological order (maximum 32).
        [[nodiscard]] auto Evaluate(F32 x, F32 z, F32* values = nullptr) const -> F32;
    };

    struct Protection
    {
        UInt64 id{};
        F32 x{}, z{}, radius{1.5f};
        bool fixed{}; // A fixed scene landmark protects the terrain pad as well as the trunk.
        auto operator==(const Protection&) const -> bool = default;
    };

    struct Suppression
    {
        Int32 x{}, z{};
        UInt32 slot{};
        UInt64 tree{}; // Optional ID of an authored replacement.
        auto operator==(const Suppression&) const -> bool = default;
    };

    struct Surface
    {
        F32 raise{}, cover{1};
        bool exclude{};
        Biome biome{};
        F32 biomeWeight{};
        F32 road{}, water{}, waterHeight{}, soil{}, rock{}, grass{}, age{1}, moisture{}, score{}, spacing{}, fern{};
        UInt64 zone{}, route{}, forestZone{}, fernZone{};
    };

    struct DirectedWorld
    {
        UInt64 id{}; // Zero denotes an unmodified v1 landscape.
        UInt32 seed{};
        BaseTerrain base{};
        F32 relief{1};
        Containers::Vector<Sculpt> sculpts;
        Containers::Vector<Route> routes;
        Containers::Vector<Zone> zones;
        Containers::Vector<Protection> protections;
        Containers::Vector<Suppression> suppressions;

        auto operator==(const DirectedWorld& b) const -> bool
        {
            return id == b.id && seed == b.seed && base == b.base && relief == b.relief &&
                   std::ranges::equal(sculpts, b.sculpts) && std::ranges::equal(routes, b.routes) &&
                   std::ranges::equal(zones, b.zones) && std::ranges::equal(protections, b.protections) &&
                   std::ranges::equal(suppressions, b.suppressions);
        }
        [[nodiscard]] auto Diagnostic() const -> std::string_view;
        [[nodiscard]] auto Valid() const -> bool { return Diagnostic().empty(); }
        [[nodiscard]] auto Suppressed(Int32 x, Int32 z, UInt32 slot = 0) const -> bool
        {
            return std::ranges::any_of(suppressions, [&](const auto& entry) {
                return entry.x == x && entry.z == z && entry.slot == slot;
            });
        }
        [[nodiscard]] auto Clearance(const Route& route, const Protection& p) const -> F32
        {
            return route.Distance(p.x, p.z) - route.width * .5f - route.shoulder - p.radius;
        }
        void Apply(Surface& sample, F32 x, F32 z, F32 baseHeight, F32 smoothHeight) const;
    };
}

#include "WorldFields.inl"
#include "WorldValidation.inl"
