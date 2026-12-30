#include <NGIN/Graphics/Backend/Vulkan.hpp>
#ifdef _WIN32
#include <NGIN/Graphics/Backend/D3D12.hpp>
#endif
#include <NGIN/Renderer/Interior/Provider.hpp>
#include <NGIN/Renderer/Terrain/Provider.hpp>
#include <algorithm>
#include <cstdio>

namespace
{
    namespace G = NGIN::Graphics;
    namespace R = NGIN::Renderer;

    template<class T> auto Check(G::Result<T> result) -> T
    {
        if (!result) throw std::runtime_error(result.error().message);
        return std::move(result).value();
    }

    void Reject(auto operation)
    {
        try { operation(); }
        catch (const std::exception&) { return; }
        throw std::runtime_error("Invalid provider request succeeded");
    }

    // Register a third choice from the application, using its own quality policy.
    auto Economical(const R::ViewSource& source, const R::ViewPipeline& pipeline) -> std::unique_ptr<R::SceneView>
    {
        auto settings = pipeline;
        settings.shadowResolution = 512;
        settings.shadowBudget = 2;
        return std::make_unique<R::Interior::StaticView>(source, settings);
    }

    void Run(G::Device& gpu, const std::filesystem::path& data, std::string_view only)
    {
        using namespace R;
        ProviderRegistry registry;
        registry.Add(Interior::StaticProvider());
        registry.Add(Terrain::StaticProvider());
        registry.Add({"small", Bit(IndirectMode::Off), Bit(LocalMode::Clustered), false, false, false, Economical});
        const Position a{-1,0,0}, b{1,0,0}, c{1,2,0}, d{-1,2,0}, e{-1,0,2}, f{1,0,2};
        const std::array geometry{Facet{{a,b,c}}, Facet{{a,c,d}}, Facet{{e,f,b}}, Facet{{e,b,a}}};
        const ViewSource source{gpu, G::Format::RGBA8, data, geometry};
        Reject([&] { registry.Add(Interior::StaticProvider()); });
        Reject([&] { registry.Add({}); });
        Reject([&] { (void)registry.Create("invalid", source, {}); });
        Reject([&] { (void)registry.Create("interior", source, {.indirect = IndirectMode::Hybrid}); });
        const auto patches = Terrain::StaticProvider().Resolve({.indirect = IndirectMode::SurfaceCache}, false);
        if (patches.surface.model != NGIN::Scene::SurfaceModel::Patches ||
            patches.surface.filter != NGIN::Scene::SurfaceFilter::Stable)
            throw std::runtime_error("Missing surface GI defaults");
        Reject([&] { (void)Interior::StaticProvider().Resolve(patches, false); });
        Reject([&] { (void)Terrain::StaticProvider().Resolve({.surface = patches.surface}, false); });
        Reject([&] { (void)registry.Create("small", source, {.local = LocalMode::Traced}); });
        Reject([&] { (void)Terrain::StaticProvider().Resolve({.traversal = Traversal::Hardware}, false); });
        if (Interior::StaticProvider().Resolve({.indirect = IndirectMode::SurfaceCache}, false).traversal != Traversal::Compute)
            throw std::runtime_error("Automatic traversal failed");

        constexpr unsigned width = 256, height = 144;
        const G::TextureDesc desc{width, height, source.format, "Provider output"};
        const auto texture = Check(gpu.CreateTexture(desc));
        constexpr auto bytes = width * height * 4;
        const auto read = Check(gpu.CreateBuffer({bytes, G::Memory::Readback, "Provider readback"}));
        bool first = true;
        for (const auto& provider : registry.Providers())
        {
            if (!only.empty() && provider.id != only) continue;
            const auto render = [&](float intensity, IndirectMode mode = IndirectMode::Off) {
                auto view = registry.Create(provider.id, source, {.indirect = mode, .local = LocalMode::Clustered});
                const NGIN::Scene::Light light{.id = 1, .position = {0, 1, 1}, .color = {1, .4f, .15f}, .intensity = intensity};
                view->Draw({{texture, desc, first ? G::Access::Undefined : G::Access::CopySource},
                            {0,0,width,height}, {0,1,3}, {0,0,-1}, .6f, {&light,1}});
                view->Drain();
                auto cmd = Check(gpu.Record(G::Queue::Graphics, "Read provider"));
                Check(cmd.Barrier(texture, G::Access::ColorAttachment, G::Access::CopySource));
                if (!first) Check(cmd.Barrier(read, G::Access::HostRead, G::Access::CopyDest));
                Check(cmd.CopyTexture(texture, read, width * 4, false));
                Check(cmd.Barrier(read, G::Access::CopyDest, G::Access::HostRead));
                Check(gpu.Wait(Check(gpu.Submit(Check(cmd.Close())))));
                std::vector<std::byte> pixels(bytes);
                Check(gpu.Read(read, 0, pixels));
                first = false;
                return pixels;
            };
            const auto dark = render(0);
            const auto lit = render(5);
            unsigned changed{};
            for (unsigned i = 0; i < bytes; i += 4)
                changed += int(lit[i]) > int(dark[i]) + 3;
            std::printf("%s illuminated %u pixels\n", provider.id.c_str(), changed);
            for (auto mode : {IndirectMode::SurfaceCache, IndirectMode::IrradianceProbes, IndirectMode::Hybrid,
                              IndirectMode::DDGI, IndirectMode::SplitRC})
            {
                if (!(provider.indirect & Bit(mode))) continue;
                if (render(5, mode) == lit)
                    throw std::runtime_error(provider.id + " ignored indirect mode " + std::to_string(unsigned(mode)));
            }
            if (changed < 500) throw std::runtime_error("Provider lost the local light or geometry");
        }
        Check(gpu.Destroy(read));
        Check(gpu.Destroy(texture));
        if (first) throw std::invalid_argument("Unknown provider");
    }
}

int main(int argc, char** argv)
{
    try
    {
        const std::string_view backend = argc > 1 ? argv[1] : "vulkan";
        const bool vulkan = backend == "vulkan";
        if (!vulkan && backend != "d3d12") throw std::invalid_argument("Choose d3d12 or vulkan");
        auto device =
#ifdef _WIN32
            !vulkan ? Check(G::D3D12::CreateDevice({.validation = true})) :
#else
            !vulkan ? throw std::invalid_argument("D3D12 requires Windows") :
#endif
            Check(G::Vulkan::CreateDevice({.validation = true}));
        Run(*device, std::filesystem::absolute(argv[0]).parent_path().parent_path(), argc > 2 ? argv[2] : "");
        return 0;
    }
    catch (const std::exception& e)
    {
        std::fprintf(stderr, "%s\n", e.what());
        return 1;
    }
}
