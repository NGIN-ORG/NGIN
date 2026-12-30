#include "Geometry.hpp"
#include <NGIN/Renderer/SurfacePatches.hpp>
#include "ProbeGrid.hpp"
#include "Software.hpp"
#include <NGIN/ShaderCompiler/Graphics.hpp>

namespace NGIN::ShaderCompiler
{
    auto InteriorShaders() noexcept -> std::span<const Shader>;
}
#include <NGIN/Renderer/Transparency.hpp>
#include <NGIN/Renderer/Reflection.hpp>
#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>
#include <stdexcept>
#include <utility>

namespace NGIN::Renderer::Interior
{
    namespace
    {
        namespace SC = NGIN::ShaderCompiler;
        using G::Access;
        using G::Binding;
        using G::BindingLayout;
        using G::BindingType;
        using G::Format;
        using G::Memory;
        using NGIN::Renderer::IndirectMode;
        using NGIN::Renderer::SurfacePatches;

        template <class T> auto Check(G::Result<T> result) -> T
        {
            if (!result)
                throw std::runtime_error(result.error().message);
            return std::move(result).value();
        }
        struct Heap
        {
            G::Device& gpu;
            std::vector<G::ResourceHandle> handles;
            explicit Heap(G::Device& gpu) : gpu(gpu) {}
            Heap(const Heap&) = delete;
            ~Heap()
            {
                for (auto h : handles)
                    (void)gpu.Destroy(h);
            }
            template <class T> auto Keep(G::Result<T> resource) -> T
            {
                auto h = Check(std::move(resource));
                handles.push_back(h);
                return h;
            }
        };
        struct Camera
        {
            Row eyeTime, forwardTan, rightAspect, upDoor, region, features, options, quality;
            std::array<Row, 16> bulb;
            Row target, partition, refinement, scene;

            auto SameCache(const Camera& c) const -> bool
            {
                return scene[1] == c.scene[1] && refinement[0] == c.refinement[0] && refinement[1] == c.refinement[1] &&
                       features[0] == c.features[0] && features[1] == c.features[1] && features[3] == c.features[3] &&
                       upDoor[3] == c.upDoor[3] && bulb == c.bulb && options == c.options && quality[2] == c.quality[2];
            }
        };
        static_assert(sizeof(Camera) == 448 && sizeof(Vertex) == 48 && sizeof(Hit) == 32);

