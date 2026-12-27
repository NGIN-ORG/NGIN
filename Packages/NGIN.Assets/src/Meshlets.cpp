#include <NGIN/Assets/Meshlets.hpp>
#include <NGIN/Containers/FlatHashMap.hpp>
#include "Format.hpp"

#include <algorithm>
#include <array>
#include <bitset>
#include <cmath>

namespace NGIN::Assets
{
    namespace
    {
        using Containers::Vector;
        using Face = std::array<UInt32, 3>;
        using Math::Vector3F;
        using Math::Vector3D;
        constexpr UInt32 Limit = 256, Levels = 16, None = UINT32_MAX;
        constexpr UInt32 Magic = 0x4c4d474e; // NGML
        constexpr UInt32 Version = 1;

        struct Invalid
        {
            std::string_view message;
        };

        // This is a separate, optional recipe. All references remain indices
        // into the original unquantized vertex stream.
        struct Writer
        {
            Vector<Byte> bytes;
            template<class T>
            void Put(T value)
            {
                for (auto byte : std::bit_cast<std::array<Byte, sizeof(T)>>(value)) bytes.PushBack(byte);
            }
            template<class T>
            void Patch(UIntSize offset, T value) { std::memcpy(bytes.data() + offset, &value, sizeof(value)); }
        };

        struct Reader
        {
            std::span<const Byte> bytes;
            template<class T>
            auto Take() -> T
            {
                if (bytes.size() < sizeof(T)) throw Invalid{"Truncated meshlet stream"};
                const auto value = Format::Read<T>(bytes, 0);
                bytes = bytes.subspan(sizeof(T));
                return value;
            }
        };

        struct Source
        {
            Vector<Vector3F> positions;
            Vector<UInt32> indices;
            IndexedGeometry geometry;
            explicit Source(const MeshView& mesh)
            {
                if (mesh.vertices.size() != UInt64(mesh.vertexCount) * Format::VertexStride ||
                    mesh.indices.size() != UInt64(mesh.indexCount) * sizeof(UInt32))
                    throw Invalid{"Invalid mesh view byte counts"};
                positions.Reserve(mesh.vertexCount);
                indices.Reserve(mesh.indexCount);
                for (UIntSize i = 0; i < mesh.vertices.size(); i += Format::VertexStride)
                    positions.EmplaceBack(Format::Read<F32>(mesh.vertices, i), Format::Read<F32>(mesh.vertices, i + 4),
                                          Format::Read<F32>(mesh.vertices, i + 8));
                for (UIntSize i = 0; i < mesh.indices.size(); i += 4)
                    indices.PushBack(Format::Read<UInt32>(mesh.indices, i));
                geometry = {{positions.data(), positions.Size()}, {indices.data(), indices.Size()}, {}, mesh.texture.value};
            }
        };

        auto Material(IndexedGeometry g, UInt32 face) -> UInt64
        {
            return g.materials.empty() ? g.defaultMaterial : g.materials[face];
        }

        auto Triangle(IndexedGeometry g, UInt32 face) -> Face
        {
            const auto* v = g.indices.data() + face * 3;
            return {v[0], v[1], v[2]};
        }

        auto Normal(IndexedGeometry g, Face face) -> Vector3D
        {
            const Vector3D a(g.positions[face[0]]), b(g.positions[face[1]]), c(g.positions[face[2]]);
            return Math::Cross(b - a, c - a);
        }

        struct EdgeHash
        {
            auto operator()(UInt64 key) const noexcept -> UIntSize
            {
                // FlatHashMap probes using low bits. An identity hash would
                // put every edge ending at the same vertex in one bucket.
                return UIntSize(Hashing::FNV1a64(reinterpret_cast<const char*>(&key), sizeof(key)));
            }
        };

