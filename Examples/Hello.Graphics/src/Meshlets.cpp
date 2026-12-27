#include <NGIN/RenderGraph/RenderGraph.hpp>
#include <NGIN/ShaderCompiler/Graphics.hpp>

#include <algorithm>
#include <array>
#include <iostream>
#include <stdexcept>

namespace
{
    using namespace NGIN::Graphics;
    namespace RG = NGIN::RenderGraph;
    namespace SC = NGIN::ShaderCompiler;

    template<class T>
    auto Check(Result<T> result) -> T
    {
        if (!result) throw std::runtime_error(result.error().message);
        return std::move(result).value();
    }

    constexpr std::uint32_t Columns = 128, Rows = 64, Candidates = Columns * Rows;
    constexpr std::uint32_t Width = Columns * 16, Height = Rows * 16, Pitch = Width * 4;
    struct Vector { float x, y, z, w; };

    struct Conifer
    {
        std::array<Vector, 28> vertices;
        std::array<std::uint32_t, 72> indices;

        Conifer()
        {
            // Four hexagonal crowns, with local triangle indices shared by both geometry paths.
            constexpr float x[] = {1, .5f, -.5f, -1, -.5f, .5f};
            constexpr float z[] = {0, 1, 1, 0, -1, -1};
            for (std::uint32_t layer = 0; layer < 4; ++layer)
            {
                const auto base = layer * 7;
                const auto y = -1.f + .4375f * layer;
                const auto green = .25f + .125f * layer;
                vertices[base + 6] = {0, y + .6875f, .5f, green};
                for (std::uint32_t i = 0; i < 6; ++i)
                {
                    vertices[base + i] = {x[i] * (1.f - .1875f * layer), y, .5f + z[i] * .25f, green};
                    const auto face = 3 * (layer * 6 + i);
                    indices[face] = base + i;
                    indices[face + 1] = base + (i + 1) % 6;
                    indices[face + 2] = base + 6;
                }
            }
        }
    };

    struct Path
    {
        std::string label;
        Pipeline pipeline;
        Buffer grid;
        bool direct;
        Texture color;
        Buffer readback;
    };
}

