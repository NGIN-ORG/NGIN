#include "Grove.hpp"
#include <NGIN/RenderGraph/RenderGraph.hpp>
#include <NGIN/ShaderCompiler/Graphics.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <iostream>
#include <stdexcept>

namespace
{
    using namespace NGIN::Graphics;
    namespace RG = NGIN::RenderGraph;
    namespace SC = NGIN::ShaderCompiler;
    constexpr unsigned Width = 2560, Height = 1440, Count = 128 * 64;
    constexpr auto Bytes = Width * Height * 4;

    template<class T>
    auto Check(Result<T> result) -> T
    {
        if (!result) throw std::runtime_error(result.error().message);
        return std::move(result).value();
    }

    struct Scene
    {
        Pipeline forward, fill, resolve, tone;
        Buffer vertices, placements, indices, triangle;
    };

    auto CreateScene(Device& device, bool dense) -> Scene
    {
        const auto api = device.Info().api;
        const auto format = SC::FormatFor(api);
        const auto shader = [&](const char* name) { return SC::FindShader(name, format); };
        const auto make = [&](PipelineDesc desc) {
            Check(SC::ValidatePipeline(desc, api));
            return Check(device.CreatePipeline(desc));
        };
        const std::array geometry{BindingLayout{0, BindingType::ReadBuffer, sizeof(Grove::Vector)},
                                  BindingLayout{1, BindingType::ReadBuffer, sizeof(Grove::Vector)}};
        const std::array images{BindingLayout{0, BindingType::SampledTexture},
                                BindingLayout{1, BindingType::SampledTexture},
                                BindingLayout{2, BindingType::SampledTexture}};
        const std::array extra{ColorTarget{Format::RGBA8}};
        Scene scene;
        scene.forward = make({.vertex = shader("Lighting.vs"), .fragment = shader("Forward.ps"),
                              .bindings = geometry, .colorFormat = Format::RGBA16Float,
                              .label = "Forward", .depth = DepthMode::GreaterEqual});
        scene.fill = make({.vertex = shader("Lighting.vs"), .fragment = shader("GBuffer.ps"),
                           .bindings = geometry, .label = "G-buffer", .depth = DepthMode::GreaterEqual,
                           .additionalColors = extra});
        scene.resolve = make({.vertex = shader("Fullscreen.vs"), .fragment = shader("Deferred.ps"),
                              .bindings = images, .colorFormat = Format::RGBA16Float, .label = "Deferred"});
        scene.tone = make({.vertex = shader("Fullscreen.vs"), .fragment = shader("Tone.ps"),
                           .bindings = std::span(images).first(1), .label = "Tone map"});

        // Use the indexed meshlet fixture. Vary only the canopy coverage.
        const Grove::Conifer tree;
        std::vector<Grove::Vector> placements(Count);
        for (unsigned i = 0; i < Count; ++i)
        {
            const float size = (dense ? 1.65f : .63f) * (.8f + .04f * (i % 11));
            placements[i] = {(i % 128 + .5f) / 64 - 1, (i / 128 + .5f) / 32 - 1,
                             size / 128, size * 1.35f / 64};
        }
        auto cmd = Check(device.Record(Queue::Graphics, "Grove geometry"));
        const auto upload = [&](const auto& data, Access access) {
            const auto bytes = std::as_bytes(std::span(data));
            const auto source = Check(device.CreateBuffer({bytes.size(), Memory::Upload}));
            const auto buffer = Check(device.CreateBuffer({bytes.size(), Memory::Device}));
            Check(device.Write(source, 0, bytes));
            Check(cmd.Barrier(buffer, Access::Undefined, Access::CopyDest));
            Check(cmd.CopyBuffer(source, 0, buffer, 0, bytes.size()));
            Check(cmd.Barrier(buffer, Access::CopyDest, access));
            Check(device.Destroy(source));
            return buffer;
        };
        scene.vertices = upload(tree.vertices, Access::VertexRead);
        scene.placements = upload(placements, Access::VertexRead);
        scene.indices = upload(tree.indices, Access::IndexRead);
        scene.triangle = upload(std::array{0u, 1u, 2u}, Access::IndexRead);
        Check(device.Wait(Check(device.Submit(Check(cmd.Close())))));
        return scene;
    }