        auto MakeCamera(const Frame& f, unsigned w, unsigned h, G::Rect r, bool lab, unsigned fixedCount,
                        unsigned active) -> Camera
        {
            Camera c{};
            const auto v = f.forward;
            const float length = std::hypot(v[0], v[2]);
            const float x = length > .000001f ? -v[2] / length : 1, z = length > .000001f ? v[0] / length : 0;
            c.eyeTime = {f.eye[0], f.eye[1], f.eye[2], f.time};
            c.forwardTan = {v[0], v[1], v[2], f.tanHalfFov};
            c.rightAspect = {x, 0, z, float(r.width) / r.height};
            c.upDoor = {-v[1] * z, length, v[1] * x, f.shutter};
            c.region = {float(r.width) / w, float(r.height) / h, float(2 * r.x + r.width) / w - 1,
                        1 - float(2 * r.y + r.height) / h};
            c.features = {float(active), float(f.rays), float(f.fog), float(f.reflections)};
            c.quality = {float(f.aa), float(lab), float(f.bounces), 0};
            for (const auto& light : f.lights)
            {
                if (!light.enabled || light.intensity <= 0)
                    continue;
                auto b = light.color;
                for (auto& channel : b)
                    channel *= light.intensity;
                if (light.id < c.bulb.size())
                    c.bulb[light.id] = {b[0], b[1], b[2], 1};
            }
            c.options = {f.motion[0], f.motion[1], f.motion[2], 0};
            c.options[3] = float(fixedCount);
            return c;
        }
        auto XYZ(Row v) -> Vec
        {
            return {v[0], v[1], v[2]};
        }
        struct Targets
        {
            Heap heap;
            unsigned width, height, outputWidth, outputHeight;
            G::Texture depth, scene, normals, indirect, hdr, haze, mirror, mirrorDepth, reduced{};
            Access initial{Access::Undefined};
            Targets(G::Device& gpu, unsigned w, unsigned h, unsigned outW, unsigned outH, bool reflections)
                : heap(gpu), width(w), height(h), outputWidth(outW), outputHeight(outH)
            {
                if (w != outW || h != outH)
                    reduced = heap.Keep(gpu.CreateTexture({outW, outH, Format::RGBA16Float, "Supersample resolve"}));
                depth = heap.Keep(gpu.CreateTexture({w, h, Format::D32Float, "Opaque depth"}));
                scene = heap.Keep(gpu.CreateTexture({w, h, Format::RGBA16Float, "Surface radiance"}));
                normals = heap.Keep(gpu.CreateTexture({w, h, Format::RGBA16Float, "Normal and roughness"}));
                indirect = heap.Keep(gpu.CreateTexture({w, h, Format::RGBA16Float, "Diffuse bounce"}));
                hdr = heap.Keep(gpu.CreateTexture({w, h, Format::RGBA16Float, "Linear workshop"}));
                const unsigned mw = reflections ? (w + 1) / 2 : 1, mh = reflections ? (h + 1) / 2 : 1;
                mirror = heap.Keep(gpu.CreateTexture({mw, mh, Format::RGBA16Float, "Window reflection"}));
                mirrorDepth = heap.Keep(gpu.CreateTexture({mw, mh, Format::D32Float, "Window depth"}));
                haze = heap.Keep(gpu.CreateTexture({(w + 3) / 4, (h + 3) / 4, Format::RGBA16Float, "Workshop haze"}));
            }
        };
        struct Slot
        {
            G::Buffer upload, packet, gridUpload;
            G::QueuePoint last{};
        };
        constexpr BindingLayout View{0, BindingType::ReadBuffer, sizeof(Camera)};
        constexpr auto Lamps = NGIN::Renderer::LightBindings::layout;
        constexpr auto Post = NGIN::Renderer::DisplayBindings::layout;
        constexpr auto Tex(unsigned slot) -> BindingLayout
        {
            return {slot, BindingType::SampledTexture};
        }
        constexpr auto Sampler(unsigned slot) -> BindingLayout
        {
            return {slot, BindingType::Sampler};
        }
        constexpr std::array Surface{View,       BindingLayout{1, BindingType::ReadBuffer, sizeof(Vertex)},
                                     Tex(2),     Tex(3),
                                     Tex(4),     Sampler(5),
                                     Tex(6),     Tex(7),
                                     Sampler(8), Lamps[0],
                                     Lamps[1]};
        constexpr std::array Mist{View, Tex(1), Lamps[0], Lamps[1]};
        constexpr std::array Combine{View, Tex(1), Tex(2), Tex(3), Tex(4), Sampler(5), Tex(6), Lamps[0], Lamps[1]};
        constexpr std::array Resolve{View, Tex(1), Sampler(2), Post[0], Post[1], Post[2], Post[3]};
        auto ProbeLayout(bool hardware, bool rebound, bool patches) -> std::vector<BindingLayout>
        {
            std::vector<BindingLayout> result{hardware
                                                  ? BindingLayout{0, BindingType::AccelerationStructure}
                                                  : BindingLayout{0, BindingType::ReadBuffer, sizeof(SoftwareWord)},
                                              {1, BindingType::ReadBuffer, sizeof(Hit)},
                                              {2, BindingType::ReadBuffer, sizeof(Camera)},
                                              {3, BindingType::StorageTexture, 0, 1, Format::RGBA32Float},
                                              {4, BindingType::StorageTexture, 0, 1, Format::RGBA32Float}};
            if (rebound)
                result.push_back(Tex(5));
            if (hardware)
                result.push_back({6, BindingType::ReadBuffer, sizeof(SoftwareWord)});
            result.push_back({7, BindingType::ReadBuffer, sizeof(Row)});
            if (patches)
            {
                result.push_back(Tex(8));
                result.push_back(Tex(9)); // Previous complete estimate, never the current UAV.
            }
            return result;
        }
        constexpr Binding Linear{.filter = G::Filter::Linear};
        constexpr Binding Repeat{.filter = G::Filter::Linear, .sampling = {8, true}};
        using Maps = std::array<std::vector<G::Texture>, 3>;

        void Reduce(std::vector<unsigned char>& pixels, unsigned w, unsigned h, bool srgb)
        {
            // In-place box filter. Average colour in linear light.
            static const auto decode = [] {
                std::array<unsigned, 256> table{};
                for (unsigned i = 0; i < 256; i++)
                    table[i] = unsigned(.5 + 16383 * std::pow(i / 255., 2.2));
                return table;
            }();
            static const auto encode = [] {
                std::array<unsigned char, 16384> table{};
                for (unsigned i = 0; i < 16384; i++)
                    table[i] = static_cast<unsigned char>(.5 + 255 * std::pow(i / 16383., 1 / 2.2));
                return table;
            }();
            const unsigned nw = std::max(1u, w / 2), nh = std::max(1u, h / 2);
            unsigned dx = w > 1 ? 4 : 0, dy = h > 1 ? 4 * w : 0;
            for (unsigned y = 0; y < nh; y++)
                for (unsigned x = 0; x < nw; x++)
                    for (unsigned j = 0; j < 4; j++)
                    {
                        const auto* p = pixels.data() + 8 * (y * w + x) + j;
                        pixels[4 * (y * nw + x) + j] =
                            srgb && j < 3
                                ? encode[(decode[p[0]] + decode[p[dx]] + decode[p[dy]] + decode[p[dx + dy]] + 2) / 4]
                                : static_cast<unsigned char>((p[0] + p[dx] + p[dy] + p[dx + dy] + 2) / 4);
                    }
        }
    } // namespace