        // Hashing only locates a prior edge. Stable input and edge order decide
        // the traversal, independent of hash bucket order.
        auto Neighbors(IndexedGeometry g, MeshletOptions options) -> Vector<Face>
        {
            if (options.maxVertices < 3 || options.maxVertices > Limit ||
                !options.maxTriangles || options.maxTriangles > Limit ||
                !options.maxLevels || options.maxLevels > Levels ||
                !std::isfinite(options.deformation) || options.deformation < 0)
                throw Invalid{"Invalid meshlet limits or deformation"};
            if (g.positions.empty() || g.positions.size() > UINT32_MAX || g.indices.empty() ||
                g.indices.size() % 3 || g.indices.size() > UINT32_MAX ||
                (!g.materials.empty() && g.materials.size() != g.indices.size() / 3))
                throw Invalid{"Invalid meshlet source counts"};
            for (const auto& p : g.positions)
                if (!std::isfinite(p.X()) || !std::isfinite(p.Y()) || !std::isfinite(p.Z()))
                    throw Invalid{"Non-finite meshlet position"};

            const auto count = UInt32(g.indices.size() / 3);
            Vector<Face> neighbors(count);
            Containers::FlatHashMap<UInt64, UInt32, EdgeHash> edges;
            edges.Reserve(g.indices.size());
            for (UInt32 i = 0; i < count; ++i)
            {
                const auto tri = Triangle(g, i);
                for (auto v : tri)
                    if (v >= g.positions.size()) throw Invalid{"Meshlet vertex index out of bounds"};
                const auto normal = Normal(g, tri);
                if (Math::Dot(normal, normal) == 0) throw Invalid{"Degenerate meshlet triangle"};
                neighbors.PushBack({None, None, None});
                for (UInt32 j = 0; j < 3; ++j)
                {
                    const auto a = tri[j], b = tri[(j + 1) % 3];
                    const UInt64 key = (UInt64(std::min(a,b)) << 32) | std::max(a,b);
                    if (const auto* found = edges.GetPtr(key))
                    {
                        const UInt32 f = *found / 3, k = *found % 3;
                        const auto other = Triangle(g, f);
                        if (neighbors[f][k] != None) throw Invalid{"Non-manifold edge"};
                        if (other[k] == a) throw Invalid{"Inconsistent triangle winding"};
                        if (other[(k + 2) % 3] == tri[(j + 2) % 3]) throw Invalid{"Duplicate triangle"};
                        neighbors[i][j] = f;
                        neighbors[f][k] = i;
                    }
                    else edges.Insert(key, i * 3 + j);
                }
            }
            return neighbors;
        }

        auto Upper(F64 v) -> F32
        {
            if (v > std::numeric_limits<F32>::max()) throw Invalid{"Meshlet bound overflow"};
            const auto f = static_cast<F32>(v);
            // Even double precision may absorb a tiny positive displacement.
            const auto upper = f <= v ? std::nextafter(f, std::numeric_limits<F32>::infinity()) : f;
            if (!std::isfinite(upper)) throw Invalid{"Meshlet bound overflow"};
            return upper;
        }

        struct Edge
        {
            F64 cost;
            UInt32 from, to;
        };

        // One patch is small enough to keep all mutable connectivity local.
        // Faces use base-level local IDs until emitted into a compact level.
        struct Patch
        {
            IndexedGeometry source;
            UInt32 count{}, vertexCount{};
            std::array<UInt32, Limit> faces, vertices, parent;
            std::array<Face, Limit> triangles;
            std::bitset<Limit> locked;
            F32 error{};

            explicit Patch(IndexedGeometry geometry) : source(geometry) {}

            auto Add(UInt32 face, UInt32 capacity) -> bool
            {
                Face tri = Triangle(source, face);
                auto size = vertexCount;
                for (auto& index : tri)
                {
                    UInt32 local = 0;
                    while (local < size && vertices[local] != index) ++local;
                    if (local == size)
                    {
                        if (size == capacity) return false;
                        vertices[size] = index;
                        parent[size] = size;
                        ++size;
                    }
                    index = local;
                }
                vertexCount = size;
                faces[count] = face;
                triangles[count++] = tri;
                return true;
            }

            auto Position(UInt32 id) const -> Vector3D { return Vector3D(source.positions[vertices[id]]); }

            auto DistanceSquared(UInt32 from, UInt32 to) const -> F64
            {
                const auto delta = Position(from) - Position(to);
                return Math::Dot(delta, delta);
            }

            auto Direction(Face tri) const -> Vector3D
            {
                return Normal(source, {vertices[tri[0]], vertices[tri[1]], vertices[tri[2]]});
            }

