#include "Renderer.hpp"
#include "DiagnosticCapture.hpp"
#include "Geometry.hpp"
#include "SurfaceTile.hpp"
#include "Probes.hpp"
#include "Stream.hpp"

#include <NGIN/RenderGraph/RenderGraph.hpp>
#include <NGIN/Renderer/Visibility.hpp>
#include <NGIN/ShaderCompiler/Graphics.hpp>
#include <NGIN/Time/MonotonicClock.hpp>
#include <iostream>
#include <optional>

namespace NGIN::ShaderCompiler
{
    auto WoodlandShaders() noexcept -> std::span<const Shader>;
}

namespace NGIN::Renderer::Woodland
{
    namespace RG = NGIN::RenderGraph;
    namespace SC = NGIN::ShaderCompiler;
    using namespace NGIN::Graphics;

    namespace
    {
        struct Row
        {
            Vec3 xyz;
            float w;
        };
        struct View
        {
            Row eyeTime, forwardTan, rightAspect, upGroups, sunShadow, lightRight, lightUp;
            float width, height, sunlight, wind;
            AmberLight amber;
            std::array<Row, 32> lamps;
            std::array<float, 4> shadowCenters;
            Row brush;
            std::array<float, 4> temporal{};
            std::array<float, 4> region{1, 1, 0, 0};
            std::array<unsigned, 4> pages{};
        };
        static_assert(sizeof(View) == 736 && sizeof(Sprite) == 32 && sizeof(Glyph) == 32);
        constexpr unsigned CameraBytes = 2 * sizeof(View);
        constexpr unsigned SpriteCapacity = 320, HudCapacity = 1024;
        constexpr unsigned SpriteBytes = SpriteCapacity * sizeof(Sprite), HudBytes = HudCapacity * sizeof(Glyph);
        constexpr unsigned CellBytes = Stream::Pages * sizeof(Group);

        auto Continuous(const View& a, const View& b) -> bool
        {
            const auto dot = [](Vec3 u, Vec3 v) { return u.x*v.x + u.y*v.y + u.z*v.z; };
            const auto delta = b.eyeTime.xyz - a.eyeTime.xyz;
            const float dt = b.eyeTime.w - a.eyeTime.w;
            return dt >= 0 && dt < .125f && dot(delta,delta) < 4 &&
                   dot(a.forwardTan.xyz,b.forwardTan.xyz) > .92f && std::abs(a.forwardTan.w - b.forwardTan.w) < .06f &&
                   a.sunShadow.w == b.sunShadow.w && a.sunlight == b.sunlight && a.wind == b.wind;
        }

        // Eight centred Halton(2,3) samples. Stored in twice-pixel units
        // for the translation from a raster offset to NDC.
        constexpr std::array<float,8> JitterX{.109375f,-.390625f,.609375f,-.640625f,.359375f,-.140625f,.859375f,-.765625f};
        constexpr std::array<float,8> JitterY{-1.f/3,1.f/3,-7.f/9,-1.f/9,5.f/9,-5.f/9,1.f/9,7.f/9};

        auto MakeView(const Frame &frame, float width, float height, unsigned groups, unsigned shadowSize) -> View
        {
            const Vec3 top{0, 1, 0};
            const auto right = Unit(Cross(frame.forward, top));
            const auto sun = Unit(Vec3{-.39f, .37f + .36f * frame.sunlight, -.82f});
            const auto lightRight = Unit(Cross(top, sun));
            const auto lightUp = Cross(sun, lightRight);
            const auto snap = [&](Vec3 axis, float span) {
                const auto p = frame.eye;
                const float along = axis.x * p.x + axis.y * p.y + axis.z * p.z;
                const float step = span * float(shadowSize / 16) / float(shadowSize);
                return std::round(along / step) * step;
            };
            const auto projectile = !frame.sprites.empty() && frame.sprites.front().kind == 1;
            // RGB8 remains exactly representable in the RGBA32F light table.
            std::array<Row, 32> lamps;
            for (unsigned i = 0; i < lamps.size(); ++i)
                lamps[i] = {frame.lamps[i].position, float(Pack(frame.lamps[i].tint))};
            return {{frame.eye, frame.seconds},
                    {frame.forward, frame.fov},
                    {right, width / height},
                    {Cross(right, frame.forward), float(groups)},
                    {sun, frame.shadows ? 1.f : 0.f},
                    {lightRight, 2.f / 88},
                    {lightUp, 2.f / 18},
                    width,
                    height,
                    frame.sunlight,
                    frame.wind,
                    frame.amber,
                    lamps,
                    {snap(lightRight, 88), snap(lightUp, 88), snap(lightRight, 18), snap(lightUp, 18)},
                    {projectile ? frame.sprites.front().position : Vec3{}, projectile ? 1.f : 0.f}};
        }

        // Destroying handles after recording is safe. Every submitted list
        // independently pins its resources through native queue completion.
        struct Storage
        {
            Device &device;
            NGIN::Containers::Vector<ResourceHandle> handles;

            template <class T> auto Keep(Result<T> result) -> T
            {
                const auto handle = Require(std::move(result));
                handles.PushBack(handle);
                return handle;
            }

            void Clear()
            {
                for (auto handle : handles)
                    static_cast<void>(device.Destroy(handle));
                handles.Clear();
            }
            ~Storage() { Clear(); }
        };

        struct Slot
        {
            Buffer upload, pageUpload, view, visible, arguments, count, sprites, hud, bounds;
            std::array<Buffer, 2> casterArgs, casterCounts;
            std::optional<QueuePoint> done;
            QueuePoint boundsReady;
            Access countState = Access::Undefined;
            std::unique_ptr<NGIN::Renderer::DepthPyramid> pyramid;
            bool built{};
        };

        struct Counters
        {
            DispatchMeshArguments dispatch{0, 1, 1};
            unsigned hidden{};
        };
        static_assert(sizeof(Counters) == 16);

        constexpr Binding Linear{.filter = Filter::Linear};
        constexpr std::array geometry{BindingLayout{0, BindingType::ReadBuffer, sizeof(View)},
                                      BindingLayout{1, BindingType::ReadBuffer, sizeof(PackedVertex)}};
        constexpr std::array quads{geometry[0], BindingLayout{1, BindingType::ReadBuffer, sizeof(Sprite)}};
        constexpr BindingLayout shadowRead{2, BindingType::SampledTexture};
    }

    struct Renderer::Impl
    {
        Device &device;
        Storage owned, targets, scene;
        Buffer mesh, woods, understory, indices, blockers, probes;
        std::array<Texture, FoliageTile::Levels> leaves, materialsTile;
        bool useProbes{};
        std::uint64_t probeBakeNs{};
        NGIN::Memory::Scoped<Stream> stream;
        // One declared destination, populated during scene load. The draw
        // commands, static index data and frame slots are shared by both views.
        struct CutView
        {
            Buffer mesh, woods, understory, probes;
            NGIN::Memory::Scoped<Stream> stream;
        };
        std::optional<CutView> destination;
        Residency traversal{};

        void SwapDestination()
        {
            std::swap(mesh, destination->mesh);
            std::swap(woods, destination->woods);
            std::swap(understory, destination->understory);
            std::swap(probes, destination->probes);
            std::swap(stream, destination->stream);
        }

        static void Accumulate(Residency& total, const Residency& part)
        {
            total.missed += part.missed;
            total.stale += part.stale;
            total.totalBytes += part.totalBytes;
            total.peakUpload = std::max(total.peakUpload, part.peakUpload);
            total.peakPending = std::max(total.peakPending, part.peakPending);
            total.peakActive = std::max(total.peakActive, part.peakActive);
            total.maxRequestFrames = std::max(total.maxRequestFrames, part.maxRequestFrames);
        }
        unsigned streamWorkers = Stream::Workers;
        bool frozen{};
        std::array<Slot, 3> slots;
        std::uint32_t frameNumber{}, groupCount{}, solidCount{}, shadowSize;
        unsigned maxVisible{}, landmarkVertices{};
        bool requestMesh{}, meshPath{}, hiz{}, taa{};
        std::optional<View> previousView;
        unsigned jitter{};
        unsigned blockerCount{};
        std::uint32_t width{}, height{}, pitch{};
        bool rendered = false;
        // Detail morphing depends on horizontal camera position, even in still air.
        struct ShadowKey
        {
            std::array<float, 4> centers;
            std::array<float, 3> origin;
            float sunlight;
            bool enabled, culling, wind;
            auto operator==(const ShadowKey &) const -> bool = default;
        };
        std::optional<ShadowKey> previousShadow;
        Format format{};
        Pipeline cull, compactDraws, compactMesh, lit, sky, sprite, display, hud, glow, blur, meshCull{}, meshLit{}, prepass{};
        Pipeline temporal, cluster, water;
        std::array<Texture, 2> motion, history;
        Texture horizontal, bloom;
        std::array<Pipeline, 2> shadows;
        std::array<Texture, 2> shadowMaps;
        Texture radiance, depth, capture, lightGrid, reflected;
        Buffer pixels;
        bool diagnostics{}, captureLayers{}, haveLayers{};
        Texture hitSurface;
        Buffer layerReadback;
        Access hitState{Access::Undefined};
        unsigned layerPitch{};
        NGIN::Containers::Vector<NGIN::UInt64> owners;
        NGIN::UInt64 woodland{};

