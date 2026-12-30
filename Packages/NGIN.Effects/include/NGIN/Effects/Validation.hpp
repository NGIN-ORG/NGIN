#pragma once

#include <NGIN/Effects/Program.hpp>
#include <stdexcept>
#include <string_view>
#include <unordered_set>

namespace NGIN::Effects
{
    namespace Detail
    {
        inline void Require(bool ok, std::string_view message, Id id = 0)
        {
            if (!ok) throw std::runtime_error((id ? "Effect ID " + std::to_string(id) + " / " : "") + std::string(message));
        }

        inline auto In(float x, float lo, float hi) -> bool
        {
            return x >= lo && x <= hi;
        }

        inline auto In(Vec3 v, float lo, float hi) -> bool
        {
            return In(v.x, lo, hi) && In(v.y, lo, hi) && In(v.z, lo, hi);
        }

        inline auto ValidName(std::string_view name) -> bool
        {
            return !name.empty() && name.size() <= 64 && std::ranges::all_of(name, [](char c) {
                return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
                       c == ' ' || c == '_' || c == '-' || c == '.';
            });
        }
    }

    inline void Validate(const Program& p)
    {
        using Detail::In;
        using Detail::Require;
        Require(p.seed && p.duration && p.duration <= 3600, "Expected a positive seed and duration 1..3600");
        Require(!p.emitters.empty() && p.emitters.size() <= 64 && p.curves.size() <= 64 &&
                p.parameters.size() <= 64, "Expected 1..64 emitters and up to 64 parameters and curves");
        std::unordered_set<Id> ids;
        const auto identify = [&](Id id) { Require(id && ids.insert(id).second, "Zero or duplicate ID", id); };
        for (const auto& param : p.parameters)
        {
            identify(param.id);
            Require(Detail::ValidName(param.name), "Invalid parameter name", param.id);
            Require(param.unit == Unit::Velocity ? In(param.value, -500, 500) :
                    (param.unit == Unit::Scalar && In(param.value.x, 0, 10) && param.value.y == 0 && param.value.z == 0),
                    "Expected velocity (m/s) or scalar (x only) within limits", param.id);
        }
        for (const auto& curve : p.curves)
        {
            identify(curve.id);
            Require(curve.keys.size() >= 2 && curve.keys.size() <= 64 &&
                    curve.keys.front().age == 0 && curve.keys.back().age == 1, "Expected 2..64 keys spanning ages 0..1", curve.id);
            float prev = -1;
            for (const auto& key : curve.keys)
            {
                Require(key.age > prev && In(key.age, 0, 1) && In(key.value, 0, 1),
                        "Opacity keys must increase strictly in age and have values in 0..1", curve.id);
                prev = key.age;
            }
        }
        std::uint32_t total{};
        for (const auto& e : p.emitters)
        {
            identify(e.id);
            Require(Detail::ValidName(e.name), "Invalid emitter name", e.id);
            Require(e.capacity && e.capacity <= MaxCapacity - total, "Total capacity exceeds 1048576, or capacity is zero", e.id);
            total += e.capacity;
            Require(e.lifeTicks && e.lifeTicks <= 3600 && e.rate <= 65536 && e.burst <= 16384,
                    "Lifetime must be 1..3600 ticks, rate <= 65536 and burst <= 16384", e.id);
            Require(e.startTick <= e.endTick && e.endTick <= p.duration && (e.endTick || !e.rate),
                    "Expected startTick <= endTick <= duration and event-only rate zero", e.id);
            Require(In(e.origin, -10000, 10000) && In(e.extent, 0, 10000) && In(e.velocity, -500, 500) &&
                    In(e.spread, 0, 500), "Launch position or velocity outside limits", e.id);
            Require(e.update.size() <= 16 && !e.outputs.empty() && e.outputs.size() <= 8,
                    "Expected 0..16 updates and 1..8 outputs", e.id);
            bool bounce{};
            for (const auto& m : e.update)
            {
                identify(m.id);
                Require(m.op <= Op::Bounce && In(m.strength, 0, m.op == Op::Bounce ? 1.f : 100.f),
                        "Invalid update or strength", m.id);
                Require(!bounce, "Bounce must be the final update", m.id);
                bounce = m.op == Op::Bounce;
                if (m.parameter)
                {
                    const auto param = std::ranges::find(p.parameters, m.parameter, &Parameter::id);
                    Require(!bounce && param != p.parameters.end() &&
                            param->unit == (m.op == Op::Drag ? Unit::Velocity : Unit::Scalar),
                            "Missing binding or incorrect parameter unit", m.id);
                }
            }
            Require(!e.onContact || bounce, "Contact requires bounce", e.id);
            for (const auto& out : e.outputs)
            {
                identify(out.id);
                Require(out.shape <= Shape::Volume && In(out.color, 0, 1) && In(out.power, 0, 10000) &&
                        In(out.size, 0.001f, 20) && In(out.gain, 0, 1), "Output outside limits", out.id);
                Require(std::ranges::find(p.curves, out.curve, &Curve::id) != p.curves.end(),
                        "Missing opacity curve", out.id);
            }
        }
        // A single outgoing edge per node allows bounded chain traversal without recursion.
        for (const auto& origin : p.emitters)
        {
            Id target = origin.onContact;
            std::uint32_t fanout = 1;
            for (std::size_t depth = 0; target; ++depth)
            {
                Require(depth < p.emitters.size(), "Cycle in contact graph", origin.id);
                const auto child = std::ranges::find(p.emitters, target, &Emitter::id);
                Require(child != p.emitters.end() && child->burst, "Missing contact target or zero child burst", target);
                Require(fanout <= 4096 / child->burst, "Contact fan-out exceeds 4096 particles per source", target);
                fanout *= child->burst;
                target = child->onContact;
            }
        }
    }
}
