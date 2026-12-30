#include "Renderer.hpp"
#include <iostream>
#include "Geometry.hpp"
#include "Tiles.hpp"
#include <chrono>
#include <thread>

#include <NGIN/Assets/Mip.hpp>
#include <NGIN/Renderer/Reflection.hpp>
#include <NGIN/Renderer/Indirect/DDGI.hpp>
#include <NGIN/Renderer/Indirect/SplitRC.hpp>
#include <NGIN/ShaderCompiler/Graphics.hpp>

namespace NGIN::ShaderCompiler
{
    auto TerrainShaders() noexcept -> std::span<const Shader>;
}

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstring>
#include <fstream>
#include <future>
#include <limits>
#include <numbers>
#include <set>
#include <span>
#include <stdexcept>
#include <string>
#include <utility>

namespace NGIN::Renderer::Terrain
{
    namespace G = NGIN::Graphics;
    namespace SC = NGIN::ShaderCompiler;

    namespace
    {
        using G::Access;
        using G::Binding;
        using G::BindingLayout;
        using G::BindingType;
        using G::Format;
        using G::Memory;
        using Row = std::array<float, 4>;
        using Vec = std::array<float, 3>;
        using Chain = std::vector<G::Texture>;

        template <class T> auto Check(G::Result<T> result) -> T
        {
            if (!result)
                throw std::runtime_error("Meadow: " + result.error().message);
            return std::move(result).value();
        }

        // Every allocation is owned immediately, including partially prepared
        // replacement scenes. Device retirement keeps command-list pins alive.
        struct Storage
        {
            G::Device& device;
            std::vector<G::ResourceHandle> handles;

            explicit Storage(G::Device& gpu) : device(gpu) {}
            Storage(const Storage&) = delete;
            auto operator=(const Storage&) -> Storage& = delete;
            ~Storage()
            {
                for (auto h : handles)
                    (void)device.Destroy(h);
            }

            template <class T> auto Keep(G::Result<T> result) -> T
            {
                auto h = Check(std::move(result));
                handles.push_back(h);
                return h;
            }

            auto Upload(G::CommandRecorder& cmd, std::span<const std::byte> bytes, Access access, const char* name)
                -> G::Buffer
            {
                Storage temporary(device);
                auto from = temporary.Keep(device.CreateBuffer({bytes.size(), Memory::Upload, name}));
                auto to = Keep(device.CreateBuffer({bytes.size(), Memory::Device, name}));
                Check(device.Write(from, 0, bytes));
                Check(cmd.Barrier(to, Access::Undefined, Access::CopyDest));
                Check(cmd.CopyBuffer(from, 0, to, 0, bytes.size()));
                Check(cmd.Barrier(to, Access::CopyDest, access));
                return to;
            }
        };

        // Preserve the leaf mask's approximate area as the atlas minifies.
        // Match the threshold used by both the shadow and colour passes.
        void RestoreCoverage(NGIN::Assets::Mip& mip, float target)
        {
            std::array<unsigned, 256> histogram{};
            for (std::size_t i = 3; i < mip.rgba8.size(); i += 4)
                ++histogram[std::to_integer<unsigned>(mip.rgba8[i])];
            const unsigned count = unsigned(std::round(target * mip.width * mip.height));
            unsigned above = 0, cutoff = 255;
            while (cutoff > 1 && above + histogram[cutoff] < count)
                above += histogram[cutoff--];
            const float scale = std::clamp(110.f / cutoff, 0.75f, 1.8f);
            for (std::size_t i = 3; i < mip.rgba8.size(); i += 4)
                mip.rgba8[i] =
                    std::byte(std::min(255u, unsigned(scale * std::to_integer<unsigned>(mip.rgba8[i]) + 0.5f)));
        }

        auto Texture(Storage& arena, G::CommandRecorder& cmd, std::span<const unsigned char> pixels, bool normal,
                     bool alpha) -> Chain
        {
            using namespace NGIN::Assets;
            constexpr unsigned side = 512;
            if (pixels.size() != side * side * 4)
                throw std::runtime_error("Meadow requires a 512 x 512 RGBA8 map");
            auto& gpu = arena.device;
            const auto levels = Check(gpu.CreateTextureSet({side, side, Format::RGBA8, "Meadow surface"}, 10));
            arena.handles.insert(arena.handles.end(), levels.begin(), levels.end());
            auto bytes = std::as_bytes(pixels);
            Mip mip{side, side, {bytes.begin(), bytes.end()}};
            unsigned covered = 0;
            if (!normal)
            {
                static const auto linear = [] {
                    std::array<std::byte, 256> result{};
                    for (int i = 0; i < 256; ++i)
                    {
                        const double c = i / 255.;
                        const double value = c <= 0.04045 ? c / 12.92 : std::pow((c + 0.055) / 1.055, 2.4);
                        result[i] = std::byte(std::lround(255 * value));
                    }
                    return result;
                }();
                for (unsigned i = 0; i < pixels.size(); i += 4)
                {
                    for (unsigned j = 0; j < 3; ++j)
                        mip.rgba8[i + j] = linear[pixels[i + j]];
                    covered += pixels[i + 3] >= 110;
                }
            }

            for (auto texture : levels)
            {
                const auto pitch = (mip.width * 4 + 255) & ~255u;
                Storage scratch(gpu);
                const auto upload =
                    scratch.Keep(gpu.CreateBuffer({pitch * mip.height, Memory::Upload, "Surface upload"}));
                if (pitch == mip.width * 4)
                    Check(gpu.Write(upload, 0, mip.rgba8));
                else
                    for (unsigned y = 0; y < mip.height; ++y)
                        Check(gpu.Write(upload, y * pitch,
                                        std::span(mip.rgba8).subspan(y * mip.width * 4, mip.width * 4)));
                Check(cmd.Barrier(texture, Access::Undefined, Access::CopyDest));
                Check(cmd.CopyTexture(texture, upload, pitch, true));
                Check(cmd.Barrier(texture, Access::CopyDest, Access::FragmentRead));
                if (mip.width == 1)
                    break;
                auto next = Downsample(mip.View(), normal ? TextureRole::Normal : TextureRole::BaseColor);
                if (!next)
                    throw std::runtime_error(std::string(next.error()));
                mip = std::move(*next);
                if (alpha && covered)
                    RestoreCoverage(mip, float(covered) / (side * side));
            }
            return levels;
        }

        auto Unit(Vec v) -> Vec
        {
            float length = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
            if (!(length > 1.e-7f))
                throw std::runtime_error("Degenerate Meadow view direction");
            for (float& x : v)
                x /= length;
            return v;
        }

        auto Dot(Vec a, Row b) -> float
        {
            return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
        }

        enum class Pass
        {
            Direct,
            Detail,
            Near,
            Wide,
            Mirror
        };

        struct Camera
        {
            Row eye, forward, right, up, region, resolution, sun, weather, shadow, params, cascades, effects;
        };

        auto MakeCamera(const Frame& frame, G::Rect area, G::TextureDesc target) -> Camera
        {
            if (!(frame.tanHalfFov > 0) || !std::isfinite(frame.tanHalfFov))
                throw std::runtime_error("Invalid Meadow vertical field of view");
            const auto f = Unit(frame.forward);
            const auto r = std::abs(f[1]) > 0.999999f ? Vec{1, 0, 0} : Unit({-f[2], 0, f[0]});
            const auto u = Unit({-r[2] * f[1], r[2] * f[0] - r[0] * f[2], r[0] * f[1]});
            const auto sx = float(area.width) / target.width, sy = float(area.height) / target.height;
            const auto& w = frame.weather;
            constexpr auto degrees = std::numbers::pi_v<float> / 180.f;
            const float a = w.azimuth * degrees, e = w.elevation * degrees;
            return {{frame.eye[0], frame.eye[1], frame.eye[2], frame.seconds},
                    {f[0], f[1], f[2], frame.tanHalfFov},
                    {r[0], r[1], r[2], float(area.width) / area.height},
                    {u[0], u[1], u[2], float(frame.debug)},
                    {sx, sy, 2.f * area.x / target.width + sx - 1, 1 - 2.f * area.y / target.height - sy},
                    {float(area.width), float(area.height), 0, 0},
                    {std::sin(a) * std::cos(e), std::sin(e), std::cos(a) * std::cos(e), w.intensity},
                    {w.cloud, w.fog, w.wetness, float(w.quality)},
                    {frame.eye[0], frame.eye[1], frame.eye[2], w.ravine ? 30.f : 23.f},
                    {float(w.ravine), 0, w.exposure, w.wind}, {}, {}};
        }