        auto Create(PipelineDesc desc) -> Pipeline
        {
            Require(SC::ValidatePipeline(desc, device.Info().api, SC::WoodlandShaders()));
            return owned.Keep(device.CreatePipeline(desc));
        }

        auto Shader(std::string_view name) const -> std::span<const std::byte>
        {
            const auto shaderFormat = SC::FormatFor(device.Info().api);
            return SC::FindShader(name, shaderFormat, SC::WoodlandShaders());
        }

        auto Upload(CommandRecorder &cmd, std::span<const std::byte> bytes, Access access, const char *name,
                    unsigned extra = 0) -> Buffer
        {
            const auto staging = Require(device.CreateBuffer({bytes.size(), G::Memory::Upload, name}));
            const auto gpu = scene.Keep(device.CreateBuffer({bytes.size() + extra, G::Memory::Device, name}));
            Require(device.Write(staging, 0, bytes));
            Require(cmd.Barrier(gpu, Access::Undefined, Access::CopyDest));
            Require(cmd.CopyBuffer(staging, 0, gpu, 0, bytes.size()));
            Require(cmd.Barrier(gpu, Access::CopyDest, access));
            Require(device.Destroy(staging));
            return gpu;
        }

        void Load(const Geometry &data, bool bake, std::optional<Vec3> firstCut)
        {
            const auto total = data.groups.Size() + (data.wilderness ? Stream::Pages : 0u);
            if (!data.groups.Size() || total > device.Info().maxDrawCount)
                throw std::runtime_error("Mesh exceeds the device's indirect draw capacity");
            previousShadow.reset();
            previousView.reset();
            traversal = {};
            destination.reset();
            scene.Clear();
            groupCount = unsigned(total);
            solidCount = unsigned(data.vertices.Size());
            landmarkVertices = data.landmarkVertices;
            if (diagnostics)
            {
                if (!data.woodland || data.owners.Size() * 3 != solidCount)
                    throw std::runtime_error("Forest diagnostics require scene object ownership");
                owners = data.owners;
                woodland = data.woodland;
            }
            const auto& info = device.Info();
            // Four 32-triangle meshlets per reserved X coordinate. The extra
            // dispatch dimension keeps large streamed views within the per-axis limit.
            auto blocks = [](unsigned vertices) { return (vertices + 383) / 384; };
            unsigned capacity = 0;
            for (const auto& group : data.groups) capacity += blocks(group.count);
            if (data.wilderness)
                capacity += Stream::FarPages * blocks(Stream::FarCapacity) + Stream::NearPages * blocks(Stream::NearCapacity) +
                            Stream::HorizonPages * blocks(Stream::HorizonCapacity);
            meshPath = meshLit.device &&
                       capacity <= info.meshLimits.maxGroups[0] && info.meshLimits.maxGroups[1] >= 4 &&
                       capacity <= info.meshLimits.maxTotalGroups / 4 &&
                       capacity <= info.maxDrawCount;
            maxVisible = meshPath ? capacity : groupCount;
            if (meshPath)
            {
                for (unsigned i = 0; i < solidCount; ++i)
                    if (data.indices[i] != i)
                        throw std::runtime_error("Mesh dispatch requires packed triangle corners");
                std::cout << "Native mesh pipeline, " << capacity * 4 << " meshlets maximum\n";
            }
            else if (requestMesh) std::cout << "Mesh pipeline unavailable, using indexed draws\n";
            std::cout << solidCount / 3 << " core triangles, " << data.groups.Size() << " core clusters\n";
            auto cmd = Require(device.Record(Queue::Graphics, "World upload"));
            useProbes = bake;
            if (firstCut && data.wilderness)
            {
                const auto bytes = (std::uint64_t(Stream::Vertices) + solidCount + 9) * sizeof(PackedVertex) +
                                   (bake ? sizeof(Probe) * ProbePage::Offset(Stream::FarPages) : 0);
                const auto budget = device.Budget();
                const auto cap = budget.available ? std::min<std::uint64_t>(6ull << 30, budget.budget / 5 * 4) : 6ull << 30;
                // Allow space for both views, the expanded index buffer and frame targets.
                if (budget.usage + 2 * bytes + (1ull << 30) <= cap)
                {
                    destination.emplace();
                    traversal.preparedBytes = bytes;
                }
                else std::cout << "Insufficient budget to prepare camera cut\n";
            }
            probeBakeNs = 0;
            if (useProbes)
            {
                const auto started = NGIN::Time::MonotonicClock::Now().ToNanoseconds();
                auto field = BakeProbes(std::span(data.vertices).first(solidCount - landmarkVertices));
                if (data.wilderness)
                {
                    // Unpublished slots must reject lookups, including after a camera cut.
                    field.Reserve(ProbePage::Offset(Stream::FarPages));
                    while (field.Size() < ProbePage::Offset(Stream::FarPages)) field.PushBack(Probe{});
                }
                probeBakeNs = NGIN::Time::MonotonicClock::Now().ToNanoseconds() - started;
                probes = Upload(cmd, std::as_bytes(std::span(field)), Access::VertexRead, "Forest irradiance");
                if (destination)
                    destination->probes = Upload(cmd, std::as_bytes(std::span(field)), Access::VertexRead, "Cut irradiance");
            }
            else
            {
                const Probe empty{{}, 1};
                probes = Upload(cmd, std::as_bytes(std::span(&empty,1)), Access::VertexRead, "Open sky");
                if (destination) destination->probes = probes;
            }
            if (hiz)
            {
                // Only solid, immobile surfaces in the current core. Never
                // substitute a bounding box for a crown or animated foliage.
                NGIN::Containers::Vector<unsigned> opaque;
                opaque.Reserve(data.indices.Size() / 2);
                for (unsigned i = 0; i < solidCount; i += 3)
                {
                    const auto material = data.vertices[data.indices[i]].material;
                    if (material == 2 || material == 3 || material == 5 || material == 12 || material == 13 ||
                        material == 16 || material == 17 || (material & Detail)) continue;
                    for (unsigned j = 0; j < 3; ++j) opaque.PushBack(data.indices[i + j]);
                }
                blockerCount = unsigned(opaque.Size());
                if (!blockerCount) throw std::runtime_error("No opaque depth seed available");
                blockers = Upload(cmd, std::as_bytes(std::span(opaque)), Access::IndexRead, "Static occluders");
            }
            NGIN::Containers::Vector<PackedVertex> compact;
            compact.Reserve(data.vertices.Size());
            for (const auto& vertex : data.vertices) compact.PushBack(PackedVertex(vertex));
            mesh = Upload(cmd, std::as_bytes(std::span(compact)), Access::VertexRead, "Scene geometry",
                          data.wilderness ? (Stream::HorizonVertices + 9) * sizeof(PackedVertex) : 0);
            const auto arena = [&](unsigned size, const char* name) {
                auto buffer = scene.Keep(device.CreateBuffer({(data.wilderness ? size : 1u) * sizeof(PackedVertex), G::Memory::Device, name}));
                Require(cmd.Barrier(buffer, Access::Undefined, Access::VertexRead));
                return buffer;
            };
            woods = arena(Stream::FarVertices, "Canopy and ground");
            understory = arena(Stream::NearVertices, "Understory and twigs");
            stream = {};
            if (data.wilderness)
            {
                // Preserve the nine helper indices for the fullscreen triangle and
                // sprites. Leave matching padding in the vertex arena.
                const auto offset = unsigned(data.indices.Size());
                stream = NGIN::Memory::MakeScoped<Stream>(offset, data.generate, data.landscape, useProbes, streamWorkers);
                if (destination)
                {
                    destination->mesh = Upload(cmd, std::as_bytes(std::span(compact)), Access::VertexRead, "Cut geometry",
                                               (Stream::HorizonVertices + 9) * sizeof(PackedVertex));
                    destination->woods = arena(Stream::FarVertices, "Cut canopy");
                    destination->understory = arena(Stream::NearVertices, "Cut understory");
                    destination->stream = NGIN::Memory::MakeScoped<Stream>(offset, data.generate, data.landscape, useProbes, streamWorkers);
                }
                NGIN::Containers::Vector<unsigned> expanded;
                expanded.Reserve(offset + Stream::Vertices);
                for (auto index : data.indices) expanded.PushBack(index);
                for (unsigned i = 0; i < Stream::Vertices; ++i) expanded.PushBack(offset + i);
                indices = Upload(cmd, std::as_bytes(std::span(expanded)), Access::IndexRead, "World indices");
            }
            else indices = Upload(cmd, std::as_bytes(std::span(data.indices)), Access::IndexRead, "Scene indices");
            for (auto &frame : slots)
            {
                frame.bounds = Upload(cmd, std::as_bytes(std::span(data.groups)), Access::ComputeRead,
                                      "Cluster bounds", stream ? CellBytes : 0);
                frame.visible = scene.Keep(device.CreateBuffer({groupCount * 4ull, G::Memory::Device, "Cluster lengths"}));
                frame.arguments = scene.Keep(device.CreateBuffer(
                    {maxVisible * (meshPath ? 8 : sizeof(DrawIndexedArguments)), G::Memory::Device, "Compacted draws"}));
                frame.count = scene.Keep(device.CreateBuffer({sizeof(Counters), G::Memory::Device, "Visibility counters"}));
                for (auto& arguments : frame.casterArgs)
                    arguments = scene.Keep(device.CreateBuffer(
                        {groupCount * sizeof(DrawIndexedArguments), G::Memory::Device, "Shadow casters"}));
                for (auto& count : frame.casterCounts)
                    count = scene.Keep(device.CreateBuffer({4, G::Memory::Device, "Caster count"}));
                frame.countState = Access::Undefined;
            }
            const auto uploaded = Require(device.Submit(Require(cmd.Close())));
            for (auto& frame : slots) frame.boundsReady = uploaded;
            if (destination)
            {
                SwapDestination();
                UpdateStream(*firstCut, slots.front());
                SwapDestination();
            }
        }

