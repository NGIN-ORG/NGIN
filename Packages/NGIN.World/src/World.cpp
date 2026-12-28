#include <NGIN/World/World.hpp>

#include <NGIN/ECS/Simulation.hpp>

#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>

namespace NGIN::World
{
    namespace
    {
        constexpr UIntSize NoParent = std::numeric_limits<UIntSize>::max();

        struct Local
        {
            Math::AffineMatrix3D matrix;
            Math::Vector3D velocity{};
        };

        struct Poses
        {
            Math::AffineMatrix3D previous, current;
        };

        // The fixed set of authored IDs keeps stable slots, even if ECS rows move.
        struct Entry
        {
            UInt64 id;
            Assets::AssetId mesh;
            ECS::EntityId entity;
            Scene::Tint tint;
            UIntSize parent = NoParent;
        };

        auto Finite(const Math::AffineMatrix3D& matrix) -> bool
        {
            return std::all_of(matrix.Data(), matrix.Data() + 12, [](F64 value) { return std::isfinite(value); });
        }
    }

    struct World::Impl
    {
        // Let ECS retain the only accumulator. One substep per call gives the host an
        // exact single-step even when a previous frame left multiple ticks pending.
        ECS::Simulation simulation{{.FixedDeltaTime = FixedSeconds, .MaxFixedStepsPerFrame = 1}};
        Containers::Vector<Entry> entries;
        Containers::Vector<UIntSize> order;
        UInt64 tick{};
        bool paused{};

        explicit Impl(const Scene::Document& document)
        {
            if (const auto valid = Scene::Validate(document); !valid)
                throw std::invalid_argument(valid.error().CStr());

            simulation.SetPipeline({{ECS::FixedUpdate, ECS::ScheduleFrequency::FixedStep}});
            (void)simulation.Schedule(ECS::FixedUpdate).Each("Integrate velocity", [](Local& local) {
                local.matrix.SetTranslation(local.matrix.Translation() + local.velocity * FixedSeconds);
            });

            entries.Reserve(document.objects.Size());
            simulation.ReserveEntities(document.objects.Size());
            for (const auto& object : document.objects)
                entries.PushBack({object.id, object.mesh, simulation.Spawn(Local{object.local}, Poses{}), object.tint});
            std::ranges::sort(entries, {}, &Entry::id);
            for (const auto& object : document.objects)
                if (object.parent != 0) entries[Find(object.id)].parent = Find(object.parent);

            BuildOrder();
            Propagate(true);
        }

        [[nodiscard]] auto Find(UInt64 id) const -> UIntSize
        {
            const auto found = std::ranges::lower_bound(entries, id, {}, &Entry::id);
            if (found == entries.end() || found->id != id || !found->entity) return NoParent;
            return static_cast<UIntSize>(found - entries.begin());
        }

        // Walk each validated parent chain once. Avoid recursion on deeply nested scenes.
        void BuildOrder()
        {
            Containers::Vector<UInt8> visited;
            Containers::Vector<UIntSize> path;
            visited.Reserve(entries.Size());
            for (UIntSize i = 0; i < entries.Size(); ++i) visited.PushBack(0);
            order.Clear();
            order.Reserve(entries.Size());
            for (UIntSize i = 0; i < entries.Size(); ++i)
            {
                if (!entries[i].entity) continue;
                for (auto index = i; index != NoParent && !visited[index]; index = entries[index].parent)
                {
                    visited[index] = 1;
                    path.PushBack(index);
                }
                while (path.Size())
                {
                    order.PushBack(path[path.Size() - 1]);
                    path.PopBack();
                }
            }
        }

        void Propagate(bool initial)
        {
            auto& ecs = simulation.GetWorld();
            for (const auto index : order)
            {
                const auto& entry = entries[index];
                const auto& local = ecs.Get<Local>(entry.entity).matrix;
                auto& poses = ecs.GetMutable<Poses>(entry.entity);
                const auto next = entry.parent == NoParent
                    ? local : ecs.Get<Poses>(entries[entry.parent].entity).current * local;
                if (!Finite(next)) throw std::overflow_error("Non-finite world transform");
                poses.previous = initial ? next : poses.current;
                poses.current = next;
            }
        }

        void Update(F64 seconds)
        {
            if (simulation.Step({.DeltaTime = seconds}).FixedSteps != 0)
            {
                // The schedule has returned and all deferred commands have committed.
                Propagate(false);
                ++tick;
            }
        }
    };

