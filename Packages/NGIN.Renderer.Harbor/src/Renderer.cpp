#include <NGIN/Renderer/Harbor.hpp>

#include <NGIN/RenderGraph/RenderGraph.hpp>
#include <NGIN/ShaderCompiler/Graphics.hpp>
#include <algorithm>
#include <iostream>
#include <map>

namespace NGIN::ShaderCompiler
{
    auto HarborShaders() noexcept -> std::span<const Shader>;
}

namespace NGIN::Renderer::Harbor
{
    namespace RG = NGIN::RenderGraph;
    namespace SC = NGIN::ShaderCompiler;
    using namespace NGIN::Graphics;

    namespace
    {
        struct Group
        {
            Vec3 center;
            std::uint32_t first;
            Vec3 halfExtent;
            std::uint32_t count;
        };
        static_assert(sizeof(Group) == 32);

        // Sort triangles into spatial cells once at load time. The exact bounds
        // include triangles that straddle a cell, so culling is conservative.
        auto Partition(Scene& scene) -> std::vector<Group>
        {
            if (scene.shadowIndexCount == 0 || scene.shadowIndexCount >= scene.indices.size() ||
                scene.indices.size() % 3 || scene.shadowIndexCount % 3)
                throw std::runtime_error("Invalid opaque and water mesh ranges");
            std::map<std::array<int, 3>, std::vector<std::uint32_t>> cells;
            for (std::size_t i = 0; i < scene.shadowIndexCount; i += 3)
            {
                Vec3 sum{};
                for (std::size_t j = i; j < i + 3; ++j)
                    sum = sum + scene.vertices.at(scene.indices[j]).position;
                const auto cell = [](float x) { return static_cast<int>(std::floor(x / 12)); };
                auto& indices = cells[{cell(sum.x), cell(sum.y), cell(sum.z)}];
                indices.insert(indices.end(), scene.indices.begin() + i, scene.indices.begin() + i + 3);
            }
            std::vector<Group> groups;
            std::uint32_t cursor = 0;
            for (const auto& [cell, indices] : cells)
            {
                auto low = scene.vertices[indices.front()].position;
                auto high = low;
                for (auto index : indices)
                {
                    const auto& vertex = scene.vertices[index];
                    const auto p = vertex.position;
                    // Bound gull flight and the full swing of a mast in Inputs.hlsli.
                    const auto motion = vertex.surface == Surface::Gull ? Vec3{2, 0.6f, 1} :
                                        vertex.boatPhase > 0 ? Vec3{0.25f, 0.16f, 0} : Vec3{};
                    const auto a = p - motion, b = p + motion;
                    low = {std::min(low.x, a.x), std::min(low.y, a.y), std::min(low.z, a.z)};
                    high = {std::max(high.x, b.x), std::max(high.y, b.y), std::max(high.z, b.z)};
                }
                const auto count = static_cast<std::uint32_t>(indices.size());
                groups.push_back({(low + high) * 0.5f, cursor, (high - low) * 0.5f, count});
                std::copy(indices.begin(), indices.end(), scene.indices.begin() + cursor);
                cursor += count;
            }
            return groups;
        }

        // Destroying handles after recording is safe. Every submitted list
        // independently pins its resources through native queue completion.
        struct Storage
        {
            Device& device;
            std::vector<ResourceHandle> handles;

            template<class T>
            auto Keep(Result<T> result) -> T
            {
                const auto handle = Require(std::move(result));
                handles.push_back(handle);
                return handle;
            }

            void Clear()
            {
                for (auto handle : handles) static_cast<void>(device.Destroy(handle));
                handles.clear();
            }
            ~Storage() { Clear(); }
        };

        struct Slot
        {
            Buffer upload, view, arguments, count;
            std::optional<QueuePoint> done;
            Access countState = Access::Undefined;
        };

        constexpr Binding Linear{.filter = Filter::Linear};
        constexpr std::array geometry{BindingLayout{0, BindingType::ReadBuffer, sizeof(View)},
                                      BindingLayout{1, BindingType::ReadBuffer, sizeof(Vertex)}};
        constexpr BindingLayout shadowRead{2, BindingType::SampledTexture};
    }

