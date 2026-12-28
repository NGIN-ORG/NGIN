#include <NGIN/Graphics/TextureTable.hpp>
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

    template<class T>
    auto Check(Result<T> result) -> T
    {
        if (!result) throw std::runtime_error(result.error().message);
        return std::move(result).value();
    }

    auto Draw(Device& device, Pipeline pipeline, const TextureSnapshot& snapshot, Buffer output) -> QueuePoint
    {
        constexpr std::array triangle{0u, 1u, 2u};
        const auto entries = std::as_bytes(snapshot.Entries());
        const auto upload = Check(device.CreateBuffer({entries.size() + sizeof(triangle), Memory::Upload, "IDs"}));
        Check(device.Write(upload, 0, entries));
        Check(device.Write(upload, entries.size(), std::as_bytes(std::span(triangle))));

        RG::Graph graph;
        Check(graph.Import(upload, Access::CopySource));
        Check(graph.Import(output, Access::CopyDest));
        const auto indices = Check(graph.CreateBuffer({sizeof(triangle), Memory::Device, "Triangle"}));
        const auto materials = Check(graph.CreateBuffer({entries.size(), Memory::Device, "Material pages"}));
        const auto target = Check(graph.CreateTexture({8, 1, Format::RGBA8, "LOD samples"}));
        graph.Add({"Upload IDs", Queue::Graphics, {{upload, Access::CopySource}, {indices, Access::CopyDest},
                                                   {materials, Access::CopyDest}},
                   [=](CommandRecorder& cmd, const RG::Resources& resources) {
                       Check(cmd.CopyBuffer(upload, 0, resources[materials], 0, entries.size()));
                       return cmd.CopyBuffer(upload, entries.size(), resources[indices], 0, sizeof(triangle));
                   }});
        RG::Pass draw{"Sample", Queue::Graphics, {{indices, Access::IndexRead}, {materials, Access::VertexRead},
                                                  {target, Access::ColorAttachment}},
                      [=, &snapshot](CommandRecorder& cmd, const RG::Resources& resources) {
                          Check(cmd.BeginRendering(resources[target]));
                          const std::array bindings{Binding{resources[materials]}, snapshot.Textures(),
                                                    Binding{{}, Filter::Nearest}};
                          Check(cmd.Bind(pipeline, bindings));
                          Check(cmd.SetIndexBuffer(resources[indices]));
                          Check(cmd.DrawIndexed({3, 1, 0, 0, 0}));
                          return cmd.EndRendering();
                      }};
        for (std::size_t i = 0; i < snapshot.Views().size(); ++i)
            for (auto level : snapshot.Views()[i])
            {
                Check(graph.Import(level, Access::FragmentRead, snapshot.Ready(i)));
                draw.uses.push_back({level, Access::FragmentRead});
            }
        graph.Add(std::move(draw));
        graph.Add({"Copy", Queue::Graphics, {{target, Access::CopySource}, {output, Access::CopyDest}},
                   [=](CommandRecorder& cmd, const RG::Resources& resources) {
                       return cmd.CopyTexture(resources[target], output, 256, false);
                   }});
        graph.Add({"Host", Queue::Graphics, {{output, Access::HostRead}},
                   [](CommandRecorder&, const RG::Resources&) -> Result<void> { return {}; }, true});
        const auto points = Check(Check(graph.Compile()).Execute(device));
        Check(device.Destroy(upload));
        return points.back();
    }
}

void TestStreaming(NGIN::Graphics::Device& device)
{
    namespace SC = NGIN::ShaderCompiler;
    const auto api = device.Info().api;
    const auto format = SC::FormatFor(api);
    const std::array layout{BindingLayout{0, BindingType::ReadBuffer, sizeof(TextureEntry)},
                            BindingLayout{1, BindingType::SampledTexture, 0, 4}, BindingLayout{5, BindingType::Sampler}};
    const PipelineDesc desc{.vertex = SC::FindShader("Streaming.vs", format),
                            .fragment = SC::FindShader("Streaming.ps", format),
                            .bindings = layout, .label = "Streaming"};
    Check(SC::ValidatePipeline(desc, api));
    const auto pipeline = Check(device.CreatePipeline(desc));
    TextureTable table(device, {16384, 1024, 32768});
    const auto fallback = Check(table.Reserve());
    const auto accent = Check(table.Reserve());
    for (unsigned i = 2; i < 16383; ++i) Check(table.Reserve());
    const auto detail = Check(table.Reserve());
    constexpr std::array blue{0xffff0000u}, red{0xff0000ffu};
    std::array<std::uint32_t, 4> green;
    std::array<std::uint32_t, 16> white;
    green.fill(0xff00ff00u);
    white.fill(0xffffffffu);
    const std::array<std::span<const std::byte>, 1> placeholder{std::as_bytes(std::span(blue))};
    const std::array<std::span<const std::byte>, 3> chain{
        std::as_bytes(std::span(white)), std::as_bytes(std::span(green)), std::as_bytes(std::span(red))};
    Check(table.Publish(fallback, {1, 1, Format::RGBA8}, 0, placeholder));

    std::array<QueuePoint, 3> submitted;
    std::array<Buffer, 3> outputs;
    std::array<std::array<std::uint32_t, 8>, 3> expected;
    for (unsigned frame = 0; frame < 3; ++frame)
    {
        const auto first = 2 - frame;
        Check(table.Publish(detail, {4, 4, Format::RGBA8}, first, std::span(chain).subspan(first)));
        if (frame) Check(table.Publish(accent, {4, 4, Format::RGBA8}, 1, std::span(chain).subspan(1)));
        std::array visible{fallback, detail, detail, accent};
        std::ranges::rotate(visible, visible.begin() + frame);
        const auto snapshot = Check(table.Snapshot(visible, 4, fallback));
        for (unsigned x = 0; x < 8; ++x)
        {
            const auto id = visible[x % 4];
            const auto mip = (id == detail ? first : 1) + x / 4;
            expected[frame][x] = id == fallback || (id == accent && !frame) ? blue[0] :
                                 mip == 0 ? white[0] : mip == 1 ? green[0] : red[0];
        }
        outputs[frame] = Check(device.CreateBuffer({256, Memory::Readback, "Streaming readback"}));
        submitted[frame] = Draw(device, pipeline, snapshot, outputs[frame]);
    }
    // Discard every snapshot, version and pipeline before waiting for a single draw.
    if (table.Trim(0) != 3) throw std::runtime_error("Missing published version");
    Check(device.Destroy(pipeline));
    for (unsigned frame = 0; frame < 3; ++frame)
    {
        Check(device.Wait(submitted[frame]));
        std::array<std::uint32_t, 8> pixels;
        Check(device.Read(outputs[frame], 0, std::as_writable_bytes(std::span(pixels))));
        Check(device.Destroy(outputs[frame]));
        if (pixels != expected[frame])
            throw std::runtime_error("Streamed texture mismatch in frame " + std::to_string(frame));
    }
    Check(device.Collect());
    if (table.Usage().imageBytes || table.Usage().stagingBytes)
        throw std::runtime_error("Completed versions still charged");
    std::cout << "16384 texture IDs, four descriptors, three frames of mip promotion and eviction verified\n";
}
