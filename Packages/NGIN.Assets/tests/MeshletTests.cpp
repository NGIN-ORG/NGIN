#include <NGIN/Assets/Meshlets.hpp>
#include <NGIN/IO/FileView.hpp>
#include "../src/Format.hpp"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <iostream>
#include <stdexcept>

namespace
{
    using namespace NGIN;
    using namespace NGIN::Assets;
    using Containers::Vector;
    using Math::Vector3F;
    using Face = std::array<UInt32, 3>;

    void Check(bool success, const char* message)
    {
        if (!success) throw std::runtime_error(message);
    }

    template<class T>
    auto Require(Utilities::Expected<T, std::string_view> result) -> T
    {
        if (!result) throw std::runtime_error(std::string(result.error()));
        return std::move(result).value();
    }

    struct Grid
    {
        Vector<Vector3F> positions;
        Vector<UInt32> indices;
        Vector<UInt64> materials;

        explicit Grid(UInt32 side)
        {
            for (UInt32 y = 0; y <= side; ++y)
                for (UInt32 x = 0; x <= side; ++x)
                {
                    positions.EmplaceBack(float(x), float(y), float((x * y) % 7) * .014f);
                    if (x == side || y == side) continue;
                    const auto a = y * (side + 1) + x, b = a + 1, c = a + side + 1, d = c + 1;
                    for (auto v : {a, b, d, d, c, a}) indices.PushBack(v);
                    materials.PushBack(x < side / 2 ? 72 : 93);
                    materials.PushBack(x < side / 2 ? 72 : 93);
                }
        }

        auto Geometry() const -> IndexedGeometry
        {
            return {{positions.data(), positions.Size()}, {indices.data(), indices.Size()},
                    {materials.data(), materials.Size()}};
        }
    };

    auto Boundary(const MeshletSet& set, const MeshletLevel& level) -> Vector<UInt64>
    {
        Vector<UInt64> edges, boundary;
        for (UInt32 i = 0; i < level.indexCount; i += 3)
        {
            const auto* t = set.indices.data() + level.firstIndex + i;
            for (UInt32 j = 0; j < 3; ++j) edges.PushBack((UInt64(t[j]) << 32) | t[(j + 1) % 3]);
        }
        std::ranges::sort(edges);
        Check(std::ranges::adjacent_find(edges) == edges.end(), "Duplicate directed edge");
        for (const auto edge : edges)
            if (!std::ranges::binary_search(edges, (edge >> 32) | (edge << 32))) boundary.PushBack(edge);
        return boundary;
    }

    void Hierarchy()
    {
        constexpr UInt32 side = 32;
        const Grid grid(side);
        const auto g = grid.Geometry();
        constexpr MeshletOptions options{64, 96, 5, .25f};
        const auto start = std::chrono::steady_clock::now();
        const auto set = Require(BuildMeshlets(g, options));
        const auto elapsed = std::chrono::steady_clock::now() - start;
        const auto again = Require(BuildMeshlets(g, options));
        Check(std::ranges::equal(again.localIndices, set.localIndices) &&
              std::ranges::equal(again.vertices, set.vertices), "Unstable local remap");
        Vector<Face> expected, output;
        for (UIntSize i = 0; i < g.indices.size(); i += 3)
            expected.PushBack({g.indices[i], g.indices[i + 1], g.indices[i + 2]});
        UInt32 longest{}, coarse{};
        for (const auto& group : set.meshlets)
        {
            Check(group.levelCount && group.levelCount <= options.maxLevels, "Level count");
            longest = std::max(longest, group.levelCount);
            const auto& base = set.levels[group.firstLevel];
            const auto border = Boundary(set, base);
            UInt32 previous = options.maxTriangles * 3 + 1;
            F32 error{};
            for (UInt32 n = 0; n < group.levelCount; ++n)
            {
                const auto& level = set.levels[group.firstLevel + n];
                Check(level.vertexCount >= 3 && level.vertexCount <= options.maxVertices &&
                      level.indexCount >= 3 && level.indexCount < previous && level.indexCount % 3 == 0,
                      "Invalid local budgets or nondecreasing triangle count");
                Check(std::isfinite(level.error) && level.error >= error && (n ? level.error > 0 : level.error == 0),
                      "Invalid geometric error");
                Check(std::ranges::equal(border, Boundary(set, level)), "A patch boundary changed");
                previous = level.indexCount;
                error = level.error;
                for (UInt32 i = 0; i < level.indexCount; i += 3)
                {
                    Face face{};
                    for (UInt32 j = 0; j < 3; ++j)
                    {
                        const auto k = level.firstIndex + i + j;
                        const auto local = set.localIndices[k];
                        Check(local < level.vertexCount, "Local index exceeds patch");
                        const auto v = set.vertices[level.firstVertex + local];
                        Check(v == set.indices[k] && v < g.positions.size(), "Indexed and mesh-shader paths disagree");
                        face[j] = v;
                        const auto p = g.positions[v];
                        for (UInt32 axis = 0; axis < 3; ++axis)
                            Check(group.minimum[axis] <= double(p[axis]) - options.deformation &&
                                  group.maximum[axis] >= double(p[axis]) + options.deformation,
                                  "Deformed bounds too small");
                        Check(group.material == 72 ? p.X() <= side / 2 : group.material == 93 && p.X() >= side / 2,
                              "Materials share a meshlet");
                    }
                    const auto a = g.positions[face[0]], b = g.positions[face[1]], c = g.positions[face[2]];
                    Check(Math::Cross(b - a, c - a).Z() > 0, "Inverted or collapsed output face");
                    if (!n) output.PushBack(face);
                }
            }
            coarse += previous / 3;
        }
        std::ranges::sort(expected);
        std::ranges::sort(output);
        Check(std::ranges::equal(expected, output), "Full-detail triangles changed");
        Check(longest >= 3 && coarse < expected.Size() * 3 / 4, "Expected several useful levels");
        std::cout << expected.Size() << " triangles, " << set.meshlets.Size() << " patches, " << coarse
                  << " coarsest triangles, " << longest << " levels, "
                  << std::chrono::duration<double, std::milli>(elapsed).count() << " ms\n";
    }