    struct Renderer::Impl
    {
        Device& device;
        Storage owned, targets;
        Buffer mesh, indices, bounds;
        std::array<Slot, 3> slots;
        QueuePoint uploadComplete;
        std::uint32_t frameNumber{}, groupCount{}, solidCount{}, seaCount{}, shadowSize;
        std::uint32_t width{}, height{}, pitch{};
        bool rendered = false, presented = false;
        Format format{};
        Pipeline cull, shadow, lit, mirror, sky, water, display;
        Texture shadowMap, reflected, reflectionDepth, radiance, depth, capture;
        Buffer pixels;

        auto Create(PipelineDesc desc) -> Pipeline
        {
            Require(SC::ValidatePipeline(desc, device.Info().api, SC::HarborShaders()));
            return owned.Keep(device.CreatePipeline(desc));
        }

        auto Shader(std::string_view name) const -> std::span<const std::byte>
        {
            const auto shaderFormat = SC::FormatFor(device.Info().api);
            return SC::FindShader(name, shaderFormat, SC::HarborShaders());
        }

        auto Upload(CommandRecorder& cmd, std::span<const std::byte> bytes, Access access, const char* name) -> Buffer
        {
            const auto staging = Require(device.CreateBuffer({bytes.size(), Memory::Upload, name}));
            const auto gpu = owned.Keep(device.CreateBuffer({bytes.size(), Memory::Device, name}));
            Require(device.Write(staging, 0, bytes));
            Require(cmd.Barrier(gpu, Access::Undefined, Access::CopyDest));
            Require(cmd.CopyBuffer(staging, 0, gpu, 0, bytes.size()));
            Require(cmd.Barrier(gpu, Access::CopyDest, access));
            Require(device.Destroy(staging));
            return gpu;
        }

        Impl(Device& gpu, Scene scene, std::uint32_t size)
            : device(gpu), owned{gpu, {}}, targets{gpu, {}}, shadowSize(size)
        {
            auto groups = Partition(scene);
            if (groups.size() > device.Info().maxDrawCount || device.Info().maxSampledTextures < MapCount + 1)
                throw std::runtime_error("The harbor needs counted multi-draw and nine dynamically indexed textures");
            groupCount = static_cast<std::uint32_t>(groups.size());
            solidCount = scene.shadowIndexCount;
            seaCount = static_cast<std::uint32_t>(scene.indices.size()) - solidCount;
            // Keep a full-screen triangle in the same index allocation.
            scene.indices.insert(scene.indices.end(), {0, 1, 2});
            std::cout << scene.vertices.size() << " vertices, " << (solidCount + seaCount) / 3 << " triangles, "
                      << groups.size() << " spatial groups\n";
            auto cmd = Require(device.Record(Queue::Graphics, "Harbor geometry upload"));
            mesh = Upload(cmd, std::as_bytes(std::span(scene.vertices)), Access::VertexRead, "Harbor mesh");
            indices = Upload(cmd, std::as_bytes(std::span(scene.indices)), Access::IndexRead, "Harbor indices");
            bounds = Upload(cmd, std::as_bytes(std::span(groups)), Access::ComputeRead, "Spatial bounds");
            uploadComplete = Require(device.Submit(Require(cmd.Close())));
            for (auto& frame : slots)
            {
                frame.upload = owned.Keep(device.CreateBuffer({sizeof(View) + 4, Memory::Upload, "View staging"}));
                frame.view = owned.Keep(device.CreateBuffer({sizeof(View), Memory::Device, "View"}));
                frame.arguments = owned.Keep(device.CreateBuffer({groupCount * sizeof(DrawIndexedArguments),
                                                                  Memory::Device, "Compacted draws"}));
                frame.count = owned.Keep(device.CreateBuffer({4, Memory::Device, "Visible draw count"}));
            }
            const std::array cullLayout{geometry[0], BindingLayout{1, BindingType::ReadBuffer, sizeof(Group)},
                                        BindingLayout{2, BindingType::WriteBuffer, 4},
                                        BindingLayout{3, BindingType::WriteBuffer, 4}};
            cull = Create({.compute = Shader("Cull.cs"), .bindings = cullLayout, .label = "Harbor culling"});
            shadow = Create({.vertex = Shader("Shadow.vs"), .bindings = geometry, .colorFormat = Format::NoColor,
                             .label = "Sun depth", .depth = DepthMode::LessEqual});
            const std::array materials{geometry[0], geometry[1], shadowRead,
                                       BindingLayout{3, BindingType::SampledTexture, 0, MapCount},
                                       BindingLayout{11, BindingType::Sampler}};
            const auto graphics = [&](const char* vs, const char* ps, std::span<const BindingLayout> layout, const char* name) {
                return Create({.vertex = Shader(vs), .fragment = Shader(ps), .bindings = layout,
                               .colorFormat = Format::RGBA16Float, .label = name, .depth = DepthMode::GreaterEqual});
            };
            lit = graphics("Harbor.vs", "Harbor.ps", materials, "Sunlit harbor");
            mirror = graphics("Mirror.vs", "Harbor.ps", materials, "Reflected harbor");
            sky = graphics("Sky.vs", "Sky.ps", std::span(geometry).first(1), "Clouds and sky");
            const std::array seaLayout{geometry[0], geometry[1], shadowRead,
                                       BindingLayout{3, BindingType::SampledTexture}, BindingLayout{4, BindingType::Sampler}};
            water = graphics("Harbor.vs", "Water.ps", seaLayout, "Sea surface");
        }

