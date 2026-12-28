#pragma once

#include "Mesh.hpp"
#include <NGIN/Execution/ThreadPoolScheduler.hpp>
#include <array>
#include <atomic>
#include <exception>
#include <span>

namespace Forest
{
    // One immutable low detail page per cell. A second, smaller ring adds
    // undergrowth and branches without evicting the fallback during generation.
    class Stream
    {
      public:
        static constexpr unsigned FarSide = 11, NearSide = 5, FarPages = FarSide * FarSide;
        static constexpr unsigned NearPages = NearSide * NearSide, Pages = FarPages + NearPages;
        static constexpr unsigned FarCapacity = 3 * 6800, NearCapacity = 3 * 24600;
        static constexpr unsigned Vertices = FarCapacity * FarPages + NearCapacity * NearPages;
        static constexpr unsigned InFlight = 6, UploadLimit = 4;
        static constexpr unsigned ByteLimit = 2 * NearCapacity * sizeof(PackedVertex);

        // The callback copies the page into staging. All offsets are absolute
        // vertex ordinals in the renderer's arena, including its static prefix.
        using Upload = void (*)(void*, unsigned, std::span<const PackedVertex>);
        explicit Stream(unsigned offset, const NGIN::Scene::Landscape& landscape = {})
            : m_offset(offset), m_landscape(landscape)
        {
            m_stats.arenaBytes = Vertices * (sizeof(PackedVertex) + sizeof(unsigned));
        }
        auto Update(Vec3 eye, Upload upload, void* context) -> bool;
        auto Cut(Vec3 eye) const -> bool;
        auto Batches() const -> std::span<const Group> { return m_batches; }
        auto Stats() const -> const Residency& { return m_stats; }
        auto Landscape() const -> const NGIN::Scene::Landscape& { return m_landscape; }

      private:
        struct Resident
        {
            Cell cell{Cell::Radius, Cell::Radius};
            Group group;
            Population population;
        };
        struct Job
        {
            Resident result{};
            NGIN::Containers::Vector<PackedVertex> vertices;
            unsigned page{};
            bool busy{};
            std::exception_ptr failure;
            std::atomic<bool> ready{};
            void Build(const NGIN::Scene::Landscape& landscape);
        };

        unsigned m_offset;
        NGIN::Scene::Landscape m_landscape;
        bool m_startup{true};
        Cell m_focus{}, m_detail{};
        Residency m_stats{};
        std::array<Resident, Pages> m_resident{};
        std::array<Group, Pages> m_batches{};
        std::array<Job, InFlight> m_jobs;
        // Destroy first so workers have joined before releasing their output.
        NGIN::Execution::ThreadPoolScheduler m_workers{2, InFlight};
    };
}
