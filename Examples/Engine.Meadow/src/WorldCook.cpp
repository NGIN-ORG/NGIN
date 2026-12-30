#include "WorldCook.hpp"
#include "WorldArchive.hpp"
#include "WorldInputs.hpp"
#include "WorldPage.hpp"

#include <NGIN/IO/FileSystemUtilities.hpp>
#include <NGIN/IO/LocalFileSystem.hpp>
#include <atomic>
#include <exception>
#include <mutex>
#include <stdexcept>
#include <thread>

namespace Meadow::Archive
{
    auto Pack(Chunk& chunk, std::span<const BakedPage> pages) -> Bytes
    {
        Bytes bytes;
        bytes.reserve(MaxChunkBytes);
        const auto appendGrid = [&](const auto& grid) {
            static_assert(sizeof(grid) == GroundBytes);
            const auto* data = reinterpret_cast<const unsigned char*>(grid.data());
            bytes.insert(bytes.end(), data, data + GroundBytes);
        };
        if (chunk.area.horizon)
        {
            appendGrid(pages.front().ground);
            chunk.summary = chunk.leaves[0].ground = Hash(bytes);
            return bytes;
        }
        // Downsample the identical world lattice rather than re-evaluating
        // the recipe at a view-dependent detail level.
        std::array<WorldVertex, 33 * 33> coarse;
        for (unsigned z = 0; z <= 32; ++z)
            for (unsigned x = 0; x <= 32; ++x)
            {
                const auto i = std::min(x / 8, 3u), j = std::min(z / 8, 3u);
                coarse[z * 33 + x] = pages[j * 4 + i].ground[4 * ((z - j * 8) * 33 + x - i * 8)];
            }
        appendGrid(coarse);
        for (unsigned i = 0; i < pages.size(); ++i)
        {
            const auto& trees = pages[i].trees;
            if (trees.size() > MaxTrees)
                throw std::runtime_error("World tree quota exceeded");
            chunk.leaves[i].trees = unsigned(trees.size());
            for (const auto& t : trees)
                Append(bytes, t.x, t.y, t.z, t.key, unsigned(t.biome), t.scale, t.planted, t.slopeX, t.slopeZ);
        }
        chunk.summary = Hash(bytes);
        for (unsigned i = 0; i < pages.size(); ++i)
        {
            appendGrid(pages[i].ground);
            chunk.leaves[i].ground = Hash(View(bytes).last(GroundBytes));
        }
        return bytes;
    }
}

namespace Meadow
{
    namespace
    {
        using namespace Archive;
        using NGIN::Scene::Landscape;

        // Local projections can omit a referenced object if its footprint
        // is remote. Hash the evaluated inputs directly instead of serializing
        // an invalid partial scene document. Preserve order and every field.
        auto Fingerprint(const Landscape& landscape, Digest assets, int x, int z, bool horizon) -> Digest
        {
            const auto& w = landscape.world;
            Bytes b;
            Append(b, Format, Producer, assets, x, z, unsigned(horizon), w.id, w.seed, unsigned(w.base), w.relief);
            Append(b, unsigned(landscape.strokes.Size()));
            for (const auto& s : landscape.strokes)
                Append(b, s.x, s.z, s.radius, s.raise, s.cover, unsigned(s.exclude), unsigned(s.biome));
            Append(b, unsigned(landscape.trees.Size()));
            for (const auto& t : landscape.trees)
                Append(b, t.id, t.x, t.z, unsigned(t.species), t.scale, t.appearance);
            Append(b, unsigned(w.sculpts.Size()));
            for (const auto& s : w.sculpts)
                Append(b, s.id, unsigned(s.mode), s.x, s.z, s.radius, s.value, s.strength);
            Append(b, unsigned(w.routes.Size()));
            for (const auto& r : w.routes)
            {
                Append(b, r.id, unsigned(r.kind), r.width, r.shoulder, r.grade, r.crossfall, unsigned(r.conform),
                       unsigned(r.crossing), r.outlet, unsigned(r.points.Size()));
                for (const auto& a : r.points)
                    Append(b, a.id, a.x, a.z, a.y);
            }
            Append(b, unsigned(w.zones.Size()));
            for (const auto& zone : w.zones)
            {
                Append(b, zone.id, unsigned(zone.biome), zone.x, zone.z, zone.radius, zone.falloff, zone.density,
                       zone.moisture, zone.age, zone.priority, zone.spacing, unsigned(zone.fern), zone.ruleVersion,
                       unsigned(zone.rules.Size()));
                for (const auto& r : zone.rules)
                    Append(b, r.id, unsigned(r.op), r.a, r.b, r.value);
            }
            Append(b, unsigned(w.protections.Size()));
            for (const auto& p : w.protections)
                Append(b, p.id, p.x, p.z, p.radius, unsigned(p.fixed));
            Append(b, unsigned(w.suppressions.Size()));
            for (const auto& s : w.suppressions)
                Append(b, s.x, s.z, s.slot, s.tree);
            return Hash(b);
        }