        void Resize(std::uint32_t w, std::uint32_t h, Format output, bool offscreen)
        {
            if (width == w && height == h && output == format && offscreen == bool(capture.device)) return;
            targets.Clear();
            if (!width || format != output)
            {
                const std::array layout{BindingLayout{0, BindingType::SampledTexture},
                                        BindingLayout{1, BindingType::SampledTexture}, BindingLayout{2, BindingType::Sampler},
                                        BindingLayout{3, BindingType::ReadBuffer, sizeof(View)}};
                display = Create({.vertex = Shader("Display.vs"), .fragment = Shader("Display.ps"),
                                  .bindings = layout, .colorFormat = output, .label = "Harbor display"});
            }
            format = output;
            width = w;
            height = h;
            pitch = (w * 4 + 255) & ~255u;
            rendered = false;
            const auto texture = [&](std::uint32_t x, std::uint32_t y, Format type, const char* label) {
                return targets.Keep(device.CreateTexture({x, y, type, label}));
            };
            shadowMap = texture(shadowSize, shadowSize, Format::D32Float, "Sun shadow map");
            reflected = texture((w + 1) / 2, (h + 1) / 2, Format::RGBA16Float, "Reflected coastline");
            reflectionDepth = texture((w + 1) / 2, (h + 1) / 2, Format::D32Float, "Reflection depth");
            radiance = texture(w, h, Format::RGBA16Float, "HDR lighting");
            depth = texture(w, h, Format::D32Float, "Harbor depth");
            capture = {};
            if (offscreen)
            {
                capture = texture(w, h, output, "Captured harbor");
                pixels = targets.Keep(device.CreateBuffer({std::uint64_t(pitch) * h + 4, Memory::Readback, "Capture pixels and count"}));
            }
        }

