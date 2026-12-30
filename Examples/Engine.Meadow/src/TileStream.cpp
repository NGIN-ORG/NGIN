#include "TileStream.hpp"
#include "Basin.hpp"
#include "BakedWorld.hpp"
#include "WorldInputs.hpp"
#include "WorldPage.hpp"

#include <NGIN/Execution/ThreadPoolScheduler.hpp>
#include <NGIN/Math/Vector.hpp>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <exception>
#include <limits>
#include <mutex>
#include <ranges>
#include <stdexcept>
#include <utility>

namespace Meadow
{
    namespace
    {
        constexpr unsigned PerRoot = 1365; // sum of 4^level, 0..5
        constexpr unsigned Jobs = 12;
        constexpr std::uint64_t MiB = 1024 * 1024;
        constexpr auto UploadLimit = 12 * MiB;
        constexpr unsigned RootLevel = 5;
        using Recipe = NGIN::Scene::Landscape;

        auto Child(unsigned id) -> unsigned
        {
            const unsigned local = (id - 1) % PerRoot;
            return id + 3 * local + 1;
        }

        auto Generate(Tile tile, unsigned id, StreamSettings settings, const Recipe* recipe) -> TilePayload
        {
            Geometry geometry;
            TilePayload data;
            data.area = tile;
            if (settings.grass > 0 && tile.level <= 3)
                data.grass = std::make_unique<GrassGrid>();
            const bool playable = id <= PerRoot * (settings.size == LandscapeSize::Sector ? 1u : 15u);
            if (settings.baked)
            {
                const auto page = settings.baked->Read(int(tile.x), int(tile.z), tile.level);
                BuildWorldGround(tile, geometry, data.grass.get(), page.ground);
                if (playable)
                    data.stems = BuildWorldCanopy(tile, geometry, settings.crowns, &data.canopy, page.trees);
            }
            else
            {
                const auto local = recipe ? PageInputs(tile, *recipe) : Recipe{};
                const auto* edits = local.world.id || local.strokes.Size() || local.trees.Size() ? &local : nullptr;
                BuildBasin(tile, geometry, data.grass.get(), settings.chapel, edits);
                if (playable)
                    data.stems = BuildCanopy(tile, geometry, settings.crowns, settings.size == LandscapeSize::Stress,
                                             &data.canopy, settings.chapel, edits);
            }
            std::size_t nv = 0, ni = 0;
            for (const auto& model : geometry.models)
            {
                nv += model.vertices.size();
                ni += model.indices.size();
            }
            if (!nv || !ni || nv * sizeof(TileVertex) + ni * 4 > 32 * MiB)
                throw std::runtime_error("Invalid landscape page size");
            data.vertices.reserve(nv);
            data.indices.reserve(ni);
            std::array<float, 3> lo, hi;
            lo.fill(std::numeric_limits<float>::max());
            hi.fill(std::numeric_limits<float>::lowest());
            for (const auto& model : geometry.models)
            {
                if (model.id > 255 || model.indices.size() % 3)
                    throw std::runtime_error("Invalid landscape material or triangle list");
                const unsigned base = unsigned(data.vertices.size());
                data.water |= model.id == 117 && !model.indices.empty();
                for (auto v : model.vertices)
                {
                    std::array<float, 3> p{v.x, v.y, v.z};
                    for (int i = 0; i < 3; ++i)
                    {
                        if (!std::isfinite(p[i]))
                            throw std::runtime_error("Non-finite terrain vertex");
                        lo[i] = std::min(lo[i], p[i]);
                        hi[i] = std::max(hi[i], p[i]);
                    }
                    data.vertices.push_back({v, model.id | (id << 8)});
                }
                for (auto index : model.indices)
                {
                    if (index >= model.vertices.size())
                        throw std::runtime_error("Invalid terrain index");
                    data.indices.push_back(base + index);
                }
            }
            for (int i = 0; i < 3; ++i)
            {
                data.center[i] = .5f * (lo[i] + hi[i]);
                data.half[i] = .5f * (hi[i] - lo[i]) + 2;
            }
            if (settings.mesh)
                data.mesh = BuildTileMesh(data.vertices, data.indices);
            if (data.Bytes() > 32 * MiB)
                throw std::runtime_error("Landscape page exceeds upload capacity");
            return data;
        }

