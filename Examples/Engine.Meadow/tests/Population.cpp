#include "../src/Basin.hpp"
#include "../src/Canopy.hpp"
#include "../src/Tile.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <stdexcept>
#include <string_view>
#include <type_traits>
#include <vector>

namespace
{
    using namespace Meadow;

    void Check(bool success, const char* message)
    {
        if (!success)
            throw std::runtime_error(message);
    }

    void CheckCanopyMap()
    {
        Model kit;
        kit.albedo.resize(512 * 512 * 4);
        for (int y = 0; y < 512; ++y)
            for (int x = 0; x < 512; ++x)
            {
                const int dx = x % 256 - 128, dy = y % 256 - 128;
                auto p = kit.albedo.data() + 4 * (y * 512 + x);
                p[0] = 114;
                p[1] = 131;
                p[2] = 72;
                p[3] = (dx * dx + dy * dy < 104 * 104) ? 255 : 0;
            }
        auto a = kit, b = kit;
        CanopyMap(a);
        CanopyMap(b);
        Check(a.albedo == b.albedo, "Canopy sprays depend on invocation order");
        for (int slot = 0; slot < 4; ++slot)
        {
            unsigned count{};
            for (int y = 0; y < 256; ++y)
                for (int x = 0; x < 256; ++x)
                {
                    const auto i = 4 * (x + slot % 2 * 256 + (y + slot / 2 * 256) * 512) + 3;
                    if (a.albedo[i] >= 110)
                    {
                        Check(x > 1 && x < 254 && y > 1 && y < 254, "Spray escaped its atlas cell");
                        ++count;
                    }
                }
            Check(count > 12500 && count < 40000, "Spray alpha coverage outside expected range");
        }
    }

    auto CheckTile(Tile tile, CrownMode mode, bool stress) -> unsigned
    {
        static_assert(std::is_trivially_copyable_v<Vertex> && sizeof(Vertex) == 12 * sizeof(float));
        Geometry first, second;
        CanopyStats a, b;
        const auto count = BuildCanopy(tile, first, mode, stress, &a);
        Check(count == CountStems(tile, stress), "Population disagrees with tile count");
        Check(count == BuildCanopy(tile, second, mode, stress, &b), "Repeated build changed population");
        Check(a.individual == b.individual && a.proxies == b.proxies, "Repeated build changed representation");
        Check(first.models.size() == second.models.size(), "Repeated build changed material count");
        Check(first.models.empty() == (count == 0), "Empty canopy mismatch");
        if (tile.level < (stress ? 1u : 2u))
            Check(a.individual == count && a.proxies == 0, "Near stems were aggregated");
        else
            Check(a.individual == 0 && a.proxies <= count && (a.proxies > 0) == (count > 0),
                  "Invalid proxy accounting");
        std::size_t footprint{};
        for (std::size_t i = 0; i < first.models.size(); ++i)
        {
            const auto& m = first.models[i];
            const auto& n = second.models[i];
            Check(m.id != 114 || !a.individual, "Near tree retained a distant silhouette");
            Check(m.worldSpace && !m.vertices.empty() && !m.indices.empty() && m.indices.size() % 3 == 0,
                  "Empty or invalid surface");
            Check(m.id == n.id && m.indices == n.indices && m.vertices.size() == n.vertices.size() &&
                      std::memcmp(m.vertices.data(), n.vertices.data(), m.vertices.size() * sizeof(Vertex)) == 0,
                  "Repeated build changed mesh bytes");
            footprint += m.vertices.size() * sizeof(TileVertex) + m.indices.size() * sizeof(unsigned);
            for (const auto index : m.indices)
                Check(index < m.vertices.size(), "Invalid canopy index");
            for (const auto& v : m.vertices)
            {
                const auto normal = v.nx * v.nx + v.ny * v.ny + v.nz * v.nz;
                Check(std::abs(normal - 1.f) < .001f, "Invalid crown normal");
                Check(std::isfinite(v.u) && std::isfinite(v.v) && std::isfinite(v.r) && std::isfinite(v.g) &&
                          std::isfinite(v.b) && v.wind >= 0 && v.wind <= 1,
                      "Invalid crown shading");
                Check(v.x >= tile.x - 64 && v.x <= tile.x + tile.size + 64 && v.z >= tile.z - 64 &&
                          v.z <= tile.z + tile.size + 64 && v.y >= -8 && v.y < 512,
                      "Crown escaped the region");
            }
        }
        Check(footprint <= 32 * 1024 * 1024, "Canopy exceeded the entire tile upload limit");
        if (a.individual)
        {
            const auto limit = stress ? 8u : tile.level == 0 ? 108u : 16u;
            Check(footprint <= a.individual * limit * 1024, "Canopy geometry exceeded the per-stem budget");
        }
        return count;
    }