    struct Renderer::Impl
    {
        G::Device& gpu;
        NGIN::Renderer::Display post{gpu};
        NGIN::Renderer::Lighting lighting{gpu};
        Heap heap{gpu};
        std::unique_ptr<Targets> targets;
        std::array<Slot, 3> slots{};
        unsigned next{};
        std::vector<Maps> materials;
        std::vector<Batch> opaque, glass;
        G::Pipeline pane, mist, downsample, compose, display, filter;
        // The optional second provider shares every mesh, material, BVH,
        // shadow and reflection resource with the selected one.
        struct Transport
        {
            IndirectMode mode{IndirectMode::Off};
            G::Pipeline shade, mirror, probes, rebound;
            G::Texture field, first, anchors, history;
            unsigned batches{}, slice{};
            unsigned columns{18 * 24}, rows{8}, count{};
            bool ready{}, scratchReady{};
        };
        Transport active{}, alternate{};
        IndirectMode lastMode{IndirectMode::Off};
        G::Buffer vertices, indices, full, hits, software, grid;
        ProbeGrid assignment;
        bool hardware{}, lab{};
        unsigned fixedCount{};
        const bool reflections, traceEnabled;
        const unsigned reflectionSize;
        const bool smoothProbes;
        G::AccelerationStructure room;
        G::Texture captures, raw;
        Row partition{};
        float mirrorX{};
        Camera last{};
        bool ready{};
        Stats stats{};