        struct Page
        {
            Tile tile{};
            std::unique_ptr<TileStorage> storage;
            std::uint64_t revision{};
            std::uint64_t bytes{};
            unsigned request{}, lastUse{}, deniedUntil{}, stems{};
            float error{}, mix{}, target{};
            bool pending{}, pinned{};
        };

        struct Job
        {
            std::atomic<bool> ready{};
            unsigned id{};
            std::uint64_t revision{};
            TilePayload result{};
            std::exception_ptr failure;
        };

        struct Request
        {
            unsigned id;
            float priority;
        };
    } // namespace

    auto TilePayload::Bytes() const -> std::uint64_t
    {
        return vertices.size() * sizeof(TileVertex) + (indices.size() + mesh.words.size()) * sizeof(unsigned) +
               (grass ? sizeof(GrassGrid) : 0);
    }

    struct TileStream::Impl
    {
        StreamSettings settings;
        std::shared_ptr<const Recipe> recipe;
        unsigned roots{}, tick{};
        StreamStats stats;
        std::vector<Page> pages;
        std::vector<Request> requests;
        std::vector<unsigned> resident;
        std::vector<unsigned> horizon;
        std::vector<TileView> draws;
        std::array<Job, Jobs> jobs{};
        std::mutex wakeMutex;
        std::condition_variable wake;
        // Destroy workers first. A completed job publishes its private result
        // with release/acquire. Worker threads never access the resident map.
        NGIN::Execution::ThreadPoolScheduler workers{4, Jobs};

        explicit Impl(StreamSettings config) : settings(config)
        {
            const bool large = settings.size != LandscapeSize::Sector;
            if (settings.baked && (settings.baked->Revision().reach != large || settings.chapel ||
                                   settings.size == LandscapeSize::Stress))
                throw std::runtime_error("Baked world extent does not match the landscape stream");
            const int nx = large ? 3 : 1, nz = large ? 5 : 1;
            roots = unsigned(nx * nz);
            pages.resize(roots * PerRoot + 1);
            for (int z = 0; z < nz; ++z)
                for (int x = 0; x < nx; ++x)
                {
                    auto& root = pages[1 + (z * nx + x) * PerRoot];
                    root.tile = {(x - nx * .5f) * 1024, (z - nz * .5f) * 1024, 1024, RootLevel};
                    root.pinned = true;
                }
            // One coarse mountain ring beyond the navigable rectangle.
            // This contributes no stems or playable area.
            for (int z = -1; z <= nz; ++z)
                for (int x = -1; x <= nx; ++x)
                    if (x < 0 || z < 0 || x == nx || z == nz)
                    {
                        horizon.push_back(unsigned(pages.size()));
                        auto& page = pages.emplace_back();
                        page.tile = {(x - nx * .5f) * 1024, (z - nz * .5f) * 1024, 1024, RootLevel};
                        page.pinned = true;
                    }
        }

        auto SetLandscape(const Recipe& edits) -> bool
        {
            const Recipe empty;
            const auto& previous = recipe ? *recipe : empty;
            if (SameInputs(previous, edits))
                return false;
            if (!edits.Valid())
                throw std::runtime_error("Invalid landscape edits");
            if (settings.baked && (recipe || settings.baked->Revision().world != edits.world.id))
                throw std::runtime_error("Baked world is immutable. Cook the changed recipe and reopen the stream.");
            if (settings.size == LandscapeSize::Stress)
                throw std::runtime_error(
                    "The synthetic stress population is fixed. Use --world reach for landscape edits.");

            auto next = std::make_shared<Recipe>();
            next->strokes = edits.strokes;
            next->trees = edits.trees;
            next->world = edits.world;
            ++stats.revision;
            draws.clear();
            for (auto& p : pages)
            {
                if (!p.storage && !p.pending && !p.deniedUntil)
                    continue;
                if (SameInputs(PageInputs(p.tile, previous), PageInputs(p.tile, *next)))
                    continue;
                p.revision = stats.revision;
                p.deniedUntil = 0;
                if (p.storage)
                {
                    if (p.pinned)
                        stats.logical -= p.stems;
                    stats.resident -= p.bytes;
                    p.storage.reset();
                    p.mix = 0;
                }
            }
            std::erase_if(resident, [&](unsigned id) { return !pages[id].storage; });
            stats.pages = unsigned(resident.size());
            recipe = std::move(next);
            return true;
        }