void TestMeshlets(NGIN::Graphics::Device& device)
{
    const auto& info = device.Info();
    const auto format = SC::FormatFor(info.api);
    Check(device.SetGpuTiming(info.gpuTimestamps));
    const Conifer tree;
    std::vector<Vector> positions(Candidates);
    std::vector<std::uint32_t> expected;
    for (std::uint32_t i = 0; i < Candidates; ++i)
    {
        const auto x = (i % Columns) * 16 + 8;
        const auto y = (i / Columns) * 16 + 8;
        positions[i] = {i % 5 == 0 ? 2.f : 2.f * x / Width - 1.f, 1.f - 2.f * y / Height,
                        12.f / Width, 14.f / Height};
        if (i % 5 != 0) expected.push_back(i);
    }

    // Upload once. No host visibility decision or readback between culling and the last draw.
    auto upload = Check(device.Record(Queue::Graphics, "Grove upload"));
    RG::Graph graph;
    const auto make = [&](const auto& data, std::string label) {
        const auto bytes = std::as_bytes(std::span(data));
        auto source = Check(device.CreateBuffer({bytes.size(), Memory::Upload, label}));
        auto target = Check(device.CreateBuffer({bytes.size(), Memory::Device, label}));
        Check(device.Write(source, 0, bytes));
        Check(upload.Barrier(target, Access::Undefined, Access::CopyDest));
        Check(upload.CopyBuffer(source, 0, target, 0, bytes.size()));
        Check(device.Destroy(source));
        return target;
    };
    const auto instances = make(positions, "Placements");
    const auto vertices = make(tree.vertices, "Meshlet vertices");
    const auto indices = make(tree.indices, "Local indices");
    const auto visible = make(std::vector<std::uint32_t>(Candidates + 1), "Visible count and IDs");
    const auto indexed = make(std::array{DrawIndexedArguments{72, 0, 0, 0, 0}}, "Indexed arguments");
    const auto mesh = make(std::array{DispatchMeshArguments{0}}, "Mesh grid");
    const auto task = make(std::array{DispatchMeshArguments{0}}, "Task grid");
    const auto count = make(std::array{0u}, "Draw count");
    const auto ready = Check(device.Submit(Check(upload.Close())));
    for (auto handle : {instances, vertices, indices, visible, indexed, mesh, task, count})
        Check(graph.Import(handle, Access::CopyDest, ready));

    const std::array cullLayout{BindingLayout{0, BindingType::ReadBuffer, 16}, BindingLayout{1, BindingType::WriteBuffer, 4},
                                BindingLayout{2, BindingType::WriteBuffer, 4}, BindingLayout{3, BindingType::WriteBuffer, 4},
                                BindingLayout{4, BindingType::WriteBuffer, 4}, BindingLayout{5, BindingType::WriteBuffer, 4}};
    const PipelineDesc cullDesc{.compute = SC::FindShader("GroveCull.cs", format), .bindings = cullLayout, .label = "Grove cull"};
    Check(SC::ValidatePipeline(cullDesc, info.api));
    const auto cull = Check(device.CreatePipeline(cullDesc));
    graph.Add({"Grove cull", Queue::Compute,
               {{instances, Access::ComputeRead}, {visible, Access::ComputeWrite, true}, {indexed, Access::ComputeWrite, true},
                {mesh, Access::ComputeWrite, true}, {task, Access::ComputeWrite, true}, {count, Access::ComputeWrite, true}},
               [=](CommandRecorder& cmd, const RG::Resources&) -> Result<void> {
                   const std::array bindings{Binding{instances}, Binding{visible}, Binding{indexed}, Binding{mesh},
                                             Binding{task}, Binding{count}};
                   Check(cmd.Bind(cull, bindings));
                   return cmd.Dispatch(Candidates / 64);
               }});
    const auto depth = Check(graph.CreateTexture({Width, Height, Format::D32Float, "Grove depth"}));
    const std::array layout{cullLayout[0], BindingLayout{1, BindingType::ReadBuffer, 4},
                            BindingLayout{2, BindingType::ReadBuffer, 16}, BindingLayout{3, BindingType::ReadBuffer, 4}};
    if (info.api != Api::OpenGL)
    {
        // Check the cooked interfaces even on machines without mesh support.
        PipelineDesc probe{.fragment = SC::FindShader("Grove.ps", format), .bindings = layout,
                           .mesh = SC::FindShader("GroveAmplified.ms", format), .task = SC::FindShader("Grove.as", format)};
        Check(SC::ValidatePipeline(probe, info.api));
        std::swap(probe.mesh, probe.task);
        if (SC::ValidatePipeline(probe, info.api)) throw std::runtime_error("Swapped task and mesh bytecode accepted");
        std::swap(probe.mesh, probe.task);
        probe.bindings = std::span(layout).first(3);
        if (SC::ValidatePipeline(probe, info.api)) throw std::runtime_error("Missing meshlet index binding accepted");
    }
    std::vector<Path> paths;
    const auto add = [&](std::string label, Buffer grid, std::string_view stage, bool direct = false) {
        PipelineDesc desc{.fragment = SC::FindShader("Grove.ps", format), .bindings = layout,
                          .label = label, .depth = DepthMode::GreaterEqual};
        if (grid == indexed)
        {
            desc.vertex = SC::FindShader(stage, format);
            desc.bindings = std::span(layout).first(3);
        }
        else
        {
            desc.mesh = SC::FindShader(stage, format);
            if (grid == task) desc.task = SC::FindShader("Grove.as", format);
        }
        Check(SC::ValidatePipeline(desc, info.api));
        const auto image = Check(graph.CreateTexture({Width, Height, Format::RGBA8, label}));
        const auto readback = Check(device.CreateBuffer({Pitch * Height, Memory::Readback, label}));
        Check(graph.Import(readback, Access::CopyDest));
        paths.push_back({label, Check(device.CreatePipeline(desc)), grid, direct, image, readback});
    };
    add("Indexed", indexed, "Grove.vs");
    const auto fits = [](const GroupLimits& limits, std::uint32_t groups, std::uint32_t lanes) {
        return limits.maxGroups[0] >= groups && limits.maxTotalGroups >= groups &&
               limits.maxSize[0] >= lanes && limits.maxInvocations >= lanes;
    };
    if (info.meshShaders && info.maxMeshVertices >= 28 && info.maxMeshPrimitives >= 24 &&
        fits(info.meshLimits, Candidates, 32))
    {
        add("Mesh direct", mesh, "Grove.ms", true);
        add("Mesh 32", mesh, "Grove.ms");
        if (fits(info.meshLimits, Candidates, 64)) add("Mesh 64", mesh, "GroveWide.ms");
        if (info.taskShaders && info.maxTaskPayloadBytes >= 128 && fits(info.taskLimits, Candidates / 32, 32))
            add("Task + mesh", task, "GroveAmplified.ms");
    }
    else std::cout << "Using indexed fallback for this device\n";

    const auto repeats = paths.size() > 1 ? 8u : 1u;
    for (unsigned round = 0; round < repeats; ++round)
        for (const auto& path : paths)
        {
            const bool useIndex = path.grid == indexed;
            graph.Add({path.label, Queue::Graphics,
                       {{instances, Access::VertexRead}, {visible, Access::VertexRead}, {vertices, Access::VertexRead},
                        {indices, useIndex ? Access::IndexRead : Access::VertexRead}, {path.grid, Access::IndirectRead},
                        {count, Access::IndirectRead}, {path.color, Access::ColorAttachment}, {depth, Access::DepthWrite}},
                       [=](CommandRecorder& cmd, const RG::Resources& resources) -> Result<void> {
                           const std::array bindings{Binding{instances}, Binding{visible}, Binding{vertices}, Binding{indices}};
                           Check(cmd.BeginRendering(resources[path.color], {.clearDepth = 0.f}, resources[depth]));
                           Check(cmd.Bind(path.pipeline, std::span(bindings).first(useIndex ? 3 : 4)));
                           if (useIndex)
                           {
                               Check(cmd.SetIndexBuffer(indices));
                               Check(cmd.DrawIndexedIndirectCount(indexed, count, 1));
                           }
                           else if (path.direct) Check(cmd.DispatchMesh(Candidates));
                           else Check(cmd.DispatchMeshIndirectCount(path.grid, count, 1));
                           return cmd.EndRendering();
                       }, true});
        }

    std::vector<std::uint32_t> ids(Candidates + 1);
    const auto stats = Check(device.CreateBuffer({ids.size() * 4, Memory::Readback, "Compacted IDs"}));
    Check(graph.Import(stats, Access::CopyDest));
    RG::Pass read{"Read images", Queue::Transfer, {{visible, Access::CopySource}, {stats, Access::CopyDest}},
                  [&](CommandRecorder& cmd, const RG::Resources& resources) -> Result<void> {
                      for (const auto& path : paths)
                          Check(cmd.CopyTexture(resources[path.color], path.readback, Pitch, false));
                      return cmd.CopyBuffer(visible, 0, stats, 0, ids.size() * 4);
                  }};
    RG::Pass host{"Host", Queue::Transfer, {{stats, Access::HostRead}},
                  [](CommandRecorder&, const RG::Resources&) -> Result<void> { return {}; }, true};
    for (const auto& path : paths)
    {
        read.uses.push_back({path.color, Access::CopySource});
        read.uses.push_back({path.readback, Access::CopyDest});
        host.uses.push_back({path.readback, Access::HostRead});
    }
    graph.Add(std::move(read));
    graph.Add(std::move(host));
    const auto plan = Check(graph.Compile());
    const auto points = Check(plan.Execute(device));
    Check(device.Wait(points.back()));
    const auto samples = Check(device.DrainGpuTimings());
    const auto timings = Check(plan.PassTimings(points, samples));
    Check(device.Read(stats, 0, std::as_writable_bytes(std::span(ids))));
    if (ids.front() != expected.size()) throw std::runtime_error("Compacted grove count mismatch");
    ids.resize(ids.front() + 1);
    std::sort(ids.begin() + 1, ids.end());
    if (!std::equal(expected.begin(), expected.end(), ids.begin() + 1))
        throw std::runtime_error("Compacted grove IDs mismatch");
    std::vector<std::uint32_t> reference;
    for (const auto& path : paths)
    {
        std::vector<std::uint32_t> image(Width * Height);
        Check(device.Read(path.readback, 0, std::as_writable_bytes(std::span(image))));
        if (reference.empty())
        {
            for (std::uint32_t i = 0; i < Candidates; ++i)
                if ((image[(i / Columns * 16 + 8) * Width + (i % Columns * 16 + 8)] != 0) != (i % 5 != 0))
                    throw std::runtime_error("Indexed grove coverage mismatch");
            reference = std::move(image);
        }
        else if (image != reference) throw std::runtime_error(path.label + " coverage, depth or material mismatch");
        std::cout << path.label << " verified " << expected.size() << " trees and " << reference.size() << " pixels";
        if (info.gpuTimestamps)
        {
            std::vector<double> times;
            for (std::size_t i = 0; i < timings.size(); ++i)
                if (plan.Passes()[i].name == path.label && timings[i]) times.push_back(*timings[i] / 1000.);
            if (times.size() != repeats) throw std::runtime_error("Missing meshlet timestamps");
            if (repeats > 1) times.erase(times.begin());
            std::ranges::sort(times);
            std::cout << ", median draw " << times[times.size() / 2] << " us";
        }
        std::cout << '\n';
        Check(device.Destroy(path.pipeline));
        Check(device.Destroy(path.readback));
    }
    for (auto handle : {instances, vertices, indices, visible, indexed, mesh, task, count, stats}) Check(device.Destroy(handle));
    Check(device.Destroy(cull));
}