    World::World(const Scene::Document& document)
        : m_impl(Memory::MakeScoped<Impl>(document))
    {
    }

    World::~World() = default;

    auto World::Advance(F64 seconds) -> UIntSize
    {
        if (!std::isfinite(seconds) || seconds < 0.0)
            throw std::invalid_argument("Elapsed time must be finite and non-negative");
        if (m_impl->paused) return 0;
        const auto start = Tick();
        m_impl->Update(seconds);
        while (Tick() - start < MaxCatchUpSteps && BacklogSeconds() >= FixedSeconds)
            m_impl->Update(0.0);
        return static_cast<UIntSize>(Tick() - start);
    }

    void World::SetPaused(bool paused) noexcept
    {
        m_impl->paused = paused;
    }

    void World::Step()
    {
        m_impl->Update(FixedSeconds);
    }

    auto World::Tick() const noexcept -> UInt64
    {
        return m_impl->tick;
    }

    auto World::BacklogSeconds() const noexcept -> F64
    {
        return m_impl->simulation.FixedAccumulator();
    }

    auto World::SetVelocity(UInt64 id, Math::Vector3D metresPerSecond) -> bool
    {
        const auto index = m_impl->Find(id);
        if (index == NoParent || !std::isfinite(metresPerSecond.X()) ||
            !std::isfinite(metresPerSecond.Y()) || !std::isfinite(metresPerSecond.Z()))
            return false;
        m_impl->simulation.GetWorld().GetMutable<Local>(m_impl->entries[index].entity).velocity = metresPerSecond;
        return true;
    }

    auto World::LocalTransform(UInt64 id) const -> Utilities::Optional<Math::AffineMatrix3D>
    {
        const auto index = m_impl->Find(id);
        if (index == NoParent) return {};
        return m_impl->simulation.GetWorld().Get<Local>(m_impl->entries[index].entity).matrix;
    }

    auto World::Reparent(UInt64 id, UInt64 parent) -> Utilities::Expected<void, std::string_view>
    {
        using Error = Utilities::Unexpected<std::string_view>;
        const auto index = m_impl->Find(id);
        const auto target = m_impl->Find(parent);
        if (index == NoParent) return Error("Unknown object");
        if (parent != 0 && target == NoParent) return Error("Unknown parent");
        auto& entries = m_impl->entries;
        auto& child = entries[index];
        if (target == child.parent) return {};
        for (auto ancestor = target; ancestor != NoParent; ancestor = entries[ancestor].parent)
            if (ancestor == index) return Error("Reparenting would create a cycle");

        auto& ecs = m_impl->simulation.GetWorld();
        auto local = ecs.Get<Poses>(child.entity).current;
        if (target != NoParent)
        {
            const auto inverse = Math::TryInverse(ecs.Get<Poses>(entries[target].entity).current);
            if (!inverse) return Error("Parent transform is singular");
            local = *inverse * local;
            if (!Finite(local)) return Error("Non-finite local transform");
        }
        ecs.GetMutable<Local>(child.entity).matrix = local;
        child.parent = target;
        m_impl->BuildOrder();
        return {};
    }

    auto World::DestroySubtree(UInt64 id) -> bool
    {
        const auto root = m_impl->Find(id);
        if (root == NoParent) return false;
        for (const auto index : m_impl->order)
        {
            auto& entry = m_impl->entries[index];
            if (index == root || (entry.parent != NoParent && !m_impl->entries[entry.parent].entity))
            {
                m_impl->simulation.Despawn(entry.entity);
                entry.entity = {};
            }
        }
        m_impl->BuildOrder();
        return true;
    }

    auto World::Extract() const -> Snapshot
    {
        Snapshot result{.tick = Tick()};
        result.objects.Reserve(m_impl->order.Size());
        const auto& ecs = m_impl->simulation.GetWorld();
        for (const auto& entry : m_impl->entries)
        {
            if (!entry.entity || !entry.mesh.value) continue;
            const auto& poses = ecs.Get<Poses>(entry.entity);
            result.objects.PushBack({entry.id, entry.mesh, poses.previous, poses.current, entry.tint});
        }
        return result;
    }

    auto Snapshot::operator==(const Snapshot& other) const -> bool
    {
        return tick == other.tick && std::ranges::equal(objects, other.objects);
    }
}