            // Reject boundary moves, pinches, tetrahedron removal, new
            // degeneracies and flips. Both ends must share exactly the two
            // neighbors opposite this edge and no common edge in their links.
            auto Allowed(UInt32 from, UInt32 to) const -> bool
            {
                if (from >= vertexCount || to >= vertexCount || from == to || locked[from]) return false;
                std::bitset<Limit> a, b;
                UInt32 shared{};
                for (UInt32 i = 0; i < count; ++i)
                {
                    auto tri = triangles[i];
                    const bool first = std::ranges::find(tri, from) != tri.end();
                    const bool second = std::ranges::find(tri, to) != tri.end();
                    if (first) for (auto v : tri) a.set(v);
                    if (second) for (auto v : tri) b.set(v);
                    if (first && second) ++shared;
                    else if (first)
                    {
                        const auto before = Direction(tri);
                        std::ranges::replace(tri, from, to);
                        const auto after = Direction(tri);
                        const auto original = Normal(source, Triangle(source, faces[i]));
                        // Test against the source as well as the previous step.
                        // A chain of small rotations can otherwise flatten a
                        // near-planar triangle in its original projection.
                        const auto length = [](Vector3D v) { return std::sqrt(Math::Dot(v, v)); };
                        if (!(Math::Dot(before, after) > 0 &&
                              Math::Dot(original, after) > .5 * length(original) * length(after))) return false;
                    }
                }
                const auto common = (a & b).reset(from).reset(to);
                if (shared != 2 || common.count() != 2 || count <= 2) return false;
                unsigned incident{};
                for (UInt32 i = 0; i < count; ++i)
                {
                    const auto tri = triangles[i];
                    if (common[tri[0]] + common[tri[1]] + common[tri[2]] != 2) continue;
                    for (auto v : tri) incident += v == from || v == to;
                }
                return incident < 2;
            }

            void Collapse(UInt32 from, UInt32 to)
            {
                for (UInt32 i = 0; i < vertexCount; ++i)
                    if (parent[i] == from) parent[i] = to;
                UInt32 next{};
                for (UInt32 i = 0; i < count; ++i)
                {
                    auto tri = triangles[i];
                    std::ranges::replace(tri, from, to);
                    if (tri[0] != tri[1] && tri[1] != tri[2] && tri[2] != tri[0])
                    {
                        faces[next] = faces[i];
                        triangles[next++] = tri;
                    }
                }
                count = next;
            }

            auto Reduce(Writer* writer) -> bool
            {
                const auto target = count / 2;
                std::array<Edge, Limit * 3> candidates;
                const auto offset = writer ? writer->bytes.Size() : 0;
                UInt16 steps{};
                while (count > target)
                {
                    UInt32 n{};
                    for (UInt32 i = 0; i < count; ++i)
                        for (UInt32 j = 0; j < 3; ++j)
                        {
                            const UInt32 a = triangles[i][j], b = triangles[i][(j + 1) % 3];
                            if (!locked[a]) candidates[n++] = {DistanceSquared(a,b), a, b};
                        }
                    const auto end = candidates.begin() + n;
                    std::sort(candidates.begin(), end, [](const Edge& a, const Edge& b) {
                        if (a.cost != b.cost) return a.cost < b.cost;
                        return a.from == b.from ? a.to < b.to : a.from < b.from;
                    });
                    const auto chosen = std::find_if(candidates.begin(), end, [&](Edge e) {
                        return Allowed(e.from, e.to);
                    });
                    if (chosen == end) break;
                    Collapse(chosen->from, chosen->to);
                    if (writer)
                    {
                        if (!steps) writer->Put(UInt16{});
                        writer->Put(UInt8(chosen->from));
                        writer->Put(UInt8(chosen->to));
                    }
                    ++steps;
                }
                if (steps && writer) writer->Patch(offset, steps);
                return steps != 0;
            }

            void Replay(Reader& reader)
            {
                const auto steps = reader.Take<UInt16>();
                if (!steps || steps >= vertexCount) throw Invalid{"Invalid meshlet collapse count"};
                for (UInt32 i = 0; i < steps; ++i)
                {
                    const auto from = reader.Take<UInt8>();
                    const auto to = reader.Take<UInt8>();
                    if (!Allowed(from, to)) throw Invalid{"Invalid meshlet collapse"};
                    Collapse(from, to);
                }
            }

