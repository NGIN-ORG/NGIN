#include <NGIN/Renderer/Terrain/TileMesh.hpp>

#include <cstdio>
#include <numeric>

namespace
{
    using namespace NGIN::Renderer::Terrain;

    void Check(bool success, const char* message)
    {
        if (!success)
            throw std::runtime_error(message);
    }

    void Reconstruct(std::span<const TileVertex> vertices, std::span<const unsigned> indices, unsigned groups)
    {
        const auto mesh = BuildTileMesh(vertices, indices);
        const auto& data = mesh.words;
        Check(mesh.groups == groups, "Unexpected dispatch size");
        Check(data == BuildTileMesh(vertices, indices).words, "Rebuilding a tile changed its payload");
        unsigned end = 8 * groups;
        std::size_t next = 0;
        for (unsigned group = 0; group < groups; ++group)
        {
            // Decode like Tile.ms.hlsl and require every source corner in order.
            const auto base = 8 * group;
            const auto first = data.at(base + 6), counts = data.at(base + 7);
            const auto points = counts & 255, faces = counts >> 8;
            Check(first >= end && points > 0 && points <= 64 && faces > 0 && faces <= 64, "Invalid meshlet header");
            end = first + points + faces;
            for (unsigned j = 0; j < points; ++j)
            {
                const auto id = data.at(first + j);
                Check(id < vertices.size(), "Invalid source ID");
                for (unsigned k = 0; k < j; ++k)
                    Check(data[first + k] != id, "Repeated vertex inside one meshlet");
                const auto& v = vertices[id].v;
                const std::array position{v.x, v.y, v.z};
                for (unsigned axis = 0; axis < 3; ++axis)
                {
                    const auto center = std::bit_cast<float>(data.at(base + axis));
                    const auto extent = std::bit_cast<float>(data.at(base + axis + 3));
                    Check(center - extent <= position[axis] - (axis == 1 ? 2.f : .5f) &&
                              center + extent >= position[axis] + .5f,
                          "Bounds exclude a displaced vertex");
                }
            }
            for (unsigned i = 0; i < faces; ++i)
            {
                const unsigned face = data.at(first + points + i);
                for (unsigned corner = 0; corner < 3; ++corner)
                {
                    const auto slot = (face >> (8 * corner)) & 255;
                    Check(slot < points && next < indices.size() && data.at(first + slot) == indices[next],
                          "Reconstructed triangle differs from source");
                    ++next;
                }
            }
        }
        Check(next == indices.size() && end == data.size(), "Incomplete triangle stream");
    }

    void Packing()
    {
        std::vector<TileVertex> points(65537);
        for (unsigned i = 0; i < points.size(); ++i)
        {
            auto& v = points[i].v;
            v.x = float(i % 3072) - 1536;
            v.y = float(i % 144) - 50;
            v.z = float(i % 5120) - 2560;
        }
        Reconstruct({}, {}, 0);
        std::vector<unsigned> stream(21 * 3);
        std::iota(stream.begin(), stream.end(), 0u);
        Reconstruct(points, stream, 1);
        stream.insert(stream.end(), {63, 63, 63, 0, 62, 63});
        Reconstruct(points, stream, 1);
        stream.insert(stream.end(), {64, 65536, 0});
        Reconstruct(points, stream, 2);
        stream.resize(2101 * 3);
        std::iota(stream.begin(), stream.end(), 0u);
        Reconstruct(points, stream, 101);
        stream.clear();
        for (int i = 0; i < 129; ++i)
            stream.insert(stream.end(), {1, 0, 65536});
        Reconstruct(points, stream, 3);

        auto rejects = [&](std::span<const unsigned> bad) {
            try
            {
                (void)BuildTileMesh(points, bad);
                return false;
            }
            catch (const std::runtime_error&)
            {
                return true;
            }
        };
        Check(rejects(std::array{1u, 2u}), "Partial triangle accepted");
        Check(rejects(std::array{1u, 2u, 65537u}), "Bad index accepted");
        points[1].v.y = std::numeric_limits<float>::quiet_NaN();
        Check(rejects(stream), "Nonfinite position accepted");
    }

    void Capability()
    {
        NGIN::Graphics::DeviceInfo info;
        info.nativeMeshShader = true;
        info.meshLimits = {{16, 1, 1}, 16, {32, 1, 1}, 32};
        info.maxMeshVertices = info.maxMeshPrimitives = 64;
        Check(!SupportsTileMesh(info), "Adapter inventory enabled a disabled mesh stage");
        info.meshShaders = true;
        Check(SupportsTileMesh(info, 16) && !SupportsTileMesh(info, 0), "Dispatch bounds incorrect");
        info.meshLimits.maxGroups[0] = 15;
        Check(!SupportsTileMesh(info, 16), "X group limit ignored");
        info.meshLimits.maxGroups[0] = 32;
        Check(!SupportsTileMesh(info, 17), "Total group limit ignored");
        for (auto* limit : {&info.maxMeshVertices, &info.maxMeshPrimitives, &info.meshLimits.maxSize[0],
                            &info.meshLimits.maxInvocations})
        {
            --*limit;
            Check(!SupportsTileMesh(info), "Insufficient meshlet capacity");
            ++*limit;
        }
    }
} // namespace

int main()
try
{
    Packing();
    Capability();
    std::puts("Tile meshlet packing, reconstruction, motion bounds and capability checks passed");
    return 0;
}
catch (const std::exception& e)
{
    std::fprintf(stderr, "%s\n", e.what());
    return 1;
}