        // Screen error is estimated from the cell spacing projected at
        // the nearest boundary, so very large cells can never hide the eye.
        // Look up the ground once per view, not once per candidate cell.
        void Plan(unsigned id, std::span<const StreamEye> views, float priority)
        {
            auto& p = pages[id];
            p.request = tick;
            p.target = 0;
            if (!p.storage && !p.pending && tick >= p.deniedUntil)
                requests.push_back({id, priority});
            // An eye on a boundary can require four whole sibling families.
            // Keep the pinned roots and those families before buying finer
            // geometry. A reduced cache has a coarser but stable ceiling.
            const float reserve = roots == 1 ? 4.f : 32.f;
            const float usable = (settings.budgetMiB - reserve) / views.size();
            const unsigned finest = usable < 40 ? 3 : usable < 54 ? 2 : usable < 190 ? 1 : 0;
            if (p.tile.level <= finest || id > roots * PerRoot)
                return;
            const auto t = p.tile;
            p.error = 0;
            for (auto& view : views)
            {
                const float dx = std::max(0.f, std::abs(view.eye[0] - t.x - t.size * .5f) - t.size * .5f);
                const float dz = std::max(0.f, std::abs(view.eye[2] - t.z - t.size * .5f) - t.size * .5f);
                const float dy = std::max(0.f, view.eye[1] - t.size * .42f);
                const float d = std::sqrt(dx * dx + dz * dz + dy * dy);
                const auto focal = std::clamp(view.pixelsPerRadian, 820.f, 1440.f);
                const float cap = 1000.f * std::sqrt(usable / 736.f);
                p.error = std::max(p.error, std::min(settings.detail * focal, cap) * (t.size / 32) / std::max(1.f, d));
            }
            // Prefetch a guard band. Keep split families resident farther
            // on retreat and make the visual weight independent of approach.
            if (p.error < (p.mix > 0 ? 16.f : 19.f))
                return;
            const float a = std::clamp((p.error - 23) / 12.f, 0.f, 1.f);
            p.target = a * a * (3 - 2 * a);
            const auto first = Child(id);
            const float size = t.size * .5f;
            for (unsigned k = 0; k < 4; ++k)
            {
                auto& child = pages[first + k];
                child.tile = {t.x + size * (k % 2), t.z + size * (k / 2), size, t.level - 1};
                // Request complete families, prioritising the visible ancestors.
                Plan(first + k, views, std::min(priority * .85f, p.error));
            }
        }

        auto Room(std::uint64_t bytes) -> bool
        {
            while (stats.resident + bytes > std::uint64_t(settings.budgetMiB) * MiB)
            {
                auto victim = resident.end();
                for (auto it = resident.begin(); it != resident.end(); ++it)
                {
                    const auto& p = pages[*it];
                    if (p.pinned || p.lastUse + 1 >= tick || p.request == tick)
                        continue;
                    if (victim == resident.end() || p.lastUse < pages[*victim].lastUse)
                        victim = it;
                }
                if (victim == resident.end())
                    return false;
                auto& p = pages[*victim];
                stats.resident -= p.bytes;
                p.storage.reset();
                p.mix = 0;
                *victim = resident.back();
                resident.pop_back();
                ++stats.evictions;
            }
            return true;
        }

