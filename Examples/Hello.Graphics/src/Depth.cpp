#include <NGIN/RenderGraph/RenderGraph.hpp>
#include <NGIN/ShaderCompiler/Graphics.hpp>

#include <array>
#include <iostream>
#include <stdexcept>

namespace
{
    using namespace NGIN::Graphics;
    template<class T>
    auto Check(Result<T> result) -> T
    {
        if (!result) throw std::runtime_error(result.error().message);
        return std::move(result).value();
    }
}

void TestDepth(NGIN::Graphics::Device& device)
{
    namespace RG = NGIN::RenderGraph;
    namespace SC = NGIN::ShaderCompiler;
    constexpr std::array triangle{0u, 1u, 2u};
    constexpr std::uint32_t Width = 9, Height = 7, Columns = (Width + 1) / 2, Rows = (Height + 1) / 2;
    std::array<std::array<float, 2>, Columns * Rows> result{};
    const auto upload = Check(device.CreateBuffer({sizeof(triangle), Memory::Upload, "Triangle upload"}));
    const auto indices = Check(device.CreateBuffer({sizeof(triangle), Memory::Device, "Triangle indices"}));
    const auto tiles = Check(device.CreateBuffer({sizeof(result), Memory::Device, "Coarse Z"}));
    const auto readback = Check(device.CreateBuffer({sizeof(result), Memory::Readback, "Tile readback"}));
    Check(device.Write(upload, 0, std::as_bytes(std::span(triangle))));

    const auto api = device.Info().api;
    const auto format = SC::FormatFor(api);
    const PipelineDesc drawDesc{.vertex = SC::FindShader("Fullscreen.vs", format),
                                .fragment = SC::FindShader("Scene.ps", format),
                                .label = "Occluder", .depth = DepthMode::GreaterEqual};
    const std::array layout{BindingLayout{0, BindingType::SampledTexture}, BindingLayout{1, BindingType::SampledTexture},
                            BindingLayout{2, BindingType::Sampler}, BindingLayout{3, BindingType::WriteBuffer, 8}};
    const PipelineDesc reduceDesc{.compute = SC::FindShader("Depth.cs", format), .bindings = layout, .label = "Reduce"};
    Check(SC::ValidatePipeline(drawDesc, api));
    Check(SC::ValidatePipeline(reduceDesc, api));
    const auto draw = Check(device.CreatePipeline(drawDesc));
    const auto reduce = Check(device.CreatePipeline(reduceDesc));

    RG::Graph graph;
    for (auto handle : {indices, tiles}) Check(graph.Import(handle, Access::Undefined));
    Check(graph.Import(upload, Access::CopySource));
    Check(graph.Import(readback, Access::CopyDest));
    const auto color = Check(graph.CreateTexture({Width, Height, Format::RGBA8, "Color"}));
    const auto depth = Check(graph.CreateTexture({Width, Height, Format::D32Float, "Depth"}));
    graph.Add({"Upload", Queue::Transfer, {{upload, Access::CopySource}, {indices, Access::CopyDest}},
               [=](CommandRecorder& cmd, const RG::Resources&) {
                   return cmd.CopyBuffer(upload, 0, indices, 0, sizeof(triangle));
               }});
    graph.Add({"Occluder", Queue::Graphics, {{indices, Access::IndexRead}, {color, Access::ColorAttachment},
                                              {depth, Access::DepthWrite}},
               [=](CommandRecorder& cmd, const RG::Resources& resources) {
                   Check(cmd.BeginRendering(resources[color], {.clearDepth = 0.f}, resources[depth]));
                   Check(cmd.Bind(draw, {}));
                   Check(cmd.Scissor({3, 0, Width - 3, Height}));
                   Check(cmd.SetIndexBuffer(indices));
                   Check(cmd.DrawIndexed({3, 1, 0, 0, 0}));
                   return cmd.EndRendering();
               }});
    graph.Add({"Reduce", Queue::Compute, {{depth, Access::ComputeRead}, {color, Access::ComputeRead},
                                          {tiles, Access::ComputeWrite}},
               [=](CommandRecorder& cmd, const RG::Resources& resources) {
                   const std::array bindings{Binding{resources[depth]}, Binding{resources[color]},
                                             Binding{{}, Filter::Nearest}, Binding{tiles}};
                   Check(cmd.Bind(reduce, bindings));
                   return cmd.Dispatch(1);
               }});
    graph.Add({"Copy", Queue::Transfer, {{tiles, Access::CopySource}, {readback, Access::CopyDest}},
               [=](CommandRecorder& cmd, const RG::Resources&) {
                   return cmd.CopyBuffer(tiles, 0, readback, 0, sizeof(result));
               }});
    graph.Add({"Host", Queue::Transfer, {{readback, Access::HostRead}},
               [](CommandRecorder&, const RG::Resources&) -> Result<void> { return {}; }, true});
    const auto points = Check(Check(graph.Compile()).Execute(device));
    Check(device.Wait(points.back()));
    Check(device.Collect());
    Check(device.Read(readback, 0, std::as_writable_bytes(std::span(result))));
    for (std::size_t i = 0; i < result.size(); ++i)
    {
        const auto covered = 2 * (i % Columns) >= 3;
        if (result[i][0] != (covered ? .5f : 0.f) || result[i][1] != (covered ? 1.f : 0.f))
            throw std::runtime_error("Depth or color mismatch in tile " + std::to_string(i));
    }
    for (auto handle : {upload, indices, tiles, readback}) Check(device.Destroy(handle));
    Check(device.Destroy(draw));
    Check(device.Destroy(reduce));
    std::cout << "9x7 reversed depth and color reduced to 5x4 tiles including odd edges\n";
}