        struct Instance
        {
            std::array<Row, 3> rows;
            Row tint, surface, emissionMetal;
        };
        static_assert(sizeof(Instance) == 96 && sizeof(Camera) == 192 && sizeof(Vertex) == 48);

        struct Region
        {
            unsigned first, count;
            Vec center;
            float radius;
        };

        // Bucket triangles once at upload. Keep every original vertex and
        // enclose all three corners, even when a triangle straddles a cell.
        // The coarser bins outside the walk reduce overhead on long views.
        auto Partition(const Model& model, std::vector<Region>& regions) -> std::vector<unsigned>
        {
            constexpr int side = 20;
            auto cell = [](float x) {
                const float d = std::abs(x);
                const int band = d < 192 ? int(d / 24) : d < 360 ? 8 : 9;
                return x < 0 ? 9 - band : 10 + band;
            };
            const auto& src = model.indices;
            auto bucket = [&](std::size_t i) {
                const auto& v = model.vertices[src[i]];
                return cell(v.z) * side + cell(v.x);
            };
            std::array<unsigned, side * side> ends{};
            for (std::size_t i = 0; i < src.size(); i += 3)
                ends[bucket(i)] += 3;
            unsigned offset = 0;
            for (auto& cursor : ends)
            {
                const auto start = offset;
                offset += cursor;
                cursor = start;
            }
            std::vector<unsigned> indices(src.size());
            for (std::size_t i = 0; i < src.size(); i += 3)
            {
                auto& cursor = ends[bucket(i)];
                std::copy_n(src.data() + i, 3, indices.data() + cursor);
                cursor += 3;
            }
            unsigned start = 0;
            for (const auto end : ends)
            {
                if (start == end)
                    continue;
                Vec low{}, high{};
                low.fill(std::numeric_limits<float>::max());
                high.fill(std::numeric_limits<float>::lowest());
                for (auto i = start; i < end; ++i)
                {
                    const auto& v = model.vertices[indices[i]];
                    const Vec p{v.x, v.y, v.z};
                    for (int j = 0; j < 3; ++j)
                    {
                        low[j] = std::min(low[j], p[j]);
                        high[j] = std::max(high[j], p[j]);
                    }
                }
                Region region{start, end - start};
                float extent2 = 0;
                for (int j = 0; j < 3; ++j)
                {
                    region.center[j] = .5f * (low[j] + high[j]);
                    const auto half = .5f * (high[j] - low[j]);
                    extent2 += half * half;
                }
                // Include the maximum bend and half a projected shadow texel.
                region.radius = std::sqrt(extent2) + 1.f;
                regions.push_back(region);
                start = end;
            }
            return indices;
        }

        struct Mesh
        {
            unsigned id, count;
            G::Buffer vertices, indices;
            G::Buffer proxyVertices{}, proxyIndices{};
            Chain proxyMask;
            Chain color, normal;
            Vec center{}, half{};
            std::vector<Region> regions;
        };

        struct Scene
        {
            Storage arena;
            std::vector<Mesh> meshes;
            G::Buffer fullscreen;
            G::Texture noise;

            explicit Scene(G::Device& gpu, const Geometry& geometry) : arena(gpu)
            {
                auto cmd = Check(gpu.Record(G::Queue::Graphics, "Meadow geometry and material maps"));
                constexpr std::array<unsigned, 3> triangle{0, 1, 2};
                fullscreen =
                    arena.Upload(cmd, std::as_bytes(std::span(triangle)), Access::IndexRead, "Fullscreen triangle");
                // Offset channels form consecutive slices of periodic volume
                // noise. Filtering XY in hardware leaves a single Z lerp.
                {
                    constexpr auto size = 256u;
                    std::vector<std::byte> texels(size * size * 4);
                    unsigned seed = 907318u;
                    for (auto& value : texels)
                    {
                        seed = 1664525u * seed + 1013904223u;
                        value = std::byte(seed >> 24);
                    }
                    for (unsigned y = 0; y < size; ++y)
                        for (unsigned x = 0; x < size; ++x)
                            texels[4 * (y * size + x) + 1] = texels[4 * (((y + 17) % size) * size + (x + 37) % size)];
                    noise = arena.Keep(gpu.CreateTexture({size, size, Format::RGBA8, "Weather volume noise"}));
                    Storage scratch(gpu);
                    auto upload = scratch.Keep(gpu.CreateBuffer({texels.size(), Memory::Upload, "Weather upload"}));
                    Check(gpu.Write(upload, 0, texels));
                    Check(cmd.Barrier(noise, Access::Undefined, Access::CopyDest));
                    Check(cmd.CopyTexture(noise, upload, size * 4, true));
                    Check(cmd.Barrier(noise, Access::CopyDest, Access::FragmentRead));
                }
                std::vector<unsigned char> flat(512 * 512 * 4, 255);
                const auto white = Texture(arena, cmd, flat, false, false);
                for (std::size_t i = 0; i < flat.size(); i += 4)
                    flat[i] = flat[i + 1] = 128;
                const auto neutral = Texture(arena, cmd, flat, true, false);
                for (const auto& model : geometry.models)
                {
                    if (model.vertices.empty() || model.indices.empty() || model.indices.size() % 3 ||
                        model.indices.size() > UINT32_MAX || std::ranges::any_of(model.indices, [&](unsigned index) {
                            return index >= model.vertices.size();
                        }))
                        throw std::runtime_error("Invalid Meadow triangle mesh " + std::to_string(model.id));
                    Mesh mesh{model.id, unsigned(model.indices.size())};
                    mesh.vertices = arena.Upload(cmd, std::as_bytes(std::span(model.vertices)), Access::VertexRead,
                                                 "Meadow vertices");
                    {
                        const auto sorted = model.worldSpace ? Partition(model, mesh.regions) : std::vector<unsigned>{};
                        const auto& indices = model.worldSpace ? sorted : model.indices;
                        mesh.indices =
                            arena.Upload(cmd, std::as_bytes(std::span(indices)), Access::IndexRead, "Meadow indices");
                    }
                    const bool cutout =
                        model.id == 102 || model.id == 104 || model.id == 114 || (model.id >= 300 && model.id < 400);
                    mesh.color = model.albedo.empty() ? white : Texture(arena, cmd, model.albedo, false, cutout);
                    mesh.normal = model.normal.empty() ? neutral : Texture(arena, cmd, model.normal, true, false);

                    Vec low{}, high{};
                    low.fill(std::numeric_limits<float>::max());
                    high.fill(std::numeric_limits<float>::lowest());
                    for (const auto& v : model.vertices)
                    {
                        const Vec p{v.x, v.y, v.z};
                        for (unsigned i = 0; i < 3; ++i)
                        {
                            low[i] = std::min(low[i], p[i]);
                            high[i] = std::max(high[i], p[i]);
                        }
                    }
                    for (unsigned i = 0; i < 3; ++i)
                    {
                        mesh.center[i] = (high[i] + low[i]) * .5f;
                        mesh.half[i] = (high[i] - low[i]) * .5f;
                    }
                    meshes.push_back(std::move(mesh));
                }
                // The wide proxy trial replaces each dense leaf mesh with
                // three projections, retaining the actual trunk and branches.
                const auto copse = std::ranges::find(meshes, 114u, &Mesh::id);
                for (auto& tree : meshes)
                {
                    if (copse == meshes.end() || (tree.id != 102 && tree.id != 104))
                        continue;
                    std::array<Vertex, 12> corners{};
                    std::array<unsigned, 18> indices{};
                    for (unsigned axis = 0; axis < 3; ++axis)
                    {
                        const float angle = std::numbers::pi_v<float> * axis / 3;
                        for (unsigned i = 0; i < 4; ++i)
                        {
                            const float u = float(i % 2), v = float(i / 2);
                            const float extent = (2 * u - 1) * std::max(tree.half[0], tree.half[2]);
                            corners[axis * 4 + i] = {tree.center[0] + extent * std::cos(angle),
                                                     (tree.center[1] + tree.half[1]) * v,
                                                     tree.center[2] + extent * std::sin(angle),
                                                     0,
                                                     1,
                                                     0,
                                                     u,
                                                     1 - v,
                                                     1,
                                                     1,
                                                     1,
                                                     v * .5f};
                        }
                        constexpr std::array<unsigned, 6> quad{0, 1, 3, 0, 3, 2};
                        for (unsigned k = 0; k < 6; ++k)
                            indices[axis * 6 + k] = axis * 4 + quad[k];
                    }
                    tree.proxyVertices =
                        arena.Upload(cmd, std::as_bytes(std::span(corners)), Access::VertexRead, "Wide crown");
                    tree.proxyIndices =
                        arena.Upload(cmd, std::as_bytes(std::span(indices)), Access::IndexRead, "Wide crown indices");
                    tree.proxyMask = copse->color;
                }
                Check(gpu.Wait(Check(gpu.Submit(Check(cmd.Close())))));
            }
        };

