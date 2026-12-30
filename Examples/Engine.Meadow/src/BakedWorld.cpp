#include "WorldArchive.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <format>
#include <fstream>
#include <map>
#include <set>
#include <stdexcept>
#include <utility>

namespace Meadow::Archive
{
    namespace
    {
        constexpr Digest Magic = 0x31444c524f57474e; // NGWORLD1
        constexpr unsigned MaxIndexBytes = 512 * 1024;
        static_assert(sizeof(WorldVertex) == 13 * sizeof(float));

        void Require(bool ok, const char* message)
        {
            if (!ok)
                throw std::runtime_error(message);
        }

        struct Input
        {
            View bytes;

            auto Take(std::size_t n) -> View
            {
                Require(n <= bytes.size(), "Truncated world data");
                const auto part = bytes.first(n);
                bytes = bytes.subspan(n);
                return part;
            }

            template<class T = unsigned> auto Get() -> T
            {
                T value;
                std::memcpy(&value, Take(sizeof(T)).data(), sizeof(T));
                return value;
            }
        };

        auto ReadBytes(const fs::path& path, unsigned expected, unsigned offset, unsigned size) -> Bytes
        {
            std::ifstream file(path, std::ios::binary | std::ios::ate);
            Bytes bytes(size);
            if (!file || file.tellg() != std::streamoff(expected) ||
                !file.seekg(offset).read(reinterpret_cast<char*>(bytes.data()), size))
                throw std::runtime_error("Missing or incorrectly sized world file " + path.string());
            return bytes;
        }

        void ReadGround(BakedPage& page, View data)
        {
            Require(data.size() == GroundBytes, "Truncated world surface");
            // Thirteen consecutive little-endian floats, verified padding-free above.
            std::memcpy(page.ground.data(), data.data(), data.size());
            for (const auto& v : page.ground)
            {
                for (float value : std::bit_cast<std::array<float, 13>>(v))
                    Require(std::isfinite(value), "Nonfinite world surface");
                Require(v.density >= 0 && v.density <= 1 && v.fern >= 0 && v.fern <= 1 && v.water >= 0 && v.water <= 1 &&
                            v.path >= 0 && v.path <= 1,
                        "Invalid world surface mask");
            }
        }

        void ReadTrees(BakedPage& page, Input& input, const Chunk& chunk, unsigned i)
        {
            const int x = chunk.area.X(i), z = chunk.area.Z(i);
            std::uint64_t occupied = 0;
            for (unsigned j = 0; j < chunk.leaves[i].trees; ++j)
            {
                WorldTree t;
                t.x = input.Get<float>();
                t.y = input.Get<float>();
                t.z = input.Get<float>();
                t.key = input.Get<>();
                const auto biome = input.Get<>();
                t.biome = NGIN::Scene::Biome(biome);
                t.scale = input.Get<float>();
                t.planted = input.Get<Digest>();
                t.slopeX = input.Get<float>();
                t.slopeZ = input.Get<float>();
                Require(t.x >= x && t.x < x + 32 && t.z >= z && t.z < z + 32 && std::isfinite(t.y) &&
                            std::isfinite(t.slopeX) && std::isfinite(t.slopeZ) && biome <= 4 &&
                            t.scale >= .25f && t.scale <= 2.5f,
                        "Invalid tree or page owner");
                if (!t.planted)
                {
                    const unsigned site = unsigned(std::floor(double(t.z) / 4) - z / 4) * 8 +
                                          unsigned(std::floor(double(t.x) / 4) - x / 4);
                    Require(site < 64 && !(occupied & (1ull << site)), "Duplicate generated tree site");
                    occupied |= 1ull << site;
                }
                page.trees.push_back(t);
            }
        }

        // Copy a regular subset of the source lattice. Edges shared by two
        // children are identical and checked during publication.
        void Gather(BakedPage& output, const BakedPage& page, int dx, int dz, int ratio)
        {
            for (int z = 0; z <= 32; z += ratio)
                for (int x = 0; x <= 32; x += ratio)
                    output.ground[(dz + z / ratio) * 33 + dx + x / ratio] = page.ground[z * 33 + x];
            output.trees.insert(output.trees.end(), page.trees.begin(), page.trees.end());
        }

