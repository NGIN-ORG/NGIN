#pragma once

#include <NGIN/Effects/Bytecode.hpp>
#include <limits>
#include <tuple>

namespace NGIN::Effects
{
    inline constexpr std::size_t MaxEvents = 1024;
    inline constexpr float StepSeconds = 1.f / Hz;

    // Finite one-sided surface, including a zero-thickness plate or streamed terrain patch.
    struct Patch
    {
        float minX{}, maxX{}, minZ{}, maxZ{};
        float ground{}, slopeX{}, slopeZ{};
    };

    struct Fields
    {
        Vec3 wind{}; // Additive world gust in m/s.
        float ground{}, slopeX{}, slopeZ{}; // Surface y = ground + slopeX*x + slopeZ*z.
        std::uint64_t revision{};
        std::span<const Patch> patches{}; // Borrowed only for one tick. At most 16.
        [[nodiscard]] auto Default() const -> bool
        {
            return wind == Vec3{} && ground == 0 && slopeX == 0 && slopeZ == 0 && !revision && patches.empty();
        }
    };

    struct TickInputs
    {
        std::uint32_t tick{};
        std::span<const Event> events{};
        Fields fields{};
    };

    // Collision-free, constant-acceleration output. The caller expires the record at life ticks.
    [[nodiscard]] inline auto EvaluateBallistic(const Particle& birth, Vec3 acceleration, std::uint32_t age) -> Particle
    {
        auto result = birth;
        const auto at = [&](float t) { return birth.position + birth.velocity * t + acceleration * (.5f * t * t); };
        const auto seconds = float(age) * StepSeconds;
        result.previous = at(age ? float(age - 1) * StepSeconds : 0.f);
        result.position = at(seconds);
        result.velocity = birth.velocity + acceleration * seconds;
        result.age = age;
        return result;
    }

    namespace Detail
    {
        // Independent random channels. Integer operations wrap modulo 2^32.
        inline auto Mix(std::uint32_t x) -> std::uint32_t
        {
            x = (x ^ (x >> 16)) * 0x7feb352du;
            x = (x ^ (x >> 15)) * 0x846ca68bu;
            return x ^ (x >> 16);
        }

        inline auto Variation(std::uint32_t key, std::uint32_t channel) -> float
        {
            return float(Mix(key + channel) >> 8) * (1.f / 8388608.f) - 1.f;
        }

        inline auto EventKey(const Event& event)
        {
            return std::tuple(event.producer, event.generation, event.sequence);
        }

        inline auto Dot(Vec3 a, Vec3 b) -> float { return a.x * b.x + a.y * b.y + a.z * b.z; }

        inline auto Integrate(Particle& p, std::span<const Module> updates, std::span<const Vec3> values,
                              const ::NGIN::Effects::Fields& input, Vec3& impact) -> bool
        {
            p.previous = p.position;
            float gravity{}, bounce = -1;
            for (std::size_t i = 0; i < updates.size(); ++i)
            {
                const auto& m = updates[i];
                const auto v = values[i];
                switch (m.op)
                {
                case Op::Gravity:
                {
                    const float a = m.strength * v.x;
                    gravity += a;
                    p.velocity.y -= a * StepSeconds;
                    break;
                }
                case Op::Drag:
                {
                    const float factor = (std::min)(1.f, m.strength * StepSeconds);
                    p.velocity = p.velocity + (v + input.wind - p.velocity) * factor;
                    break;
                }
                case Op::Flutter:
                {
                    const float phase = float((Mix(std::uint32_t(p.id)) + p.age) % 120u);
                    const float wave = 1.f - std::abs(phase - 60.f) / 30.f;
                    p.velocity = p.velocity + Vec3{wave, -.25f * wave, .44f * wave} * (m.strength * v.x * StepSeconds);
                    break;
                }
                case Op::Bounce: bounce = m.strength; break;
                }
            }
            p.position = p.position + p.velocity * StepSeconds;
            p.position.y += gravity * (.5f * StepSeconds * StepSeconds);
            if (bounce < 0) return false;

            // Intersect the actual travel segment, reflect at time of contact,
            // then consume the remaining fraction. No endpoint-only height test.
            Vec3 n{};
            float t = 2, inv{};
            const auto consider = [&](Vec3 normal, float level, const Patch* patch) {
                const float a = Dot(normal, p.previous) - level;
                const float b = Dot(normal, p.position) - level;
                if (b >= 0 || (patch && a < 0)) return;
                const float hit = a > 0 ? a / (a - b) : 0.f;
                if (hit >= t) return;
                const float scale = 1.f / Dot(normal, normal);
                const auto point = a > 0 ? p.previous + (p.position - p.previous) * hit
                                         : p.previous - normal * (a * scale);
                if (patch && (point.x < patch->minX || point.x >= patch->maxX ||
                              point.z < patch->minZ || point.z >= patch->maxZ)) return;
                impact = point;
                t = hit;
                inv = scale;
                n = normal;
            };
            consider({-input.slopeX, 1, -input.slopeZ}, input.ground, nullptr);
            for (const auto& patch : input.patches)
                consider({-patch.slopeX, 1, -patch.slopeZ}, patch.ground, &patch);
            if (t > 1) return false;
            const float incoming = Dot(n, p.velocity);
            if (incoming < 0) p.velocity = p.velocity - n * ((1.f + bounce) * incoming * inv);
            p.position = impact + p.velocity * ((1.f - t) * StepSeconds);
            return incoming < 0 && p.contacts++ == 0;
        }
    }