        struct Dynamic
        {
            G::Buffer upload{}, gpu{};
            std::size_t capacity{};

            void Update(Storage& arena, G::CommandRecorder& cmd, std::span<const std::byte> bytes,
                        std::size_t stride = sizeof(Instance))
            {
                Access before = Access::VertexRead;
                if (bytes.size() > capacity)
                {
                    // Grow in full buffer elements. The ring slot was waited
                    // before reuse, so only the newest allocation is required.
                    capacity = std::bit_ceil(bytes.size() / stride) * stride;
                    upload = arena.Keep(arena.device.CreateBuffer({capacity, Memory::Upload, "Meadow frame upload"}));
                    gpu = arena.Keep(arena.device.CreateBuffer({capacity, Memory::Device, "Meadow frame data"}));
                    before = Access::Undefined;
                }
                Check(arena.device.Write(upload, 0, bytes));
                Check(cmd.Barrier(gpu, before, Access::CopyDest));
                Check(cmd.CopyBuffer(upload, 0, gpu, 0, bytes.size()));
                Check(cmd.Barrier(gpu, Access::CopyDest, Access::VertexRead));
            }
        };

        struct Batches
        {
            struct Group
            {
                Dynamic poses;
                std::vector<Instance> items;
                std::vector<G::DrawIndexedArguments> ranges;

                void Include(const Region& block)
                {
                    if (!ranges.empty() && ranges.back().firstIndex + ranges.back().indexCount == block.first)
                        ranges.back().indexCount += block.count;
                    else
                        ranges.push_back({block.count, 1, block.first, 0, 0});
                }
            };
            Group visible, detail, casters, horizon, reflected;

            // Cull shadow and eye batches independently. Include offscreen
            // trees that project onto the path, plus wind displacement.
            void Prepare(const Frame& frame, const Camera& camera, const Mesh& mesh, bool distant, bool mirror,
                         float emission)
            {
                visible.items.clear();
                detail.items.clear();
                casters.items.clear();
                horizon.items.clear();
                reflected.items.clear();
                for (auto* set : {&visible, &detail, &casters, &horizon, &reflected})
                    set->ranges.clear();
                NGIN::Assets::MaterialParameters surface;
                if (frame.pack)
                    if (const auto asset = frame.pack->Mesh({mesh.id}))
                        surface = asset->material.parameters;
                const bool leaf =
                    mesh.id == 102 || mesh.id == 104 || mesh.id == 114 || (mesh.id >= 300 && mesh.id < 400);
                const float cutoff = surface.cutoff > 0 ? surface.cutoff : leaf ? .43f : .001f;
                const float vertical = camera.forward[3], horizontal = vertical * camera.right[3];
                const float edgeX = std::sqrt(1 + horizontal * horizontal);
                const float edgeY = std::sqrt(1 + vertical * vertical);
                for (const auto& source : frame.snapshot.objects)
                {
                    if (source.mesh.value != mesh.id)
                        continue;
                    Instance pose{};
                    for (int i = 0; i < 4; ++i)
                        pose.tint[i] = source.tint.channels[i] * surface.baseColor[i];
                    if (pose.tint[3] < cutoff)
                        continue;
                    if (mesh.id >= 400)
                        for (unsigned i = 0; i < 3; i++)
                            pose.tint[i] *= emission;
                    pose.surface = {float(mesh.id), surface.roughness, surface.normalScale, cutoff};
                    pose.emissionMetal = {surface.emission[0], surface.emission[1], surface.emission[2],
                                          surface.metallic};
                    Vec center{}, relative{};
                    float radius2 = 0;
                    for (int i = 0; i < 3; ++i)
                    {
                        auto& row = pose.rows[i];
                        float extent = 0;
                        for (int j = 0; j < 4; ++j)
                            row[j] = float(source.current(i, j));
                        for (int j = 0; j < 3; ++j)
                            extent += std::abs(row[j]) * mesh.half[j];
                        center[i] = Dot(mesh.center, row) + row[3];
                        relative[i] = center[i] - camera.eye[i];
                        radius2 += extent * extent;
                    }
                    const auto seen = [&](Vec point, float radius) {
                        const float z = Dot(point, camera.forward);
                        return z + radius > 0 &&
                               std::abs(Dot(point, camera.right)) <= horizontal * z + radius * edgeX &&
                               std::abs(Dot(point, camera.up)) <= vertical * z + radius * edgeY;
                    };
                    const auto within = [&](float extent, Vec position, float radius, bool far = false) {
                        const float depth = Dot(position, camera.sun);
                        const float reach = 1.42f * extent + radius + .01f;
                        const float length2 =
                            position[0] * position[0] + position[1] * position[1] + position[2] * position[2];
                        return std::abs(depth) < .5f * (far ? 5 * extent : camera.cascades[1]) + radius &&
                               length2 - depth * depth < reach * reach;
                    };
                    // The wide proxy pass omits fine ground cover.
                    const bool simplified = frame.weather.shadows == ShadowMode::Proxy;
                    const bool grass = mesh.id == 106 || mesh.id == 107;
                    const bool wide = distant && !(simplified && grass);
                    if (!mesh.regions.empty() && frame.weather.cullRegions)
                    {
                        for (const auto& region : mesh.regions)
                        {
                            Vec point = region.center;
                            for (int i = 0; i < 3; ++i)
                                point[i] -= camera.eye[i];
                            if (seen(point, region.radius))
                                visible.Include(region);
                            if (mesh.id == 117)
                                continue;
                            if (within(camera.shadow[3], point, region.radius))
                                casters.Include(region);
                            if (camera.cascades[3] && within(camera.cascades[3], point, region.radius))
                                detail.Include(region);
                            if (wide && within(camera.cascades[2], camera.cascades[0] ? point : region.center,
                                               region.radius, true))
                                horizon.Include(region);
                            point[1] -= 2 * region.center[1];
                            if (mirror && !grass && seen(point, region.radius))
                                reflected.Include(region);
                        }
                        for (auto* set : {&visible, &detail, &casters, &horizon, &reflected})
                            if (!set->ranges.empty())
                                set->items.push_back(pose);
                        continue;
                    }
                    const float radius = std::sqrt(radius2) + .25f;
                    if (seen(relative, radius))
                        visible.items.push_back(pose);
                    if (mesh.id == 117)
                        continue;
                    if (within(camera.shadow[3], relative, radius))
                        casters.items.push_back(pose);
                    if (camera.cascades[3] && within(camera.cascades[3], relative, radius))
                        detail.items.push_back(pose);
                    if (wide && within(camera.cascades[2], camera.cascades[0] ? relative : center, radius, true))
                        horizon.items.push_back(pose);
                    relative[1] -= 2 * center[1];
                    if (mirror && !grass && center[1] + radius > 0 && seen(relative, radius))
                        reflected.items.push_back(pose);
                }
            }
        };