            void Emit(MeshletSet& result, Meshlet& group, F32 deformation)
            {
                if (result.indices.Size() > UINT32_MAX - count * 3)
                    throw Invalid{"Meshlet levels exceed the 32-bit index range"};
                // A surviving face maps linearly from its original corners.
                // A collapsed face lands on a retained edge or vertex. Bound
                // displacement by the largest original-to-representative move.
                for (UInt32 i = 0; i < vertexCount; ++i)
                    if (parent[i] != i)
                    {
                        const auto d = std::sqrt(DistanceSquared(i, parent[i])) + 2. * deformation;
                        error = std::max(error, Upper(d));
                    }
                std::array<UInt32, Limit> remap;
                remap.fill(None);
                MeshletLevel level{UInt32(result.vertices.Size()), 0, UInt32(result.indices.Size()), count * 3, error};
                for (UInt32 i = 0; i < count; ++i)
                    for (const auto local : triangles[i])
                    {
                        if (remap[local] == None)
                        {
                            remap[local] = level.vertexCount++;
                            result.vertices.PushBack(vertices[local]);
                        }
                        result.localIndices.PushBack(UInt8(remap[local]));
                        result.indices.PushBack(vertices[local]);
                    }
                result.levels.PushBack(level);
                ++group.levelCount;
            }
        };

        auto Assemble(IndexedGeometry g, MeshletOptions options, Writer* writer = nullptr,
                      Reader* reader = nullptr, UInt32 groups = 0) -> MeshletSet
        {
            const auto links = Neighbors(g, options);
            if (reader && (!groups || groups > links.Size())) throw Invalid{"Invalid meshlet count"};
            Vector<UInt32> owners(links.Size()), queued(links.Size()), queue;
            for (UIntSize i = 0; i < links.Size(); ++i)
            {
                owners.PushBack(None);
                queued.PushBack(None);
            }
            MeshletSet result;
            UInt32 seed{};
            while (seed < links.Size())
            {
                const auto ordinal = UInt32(result.meshlets.Size());
                Patch patch(g);
                UInt32 wanted = options.maxLevels;
                const auto material = Material(g, seed);
                if (reader)
                {
                    if (ordinal >= groups) throw Invalid{"Incomplete meshlet partition"};
                    const auto n = reader->Take<UInt16>();
                    wanted = reader->Take<UInt16>();
                    if (!n || n > Limit || !wanted || wanted > Levels) throw Invalid{"Invalid meshlet shape"};
                    for (UInt32 i = 0; i < n; ++i)
                    {
                        const auto f = reader->Take<UInt32>();
                        if (f >= links.Size() || owners[f] != None || (!i && f != seed) ||
                            Material(g, f) != material || !patch.Add(f, Limit))
                            throw Invalid{"Invalid meshlet partition"};
                        if (i && !std::ranges::any_of(links[f], [&](UInt32 other) {
                                return other != None && owners[other] == ordinal;
                            }))
                            throw Invalid{"Disconnected meshlet partition"};
                        owners[f] = ordinal;
                    }
                }
                else
                {
                    // Grow a connected patch in breadth-first order, breaking at
                    // a material transition or either hardware capacity.
                    queue.Clear();
                    queue.PushBack(seed);
                    queued[seed] = ordinal;
                    for (UIntSize i = 0; i < queue.Size() && patch.count < options.maxTriangles; ++i)
                    {
                        const auto f = queue[i];
                        if (!patch.Add(f, options.maxVertices)) continue;
                        owners[f] = ordinal;
                        for (const auto next : links[f])
                            if (next != None && owners[next] == None && queued[next] != ordinal &&
                                Material(g, next) == material)
                            {
                                queued[next] = ordinal;
                                queue.PushBack(next);
                            }
                    }
                }
                for (UInt32 i = 0; i < patch.count; ++i)
                    for (UInt32 j = 0; j < 3; ++j)
                    {
                        const auto other = links[patch.faces[i]][j];
                        if (other != None && owners[other] == ordinal) continue;
                        patch.locked.set(patch.triangles[i][j]);
                        patch.locked.set(patch.triangles[i][(j + 1) % 3]);
                    }
                const auto first = g.positions[patch.vertices[0]];
                Meshlet group{material, first, first, UInt32(result.levels.Size()), 0};
                for (UInt32 i = 0; i < patch.vertexCount; ++i)
                    for (UInt32 k = 0; k < 3; ++k)
                    {
                        const auto p = g.positions[patch.vertices[i]][k];
                        group.minimum[k] = std::min(group.minimum[k], p);
                        group.maximum[k] = std::max(group.maximum[k], p);
                    }
                for (UInt32 k = 0; options.deformation > 0 && k < 3; ++k)
                {
                    group.minimum[k] = -Upper(-F64(group.minimum[k]) + options.deformation);
                    group.maximum[k] = Upper(F64(group.maximum[k]) + options.deformation);
                }

                const auto start = writer ? writer->bytes.Size() : 0;
                if (writer)
                {
                    writer->Put(UInt16(patch.count));
                    writer->Put(UInt16{});
                    for (UInt32 i = 0; i < patch.count; ++i) writer->Put(patch.faces[i]);
                }
                patch.Emit(result, group, options.deformation);
                for (UInt32 level = 1; level < wanted; ++level)
                {
                    if (reader) patch.Replay(*reader);
                    else if (!patch.Reduce(writer)) break;
                    patch.Emit(result, group, options.deformation);
                }
                if (writer) writer->Patch(start + 2, UInt16(group.levelCount));
                result.meshlets.PushBack(group);
                while (seed < links.Size() && owners[seed] != None) ++seed;
            }
            if (reader && (result.meshlets.Size() != groups || !reader->bytes.empty()))
                throw Invalid{"Unexpected meshlet groups or trailing bytes"};
            return result;
        }
    }