        void Render(const Frame& frame, Texture output, Access initial, Rect viewport = {})
        {
            auto& slot = slots[frameNumber % slots.size()];
            if (slot.done) Require(device.Wait(*slot.done));
            Require(device.Collect());
            const bool embedded = viewport.width != 0;
            auto packet = MakeView(frame.camera, frame.seconds, frame.shadows, float(width) / height,
                                   float(width), float(height), groupCount);
            packet.forwardTan.w = frame.tanHalfFov;
            packet.viewport[0] = float(viewport.x);
            packet.viewport[1] = float(viewport.y);
            Require(device.Write(slot.upload, 0, std::as_bytes(std::span(&packet, 1))));
            const std::uint32_t zero = 0;
            Require(device.Write(slot.upload, sizeof(View), std::as_bytes(std::span(&zero, 1))));

            RG::Graph graph;
            Require(graph.Import(slot.upload, Access::CopySource));
            Require(graph.Import(slot.view, slot.done ? Access::VertexRead : Access::Undefined));
            Require(graph.Import(slot.count, slot.countState));
            Require(graph.Import(slot.arguments, slot.done ? Access::IndirectRead : Access::Undefined, slot.done));
            Require(graph.Import(mesh, Access::VertexRead));
            Require(graph.Import(indices, Access::IndexRead));
            Require(graph.Import(bounds, Access::ComputeRead, uploadComplete));
            Require(graph.Import(output, initial));
            for (auto tex : {radiance, depth, shadowMap, reflected})
                Require(graph.Import(tex, rendered ? Access::FragmentRead : Access::Undefined));
            Require(graph.Import(reflectionDepth, rendered ? Access::DepthWrite : Access::Undefined));
            for (auto tex : frame.materials) Require(graph.Import(tex, Access::FragmentRead));

            graph.Add({"Upload camera", Queue::Graphics, {{slot.upload, Access::CopySource}, {slot.view, Access::CopyDest},
                                                         {slot.count, Access::CopyDest}},
                       [&](CommandRecorder& cmd, const RG::Resources&) {
                           Require(cmd.CopyBuffer(slot.upload, 0, slot.view, 0, sizeof(View)));
                           return cmd.CopyBuffer(slot.upload, sizeof(View), slot.count, 0, 4);
                       }});
            graph.Add({"Cull harbor cells", Queue::Compute, {{slot.view, Access::ComputeRead}, {bounds, Access::ComputeRead},
                                                            {slot.arguments, Access::ComputeWrite}, {slot.count, Access::ComputeWrite, true}},
                       [&](CommandRecorder& cmd, const RG::Resources&) {
                           const std::array bindings{Binding{slot.view}, Binding{bounds}, Binding{slot.arguments}, Binding{slot.count}};
                           Require(cmd.Bind(cull, bindings));
                           return cmd.Dispatch((groupCount + 63) / 64);
                       }});

            const std::array vertexBindings{Binding{slot.view}, Binding{mesh}};
            graph.Add({"Sun shadow map", Queue::Graphics,
                       {{slot.view, Access::VertexRead}, {mesh, Access::VertexRead}, {indices, Access::IndexRead},
                        {shadowMap, Access::DepthWrite}},
                       [&](CommandRecorder& cmd, const RG::Resources&) {
                           Require(cmd.BeginRendering({}, {}, shadowMap));
                           if (frame.shadows)
                           {
                               Require(cmd.Bind(shadow, vertexBindings));
                               Require(cmd.SetIndexBuffer(indices));
                               Require(cmd.DrawIndexed({solidCount, 1, 0, 0, 0}));
                           }
                           return cmd.EndRendering();
                       }});

            std::vector<RG::ResourceUse> sceneUses{{slot.view, Access::VertexRead}, {mesh, Access::VertexRead},
                                                   {indices, Access::IndexRead}, {shadowMap, Access::FragmentRead}};
            for (auto tex : frame.materials) sceneUses.push_back({tex, Access::FragmentRead});
            const std::array shaded{vertexBindings[0], vertexBindings[1], Binding{shadowMap},
                                    Binding{.textures = frame.materials}, Linear};
            auto reflectionUses = sceneUses;
            reflectionUses.push_back({reflected, Access::ColorAttachment});
            reflectionUses.push_back({reflectionDepth, Access::DepthWrite});
            graph.Add({"Planar reflection", Queue::Graphics, std::move(reflectionUses),
                       [&](CommandRecorder& cmd, const RG::Resources&) {
                           Require(cmd.BeginRendering(reflected, {.clearDepth = 0}, reflectionDepth));
                           Require(cmd.Bind(mirror, shaded));
                           Require(cmd.SetIndexBuffer(indices));
                           Require(cmd.DrawIndexed({solidCount, 1, 0, 0, 0}));
                           return cmd.EndRendering();
                       }});

            sceneUses.insert(sceneUses.end(), {{radiance, Access::ColorAttachment}, {depth, Access::DepthWrite},
                                                {slot.arguments, Access::IndirectRead}, {slot.count, Access::IndirectRead},
                                                {reflected, Access::FragmentRead}});
            const DrawIndexedArguments full{3, 1, solidCount + seaCount, 0, 0};
            graph.Add({"Harbor and sea", Queue::Graphics, std::move(sceneUses),
                       [&](CommandRecorder& cmd, const RG::Resources&) {
                           Require(cmd.BeginRendering(radiance, {.clearDepth = 0}, depth));
                           Require(cmd.SetIndexBuffer(indices));
                           Require(cmd.Bind(lit, shaded));
                           Require(cmd.DrawIndexedIndirectCount(slot.arguments, slot.count, groupCount));
                           const std::array sea{vertexBindings[0], vertexBindings[1], Binding{shadowMap}, Binding{reflected}, Linear};
                           Require(cmd.Bind(water, sea));
                           Require(cmd.DrawIndexed({seaCount, 1, solidCount, 0, 0}));
                           Require(cmd.Bind(sky, std::span(vertexBindings).first(1)));
                           Require(cmd.DrawIndexed(full));
                           return cmd.EndRendering();
                       }});
            graph.Add({"Display transform", Queue::Graphics,
                       {{indices, Access::IndexRead}, {radiance, Access::FragmentRead}, {depth, Access::FragmentRead},
                        {slot.view, Access::VertexRead}, {output, Access::ColorAttachment}},
                       [&](CommandRecorder& cmd, const RG::Resources&) {
                           const std::array bindings{Binding{radiance}, Binding{depth}, Linear, Binding{slot.view}};
                           Require(cmd.BeginRendering(output, {.preserve = embedded}));
                           if (embedded) Require(cmd.Scissor(viewport));
                           Require(cmd.SetIndexBuffer(indices));
                           Require(cmd.Bind(display, bindings));
                           Require(cmd.DrawIndexed(full));
                           return cmd.EndRendering();
                       }, embedded});

            const auto finish = [](CommandRecorder&, const RG::Resources&) -> Result<void> { return {}; };
            if (capture.device)
            {
                Require(graph.Import(pixels, rendered ? Access::HostRead : Access::CopyDest));
                graph.Add({"Capture", Queue::Graphics, {{output, Access::CopySource}, {slot.count, Access::CopySource},
                                                        {pixels, Access::CopyDest}},
                           [&](CommandRecorder& cmd, const RG::Resources&) {
                               Require(cmd.CopyTexture(output, pixels, pitch, false));
                               return cmd.CopyBuffer(slot.count, 0, pixels, std::uint64_t(pitch) * height, 4);
                           }});
                graph.Add({"Make capture visible", Queue::Graphics, {{pixels, Access::HostRead}}, finish, true});
            }
            else if (!embedded) graph.Add({"Present", Queue::Graphics, {{output, Access::Present}}, finish, true});

            const auto plan = Require(graph.Compile());
            const auto points = Require(plan.Execute(device));
            slot.done = points.back();
            slot.countState = capture.device ? Access::CopySource : Access::IndirectRead;
            rendered = true;
            ++frameNumber;
        }
    };