        struct Slot
        {
            Storage arena;
            std::vector<Batches> batches;
            Dynamic camera, detailCamera, farCamera, mirrorCamera, tileMasks, field, illumination, ddgiSchedule;
            G::QueuePoint last{};

            Slot(G::Device& device, std::size_t count) : arena(device), batches(count) {}

            void Prepare(G::CommandRecorder& cmd, const Frame& frame, const Camera& packet, const Scene& scene,
                         bool distant, bool mirror, float emission)
            {
                camera.Update(arena, cmd, std::as_bytes(std::span(&packet, 1)), sizeof(Camera));
                if (packet.cascades[3])
                {
                    auto detail = packet;
                    detail.shadow[3] = packet.cascades[3];
                    detail.resolution[3] = std::min(packet.resolution[3], 2048.f);
                    detailCamera.Update(arena, cmd, std::as_bytes(std::span(&detail, 1)), sizeof(Camera));
                }
                if (distant)
                {
                    auto wide = packet;
                    if (!packet.cascades[0])
                        wide.shadow = {};
                    wide.shadow[3] = packet.cascades[2];
                    wide.cascades[1] = 5 * wide.shadow[3];
                    farCamera.Update(arena, cmd, std::as_bytes(std::span(&wide, 1)), sizeof(Camera));
                }
                if (mirror)
                {
                    auto reflected = packet;
                    reflected.eye[1] *= -1;
                    reflected.forward[1] *= -1;
                    reflected.up[1] *= -1;
                    reflected.params[1] = 1;
                    mirrorCamera.Update(arena, cmd, std::as_bytes(std::span(&reflected, 1)), sizeof(Camera));
                }
                for (std::size_t i = 0; i < batches.size(); ++i)
                {
                    auto& batch = batches[i];
                    batch.Prepare(frame, packet, scene.meshes[i], distant, mirror, emission);
                    for (auto* set : {&batch.visible, &batch.detail, &batch.casters, &batch.horizon, &batch.reflected})
                        if (!set->items.empty())
                            set->poses.Update(arena, cmd, std::as_bytes(std::span(set->items)));
                }
            }
        };

        struct Targets
        {
            Storage arena;
            unsigned width, height;
            G::Texture depth, hdr, shadow, detailShadow{}, farShadow{}, clouds, transmittance, reflection{}, mirrorDepth{};
            unsigned quality;
            bool mirror, wide, detail;
            Row lastSun{};
            float lastWindTime{}, lastExtent{};
            ShadowMode lastMode{};
            Access initial{Access::Undefined};

            Targets(G::Device& device, unsigned w, unsigned h, unsigned side, const Weather& weather,
                    bool reflect, bool close)
                : arena(device), width(w), height(h), quality(weather.quality), mirror(reflect), wide(weather.ravine),
                  detail(close)
            {
                depth = arena.Keep(device.CreateTexture({w, h, Format::D32Float, "Meadow reverse depth"}));
                hdr = arena.Keep(device.CreateTexture({w, h, Format::RGBA16Float, "Meadow radiance"}));
                shadow = arena.Keep(device.CreateTexture({side, side, Format::D32Float, "Meadow directional depth"}));
                if (detail)
                {
                    const auto size = std::min(side, 2048u);
                    detailShadow = arena.Keep(device.CreateTexture({size, size, Format::D32Float, "Meadow detail depth"}));
                }
                if (wide)
                    farShadow =
                        arena.Keep(device.CreateTexture({side, side, Format::D32Float, "Ridge directional depth"}));
                const unsigned divisor = quality == 2 ? 2 : 3;
                clouds = arena.Keep(device.CreateTexture(
                    {std::max(1u, w / divisor), std::max(1u, h / divisor), Format::RGBA16Float, "Sky radiance"}));
                const unsigned extent = quality == 2 ? 512 : 256;
                transmittance =
                    arena.Keep(device.CreateTexture({extent, extent, Format::RGBA8, "Cloud light transmission"}));
                if (mirror)
                {
                    const unsigned x = std::max(1u, w / divisor), y = std::max(1u, h / divisor);
                    reflection = arena.Keep(device.CreateTexture({x, y, Format::RGBA16Float, "River reflection"}));
                    mirrorDepth = arena.Keep(device.CreateTexture({x, y, Format::D32Float, "River reflection depth"}));
                }
            }
        };

        constexpr BindingLayout View{0, BindingType::ReadBuffer, sizeof(Camera)};
        constexpr BindingLayout Color{3, BindingType::SampledTexture};
        constexpr std::array CastBindings{View, BindingLayout{1, BindingType::ReadBuffer, sizeof(Vertex)},
                                          BindingLayout{2, BindingType::ReadBuffer, sizeof(Instance)}, Color,
                                          BindingLayout{4, BindingType::Sampler}};
        constexpr std::array LitBindings{View,
                                         CastBindings[1],
                                         CastBindings[2],
                                         Color,
                                         CastBindings[4],
                                         BindingLayout{5, BindingType::SampledTexture},
                                         BindingLayout{6, BindingType::SampledTexture},
                                         BindingLayout{7, BindingType::SampledTexture},
                                         BindingLayout{8, BindingType::SampledTexture},
                                         BindingLayout{9, BindingType::SampledTexture},
                                         BindingLayout{10, BindingType::Sampler},
                                         BindingLayout{11, BindingType::SampledTexture},
                                         BindingLayout{13, BindingType::SampledTexture}};
        constexpr std::array SkyBindings{View, BindingLayout{1, BindingType::SampledTexture},
                                         BindingLayout{2, BindingType::Sampler}};
        constexpr std::array BackgroundBindings{BindingLayout{0, BindingType::SampledTexture},
                                                BindingLayout{1, BindingType::Sampler}};
        constexpr auto Post = NGIN::Renderer::DisplayBindings::layout;
        constexpr std::array ResolveBindings{
            View, BindingLayout{1, BindingType::SampledTexture}, BindingLayout{2, BindingType::Sampler},
            BindingLayout{3, BindingType::SampledTexture}, BindingLayout{4, BindingType::SampledTexture},
            Post[0], Post[1], Post[2], Post[3]};
    } // namespace

#include "Surfaces.inl"
#include "SurfaceCache.inl"
#include "Clustered.inl"
#include "TileRenderer.inl"

    struct Renderer::Impl
    {
        G::Device& device;
        NGIN::Renderer::Display display{device};
        std::array<float, 3> previousEye{}, previousForward{};
        unsigned side, next{};
        Antialias aa{};
        bool explicitAA{};
        Storage arena;
        G::Pipeline lit, sky, shade, cloudShadow, background, stoneMotion{};
        unsigned frames{}, farUpdates{};
        std::uint64_t triangles{};
        bool profile{};
        std::vector<PassTiming> passes;
        std::uint64_t geometryDraws{}, detailDraws{};
        std::array<G::Pipeline, 2> resolve{};
        std::array<std::unique_ptr<Slot>, 3> slots;
        SceneLayer* layer{};
        std::unique_ptr<Scene> scene;
        std::unique_ptr<Targets> targets;
        std::unique_ptr<TileRenderer> tiles;
        Lighting lighting;
        RayScene architecture;
        std::unique_ptr<SurfaceCache> cache;
        std::unique_ptr<ClusteredPass> clustered;
        LocalMode lastLocal{LocalMode::Traced};
        std::vector<SceneLight> lastLights;

        auto Create(G::PipelineDesc desc) -> G::Pipeline
        {
            Check(SC::ValidatePipeline(desc, device.Info().api, SC::TerrainShaders()));
            return arena.Keep(device.CreatePipeline(desc));
        }

        auto Shader(std::string_view name) const -> std::span<const std::byte>
        {
            const auto code = SC::FindShader(name, SC::FormatFor(device.Info().api), SC::TerrainShaders());
            if (code.empty())
                throw std::runtime_error("Missing Meadow shader " + std::string(name));
            return code;
        }

