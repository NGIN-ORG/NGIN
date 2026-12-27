#include "Frame.hpp"
#include <NGIN/Renderer/ThreeD.hpp>
#include <NGIN/Renderer/TwoD.hpp>
#include <NGIN/ShaderCompiler/Graphics.hpp>
#include <algorithm>
#include <array>
#include <iostream>

namespace Island
{
    using G::Access;
    using G::Format;
    using G::Queue;
    namespace SC = ShaderCompiler;

    namespace
    {
        auto Finish(G::CommandRecorder&, const RG::Resources&) -> G::Result<void> { return {}; }

        void Inspect(const RG::Plan& plan, R::Workload work, std::span<const std::optional<double>> times)
        {
            std::cout << "Cooked views " << work.views << ", instances " << work.instances << ", draws "
                      << work.draws << ", upload " << work.uploadBytes << " B\n";
            std::vector<UInt64> active(plan.Passes().size());
            std::vector<UInt64> physical(plan.PhysicalTextureCount());
            for (const auto& t : plan.TextureLifetimes())
            {
                // Both color and depth are four bytes per pixel in this graph.
                const UInt64 bytes = UInt64(t.desc.width) * t.desc.height * 4;
                physical[t.slot] = bytes;
                for (auto j = t.firstPass; j <= t.lastPass; ++j) active[j] += bytes;
                std::cout << "  slot " << t.slot << " passes [" << t.firstPass << ',' << t.lastPass
                          << "] " << t.desc.label << " " << bytes << " B\n";
            }
            UInt64 total{};
            for (const auto value : physical) total += value;
            std::cout << "Transient texture payload " << total << " B, peak live "
                      << *std::ranges::max_element(active) << " B\n";
            for (std::size_t i = 0; i < plan.Passes().size(); ++i)
            {
                const auto& pass = plan.Passes()[i];
                std::cout << "  " << i << "  " << pass.name << "  after";
                for (const auto& edge : pass.dependencies) std::cout << ' ' << edge.pass;
                if (times[i]) std::cout << "  " << *times[i] / 1000 << " us GPU";
                std::cout << '\n';
            }
        }
    }

    Frame::Resources::~Resources()
    {
        for (auto handle : handles) (void)device.Destroy(handle);
    }

    Frame::Frame(G::Device& device, Format format, const Assets::PackView& pack)
        : m_device(device), m_pack(pack), m_resources{device}
    {
        const auto backend = SC::FormatFor(device.Info().api);
        const auto screen = [&](const char* ps, Format output, unsigned count) {
            const std::array layout{G::BindingLayout{0, G::BindingType::SampledTexture},
                                    G::BindingLayout{1, G::BindingType::SampledTexture}};
            const G::PipelineDesc desc{.vertex = SC::FindShader("Screen.vs", backend),
                                       .fragment = SC::FindShader(ps, backend), .bindings = {layout.data(), count},
                                       .colorFormat = output, .label = ps};
            Require(SC::ValidatePipeline(desc, device.Info().api));
            return m_resources.Own(device.CreatePipeline(desc));
        };
        m_sky = screen("Sky.ps", Format::RGBA8, 0);
        m_outline = screen("Outline.ps", Format::RGBA8, 1);
        m_split = screen("Split.ps", format, 2);

        auto cmd = Require(device.Record());
        const std::array<UInt32, 3> triangle{0, 1, 2};
        Resources staging{device};
        const auto upload = staging.Own(device.CreateBuffer({sizeof(triangle), G::Memory::Upload, "Triangle upload"}));
        Require(device.Write(upload, 0, std::as_bytes(std::span(triangle))));
        m_corners = m_resources.Own(device.CreateBuffer({sizeof(triangle), G::Memory::Device, "Triangle"}));
        Require(cmd.Barrier(m_corners, Access::Undefined, Access::CopyDest));
        Require(cmd.CopyBuffer(upload, 0, m_corners, 0, sizeof(triangle)));
        Require(cmd.Barrier(m_corners, Access::CopyDest, Access::IndexRead));

        const Assets::AssetId terrain[]{{102}, {7501}}, sprites[]{{7401}, {7402}, {7409}, {7410}};
        const auto bundle = SC::Shaders();
        const auto shader = std::ranges::find_if(bundle, [backend](const auto& s) {
            return s.name == "Normals.ps" && s.format == backend;
        });
        if (shader == bundle.end()) throw std::runtime_error("Missing normals shader");
        m_lit = Require(R::Create3D(device, cmd, Format::RGBA8, pack, terrain));
        m_normals = Require(R::Create3DWithFragment(device, cmd, Format::RGBA8, pack, terrain, *shader));
        m_sprites = Require(R::Create2D(device, cmd, Format::RGBA8, pack, sprites));
        Require(device.Submit(Require(cmd.Close())));
    }