    void CheckBranches()
    {
        // A medium tree's primary spray anchors must also be present
        // when the same region is split across four close tiles.
        using Anchor = std::array<float, 6>;
        std::vector<Anchor> medium, close;
        using Point = std::array<float, 3>;
        std::vector<Point> wood, attachments;
        std::array<unsigned, 6> leaves{};
        bool smooth = false, rough = false;
        auto collect = [&](Tile tile, std::vector<Anchor>& anchors) {
            Geometry geometry;
            const unsigned count = BuildCanopy(tile, geometry, CrownMode::Cluster, false);
            for (const auto& model : geometry.models)
            {
                if (model.id == 102)
                {
                    for (const auto& v : model.vertices)
                        anchors.push_back({v.x, v.y, v.z, v.u, v.v, v.wind});
                    if (tile.level)
                        for (std::size_t i = 1; i < model.vertices.size(); i += 6)
                        {
                            const auto& p = model.vertices[i];
                            attachments.push_back({p.x, p.y, p.z});
                        }
                }
                if (tile.level && (model.id == 101 || model.id == 119))
                    for (const auto& v : model.vertices)
                        wood.push_back({v.x, v.y, v.z});
                if (model.id != 118)
                {
                    if (!tile.level)
                    {
                        rough |= model.id == 101;
                        smooth |= model.id == 119;
                    }
                    continue;
                }
                Check(!tile.level && model.vertices.size() % 6 == 0, "Invalid individual leaf topology");
                for (std::size_t k = 0; k < model.vertices.size(); k += 6)
                {
                    const auto* v = model.vertices.data() + k;
                    const auto cell = [](const Vertex& p) { return int(p.u * 3) + 3 * int(p.v * 2); };
                    const int slot = cell(v[0]);
                    Check(slot >= 0 && slot < 6, "Invalid leaf cell");
                    ++leaves[slot];
                    for (unsigned i = 0; i < 6; ++i)
                    {
                        Check(cell(v[i]) == slot && v[i].u > 0 && v[i].u < 1 && v[i].v > 0 && v[i].v < 1,
                              "Leaf crossed an atlas border");
                        if (i % 2)
                            Check(v[i].v < v[i - 1].v && v[i].wind > 0 && v[i - 1].wind == 0,
                                  "Inverted leaf or detached petiole");
                    }
                    const auto fold = std::abs(v[0].x + v[4].x - 2 * v[2].x) + std::abs(v[0].y + v[4].y - 2 * v[2].y) +
                                      std::abs(v[0].z + v[4].z - 2 * v[2].z);
                    Check(fold > .01f, "Flat individual leaf");
                }
            }
            return count;
        };
        const auto count = collect({-128, 64, 64, 1}, medium);
        unsigned sum = 0;
        for (unsigned j = 0; j < 4; ++j)
            sum += collect({-128.f + float(j % 2) * 32, 64.f + float(j / 2) * 32, 32, 0}, close);
        Check(sum == count && count > 0 && rough && smooth, "Expected mixed woodland");
        std::ranges::sort(wood);
        for (const auto& base : attachments)
            Check(std::ranges::binary_search(wood, base), "Detached branch at medium distance");
        for (auto uses : leaves)
            Check(uses > 0, "Unused leaf scan");
        std::ranges::sort(medium);
        std::ranges::sort(close);
        Check(!medium.empty() && std::ranges::includes(close, medium), "A branch anchor moved on refinement");
    }