        Impl(G::Device& gpu, unsigned shadowSize, bool supersample)
            : device(gpu), side(shadowSize), aa(supersample ? Antialias::Supersample : Antialias::Spatial),
              arena(gpu)
        {
            if (!side)
                throw std::runtime_error("Meadow shadow extent must be positive");
            shade = Create({.vertex = Shader("Shade.vs"),
                            .fragment = Shader("Shade.ps"),
                            .bindings = CastBindings,
                            .colorFormat = Format::NoColor,
                            .label = "Meadow canopy shadow",
                            .depth = G::DepthMode::LessEqual,
                            .maskedDepth = true});
            lit = Create({.vertex = Shader("Meadow.vs"),
                          .fragment = Shader("Meadow.ps"),
                          .bindings = LitBindings,
                          .colorFormat = Format::RGBA16Float,
                          .label = "Meadow daylight",
                          .depth = G::DepthMode::GreaterEqual});
            sky = Create({.vertex = Shader("Atmosphere.vs"),
                          .fragment = Shader("Atmosphere.ps"),
                          .bindings = SkyBindings,
                          .colorFormat = Format::RGBA16Float,
                          .label = "Meadow atmosphere"});
            cloudShadow = Create({.vertex = Shader("WeatherMap.vs"),
                                  .fragment = Shader("WeatherMap.ps"),
                                  .bindings = SkyBindings,
                                  .colorFormat = Format::RGBA8,
                                  .label = "Cloud light transmission"});
            background = Create({.vertex = Shader("Background.vs"),
                                 .fragment = Shader("Background.ps"),
                                 .bindings = BackgroundBindings,
                                 .colorFormat = Format::RGBA16Float,
                                 .label = "Meadow horizon",
                                 .depth = G::DepthMode::GreaterEqual});
        }

        auto Finish(Format format) -> G::Pipeline
        {
            if (format != Format::RGBA8 && format != Format::BGRA8)
                throw std::runtime_error("Meadow output requires an SDR 8-bit surface");
            auto& pipeline = resolve[format == Format::RGBA8 ? 0 : 1];
            if (!pipeline.device)
                pipeline = Create({.vertex = Shader("Finish.vs"),
                                   .fragment = Shader("Finish.ps"),
                                   .bindings = ResolveBindings,
                                   .colorFormat = format,
                                   .label = "Meadow spatial filter and display"});
            return pipeline;
        }

        void Draw(G::CommandRecorder& cmd, const Slot& slot, Pass pass, bool proxy = false)
        {
            if (tiles)
            {
                triangles += tiles->Draw(cmd, slot, *targets, pass, clustered.get());
                if (!tiles->settings.authored && !tiles->settings.dynamicArchitecture)
                    return;
            }
            const bool casting = pass == Pass::Detail || pass == Pass::Near || pass == Pass::Wide;
            const auto view = pass == Pass::Detail ? slot.detailCamera.gpu
                              : pass == Pass::Wide   ? slot.farCamera.gpu
                              : pass == Pass::Mirror ? slot.mirrorCamera.gpu
                                                     : slot.camera.gpu;
            const Binding repeat{.filter = G::Filter::Linear,
                                 .sampling = {std::min(4u, std::max(1u, device.Info().maxAnisotropy)), true}};
            for (std::size_t i = 0; i < scene->meshes.size(); ++i)
            {
                const auto& mesh = scene->meshes[i];
                const auto& batch = slot.batches[i];
                const auto& set = pass == Pass::Detail ? batch.detail
                                  : pass == Pass::Near   ? batch.casters
                                  : pass == Pass::Wide   ? batch.horizon
                                  : pass == Pass::Mirror ? batch.reflected
                                                         : batch.visible;
                if (set.items.empty())
                    continue;
                const bool approximate = proxy && !mesh.proxyMask.empty();
                const std::array resources{
                    Binding{view},
                    Binding{approximate ? mesh.proxyVertices : mesh.vertices},
                    Binding{set.poses.gpu},
                    Binding{.mipChain = approximate ? mesh.proxyMask : mesh.color},
                    repeat,
                    Binding{.mipChain = mesh.normal},
                    Binding{targets->shadow},
                    Binding{targets->wide ? targets->farShadow : targets->shadow},
                    Binding{targets->transmittance},
                    Binding{targets->mirror && pass == Pass::Direct ? targets->reflection : targets->clouds},
                    Binding{.filter = G::Filter::Linear},
                    Binding{targets->clouds},
                    Binding{targets->detail ? targets->detailShadow : targets->shadow}};
                const auto count = casting ? CastBindings.size() : LitBindings.size();
                const auto colorPass = pass != Pass::Direct      ? lit
                                       : cache                   ? cache->stone
                                       : tiles && tiles->history ? stoneMotion
                                                                 : lit;
                if (clustered && !casting)
                    clustered->Bind(cmd, ClusteredPass::Surface::Object, pass == Pass::Direct && tiles && tiles->history,
                                    pass == Pass::Direct && cache, LitBindings, resources);
                else
                    Check(cmd.Bind(casting ? shade : colorPass, std::span(resources).first(count)));
                Check(cmd.SetIndexBuffer(approximate ? mesh.proxyIndices : mesh.indices));
                const auto draw = [&](G::DrawIndexedArguments args) {
                    Check(cmd.DrawIndexed(args));
                    ++geometryDraws;
                    triangles += std::uint64_t(args.indexCount / 3) * args.instanceCount;
                };
                if (set.ranges.empty())
                    draw({approximate ? 18u : mesh.count, unsigned(set.items.size()), 0, 0, 0});
                else
                    for (const auto& range : set.ranges)
                        draw(range);
            }
        }

