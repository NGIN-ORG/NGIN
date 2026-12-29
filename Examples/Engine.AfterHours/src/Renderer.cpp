#include "Shop.hpp"
#include <NGIN/ShaderCompiler/Graphics.hpp>
#include <NGIN/Renderer/Transparency.hpp>
#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>
#include <stdexcept>
#include <utility>

namespace AfterHours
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
        struct Emitter
        {
            Row positionRange, powerRadius, axisOuter, inner;
            auto operator==(const Emitter&) const -> bool = default;
        };
        struct Camera
        {
            Row eyeTime, forwardTan, rightAspect, upDoor, region, features, options;
            std::array<Row, 16> bulb;
            std::array<Emitter, 8> sources;

            auto SameCache(const Camera& c) const -> bool
            {
                return features[0] == c.features[0] && features[1] == c.features[1] && features[3] == c.features[3] &&
                       upDoor[3] == c.upDoor[3] && bulb == c.bulb && sources == c.sources;
            }
        };
        static_assert(sizeof(Camera) == 880 && sizeof(Vertex) == 48 && sizeof(Hit) == 32);

        auto MakeCamera(const Frame& f, unsigned w, unsigned h, G::Rect r, bool hardware) -> Camera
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
            c.features = {0, hardware ? float(f.rays) : 0, float(f.fog), float(f.reflections)};
            unsigned active = 0;
            for (const auto& light : f.lights)
            {
                if (light.id == 5)
                    c.options = {light.position[0] - 2.19f, light.position[1] - 1.14f, light.position[2] + 5.24f};
                if (!light.enabled || light.intensity <= 0)
                    continue;
                auto p = light.position, d = light.direction, b = light.color;
                for (auto& channel : b)
                    channel *= light.intensity;
                if (light.id < c.bulb.size())
                    c.bulb[light.id] = {b[0], b[1], b[2], 1};
                if (active >= std::min(f.bounceLights, 8u) || !hardware)
                    continue;
                const float len = std::hypot(d[0], d[1], d[2]);
                const auto cone = [](float angle) { return std::cos(angle * .0174532925f); };
                c.sources[active++] = {{p[0], p[1], p[2], light.range},
                                       {b[0], b[1], b[2], light.radius},
                                       {d[0] / len, d[1] / len, d[2] / len, light.spot ? cone(light.outer) : -2},
                                       {cone(light.inner)}};
            }
            c.features[0] = float(active);
            return c;
        }
        auto XYZ(Row v) -> Vec
        {
            return {v[0], v[1], v[2]};
        }
        struct Targets
        {
            Heap heap;
            unsigned width, height;
            G::Texture depth, scene, normals, hdr, haze, mirror, mirrorDepth, reduced{};
            Access initial{Access::Undefined};
            Targets(G::Device& gpu, unsigned w, unsigned h, bool supersample) : heap(gpu), width(w), height(h)
            {
                if (supersample)
                    reduced = heap.Keep(gpu.CreateTexture({w / 2, h / 2, Format::RGBA16Float, "Supersample resolve"}));
                depth = heap.Keep(gpu.CreateTexture({w, h, Format::D32Float, "Opaque depth"}));
                scene = heap.Keep(gpu.CreateTexture({w, h, Format::RGBA16Float, "Surface radiance"}));
                normals = heap.Keep(gpu.CreateTexture({w, h, Format::RGBA16Float, "Normal and roughness"}));
                hdr = heap.Keep(gpu.CreateTexture({w, h, Format::RGBA16Float, "Linear workshop"}));
                const unsigned mw = (w + 1) / 2, mh = (h + 1) / 2;
                mirror = heap.Keep(gpu.CreateTexture({mw, mh, Format::RGBA16Float, "Window reflection"}));
                mirrorDepth = heap.Keep(gpu.CreateTexture({mw, mh, Format::D32Float, "Window depth"}));
                haze = heap.Keep(gpu.CreateTexture({(w + 3) / 4, (h + 3) / 4, Format::RGBA16Float, "Workshop haze"}));
            }
        };
        struct Slot
        {
            G::Buffer upload, packet;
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
        constexpr std::array Combine{View, Tex(1), Tex(2), Tex(3), Tex(4), Sampler(5)};
        constexpr std::array Resolve{View, Tex(1), Sampler(2), Post[0], Post[1], Post[2], Post[3]};
        constexpr std::array Cache{BindingLayout{0, BindingType::AccelerationStructure},
                                   BindingLayout{1, BindingType::ReadBuffer, sizeof(Hit)},
                                   BindingLayout{2, BindingType::ReadBuffer, sizeof(Camera)},
                                   BindingLayout{3, BindingType::StorageTexture, 0, 1, Format::RGBA32Float},
                                   BindingLayout{4, BindingType::StorageTexture, 0, 1, Format::RGBA32Float}};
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
        G::Pipeline shade, mirror, pane, mist, downsample, compose, display, probes, filter;
        G::Buffer vertices, indices, full, hits;
        G::AccelerationStructure room;
        G::Texture field, captures, raw;
        Camera last{};
        bool ready{};
        Stats stats{};

        auto Create(G::PipelineDesc desc) -> G::Pipeline
        {
            Check(SC::ValidatePipeline(desc, gpu.Info().api));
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
        Impl(G::Device& device, Format format, const std::filesystem::path& directory) : gpu(device)
        {
            post.SetDirectory(directory);
            const auto code = [&](const char* name) { return SC::FindShader(name, SC::FormatFor(gpu.Info().api)); };
            constexpr auto hdr = Format::RGBA16Float;
            constexpr std::array extra{G::ColorTarget{hdr}};
            shade = Create({.vertex = code("Workshop.vs"),
                            .fragment = code("Workshop.ps"),
                            .bindings = Surface,
                            .colorFormat = hdr,
                            .label = "Shop materials",
                            .depth = G::DepthMode::GreaterEqual,
                            .additionalColors = extra});
            mirror = Create({.vertex = code("Mirror.vs"),
                             .fragment = code("Mirror.ps"),
                             .bindings = Surface,
                             .colorFormat = hdr,
                             .label = "Reflected workshop",
                             .depth = G::DepthMode::GreaterEqual});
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
                s.upload = heap.Keep(gpu.CreateBuffer({sizeof(Camera), Memory::Upload, "View upload"}));
                s.packet = heap.Keep(gpu.CreateBuffer({sizeof(Camera), Memory::Device, "View"}));
            }
            Shop shop(directory);
            stats.triangles = unsigned(shop.indices.size() / 3);
            opaque = std::move(shop.opaque);
            glass = std::move(shop.glass);
            for (auto& material : shop.materials)
                Upload(material);
            lighting.SetGeometry(shop.casters, shop.shutterStart);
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
            const bool hardware = gpu.Info().rayQueries;
            field = heap.Keep(gpu.CreateTexture({432, 96, Format::RGBA32Float, "Irradiance and moments", hardware}));
            captures = heap.Keep(gpu.CreateTexture({128, 3456, Format::RGBA32Float, "Shop reflections", hardware}));
            if (hardware)
            {
                raw = heap.Keep(gpu.CreateTexture({128, 1152, Format::RGBA32Float, "Unfiltered radiance", true}));
                constexpr std::array blur{Tex(0),
                                          BindingLayout{1, BindingType::StorageTexture, 0, 1, Format::RGBA32Float}};
                filter = Create({.compute = code("Filter.cs"), .bindings = blur, .label = "Reflection filter"});
                probes = Create({.compute = code("Probes.ray.cs"), .bindings = Cache, .label = "Workshop probes"});
                hits = upload(shop.hits, Access::ComputeRead);
                room = heap.Keep(gpu.CreateAccelerationStructure(shop.triangles));
            }
            else
            {
                for (auto image : {field, captures})
                {
                    Check(cmd.Barrier(image, Access::Undefined, Access::ColorAttachment));
                    Check(cmd.BeginRendering(image, {}));
                    Check(cmd.EndRendering());
                    Check(cmd.Barrier(image, Access::ColorAttachment, Access::FragmentRead));
                }
            }
            Check(gpu.Wait(Check(gpu.Submit(Check(cmd.Close())))));
        }

        auto Render(const Frame& f, G::Texture target, unsigned width, unsigned height, G::Rect r, Access before,
                    G::Buffer readback, unsigned pitch, bool present, G::Buffer linear) -> Stats
        {
            const unsigned scale = f.supersample ? 2 : 1;
            if (!targets || targets->width != r.width * scale || targets->height != r.height * scale ||
                bool(targets->reduced.device) != f.supersample)
                targets = std::make_unique<Targets>(gpu, r.width * scale, r.height * scale, f.supersample);
            auto& rt = *targets;
            auto& s = slots[next];
            if (s.last.value)
                Check(gpu.Wait(s.last));
            Check(gpu.Collect());
            const Camera c = MakeCamera(f, width, height, r, gpu.Info().rayQueries);
            const auto submit = [&](G::CommandRecorder& cmd) { return Check(gpu.Submit(Check(cmd.Close()))); };
            auto record = [&](const char* name) { return Check(gpu.Record(G::Queue::Graphics, name)); };
            auto shadows = record("Local shadows");
            Check(gpu.Write(s.upload, 0, std::as_bytes(std::span(&c, 1))));
            Check(shadows.Barrier(s.packet, s.last.value ? Access::VertexRead : Access::Undefined, Access::CopyDest));
            Check(shadows.CopyBuffer(s.upload, 0, s.packet, 0, sizeof(c)));
            stats.rebuilt = gpu.Info().rayQueries && (!ready || !last.SameCache(c));
            Check(
                shadows.Barrier(s.packet, Access::CopyDest, stats.rebuilt ? Access::ComputeRead : Access::VertexRead));
            auto b =
                lighting.Prepare(shadows, f.lights,
                                 {f.eye, f.forward, XYZ(c.rightAspect), XYZ(c.upDoor), f.tanHalfFov, c.rightAspect[3]},
                                 next, f.shadows, f.shutter, f.brute);
            stats.local = b.stats;
            stats.bounced = c.features[1] ? unsigned(c.features[0]) : 0;
            stats.rays = unsigned(c.features[1]);
            submit(shadows);
            if (stats.rebuilt)
            {
                auto trace = record("Probe refresh");
                for (auto image : {field, captures})
                    Check(trace.Barrier(image, ready ? Access::FragmentRead : Access::Undefined, Access::ComputeWrite));
                Check(trace.Barrier(raw, ready ? Access::ComputeRead : Access::Undefined, Access::ComputeWrite));
                Check(trace.Bind(
                    probes, std::array{Binding{room}, Binding{hits}, Binding{s.packet}, Binding{field}, Binding{raw}}));
                Check(trace.Dispatch(432, 8 + 16 * 9));
                Check(trace.Barrier(raw, Access::ComputeWrite, Access::ComputeRead));
                Check(trace.Bind(filter, std::array{Binding{raw}, Binding{captures}}));
                Check(trace.Dispatch(16, 144));
                for (auto image : {field, captures})
                    Check(trace.Barrier(image, Access::ComputeWrite, Access::FragmentRead));
                Check(trace.Barrier(s.packet, Access::ComputeRead, Access::VertexRead));
                submit(trace);
                last = c;
                ready = true;
            }

            auto lit = record("Workshop opaque");
            Check(lit.Barrier(rt.depth, rt.initial, Access::DepthWrite));
            for (auto tex : {rt.scene, rt.normals})
                Check(lit.Barrier(tex, rt.initial, Access::ColorAttachment));
            Check(lit.BeginAttachments(std::array{G::ColorAttachment{rt.scene}, G::ColorAttachment{rt.normals}},
                                       {rt.depth, 0}));
            Check(lit.SetIndexBuffer(indices));
            const Binding packet{s.packet}, mesh{vertices}, lights{b.lights}, atlas{b.atlas}, environment{captures};
            const auto map = [&](Batch batch, unsigned i) { return Binding{.mipChain = materials[batch.material][i]}; };
            stats.draws = 0;
            const auto surfaces = [&](G::CommandRecorder& cmd, G::Pipeline pipeline) {
                for (auto& batch : opaque)
                {
                    Check(cmd.Bind(pipeline, std::array{packet, mesh, map(batch, 0), map(batch, 1), map(batch, 2),
                                                        Repeat, Binding{field}, environment, Linear, lights, atlas}));
                    Check(cmd.DrawIndexed({batch.count, 1, batch.first, 0, 0}));
                    ++stats.draws;
                }
            };
            surfaces(lit, shade);
            Check(lit.EndRendering());
            Check(lit.Barrier(rt.normals, Access::ColorAttachment, Access::FragmentRead));
            Check(lit.Barrier(rt.depth, Access::DepthWrite, Access::DepthRead));
            submit(lit);
            // The plane is behind the view when even the rightmost
            // frustum ray points away from the window.
            const float edge = c.forwardTan[0] + c.forwardTan[3] * (std::abs(c.rightAspect[0]) * c.rightAspect[3] +
                                                                    std::abs(c.upDoor[0]));
            auto reflection = record("Window reflection");
            Check(reflection.Barrier(rt.mirror, rt.initial, Access::ColorAttachment));
            Check(reflection.Barrier(rt.mirrorDepth, rt.initial, Access::DepthWrite));
            Check(reflection.BeginAttachments(std::array{G::ColorAttachment{rt.mirror}}, {rt.mirrorDepth, 0}));
            if (f.glass && f.reflections && edge > 0 && f.eye[0] < 4.42f)
            {
                Check(reflection.SetIndexBuffer(indices));
                surfaces(reflection, mirror);
            }
            Check(reflection.EndRendering());
            Check(reflection.Barrier(rt.mirror, Access::ColorAttachment, Access::FragmentRead));
            Check(reflection.Barrier(rt.mirrorDepth, Access::DepthWrite, Access::FragmentRead));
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
                              Linear});
            const auto hdr = f.supersample ? rt.reduced : rt.hdr;
            if (f.supersample)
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
    Renderer::Renderer(G::Device& gpu, G::Format format, const std::filesystem::path& directory)
        : m_impl(std::make_unique<Impl>(gpu, format, directory))
    {
    }
    Renderer::~Renderer() = default;
    auto Renderer::Draw(const Frame& f, G::Texture target, unsigned w, unsigned h, G::Rect r, G::Access before,
                        G::Buffer readback, unsigned pitch, bool present, G::Buffer linear) -> Stats
    {
        return m_impl->Render(f, target, w, h, r, before, readback, pitch, present, linear);
    }
    void Renderer::Drain()
    {
        for (auto& s : m_impl->slots)
            if (s.last.value)
                Check(m_impl->gpu.Wait(s.last));
        Check(m_impl->gpu.Collect());
    }
} // namespace AfterHours