    void ErrorAndSeams()
    {
        const Vector3F positions[]{
            Vector3F{0,0,0}, Vector3F{1,0,0}, Vector3F{1,1,0}, Vector3F{0,1,0}, Vector3F{.5f,.5f,0}};
        const UInt32 fan[]{0,1,4, 1,2,4, 2,3,4, 3,0,4};
        const auto data = Require(BuildMeshlets(IndexedGeometry{positions, fan}, {64,124,4,.25f}));
        Check(data.meshlets.Size() == 1 && data.levels.Size() == 2 && data.levels[1].indexCount == 6,
              "Square fan did not collapse exactly once");
        const double bound = std::sqrt(.5) + .5;
        Check(data.levels[1].error >= bound && data.levels[1].error < bound + 1e-6,
              "Incorrect representative and deformation error");
        const UInt64 materials[]{5,5,7,7};
        const auto seam = Require(BuildMeshlets(IndexedGeometry{positions, fan, materials}));
        Check(seam.meshlets.Size() == 2 && seam.levels.Size() == 2, "Collapsed across a material seam");

        // Adjacent quads with equal XYZ but distinct authored UV vertex IDs.
        const Vector3F uv[]{
            Vector3F{0,0,0}, Vector3F{1,0,0}, Vector3F{1,1,0}, Vector3F{0,1,0},
            Vector3F{1,0,0}, Vector3F{2,0,0}, Vector3F{2,1,0}, Vector3F{1,1,0}};
        const UInt32 quads[]{0,1,2,0,2,3, 4,5,6,4,6,7};
        const auto split = Require(BuildMeshlets(IndexedGeometry{uv, quads}));
        Check(split.meshlets.Size() == 2 && split.vertices.Size() == 8, "Welded a UV seam");

        Vector<Vector3F> strip;
        Vector<UInt32> faces;
        for (UInt32 i = 0; i < 128; ++i)
        {
            strip.EmplaceBack(float(i), 0.f, 0.f);
            strip.EmplaceBack(float(i), 1.f, 0.f);
            if (i == 127) continue;
            const auto a = 2 * i;
            for (auto v : {a, a+2, a+3, a+3, a+1, a}) faces.PushBack(v);
        }
        const auto wide = Require(BuildMeshlets(
            IndexedGeometry{{strip.data(), strip.Size()}, {faces.data(), faces.Size()}}, {256,256,1}));
        Check(wide.meshlets.Size() == 1 && wide.levels[0].vertexCount == 256 &&
              *std::ranges::max_element(wide.localIndices) == 255, "Truncated the last local vertex");
    }