        void UpdateStream(Vec3 eye, Slot& slot)
        {
            // Restart or an explicit camera cut can skip the guard band.
            // Treat it like scene load, never draw a partially filled horizon.
            if (stream->Cut(eye))
            {
                Accumulate(traversal, stream->Stats());
                if (destination && !traversal.preparedCuts && !destination->stream->Cut(eye))
                {
                    SwapDestination();
                    ++traversal.preparedCuts;
                    previousShadow.reset();
                }
                else
                {
                    ++traversal.coldCuts;
                    stream = NGIN::Memory::MakeScoped<Stream>(solidCount + 9, stream->Generator(), stream->Landscape(), useProbes, streamWorkers);
                }
            }
            // Ready pages share a fenced upload buffer. Record the copies only
            // after the last write, because a recorded source is pinned.
            struct Region
            {
                Buffer target;
                std::size_t source, destination, length;
            };
            struct Transfer
            {
                Impl& renderer;
                Buffer staging;
                bool startup;
                std::array<Region, Stream::UploadLimit * 2> regions{};
                std::size_t count{}, cursor{};
                std::optional<CommandRecorder> recording;
            } transfer{*this, slot.pageUpload, stream->Starting()};
            const auto copy = [](void* data, unsigned first, std::span<const PackedVertex> vertices, const ProbePage* page) {
                auto& transfer = *static_cast<Transfer*>(data);
                auto& renderer = transfer.renderer;
                auto& device = renderer.device;
                if (!transfer.recording)
                {
                    transfer.recording.emplace(Require(device.Record(Queue::Graphics, "Forest page upload")));
                    for (auto buffer : {renderer.mesh, renderer.woods, renderer.understory})
                        Require(transfer.recording->Barrier(buffer, Access::VertexRead, Access::CopyDest));
                    if (renderer.useProbes)
                        Require(transfer.recording->Barrier(renderer.probes, Access::VertexRead, Access::CopyDest));
                }
                const auto bytes = std::as_bytes(vertices);
                const auto length = bytes.size() + (page ? sizeof(*page) : 0);
                const auto upload = transfer.startup
                    ? Require(device.CreateBuffer({length, G::Memory::Upload, "Initial forest page"}))
                    : transfer.staging;
                const auto at = transfer.startup ? 0 : transfer.cursor;
                Require(device.Write(upload, at, bytes));
                if (page) Require(device.Write(upload, at + bytes.size(), std::as_bytes(std::span(page->samples))));
                const auto enqueue = [&](Buffer target, std::size_t offset, std::size_t source, std::size_t size) {
                    if (transfer.startup)
                        Require(transfer.recording->CopyBuffer(upload, source, target, offset, size));
                    else
                        transfer.regions.at(transfer.count++) = {target, at + source, offset, size};
                };
                const unsigned treesAt = renderer.solidCount + 9 + Stream::HorizonVertices;
                const unsigned detailAt = treesAt + Stream::FarVertices;
                const Buffer target = first >= detailAt ? renderer.understory : first >= treesAt ? renderer.woods : renderer.mesh;
                const unsigned base = first >= detailAt ? detailAt : first >= treesAt ? treesAt : 0;
                enqueue(target, (first - base) * sizeof(PackedVertex), 0, bytes.size());
                if (page)
                {
                    const auto slot = (first - treesAt) / Stream::FarCapacity;
                    const auto offset = sizeof(Probe) * ProbePage::Offset(slot);
                    enqueue(renderer.probes, offset, bytes.size(), sizeof(*page));
                }
                if (transfer.startup) Require(device.Destroy(upload));
                else transfer.cursor += length;
            };
            if (stream->Update(eye, copy, &transfer)) previousShadow.reset();
            if (transfer.recording)
            {
                for (const auto& region : std::span(transfer.regions).first(transfer.count))
                    Require(transfer.recording->CopyBuffer(slot.pageUpload, region.source, region.target,
                                                           region.destination, region.length));
                for (auto buffer : {mesh, woods, understory})
                    Require(transfer.recording->Barrier(buffer, Access::CopyDest, Access::VertexRead));
                if (useProbes) Require(transfer.recording->Barrier(probes, Access::CopyDest, Access::VertexRead));
                Require(device.Submit(Require(transfer.recording->Close())));
            }
        }

        void LoadTile(auto& tile, const auto& masks, const char* name)
        {
            constexpr auto side = FoliageTile::Side;
            const auto levels = Require(device.CreateTextureSet({side, side, Format::RGBA8, name},
                                                                 FoliageTile::Levels));
            auto cmd = Require(device.Record(Queue::Graphics, name));
            for (unsigned i = 0; i < levels.size(); ++i)
            {
                const auto texture = tile[i] = levels[i];
                owned.handles.PushBack(texture);
                const auto length = side >> i;
                const auto pitch = (length * 4 + 255) & ~255u;
                const auto staging = Require(device.CreateBuffer({pitch * length, G::Memory::Upload, name}));
                const auto bytes = std::as_bytes(std::span(masks[i]));
                if (pitch == length * 4) Require(device.Write(staging, 0, bytes));
                else
                    for (unsigned row = 0; row < length; ++row)
                        Require(device.Write(staging, row * pitch, bytes.subspan(row * length * 4, length * 4)));
                Require(cmd.Barrier(texture, Access::Undefined, Access::CopyDest));
                Require(cmd.CopyTexture(texture, staging, pitch, true));
                Require(cmd.Barrier(texture, Access::CopyDest, Access::FragmentRead));
                Require(device.Destroy(staging));
            }
            Require(device.Submit(Require(cmd.Close())));
        }