        auto Summary(const fs::path& folder, const Chunk& chunk) -> BakedPage
        {
            const auto bytes = ReadBytes(chunk.File(folder), chunk.Size(), 0, chunk.Prefix());
            Input input{bytes};
            BakedPage page;
            Require(Hash(bytes) == chunk.summary, "World summary checksum mismatch");
            ReadGround(page, input.Take(GroundBytes));
            for (unsigned i = 0; i < chunk.area.Count(); ++i)
                ReadTrees(page, input, chunk, i);
            return page;
        }
    }

    auto Chunk::Prefix() const -> unsigned
    {
        unsigned length = GroundBytes;
        for (auto& leaf : leaves)
            length += TreeBytes * leaf.trees;
        return length;
    }

    auto Chunk::File(const fs::path& folder) const -> fs::path
    {
        Bytes key;
        Append(key, area.x, area.z, unsigned(area.horizon), summary);
        for (unsigned i = 0; i < area.Count(); ++i)
            Append(key, leaves[i].ground, leaves[i].trees);
        return folder / std::format("{:016x}.page", Hash(key));
    }

    auto Layout(const fs::path& path, WorldRevision revision) -> Index
    {
        auto folder = path;
        folder += ".pages";
        Index index{folder, revision, {}};
        const int halfX = index.HalfX(), halfZ = index.HalfZ();
        for (int z = -halfZ; z < halfZ; z += 128)
            for (int x = -halfX; x < halfX; x += 128)
                index.chunks.push_back({{x, z, false}});
        for (int z = -halfZ - 1024; z <= halfZ; z += 1024)
            for (int x = -halfX - 1024; x <= halfX; x += 1024)
                if (x < -halfX || z < -halfZ || x == halfX || z == halfZ)
                    index.chunks.push_back({{x, z, true}});
        return index;
    }

    auto Encode(const Index& index) -> Bytes
    {
        const auto& r = index.revision;
        Bytes bytes;
        Append(bytes, Magic, Format, Producer, r.world, r.inputs, r.assets, unsigned(r.reach), unsigned(index.chunks.size()));
        for (const auto& c : index.chunks)
        {
            Append(bytes, c.area.x, c.area.z, c.area.Count(), c.summary);
            for (unsigned i = 0; i < c.area.Count(); ++i)
            {
                const auto& l = c.leaves[i];
                Append(bytes, l.inputs, l.ground, l.trees);
            }
        }
        Append(bytes, Hash(bytes));
        return bytes;
    }

    auto Decode(const fs::path& path, View bytes) -> Index
    {
        Input input{bytes};
        Require(input.Get<Digest>() == Magic && input.Get<>() == Format && input.Get<>() == Producer,
                "Unsupported world file or generator version");
        WorldRevision revision{input.Get<Digest>(), input.Get<Digest>(), input.Get<Digest>()};
        const auto reach = input.Get<>();
        Require(revision.world && revision.assets && reach <= 1, "Invalid world identity or extent");
        revision.reach = reach != 0;
        auto index = Layout(path, revision);
        Require(input.Get<>() == index.chunks.size(), "World chunk count mismatch");
        for (auto& chunk : index.chunks)
        {
            Require(input.Get<int>() == chunk.area.x && input.Get<int>() == chunk.area.z &&
                        input.Get<>() == chunk.area.Count(), "World chunks missing or out of order");
            chunk.summary = input.Get<Digest>();
            for (unsigned i = 0; i < chunk.area.Count(); ++i)
            {
                auto& l = chunk.leaves[i];
                l = {input.Get<Digest>(), input.Get<Digest>(), input.Get<>()};
                Require(l.trees <= (chunk.area.horizon ? 0u : MaxTrees), "World page tree quota exceeded");
            }
        }
        const auto digest = input.Get<Digest>();
        Require(input.bytes.empty() && digest == Hash(bytes.first(bytes.size() - sizeof(Digest))),
                "World index checksum mismatch");
        return index;
    }