        void Render(const Frame& frame, const G::AcquiredImage& output, G::Rect region, Access final,
                    G::Buffer readback = {}, unsigned pitch = 0, G::Buffer linear = {}, unsigned linearPitch = 0)
        {
            if (!scene)
                throw std::runtime_error("Load Meadow geometry first");
            const auto& desc = output.desc;
            if (!region.width || !region.height || region.width > desc.width || region.height > desc.height ||
                region.x > desc.width - region.width || region.y > desc.height - region.height)
                throw std::runtime_error("Invalid Meadow viewport");

            const auto width = NGIN::Renderer::RenderSize(region.width, aa);
            const auto height = NGIN::Renderer::RenderSize(region.height, aa);
            if (width > 8192 || height > 8192)
                throw std::runtime_error("Internal Meadow render extent exceeds 8192 pixels");
            const auto& weather = frame.weather;
            if (!NGIN::Scene::ValidLights(weather.localLights))
                throw std::invalid_argument("Invalid Meadow scene lights");
            auto transport = TransportLights(lighting, weather);
            // Empty and cutout-only scenes have no opaque ray targets. Resume
            // the requested GI mode as soon as an edit restores solid geometry.
            if (!tiles && architecture.triangles.empty()) transport.view = LightingView::Ambient;
            // Keep the other providers' bounce counts across live switches.
            if (transport.indirect == IndirectMode::SplitRC)
            {
                transport.bounces = 1;
                if (!transport.splitMerge)
                    transport.giDiagnostic = 40;
            }
            auto camera = MakeCamera(frame, region, desc);
            if (tiles)
                camera.shadow[3] = 42;
            auto sunMap = frame.weather.sunMap;
            if (sunMap == SunMap::Auto)
                sunMap = frame.weather.quality ? SunMap::Detail : SunMap::Classic;
            const bool detail = sunMap == SunMap::Detail || sunMap == SunMap::Soft;
            // Keep the entire sun-facing depth slab when tightening the XY footprint.
            const bool split = sunMap == SunMap::Split;
            camera.cascades = {tiles ? 1.f : 0.f, 5 * camera.shadow[3], tiles ? 300.f : split ? 42.f : 180.f,
                               detail ? 8.f : 0.f};
            if (split)
                camera.shadow[3] = 8;
            const auto filter = lighting.indirect == IndirectMode::SurfaceCache &&
                                (lighting.view == LightingView::Surface || lighting.view == LightingView::Indirect)
                ? frame.weather.surfaceFilter : Weather::SurfaceFilter::Original;
            const auto contact = frame.weather.contact;
            const bool contactDetail = lighting.indirect == IndirectMode::DDGI && !lighting.giDiagnostic &&
                                       (lighting.view == LightingView::Surface || lighting.view == LightingView::Indirect);
            const auto features = ((contactDetail ? unsigned(contact) : 0u) << 7) |
                                  (unsigned(filter != Weather::SurfaceFilter::Original) << 4) |
                                  (unsigned(filter == Weather::SurfaceFilter::Stable) << 5) |
                                  (unsigned(frame.weather.display.cut) << 6) |
                                  unsigned(frame.weather.traceContact) | (unsigned(contact == Weather::Contact::GTAO) << 1) |
                                  (unsigned((!tiles || tiles->settings.dynamicArchitecture) &&
                                            lighting.view != LightingView::Patches) << 3);
            const auto spatial = !explicitAA ? weather.spatial
                                 : aa == Antialias::Spatial ? SpatialFilter::Shared
                                                            : SpatialFilter::Native;
            camera.effects = {float(sunMap), float(frame.debug), float(spatial), float(features)};
            if ((tiles && tiles->settings.historyView && !frame.settle) || lighting.view >= LightingView::Missing)
                camera.effects[1] = 7;
            camera.resolution[2] = float(NGIN::Renderer::RenderSize(2, aa)) / 2;
            camera.resolution[3] = float(side);
            const bool mirror = frame.weather.ravine && frame.weather.reflections && frame.weather.quality != 0;
            if (!mirror)
                camera.params[1] = -1;
            const auto finish = Finish(desc.format);
            if (!targets || width != targets->width || height != targets->height || targets->mirror != mirror ||
                targets->quality != frame.weather.quality || targets->wide != frame.weather.ravine ||
                targets->detail != detail || targets->lastExtent != camera.cascades[2])
                targets = std::make_unique<Targets>(device, width, height, side, frame.weather, mirror, detail);
            targets->lastExtent = camera.cascades[2];
            auto& target = *targets;
            auto& slot = *slots[next];
            if (slot.last.value)
                Check(device.Wait(slot.last));
            Check(device.Collect());

            if (tiles)
            {
                if (lastLocal != weather.localMode || !std::ranges::equal(lastLights, weather.localLights))
                {
                    tiles->history.reset();
                    lastLocal = weather.localMode;
                    lastLights.assign(weather.localLights.begin(), weather.localLights.end());
                }
                tiles->Prepare(camera, frame);
            }
            if (transport.view != LightingView::Ambient && !frame.debug)
            {
                if (!cache)
                    cache = std::make_unique<SurfaceCache>(device, transport, !tiles || tiles->settings.dynamicArchitecture,
                                                           bool(tiles));
                cache->Prepare(architecture, tiles ? &tiles->settings : nullptr, frame, width, height,
                               tiles ? tiles->stream->Landscape() : nullptr);
            }
            else
                cache.reset();
            if (tiles)
                tiles->receivers = bool(cache);
            if (!cache && tiles && tiles->history && tiles->settings.dynamicArchitecture && !stoneMotion.device)
            {
                constexpr std::array extra{G::ColorTarget{Format::RGBA16Float}};
                stoneMotion = Create({.vertex = Shader("Meadow.vs"),
                                      .fragment = Shader("StoneMotion.ps"),
                                      .bindings = LitBindings,
                                      .colorFormat = Format::RGBA16Float,
                                      .label = "Chapel daylight with motion rejection",
                                      .depth = G::DepthMode::GreaterEqual,
                                      .additionalColors = extra});
            }
            const auto fixtures = Fixtures(lighting);
            const auto lights = weather.localLights.empty() ? std::span<const SceneLight>(fixtures)
                                                           : weather.localLights;
            if (weather.localMode == LocalMode::Clustered && !frame.debug &&
                transport.view != LightingView::Indirect && transport.view != LightingView::Patches &&
                transport.view < LightingView::Missing &&
                std::ranges::any_of(lights, [](const auto& l) { return l.enabled && l.intensity > 0; }))
            {
                if (!clustered)
                    clustered = std::make_unique<ClusteredPass>(device);
                const NGIN::Renderer::ViewPipeline policy{.local = weather.localMode,
                                                      .shadowResolution = weather.localShadowSize,
                                                      .shadowBudget = weather.localShadowBudget};
                clustered->Casters(architecture, tiles ? &tiles->settings : nullptr,
                                   tiles ? tiles->stream->Landscape() : nullptr, lights, policy.ShadowSlots());
            }
            else
                clustered.reset();

            passes.clear();
            geometryDraws = 0;
            const char* label = profile ? "Uploads" : "Meadow sun, foliage and atmosphere";
            auto cmd = Check(device.Record(G::Queue::Graphics, label));
            const auto submit = [&] {
                slot.last = Check(device.Submit(Check(cmd.Close())));
                if (profile)
                    passes.push_back({label, slot.last});
            };
            const auto begin = [&](const char* name, bool required = false) {
                if (!profile && !required)
                    return;
                submit();
                label = name;
                cmd = Check(device.Record(G::Queue::Graphics, label));
            };
            if (tiles)
                tiles->Update(cmd, slot, transport.view);
            const auto mode = frame.weather.shadows;
            const float windTime = frame.seconds * frame.weather.wind;
            // Only the immutable valley population has a cache. Changes to
            // content, light direction, time discontinuities or mode invalidate it.
            const bool redraw =
                target.wide && (tiles || mode != ShadowMode::Cached || target.initial == Access::Undefined ||
                                target.lastMode != mode || target.lastSun != camera.sun ||
                                windTime < target.lastWindTime || windTime - target.lastWindTime >= .125f);
            slot.Prepare(cmd, frame, camera, *scene, redraw, mirror, lighting.emission);
            if (clustered)
            {
                begin("Local shadows");
                clustered->Prepare(cmd, camera, lights, weather, next);
                const auto& stats = clustered->bindings.stats;
                triangles += stats.triangles;
                geometryDraws += stats.draws;
            }
            const auto cast = [&](G::Texture map, Pass pass) {
                Check(cmd.Barrier(map, target.initial, Access::DepthWrite));
                Check(cmd.BeginRendering({}, {}, map));
                Draw(cmd, slot, pass, pass == Pass::Wide && mode == ShadowMode::Proxy);
                Check(cmd.EndRendering());
                Check(cmd.Barrier(map, Access::DepthWrite, Access::FragmentRead));
            };
            if (target.detail)
            {
                begin("Detail shadow");
                const auto before = geometryDraws + (tiles ? tiles->stats.draws : 0);
                cast(target.detailShadow, Pass::Detail);
                detailDraws += geometryDraws + (tiles ? tiles->stats.draws : 0) - before;
            }
            begin("Near shadow");
            cast(target.shadow, Pass::Near);
            if (redraw)
            {
                begin("Far shadow");
                cast(target.farShadow, Pass::Wide);
            }

            const auto atmosphere = [&](G::Texture buffer, G::Pipeline pipeline) {
                Check(cmd.Barrier(buffer, target.initial, Access::ColorAttachment));
                Check(cmd.BeginRendering(buffer, {}));
                Check(cmd.Bind(pipeline, std::array{Binding{slot.camera.gpu}, Binding{scene->noise},
                                                    Binding{.filter = G::Filter::Linear, .sampling = {1, true}}}));
                Check(cmd.SetIndexBuffer(scene->fullscreen));
                Check(cmd.DrawIndexed({3, 1, 0, 0, 0}));
                Check(cmd.EndRendering());
                Check(cmd.Barrier(buffer, Access::ColorAttachment, Access::FragmentRead));
            };
            begin("Atmosphere");
            atmosphere(target.clouds, sky);
            atmosphere(target.transmittance, cloudShadow);
            if (mirror)
            {
                begin("Reflection");
                Check(NGIN::Renderer::PlanarReflection(cmd, target.reflection, target.mirrorDepth, target.initial,
                    [&]() -> G::Result<void> {
                        Draw(cmd, slot, Pass::Mirror);
                        return {};
                    }));
            }

            begin("Direct lighting");
            Check(cmd.Barrier(target.depth, target.initial, Access::DepthWrite));
            Check(cmd.Barrier(target.hdr, target.initial, Access::ColorAttachment));
            Check(cmd.BeginRendering(target.hdr, {.clearDepth = 0.f}, target.depth));
            auto* history = tiles ? tiles->history.get() : nullptr;
            if (!history && !cache)
                Draw(cmd, slot, Pass::Direct);
            Check(cmd.Bind(background, std::array{Binding{target.clouds}, Binding{.filter = G::Filter::Linear}}));
            Check(cmd.SetIndexBuffer(scene->fullscreen));
            Check(cmd.DrawIndexed({3, 1, 0, 0, 0}));
            if (history || cache)
            {
                Check(cmd.EndRendering());
                if (cache)
                    cache->Begin(cmd, target, history ? history->motion : cache->screen->motion,
                                 history ? !history->frame : !cache->screen->motionUsed);
                else
                    history->Begin(cmd, target);
                Draw(cmd, slot, Pass::Direct);
            }
            Check(cmd.EndRendering());
            Check(cmd.Barrier(target.hdr, Access::ColorAttachment, Access::FragmentRead));
            auto radiance = target.hdr;
            if (cache)
            {
                begin(transport.indirect == IndirectMode::SplitRC ? "Split RC setup"
                      : transport.indirect == IndirectMode::DDGI ? "DDGI trace"
                      : transport.indirect == IndirectMode::Hybrid ? "GI hybrid"
                      : transport.indirect == IndirectMode::IrradianceProbes ? "GI irradiance probes" : "GI surface cache",
                      true);
                radiance = cache->Resolve(cmd, slot, target, camera, history ? history->jitter : Row{}, transport,
                                          frame.settle, history != nullptr, scene->fullscreen, begin);
            }
            else
                Check(cmd.Barrier(target.depth, Access::DepthWrite, Access::FragmentRead));
            // Authored worlds have no temporal resolve. Never paint a transient layer into its history.
            if (layer && !history && !frame.debug &&
                (transport.view == LightingView::Ambient || transport.view == LightingView::Surface))
            {
                begin("Scene layer");
                Check(cmd.Barrier(radiance, Access::FragmentRead, Access::ColorAttachment));
                layer->Draw(cmd, radiance, target.depth, {frame, camera.eye, camera.forward, camera.right,
                                                         camera.up, camera.sun, width, height, .045f});
                Check(cmd.Barrier(radiance, Access::ColorAttachment, Access::FragmentRead));
            }
            begin("Meadow presentation", bool(cache));
            if (history)
                radiance = history->Resolve(cmd, target, tiles->filter, scene->fullscreen, radiance, slot);
            if (linear.device)
            {
                Check(cmd.Barrier(radiance, Access::FragmentRead, Access::CopySource));
                Check(cmd.CopyTexture(radiance, linear, linearPitch, false));
                Check(cmd.Barrier(linear, Access::CopyDest, Access::HostRead));
                Check(cmd.Barrier(radiance, Access::CopySource, Access::FragmentRead));
            }
            auto settings = frame.weather.display;
            if (frame.debug || camera.effects[1] == 7)
                settings = {};
            float distance2{}, cosine{};
            for (unsigned i = 0; i < 3; ++i)
            {
                const auto d = frame.eye[i] - previousEye[i];
                distance2 += d * d;
                cosine += frame.forward[i] * previousForward[i];
            }
            settings.cut |= frame.settle || target.initial == Access::Undefined || distance2 > 36 || cosine < .6f;
            previousEye = frame.eye;
            previousForward = frame.forward;
            auto fx = display.Prepare(cmd, radiance, width, height, settings, .94f * frame.weather.exposure, next);
            const bool preview = final == Access::ColorAttachment;
            if (output.initial != Access::ColorAttachment)
                Check(cmd.Barrier(output.texture, output.initial, Access::ColorAttachment));
            Check(cmd.BeginRendering(output.texture, {.preserve = preview}));
            if (preview)
                Check(cmd.Scissor(region));
            const std::array resources{Binding{slot.camera.gpu}, Binding{radiance},
                                       Binding{.filter = G::Filter::Linear}, Binding{target.depth},
                                       Binding{target.shadow}, Binding{fx.parameters}, Binding{fx.lut},
                                       Binding{fx.meter}, Binding{fx.bloom}};
            Check(cmd.Bind(finish, resources));
            Check(cmd.SetIndexBuffer(scene->fullscreen));
            Check(cmd.DrawIndexed({3, 1, 0, 0, 0}));
            Check(cmd.EndRendering());
            if (!preview)
                Check(cmd.Barrier(output.texture, Access::ColorAttachment, final));
            if (readback.device)
            {
                Check(cmd.CopyTexture(output.texture, readback, pitch, false));
                Check(cmd.Barrier(readback, Access::CopyDest, Access::HostRead));
            }
            submit();
            target.initial = Access::FragmentRead;
            ++frames;
            if (redraw)
            {
                ++farUpdates;
                target.lastMode = mode;
                target.lastSun = camera.sun;
                target.lastWindTime = windTime;
            }
            next = (next + 1) % slots.size();
        }
    };