        auto Create(G::PipelineDesc desc) -> G::Pipeline
        {
            Check(SC::ValidatePipeline(desc, gpu.Info().api, SC::InteriorShaders()));
            return heap.Keep(gpu.CreatePipeline(desc));
        }
        void Upload(Material& material)
        {
            auto& maps = materials.emplace_back();
            Heap scratch(gpu);
            auto cmd = Check(gpu.Record(G::Queue::Graphics, "Workshop PBR upload"));
            for (unsigned i = 0; i < 3; i++)
            {
                unsigned w = material.width, h = material.height;
                auto& pixels = material.maps[i];
                auto& chain = maps[i];
                chain = Check(gpu.CreateTextureSet({w, h, i ? Format::RGBA8 : Format::RGBA8Srgb, "Workshop material"},
                                                   std::bit_width(std::max(w, h))));
                heap.handles.insert(heap.handles.end(), chain.begin(), chain.end());
                for (auto texture : chain)
                {
                    const unsigned stride = w * 4, pitch = (stride + 255) & ~255u;
                    auto from = scratch.Keep(gpu.CreateBuffer({pitch * h, Memory::Upload, "PBR mip"}));
                    stats.textureBytes += stride * h;
                    if (stride == pitch)
                        Check(gpu.Write(from, 0, std::as_bytes(std::span(pixels.data(), stride * h))));
                    else
                    {
                        std::vector<std::byte> aligned(h * pitch);
                        for (unsigned y = 0; y < h; y++)
                            std::memcpy(aligned.data() + y * pitch, pixels.data() + y * stride, stride);
                        Check(gpu.Write(from, 0, aligned));
                    }
                    Check(cmd.Barrier(texture, Access::Undefined, Access::CopyDest));
                    Check(cmd.CopyTexture(texture, from, pitch, true));
                    Check(cmd.Barrier(texture, Access::CopyDest, Access::FragmentRead));
                    if (w > 1 || h > 1)
                        Reduce(pixels, w, h, !i);
                    w = std::max(1u, w / 2);
                    h = std::max(1u, h / 2);
                }
            }
            Check(gpu.Wait(Check(gpu.Submit(Check(cmd.Close())))));
            Check(gpu.Collect());
            material = {};
        }
        Impl(G::Device& device, Format format, const std::filesystem::path& directory, Settings settings, Geometry&& geometry)
            : gpu(device), hardware(gpu.Info().rayQueries && !settings.compute), lab(settings.lab),
              reflections(settings.reflections),
              traceEnabled(settings.NeedsRays()),
              reflectionSize(settings.reflectionSize), smoothProbes(settings.smoothProbes)
        {
            if (reflectionSize != 128 && reflectionSize != 256)
                throw std::invalid_argument("Invalid reflection resolution");
            if (!Providers.Supports(settings.indirect))
                throw std::invalid_argument("This indirect mode requires a different rendering provider");
            if (settings.switchable && settings.indirect == IndirectMode::Off)
                throw std::invalid_argument("Live GI selection requires an initial diffuse provider");
            if (settings.patchSize && (settings.indirect != IndirectMode::SurfaceCache ||
                                       !(settings.patchSize >= .08f && settings.patchSize <= .5f)))
                throw std::invalid_argument("Surface patch size must be 0.08 to 0.5 m");
            post.SetDirectory(directory);
            const auto code = [&](const char* name) { return SC::FindShader(name, SC::FormatFor(gpu.Info().api), SC::InteriorShaders()); };
            constexpr auto hdr = Format::RGBA16Float;
            pane = Create({.vertex = code("Workshop.vs"),
                           .fragment = code("Glass.ps"),
                           .bindings = Surface,
                           .colorFormat = hdr,
                           .premultipliedAlpha = true,
                           .label = "Rain glass",
                           .depth = G::DepthMode::GreaterEqual,
                           .depthReadOnly = true});
            mist = Create({.vertex = code("Screen.vs"),
                           .fragment = code("Haze.ps"),
                           .bindings = Mist,
                           .colorFormat = hdr,
                           .label = "Volume"});
            constexpr std::array reduce{View, Tex(1), Sampler(2)};
            downsample = Create({.vertex = code("Screen.vs"),
                                 .fragment = code("Downsample.ps"),
                                 .bindings = reduce,
                                 .colorFormat = hdr,
                                 .label = "Supersample resolve"});
            compose = Create({.vertex = code("Screen.vs"),
                              .fragment = code("Compose.ps"),
                              .bindings = Combine,
                              .colorFormat = hdr,
                              .label = "Gloss"});
            display = Create({.vertex = code("Display.vs"),
                              .fragment = code("Display.ps"),
                              .bindings = Resolve,
                              .colorFormat = format,
                              .label = "After Hours"});
            for (auto& s : slots)
            {
                if (traceEnabled)
                    s.gridUpload =
                        heap.Keep(gpu.CreateBuffer({sizeof(ProbeGrid::Packet), Memory::Upload, "Probe lights upload"}));
                s.upload = heap.Keep(gpu.CreateBuffer({sizeof(Camera), Memory::Upload, "View upload"}));
                s.packet = heap.Keep(gpu.CreateBuffer({sizeof(Camera), Memory::Device, "View"}));
            }
            if (traceEnabled)
                grid = heap.Keep(gpu.CreateBuffer({sizeof(ProbeGrid::Packet), Memory::Device, "Probe lights"}));
            auto& shop = geometry;
            partition = geometry.partition;
            stats.triangles = unsigned(shop.indices.size() / 3);
            opaque = std::move(shop.opaque);
            glass = std::move(shop.glass);
            // Parallel X-facing sheets share the innermost reflector.
            if (!glass.empty())
                mirrorX = std::ranges::min_element(glass, {}, [](const Batch& b) { return b.center[0]; })->center[0];
            for (auto& material : shop.materials)
                Upload(material);
            lighting.SetGeometry(shop.casters, shop.shutterStart, shop.cartStart);
            Heap scratch(gpu);
            auto cmd = Check(gpu.Record(G::Queue::Graphics, "Workshop mesh upload"));
            const auto upload = [&](auto& data, Access access) {
                auto bytes = std::as_bytes(std::span(data));
                auto src = scratch.Keep(gpu.CreateBuffer({bytes.size(), Memory::Upload, "Mesh upload"}));
                auto dest = heap.Keep(gpu.CreateBuffer({bytes.size(), Memory::Device, "Mesh"}));
                Check(gpu.Write(src, 0, bytes));
                Check(cmd.Barrier(dest, Access::Undefined, Access::CopyDest));
                Check(cmd.CopyBuffer(src, 0, dest, 0, bytes.size()));
                Check(cmd.Barrier(dest, Access::CopyDest, access));
                return dest;
            };
            std::array tri{0u, 1u, 2u};
            full = upload(tri, Access::IndexRead);
            vertices = upload(shop.vertices, Access::VertexRead);
            indices = upload(shop.indices, Access::IndexRead);
            const auto prepare = [&](Transport &t, IndirectMode mode) {
                t.mode = mode;
                const bool patches = t.mode == IndirectMode::SurfaceCache;
                std::vector<BindingLayout> surface(Surface.begin(), Surface.end());
                if (patches)
                    surface.push_back(Tex(11));
                constexpr std::array extra{G::ColorTarget{hdr}, G::ColorTarget{hdr}};
                t.shade = Create({.vertex = code("Workshop.vs"),
                                  .fragment = code(patches ? "PatchShade.ps" : "Workshop.ps"),
                                  .bindings = surface,
                                  .colorFormat = hdr,
                                  .label = "Shop materials",
                                  .depth = G::DepthMode::GreaterEqual,
                                  .additionalColors = extra});
                if (reflections)
                    t.mirror = Create({.vertex = code("Mirror.vs"),
                                       .fragment = code(patches ? "PatchMirror.ps" : "Mirror.ps"),
                                       .bindings = surface,
                                       .colorFormat = hdr,
                                       .label = "Reflected workshop",
                                       .depth = G::DepthMode::GreaterEqual});
                if (!traceEnabled)
                {
                    t.field = materials.front().front().front();
                    return;
                }
                if (patches)
                {
                    const auto spacing = settings.patchSize ? settings.patchSize : (lab ? .08f : .16f);
                    const auto layout =
                        SurfacePatches::Build(shop.triangles, shop.cartTriangles, spacing,
                                              [&](std::size_t i) { return XYZ(shop.hits[i].normalAndFixture); });
                    t.count = layout.count;
                    t.columns = SurfacePatches::Width;
                    t.rows = (layout.count + t.columns - 1) / t.columns;
                    t.anchors = heap.Keep(gpu.CreateTexture({t.columns, unsigned(layout.records.size() / t.columns),
                                                             Format::RGBA32Float, "Surface anchors"}));
                    auto bytes = std::as_bytes(std::span(layout.records));
                    auto transfer = scratch.Keep(gpu.CreateBuffer({bytes.size(), Memory::Upload, "Surface anchors"}));
                    Check(gpu.Write(transfer, 0, bytes));
                    Check(cmd.Barrier(t.anchors, Access::Undefined, Access::CopyDest));
                    Check(cmd.CopyTexture(t.anchors, transfer, t.columns * sizeof(Row), true));
                    Check(cmd.Barrier(t.anchors, Access::CopyDest, Access::ComputeRead));
                }
                const auto createField = [&](const char *label) {
                    const auto w = t.mode == IndirectMode::Off ? 1u : patches ? t.columns * 2 : t.columns;
                    const auto h = t.mode == IndirectMode::Off ? 1u : patches ? t.rows : 96u;
                    return heap.Keep(gpu.CreateTexture({w, h, Format::RGBA32Float, label, true}));
                };
                if (patches) t.history = createField("Previous surface estimate");
                t.field = createField(patches ? "Surface irradiance" : "Irradiance and moments");
                if (t.mode != IndirectMode::Off)
                    t.first = createField("First diffuse bounce");
                auto primary = hardware ? "Probes.ray.cs" : "Traverse.cs";
                auto secondary = hardware ? "Rebound.ray.cs" : "ReboundSoft.cs";
                if (patches)
                {
                    primary = hardware ? "PatchTrace.ray.cs" : "PatchTrace.cs";
                    secondary = hardware ? "PatchRebound.ray.cs" : "PatchRebound.cs";
                }
                t.probes = Create({.compute = code(primary),
                                   .bindings = ProbeLayout(hardware, false, patches),
                                   .label = patches ? "Workshop surface cache" : "Workshop probes"});
                if (t.mode != IndirectMode::Off)
                    t.rebound = Create({.compute = code(secondary),
                                        .bindings = ProbeLayout(hardware, true, patches),
                                        .label = "Second diffuse bounce"});
            };
            prepare(active, settings.indirect);
            if (settings.switchable)
                prepare(alternate, settings.indirect == IndirectMode::SurfaceCache ? IndirectMode::IrradianceProbes
                                                                                   : IndirectMode::SurfaceCache);
            // The direct-only path needs valid descriptor bindings, but no
            // ray geometry, transport pipelines or full-size atlas storage.
            if (!traceEnabled)
            {
                captures = materials.front().front().front();
                Check(gpu.Wait(Check(gpu.Submit(Check(cmd.Close())))));
                return;
            }
            if (reflections)
            {
                captures = heap.Keep(gpu.CreateTexture(
                    {reflectionSize, 27 * reflectionSize, Format::RGBA32Float, "Shop reflections", true}));
                raw = heap.Keep(gpu.CreateTexture(
                    {reflectionSize, 9 * reflectionSize, Format::RGBA32Float, "Unfiltered radiance", true}));
                constexpr std::array blur{Tex(0), BindingLayout{1, BindingType::StorageTexture, 0, 1, Format::RGBA32Float}};
                filter = Create({.compute = code("Filter.cs"), .bindings = blur, .label = "Reflection filter"});
            }
            else
            {
                captures = materials.front().front().front();
                raw = heap.Keep(gpu.CreateTexture({1, 1, Format::RGBA32Float, "Unused capture output", true}));
            }
            hits = upload(shop.hits, Access::ComputeRead);
            fixedCount = unsigned(shop.triangles.size() / 3);
            if (hardware)
                room = heap.Keep(gpu.CreateAccelerationStructure(shop.triangles));
            auto tree = BuildSoftware(hardware ? std::span<const Vec>{} : std::span<const Vec>(shop.triangles),
                                      shop.cartTriangles);
            software = upload(tree, Access::ComputeRead);
            Check(gpu.Wait(Check(gpu.Submit(Check(cmd.Close())))));
        }

