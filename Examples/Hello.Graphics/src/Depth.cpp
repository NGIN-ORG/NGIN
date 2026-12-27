#include <NGIN/RenderGraph/RenderGraph.hpp>
#include <NGIN/ShaderCompiler/Graphics.hpp>

#include <algorithm>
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
    // Sample mip 1 of layer 1 while the transfer queue updates a disjoint mip.
    constexpr std::uint32_t BaseWidth = 19, BaseHeight = 15, Pitch = 256, Offset = 4096;
    const auto colors = Check(device.CreateTextureSet({BaseWidth, BaseHeight, Format::RGBA8, "Color"}, 2, 2));
    const auto depths = Check(device.CreateTextureSet({BaseWidth, BaseHeight, Format::D32Float, "Depth"}, 2, 2));
    const auto color = colors[3], depth = depths[3], patch = colors[2], sibling = colors[1];
    for (auto handle : {color, depth, patch, sibling}) Check(graph.Import(handle, Access::Undefined));
    constexpr Rect Area{4, 3, 5, 4};
    std::array<std::uint32_t, (Offset + Pitch * Height) / 4> pixels{};
    std::fill(pixels.begin(), pixels.begin() + Offset / 4, 0x11223344u);
    std::fill(pixels.begin() + Offset / 4, pixels.end(), 0x55667788u);
    const auto data = Check(device.CreateBuffer({sizeof(pixels), Memory::Upload, "Patch upload"}));
    const auto copied = Check(device.CreateBuffer({sizeof(pixels), Memory::Readback, "Patch readback"}));
    Check(device.Write(data, 0, std::as_bytes(std::span(pixels))));
    Check(graph.Import(data, Access::CopySource));
    Check(graph.Import(copied, Access::CopyDest));
    graph.Add({"Initialize", Queue::Transfer, {{data, Access::CopySource}, {patch, Access::CopyDest},
                                               {sibling, Access::CopyDest}},
               [=](CommandRecorder& cmd, const RG::Resources&) {
                   Check(cmd.CopyTexture(patch, data, Pitch, true));
                   return cmd.CopyTexture(sibling, data, Pitch, true, {}, Offset);
               }});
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
    graph.Add({"Patch", Queue::Transfer, {{data, Access::CopySource}, {patch, Access::CopyDest, true}},
               [=](CommandRecorder& cmd, const RG::Resources&) {
                   return cmd.CopyTexture(patch, data, Pitch, true, Area, Offset);
               }});
    graph.Add({"Check patch", Queue::Transfer, {{patch, Access::CopySource}, {sibling, Access::CopySource},
                                                {copied, Access::CopyDest}},
               [=](CommandRecorder& cmd, const RG::Resources&) {
                   Check(cmd.CopyTexture(patch, copied, Pitch, false));
                   return cmd.CopyTexture(sibling, copied, Pitch, false, Area, Offset);
               }});
    graph.Add({"Copy", Queue::Transfer, {{tiles, Access::CopySource}, {readback, Access::CopyDest}},
               [=](CommandRecorder& cmd, const RG::Resources&) {
                   return cmd.CopyBuffer(tiles, 0, readback, 0, sizeof(result));
               }});
    graph.Add({"Host", Queue::Transfer, {{readback, Access::HostRead}, {copied, Access::HostRead}},
               [](CommandRecorder&, const RG::Resources&) -> Result<void> { return {}; }, true});
    const auto points = Check(Check(graph.Compile()).Execute(device));
    for (auto view : colors) Check(device.Destroy(view));
    for (auto view : depths) Check(device.Destroy(view));
    Check(device.Wait(points.back()));
    Check(device.Collect());
    Check(device.Read(readback, 0, std::as_writable_bytes(std::span(result))));
    for (std::size_t i = 0; i < result.size(); ++i)
    {
        const auto covered = 2 * (i % Columns) >= 3;
        if (result[i][0] != (covered ? .5f : 0.f) || result[i][1] != (covered ? 1.f : 0.f))
            throw std::runtime_error("Depth or color mismatch in tile " + std::to_string(i));
    }
    Check(device.Read(copied, 0, std::as_writable_bytes(std::span(pixels))));
    for (unsigned y = 0; y < BaseHeight; ++y)
        for (unsigned x = 0; x < BaseWidth; ++x)
        {
            const bool inside = x >= Area.x && x < Area.x + Area.width && y >= Area.y && y < Area.y + Area.height;
            if (pixels[y * Pitch / 4 + x] != (inside ? 0x55667788u : 0x11223344u))
                throw std::runtime_error("Partial mip upload changed unexpected pixels");
        }
    for (unsigned y = 0; y < Area.height; ++y)
        for (unsigned x = 0; x < Area.width; ++x)
            if (pixels[(Offset + y * Pitch) / 4 + x] != 0x55667788u)
                throw std::runtime_error("Disjoint layer was modified");
    for (auto handle : {upload, indices, tiles, readback, data, copied}) Check(device.Destroy(handle));
    Check(device.Destroy(draw));
    Check(device.Destroy(reduce));
    std::cout << "9x7 reversed depth and color reduced to 5x4 tiles including odd edges\n";
}
