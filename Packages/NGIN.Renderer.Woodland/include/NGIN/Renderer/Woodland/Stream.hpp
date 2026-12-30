#pragma once

#include "Probes.hpp"
#include <NGIN/Execution/ThreadPoolScheduler.hpp>
#include <array>
#include <atomic>
#include <exception>
#include <span>
#include <stdexcept>

namespace NGIN::Renderer::Woodland
{
    // Each grid is indexed in a separate range. One range per storage
    // buffer keeps each binding below the portable 128 MiB limit.
    class Stream
    {
      public:
        static constexpr unsigned FarSide = 13, NearSide = 7, HorizonSide = 25;
        static constexpr unsigned FarPages = FarSide * FarSide, NearPages = NearSide * NearSide;
        static constexpr unsigned HorizonPages = HorizonSide * HorizonSide, Pages = FarPages + NearPages + HorizonPages;
        // The wet, double-density birch stress scene peaks at 35,514 near
        // triangles. Leave room for placement and slope changes under edits.
        static constexpr unsigned FarCapacity = 3 * 10400, NearCapacity = 3 * 37500, HorizonCapacity = 3 * 920;
        static constexpr unsigned HorizonVertices = HorizonCapacity * HorizonPages, FarVertices = FarCapacity * FarPages;
        static constexpr unsigned NearVertices = NearCapacity * NearPages, Vertices = HorizonVertices + FarVertices + NearVertices;
        static_assert(std::max({HorizonVertices, FarVertices, NearVertices}) * sizeof(PackedVertex) < 128 * 1024 * 1024);
        static constexpr unsigned Workers = 6, InFlight = 24, UploadLimit = 12;
        static constexpr unsigned ByteLimit = 3 * NearCapacity * sizeof(PackedVertex);

        // The callback copies the page into staging. All offsets are absolute
        // vertex ordinals in the renderer's arena, including its static prefix.
        // A far geometry page and its optional lighting page publish together.
        using Upload = void (*)(void*, unsigned, std::span<const PackedVertex>, const ProbePage*);
        explicit Stream(unsigned offset, CellGenerator generate, const NGIN::Scene::Landscape& landscape = {}, bool probes = false,
                        unsigned workers = Workers)
            : m_offset(offset), m_generate(generate), m_landscape(landscape), m_probes(probes), m_workers(workers, InFlight)
        {
            if (!generate) throw std::invalid_argument("Woodland streaming requires a cell generator");
            m_stats.arenaBytes = Vertices * (sizeof(PackedVertex) + sizeof(unsigned));
            m_stats.workers = workers;
        }
        auto Update(Vec3 eye, Upload upload, void* context) -> bool;
        auto Cut(Vec3 eye) const -> bool;
        auto Batches() const -> std::span<const Group> { return m_batches; }
        auto Stats() const -> const Residency& { return m_stats; }
        auto Starting() const -> bool { return m_startup; }
        auto Generator() const -> CellGenerator { return m_generate; }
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
            ProbePage probes;
            unsigned page{}, requested{};
            bool busy{};
            std::exception_ptr failure;
            std::atomic<bool> ready{};
            void Build(const NGIN::Scene::Landscape& landscape, bool bake, CellGenerator generate);
        };

        unsigned m_offset, m_tick{};
        CellGenerator m_generate;
        NGIN::Scene::Landscape m_landscape;
        bool m_probes{};
        bool m_startup{true};
        Cell m_focus{}, m_detail{};
        Residency m_stats{};
        std::array<Resident, Pages> m_resident{};
        std::array<Group, Pages> m_batches{};
        std::array<Job, InFlight> m_jobs;
        // Destroy first so workers have joined before releasing their output.
        NGIN::Execution::ThreadPoolScheduler m_workers;
    };
}