        Impl(Device &gpu, unsigned size, bool useMesh, bool useHiZ, bool useTaa, bool diagnostic)
            : device(gpu), owned{gpu, {}}, targets{gpu, {}}, scene{gpu, {}}, shadowSize(size),
              requestMesh(useMesh), hiz(useHiZ), taa(useTaa || diagnostic), diagnostics(diagnostic)
        {
            for (auto &frame : slots)
            {
                frame.pageUpload = owned.Keep(
                    device.CreateBuffer({Stream::ByteLimit, G::Memory::Upload, "Forest streaming staging"}));
                frame.upload = owned.Keep(
                    device.CreateBuffer({CameraBytes + sizeof(Counters) + SpriteBytes + HudBytes + CellBytes,
                                         G::Memory::Upload, "Frame staging"}));
                frame.view = owned.Keep(device.CreateBuffer({CameraBytes, G::Memory::Device, "View"}));
                frame.sprites = owned.Keep(device.CreateBuffer({SpriteBytes, G::Memory::Device, "Impostors"}));
                frame.hud = owned.Keep(device.CreateBuffer({HudBytes, G::Memory::Device, "HUD instances"}));
            }
            LoadTile(leaves, FoliageTile{}, "Woodland cutouts");
            LoadTile(materialsTile, SurfaceTile{}, "Bark, moss and litter");
            const std::array cullLayout{geometry[0], BindingLayout{1, BindingType::ReadBuffer, sizeof(Group)},
                                        BindingLayout{2, BindingType::WriteBuffer, 4},
                                        BindingLayout{3, BindingType::WriteBuffer, 4},
                                        BindingLayout{4, BindingType::WriteBuffer, 4},
                                        BindingLayout{5, BindingType::WriteBuffer, 4},
                                        BindingLayout{6, BindingType::WriteBuffer, 4},
                                        BindingLayout{7, BindingType::WriteBuffer, 4},
                                        BindingLayout{8, BindingType::ReadBuffer, 4},
                                        BindingLayout{9, BindingType::ReadBuffer, 4}};
            const auto cullBindings = std::span(cullLayout).first(hiz ? 10 : 8);
            cull = Create({.compute = Shader(hiz ? "DepthCull.cs" : "Cull.cs"), .bindings = cullBindings,
                           .label = "Forest culling"});
            const std::array compactLayout{geometry[0], cullLayout[1], BindingLayout{2, BindingType::ReadBuffer, 4},
                                           BindingLayout{3, BindingType::WriteBuffer, 4}};
            compactDraws = Create({.compute = Shader("Compact.cs"), .bindings = compactLayout,
                                   .label = "Compact indexed draws"});
            if (requestMesh)
                compactMesh = Create({.compute = Shader("CompactMesh.cs"), .bindings = compactLayout,
                                      .label = "Compact mesh dispatches"});
            if (hiz)
                prepass = Create({.vertex = Shader("Occluders.vs"),
                                  .bindings = geometry,
                                  .colorFormat = Format::NoColor,
                                  .label = "Static occluder depth",
                                  .depth = DepthMode::GreaterEqual});
            constexpr BindingLayout mask{6, BindingType::SampledTexture}, foliageSampler{7, BindingType::Sampler};
            constexpr BindingLayout forest{9, BindingType::ReadBuffer, sizeof(PackedVertex)};
            constexpr BindingLayout herbs{10, BindingType::ReadBuffer, sizeof(PackedVertex)};
            constexpr std::array coverage{geometry[0], geometry[1], mask, foliageSampler, forest, herbs};
            for (int i = 0; i < 2; ++i)
                shadows[i] = Create({.vertex = Shader(i ? "Contact.vs" : "Shadow.vs"),
                                     .fragment = Shader("Shadow.ps"),
                                     .bindings = coverage,
                                     .colorFormat = Format::NoColor,
                                     .label = i ? "Local sun depth" : "Distant sun depth",
                                     .depth = DepthMode::LessEqual, .maskedDepth = true});
            constexpr BindingLayout surface{8, BindingType::SampledTexture};
            constexpr BindingLayout lights{11, BindingType::SampledTexture};
            const std::array bins{geometry[0], BindingLayout{1, BindingType::StorageTexture, 0, 1, Format::RGBA32Float}};
            cluster = Create({.compute = Shader("Lights.cs"), .bindings = bins, .label = "Cluster lights"});
            const std::array materials{geometry[0], geometry[1], shadowRead,
                                       BindingLayout{3, BindingType::SampledTexture},
                                       BindingLayout{5, BindingType::ReadBuffer, sizeof(Probe)}, mask, foliageSampler, surface, forest, herbs, lights};
            const std::array motionTarget{ColorTarget{Format::RGBA16Float}, ColorTarget{Format::RGBA32Float}};
            const auto extra = std::span(motionTarget).first(diagnostics ? 2 : taa ? 1 : 0);
            const auto fragment = Shader(diagnostics ? "Diagnostic.ps" : taa ? "Motion.ps" : "Forest.ps");
            lit = Create({.vertex = Shader(diagnostics ? "Diagnostic.vs" : taa ? "Motion.vs" : "Forest.vs"),
                          .fragment = fragment,
                          .bindings = materials,
                          .colorFormat = Format::RGBA16Float,
                          .label = "Canopy",
                          .depth = DepthMode::GreaterEqual,
                          .additionalColors = extra});
            const auto& info = device.Info();
            if (requestMesh && info.meshShaders && info.maxMeshVertices >= 96 && info.maxMeshPrimitives >= 32 &&
                info.meshLimits.maxSize[0] >= 32 && info.meshLimits.maxInvocations >= 32)
            {
                meshCull = Create({.compute = Shader(hiz ? "DepthMeshCull.cs" : "MeshCull.cs"),
                                   .bindings = cullBindings, .label = "Meshlet expansion"});
                const std::array layout{materials[0], materials[1], materials[2], materials[3],
                                        BindingLayout{4, BindingType::ReadBuffer, 4}, materials[4], mask, foliageSampler, surface, forest, herbs, lights};
                meshLit = Create({.fragment = fragment,
                                  .bindings = layout,
                                  .colorFormat = Format::RGBA16Float,
                                  .label = "Canopy meshlets",
                                  .depth = DepthMode::GreaterEqual,
                                  .mesh = Shader(diagnostics ? "Diagnostic.ms" : taa ? "Motion.ms" : "Forest.ms"),
                                  .additionalColors = extra});
            }
            if (taa)
            {
                const std::array layout{BindingLayout{0, BindingType::SampledTexture},
                                        BindingLayout{1, BindingType::SampledTexture},
                                        BindingLayout{2, BindingType::SampledTexture},
                                        BindingLayout{3, BindingType::SampledTexture},
                                        BindingLayout{4, BindingType::Sampler}};
                temporal = Create({.vertex = Shader("Display.vs"),
                                   .fragment = Shader("Temporal.ps"),
                                   .bindings = layout,
                                   .colorFormat = Format::RGBA16Float,
                                   .label = "Temporal resolve"});
            }
            const std::array river{geometry[0], BindingLayout{1, BindingType::SampledTexture},
                                   BindingLayout{2, BindingType::SampledTexture}, BindingLayout{3, BindingType::Sampler}};
            water = Create({.vertex = Shader("Water.vs"), .fragment = Shader("Water.ps"),
                            .bindings = river, .colorFormat = Format::RGBA16Float, .label = "Water reflections"});
            sky = Create({.vertex = Shader("Sky.vs"),
                          .fragment = Shader("Sky.ps"),
                          .bindings = std::span(geometry).first(1),
                          .colorFormat = Format::RGBA16Float,
                          .label = "Atmosphere",
                          .depth = DepthMode::GreaterEqual});
            sprite = Create({.vertex = Shader("Sprite.vs"),
                             .fragment = Shader("Sprite.ps"),
                             .bindings = quads,
                             .colorFormat = Format::RGBA16Float,
                             .premultipliedAlpha = true,
                             .label = "Fireflies and projectiles",
                             .depth = DepthMode::GreaterEqual});
            const std::array filter{BindingLayout{0, BindingType::SampledTexture},
                                    BindingLayout{1, BindingType::Sampler}};
            glow = Create({.vertex = Shader("Display.vs"),
                           .fragment = Shader("Glow.ps"),
                           .bindings = filter,
                           .colorFormat = Format::RGBA16Float,
                           .label = "Bloom prefilter"});
            blur = Create({.vertex = Shader("Display.vs"),
                           .fragment = Shader("Blur.ps"),
                           .bindings = filter,
                           .colorFormat = Format::RGBA16Float,
                           .label = "Bloom vertical"});
        }

        void Resize(std::uint32_t w, std::uint32_t h, Format output, bool offscreen)
        {
            if (width == w && height == h && output == format && offscreen == bool(capture.device)) return;
            targets.Clear();
            if (!width || format != output)
            {
                const bool scRgb = output == Format::RGBA16Float;
                hud = Create({.vertex = Shader(scRgb ? "HudHdr.vs" : "Hud.vs"),
                              .fragment = Shader("Hud.ps"),
                              .bindings = quads,
                              .colorFormat = output,
                              .premultipliedAlpha = true,
                              .label = "Field guide"});
                const std::array layout{BindingLayout{0, BindingType::SampledTexture},
                                        BindingLayout{1, BindingType::SampledTexture},
                                        BindingLayout{2, BindingType::Sampler},
                                        BindingLayout{3, BindingType::SampledTexture},
                                        BindingLayout{4, BindingType::ReadBuffer, sizeof(View)}};
                const auto transform = scRgb ? (taa ? "DisplayTemporalHdr.ps" : "DisplayHdr.ps")
                                              : (taa ? "DisplayTemporal.ps" : "Display.ps");
                display = Create({.vertex = Shader("Region.vs"),
                                  .fragment = Shader(transform),
                                  .bindings = layout,
                                  .colorFormat = output,
                                  .label = "Forest display"});
            }
            format = output;
            width = w;
            height = h;
            pitch = (w * (output == Format::RGBA16Float ? 8 : 4) + 255) & ~255u;
            rendered = false;
            previousView.reset();
            if (hiz)
                for (auto& slot : slots)
                {
                    slot.pyramid = Require(NGIN::Renderer::DepthPyramid::Create(device, w, h));
                    slot.built = false;
                }
            const auto texture = [&](std::uint32_t x, std::uint32_t y, Format type, const char *label) {
                return targets.Keep(device.CreateTexture({x, y, type, label}));
            };
            const auto pair = [&](std::uint32_t x, std::uint32_t y, Format type, const char *label) {
                auto layers = Require(device.CreateTextureSet({x, y, type, label}, 1, 2));
                for (auto handle : layers) targets.handles.PushBack(handle);
                return std::array{layers.at(0), layers.at(1)};
            };
            shadowMaps = pair(shadowSize, shadowSize, Format::D32Float, "Sun cascades");
            if (taa)
            {
                motion = pair(w, h, Format::RGBA16Float, "Motion and linear depths");
                history = pair(w, h, Format::RGBA16Float, "Lighting history");
            }
            radiance = texture(w, h, Format::RGBA16Float, "HDR lighting");
            reflected = texture(w, h, Format::RGBA16Float, "Reflected lighting");
            lightGrid = targets.Keep(device.CreateTexture({32, 1 + 18*16, Format::RGBA32Float, "Clustered lanterns", true}));
            const auto glowLayers = pair((w + 3) / 4, (h + 3) / 4, Format::RGBA16Float, "Bloom intermediates");
            horizontal = glowLayers[0];
            bloom = glowLayers[1];
            depth = texture(w, h, Format::D32Float, "Forest depth");
            if (diagnostics)
            {
                hitSurface = texture(w, h, Format::RGBA32Float, "Triangle ordinal and raster depth");
                hitState = Access::Undefined;
                haveLayers = false;
                layerPitch = (w * 8 + 511) & ~511u;
                layerReadback = targets.Keep(device.CreateBuffer(
                    {4ull * layerPitch * h, G::Memory::Readback, "Linear HDR, motion and hit diagnostics"}));
            }
            capture = {};
            if (offscreen)
            {
                capture = texture(w, h, output, "Captured forest");
                pixels = targets.Keep(
                    device.CreateBuffer({std::uint64_t(pitch) * h + sizeof(Counters), G::Memory::Readback, "Capture and visibility"}));
            }
        }