        auto Work(const Install& install) -> bool
        {
            std::uint64_t sent = 0;
            unsigned uploads = 0;
            bool retry = false;
            for (auto& job : jobs)
            {
                if (!job.id || !job.ready.load(std::memory_order_acquire))
                    continue;
                auto& p = pages[job.id];
                const auto bytes = job.result.Bytes();
                if (job.revision != p.revision)
                {
                    // This request was pending during Plan. Queue the new
                    // version on the next step before reporting settlement.
                    retry |= p.request == tick;
                    ++stats.stale;
                }
                else if (job.failure)
                    std::rethrow_exception(job.failure);
                else if (p.request != tick)
                    ++stats.stale;
                else if (uploads && (sent + bytes > UploadLimit || uploads >= 6))
                    continue;
                else if (Room(bytes))
                {
                    p.storage = install(job.result);
                    if (!p.storage)
                        throw std::runtime_error("Could not install landscape page");
                    p.stems = job.result.stems;
                    if (p.pinned)
                        stats.logical += p.stems;
                    p.bytes = bytes;
                    stats.resident += bytes;
                    stats.peak = std::max(stats.peak, stats.resident);
                    sent += bytes;
                    ++uploads;
                    ++stats.loads;
                    resident.push_back(job.id);
                }
                else
                {
                    if (p.pinned)
                        throw std::runtime_error("Insufficient budget for landscape root coverage");
                    p.deniedUntil = tick + 90;
                    ++stats.denied;
                }
                job.result = {};
                job.failure = {};
                job.ready.store(false, std::memory_order_relaxed);
                job.id = 0;
                p.pending = false;
                --stats.pending;
            }
            stats.uploaded += sent;
            stats.peakUpload = std::max(stats.peakUpload, sent);

            std::ranges::sort(requests, [](Request a, Request b) {
                return a.priority != b.priority ? a.priority > b.priority : a.id < b.id;
            });
            unsigned next = 0;
            for (auto& job : jobs)
            {
                if (next >= requests.size())
                    break;
                if (job.id)
                    continue;
                job.id = requests[next++].id;
                auto& p = pages[job.id];
                p.pending = true;
                job.revision = p.revision;
                ++stats.pending;
                stats.peakPending = std::max(stats.peakPending, stats.pending);
                if (!workers.Execute(NGIN::Execution::WorkItem([this, &job, tile = p.tile, config = settings,
                                                               snapshot = recipe]() noexcept {
                        try
                        {
                            job.result = Generate(tile, job.id, config, snapshot.get());
                        }
                        catch (...)
                        {
                            job.failure = std::current_exception();
                        }
                        {
                            std::lock_guard lock(wakeMutex);
                            job.ready.store(true, std::memory_order_release);
                        }
                        wake.notify_one();
                    })))
                    throw std::runtime_error("Landscape queue unavailable");
            }
            return retry;
        }

        void Select(unsigned id, float lower, float upper, float delta)
        {
            auto& p = pages[id];
            if (!p.storage)
                throw std::runtime_error("Uncovered landscape cell");
            p.lastUse = tick;
            const unsigned first = Child(id);
            float target = p.request == tick ? p.target : 0;
            if (p.tile.level && (p.mix > 0 || target > 0))
            {
                bool full = true;
                for (unsigned i = first; i < first + 4; ++i)
                    full &= bool(pages[i].storage);
                if (!full)
                {
                    if (target > 0)
                        ++stats.fallback;
                    target = 0;
                    p.mix = 0;
                }
                else
                {
                    unsigned count = 0;
                    for (unsigned i = first; i < first + 4; ++i)
                        count += pages[i].stems;
                    if (count != p.stems)
                        throw std::runtime_error("Stem count changed at tile boundary");
                }
            }
            p.mix = std::clamp(target, p.mix - delta, p.mix + delta);
            const auto split = std::lerp(upper, lower, p.mix);
            if (split > lower)
            {
                draws.push_back({p.storage.get(), id, lower, split, p.tile.level, p.error});
                stats.levels[p.tile.level]++;
                if (p.mix > 0)
                    ++stats.transitions;
            }
            if (split < upper)
                for (unsigned i = first; i < first + 4; ++i)
                    Select(i, split, upper, delta);
        }