    Renderer::Renderer(Device& device, Scene scene, std::uint32_t size)
        : m_impl(std::make_unique<Impl>(device, std::move(scene), size)) {}
    Renderer::~Renderer() = default;

    void Renderer::Drain()
    {
        for (auto& slot : m_impl->slots)
            if (slot.done) Require(m_impl->device.Wait(*slot.done));
        if (m_impl->presented && m_impl->device.Info().api == Api::Vulkan)
        {
            // Vulkan presentation enqueues a binary semaphore signal after
            // the graph's last submission. Retire that work before teardown.
            auto tail = Require(m_impl->device.Record(Queue::Graphics, "Retire harbor presentation"));
            Require(m_impl->device.Wait(Require(m_impl->device.Submit(Require(tail.Close())))));
            m_impl->presented = false;
        }
        Require(m_impl->device.Collect());
    }

    void Renderer::Present(const Frame& frame, const AcquiredImage& image)
    {
        m_impl->Resize(image.desc.width, image.desc.height, image.desc.format, false);
        m_impl->Render(frame, image.texture, image.initial);
        m_impl->presented = true;
    }

    void Renderer::DrawView(const Frame& frame, Texture target, Format format, Rect viewport)
    {
        if (!viewport.width || !viewport.height)
            throw std::invalid_argument("Empty harbor viewport");
        m_impl->Resize(viewport.width, viewport.height, format, false);
        m_impl->Render(frame, target, Access::ColorAttachment, viewport);
    }

    auto Renderer::Capture(const Frame& frame, std::uint32_t width, std::uint32_t height) -> Image
    {
        auto& r = *m_impl;
        r.Resize(width, height, Format::RGBA8, true);
        r.Render(frame, r.capture, r.rendered ? Access::CopySource : Access::Undefined);
        Drain();
        Image result{width, height, 0, std::vector<std::uint8_t>(std::size_t(width) * height * 4)};
        if (width * 4 == r.pitch)
            Require(r.device.Read(r.pixels, 0, std::as_writable_bytes(std::span(result.rgba))));
        else
            for (std::uint32_t y = 0; y < height; ++y)
                Require(r.device.Read(r.pixels, std::uint64_t(y) * r.pitch,
                    std::as_writable_bytes(std::span(result.rgba).subspan(std::size_t(y) * width * 4, width * 4))));
        Require(r.device.Read(r.pixels, std::uint64_t(height) * r.pitch,
                              std::as_writable_bytes(std::span(&result.visibleGroups, 1))));
        if (!result.visibleGroups || result.visibleGroups > r.groupCount)
            throw std::runtime_error("GPU visibility counter out of range");
        return result;
    }
}