    void Frame::Fullscreen(RG::Graph& graph, std::string name, G::Pipeline pipeline, G::Texture target,
                           std::vector<G::Texture> inputs) const
    {
        std::vector<RG::ResourceUse> uses{{m_corners, Access::IndexRead}, {target, Access::ColorAttachment}};
        for (auto image : inputs) uses.push_back({image, Access::FragmentRead});
        graph.Add({std::move(name), Queue::Graphics, std::move(uses),
                   [corners = m_corners, target, pipeline, inputs = std::move(inputs)](
                       G::CommandRecorder& cmd, const RG::Resources& resources) -> G::Result<void> {
                       std::vector<G::Binding> bindings;
                       for (auto image : inputs) bindings.push_back({resources[image]});
                       if (auto r = cmd.BeginRendering(resources[target]); !r) return r;
                       if (auto r = cmd.Bind(pipeline, bindings); !r) return r;
                       if (auto r = cmd.SetIndexBuffer(corners); !r) return r;
                       if (auto r = cmd.DrawIndexed({3, 1, 0, 0, 0}); !r) return r;
                       return cmd.EndRendering();
                   }});
    }

    void Frame::Meshlets(RG::Graph& graph, G::Texture target, const Scene& scene, const View& view,
                         const Settings& settings)
    {
        constexpr std::array meshes{Assets::AssetId{7501}, Assets::AssetId{102}};
        if (!m_detail[0])
        {
            // The island contains only a cube and a tiny pine. Build these
            // partitions once on demand. Large models should use a sidecar.
            auto cmd = Require(m_device.Record());
            for (std::size_t i = 0; i < meshes.size(); ++i)
                m_detail[i] = Require(R::CreateMeshlet3D(m_device, cmd, Format::RGBA8, m_pack, meshes[i], i ? 32 : 256));
            Require(m_device.Submit(Require(cmd.Close())));
        }
        R::MeshletSettings options{.errorPixels = settings.errorPixels, .showLevels = settings.showLevels,
                                   .inspect = settings.inspect, .overdraw = settings.overdraw};
        if (!settings.overdraw)
        {
            const auto depth = Require(graph.CreateTexture({Width,Height,Format::D32Float,"Inspector depth"}));
            graph.Add({"Clear inspector depth", Queue::Graphics, {{depth,Access::DepthWrite}},
                       [depth](G::CommandRecorder& cmd, const RG::Resources& resources) -> G::Result<void> {
                           if (auto r = cmd.BeginRendering({}, {.clearDepth = 0}, resources[depth]); !r) return r;
                           return cmd.EndRendering();
                       }});
            options.sharedDepth = depth;
        }
        for (std::size_t i = 0; i < meshes.size(); ++i)
        {
            Items items;
            for (const auto& item : scene.terrain)
                if (item.mesh == meshes[i]) items.PushBack(item);
            const bool preserve = !settings.overdraw || i != 0;
            m_checks[i] = Require(m_detail[i]->AddPasses(graph, {target,Width,Height,preserve}, view.camera,
                                                         {items.data(),items.Size()}, options));
        }
    }