    auto BuildMeshlets(IndexedGeometry geometry, MeshletOptions options) -> MeshletResult
    {
        try { return Assemble(geometry, options); }
        catch (Invalid e) { return Utilities::Unexpected(e.message); }
    }

    auto BuildMeshlets(const MeshView& mesh, MeshletOptions options) -> MeshletResult
    {
        try { return Assemble(Source(mesh).geometry, options); }
        catch (Invalid e) { return Utilities::Unexpected(e.message); }
    }

    auto CookMeshlets(const PackView& pack, AssetId id, MeshletOptions options)
        -> Utilities::Expected<Vector<Byte>, std::string_view>
    {
        const auto mesh = pack.Mesh(id);
        if (!mesh) return Utilities::Unexpected<std::string_view>("Expected a mesh asset ID");
        try
        {
            Writer writer;
            writer.Put(Magic);
            writer.Put(Version);
            writer.Put(UInt32{}); // checksum of the remaining bytes
            writer.Put(UInt32{}); // group count
            writer.Put(id.value);
            writer.Put(mesh->revision);
            writer.Put(options.deformation);
            const auto set = Assemble(Source(*mesh).geometry, options, &writer);
            writer.Patch(12, UInt32(set.meshlets.Size()));
            writer.Patch(8, Format::Checksum({writer.bytes.data() + 12, writer.bytes.Size() - 12}));
            return std::move(writer.bytes);
        }
        catch (Invalid e) { return Utilities::Unexpected(e.message); }
    }

    auto ReadMeshlets(const PackView& pack, AssetId id, std::span<const Byte> sidecar) -> MeshletResult
    {
        const auto mesh = pack.Mesh(id);
        if (!mesh) return Utilities::Unexpected<std::string_view>("Expected a mesh asset ID");
        try
        {
            Reader reader{sidecar};
            if (reader.Take<UInt32>() != Magic || reader.Take<UInt32>() != Version)
                throw Invalid{"Invalid meshlet magic or version"};
            const auto checksum = reader.Take<UInt32>();
            if (checksum != Format::Checksum(reader.bytes)) throw Invalid{"Invalid meshlet checksum"};
            const auto groups = reader.Take<UInt32>();
            if (reader.Take<UInt64>() != id.value || reader.Take<UInt64>() != mesh->revision)
                throw Invalid{"Meshlet ID or revision mismatch"};
            return Assemble(Source(*mesh).geometry, {Limit, Limit, Levels, reader.Take<F32>()}, nullptr, &reader, groups);
        }
        catch (Invalid e) { return Utilities::Unexpected(e.message); }
    }
}