        void Render(const Frame &frame, Texture output, Access initial, Rect region = {},
                    unsigned fullWidth = 0, unsigned fullHeight = 0)
        {
            auto &slot = slots[frameNumber % slots.size()];
            if (slot.done) Require(device.Wait(*slot.done));
            Require(device.Collect());
            if (frame.sprites.size() > SpriteCapacity || frame.hud.size() > HudCapacity)
                throw std::runtime_error("Frame instance capacity exceeded");
            auto packet = MakeView(frame, float(width), float(height), groupCount, shadowSize);
            const bool embedded = region.width != 0;
            if (embedded)
            {
                const float sx = float(width) / fullWidth, sy = float(height) / fullHeight;
                packet.region = {sx, sy, 2.f * region.x / fullWidth + sx - 1, 1 - 2.f * region.y / fullHeight - sy};
            }
            if (taa && previousView && Continuous(*previousView,packet))
            {
                packet.temporal = {JitterX[jitter] / width, JitterY[jitter] / height, 1, 0};
                jitter = (jitter + 1) % JitterX.size();
            }
            else jitter = 0;
            packet.temporal[3] = useProbes && frame.indirect ? (stream ? 2.f : 1.f) : 0.f;
            const auto base = solidCount + 9;
            packet.pages = {base, base + Stream::HorizonVertices, base + Stream::HorizonVertices + Stream::FarVertices, frame.debug};
            const std::array cameras{packet, previousView.value_or(packet)};
            Require(device.Write(slot.upload, 0, std::as_bytes(std::span(cameras))));
            Counters reset{};
            if (meshPath) reset.dispatch.y = 4;
            Require(device.Write(slot.upload, CameraBytes, std::as_bytes(std::span(&reset, 1))));
            constexpr auto spritesAt = CameraBytes + sizeof(reset), hudAt = spritesAt + SpriteBytes;
            constexpr auto cellsAt = hudAt + HudBytes;
            if (stream)
            {
                if (!frozen) UpdateStream(frame.eye, slot);
                Require(device.Write(slot.upload, cellsAt, std::as_bytes(stream->Batches())));
            }
            if (!frame.sprites.empty()) Require(device.Write(slot.upload, spritesAt, std::as_bytes(frame.sprites)));
            if (!frame.hud.empty()) Require(device.Write(slot.upload, hudAt, std::as_bytes(frame.hud)));

            RG::Graph graph;
            Require(graph.Import(slot.upload, Access::CopySource));
            Require(graph.Import(slot.view, slot.done ? Access::VertexRead : Access::Undefined));
            Require(graph.Import(slot.count, slot.countState));
            const auto drawRead = meshPath ? Access::VertexRead : Access::IndirectRead;
            Require(graph.Import(slot.visible, slot.countState != Access::Undefined ? Access::ComputeRead : Access::Undefined,
                                 slot.done));
            Require(graph.Import(slot.arguments, slot.countState != Access::Undefined ? drawRead : Access::Undefined,
                                 slot.done));
            for (auto handle : {slot.casterCounts[0], slot.casterCounts[1], slot.casterArgs[0], slot.casterArgs[1]})
                Require(graph.Import(handle, slot.countState != Access::Undefined ? Access::IndirectRead : Access::Undefined,
                                     slot.done));
            for (auto buffer : {mesh, woods, understory}) Require(graph.Import(buffer, Access::VertexRead));
            Require(graph.Import(probes, Access::VertexRead));
            Require(graph.Import(indices, Access::IndexRead));
            Require(graph.Import(slot.bounds, Access::ComputeRead, slot.boundsReady));
            Require(graph.Import(output, initial));
            if (diagnostics) Require(graph.Import(hitSurface, hitState));
            for (auto tex : {radiance, reflected, depth, lightGrid, shadowMaps[0], shadowMaps[1], horizontal, bloom})
                Require(graph.Import(tex, rendered ? Access::FragmentRead : Access::Undefined));
            Require(graph.Import(slot.sprites, slot.done ? Access::VertexRead : Access::Undefined));
            Require(graph.Import(slot.hud, slot.done ? Access::VertexRead : Access::Undefined));

            graph.Add({"Upload camera",
                       Queue::Graphics,
                       {{slot.upload, Access::CopySource},
                        {slot.view, Access::CopyDest},
                        {slot.bounds, Access::CopyDest, true},
                        {slot.count, Access::CopyDest},
                        {slot.casterCounts[0], Access::CopyDest},
                        {slot.casterCounts[1], Access::CopyDest},
                        {slot.sprites, Access::CopyDest},
                        {slot.hud, Access::CopyDest}},
                       [&](CommandRecorder &cmd, const RG::Resources &) {
                           Require(cmd.CopyBuffer(slot.upload, 0, slot.view, 0, CameraBytes));
                           if (stream)
                               Require(cmd.CopyBuffer(slot.upload, cellsAt, slot.bounds,
                                                      (groupCount - Stream::Pages) * sizeof(Group), CellBytes));
                           if (!frame.sprites.empty())
                               Require(
                                   cmd.CopyBuffer(slot.upload, spritesAt, slot.sprites, 0, frame.sprites.size_bytes()));
                           if (!frame.hud.empty())
                               Require(cmd.CopyBuffer(slot.upload, hudAt, slot.hud, 0, frame.hud.size_bytes()));
                           for (auto count : slot.casterCounts)
                               Require(cmd.CopyBuffer(slot.upload, CameraBytes, count, 0, 4));
                           return cmd.CopyBuffer(slot.upload, CameraBytes, slot.count, 0, sizeof(reset));
                       }});
            const std::array vertexBindings{Binding{slot.view}, Binding{mesh}};
            if (hiz)
            {
                Require(graph.Import(blockers, Access::IndexRead));
                const auto seed = Require(graph.CreateTexture({width, height, Format::D32Float, "Opaque seed"}));
                graph.Add({"Static occluder depth",
                           Queue::Graphics,
                           {{slot.view, Access::VertexRead}, {mesh, Access::VertexRead}, {blockers, Access::IndexRead},
                            {seed, Access::DepthWrite}},
                           [&, seed](CommandRecorder& cmd, const RG::Resources& resources) {
                               Require(cmd.BeginRendering({}, {.clearDepth = 0}, resources[seed]));
                               Require(cmd.Bind(prepass, vertexBindings));
                               Require(cmd.SetIndexBuffer(blockers));
                               Require(cmd.DrawIndexed({blockerCount, 1, 0, 0, 0}));
                               return cmd.EndRendering();
                           }});
                Require(slot.pyramid->AddPasses(graph, seed, slot.built ? Access::ComputeRead : Access::Undefined));
            }
            graph.Add({"Bin lanterns", Queue::Graphics,
                       {{slot.view, Access::ComputeRead}, {lightGrid, Access::ComputeWrite}},
                       [&](CommandRecorder& cmd, const RG::Resources&) {
                           Require(cmd.Bind(cluster,std::array{Binding{slot.view},Binding{lightGrid}}));
                           return cmd.Dispatch(4,3,16);
                       }});
            RG::Pass visibility{"Cull triangle clusters",
                       Queue::Compute,
                       {{slot.view, Access::ComputeRead},
                        {slot.bounds, Access::ComputeRead},
                        {slot.visible, Access::ComputeWrite},
                        {slot.casterArgs[0], Access::ComputeWrite},
                        {slot.casterCounts[0], Access::ComputeWrite, true},
                        {slot.casterArgs[1], Access::ComputeWrite},
                        {slot.casterCounts[1], Access::ComputeWrite, true},
                        {slot.count, Access::ComputeWrite, true}},
                       [&](CommandRecorder &cmd, const RG::Resources &) {
                           const std::array bindings{Binding{slot.view}, Binding{slot.bounds}, Binding{slot.visible},
                                                     Binding{slot.count}, Binding{slot.casterArgs[0]},
                                                     Binding{slot.casterCounts[0]}, Binding{slot.casterArgs[1]},
                                                     Binding{slot.casterCounts[1]},
                                                     hiz ? Binding{slot.pyramid->even} : Binding{},
                                                     hiz ? Binding{slot.pyramid->odd} : Binding{}};
                           Require(cmd.Bind(meshPath ? meshCull : cull, std::span(bindings).first(hiz ? 10 : 8)));
                           return cmd.Dispatch((groupCount + 63) / 64);
                       }};
            if (hiz)
            {
                visibility.uses.push_back({slot.pyramid->even, Access::ComputeRead});
                visibility.uses.push_back({slot.pyramid->odd, Access::ComputeRead});
            }
            graph.Add(std::move(visibility));
            graph.Add({"Compact visible clusters", Queue::Compute,
                       {{slot.view, Access::ComputeRead}, {slot.bounds, Access::ComputeRead},
                        {slot.visible, Access::ComputeRead}, {slot.arguments, Access::ComputeWrite}},
                       [&](CommandRecorder& cmd, const RG::Resources&) {
                           Require(cmd.Bind(meshPath ? compactMesh : compactDraws,
                                            std::array{Binding{slot.view}, Binding{slot.bounds}, Binding{slot.visible},
                                                       Binding{slot.arguments}}));
                           return cmd.Dispatch(1);
                       }});

            for (const auto texture : leaves) Require(graph.Import(texture, Access::FragmentRead));
            for (const auto texture : materialsTile) Require(graph.Import(texture, Access::FragmentRead));
            const Binding detail{.mipChain = materialsTile};
            const Binding mask{.mipChain = leaves};
            const Binding sampler{.filter = Filter::Linear,
                                  .sampling = {std::min(4u, device.Info().maxAnisotropy), true}};
            const std::array covered{vertexBindings[0], vertexBindings[1], mask, sampler, Binding{woods}, Binding{understory}};
            const auto addMasked = [&](RG::Pass pass, bool shade = false) {
                pass.uses.push_back({woods, Access::VertexRead});
                pass.uses.push_back({understory, Access::VertexRead});
                if (shade && taa) pass.uses.push_back({motion[frameNumber % 2], Access::ColorAttachment});
                if (shade && diagnostics) pass.uses.push_back({hitSurface, Access::ColorAttachment});
                if (shade)
                    for (auto texture : materialsTile) pass.uses.push_back({texture, Access::FragmentRead});
                for (auto texture : leaves) pass.uses.push_back({texture, Access::FragmentRead});
                graph.Add(std::move(pass));
            };
            const auto drawAll = [&](CommandRecorder& cmd) {
                Require(cmd.DrawIndexed({solidCount, 1, 0, 0, 0}));
                if (stream)
                    for (const auto& cell : stream->Batches())
                        if (cell.count) Require(cmd.DrawIndexed({cell.count, 1, cell.first, 0, 0}));
            };
            const ShadowKey key{packet.shadowCenters, {frame.eye.x, std::floor(frame.eye.y / 8), frame.eye.z},
                                frame.sunlight, frame.shadows, frame.culling, bool(frame.wind)};
            const bool refresh = !rendered || previousShadow != key || (frame.shadows && frame.wind);
            for (int i = 0; i < 2; ++i)
                addMasked({i ? "Local sun shadows" : "Distant sun shadows",
                           Queue::Graphics,
                           {{slot.view, Access::VertexRead},
                            {mesh, Access::VertexRead},
                            {indices, Access::IndexRead},
                            {slot.casterArgs[i], Access::IndirectRead},
                            {slot.casterCounts[i], Access::IndirectRead},
                            {shadowMaps[i], Access::DepthWrite, !refresh}},
                           [&, i](CommandRecorder &cmd, const RG::Resources &) -> Result<void> {
                               if (!refresh) return {};
                               Require(cmd.BeginRendering({}, {}, shadowMaps[i]));
                               if (frame.shadows)
                               {
                                   Require(cmd.Bind(shadows[i], covered));
                                   Require(cmd.SetIndexBuffer(indices));
                                   if (frame.culling)
                                       Require(cmd.DrawIndexedIndirectCount(slot.casterArgs[i], slot.casterCounts[i],
                                                                            groupCount));
                                   else drawAll(cmd);
                               }
                               return cmd.EndRendering();
                           }});

            const DrawIndexedArguments full{3, 1, solidCount, 0, 0};
            // Both producer and consumer are ordered on the graphics queue.
            // Alternate by presentation, independently of the upload slot ring.
            const auto next = frameNumber % 2, prior = 1 - next;
            if (taa)
            {
                for (auto tex : {motion[0], motion[1], history[0], history[1]})
                    Require(graph.Import(tex, rendered ? Access::FragmentRead : Access::Undefined));
                if (!rendered)
                    graph.Add({"Clear history",
                               Queue::Graphics,
                               {{motion[prior], Access::ColorAttachment}, {history[prior], Access::ColorAttachment}},
                               [&](CommandRecorder& cmd, const RG::Resources&) {
                                   Require(cmd.BeginRendering(motion[prior]));
                                   Require(cmd.EndRendering());
                                   Require(cmd.BeginRendering(history[prior]));
                                   return cmd.EndRendering();
                               }});
            }
            const auto atmosphere = [&](CommandRecorder& cmd) {
                Require(cmd.Bind(sky, std::span(vertexBindings).first(1)));
                Require(cmd.DrawIndexed(full));
                if (!frame.sprites.empty())
                {
                    const std::array bindings{Binding{slot.view}, Binding{slot.sprites}};
                    Require(cmd.Bind(sprite, bindings));
                    Require(cmd.DrawIndexed({6, unsigned(frame.sprites.size()), solidCount + 3, 0, 0}));
                }
                return cmd.EndRendering();
            };
            addMasked({"Grove",
                       Queue::Graphics,
                       {{slot.view, Access::VertexRead},
                        {mesh, Access::VertexRead},
                        {probes, Access::VertexRead},
                        {indices, Access::IndexRead},
                        {shadowMaps[0], Access::FragmentRead},
                        {shadowMaps[1], Access::FragmentRead},
                        {lightGrid, Access::FragmentRead},
                        {slot.sprites, Access::VertexRead},
                        {radiance, Access::ColorAttachment},
                        {depth, Access::DepthWrite},
                        {slot.arguments, drawRead},
                        {slot.count, Access::IndirectRead}},
                       [&](CommandRecorder &cmd, const RG::Resources &) {
                           const std::array shaded{vertexBindings[0], vertexBindings[1], Binding{shadowMaps[0]},
                                                   Binding{shadowMaps[1]}, Binding{probes}, mask, sampler, detail,
                                                   Binding{woods}, Binding{understory}, Binding{lightGrid}};
                           if (taa)
                           {
                               const std::array outputs{ColorAttachment{radiance}, ColorAttachment{motion[next]},
                                                        ColorAttachment{hitSurface}};
                               Require(cmd.BeginAttachments(std::span(outputs).first(diagnostics ? 3 : 2), {depth, 0}));
                           }
                           else Require(cmd.BeginRendering(radiance, {.clearDepth = 0}, depth));
                           Require(cmd.SetIndexBuffer(indices));
                           if (meshPath && frame.culling)
                           {
                               const std::array packets{shaded[0], shaded[1], shaded[2], shaded[3],
                                                        Binding{slot.arguments}, shaded[4], mask, sampler, detail,
                                                        Binding{woods}, Binding{understory}, Binding{lightGrid}};
                               Require(cmd.Bind(meshLit, packets));
                               // X also serves as the count. Both native APIs cap it
                               // at one command, so an empty visible list dispatches none.
                               Require(cmd.DispatchMeshIndirectCount(slot.count, slot.count, 1));
                           }
                           else
                           {
                               Require(cmd.Bind(lit, shaded));
                               if (frame.culling)
                                   Require(cmd.DrawIndexedIndirectCount(slot.arguments, slot.count, groupCount));
                               else drawAll(cmd);
                           }
                           return taa ? cmd.EndRendering() : atmosphere(cmd);
                       }}, true);
            if (taa)
                graph.Add({"Sky and sprites",
                           Queue::Graphics,
                           {{indices, Access::IndexRead}, {slot.view, Access::VertexRead}, {slot.sprites, Access::VertexRead},
                            {radiance, Access::ColorAttachment, true}, {depth, Access::DepthWrite, true}},
                           [&](CommandRecorder &cmd, const RG::Resources &) {
                               Require(cmd.BeginAttachments(std::array{ColorAttachment{radiance, {}, true}},
                                                            {depth, 0, true}));
                               Require(cmd.SetIndexBuffer(indices));
                               return atmosphere(cmd);
                           }});
            graph.Add({"Water reflections",
                       Queue::Graphics,
                       {{indices, Access::IndexRead}, {slot.view, Access::VertexRead},
                        {radiance, Access::FragmentRead}, {depth, Access::FragmentRead}, {reflected, Access::ColorAttachment}},
                       [&](CommandRecorder& cmd, const RG::Resources&) {
                           const std::array bindings{Binding{slot.view},Binding{radiance},Binding{depth},Linear};
                           Require(cmd.BeginRendering(reflected));
                           Require(cmd.SetIndexBuffer(indices));
                           Require(cmd.Bind(water,bindings));
                           Require(cmd.DrawIndexed(full));
                           return cmd.EndRendering();
                       }});
            if (taa)
                graph.Add({"Temporal resolve",
                           Queue::Graphics,
                           {{indices, Access::IndexRead}, {reflected, Access::FragmentRead},
                            {history[prior], Access::FragmentRead}, {motion[next], Access::FragmentRead},
                            {motion[prior], Access::FragmentRead}, {history[next], Access::ColorAttachment}},
                           [&](CommandRecorder& cmd, const RG::Resources&) {
                               const std::array bindings{Binding{reflected}, Binding{history[prior]}, Binding{motion[next]},
                                                         Binding{motion[prior]}, Linear};
                               Require(cmd.BeginRendering(history[next]));
                               Require(cmd.SetIndexBuffer(indices));
                               Require(cmd.Bind(temporal, bindings));
                               Require(cmd.DrawIndexed(full));
                               return cmd.EndRendering();
                           }});
            const auto resolved = taa ? history[next] : reflected;
            const auto filter = [&](const char* name, Pipeline pipeline, Texture source, Texture destination) {
                graph.Add({name,
                           Queue::Graphics,
                           {{indices, Access::IndexRead}, {source, Access::FragmentRead},
                            {destination, Access::ColorAttachment}},
                           [&, source, destination, pipeline](CommandRecorder& cmd, const RG::Resources&) {
                               const std::array bindings{Binding{source}, Linear};
                               Require(cmd.BeginRendering(destination));
                               Require(cmd.SetIndexBuffer(indices));
                               Require(cmd.Bind(pipeline, bindings));
                               Require(cmd.DrawIndexed(full));
                               return cmd.EndRendering();
                           }});
            };
            filter("Bloom prefilter", glow, resolved, horizontal);
            filter("Bloom vertical", blur, horizontal, bloom);
            graph.Add({"Display transform",
                       Queue::Graphics,
                       {{indices, Access::IndexRead},
                        {resolved, Access::FragmentRead},
                        {bloom, Access::FragmentRead},
                        {depth, Access::FragmentRead},
                        {output, Access::ColorAttachment, embedded},
                        {slot.hud, Access::VertexRead},
                        {slot.view, Access::VertexRead}},
                       [&](CommandRecorder &cmd, const RG::Resources &) {
                           const std::array bindings{Binding{resolved}, Binding{depth}, Linear, Binding{bloom}, Binding{slot.view}};
                           Require(cmd.BeginRendering(output, {.preserve = embedded}));
                           if (embedded) Require(cmd.Scissor(region));
                           Require(cmd.SetIndexBuffer(indices));
                           Require(cmd.Bind(display, bindings));
                           Require(cmd.DrawIndexed(full));
                           if (!frame.hud.empty())
                           {
                               const std::array overlay{Binding{slot.view}, Binding{slot.hud}};
                               Require(cmd.Bind(hud, overlay));
                               Require(cmd.DrawIndexed({6, unsigned(frame.hud.size()), solidCount + 3, 0, 0}));
                           }
                           return cmd.EndRendering();
                       }, embedded});

            const auto finish = [](CommandRecorder &, const RG::Resources &) -> Result<void> { return {}; };
            if (capture.device)
            {
                if (captureLayers)
                {
                    Require(graph.Import(layerReadback, haveLayers ? Access::HostRead : Access::CopyDest));
                    graph.Add({"Diagnostic layers", Queue::Graphics,
                               {{resolved, Access::CopySource}, {motion[next], Access::CopySource},
                                {hitSurface, Access::CopySource}, {layerReadback, Access::CopyDest}},
                               [&](CommandRecorder& cmd, const RG::Resources&) {
                                   const auto plane = std::uint64_t(layerPitch) * height;
                                   Require(cmd.CopyTexture(resolved, layerReadback, layerPitch, false));
                                   Require(cmd.CopyTexture(motion[next], layerReadback, layerPitch, false, {}, plane));
                                   return cmd.CopyTexture(hitSurface, layerReadback, 2 * layerPitch, false, {}, 2 * plane);
                               }});
                    graph.Add({"Restore temporal inputs", Queue::Graphics,
                               {{resolved, Access::FragmentRead}, {motion[next], Access::FragmentRead},
                                {layerReadback, Access::HostRead}}, finish, true});
                }
                Require(graph.Import(pixels, rendered ? Access::HostRead : Access::CopyDest));
                graph.Add({"Capture",
                           Queue::Graphics,
                           {{output, Access::CopySource}, {slot.count, Access::CopySource}, {pixels, Access::CopyDest}},
                           [&](CommandRecorder &cmd, const RG::Resources &) {
                               Require(cmd.CopyTexture(output, pixels, pitch, false));
                               return cmd.CopyBuffer(slot.count, 0, pixels, std::uint64_t(pitch) * height, sizeof(Counters));
                           }});
                graph.Add({"Make capture visible", Queue::Graphics, {{pixels, Access::HostRead}}, finish, true});
            }
            else if (!embedded)
                graph.Add({"Present", Queue::Graphics, {{output, Access::Present}}, finish, true});

            const auto plan = Require(graph.Compile());
            const auto points = Require(plan.Execute(device));
            // The final graphics pass does not use cluster bounds. Carry the
            // actual compute timeline point into this slot's next upload.
            for (auto point : points)
                if (point.queue == device.Info().queues[1]) slot.boundsReady = point;
            slot.done = points.back();
            slot.built = hiz;
            slot.countState = capture.device ? Access::CopySource : Access::IndirectRead;
            hitState = captureLayers ? Access::CopySource : Access::ColorAttachment;
            haveLayers |= captureLayers;
            previousShadow = key;
            previousView = packet;
            rendered = true;
            ++frameNumber;
        }
    };