        auto Render(const Frame& f, G::Texture target, unsigned width, unsigned height, G::Rect r, Access before,
                    G::Buffer readback, unsigned pitch, bool present, G::Buffer linear) -> Stats
        {
            const unsigned w = NGIN::Renderer::RenderSize(r.width, f.aa);
            const unsigned h = NGIN::Renderer::RenderSize(r.height, f.aa);
            const bool supersample = w != r.width || h != r.height;
            if (!targets || targets->width != w || targets->height != h || targets->outputWidth != r.width ||
                targets->outputHeight != r.height)
                targets = std::make_unique<Targets>(gpu, w, h, r.width, r.height, reflections);
            auto& rt = *targets;
            auto& s = slots[next];
            if (s.last.value)
                Check(gpu.Wait(s.last));
            Check(gpu.Collect());
            stats.patches = active.count;
            const auto rays = active.mode == IndirectMode::Off ? 0u : f.rays;
            const bool glossy = reflections && f.reflections;
            const bool patches = active.mode == IndirectMode::SurfaceCache;
            const bool changed = traceEnabled && assignment.Update(f.lights, rays || glossy ? f.bounceLights : 0u);
            Camera c = MakeCamera(f, width, height, r, lab, fixedCount, unsigned(assignment.active.size()));
            // Fixed for the renderer lifetime, like the reflection atlas.
            c.partition = partition;
            c.scene = {mirrorX, float(f.sampleBounceLight), 0, 0};
            stats.motion = XYZ(c.options);
            c.quality[3] = float(smoothProbes);
            c.features[1] = float(rays);
            c.features[3] = float(glossy);
            c.target = {1.f / w, 1.f / h, float(f.gtao && rays && !lab), 0};
            if (!f.surfaceBatches || f.surfaceBatches > 256)
                throw std::invalid_argument("Surface batches must be in [1, 256]");
            if (f.surfaceSlices < 1 || f.surfaceSlices > 32 || (f.surfaceSlices & (f.surfaceSlices - 1)) ||
                !(f.surfaceLimit >= 1 && f.surfaceLimit <= 1024))
                throw std::invalid_argument("Surface slices must be a power of two up to 32 and limit in [1, 1024]");
            c.refinement = {f.surfaceLimit, float(f.surfaceSlices), 0, 0};
            stats.rebuilt = traceEnabled && (changed || !ready || lastMode != active.mode || !last.SameCache(c) ||
                                             (patches && (active.batches > f.surfaceBatches ||
                                                          (active.batches == f.surfaceBatches && active.slice))));
            if (stats.rebuilt) active.batches = active.slice = 0;
            stats.refined = patches && rays && !stats.rebuilt && active.batches < f.surfaceBatches;
            const bool update = stats.rebuilt || stats.refined;
            // Do the complete first solve immediately. Spread subsequent solves
            // across frames, finishing every scratch texel before sampling it.
            const bool twice = f.bounces == 2 && rays;
            const unsigned steps = stats.refined ? f.surfaceSlices : 1;
            const bool separate = twice && steps > 1;
            const unsigned stripes = separate ? steps / 2 : steps;
            const bool firstOnly = separate && active.slice < stripes;
            c.refinement[2] = float(stripes);
            c.refinement[3] = float(active.slice % stripes);
            c.target[3] = float(active.batches);
            const auto submit = [&](G::CommandRecorder& cmd) { return Check(gpu.Submit(Check(cmd.Close()))); };
            auto record = [&](const char* name) { return Check(gpu.Record(G::Queue::Graphics, name)); };
            auto shadows = record("Local shadows");
            Check(gpu.Write(s.upload, 0, std::as_bytes(std::span(&c, 1))));
            Check(shadows.Barrier(s.packet, s.last.value ? Access::VertexRead : Access::Undefined, Access::CopyDest));
            Check(shadows.CopyBuffer(s.upload, 0, s.packet, 0, sizeof(c)));
            if (traceEnabled && (!ready || changed))
            {
                auto bytes = std::as_bytes(std::span(&assignment.packet, 1));
                Check(gpu.Write(s.gridUpload, 0, bytes));
                Check(shadows.Barrier(grid, ready ? Access::ComputeRead : Access::Undefined, Access::CopyDest));
                Check(shadows.CopyBuffer(s.gridUpload, 0, grid, 0, bytes.size()));
                Check(shadows.Barrier(grid, Access::CopyDest, Access::ComputeRead));
            }
            Check(
                shadows.Barrier(s.packet, Access::CopyDest, update ? Access::ComputeRead : Access::VertexRead));
            auto b = lighting.Prepare(shadows, f.lights,
                                      {f.eye, f.forward, XYZ(c.rightAspect), XYZ(c.upDoor), f.tanHalfFov,
                                       c.rightAspect[3], f.shadowResolution, f.softShadows, f.shadowPolicy},
                                      next, f.shadows, f.shutter, f.brute, XYZ(c.options));
            stats.local = b.stats;
            stats.bounced = rays ? assignment.used : 0;
            stats.peakBounce = assignment.peak;
            stats.clippedCells = assignment.clipped;
            stats.rays = unsigned(c.features[1]);
            submit(shadows);
            if (update)
            {
                auto trace = record(patches ? "Surface refresh" : "Probe refresh");
                if (patches && active.ready)
                    Check(trace.Barrier(active.anchors, Access::FragmentRead, Access::ComputeRead));
                if (patches && !firstOnly)
                {
                    std::swap(active.field, active.history);
                    Check(trace.Barrier(active.history, active.ready ? Access::FragmentRead : Access::Undefined,
                                        Access::ComputeRead));
                }
                const auto beforeField = patches ? Access::ComputeRead : Access::FragmentRead;
                if (!firstOnly)
                    Check(trace.Barrier(active.field, active.ready ? beforeField : Access::Undefined, Access::ComputeWrite));
                Check(trace.Barrier(raw, ready ? Access::ComputeRead : Access::Undefined, Access::ComputeWrite));
                const auto solve = [&](G::Texture output, bool second, bool withCapture) {
                    std::vector<Binding> inputs{hardware ? Binding{room} : Binding{software}, Binding{hits},
                                                Binding{s.packet}, Binding{output}, Binding{raw}};
                    if (second)
                        inputs.push_back(Binding{active.first});
                    if (hardware)
                        inputs.push_back(Binding{software});
                    inputs.push_back(Binding{grid});
                    if (patches)
                    {
                        inputs.push_back(Binding{active.anchors});
                        inputs.push_back(Binding{active.history});
                    }
                    Check(trace.Bind(second ? active.rebound : active.probes, inputs));
                    Check(trace.Dispatch(active.columns, withCapture ? active.rows + (reflectionSize / 8) * 9 : active.rows));
                };
                if (twice && (!separate || firstOnly))
                {
                    Check(trace.Barrier(active.first, active.scratchReady ? Access::ComputeRead : Access::Undefined,
                                        Access::ComputeWrite));
                    solve(active.first, false, false);
                    Check(trace.Barrier(active.first, Access::ComputeWrite, Access::ComputeRead));
                    active.scratchReady = true;
                }
                if (!firstOnly) solve(active.field, twice, glossy && stats.rebuilt);
                Check(trace.Barrier(raw, Access::ComputeWrite, Access::ComputeRead));
                if (reflections && stats.rebuilt)
                {
                    Check(trace.Barrier(captures, ready ? Access::FragmentRead : Access::Undefined, Access::ComputeWrite));
                    if (glossy)
                    {
                        Check(trace.Bind(filter, std::array{Binding{raw}, Binding{captures}}));
                        Check(trace.Dispatch(reflectionSize / 8, (reflectionSize / 8) * 9));
                    }
                    Check(trace.Barrier(captures, Access::ComputeWrite, Access::FragmentRead));
                }
                if (patches)
                    Check(trace.Barrier(active.anchors, Access::ComputeRead, Access::FragmentRead));
                if (!firstOnly) Check(trace.Barrier(active.field, Access::ComputeWrite, Access::FragmentRead));
                Check(trace.Barrier(s.packet, Access::ComputeRead, Access::VertexRead));
                submit(trace);
                if (patches && rays && ++active.slice == steps)
                {
                    active.slice = 0;
                    ++active.batches;
                }
                active.ready = true;
                lastMode = active.mode;
                last = c;
                ready = true;
            }

            stats.accumulatedBatches = active.batches;
            auto lit = record("Workshop opaque");
            Check(lit.Barrier(rt.depth, rt.initial, Access::DepthWrite));
            for (auto tex : {rt.scene, rt.normals, rt.indirect})
                Check(lit.Barrier(tex, rt.initial, Access::ColorAttachment));
            Check(lit.BeginAttachments(std::array{G::ColorAttachment{rt.scene}, G::ColorAttachment{rt.normals},
                                                  G::ColorAttachment{rt.indirect}},
                                       {rt.depth, 0}));
            Check(lit.SetIndexBuffer(indices));
            const Binding packet{s.packet}, mesh{vertices}, lights{b.lights}, atlas{b.atlas}, environment{captures};
            const auto map = [&](Batch batch, unsigned i) { return Binding{.mipChain = materials[batch.material][i]}; };
            stats.draws = 0;
            const auto surfaces = [&](G::CommandRecorder& cmd, G::Pipeline pipeline) {
                for (auto& batch : opaque)
                {
                    const std::array inputs{packet,
                                            mesh,
                                            map(batch, 0),
                                            map(batch, 1),
                                            map(batch, 2),
                                            Repeat,
                                            Binding{active.field},
                                            environment,
                                            Linear,
                                            lights,
                                            atlas,
                                            Binding{active.anchors}};
                    Check(cmd.Bind(pipeline, std::span(inputs).first(Surface.size() + unsigned(patches))));
                    Check(cmd.DrawIndexed({batch.count, 1, batch.first, 0, 0}));
                    ++stats.draws;
                }
            };
            surfaces(lit, active.shade);
            Check(lit.EndRendering());
            Check(lit.Barrier(rt.indirect, Access::ColorAttachment, Access::FragmentRead));
            Check(lit.Barrier(rt.normals, Access::ColorAttachment, Access::FragmentRead));
            Check(lit.Barrier(rt.depth, Access::DepthWrite, Access::DepthRead));
            submit(lit);
            // The plane is behind the view when even the rightmost
            // frustum ray points away from the window.
            const float edge = c.forwardTan[0] + c.forwardTan[3] * (std::abs(c.rightAspect[0]) * c.rightAspect[3] +
                                                                    std::abs(c.upDoor[0]));
            auto reflection = record("Window reflection");
            Check(NGIN::Renderer::PlanarReflection(reflection, rt.mirror, rt.mirrorDepth, rt.initial,
                [&]() -> G::Result<void> {
                    if (f.glass && !glass.empty() && glossy && edge > 0 && f.eye[0] < mirrorX)
                    {
                        Check(reflection.SetIndexBuffer(indices));
                        surfaces(reflection, active.mirror);
                    }
                    return {};
                }));
            submit(reflection);
            auto window = record("Sorted glass");
            if (f.glass)
            {
                // Parallel panes have an exact order by distance along
                // their shared normal, even at grazing viewing angles.
                const auto distance = [&](const Batch& batch) { return std::abs(batch.center[0] - f.eye[0]); };
                const auto draw = [&](const Batch& batch) -> G::Result<void> {
                    if (auto result = window.SetIndexBuffer(indices); !result)
                        return result;
                    if (auto result = window.Bind(pane, std::array{packet, mesh, map(batch, 0), map(batch, 1),
                                                                   map(batch, 2), Repeat, Binding{rt.mirror},
                                                                   environment, Linear, lights, atlas});
                        !result)
                        return result;
                    return window.DrawIndexed({batch.count, 1, batch.first, 0, 0});
                };
                Check(NGIN::Renderer::SortedTransparency(window, rt.scene, rt.depth, std::span(glass), distance, draw));
                stats.draws += unsigned(glass.size());
            }
            Check(window.Barrier(rt.depth, Access::DepthRead, Access::FragmentRead));
            Check(window.Barrier(rt.scene, Access::ColorAttachment, Access::FragmentRead));
            submit(window);

            auto screen = [&](G::CommandRecorder& cmd, G::Pipeline pipeline, G::Texture out, const auto& bindings) {
                Check(cmd.Barrier(out, rt.initial, Access::ColorAttachment));
                Check(cmd.BeginRendering(out, {}));
                Check(cmd.Bind(pipeline, bindings));
                Check(cmd.SetIndexBuffer(full));
                Check(cmd.DrawIndexed({3, 1, 0, 0, 0}));
                Check(cmd.EndRendering());
                Check(cmd.Barrier(out, Access::ColorAttachment, Access::FragmentRead));
            };
            auto fog = record("Volume");
            screen(fog, mist, rt.haze, std::array{packet, Binding{rt.depth}, lights, atlas});
            submit(fog);
            auto combine = record("Contact and gloss");
            screen(combine, compose, rt.hdr,
                   std::array{packet, Binding{rt.depth}, Binding{rt.scene}, Binding{rt.normals}, Binding{rt.haze},
                              Linear, Binding{rt.indirect}, lights, atlas});
            if (f.layer)
            {
                Check(combine.Barrier(rt.hdr, Access::FragmentRead, Access::ColorAttachment));
                f.layer->Draw(combine, rt.hdr, rt.depth, w, h, c.eyeTime, c.forwardTan, c.rightAspect, c.upDoor);
                Check(combine.Barrier(rt.hdr, Access::ColorAttachment, Access::FragmentRead));
            }
            const auto hdr = supersample ? rt.reduced : rt.hdr;
            if (supersample)
                screen(combine, downsample, hdr, std::array{packet, Binding{rt.hdr}, Linear});
            if (linear.device)
            {
                Check(combine.Barrier(hdr, Access::FragmentRead, Access::CopySource));
                Check(combine.CopyTexture(hdr, linear, (r.width * 8 + 255) & ~255u, false));
                Check(combine.Barrier(linear, Access::CopyDest, Access::HostRead));
                Check(combine.Barrier(hdr, Access::CopySource, Access::FragmentRead));
            }
            submit(combine);
            auto meter = record("Exposure and bloom");
            auto fx = post.Prepare(meter, hdr, r.width, r.height, f.display, 1, next);
            submit(meter);
            auto finish = record("Film");
            if (before != Access::ColorAttachment)
                Check(finish.Barrier(target, before, Access::ColorAttachment));
            Check(finish.BeginRendering(target, {.preserve = before == Access::ColorAttachment}));
            Check(finish.Scissor(r));
            Check(finish.Bind(display, std::array{packet, Binding{hdr}, Linear, Binding{fx.parameters}, Binding{fx.lut},
                                                  Binding{fx.meter}, Binding{fx.bloom}}));
            Check(finish.SetIndexBuffer(full));
            Check(finish.DrawIndexed({3, 1, 0, 0, 0}));
            Check(finish.EndRendering());
            if (readback.device)
            {
                if (before == Access::CopySource)
                    Check(finish.Barrier(readback, Access::HostRead, Access::CopyDest));
                Check(finish.Barrier(target, Access::ColorAttachment, Access::CopySource));
                Check(finish.CopyTexture(target, readback, pitch, false));
                Check(finish.Barrier(readback, Access::CopyDest, Access::HostRead));
            }
            if (present)
                Check(finish.Barrier(target, Access::ColorAttachment, Access::Present));
            s.last = submit(finish);
            rt.initial = Access::FragmentRead;
            next = (next + 1) % slots.size();
            return stats;
        }
    };
    Renderer::Renderer(G::Device& gpu, G::Format format, const std::filesystem::path& directory, Settings settings, Geometry&& geometry)
        : m_impl(std::make_unique<Impl>(gpu, format, directory, settings, std::move(geometry)))
    {
    }
    Renderer::~Renderer() = default;
    auto Renderer::Draw(const Frame& f, G::Texture target, unsigned w, unsigned h, G::Rect r, G::Access before,
                        G::Buffer readback, unsigned pitch, bool present, G::Buffer linear) -> Stats
    {
        return m_impl->Render(f, target, w, h, r, before, readback, pitch, present, linear);
    }
    void Renderer::SelectIndirect(IndirectMode mode)
    {
        if (m_impl->active.mode == mode) return;
        if (mode == IndirectMode::Off || mode != m_impl->alternate.mode)
            throw std::invalid_argument("Requested diffuse provider was not prepared");
        std::swap(m_impl->active, m_impl->alternate);
    }
    void Renderer::Drain()
    {
        for (auto& s : m_impl->slots)
            if (s.last.value)
                Check(m_impl->gpu.Wait(s.last));
        Check(m_impl->gpu.Collect());
    }
} // namespace NGIN::Renderer::Interior
