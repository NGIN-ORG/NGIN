#include "Stream.hpp"
#include "Butterfly.hpp"
#include <stdexcept>

namespace NGIN::Renderer::Woodland
{
    namespace
    {
        auto Page(Cell cell, bool detailed) -> unsigned
        {
            const int side = detailed ? Stream::NearSide : Stream::FarSide;
            const auto mod = [side](int i) { return (i % side + side) % side; };
            return (detailed ? Stream::FarPages : 0) + mod(cell.z) * side + mod(cell.x);
        }

        auto HorizonPage(Cell cell) -> unsigned
        {
            constexpr int side = Stream::HorizonSide;
            const auto mod = [](int v) { return (v % side + side) % side; };
            return Stream::FarPages + Stream::NearPages + mod(cell.z) * side + mod(cell.x);
        }

        auto Offset(unsigned page) -> unsigned
        {
            if (page < Stream::FarPages) return Stream::HorizonVertices + page * Stream::FarCapacity;
            page -= Stream::FarPages;
            if (page < Stream::NearPages)
                return Stream::HorizonVertices + Stream::FarVertices + page * Stream::NearCapacity;
            return (page - Stream::NearPages) * Stream::HorizonCapacity;
        }

        auto Range(Cell a, Cell b) -> int
        {
            return std::max(std::abs(a.x - b.x), std::abs(a.z - b.z));
        }

        auto At(Vec3 eye) -> Cell
        {
            return {int(std::floor(eye.x / Cell::Side)), int(std::floor(eye.z / Cell::Side))};
        }

        auto Focus(Vec3 eye) -> Cell
        {
            // The complete route already has permanent high-detail geometry.
            // Keep its surrounding ring stable, including on a trail restart.
            if (std::abs(eye.x) < 12 && eye.z > -25 && eye.z < 12) return {0, -1};
            return At(eye);
        }
    }

    void Stream::Job::Build(const NGIN::Scene::Landscape& landscape, bool bake, CellGenerator generate)
    {
        const bool horizon = page >= FarPages + NearPages;
        const bool detailed = !horizon && page >= FarPages;
        const auto capacity = horizon ? HorizonCapacity : detailed ? NearCapacity : FarCapacity;
        vertices.Clear();
        vertices.Reserve(capacity);
        struct Writer
        {
            NGIN::Containers::Vector<PackedVertex>& vertices;
            bool detail;
            unsigned capacity;
            Vec3 low{1024, 1024, 1024}, high{-1024, -1024, -1024};
        } writer{vertices, detailed, capacity};
        const auto emit = [](void* data, Vec3 a, Vec3 b, Vec3 c, Vec3 rgb, unsigned material, Vec3 growth) {
            auto& out = *static_cast<Writer*>(data);
            if (bool(material & Detail) != out.detail) return;
            if (out.vertices.Size() + 3 > out.capacity)
                throw std::runtime_error("Forest cell exceeds its geometry page");
            const auto normal = Unit(Cross(b - a, c - a));
            const auto tint = Pack(rgb);
            if ((material & SurfaceMask) == Butterfly::Body)
            {
                // Flight can cross a cell edge. Expand only around the body,
                // keeping the bounds tight for pages without a nearby insect.
                const auto lo = a - Butterfly::Reach, hi = a + Butterfly::Reach;
                out.low = {std::min(out.low.x, lo.x), std::min(out.low.y, lo.y), std::min(out.low.z, lo.z)};
                out.high = {std::max(out.high.x, hi.x), std::max(out.high.y, hi.y), std::max(out.high.z, hi.z)};
            }
            auto weights = Pack(growth);
            for (const Vec3 p : {a, b, c})
            {
                out.low = {std::min(out.low.x, p.x), std::min(out.low.y, p.y), std::min(out.low.z, p.z)};
                out.high = {std::max(out.high.x, p.x), std::max(out.high.y, p.y), std::max(out.high.z, p.z)};
                out.vertices.PushBack(PackedVertex({p, material, normal, tint | (weights << 24)}));
                weights >>= 8;
            }
        };
        result.population = generate(result.cell, detailed, emit, &writer, landscape, true, horizon);
        if (!vertices.Size())
        {
            result.group = {};
            return;
        }
        if (bake && page < FarPages) probes.Bake(result.cell, std::span(vertices));
        result.group = {(writer.low + writer.high) * .5f, Offset(page),
                        (writer.high - writer.low) * .5f + MotionMargin, unsigned(vertices.Size())};
    }

    auto Stream::Cut(Vec3 eye) const -> bool
    {
        return !m_startup && Range(m_focus, Focus(eye)) > 1;
    }