    auto Load(const fs::path& path) -> Index
    {
        const auto size = fs::file_size(path);
        Require(size <= MaxIndexBytes, "Oversized world index");
        return Decode(path, ReadBytes(path, unsigned(size), 0, unsigned(size)));
    }

    auto Unpack(const fs::path& folder, const Chunk& chunk) -> std::vector<BakedPage>
    {
        const auto bytes = ReadBytes(chunk.File(folder), chunk.Size(), 0, chunk.Size());
        Input input{bytes};
        Input summary{input.Take(chunk.Prefix())};
        Require(Hash(summary.bytes) == chunk.summary, "World chunk checksum mismatch");
        const auto coarse = summary.Take(GroundBytes);
        std::vector<BakedPage> pages(chunk.area.Count());
        for (unsigned i = 0; i < pages.size(); ++i)
        {
            auto& page = pages[i];
            ReadTrees(page, summary, chunk, i);
            const auto bytes = chunk.area.horizon ? coarse : input.Take(GroundBytes);
            Require(Hash(bytes) == chunk.leaves[i].ground, "World surface checksum mismatch");
            ReadGround(page, bytes);
            if (!chunk.area.horizon)
                for (unsigned z = 0; z <= 8; ++z)
                    for (unsigned x = 0; x <= 8; ++x)
                    {
                        const unsigned k = (8 * (i / 4) + z) * 33 + 8 * (i % 4) + x;
                        Require(!std::memcmp(coarse.data() + k * sizeof(WorldVertex), &page.ground[4 * (z * 33 + x)],
                                             sizeof(WorldVertex)), "Inconsistent world summary");
                    }
        }
        return pages;
    }

    void Validate(const Index& index)
    {
        // Check shared edges and the corners at which horizon samples
        // coincide with the finer playable boundary. No full-world residency.
        using Coord = std::pair<int, int>;
        std::map<Coord, std::array<Digest, 2>> borders;
        std::map<Coord, WorldVertex> corners;
        std::set<Digest> owners;
        const auto corner = [&](int x, int z, const WorldVertex& v) {
            const auto [it, fresh] = corners.try_emplace({x, z}, v);
            Require(fresh || it->second == v, "Inconsistent world boundary");
        };
        for (const auto& chunk : index.chunks)
        {
            const auto pages = Unpack(index.folder, chunk);
            for (unsigned i = 0; i < pages.size(); ++i)
            {
                const auto& page = pages[i];
                int x = chunk.area.X(i), z = chunk.area.Z(i);
                for (const auto& t : page.trees)
                    if (t.planted)
                        Require(owners.insert(t.planted).second, "Duplicate planted tree owner");
                const auto edge = [&](int offset, int stride) {
                    std::array<WorldVertex, 33> row;
                    for (int j = 0; j < 33; ++j)
                        row[j] = page.ground[offset + j * stride];
                    return Hash({reinterpret_cast<const unsigned char*>(row.data()), sizeof(row)});
                };
                if (chunk.area.horizon)
                {
                    for (int k = 0; k <= 32; ++k)
                    {
                        corner(x + k * 32, z, page.ground[k]);
                        corner(x + k * 32, z + 1024, page.ground[1056 + k]);
                        corner(x, z + k * 32, page.ground[k * 33]);
                        corner(x + 1024, z + k * 32, page.ground[k * 33 + 32]);
                    }
                    continue;
                }
                if (x > -index.HalfX())
                    Require(borders.at({x - 32, z})[0] == edge(0, 33), "World X seam mismatch");
                if (z > -index.HalfZ())
                    Require(borders.at({x, z - 32})[1] == edge(0, 1), "World Z seam mismatch");
                borders[{x, z}] = {edge(32, 33), edge(1056, 1)};
                if (x == -index.HalfX() || z == -index.HalfZ() || x + 32 == index.HalfX() || z + 32 == index.HalfZ())
                {
                    corner(x, z, page.ground[0]);
                    corner(x + 32, z, page.ground[32]);
                    corner(x, z + 32, page.ground[1056]);
                    corner(x + 32, z + 32, page.ground[1088]);
                }
            }
        }
    }
}

namespace Meadow
{
    BakedWorld::BakedWorld(std::shared_ptr<const Archive::Index> index) : m_index(std::move(index)) {}