        auto Update(std::span<const StreamEye> views, float dt, const Install& install, bool settle) -> bool
        {
            ++tick;
            requests.clear();
            std::vector<StreamEye> eyes(views.begin(), views.end());
            for (auto& view : eyes)
            {
                const float x = view.eye[0], z = view.eye[2];
                if (settings.baked)
                {
                    // A shadow view can be outside the playable rectangle.
                    const bool large = settings.size == LandscapeSize::Reach;
                    if (std::abs(x) <= (large ? 1536 : 512) && std::abs(z) <= (large ? 2560 : 512))
                        view.eye[1] -= settings.baked->Height(x, z);
                }
                else if (recipe && recipe->world.id)
                    view.eye[1] -= BasinHeight(x, z, *recipe);
                else
                    view.eye[1] -= std::max(0.f, recipe && recipe->strokes.Size() ? BasinHeight(x, z, *recipe)
                                                                                 : BasinHeight(x, z));
            }
            for (unsigned i = 0; i < roots; ++i)
                Plan(1 + i * PerRoot, eyes, 1e9f);
            for (auto id : horizon)
                Plan(id, eyes, 1e9f);
            const bool retry = Work(install);
            draws.clear();
            stats.fallback = stats.transitions = 0;
            stats.levels = {};
            stats.pages = unsigned(resident.size());
            bool covered = true;
            for (unsigned i = 0; i < roots; ++i)
                covered &= bool(pages[1 + i * PerRoot].storage);
            for (auto id : horizon)
                covered &= bool(pages[id].storage);
            if (!covered)
                return false;
            for (auto id : horizon)
                Select(id, 0, 1, 1);
            for (unsigned i = 0; i < roots; ++i)
                Select(1 + i * PerRoot, 0, 1, settle ? 1.f : std::clamp(dt * 3.5f, 0.f, .125f));
            stats.selected = unsigned(draws.size());
            stats.peakFallback = std::max(stats.fallback, stats.peakFallback);
            return !retry && stats.pending == 0 && requests.empty();
        }
    };