    void Rejection()
    {
        Grid grid(1);
        auto g = grid.Geometry();
        Check(!BuildMeshlets(g, {2}) && !BuildMeshlets(g, {257}) && !BuildMeshlets(g, {64,0}) &&
              !BuildMeshlets(g, {64,64,0}) && !BuildMeshlets(g, {64,64,4,-1}), "Accepted invalid budgets");
        const auto tiny = Require(BuildMeshlets(g, {3,1,1}));
        Check(tiny.meshlets.Size() == 2, "Single-triangle capacity");
        auto bad = g;
        bad.materials = g.materials.first(1);
        Check(!BuildMeshlets(bad), "Mismatched material count");
        const auto reject = [&](std::initializer_list<UInt32> corners) {
            Check(!BuildMeshlets(IndexedGeometry{g.positions, {corners.begin(), corners.size()}}), "Invalid triangle list");
        };
        reject({0,1});
        reject({0,1,4});
        reject({0,1,1});
        reject({0,1,2, 0,1,3});
        reject({0,1,2, 2,1,0});
        reject({0,1,2, 1,0,3, 0,1,3});
        grid.positions[1] = grid.positions[0];
        reject({0,1,2});
        grid.positions[1][0] = std::numeric_limits<F32>::quiet_NaN();
        reject({0,1,2});
    }

    void Measure()
    {
        const Grid grid(128);
        for (UInt32 levels : {1u, 4u})
        {
            double elapsed{};
            UIntSize patches{}, total{}, coarsest{};
            for (int pass = 0; pass <= 6; ++pass)
            {
                const auto before = std::chrono::steady_clock::now();
                const auto data = Require(BuildMeshlets(grid.Geometry(), {64,124,levels}));
                const auto duration = std::chrono::steady_clock::now() - before;
                if (pass) elapsed += std::chrono::duration<double, std::milli>(duration).count();
                patches = data.meshlets.Size();
                total = data.levels.Size();
                coarsest = 0;
                for (const auto& group : data.meshlets)
                    coarsest += data.levels[group.firstLevel + group.levelCount - 1].indexCount / 3;
            }
            std::cout << grid.indices.Size() / 3 << " triangles, " << patches << " patches, " << total
                      << " level records, " << coarsest << " coarsest triangles, " << elapsed / 6 << " ms mean\n";
        }
    }

    void Sidecar(char** argv)
    {
        IO::FileView clean, edited, stream;
        Check(clean.Open(IO::Path(argv[1])) && edited.Open(IO::Path(argv[2])) &&
              stream.Open(IO::Path(argv[3])), "Cannot open cooked fixtures");
        const auto pack = Require(PackView::Open(clean.Data()));
        const auto changed = Require(PackView::Open(edited.Data()));
        constexpr AssetId id{102};
        const auto bytes = stream.Data();
        const auto direct = Require(BuildMeshlets(*pack.Mesh(id)));
        const auto decoded = Require(ReadMeshlets(pack, id, bytes));
        Check(std::ranges::equal(decoded.indices, direct.indices) &&
              std::ranges::equal(decoded.localIndices, direct.localIndices) &&
              std::ranges::equal(decoded.vertices, direct.vertices), "Meshlet recipe changed after replay");
        Check(std::ranges::equal(Require(CookMeshlets(pack, id)), bytes), "Cook changed bytes");
        Check(!ReadMeshlets(changed, id, bytes) && !ReadMeshlets(pack, {101}, bytes), "Stale meshlet source");
        for (UIntSize i = 0; i < bytes.size(); ++i)
            Check(!ReadMeshlets(pack, id, bytes.first(i)), "Accepted truncated recipe");
        Vector<Byte> damaged;
        damaged.PushBack(Byte{});
        for (auto b : bytes) damaged.PushBack(b);
        std::span<Byte> data{damaged.data() + 1, bytes.size()};
        Check(bool(ReadMeshlets(pack, id, data)), "Unaligned recipe");
        for (auto& b : data)
        {
            b ^= Byte{1};
            Check(!ReadMeshlets(pack, id, data), "Accepted damaged recipe");
            b ^= Byte{1};
        }
        const auto corrupt = [&](UIntSize index, std::string_view expected) {
            const auto saved = data[index];
            data[index] = Byte{0xff};
            const auto checksum = Format::Checksum(data.subspan(12));
            std::memcpy(data.data() + 8, &checksum, 4);
            const auto result = ReadMeshlets(pack, id, data);
            Check(!result && result.error().contains(expected), "Accepted malformed recipe with repaired checksum");
            data[index] = saved;
        };
        corrupt(40, "partition");
        Check(Format::Read<UInt16>(data, 38) > 1, "Tree trunk did not simplify");
        corrupt(42 + 4 * Format::Read<UInt16>(data, 36), "collapse");
    }
}

int main(int argc, char** argv)
try
{
    if (argc == 2 && std::string_view(argv[1]) == "--measure") { Measure(); return 0; }
    Check(argc == 4, "Expected two packs and a sidecar");
    Hierarchy();
    ErrorAndSeams();
    Rejection();
    Sidecar(argv);
    return 0;
}
catch (const std::exception& e)
{
    std::cerr << e.what() << '\n';
    return 1;
}
