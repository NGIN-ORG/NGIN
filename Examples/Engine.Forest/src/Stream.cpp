#include "Stream.hpp"
#include <stdexcept>

namespace Forest
{
    namespace
    {
        auto Page(Cell cell, bool detailed) -> unsigned
        {
            const int side = detailed ? Stream::NearSide : Stream::FarSide;
            const auto mod = [side](int i) { return (i % side + side) % side; };
            return (detailed ? Stream::FarPages : 0) + mod(cell.z) * side + mod(cell.x);
        }

        auto Offset(unsigned page) -> unsigned
        {
            if (page < Stream::FarPages) return page * Stream::FarCapacity;
            return Stream::FarPages * Stream::FarCapacity + (page - Stream::FarPages) * Stream::NearCapacity;
        }

        auto Range(Cell a, Cell b) -> int
        {
            return std::max(std::abs(a.x - b.x), std::abs(a.z - b.z));
        }

        auto Focus(Vec3 eye) -> Cell
        {
            // The complete route already has permanent high-detail geometry.
            // Keep its surrounding ring stable, including on a trail restart.
            if (std::abs(eye.x) < 12 && eye.z > -25 && eye.z < 12) return {0, -1};
            return {int(std::floor(eye.x / Cell::Side)), int(std::floor(eye.z / Cell::Side))};
        }
    }

    void Stream::Job::Build(const NGIN::Scene::Landscape& landscape)
    {
        const bool detailed = page >= FarPages;
        vertices.Clear();
        vertices.Reserve(detailed ? NearCapacity : FarCapacity);
        struct Writer
        {
            NGIN::Containers::Vector<Vertex>& vertices;
            unsigned capacity;
            Vec3 low{1024, 1024, 1024}, high{-1024, -1024, -1024};
        } writer{vertices, detailed ? NearCapacity : FarCapacity};
        const auto emit = [](void* data, Vec3 a, Vec3 b, Vec3 c, Vec3 rgb, unsigned material, Vec3 growth) {
            auto& out = *static_cast<Writer*>(data);
            if (out.vertices.Size() + 3 > out.capacity)
                throw std::runtime_error("Forest cell exceeds its geometry page");
            const auto normal = Unit(Cross(b - a, c - a));
            const auto tint = Pack(rgb);
            auto weights = Pack(growth);
            for (const Vec3 p : {a, b, c})
            {
                out.low = {std::min(out.low.x, p.x), std::min(out.low.y, p.y), std::min(out.low.z, p.z)};
                out.high = {std::max(out.high.x, p.x), std::max(out.high.y, p.y), std::max(out.high.z, p.z)};
                out.vertices.PushBack({p, material, normal, tint | (weights << 24)});
                weights >>= 8;
            }
        };
        result.population = Grow(result.cell, detailed, emit, &writer, landscape);
        result.group = {(writer.low + writer.high) * .5f, Offset(page),
                        (writer.high - writer.low) * .5f + MotionMargin, unsigned(vertices.Size())};
    }

    auto Stream::Cut(Vec3 eye) const -> bool
    {
        return !m_startup && Range(m_focus, Focus(eye)) > 1;
    }

    auto Stream::Update(Vec3 eye, Upload upload, void* context) -> bool
    {
        const auto focus = Focus(eye);
        constexpr int outer = FarSide / 2, inner = NearSide / 2;
        bool dirty = m_startup || focus != m_focus;
        m_focus = focus;
        m_stats.uploaded = 0;
        if (!dirty && !m_stats.pending) return false;
        const auto publish = [&](Job& job) {
            auto& result = job.result;
            result.group.first += m_offset;
            upload(context, result.group.first, {job.vertices.data(), job.vertices.Size()});
            m_resident[job.page] = result;
            m_stats.uploaded += unsigned(job.vertices.Size() * sizeof(Vertex));
            dirty = true;
        };

        unsigned budget = UploadLimit;
        for (auto& job : m_jobs)
        {
            if (!budget || !job.busy || !job.ready.load(std::memory_order_acquire)) continue;
            if (job.failure) std::rethrow_exception(job.failure);
            // Pages depend only on (cell, detail). A rapid reversal can reuse
            // an in-flight result only when that exact pair is still wanted.
            if (Range(job.result.cell, focus) <= (job.page < FarPages ? outer : inner))
            {
                if (m_stats.uploaded + job.vertices.Size() * sizeof(Vertex) > ByteLimit) continue;
                publish(job);
                --budget;
            }
            else ++m_stats.stale;
            job.ready.store(false, std::memory_order_relaxed);
            job.busy = false;
            --m_stats.pending;
        }
        const auto request = [&](Cell cell, bool detailed) {
            const auto page = Page(cell, detailed);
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
                job.Build(m_landscape);
                publish(job);
                return;
            }
            job.busy = true;
            ++m_stats.pending;
            if (!m_workers.Execute(NGIN::Execution::WorkItem([this, &job]() noexcept {
                try { job.Build(m_landscape); }
                catch (...) { job.failure = std::current_exception(); }
                job.ready.store(true, std::memory_order_release);
            }))) throw std::runtime_error("Unable to schedule a forest cell");
        };

        // Visit nearer rings first. The last ring is a one-cell guard band.
        for (int r = 0; r <= outer; ++r)
            for (int z = -r; z <= r; ++z)
                for (int x = -r; x <= r; ++x)
                {
                    if (std::max(std::abs(x), std::abs(z)) != r) continue;
                    const Cell cell{focus.x + x, focus.z + z};
                    if (!cell.Wild()) continue;
                    request(cell, false);
                    if (r <= inner) request(cell, true);
                }
        if (!dirty) return false;
        m_batches.fill({});
        m_stats.active = m_stats.refined = m_stats.trees = m_stats.clumps = m_stats.triangles = 0;
        for (int z = -outer; z <= outer; ++z)
            for (int x = -outer; x <= outer; ++x)
            {
                const Cell cell{focus.x + x, focus.z + z};
                if (!cell.Wild()) continue;
                const auto coarse = Page(cell, false), fine = Page(cell, true);
                const bool refined = Range(cell, focus) <= inner && m_resident[fine].cell == cell;
                const auto& page = m_resident[refined ? fine : coarse];
                if (page.cell != cell)
                {
                    if (Range(cell, focus) < outer) ++m_stats.missed;
                    continue;
                }
                m_batches[coarse] = page.group;
                ++m_stats.active;
                m_stats.refined += refined;
                m_stats.trees += page.population.trees;
                m_stats.clumps += page.population.clumps;
                m_stats.triangles += page.group.count / 3;
            }
        m_stats.peakActive = std::max(m_stats.peakActive, m_stats.active);
        m_stats.totalBytes += m_stats.uploaded;
        if (!m_startup) m_stats.peakUpload = std::max(m_stats.peakUpload, m_stats.uploaded);
        m_startup = false;
        return true;
    }
}