    TileStream::TileStream(StreamSettings settings) : m_impl(std::make_unique<Impl>(settings))
    {
    }
    TileStream::~TileStream() = default;
    auto TileStream::SetLandscape(const NGIN::Scene::Landscape& edits) -> bool
    {
        return m_impl->SetLandscape(edits);
    }
    auto TileStream::Landscape() const -> std::shared_ptr<const NGIN::Scene::Landscape>
    {
        return m_impl->recipe;
    }
    auto TileStream::PickTree(const std::array<double, 3>& origin, const std::array<double, 3>& direction,
                              std::array<double, 3>& position) const -> std::uint64_t
    {
        const auto& stream = *m_impl;
        if (!stream.recipe || stream.draws.empty() || !stream.recipe->trees.Size())
            return 0;
        using V = NGIN::Math::Vector3D;
        const V eye{origin[0], origin[1], origin[2]}, ray{direction[0], direction[1], direction[2]};
        if (!(std::abs(NGIN::Math::Dot(ray, ray) - 1) < .001))
            return 0;
        double nearest = std::numeric_limits<double>::infinity();
        std::uint64_t id = 0;
        const double horizontal = ray.X() * ray.X() + ray.Z() * ray.Z();
        for (const auto& tree : stream.recipe->trees)
        {
            // Reject distant stems before reconstructing any geometry. This
            // radius includes the longest oblique crown cards and root flares.
            const double x = eye.X() - tree.x, z = eye.Z() - tree.z;
            const double t = horizontal ? std::clamp(-(x * ray.X() + z * ray.Z()) / horizontal, 0., nearest) : 0.;
            if (std::hypot(x + t * ray.X(), z + t * ray.Z()) > 22 * tree.scale + 3)
                continue;
            // At a dithered transition choose the representation covering
            // the interval midpoint. Test leaf cards as resting triangles.
            const auto part = std::ranges::find_if(stream.draws, [&](const TileView& v) {
                const auto& tile = stream.pages[v.index].tile;
                return v.lower <= .5f && v.upper > .5f && tree.x >= tile.x && tree.x < tile.x + tile.size &&
                       tree.z >= tile.z && tree.z < tile.z + tile.size;
            });
            if (part == stream.draws.end())
                continue;
            Geometry geometry;
            BuildPlantedTree(stream.pages[part->index].tile, geometry, stream.settings.crowns, tree, *stream.recipe);
            for (const auto& mesh : geometry.models)
            {
                auto point = [&](std::size_t i) {
                    const auto& p = mesh.vertices[mesh.indices[i]];
                    return V{p.x, p.y, p.z};
                };
                for (std::size_t i = 0; i < mesh.indices.size(); i += 3)
                {
                    const auto a = point(i), b = point(i + 1) - a, c = point(i + 2) - a;
                    const auto p = NGIN::Math::Cross(ray, c);
                    const auto det = NGIN::Math::Dot(b, p);
                    if (std::abs(det) < 1.e-10)
                        continue;
                    const auto u = NGIN::Math::Dot(eye - a, p) / det;
                    if (u < 0 || u > 1)
                        continue;
                    const auto q = NGIN::Math::Cross(eye - a, b);
                    const auto v = NGIN::Math::Dot(ray, q) / det;
                    if (v < 0 || u + v > 1)
                        continue;
                    const auto distance = NGIN::Math::Dot(c, q) / det;
                    if (distance > .045 && distance < nearest)
                    {
                        nearest = distance;
                        id = tree.id;
                    }
                }
            }
        }
        if (!id)
            return 0;
        // The edited fine surface is affine between grid lines and the
        // x-z diagonals. Testing each crossing catches thin raised ridges.
        auto buried = [&](double t) {
            const auto p = eye + ray * t;
            return p.Y() < std::max(0.f, BasinHeight(float(p.X()), float(p.Z()), *stream.recipe));
        };
        auto blocked = [&](double a, double d) {
            if (std::abs(d) < 1.e-10)
                return false;
            const double first = (d > 0 ? std::floor(a) + 1 : std::ceil(a) - 1) - a;
            for (double t = first / d; t < nearest; t += 1 / std::abs(d))
                if (buried(t))
                    return true;
            return false;
        };
        if (buried(0) || buried(nearest) || blocked(eye.X(), ray.X()) || blocked(eye.Z(), ray.Z()) ||
            blocked(eye.X() - eye.Z(), ray.X() - ray.Z()))
            return 0;
        for (unsigned i = 0; i < 3; ++i)
            position[i] = origin[i] + direction[i] * nearest;
        return id;
    }
    auto TileStream::Step(std::span<const StreamEye> views, float dt, const Install& install, bool settle) -> bool
    {
        return m_impl->Update(views, dt, install, settle);
    }
    auto TileStream::Draws() const -> std::span<const TileView>
    {
        return m_impl->draws;
    }
    void TileStream::WaitForPage()
    {
        auto& stream = *m_impl;
        if (!stream.stats.pending)
            return;
        // Avoid a full scheduler tick at every upload batch. Keep the
        // caller's overall settlement deadline effective if a job stalls.
        std::unique_lock lock(stream.wakeMutex);
        stream.wake.wait_for(lock, std::chrono::milliseconds(100), [&] {
            return std::ranges::any_of(stream.jobs, [](const Job& job) {
                return job.ready.load(std::memory_order_acquire);
            });
        });
    }
    auto TileStream::Stats() const -> StreamStats
    {
        return m_impl->stats;
    }
    auto TileStream::Capacity() const -> unsigned
    {
        return unsigned(m_impl->pages.size());
    }
} // namespace Meadow
