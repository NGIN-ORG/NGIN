#pragma once

#include <NGIN/Memory/SmartPointers.hpp>
#include <NGIN/Scene/Document.hpp>
#include <NGIN/Utilities/Expected.hpp>
#include <NGIN/Utilities/Optional.hpp>
#include <string_view>

namespace NGIN::World
{
    struct Instance
    {
        UInt64 id{};
        Assets::AssetId mesh{};
        Math::AffineMatrix3D previous{}, current{};
        Scene::Tint tint{};
        auto operator==(const Instance&) const -> bool = default;
    };

    struct Snapshot
    {
        UInt64 tick{};
        Containers::Vector<Instance> objects;
        auto operator==(const Snapshot& other) const -> bool;
    };

    // Single owner thread. Every world owns one ECS simulation and its clock.
    class World
    {
    public:
        static constexpr F64 FixedSeconds = 1.0 / 60.0;
        static constexpr UIntSize MaxCatchUpSteps = 8;

        explicit World(const Scene::Document& document);
        ~World();

        // Consume up to MaxCatchUpSteps and carry unused time. A paused world ignores elapsed time.
        auto Advance(F64 seconds) -> UIntSize;
        void SetPaused(bool paused) noexcept;
        void Step(); // Exactly one fixed update, even while paused.
        [[nodiscard]] auto Tick() const noexcept -> UInt64;
        [[nodiscard]] auto BacklogSeconds() const noexcept -> F64;

        // These edits use stable scene IDs and commit between simulation calls.
        [[nodiscard]] auto SetVelocity(UInt64 id, Math::Vector3D metresPerSecond) -> bool;
        // A copy in parent space, including nodes with no render instance.
        [[nodiscard]] auto LocalTransform(UInt64 id) const -> Utilities::Optional<Math::AffineMatrix3D>;
        [[nodiscard]] auto Reparent(UInt64 id, UInt64 parent) -> Utilities::Expected<void, std::string_view>;
        [[nodiscard]] auto DestroySubtree(UInt64 id) -> bool;

        // Sorted mesh instances with value-owned world transforms from the last two fixed ticks.
        [[nodiscard]] auto Extract() const -> Snapshot;

    private:
        struct Impl;
        Memory::Scoped<Impl> m_impl;
    };
}