    auto Frame::Build(RG::Graph& graph, G::Texture final, const Settings& settings) -> R::Workload
    {
        m_checks = {};
        const auto color = [&](const char* label) {
            return Require(graph.CreateTexture({Width, Height, Format::RGBA8, label}));
        };
        const auto left = color("Grove");
        auto right = color("Inspector");
        Require(graph.Import(m_corners, Access::IndexRead));
        Fullscreen(graph, "Grove sky", m_sky, left);
        if (!settings.overdraw) Fullscreen(graph, "Inspector sky", m_sky, right);

        const Scene scene(settings.time);
        const auto swing = .14f * std::sin(.63f * settings.time);
        const View a(.46f + swing, settings.time), b(-.53f + swing, settings.time);
        const std::span terrain(scene.terrain.data(), scene.terrain.Size());
        const std::array views{
            R::View{{left, Width, Height, true}, a.camera, terrain, "Grove"},
            R::View{{right, Width, Height, true}, b.camera, terrain, settings.normals ? "Normals" : "Lit"}};
        R::Workload work{};
        const auto record = [&](const R::Pipeline& pipeline, std::span<const R::View> family) {
            const auto part = Require(pipeline.AddViews(graph, family));
            work.views += part.views;
            work.instances += part.instances;
            work.draws += part.draws;
            work.uploadBytes += part.uploadBytes;
        };
        if (settings.meshlets)
        {
            record(*m_lit, std::span(views).first<1>());
            Meshlets(graph, right, scene, b, settings);
        }
        else if (settings.normals)
        {
            record(*m_lit, std::span(views).first<1>());
            record(*m_normals, std::span(views).last<1>());
        }
        else record(*m_lit, views);
        if (settings.outline && !settings.overdraw)
        {
            const auto outlined = color("Outlined");
            Fullscreen(graph, "Outline", m_outline, outlined, {right});
            right = outlined;
        }
        if (settings.sprites)
        {
            const std::array overlays{
                R::View{{left, Width, Height, true}, a.pixels, {a.sprites.data(), a.sprites.Size()}, "Grove"},
                R::View{{right, Width, Height, true}, b.pixels, {b.sprites.data(), b.sprites.Size()}, "Inspector"}};
            record(*m_sprites, overlays);
        }
        Fullscreen(graph, "Compare views", m_split, final, {left, right});
        return work;
    }

    void Frame::Execute(const RG::Graph& graph, R::Workload work, bool inspect)
    {
        const auto plan = Require(graph.Compile());
        const bool time = inspect && m_device.Info().gpuTimestamps;
        if (time) Require(m_device.SetGpuTiming(true));
        const auto points = Require(plan.Execute(m_device));
        Require(m_device.Wait(points.back()));
        if (time) Require(m_device.SetGpuTiming(false));
        if (inspect)
        {
            for (std::size_t i = 0; i < m_checks.size(); ++i)
            {
                if (!m_checks[i]) continue;
                const auto report = Require(m_checks[i]->Read());
                std::array<unsigned, 16> histogram{};
                unsigned visible{};
                for (const auto& choice : report.choices)
                {
                    if (!choice.meshlet) ++work.instances;
                    if (!choice.visible) continue;
                    ++histogram.at(choice.level);
                    ++visible;
                }
                ++work.views;
                work.draws += report.draws;
                work.uploadBytes += report.uploadBytes;
                std::cout << (i ? "Tree" : "Block") << " meshlets " << visible << "/" << report.choices.Size()
                          << " visible, " << report.draws << " indirect draws";
                for (std::size_t n = 0; n < histogram.size(); ++n)
                    if (histogram[n]) std::cout << "  LOD" << n << " " << histogram[n];
                std::cout << '\n';
            }
            Inspect(plan, work, Require(plan.PassTimings(points, Require(m_device.DrainGpuTimings()))));
        }
    }

    auto Frame::Capture(const Settings& settings) -> Image
    {
        RG::Graph graph;
        const auto color = Require(graph.CreateTexture({2 * Width, Height, Format::RGBA8, "Result"}));
        const auto work = Build(graph, color, settings);
        Resources staging{m_device};
        Image pixels(2 * Width * Height);
        const auto bytes = std::as_writable_bytes(std::span(pixels));
        const auto dst = staging.Own(m_device.CreateBuffer({bytes.size(), G::Memory::Readback, "Result pixels"}));
        Require(graph.Import(dst, Access::CopyDest));
        graph.Add({"Copy", Queue::Graphics, {{color, Access::CopySource}, {dst, Access::CopyDest}},
                   [=](G::CommandRecorder& cmd, const RG::Resources& resources) {
                       return cmd.CopyTexture(resources[color], dst, Width * 8, false);
                   }});
        graph.Add({"Read", Queue::Graphics, {{dst, Access::HostRead}}, Finish, true});
        Execute(graph, work, settings.inspect);
        Require(m_device.Read(dst, 0, bytes));
        return pixels;
    }

    void Frame::Present(const G::AcquiredImage& image, const Settings& settings)
    {
        RG::Graph graph;
        Require(graph.Import(image.texture, image.initial));
        const auto work = Build(graph, image.texture, settings);
        graph.Add({"Present", Queue::Graphics, {{image.texture, Access::Present}}, Finish, true});
        Execute(graph, work, settings.inspect);
    }
}