    Renderer::Renderer(Device &device, std::uint32_t size, bool requestMesh, bool hiz, bool taa, bool diagnostics)
        : m_impl(NGIN::Memory::MakeScoped<Impl>(device, size, requestMesh, hiz, taa, diagnostics))
    {
    }
    Renderer::~Renderer() = default;

    void Renderer::WriteDiagnostics(const Frame& scene, unsigned width, unsigned height, const char* directory,
                              const std::array<Diagnostics::Camera, Diagnostics::Shots.size()>& cameras)
    {
        namespace D = Diagnostics;
        auto& r = *m_impl;
        if (!r.diagnostics || !r.stream || !directory || !*directory)
            throw std::runtime_error("Diagnostic capture needs a loaded forest and output directory");
        const D::FS::path root(directory);
        D::FS::create_directories(root);
        if (!D::FS::is_empty(root)) throw std::runtime_error("Diagnostic output directory must be empty");
        const auto& info = r.device.Info();
        std::ostringstream metadata;
        metadata << D::Version << ' ' << width << ' ' << height << ' ' << D::Frames << ' ' << D::Poster << '\n'
                 << "api " << (info.api == Api::Vulkan ? "Vulkan" : info.api == Api::D3D12 ? "D3D12" : "OpenGL")
                 << " adapter " << std::quoted(info.adapter) << " driver " << std::quoted(info.driver) << '\n'
                 << "mesh " << r.meshPath << " hiz " << r.hiz << " probes " << (r.useProbes && scene.indirect)
                 << " shadow " << r.shadowSize << " temporal 1\n" << std::setprecision(9);
        for (std::size_t shot = 0; shot < cameras.size(); ++shot)
        {
            const auto path = root / D::Shots[shot];
            D::FS::create_directory(path);
            const auto& camera = cameras[shot];
            const auto frame = D::Pose(scene, camera, D::Poster);
            metadata << D::Shots[shot] << " eye " << frame.eye.x << ' ' << frame.eye.y << ' ' << frame.eye.z
                     << " forward " << frame.forward.x << ' ' << frame.forward.y << ' ' << frame.forward.z
                     << " tanHalfFov " << frame.fov << " day " << frame.sunlight << " speed " << camera.speed
                     << " seconds " << frame.seconds << " wind " << frame.wind << '\n';
            ResetHistory();
            for (int tick = -8; tick < int(D::Frames); ++tick)
            {
                r.captureLayers = tick == int(D::Poster);
                const auto output = Capture(D::Pose(scene, camera, tick), width, height);
                if (tick < 0) continue;
                D::Display(path / D::ClipFrame(unsigned(tick)), output);
                if (r.captureLayers)
                    D::Layers(path, r.device, r.layerReadback, width, height, r.layerPitch, std::span(r.owners), r.woodland);
            }
            std::cout << "Captured " << D::Shots[shot] << " at " << width << 'x' << height << '\n';
        }
        // A failed or interrupted capture never has a complete manifest.
        auto index = D::Output(root / "capture.txt");
        index << metadata.str();
        index.close();
    }