    auto Stream::Update(Vec3 eye, Upload upload, void* context) -> bool
    {
        const auto focus = Focus(eye), detail = At(eye);
        ++m_tick;
        constexpr int outer = FarSide / 2, inner = NearSide / 2, distant = HorizonSide / 2;
        bool dirty = m_startup || focus != m_focus;
        const bool moved = m_detail != detail;
        m_focus = focus;
        m_detail = detail;
        m_stats.uploaded = 0;
        if (!dirty && !moved && !m_stats.pending) return false;
        const auto hasProbes = [&](const Job& job) { return m_probes && job.page < FarPages && job.result.group.count; };
        const auto bytes = [&](const Job& job) {
            return unsigned(job.vertices.Size() * sizeof(PackedVertex) + (hasProbes(job) ? sizeof(ProbePage) : 0));
        };
        const auto publish = [&](Job& job) {
            auto& result = job.result;
            result.group.first += m_offset;
            if (result.group.count) upload(context, result.group.first, std::span(job.vertices),
                                           hasProbes(job) ? &job.probes : nullptr);
            m_resident[job.page] = result;
            if (!m_startup) m_stats.maxRequestFrames = std::max(m_stats.maxRequestFrames, m_tick - job.requested);
            m_stats.uploaded += bytes(job);
            dirty = true;
        };

        unsigned budget = UploadLimit;
        for (auto& job : m_jobs)
        {
            if (!budget || !job.busy || !job.ready.load(std::memory_order_acquire)) continue;
            if (job.failure) std::rethrow_exception(job.failure);
            // Pages depend only on (cell, detail). A rapid reversal can reuse
            // an in-flight result only when that exact pair is still wanted.
            if (job.page < FarPages ? Range(job.result.cell, focus) <= outer :
                job.page < FarPages + NearPages ? Range(job.result.cell, detail) <= inner : Range(job.result.cell, focus) <= distant)
            {
                if (m_stats.uploaded + bytes(job) > ByteLimit) continue;
                publish(job);
                --budget;
            }
            else ++m_stats.stale;
            job.ready.store(false, std::memory_order_relaxed);
            job.busy = false;
            --m_stats.pending;
        }
        const auto request = [&](Cell cell, unsigned page) {
            if (m_resident[page].cell == cell || m_stats.pending == InFlight) return;
            Job* available = nullptr;
            for (auto& job : m_jobs)
            {
                if (job.busy && job.page == page && job.result.cell == cell) return;
                if (!job.busy) available = &job;
            }
            auto& job = *available;
            job.page = page;
            job.result.cell = cell;
            if (m_startup)
            {
                job.Build(m_landscape, m_probes, m_generate);
                publish(job);
                return;
            }
            job.busy = true;
            job.requested = m_tick;
            ++m_stats.pending;
            m_stats.peakPending = std::max(m_stats.peakPending, m_stats.pending);
            if (!m_workers.Execute(NGIN::Execution::WorkItem([this, &job]() noexcept {
                try { job.Build(m_landscape, m_probes, m_generate); }
                catch (...) { job.failure = std::current_exception(); }
                job.ready.store(true, std::memory_order_release);
            }))) throw std::runtime_error("Unable to schedule a forest cell");
        };

        // Fill the guard bands before requesting optional refinement.
        // A diagonal crossing can need two horizon strips and two forest
        // strips at once. Large understory jobs must not starve either.
        for (int r = 0; r <= distant; ++r)
            for (int z = -r; z <= r; ++z)
                for (int x = -r; x <= r; ++x)
                {
                    if (std::max(std::abs(x), std::abs(z)) != r) continue;
                    const Cell cell{focus.x + x, focus.z + z};
                    if (r <= outer && cell.Wild()) request(cell, Page(cell, false));
                    if (cell.Wild()) request(cell, HorizonPage(cell));
                }
        for (int r = 0; r <= inner; ++r)
            for (int z = -r; z <= r; ++z)
                for (int x = -r; x <= r; ++x)
                {
                    if (std::max(std::abs(x), std::abs(z)) != r) continue;
                    const Cell close{detail.x + x, detail.z + z};
                    if (close.Within()) request(close, Page(close, true));
                }
        if (!dirty && !moved) return false;
        m_batches.fill({});
        m_stats.active = m_stats.refined = m_stats.trees = m_stats.clumps = m_stats.triangles = 0;
        for (int z = -distant; z <= distant; ++z)
            for (int x = -distant; x <= distant; ++x)
            {
                const Cell cell{focus.x + x, focus.z + z};
                if (!cell.Within()) continue;
                const auto ring = Range(cell, focus);
                const auto proxy = HorizonPage(cell);
                const auto& horizon = m_resident[proxy];
                if (cell.Wild() && ring >= 2 && horizon.cell == cell)
                {
                    m_batches[proxy] = horizon.group;
                    m_stats.triangles += horizon.group.count / 3;
                }
                else if (cell.Wild() && ring > outer && ring < distant) ++m_stats.missed;
                if (ring > outer) continue;
                const auto coarse = Page(cell, false), fine = Page(cell, true);
                const bool refined = Range(cell, detail) <= inner && m_resident[fine].cell == cell;
                m_stats.refined += refined;
                if (refined)
                {
                    const auto& layer = m_resident[fine];
                    m_batches[fine] = layer.group;
                    m_stats.clumps += layer.population.clumps;
                    m_stats.triangles += layer.group.count / 3;
                }
                if (!cell.Wild()) continue;
                const auto& page = m_resident[coarse];
                if (page.cell != cell)
                {
                    if (Range(cell, focus) < outer) ++m_stats.missed;
                    continue;
                }
                m_batches[coarse] = page.group;
                ++m_stats.active;
                m_stats.trees += page.population.trees;
                m_stats.triangles += page.group.count / 3;
            }
        m_stats.peakActive = std::max(m_stats.peakActive, m_stats.active);
        m_stats.totalBytes += m_stats.uploaded;
        if (!m_startup) m_stats.peakUpload = std::max(m_stats.peakUpload, m_stats.uploaded);
        m_startup = false;
        return dirty;
    }
}
