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

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <limits>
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
        LightView view{};
        const auto render = [&](float offset, unsigned budget = 2, bool brute = false,
                                std::array<float, 3> translation = {}) {
            auto cmd = Checked(gpu.Record());
            if (first)
            {
                Checked(cmd.Barrier(indices, Access::Undefined, Access::CopyDest));
                Checked(cmd.CopyBuffer(upload, 0, indices, 0, 12));
                Checked(cmd.Barrier(indices, Access::CopyDest, Access::IndexRead));
            }
            auto b = lighting.Prepare(cmd, lights, view, 0, budget, offset, brute, translation);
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
        view.shadowResolution = 2048;
        view.contactHardening = true;
        const auto packed = render(0);
        Check(stats.redrawn == 7 && stats.shadowResolution == 1024 && packed[center] == Image{}[0] &&
              packed[0][1] > 0, "packed atlas did not preserve lighting");
        Check(render(0) == packed && !stats.redrawn, "soft shadow cache changed");
        render(0, 1);
        Check(stats.shadowResolution == 2048 && stats.redrawn > 0, "wrong resolution after budget change");
        view = {};
        Check(render(0) == blocked, "return to standard layout left stale shadows");
        const auto unshadowed = render(0, 0);
        for (unsigned i = 0; i < open.size(); ++i)
            for (unsigned j = 0; j < 4; ++j)
                // A fully lit PCF kernel sums its nine weights in float.
                Check(std::abs(unshadowed[i][j] - open[i][j]) < 1e-6f, "disabling shadows failed");
        lighting.SetGeometry({});
        Check(render(0) == unshadowed && stats.unshadowed == 2, "lost direct light without geometry");
        lighting.SetGeometry(wall);
        Check(render(4) == blocked && stats.redrawn == 7, "offset moved static geometry");

        const auto reject = [](auto operation) {
            try { operation(); }
            catch (const std::invalid_argument&) { return; }
            throw std::runtime_error("invalid caster range or offset accepted");
        };
        reject([&] { lighting.SetGeometry(wall, 3, 0); });
        reject([&] { lighting.SetGeometry(wall, 0, 2); });
        reject([&] { lighting.SetGeometry(wall, 0, 9); });
        reject([&] { (void)render(0, 2, false, {0, 0, std::numeric_limits<float>::infinity()}); });

        // Two independent movers with the same initial footprint. The second
        // group must not inherit the shutter offset or stale depth on exit.
        std::vector<std::array<float, 3>> both(wall.begin(), wall.end());
        both.insert(both.end(), wall.begin(), wall.end());
        lighting.SetGeometry(both, 0, unsigned(wall.size()));
        Check(render(4) == blocked, "lifting shutter also lifted translated caster");
        Check(render(4, 2, false, {0, 0, -10}) == open && stats.redrawn == 2,
              "leaving range must clear one spot and one cube face");
        Check(render(4, 2, false, {0, 0, -11}) == open && !stats.redrawn,
              "out-of-range motion invalidated unrelated faces");
        Check(render(0, 2, false, {0, 0, -11}) == blocked, "translation also moved shutter");
        constexpr std::array shift{.22f, -.1f, -.38f};
        const auto mixed = render(0, 2, false, shift);
        Check(mixed != blocked && stats.redrawn == 2, "independent translation failed");
        view.eye[0] = .25f;
        Check(render(0, 2, false, shift) == mixed && !stats.redrawn, "camera invalidated moving casters");
        view = {};
        const auto shifted = render(4, 2, false, shift);
        Check(shifted != mixed && shifted != open, "second caster lost under shutter movement");
        for (std::size_t i = wall.size(); i < both.size(); ++i)
            for (unsigned j = 0; j < 3; ++j) both[i][j] += shift[j];
        lighting.SetGeometry(both);
        Check(render(0) == mixed, "combined shadows diverged from static reference");
        lighting.SetGeometry(std::span(both).subspan(wall.size()));
        Check(render(0) == shifted, "XYZ translation diverged from static reference");
        lighting.SetGeometry(wall, ~0u, 0);
        Check(render(4, 2, false, shift) == shifted, "translation without shutter failed");

        // Two triangles of the same wall in disjoint batches, one of
        // which ends early. Most of the scene should be skipped in bulk.
        constexpr unsigned batchSize = 384 * 3, batches = 64;
        std::vector<std::array<float, 3>> sparse(batchSize * batches, {100, 0, -1});
        for (unsigned i = 0; i < batchSize; ++i) sparse[batchSize + i] = wall[i % 3];
        sparse.insert(sparse.end(), wall.begin() + 3, wall.end());
        lighting.SetGeometry(sparse);
        Check(render(0) == blocked && stats.draws == 2 && stats.triangles == 2 * (384 + 1) &&
              stats.casterTests < batches * stats.faces, "sparse caster traversal lost shadows or skipped no bounds");
        Check(render(0) == blocked && !stats.casterTests, "cached static faces still tested bounds");
        lighting.SetGeometry(sparse, ~0u, 0);
        Check(render(0, 2, false, shift) == shifted, "hierarchy changed translated vertex boundaries");
        Check(render(0, 2, false, {0, 0, -10}) == open && stats.redrawn == 2,
              "hierarchy retained vacated depth");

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

        // Only the last light has visible radiance. Its -Z face is the
        // final entry of the largest shadow table, beyond the old 8 slots.
        for (auto& light : lights)
        {
            light.position = {};
            light.range = 5;
            light.shadow = true;
            light.color = {};
        }
        lights.back().color = {1, 1, 1};
        lighting.SetGeometry(wall);
        const auto dense = render(0, 512);
        Check(stats.shadowed == 512 && stats.faces == 3072 && !stats.unshadowed &&
              stats.atlasBytes <= (96u << 20) && stats.draws <= stats.faces,
              "dense point shadow allocation failed");
        Check(dense[center] == Image{}[0] && dense[0][1] > 0, "last shadow tile missing");
        Check(render(0, 512, true) == dense && !stats.redrawn, "dense atlas cache missed");
        lights.front().enabled = false;
        Check(render(0, 512) == dense && !stats.redrawn, "circuit switch displaced other cubes");
        lights.front().enabled = true;
        Check(render(0, 512) == dense && stats.redrawn == 6, "returning light displaced other cubes");
        std::ranges::reverse(lights);
        Check(render(0, 512) == dense && !stats.redrawn, "input order invalidated shadow residency");
        lights[3].position[0] += .2f;
        Check(render(0, 512) == dense && stats.redrawn == 6, "moving one light invalidated the atlas");
        for (auto& light : lights)
        {
            light.spot = true;
            light.direction = {0, 0, -1};
        }
        const auto spots = render(0, 512);
        Check(stats.shadowed == 512 && stats.faces == 512 && stats.atlasBytes <= (96u << 20) &&
              spots[center] == Image{}[0] && spots[center - 48][1] > 0, "dense spot shadow allocation failed");
        Check(render(0, 512, true) == spots && !stats.redrawn, "dense spot cache missed");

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