    class Instance;

    class Checkpoint
    {
        friend class Instance;
        Frame m_frame;
        std::uint64_t m_simulation{}, m_fields{};
        bool m_external{};
    public:
        [[nodiscard]] auto Tick() const -> std::uint32_t { return m_frame.tick; }
    };

    class Instance
    {
    public:
        explicit Instance(const Program& program) : m_program(program)
        {
            Validate(m_program);
            m_frame.emitters.resize(m_program.emitters.size());
            m_bindings.resize(m_program.emitters.size());
            for (std::size_t i = 0; i < m_program.emitters.size(); ++i)
            {
                const auto& e = m_program.emitters[i];
                m_frame.emitters[i].particles.reserve(e.capacity);
                for (const auto& module : e.update)
                {
                    const auto param = std::ranges::find(m_program.parameters, module.parameter, &Parameter::id);
                    m_bindings[i].push_back(param != m_program.parameters.end() ? param->value :
                                            (module.op == Op::Drag ? Vec3{} : Vec3{1, 0, 0}));
                }
            }
            m_frame.pending.reserve(MaxEvents);
            m_children.reserve(MaxEvents);
            m_events.reserve(MaxEvents);
            auto simulation = m_program;
            simulation.curves.clear();
            for (auto& e : simulation.emitters) e.outputs.clear();
            Detail::Writer writer;
            Detail::Fields(writer, simulation);
            m_simulation = writer.hash.value;
        }

        [[nodiscard]] auto State() const noexcept -> const Frame& { return m_frame; }

        // Copying is explicit at publication. State() remains the zero-copy
        // alternative while the single owner is between ticks.
        [[nodiscard]] auto Publish() const -> Frame { return m_frame; }

        [[nodiscard]] auto Capture() const -> Checkpoint
        {
            Checkpoint saved;
            saved.m_frame = m_frame;
            saved.m_simulation = m_simulation;
            saved.m_fields = m_fieldRevision;
            saved.m_external = m_external;
            return saved;
        }

        void Restore(const Checkpoint& saved, std::uint64_t revision = 0)
        {
            Detail::Require(saved.m_simulation == m_simulation && saved.m_fields == revision, "Incompatible checkpoint");
            auto restored = saved.m_frame;
            for (std::size_t i = 0; i < restored.emitters.size(); ++i)
                restored.emitters[i].particles.reserve(m_program.emitters[i].capacity);
            restored.pending.reserve(MaxEvents);
            m_frame = std::move(restored);
            m_external = saved.m_external;
            m_fieldRevision = revision;
        }

        void Reset()
        {
            m_frame.tick = 0;
            m_frame.pending.clear();
            m_frame.rejectedEvents = 0;
            m_external = false;
            m_fieldRevision = 0;
            for (auto& state : m_frame.emitters)
            {
                state.particles.clear();
                state.credit = 0;
                state.requested = state.rejected = state.retired = 0;
            }
        }

        void Seek(std::uint32_t tick)
        {
            Detail::Require(tick <= m_program.duration, "Seek beyond authored duration");
            Detail::Require(!m_external, "Exact seek needs recorded inputs. Reset and replay the input tape.");
            if (tick < m_frame.tick) Reset();
            while (m_frame.tick < tick) Step();
        }

        void Step(std::span<const Event> events = {}) { Advance({m_frame.tick + 1, events}); }