    Renderer::Renderer(G::Device& device, unsigned shadowSize, bool supersample)
        : m_impl(std::make_unique<Impl>(device, shadowSize, supersample))
    {
    }
    Renderer::~Renderer() = default;

    void Renderer::SetSceneLayer(SceneLayer* layer)
    {
        m_impl->layer = layer;
    }

    void Renderer::SetDisplayDirectory(const std::filesystem::path& directory)
    {
        m_impl->display.SetDirectory(directory);
    }
    void Renderer::Drain()
    {
        for (auto& slot : m_impl->slots)
            if (slot && slot->last.value)
                Check(m_impl->device.Wait(slot->last));
        Check(m_impl->device.Collect());
    }

    void Renderer::Load(const Geometry& data)
    {
        auto& r = *m_impl;
        auto replacement = std::make_unique<Scene>(r.device, data);
        decltype(r.slots) slots;
        for (auto& slot : slots)
            slot = std::make_unique<Slot>(r.device, replacement->meshes.size());
        Drain();
        r.scene = std::move(replacement);
        r.cache.reset();
        if (r.clustered)
            r.clustered->geometry = false;
        r.architecture = {};
        if (std::ranges::any_of(data.models, [](const Model& model) { return model.id >= 200; }))
            r.architecture.Append(data);
        r.tiles.reset();
        r.targets.reset();
        r.frames = r.farUpdates = 0;
        r.slots = std::move(slots);
    }

    void Renderer::ReplaceArchitecture(const Geometry& data)
    {
        auto& r = *m_impl;
        if (!r.tiles || !r.tiles->settings.dynamicArchitecture)
            throw std::runtime_error("Door changes require a loaded chapel");
        auto landscape = std::move(r.tiles);
        auto cache = std::move(r.cache);
        Load(data);
        landscape->history.reset();
        r.tiles = std::move(landscape);
        if (cache)
            cache->MoveDoors(r.architecture, r.tiles->settings.occluders);
        r.cache = std::move(cache);
    }

    void Renderer::SetAntialias(Antialias aa)
    {
        m_impl->aa = aa;
        m_impl->explicitAA = true;
    }

    auto Renderer::LocalLighting() const -> NGIN::Renderer::LightStats
    {
        return m_impl->clustered ? m_impl->clustered->bindings.stats : NGIN::Renderer::LightStats{};
    }

