#ifdef NGIN_LIGHTING_VULKAN
#include <NGIN/Graphics/Backend/Vulkan.hpp>
namespace Driver = NGIN::Graphics::Vulkan;
#else
#include <NGIN/Graphics/Backend/D3D12.hpp>
namespace Driver = NGIN::Graphics::D3D12;
#endif
#include <NGIN/Renderer/Lighting.hpp>
#include <NGIN/Renderer/Transparency.hpp>
#include <NGIN/ShaderCompiler/Graphics.hpp>

#include <cmath>
#include <cstdio>
#include <utility>
#include <vector>

namespace
{
    using namespace NGIN::Renderer;
    using namespace NGIN::Graphics;
    using NGIN::Scene::Light;
    namespace SC = NGIN::ShaderCompiler;
    using Image = std::array<std::array<float, 4>, 16 * 16>;

    template<class T> auto Checked(Result<T> result) -> T
    {
        if (!result) throw std::runtime_error(result.error().message);
        return std::move(result).value();
    }

    void Check(bool success, const char* message)
    {
        if (!success) throw std::runtime_error(message);
    }

    void Test(Device& gpu)
    {
        Lighting lighting(gpu);
        constexpr std::array<std::array<float, 3>, 6> wall{{
            {-.3f, -.15f, -1}, {.3f, -.15f, -1}, {.3f, .58f, -1},
            {-.3f, -.15f, -1}, {.3f, .58f, -1}, {-.3f, .58f, -1}}};
        lighting.SetGeometry(wall, 0);
        std::vector<Light> lights{
            {.id = 1, .color = {1, 0, 1}, .direction = {0, 0, -1}, .spot = true, .shadow = true},
            {.id = 2, .color = {0, 1, 0}, .shadow = true}};

        const auto format = SC::FormatFor(gpu.Info().api);
        const PipelineDesc desc{.vertex = SC::FindShader("LocalClear.vs", format),
                                .fragment = SC::FindShader("Receiver.ps", format),
                                .bindings = LightBindings::layout, .colorFormat = Format::RGBA32Float,
                                .label = "Light probes"};
        Checked(SC::ValidatePipeline(desc, gpu.Info().api));
        const auto pipeline = Checked(gpu.CreatePipeline(desc));
        const auto target = Checked(gpu.CreateTexture({16, 16, Format::RGBA32Float, "Light probes"}));
        const auto read = Checked(gpu.CreateBuffer({sizeof(Image), Memory::Readback, "Result"}));
        const auto indices = Checked(gpu.CreateBuffer({12, Memory::Device, "Indices"}));
        const auto upload = Checked(gpu.CreateBuffer({12, Memory::Upload, "Triangle"}));
        constexpr std::array triangle{0u, 1u, 2u};
        Checked(gpu.Write(upload, 0, std::as_bytes(std::span(triangle))));
        LightStats stats{};
        bool first = true;
        const auto render = [&](float offset, unsigned budget = 2, bool brute = false) {
            auto cmd = Checked(gpu.Record());
            if (first)
            {
                Checked(cmd.Barrier(indices, Access::Undefined, Access::CopyDest));
                Checked(cmd.CopyBuffer(upload, 0, indices, 0, 12));
                Checked(cmd.Barrier(indices, Access::CopyDest, Access::IndexRead));
            }
            auto b = lighting.Prepare(cmd, lights, {}, 0, budget, offset, brute);
            stats = b.stats;
            Checked(cmd.Barrier(target, first ? Access::Undefined : Access::CopySource, Access::ColorAttachment));
            Checked(cmd.BeginRendering(target));
            Checked(cmd.Bind(pipeline, std::array{Binding{b.lights}, Binding{b.atlas}}));
            Checked(cmd.SetIndexBuffer(indices));
            Checked(cmd.DrawIndexed({3, 1, 0, 0, 0}));
            Checked(cmd.EndRendering());
            Checked(cmd.Barrier(target, Access::ColorAttachment, Access::CopySource));
            if (!first) Checked(cmd.Barrier(read, Access::HostRead, Access::CopyDest));
            Checked(cmd.CopyTexture(target, read, 256, false));
            Checked(cmd.Barrier(read, Access::CopyDest, Access::HostRead));
            Checked(gpu.Wait(Checked(gpu.Submit(Checked(cmd.Close())))));
            Image image;
            Checked(gpu.Read(read, 0, std::as_writable_bytes(std::span(image))));
            first = false;
            return image;
        };

        const auto blocked = render(0);
        constexpr unsigned center = 8 * 16 + 8;
        Check(stats.redrawn == 7 && blocked[center] == Image{}[0] && blocked[0][1] > 0, "missing shadows");
        Check(blocked[center + 32] == Image{}[0] && blocked[center - 48][0] > 0 &&
              blocked[center - 48][1] > 0, "shadow projection Y flipped");
        Check(render(0) == blocked && stats.redrawn == 0, "unstable atlas cache");
        const auto open = render(4);
        Check(stats.redrawn > 0 && stats.redrawn < 7, "expected partial atlas update");
        for (auto channel : open[center]) Check(channel > 0 && std::isfinite(channel), "stale or invalid lighting");
        Check(render(0) == blocked, "returning shutter failed to invalidate shadows");
        const auto unshadowed = render(0, 0);
        for (unsigned i = 0; i < open.size(); ++i)
            for (unsigned j = 0; j < 4; ++j)
                // A fully lit PCF kernel sums its nine weights in float.
                Check(std::abs(unshadowed[i][j] - open[i][j]) < 1e-6f, "disabling shadows failed");
        lighting.SetGeometry({});
        Check(render(0) == unshadowed && stats.unshadowed == 2, "lost direct light without geometry");
        lighting.SetGeometry(wall);
        Check(render(4) == blocked && stats.redrawn == 7, "offset moved static geometry");
        lights.clear();
        Check(render(0) == Image{}, "ambient leakage in darkness");

        for (unsigned count : {32u, 128u, 512u})
        {
            while (lights.size() < count)
            {
                auto i = unsigned(lights.size());
                lights.push_back({.id = i + 1, .position = {float(i % 23) * .25f - 2.75f,
                                 float(i / 23) * .25f - 2.75f, -1.5f}, .range = 1.1f});
            }
            const auto clustered = render(0, 0);
            Check(clustered == render(0, 0, true), "clustered and exhaustive lighting differ");
        }
        Check(render(0, 0)[center][0] > 0, "all candidates lost");
        const auto depth = Checked(gpu.CreateTexture({16, 16, Format::D32Float, "Opaque depth"}));
        auto cmd = Checked(gpu.Record());
        Checked(cmd.Barrier(target, Access::CopySource, Access::ColorAttachment));
        Checked(cmd.Barrier(depth, Access::Undefined, Access::DepthWrite));
        Checked(cmd.BeginRendering(target, {.clearColor = {.25f, .5f, .75f, 1}}, depth));
        Checked(cmd.EndRendering());
        Checked(cmd.Barrier(depth, Access::DepthWrite, Access::DepthRead));
        std::array<float, 3> panes{2, 1, 3};
        unsigned next = 3;
        Checked(SortedTransparency(cmd, target, depth, std::span<float>(panes), std::identity{},
            [&](float z) -> Result<void> {
                Check(z == float(next--), "incorrect transparent order");
                return {};
            }));
        Check(next == 0, "missing pane");
        Checked(cmd.Barrier(target, Access::ColorAttachment, Access::CopySource));
        Checked(cmd.Barrier(read, Access::HostRead, Access::CopyDest));
        Checked(cmd.CopyTexture(target, read, 256, false));
        Checked(cmd.Barrier(read, Access::CopyDest, Access::HostRead));
        Checked(gpu.Wait(Checked(gpu.Submit(Checked(cmd.Close())))));
        Image preserved;
        Checked(gpu.Read(read, 0, std::as_writable_bytes(std::span(preserved))));
        Check(preserved[center] == std::array{.25f, .5f, .75f, 1.f}, "glass discarded opaque color");
        Checked(gpu.Destroy(depth));
        for (auto handle : {ResourceHandle(upload), ResourceHandle(indices), ResourceHandle(read),
                            ResourceHandle(target), ResourceHandle(pipeline)})
            Checked(gpu.Destroy(handle));
    }
}

int main()
{
    try
    {
        auto gpu = Checked(Driver::CreateDevice({.validation = true}));
        std::printf("%s\n", gpu->Info().adapter.c_str());
        Test(*gpu);
        return 0;
    }
    catch (const std::exception& error)
    {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
}