        void Advance(const TickInputs& input)
        {
            using Detail::In;
            using Detail::Require;
            Require(input.tick && input.tick == m_frame.tick + 1, "Expected the next consecutive effect tick");
            Require(input.events.size() <= MaxEvents, "Input event limit exceeded");
            Require(In(input.fields.wind, -500, 500) && In(input.fields.ground, -10000, 10000) &&
                    In(input.fields.slopeX, -10, 10) && In(input.fields.slopeZ, -10, 10), "Invalid field snapshot");
            Require(input.fields.patches.size() <= 16, "Terrain patch budget exceeded");
            for (const auto& patch : input.fields.patches)
                Require(In(patch.minX, -10000, 10000) && In(patch.maxX, -10000, 10000) &&
                        In(patch.minZ, -10000, 10000) && In(patch.maxZ, -10000, 10000) &&
                        patch.minX < patch.maxX && patch.minZ < patch.maxZ &&
                        In(patch.ground, -10000, 10000) && In(patch.slopeX, -10, 10) &&
                        In(patch.slopeZ, -10, 10), "Invalid terrain patch");
            for (const auto& event : input.events)
            {
                Require(event.count <= 16384 && In(event.position, -10000, 10000), "Invalid event");
                Require(std::ranges::find(m_program.emitters, event.emitter, &Emitter::id) != m_program.emitters.end(),
                        "Event targets missing emitter", event.emitter);
            }
            m_events.assign(input.events.begin(), input.events.end());
            std::ranges::sort(m_events, {}, Detail::EventKey);
            for (std::size_t i = 1; i < m_events.size(); ++i)
                Require(Detail::EventKey(m_events[i - 1]) != Detail::EventKey(m_events[i]), "Duplicate event key");

            m_frame.tick = input.tick;
            m_external |= !m_events.empty() || !input.fields.Default();
            m_fieldRevision = input.fields.revision;
            m_children.clear();
            for (std::size_t i = 0; i < m_program.emitters.size(); ++i)
            {
                const auto& e = m_program.emitters[i];
                auto& state = m_frame.emitters[i];
                std::size_t kept{};
                for (auto& particle : state.particles)
                {
                    Vec3 impact{};
                    if (Detail::Integrate(particle, e.update, m_bindings[i], input.fields, impact) && e.onContact)
                    {
                        if (m_children.size() < MaxEvents)
                            m_children.push_back({e.onContact, impact, 0, e.id,
                                                  std::uint32_t(particle.id >> 32), std::uint32_t(particle.id)});
                        else ++m_frame.rejectedEvents;
                    }
                    if (++particle.age < particle.life) state.particles[kept++] = particle;
                    else ++state.retired;
                }
                state.particles.resize(kept);
                for (const auto& event : m_frame.pending) Deliver(e, state, event, 1);
                for (const auto& event : m_events) Deliver(e, state, event, 2);
                if (input.tick > e.startTick && input.tick <= e.endTick)
                {
                    state.credit += e.rate;
                    const auto burst = input.tick == e.startTick + 1 ? e.burst : 0;
                    Spawn(e, state, state.credit / Hz + burst, {}, 0, false);
                    state.credit %= Hz;
                }
            }
            m_frame.pending.swap(m_children);
        }

    private:
        Program m_program;
        Frame m_frame;
        std::vector<std::vector<Vec3>> m_bindings;
        std::vector<Event> m_events, m_children;
        std::uint64_t m_simulation{}, m_fieldRevision{};
        bool m_external{};

        void Deliver(const Emitter& e, EmitterState& state, const Event& event, std::uint32_t channel)
        {
            if (event.emitter != e.id) return;
            using Detail::Mix;
            const auto key = Mix(Mix(Mix(Mix(channel ^ m_frame.tick) + event.producer) + event.generation) + event.sequence);
            Spawn(e, state, event.count ? event.count : e.burst, event.position, key, true);
        }

        void Spawn(const Emitter& e, EmitterState& state, std::uint32_t count, Vec3 offset,
                   std::uint32_t key, bool triggered)
        {
            using Detail::Mix;
            const auto accepted = (std::min)(count, e.capacity - std::uint32_t(state.particles.size()));
            const auto first = state.requested;
            state.requested += count;
            state.rejected += count - accepted;
            const auto base = Mix(m_program.seed + Mix(e.id));
            for (std::uint32_t i = 0; i < accepted; ++i)
            {
                const auto id = first + i;
                const auto sample = triggered ? Mix(key + i) : Mix(std::uint32_t(id) + Mix(std::uint32_t(id >> 32)));
                const auto random = Mix(base ^ sample);
                const auto box = [&](Vec3 scale, std::uint32_t index) {
                    return Vec3{scale.x * Detail::Variation(random, index),
                                scale.y * Detail::Variation(random, index + 1),
                                scale.z * Detail::Variation(random, index + 2)};
                };
                const auto position = e.origin + offset + box(e.extent, 0);
                const auto velocity = e.velocity + box(e.spread, 3);
                const auto life = (std::max)(1u, (e.lifeTicks * (74 + Mix(random + 6) % 27) + 50) / 100);
                state.particles.push_back({id, position, position, velocity, 0, life, 0});
            }
        }
    };
}