    void CheckHierarchy(bool stress)
    {
        // Follow a camera at the wet edge. Cross into the negative half
        // of the map so that flooring errors cannot hide at the origin.
        Tile tile{-512, -512, 1024, 5};
        for (;;)
        {
            const auto parent = CheckTile(tile, CrownMode::Cluster, stress);
            for (const auto mode : {CrownMode::Impostor, CrownMode::Voxel})
                Check(CheckTile(tile, mode, stress) == parent, "A change of proxy mode changed the population");
            if (!tile.level)
                break;
            const auto side = .5f * tile.size;
            unsigned sum = 0;
            Tile next{};
            for (unsigned i = 0; i < 4; ++i)
            {
                const Tile child{tile.x + (i % 2) * side, tile.z + (i / 2) * side, side, tile.level - 1};
                sum += CountStems(child, stress);
                if (child.x <= -14 && child.x + side > -14 && child.z <= 9 && child.z + side > 9)
                    next = child;
            }
            Check(sum == parent && next.size == side, "Child population differs from the parent");
            tile = next;
        }
    }

    void Profile(bool stress)
    {
        using Clock = std::chrono::steady_clock;
        std::printf("%s | level | tiles | mean vertices | mean bytes | peak bytes | mean generation ms\n",
                    stress ? "stress" : "authored");
        for (unsigned level = 0; level <= 5; ++level)
        {
            std::size_t sum{}, peak{}, vertices{}, tiles{};
            double elapsed = 0;
            const auto side = 32u << level;
            const auto lines = std::min(8u, 1024u / side);
            for (unsigned j = 0; j < lines; ++j)
                for (unsigned i = 0; i < lines; ++i)
                {
                    // Matched tiles around the river. Time construction only,
                    // excluding destruction, meshlet builds and upload.
                    const Tile tile{(i - lines * .5f) * side, (j - lines * .5f) * side, float(side), level};
                    Geometry geometry;
                    const auto start = Clock::now();
                    BuildBasin(tile, geometry);
                    (void)BuildCanopy(tile, geometry, CrownMode::Cluster, stress);
                    elapsed += std::chrono::duration<double, std::milli>(Clock::now() - start).count();
                    std::size_t bytes{};
                    for (const auto& model : geometry.models)
                    {
                        bytes += model.vertices.size() * sizeof(TileVertex) + model.indices.size() * sizeof(unsigned);
                        vertices += model.vertices.size();
                    }
                    Check(bytes <= 32 * 1024 * 1024, "Landscape exceeded page capacity");
                    peak = std::max(peak, bytes);
                    sum += bytes;
                    ++tiles;
                }
            std::printf("%u | %zu | %zu | %zu | %zu | %.3f\n", level, tiles, vertices / tiles, sum / tiles, peak,
                        elapsed / tiles);
        }
    }
} // namespace

int main(int argc, char** argv)
try
{
    using namespace Meadow;
    Check(argc == 1 || (argc == 2 && std::string_view(argv[1]) == "--profile"), "Use Population [--profile]");
    CheckCanopyMap();
    CheckBranches();
    unsigned sector{}, total{}, load{};
    for (int z = -2; z <= 2; ++z)
        for (int x = -1; x <= 1; ++x)
        {
            const Tile tile{1024.f * x - 512, 1024.f * z - 512, 1024, 5};
            const auto count = CountStems(tile, false);
            if (x == 0 && z == 0)
                sector = count;
            total += count;
            load += CountStems(tile, true);
        }
    Check(load == 10'000'000, "Synthetic load missed the ten-million-stem target");
    Check(sector > 0 && total > sector && total < load, "Authored distribution is empty or implausible");
    for (bool stress : {false, true})
        CheckHierarchy(stress);
    std::printf("Logical stems | sector %u | large %u | stress %u\n", sector, total, load);
    std::puts("Population consistency, deterministic geometry and bounds passed on all six levels");
    if (argc == 2)
    {
        Profile(false);
        Profile(true);
    }
}
catch (const std::exception& e)
{
    std::fprintf(stderr, "%s\n", e.what());
    return 1;
}