    auto BakedWorld::Open(const std::filesystem::path& file) -> BakedWorld
    {
        return BakedWorld(std::make_shared<const Archive::Index>(Archive::Load(std::filesystem::absolute(file))));
    }

    auto BakedWorld::Revision() const -> WorldRevision { return m_index->revision; }

    void BakedWorld::Validate() const { Archive::Validate(*m_index); }

    auto BakedWorld::Read(int x, int z, unsigned level) const -> BakedPage
    {
        using namespace Archive;
        const auto& index = *m_index;
        const int halfX = index.HalfX(), halfZ = index.HalfZ();
        Require(level <= 5, "Invalid world detail level");
        const int size = 32 << level;
        if (x < -halfX || z < -halfZ || x > halfX - size || z > halfZ - size)
        {
            if (level == 5)
                for (const auto& chunk : index.chunks)
                    if (chunk.area.horizon && chunk.area.x == x && chunk.area.z == z)
                        return Summary(index.folder, chunk);
            throw std::runtime_error("Tile outside baked world");
        }
        Require((x + halfX) % size == 0 && (z + halfZ) % size == 0, "Unaligned world tile");
        const auto at = [&](int px, int pz) -> const Chunk& {
            return index.chunks[(pz + halfZ) / 128 * (halfX / 64) + (px + halfX) / 128];
        };
        BakedPage output;
        if (level < 2)
        {
            const auto& chunk = at(x, z);
            // Read only the requested 1 or 4 high-resolution grids. Avoid
            // decoding all 16 leaf surfaces for every step across a seam.
            auto summary = Summary(index.folder, chunk);
            for (const auto& t : summary.trees)
                if (t.x >= x && t.x < x + size && t.z >= z && t.z < z + size)
                    output.trees.push_back(t);
            const auto file = chunk.File(index.folder);
            BakedPage page;
            for (int j = 0; j < size; j += 32)
                for (int i = 0; i < size; i += 32)
                {
                    const auto id = (z + j - chunk.area.z) / 32 * 4 + (x + i - chunk.area.x) / 32;
                    const auto bytes = ReadBytes(file, chunk.Size(), chunk.Prefix() + id * GroundBytes, GroundBytes);
                    Require(Hash(bytes) == chunk.leaves[id].ground, "World surface checksum mismatch");
                    ReadGround(page, bytes);
                    Gather(output, page, i >> level, j >> level, 1 << level);
                }
        }
        else
        {
            for (int j = 0; j < size; j += 128)
                for (int i = 0; i < size; i += 128)
                    Gather(output, Summary(index.folder, at(x + i, z + j)), i >> level, j >> level, size / 128);
        }
        return output;
    }

    auto BakedWorld::Height(float x, float z) const -> float
    {
        const int halfX = m_index->HalfX(), halfZ = m_index->HalfZ();
        Archive::Require(x >= -halfX && z >= -halfZ && x <= halfX && z <= halfZ, "Outside world height grid");
        const int px = std::min(int(std::floor(double(x) / 32)) * 32, halfX - 32);
        const int pz = std::min(int(std::floor(double(z) / 32)) * 32, halfZ - 32);
        // Keep only the current walking leaf per calling thread. The weak
        // reference distinguishes two generations even after a reload.
        struct Last
        {
            std::weak_ptr<const Archive::Index> owner;
            int x{}, z{};
            BakedPage page;
        };
        thread_local Last last;
        if (last.x != px || last.z != pz || last.owner.lock() != m_index)
        {
            last.page = Read(px, pz, 0);
            last.x = px;
            last.z = pz;
            last.owner = m_index;
        }
        const int u = std::min(31, int(std::floor(x)) - px), v = std::min(31, int(std::floor(z)) - pz);
        const float fx = x - (px + u), fz = z - (pz + v);
        const auto* p = &last.page.ground[v * 33 + u];
        const float a = p[0].height, b = p[1].height, c = p[33].height, d = p[34].height;
        return fx > fz ? a + (b - a) * fx + (d - b) * fz : a + (d - c) * fx + (c - a) * fz;
    }
}