    auto Frame(Scene scene, bool deferred, std::optional<Buffer> readback = {}) -> RG::Plan
    {
        RG::Graph graph;
        for (auto handle : {scene.vertices, scene.placements}) Check(graph.Import(handle, Access::VertexRead));
        for (auto handle : {scene.indices, scene.triangle}) Check(graph.Import(handle, Access::IndexRead));
        const auto depth = Check(graph.CreateTexture({Width, Height, Format::D32Float, "Depth"}));
        const auto hdr = Check(graph.CreateTexture({Width, Height, Format::RGBA16Float, "Radiance"}));
        const auto ldr = Check(graph.CreateTexture({Width, Height, Format::RGBA8, "Display"}));
        const auto first = deferred ? Check(graph.CreateTexture({Width, Height, Format::RGBA8, "Material"})) : hdr;
        const auto normal = deferred ? Check(graph.CreateTexture({Width, Height, Format::RGBA8, "Normal"})) : Texture{};
        RG::Pass geometry{deferred ? "G-buffer" : "Forward", Queue::Graphics,
                          {{scene.vertices, Access::VertexRead}, {scene.placements, Access::VertexRead},
                           {scene.indices, Access::IndexRead}, {first, Access::ColorAttachment}, {depth, Access::DepthWrite}},
                          [=](CommandRecorder& cmd, const RG::Resources& resources) {
                              const std::array targets{ColorAttachment{resources[first]},
                                                       ColorAttachment{deferred ? resources[normal] : Texture{}}};
                              Check(cmd.BeginAttachments(std::span(targets).first(deferred ? 2 : 1),
                                                         {resources[depth], 0.f}));
                              const std::array bindings{Binding{scene.vertices}, Binding{scene.placements}};
                              Check(cmd.Bind(deferred ? scene.fill : scene.forward, bindings));
                              Check(cmd.SetIndexBuffer(scene.indices));
                              Check(cmd.DrawIndexed({72, Count, 0, 0, 0}));
                              return cmd.EndRendering();
                          }};
        if (deferred) geometry.uses.push_back({normal, Access::ColorAttachment});
        graph.Add(std::move(geometry));
        if (deferred)
            graph.Add({"Deferred", Queue::Graphics,
                       {{scene.triangle, Access::IndexRead}, {first, Access::FragmentRead},
                        {normal, Access::FragmentRead}, {depth, Access::FragmentRead}, {hdr, Access::ColorAttachment}},
                       [=](CommandRecorder& cmd, const RG::Resources& resources) {
                           Check(cmd.BeginRendering(resources[hdr]));
                           const std::array bindings{Binding{resources[first]}, Binding{resources[normal]},
                                                     Binding{resources[depth]}};
                           Check(cmd.Bind(scene.resolve, bindings));
                           Check(cmd.SetIndexBuffer(scene.triangle));
                           Check(cmd.DrawIndexed({3, 1, 0, 0, 0}));
                           return cmd.EndRendering();
                       }});
        graph.Add({"Tone map", Queue::Graphics,
                   {{scene.triangle, Access::IndexRead}, {hdr, Access::FragmentRead}, {ldr, Access::ColorAttachment}},
                   [=](CommandRecorder& cmd, const RG::Resources& resources) {
                       Check(cmd.BeginRendering(resources[ldr]));
                       const std::array bindings{Binding{resources[hdr]}};
                       Check(cmd.Bind(scene.tone, bindings));
                       Check(cmd.SetIndexBuffer(scene.triangle));
                       Check(cmd.DrawIndexed({3, 1, 0, 0, 0}));
                       return cmd.EndRendering();
                   }, true});
        if (readback)
        {
            Check(graph.Import(*readback, Access::CopyDest));
            graph.Add({"Read pixels", Queue::Graphics, {{ldr, Access::CopySource}, {*readback, Access::CopyDest}},
                       [=](CommandRecorder& cmd, const RG::Resources& resources) {
                           return cmd.CopyTexture(resources[ldr], *readback, Width * 4, false);
                       }});
            graph.Add({"Host", Queue::Graphics, {{*readback, Access::HostRead}},
                       [](CommandRecorder&, const RG::Resources&) -> Result<void> { return {}; }, true});
        }
        return Check(graph.Compile());
    }