    auto Renderer::MeshPath() const -> bool { return m_impl->meshPath; }

    void Renderer::ResetHistory() { m_impl->previousView.reset(); }

    auto Renderer::TemporalBytes() const -> std::uint64_t
    {
        return m_impl->taa ? 32ull * m_impl->width * m_impl->height : 0;
    }

    auto Renderer::PyramidBytes() const -> std::uint64_t
    {
        std::uint64_t bytes = 0;
        for (const auto& slot : m_impl->slots)
            if (slot.pyramid) bytes += slot.pyramid->Bytes();
        return bytes;
    }

    auto Renderer::Resident() const -> Residency
    {
        auto stats = m_impl->stream ? m_impl->stream->Stats() : Residency{};
        Impl::Accumulate(stats, m_impl->traversal);
        stats.coldCuts = m_impl->traversal.coldCuts;
        stats.preparedCuts = m_impl->traversal.preparedCuts;
        stats.preparedBytes = m_impl->traversal.preparedBytes;
        stats.stagingBytes = unsigned(m_impl->slots.size()) * Stream::ByteLimit;
        return stats;
    }

    auto Renderer::ProbeBytes() const -> std::uint64_t
    {
        if (!m_impl->useProbes) return 0;
        return sizeof(Probe) * (m_impl->stream ? ProbePage::Offset(Stream::FarPages) : Probe::Count);
    }