        auto Project(const Landscape& landscape, const Area& a, unsigned i) -> Landscape
        {
            return PageInputs({float(a.X(i)), float(a.Z(i)), a.horizon ? 1024.f : 32.f, a.horizon ? 5u : 0u}, landscape);
        }

        void Evaluate(BakedPage& page, const Area& area, unsigned i, const Landscape& local)
        {
            const int x = area.X(i), z = area.Z(i), step = area.horizon ? 32 : 1;
            for (int v = 0; v <= 32; ++v)
                for (int u = 0; u <= 32; ++u)
                    page.ground[v * 33 + u] = SampleGround(float(x + u * step), float(z + v * step), local);
            if (area.horizon)
                return;
            page.trees.clear();
            for (int j = z / 4; j < z / 4 + 8; ++j)
                for (int k = x / 4; k < x / 4 + 8; ++k)
                {
                    const auto t = SampleTree(k, j, local);
                    if (t.scale > 0)
                        page.trees.push_back(t);
                }
            for (const auto& t : local.trees)
                if (t.x >= x && t.x < x + 32 && t.z >= z && t.z < z + 32)
                    page.trees.push_back(PlantedTree(t, local));
        }

        void Publish(const fs::path& path, View bytes)
        {
            NGIN::IO::LocalFileSystem storage;
            const auto utf8 = path.u8string();
            const auto file = NGIN::IO::Path(reinterpret_cast<const char*>(utf8.c_str()));
            const auto ok = NGIN::IO::WriteAllBytesAtomic(storage, file, std::as_bytes(bytes));
            if (!ok)
                throw std::runtime_error(ok.error().message.CStr());
        }

        // Serialize publishers to the same destination. A cancelled writer
        // can then clean up only the files it introduced. A previous reader
        // may still hold any other generation open.
        struct Writer
        {
            fs::path lock;
            std::vector<fs::path> created;
            explicit Writer(const fs::path& folder, std::size_t count) : lock(folder / ".cooking"), created(count)
            {
                fs::create_directories(folder);
                if (!fs::create_directory(lock))
                    throw std::runtime_error("World cook in progress or abandoned .cooking directory");
            }
            ~Writer()
            {
                std::error_code ec;
                for (const auto& path : created)
                    if (!path.empty())
                        fs::remove(path, ec);
                fs::remove(lock, ec);
            }
        };
    }

    auto RevisionOf(const Landscape& edits, bool reach, Digest assets) -> WorldRevision
    {
        if (!assets || !edits.world.id || !edits.Valid())
            throw std::runtime_error("World cooking requires a valid directed scene and pinned assets");
        return {edits.world.id, Fingerprint(edits, assets, 0, 0, false), assets, reach};
    }