    auto Pixels(Device& device, const Scene& scene, bool deferred) -> std::vector<unsigned char>
    {
        const auto output = Check(device.CreateBuffer({Bytes, Memory::Readback}));
        const auto plan = Frame(scene, deferred, output);
        const auto points = Check(plan.Execute(device));
        Check(device.Wait(points.back()));
        std::vector<unsigned char> image(Bytes);
        Check(device.Read(output, 0, std::as_writable_bytes(std::span(image))));
        Check(device.Destroy(output));
        return image;
    }

    auto Verify(Device& device, const Scene& scene) -> unsigned
    {
        const auto forward = Pixels(device, scene, false);
        const auto deferred = Pixels(device, scene, true);
        int delta = 0;
        unsigned covered = 0, illuminated = 0;
        for (unsigned i = 0; i < Bytes; i += 4)
        {
            if (forward[i + 3] != deferred[i + 3]) throw std::runtime_error("Coverage differs");
            covered += forward[i + 3] != 0;
            illuminated += forward[i + 1] > 64;
            for (unsigned j = i; j < i + 3; ++j)
                delta = std::max(delta, std::abs(forward[j] - deferred[j]));
        }
        if (illuminated < Width * Height / 20 || delta > 1)
            throw std::runtime_error("Invalid lighting comparison, maximum channel error " + std::to_string(delta));
        std::cout << covered << "/" << Width * Height << " covered pixels, max RGB8 error " << delta << '\n';
        return covered;
    }

    void Compare(Device& device, const Scene& scene)
    {
        const std::array plans{Frame(scene, false), Frame(scene, true)};
        std::array<std::vector<double>, 2> gpu, submit;
        constexpr unsigned Warmup = 4, Samples = 32;
        using Clock = std::chrono::steady_clock;
        Check(device.SetGpuTiming(true));
        for (unsigned round = 0; round < Warmup + Samples; ++round)
            for (unsigned step = 0; step < 2; ++step)
            {
                const auto i = (step + round) % 2;
                const auto start = Clock::now();
                const auto points = Check(plans[i].Execute(device));
                const auto cpu = std::chrono::duration<double, std::micro>(Clock::now() - start).count();
                Check(device.Wait(points.back()));
                const auto samples = Check(device.DrainGpuTimings());
                Check(device.Collect());
                if (round < Warmup) continue;
                const auto durations = Check(plans[i].PassTimings(points, samples));
                double total = 0;
                for (auto ns : durations)
                {
                    if (!ns || !std::isfinite(*ns) || *ns < 0) throw std::runtime_error("Invalid pass timing");
                    total += *ns / 1000.;
                }
                if (!total) throw std::runtime_error("GPU timestamps did not advance");
                gpu[i].push_back(total);
                submit[i].push_back(cpu);
            }
        Check(device.SetGpuTiming(false));
        for (unsigned i = 0; i < 2; ++i)
        {
            std::ranges::sort(gpu[i]);
            std::ranges::sort(submit[i]);
            const auto median = [](const auto& series) { return (series[Samples / 2 - 1] + series[Samples / 2]) * .5; };
            std::cout << Check(plans[i].Inspect()).text
                      << (i ? "Deferred" : "Forward") << " GPU median " << median(gpu[i]) << " us, p95 "
                      << gpu[i][(95 * Samples - 1) / 100] << " us, CPU submission median " << median(submit[i])
                      << " us (" << Samples << " frames)\n";
        }
    }
}

void TestLighting(NGIN::Graphics::Device& device, bool timings)
{
    unsigned prior = 0;
    for (bool dense : {false, true})
    {
        const auto scene = CreateScene(device, dense);
        std::cout << (dense ? "Dense" : "Open") << " grove, 8192 trees, 2560x1440\n";
        const auto covered = Verify(device, scene);
        if (covered <= prior) throw std::runtime_error("Dense canopy did not increase coverage");
        prior = covered;
        if (timings) Compare(device, scene);
        for (auto handle : {scene.vertices, scene.placements, scene.indices, scene.triangle}) Check(device.Destroy(handle));
        for (auto pipeline : {scene.forward, scene.fill, scene.resolve, scene.tone}) Check(device.Destroy(pipeline));
    }
}