    auto Renderer::ProbeBakeNs() const -> std::uint64_t { return m_impl->probeBakeNs; }

    void Renderer::SetStreamWorkers(unsigned count)
    {
        if (!count || count > Stream::InFlight || m_impl->stream)
            throw std::runtime_error("Select a valid worker count before loading terrain");
        m_impl->streamWorkers = count;
    }

    void Renderer::FreezeStream()
    {
        const auto cells = Resident();
        if (!cells.active || cells.pending || cells.missed)
            throw std::runtime_error("Cannot freeze incomplete residency");
        m_impl->frozen = true;
    }

    void Renderer::Load(const Geometry &mesh, bool probes, std::optional<Vec3> firstCut)
    {
        m_impl->frozen = false;
        Drain();
        m_impl->Load(mesh, probes, firstCut);
    }

    auto Renderer::UpdateLandmarks(const Geometry &sites) -> bool
    {
        auto& r = *m_impl;
        if (!r.stream || r.hiz || r.destination || sites.vertices.Size() != r.landmarkVertices) return false;
        if (!r.landmarkVertices) return true;
        const auto first = r.solidCount - r.landmarkVertices;
        NGIN::Containers::Vector<PackedVertex> compact;
        compact.Reserve(r.landmarkVertices);
        for (const auto& v : sites.vertices) compact.PushBack(PackedVertex(v));
        auto groups = sites.groups;
        for (auto& group : groups) group.first += first;
        auto cmd = Require(r.device.Record(Queue::Graphics, "Move Briar landmarks"));
        const auto replace = [&](Buffer dst, Access access, std::size_t offset, std::span<const std::byte> bytes) {
            const auto src = Require(r.device.CreateBuffer({bytes.size(), G::Memory::Upload, "Landmark update"}));
            Require(r.device.Write(src, 0, bytes));
            Require(cmd.Barrier(dst, access, Access::CopyDest));
            Require(cmd.CopyBuffer(src, 0, dst, offset, bytes.size()));
            Require(cmd.Barrier(dst, Access::CopyDest, access));
            Require(r.device.Destroy(src));
        };
        replace(r.mesh, Access::VertexRead, first * sizeof(PackedVertex), std::as_bytes(std::span(compact)));
        const auto start = r.groupCount - Stream::Pages - groups.Size();
        for (auto& slot : r.slots)
            replace(slot.bounds, Access::ComputeRead, start * sizeof(Group), std::as_bytes(std::span(groups)));
        // Geometry is read on graphics, but each bounds buffer may still
        // belong to its last compute submission. Join all three timelines.
        std::array<WaitPoint, 3> waits;
        for (unsigned i = 0; i < waits.size(); ++i)
            waits[i] = {r.slots[i].boundsReady, Access::CopyDest};
        const auto uploaded = Require(r.device.Submit(Require(cmd.Close()), waits));
        for (auto& slot : r.slots) slot.boundsReady = uploaded;
        r.previousShadow.reset();
        r.previousView.reset();
        return true;
    }

    void Renderer::Drain()
    {
        for (auto &slot : m_impl->slots)
            if (slot.done) Require(m_impl->device.Wait(*slot.done));
        Require(m_impl->device.Collect());
    }

    void Renderer::Present(const Frame &frame, const AcquiredImage &image)
    {
        m_impl->Resize(image.desc.width, image.desc.height, image.desc.format, false);
        m_impl->Render(frame, image.texture, image.initial);
    }

    void Renderer::Preview(const Frame &frame, const AcquiredImage &image, Rect region)
    {
        const auto w = image.desc.width, h = image.desc.height;
        if (!region.width || !region.height || region.width > w || region.height > h ||
            region.x > w - region.width || region.y > h - region.height)
            throw std::runtime_error("Invalid forest preview region");
        m_impl->Resize(region.width, region.height, image.desc.format, false);
        m_impl->Render(frame, image.texture, image.initial, region, w, h);
    }

    void Renderer::VerifyHdr(const Frame& frame, unsigned width, unsigned height)
    {
        auto& r = *m_impl;
        r.Resize(width, height, Format::RGBA16Float, true);
        r.Render(frame, r.capture, r.rendered ? Access::CopySource : Access::Undefined);
        Drain();
        NGIN::Containers::Vector<std::uint16_t> scanline;
        scanline.Reserve(width * 4);
        for (unsigned i = 0; i < width * 4; ++i) scanline.PushBack(0);
        unsigned bright = 0;
        for (unsigned y = 0; y < height; ++y)
        {
            Require(r.device.Read(r.pixels, std::uint64_t(y) * r.pitch,
                                  std::as_writable_bytes(std::span(scanline))));
            // Positive IEEE binary16 representations are monotonic.
            // Check every RGB channel for negative, NaN and > 8.0 values.
            for (unsigned i = 0; i < width * 4; i += 4)
            {
                const auto high = std::max({scanline[i], scanline[i+1], scanline[i+2]});
                if (high > 0x4800 || scanline[i+3] != 0x3c00)
                    throw std::runtime_error("Invalid linear scRGB channel or alpha");
                if (high > 0x4100) ++bright;
            }
        }
        if (!bright) throw std::runtime_error("No HDR highlights above 200 nits");
        std::cout << "Offscreen scRGB | " << bright << " pixels above diffuse white\n";
    }

    auto Renderer::Capture(const Frame &frame, std::uint32_t width, std::uint32_t height) -> Image
    {
        auto &r = *m_impl;
        r.Resize(width, height, Format::RGBA8, true);
        r.Render(frame, r.capture, r.rendered ? Access::CopySource : Access::Undefined);
        Drain();
        Image result{width, height, 0, {}};
        const auto bytes = std::size_t(width) * height * 4;
        result.rgba.Reserve(bytes);
        for (std::size_t i = 0; i < bytes; ++i)
            result.rgba.PushBack(0);
        if (width * 4 == r.pitch)
            Require(r.device.Read(r.pixels, 0, std::as_writable_bytes(std::span(result.rgba))));
        else
            for (std::uint32_t y = 0; y < height; ++y)
                Require(r.device.Read(
                    r.pixels, std::uint64_t(y) * r.pitch,
                    std::as_writable_bytes(std::span(result.rgba).subspan(std::size_t(y) * width * 4, width * 4))));
        Counters counters;
        Require(r.device.Read(r.pixels, std::uint64_t(height) * r.pitch,
                              std::as_writable_bytes(std::span(&counters, 1))));
        result.visibleGroups = counters.dispatch.x;
        result.hiddenGroups = counters.hidden;
        if (result.hiddenGroups > r.groupCount) throw std::runtime_error("GPU occlusion counter out of range");
        if (result.visibleGroups > r.maxVisible) throw std::runtime_error("GPU visibility counter out of range");
        return result;
    }
}