    auto CookWorld(const fs::path& output, const Landscape& edits, bool reach, Digest assets, CookSettings settings)
        -> CookReport
    {
        if (output.extension() != ".ngworld" || !settings.workers || settings.workers > 16)
            throw std::runtime_error("Expected a .ngworld destination and 1 to 16 workers");
        const auto check = [&] {
            if (settings.cancel.stop_requested())
                throw std::runtime_error("World cook cancelled");
        };
        check();
        const auto revision = RevisionOf(edits, reach, assets);
        auto index = Layout(fs::absolute(output), revision);
        Writer writer(index.folder, index.chunks.size());
        const auto old = fs::exists(output) ? Load(output) : Index{};
        if (!old.chunks.empty() && (old.revision.world != revision.world || old.revision.reach != reach))
            throw std::runtime_error("Choose a different .ngworld path for a different world or extent");

        CookReport report;
        std::vector<unsigned> dirty;
        std::uint64_t reserve = 512 * 1024;
        for (unsigned n = 0; n < index.chunks.size(); ++n)
        {
            check();
            auto& c = index.chunks[n];
            if (!old.chunks.empty())
                c = old.chunks[n];
            bool changed = false;
            for (unsigned i = 0; i < c.area.Count(); ++i)
            {
                const auto key = Fingerprint(Project(edits, c.area, i), assets, c.area.X(i), c.area.Z(i), c.area.horizon);
                if (!old.chunks.empty() && key == c.leaves[i].inputs)
                    ++report.reused;
                else
                {
                    ++report.evaluated;
                    changed = true;
                    c.leaves[i].inputs = key;
                }
            }
            if (changed)
            {
                dirty.push_back(n);
                reserve += (c.area.horizon ? GroundBytes : MaxChunkBytes) + 4096;
            }
        }
        if (reserve > std::uint64_t(settings.budgetMiB) * 1024 * 1024 || reserve > fs::space(index.folder).available)
            throw std::runtime_error("Insufficient world cook budget or disk space");
        std::atomic_uint next{};
        std::exception_ptr error;
        std::mutex guard;
        const auto process = [&] {
            try
            {
                for (;;)
                {
                    const auto job = next.fetch_add(1);
                    if (job >= dirty.size())
                        return;
                    const auto n = dirty[job];
                    auto& c = index.chunks[n];
                    auto pages = old.chunks.empty() ? std::vector<BakedPage>(c.area.Count())
                                                    : Unpack(old.folder, old.chunks[n]);
                    for (unsigned i = 0; i < c.area.Count(); ++i)
                    {
                        check();
                        if (old.chunks.empty() || old.chunks[n].leaves[i].inputs != c.leaves[i].inputs)
                            Evaluate(pages[i], c.area, i, Project(edits, c.area, i));
                    }
                    const auto bytes = Archive::Pack(c, pages);
                    const auto file = c.File(index.folder);
                    if (!fs::exists(file))
                    {
                        writer.created[n] = file;
                        Publish(file, bytes);
                    }
                }
            }
            catch (...)
            {
                next.store(unsigned(dirty.size()));
                std::lock_guard lock(guard);
                if (!error)
                    error = std::current_exception();
            }
        };
        {
            std::vector<std::jthread> workers;
            for (unsigned i = 0; i < settings.workers && i < dirty.size(); ++i)
                workers.emplace_back(process);
        }
        if (error)
            std::rethrow_exception(error);
        check();
        const auto encoded = Encode(index);
        Validate(Decode(fs::absolute(output), encoded));
        check();
        report.publishedBytes = encoded.size();
        for (unsigned i = 0; i < index.chunks.size(); ++i)
        {
            report.publishedBytes += index.chunks[i].Size();
            if (!writer.created[i].empty())
                report.newBytes += index.chunks[i].Size();
        }
        report.chunks = unsigned(index.chunks.size());
        report.digest = Hash(encoded);
        if (!dirty.empty() || old.revision != revision)
            Publish(output, encoded);
        writer.created.clear();
        return report;
    }
}