    void Renderer::SetLighting(const Lighting& settings)
    {
        auto& r = *m_impl;
        if (settings.probeDensity != 1 && (settings.probeDensity != 2 || (r.tiles && !r.tiles->settings.dynamicArchitecture)))
            throw std::invalid_argument("Expected probe density 1, or 2 for an indoor field");
        if (settings.probeRays < 16 || settings.probeRays > 512)
            throw std::invalid_argument("Expected 16 to 512 rays per irradiance probe");
        if (!(settings.leafTransmission >= 0 && settings.leafTransmission <= 1))
            throw std::invalid_argument("Expected leaf transmission from 0 to 1");
        if (settings.indirect == IndirectMode::Hybrid &&
            ((r.tiles && !r.tiles->settings.dynamicArchitecture) || settings.view == LightingView::Reference || settings.repair ||
             !(settings.hybridDetail >= 0 && settings.hybridDetail <= 1)))
            throw std::invalid_argument("Hybrid GI needs an interior, detail 0 to 1 and no reference or repair");
        if ((settings.indirect == IndirectMode::IrradianceProbes || settings.indirect == IndirectMode::DDGI ||
             settings.indirect == IndirectMode::SplitRC) &&
            (settings.view == LightingView::Patches || settings.view >= LightingView::Reference || settings.repair))
            throw std::invalid_argument("Patch diagnostics, reference and repair require a surface cache");
        if (!settings.history || settings.history > 96 || !settings.rays || settings.rays > 64 ||
            settings.stillRays > 64 || !settings.bounces || settings.bounces > 4 ||
            !std::has_single_bit(settings.capacity) || settings.capacity < 16384 || settings.capacity > 524288)
            throw std::runtime_error("Invalid surface cache budgets");
        if (settings.view == LightingView::Ambient || settings.trace != r.lighting.trace ||
            settings.indirect != r.lighting.indirect || settings.repair != r.lighting.repair ||
            settings.giDiagnostic != r.lighting.giDiagnostic || settings.splitMerge != r.lighting.splitMerge ||
            settings.probeDensity != r.lighting.probeDensity ||
            (settings.view == LightingView::Reference) != (r.lighting.view == LightingView::Reference) ||
            settings.capacity != r.lighting.capacity || settings.quarterResolution != r.lighting.quarterResolution)
            r.cache.reset();
        if (r.tiles &&
            (settings.view != r.lighting.view || settings.indirect != r.lighting.indirect ||
             settings.probeDensity != r.lighting.probeDensity || settings.hybridDetail != r.lighting.hybridDetail ||
             settings.leafTransmission != r.lighting.leafTransmission ||
             settings.probeLevels != r.lighting.probeLevels || settings.probeScroll != r.lighting.probeScroll ||
             settings.probeRelocate != r.lighting.probeRelocate || settings.probeClassify != r.lighting.probeClassify ||
             settings.probeDirectional != r.lighting.probeDirectional || settings.probeRefine != r.lighting.probeRefine ||
             settings.probeRays != r.lighting.probeRays || settings.quarterResolution != r.lighting.quarterResolution ||
             settings.lamps != r.lighting.lamps || settings.emission != r.lighting.emission ||
             settings.sphereEmitters != r.lighting.sphereEmitters || settings.lights != r.lighting.lights ||
             settings.bounces != r.lighting.bounces))
            r.tiles->history.reset();
        r.lighting = settings;
    }

    void Renderer::SetLandscape(const NGIN::Scene::Landscape& edits)
    {
        auto& world = m_impl->tiles;
        if (!world || !world->settings.authored)
            throw std::runtime_error("Landscape edits require an authored streamed world");
        if (world->stream->SetLandscape(edits))
        {
            world->refresh = true;
            world->history.reset();
        }
    }

    auto Renderer::PickTree(const std::array<double, 3>& origin, const std::array<double, 3>& direction,
                            std::array<double, 3>& position) const -> std::uint64_t
    {
        return m_impl->tiles ? m_impl->tiles->stream->PickTree(origin, direction, position) : 0;
    }

    void Renderer::OpenWorld(const std::filesystem::path& kit, StreamConfig settings,
                             std::unique_ptr<TileProvider> stream, const Model& crown, const Model& blades,
                             const Geometry& geometry)
    {
        if (!stream || !settings.occluders)
            throw std::invalid_argument("A world needs a tile provider and occluders");
        auto next = std::make_unique<TileRenderer>(m_impl->device, kit, std::move(settings), std::move(stream), crown, blades);
        Load(geometry);
        m_impl->tiles = std::move(next);
    }

    auto Renderer::Streaming() const -> StreamStats
    {
        return m_impl->tiles ? m_impl->tiles->stats : StreamStats{};
    }

    auto Renderer::TriangleCount() const -> std::uint64_t
    {
        return m_impl->triangles;
    }

    auto Renderer::ShadowUpdates() const -> std::array<unsigned, 2>
    {
        return {m_impl->frames, m_impl->farUpdates};
    }

    auto Renderer::DetailDraws() const -> std::uint64_t
    {
        return m_impl->detailDraws;
    }

    void Renderer::Profile(bool enabled)
    {
        m_impl->profile = enabled;
    }

    auto Renderer::Timings() const -> std::span<const PassTiming>
    {
        return m_impl->passes;
    }

    auto Renderer::GeometryDraws() const -> std::uint64_t
    {
        return m_impl->geometryDraws + Streaming().draws;
    }

    void Renderer::Present(const Frame& frame, const G::AcquiredImage& image)
    {
        m_impl->Render(frame, image, {0, 0, image.desc.width, image.desc.height}, Access::Present);
    }

    void Renderer::Preview(const Frame& frame, const G::AcquiredImage& image, G::Rect region)
    {
        m_impl->Render(frame, image, region, Access::ColorAttachment);
    }

    namespace
    {
        auto DecodeHalf(unsigned bits) -> float
        {
            const unsigned exponent = (bits >> 10) & 31, fraction = bits & 1023;
            if (exponent == 31)
                throw std::runtime_error("Non-finite pixel in HDR capture");
            const auto v = exponent ? std::ldexp(float(1024 + fraction), int(exponent) - 25)
                                    : std::ldexp(float(fraction), -24);
            return bits & 32768 ? -v : v;
        }

        void WriteLinear(G::Device& gpu, G::Buffer source, unsigned width, unsigned height, unsigned pitch,
                         const std::filesystem::path& file)
        {
            std::ofstream out(file, std::ios::binary);
            out.exceptions(std::ios::badbit | std::ios::failbit);
            out << "PF\n" << width << " " << height << "\n"
                << (std::endian::native == std::endian::little ? "-1.0\n" : "1.0\n");
            std::vector<std::uint16_t> half(width * 4);
            std::vector<float> row(width * 3);
            // Portable Float Map rows run bottom to top.
            for (unsigned y = height; y > 0; --y)
            {
                Check(gpu.Read(source, std::uint64_t(y - 1) * pitch, std::as_writable_bytes(std::span(half))));
                for (unsigned x = 0; x < width; ++x)
                    for (unsigned k = 0; k < 3; ++k)
                        row[x * 3 + k] = DecodeHalf(half[x * 4 + k]);
                out.write(reinterpret_cast<const char*>(row.data()), row.size() * sizeof(float));
            }
            out.close();
        }
    }

    auto Renderer::Capture(const Frame& frame, unsigned width, unsigned height, const std::filesystem::path& hdr) -> Image
    {
        auto& gpu = m_impl->device;
        Storage temporary(gpu);
        G::TextureDesc desc{width, height, Format::RGBA8, "Meadow capture"};
        auto image = temporary.Keep(gpu.CreateTexture(desc));
        const auto pitch = (width * 4 + 255) & ~255u;
        auto pixels =
            temporary.Keep(gpu.CreateBuffer({std::uint64_t(pitch) * height, Memory::Readback, "Meadow readback"}));
        G::Buffer linear{};
        const auto rasterWidth = NGIN::Renderer::RenderSize(width, m_impl->aa);
        const auto rasterHeight = NGIN::Renderer::RenderSize(height, m_impl->aa);
        const unsigned linearPitch = (rasterWidth * 8 + 255) & ~255u;
        if (!hdr.empty())
            linear = temporary.Keep(gpu.CreateBuffer({std::uint64_t(linearPitch) * rasterHeight, Memory::Readback,
                                                      "Linear capture"}));
        m_impl->Render(frame, {image, desc, Access::Undefined}, {0, 0, width, height}, Access::CopySource, pixels,
                       pitch, linear, linearPitch);
        Drain();
        if (linear.device)
            WriteLinear(gpu, linear, rasterWidth, rasterHeight, linearPitch, hdr);
        Image result{width, height, {}};
        result.rgba.resize(std::size_t(width) * height * 4);
        auto bytes = std::as_writable_bytes(std::span(result.rgba));
        if (pitch == width * 4)
            Check(gpu.Read(pixels, 0, bytes));
        else
            for (unsigned y = 0; y < height; ++y)
                Check(gpu.Read(pixels, std::uint64_t(y) * pitch, bytes.subspan(std::size_t(y) * width * 4, width * 4)));
        return result;
    }
} // namespace NGIN::Renderer::Terrain
