#include <NGIN/Renderer/Waterfront.hpp>
#include <NGIN/ShaderCompiler/Graphics.hpp>
#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <utility>

namespace NGIN::ShaderCompiler
{
    auto WaterfrontShaders() noexcept -> std::span<const Shader>;
}

namespace NGIN::Renderer::Waterfront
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
        // Resource handles can be released after submission. The graphics
        // backend retains the referenced images until the last command completes.
        struct Heap
        {
            G::Device& device;
            std::vector<G::ResourceHandle> handles;
            explicit Heap(G::Device& gpu) : device(gpu) {}
            Heap(const Heap&) = delete;
            ~Heap()
            {
                for (auto h : handles)
                    (void)device.Destroy(h);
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
            Row eyeTime, forwardTan, rightAspect, upDoor, lampExposure, pixelWeather, viewport, rig;
            Fixture pendant, left, right;
            Row workshopBench;
        };
        static_assert(sizeof(Camera) == 240 && sizeof(Vertex) == 48);
        auto MakeCamera(const Pose& p, G::Rect view) -> Camera
        {
            const float u = std::sin(p.yaw), v = std::cos(p.yaw), a = std::sin(p.pitch), b = std::cos(p.pitch);
            float swing = .653f * std::sin(1.61f * p.time);
            const auto& base = p.pendant.positionRadius;
            return {{p.eye.X(), p.eye.Y(), p.eye.Z(), p.time},
                    {u * b, a, -v * b, p.tanHalfFov},
                    {v, 0, u, float(view.width) / view.height},
                    {-u * a, b, v * a, p.opening},
                    {base[0] + swing, base[1] + swing * swing * .21f, base[2] + .097f * std::sin(1.19f * p.time), p.exposure},
                    {1.f / view.width, 1.f / view.height, p.wetness, p.bounce},
                    {float(view.x), float(view.y), float(view.width), float(view.height)},
                    {float(p.pendantShadow), p.pavingLevel, p.waterLevel, float(p.workshop)},
                    p.pendant, p.left, p.right, p.workshopBench};
        }
        struct Pass
        {
            G::Texture depth, hdr;
        };
        struct Targets
        {
            Heap heap;
            unsigned width, height;
            G::Texture shadow;
            std::array<G::Texture, 3> glare;
            Pass stone, water, scene;
            Access initial{Access::Undefined}, glareInitial{Access::Undefined};
            Targets(G::Device& gpu, unsigned w, unsigned h, unsigned divisor) : heap(gpu), width(w), height(h)
            {
                const auto create = [&](unsigned scale) {
                    return Pass{
                        heap.Keep(gpu.CreateTexture({w / scale, h / scale, Format::D32Float, "Reverse depth"})),
                        heap.Keep(gpu.CreateTexture({w / scale, h / scale, Format::RGBA16Float, "Quay radiance"}))};
                };
                shadow = heap.Keep(gpu.CreateTexture({1024, 1024, Format::D32Float, "Pendant shadow"}));
                stone = create(divisor);
                water = create(divisor);
                scene = create(1);
                for (auto& image : glare)
                    image =
                        heap.Keep(gpu.CreateTexture({w / 4, h / 4, Format::RGBA16Float, "Quarter resolution glare"}));
            }
        };
        struct Slot
        {
            G::Buffer upload, packet;
            G::QueuePoint last{};
        };
        constexpr BindingLayout View{0, BindingType::ReadBuffer, sizeof(Camera)};
        constexpr std::array Geometry{View, BindingLayout{1, BindingType::ReadBuffer, sizeof(Vertex)}};
        constexpr std::array Lit{View, Geometry[1], BindingLayout{2, BindingType::SampledTexture}};
        constexpr std::array Wet{View,
                                 Geometry[1],
                                 Lit[2],
                                 BindingLayout{3, BindingType::SampledTexture},
                                 BindingLayout{4, BindingType::SampledTexture},
                                 BindingLayout{5, BindingType::Sampler}};
        constexpr auto Post = NGIN::Renderer::DisplayBindings::layout;
        constexpr std::array Resolve{View, BindingLayout{1, BindingType::SampledTexture}, Lit[2],
                                     BindingLayout{3, BindingType::Sampler}, Wet[4], Post[0], Post[1], Post[2], Post[3]};
        constexpr std::array Blur{Resolve[1], BindingLayout{2, BindingType::Sampler}};
        constexpr Binding Linear{.filter = G::Filter::Linear};
    } // namespace

    struct Renderer::Impl
    {
        G::Device& gpu;
        NGIN::Renderer::Display post{gpu};
        Heap heap;
        std::array<Slot, 3> slots{};
        std::unique_ptr<Targets> targets;
        unsigned next{}, divisor, opaque, planes, count;
        G::Buffer vertices, indices, full;
        G::Pipeline shade, water, stone, scene, sky, wet, glass, stoneGlass, waterGlass;
        std::array<G::Pipeline, 3> bloom;
        std::array<G::Pipeline, 2> display{};

        auto Create(const char* vs, const char* ps, std::span<const BindingLayout> bindings, Format format,
                    const char* label, bool alpha = false, bool depth = true) -> G::Pipeline
        {
            const auto shaderFormat = SC::FormatFor(gpu.Info().api);
            G::PipelineDesc desc{.vertex = SC::FindShader(vs, shaderFormat, SC::WaterfrontShaders()),
                                 .bindings = bindings,
                                 .colorFormat = format,
                                 .premultipliedAlpha = alpha,
                                 .label = label,
                                 .depth = depth && (format == Format::NoColor || format == Format::RGBA16Float)
                                              ? G::DepthMode::GreaterEqual
                                              : G::DepthMode::Disabled};
            if (ps)
                desc.fragment = SC::FindShader(ps, shaderFormat, SC::WaterfrontShaders());
            Check(SC::ValidatePipeline(desc, gpu.Info().api, SC::WaterfrontShaders()));
            return heap.Keep(gpu.CreatePipeline(desc));
        }
        Impl(G::Device& device, const Model& mesh, unsigned reflectionDivisor) : gpu(device), heap(device), divisor(reflectionDivisor)
        {
            if (divisor < 1 || divisor > 4 || !mesh.opaque || mesh.opaque > mesh.surfaces ||
                mesh.surfaces > mesh.indices.size() || mesh.indices.size() > UINT32_MAX ||
                mesh.opaque % 3 || mesh.surfaces % 3 || mesh.indices.size() % 3 ||
                std::ranges::any_of(mesh.indices, [&](unsigned i) { return i >= mesh.vertices.size(); }))
                throw std::invalid_argument("Invalid waterfront model ranges, indices or reflection divisor");
            shade = Create("Depth.vs", nullptr, Geometry, Format::NoColor, "Pendant shadow");
            unsigned index = 0;
            for (auto ps : {"Highlights.ps", "Horizontal.ps", "Vertical.ps"})
                bloom[index++] = Create("Bloom.vs", ps, Blur, Format::RGBA16Float, ps, false, false);
            stone = Create("Stone.vs", "Masonry.ps", Lit, Format::RGBA16Float, "Wet paving reflection");
            water = Create("Harbour.vs", "Masonry.ps", Lit, Format::RGBA16Float, "Harbour reflection");
            scene = Create("Walk.vs", "Masonry.ps", Lit, Format::RGBA16Float, "Pier 07");
            sky = Create("Sky.vs", "Sky.ps", std::span(&View, 1), Format::RGBA16Float, "Evening sky");
            wet = Create("Walk.vs", "Wet.ps", Wet, Format::RGBA16Float, "Wet paving and water");
            glass = Create("Walk.vs", "Glass.ps", Geometry, Format::RGBA16Float, "Window glass", true);
            stoneGlass = Create("Stone.vs", "Glass.ps", Geometry, Format::RGBA16Float, "Glass on stone", true);
            waterGlass = Create("Harbour.vs", "Glass.ps", Geometry, Format::RGBA16Float, "Glass on water", true);
            for (auto& slot : slots)
            {
                slot.upload = heap.Keep(gpu.CreateBuffer({sizeof(Camera), Memory::Upload, "Camera upload"}));
                slot.packet = heap.Keep(gpu.CreateBuffer({sizeof(Camera), Memory::Device, "Camera data"}));
            }
            count = unsigned(mesh.indices.size());
            opaque = mesh.opaque;
            planes = mesh.surfaces;
            auto cmd = Check(gpu.Record(G::Queue::Graphics, "Pier geometry"));
            Heap scratch(gpu);
            const auto upload = [&](auto& data, Access access) {
                auto bytes = std::as_bytes(std::span(data));
                auto from = scratch.Keep(gpu.CreateBuffer({bytes.size(), Memory::Upload, "Mesh upload"}));
                auto to = heap.Keep(gpu.CreateBuffer({bytes.size(), Memory::Device, "Mesh"}));
                Check(gpu.Write(from, 0, bytes));
                Check(cmd.Barrier(to, Access::Undefined, Access::CopyDest));
                Check(cmd.CopyBuffer(from, 0, to, 0, bytes.size()));
                Check(cmd.Barrier(to, Access::CopyDest, access));
                return to;
            };
            std::array<unsigned, 3> triangle{0, 1, 2};
            full = upload(triangle, Access::IndexRead);
            vertices = upload(mesh.vertices, Access::VertexRead);
            indices = upload(mesh.indices, Access::IndexRead);
            Check(gpu.Wait(Check(gpu.Submit(Check(cmd.Close())))));
        }

        void Render(const Pose& pose, const G::AcquiredImage& output, G::Buffer readback = {}, unsigned pitch = 0,
                    G::Rect view = {})
        {
            const auto [width, height] = std::pair{output.desc.width, output.desc.height};
            const bool embedded = view.width != 0;
            if (!embedded) view = {0, 0, width, height};
            if (!targets || width != targets->width || height != targets->height)
            {
                if (width < 4 || height < 4)
                    throw std::runtime_error("Quay viewport too small");
                targets = std::make_unique<Targets>(gpu, width, height, divisor);
            }
            auto& rt = *targets;
            auto& slot = slots[next];
            if (slot.last.value)
                Check(gpu.Wait(slot.last));
            Check(gpu.Collect());
            auto& final = display[output.desc.format == Format::RGBA8 ? 0 : 1];
            if (!final.device)
                final = Create("Display.vs", "Display.ps", Resolve, output.desc.format, "Contact and film");
            auto cmd = Check(gpu.Record(G::Queue::Graphics, "Pier 07"));
            const Camera camera = MakeCamera(pose, view);
            Check(gpu.Write(slot.upload, 0, std::as_bytes(std::span(&camera, 1))));
            Check(cmd.Barrier(slot.packet, slot.last.value ? Access::VertexRead : Access::Undefined, Access::CopyDest));
            Check(cmd.CopyBuffer(slot.upload, 0, slot.packet, 0, sizeof(camera)));
            Check(cmd.Barrier(slot.packet, Access::CopyDest, Access::VertexRead));

            const std::array geometry{Binding{slot.packet}, Binding{vertices}};
            Check(cmd.Barrier(rt.shadow, rt.initial, Access::DepthWrite));
            Check(cmd.BeginRendering({}, {.clearDepth = 0.f}, rt.shadow));
            Check(cmd.Bind(shade, geometry));
            Check(cmd.SetIndexBuffer(indices));
            Check(cmd.DrawIndexed({opaque, 1, 0, 0, 0}));
            Check(cmd.EndRendering());
            Check(cmd.Barrier(rt.shadow, Access::DepthWrite, Access::FragmentRead));

            const auto pass = [&](Pass target, G::Pipeline pipeline, G::Pipeline glazing, bool main) {
                Check(cmd.Barrier(target.depth, rt.initial, Access::DepthWrite));
                Check(cmd.Barrier(target.hdr, rt.initial, Access::ColorAttachment));
                Check(cmd.BeginRendering(target.hdr, {.clearDepth = 0.f}, target.depth));
                Check(cmd.Bind(pipeline, std::array{geometry[0], geometry[1], Binding{rt.shadow}}));
                Check(cmd.SetIndexBuffer(indices));
                Check(cmd.DrawIndexed({opaque, 1, 0, 0, 0}));
                if (main)
                {
                    Check(cmd.Bind(wet, std::array{geometry[0], geometry[1], Binding{rt.shadow}, Binding{rt.stone.hdr},
                                                   Binding{rt.water.hdr}, Linear}));
                    if (planes > opaque) Check(cmd.DrawIndexed({planes - opaque, 1, opaque, 0, 0}));
                    Check(cmd.Bind(sky, std::array{geometry[0]}));
                    Check(cmd.SetIndexBuffer(full));
                    Check(cmd.DrawIndexed({3, 1, 0, 0, 0}));
                }
                Check(cmd.Bind(glazing, geometry));
                Check(cmd.SetIndexBuffer(indices));
                if (count > planes) Check(cmd.DrawIndexed({count - planes, 1, planes, 0, 0}));
                Check(cmd.EndRendering());
                Check(cmd.Barrier(target.depth, Access::DepthWrite, Access::FragmentRead));
                Check(cmd.Barrier(target.hdr, Access::ColorAttachment, Access::FragmentRead));
            };
            pass(rt.stone, stone, stoneGlass, false);
            pass(rt.water, water, waterGlass, false);
            pass(rt.scene, scene, glass, true);
            const bool legacy = pose.display.post.tone == NGIN::Scene::ToneMapper::Classic && pose.display.post.bloom == 0;
            for (unsigned i = 0; legacy && i < rt.glare.size(); ++i)
            {
                auto image = rt.glare[i];
                Check(cmd.Barrier(image, rt.glareInitial, Access::ColorAttachment));
                Check(cmd.BeginRendering(image, {}));
                Check(cmd.Bind(bloom[i], std::array{Binding{i ? rt.glare[i - 1] : rt.scene.hdr}, Linear}));
                Check(cmd.SetIndexBuffer(full));
                Check(cmd.DrawIndexed({3, 1, 0, 0, 0}));
                Check(cmd.EndRendering());
                Check(cmd.Barrier(image, Access::ColorAttachment, Access::FragmentRead));
            }
            if (legacy) rt.glareInitial = Access::FragmentRead;
            auto settings = pose.display;
            settings.cut |= rt.initial == Access::Undefined;
            auto fx = post.Prepare(cmd, rt.scene.hdr, width, height, settings, pose.exposure * .833f, next);
            if (output.initial != Access::ColorAttachment)
                Check(cmd.Barrier(output.texture, output.initial, Access::ColorAttachment));
            Check(cmd.BeginRendering(output.texture, {.preserve = embedded}));
            Check(cmd.Scissor(view));
            Check(cmd.Bind(final, std::array{geometry[0], Binding{rt.scene.hdr}, Binding{rt.scene.depth}, Linear,
                                             Binding{legacy ? rt.glare[2] : rt.scene.hdr}, Binding{fx.parameters},
                                             Binding{fx.lut}, Binding{fx.meter}, Binding{fx.bloom}}));
            Check(cmd.SetIndexBuffer(full));
            Check(cmd.DrawIndexed({3, 1, 0, 0, 0}));
            Check(cmd.EndRendering());
            if (!embedded)
                Check(cmd.Barrier(output.texture, Access::ColorAttachment,
                                  readback.device ? Access::CopySource : Access::Present));
            if (readback.device)
            {
                Check(cmd.CopyTexture(output.texture, readback, pitch, false));
                Check(cmd.Barrier(readback, Access::CopyDest, Access::HostRead));
            }
            slot.last = Check(gpu.Submit(Check(cmd.Close())));
            rt.initial = Access::FragmentRead;
            next = (next + 1) % slots.size();
        }
    };

    Renderer::Renderer(G::Device& gpu, const Model& mesh, unsigned divisor)
        : m_impl(std::make_unique<Impl>(gpu, mesh, divisor))
    {
    }
    Renderer::~Renderer() = default;
    void Renderer::SetDisplayDirectory(const std::filesystem::path& path)
    {
        m_impl->post.SetDirectory(path);
    }
    void Renderer::Drain()
    {
        for (auto& slot : m_impl->slots)
            if (slot.last.value)
                Check(m_impl->gpu.Wait(slot.last));
        Check(m_impl->gpu.Collect());
    }
    void Renderer::Draw(const Pose& pose, const G::AcquiredImage& output)
    {
        m_impl->Render(pose, output);
    }
    void Renderer::DrawView(const Pose& pose, G::Texture target, G::Format format, G::Rect viewport)
    {
        G::TextureDesc desc{viewport.width, viewport.height, format, "Waterfront view"};
        m_impl->Render(pose, {target, desc, Access::ColorAttachment}, {}, 0, viewport);
    }
    auto Renderer::Capture(const Pose& pose, unsigned width, unsigned height) -> std::vector<unsigned char>
    {
        auto& gpu = m_impl->gpu;
        Heap scratch(gpu);
        G::TextureDesc desc{width, height, Format::RGBA8, "Quay capture"};
        auto target = scratch.Keep(gpu.CreateTexture(desc));
        unsigned pitch = (width * 4 + 255) & ~255u;
        auto buffer =
            scratch.Keep(gpu.CreateBuffer({std::uint64_t(pitch) * height, Memory::Readback, "Capture bytes"}));
        m_impl->Render(pose, {target, desc, Access::Undefined}, buffer, pitch);
        Drain();
        std::vector<unsigned char> data(std::size_t(width) * height * 4);
        auto out = std::as_writable_bytes(std::span(data));
        if (pitch == width * 4)
            Check(gpu.Read(buffer, 0, out));
        else
            for (unsigned y = 0; y < height; y++)
                Check(gpu.Read(buffer, std::uint64_t(y) * pitch, out.subspan(std::size_t(y) * width * 4, width * 4)));
        return data;
    }
} // namespace NGIN::Renderer::Waterfront
