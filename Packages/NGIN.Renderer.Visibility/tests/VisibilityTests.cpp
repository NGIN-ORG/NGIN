#include <NGIN/Graphics/Backend/Vulkan.hpp>
#ifdef _WIN32
#include <NGIN/Graphics/Backend/D3D12.hpp>
#endif
#include <NGIN/Renderer/Visibility.hpp>
#include <NGIN/ShaderCompiler/Graphics.hpp>
#include <array>
#include <iostream>
#include <stdexcept>

namespace
{
    namespace RG = NGIN::RenderGraph;
    namespace SC = NGIN::ShaderCompiler;
    using namespace NGIN::Graphics;
    using NGIN::Renderer::DepthPyramid;

    template<class T>
    auto Require(Result<T> r) -> T
    {
        if (!r) throw std::runtime_error(r.error().message);
        return std::move(r).value();
    }

    void Test(Device& device, std::uint32_t width, std::uint32_t height)
    {
        const auto n = width * height;
        const auto size = (n + 6) * sizeof(std::uint32_t);
        const auto chain = Require(DepthPyramid::Create(device, width, height));
        if (chain->Bytes() > 8 * n + 64) throw std::runtime_error("Depth allocation exceeded budget");
        constexpr std::array triangle{0u, 1u, 2u};
        const auto upload = Require(device.CreateBuffer({sizeof(triangle), Memory::Upload, "Triangle"}));
        Require(device.Write(upload, 0, std::as_bytes(std::span(triangle))));
        const auto indices = Require(device.CreateBuffer({sizeof(triangle), Memory::Device, "Indices"}));
        const auto flags = Require(device.CreateBuffer({size, Memory::Device, "Visibility"}));
        const auto read = Require(device.CreateBuffer({size, Memory::Readback, "Results"}));
        const auto api = device.Info().api;
        const auto format = SC::FormatFor(api);
        const PipelineDesc drawDesc{.vertex = SC::FindShader("Wall.vs", format),
                                    .fragment = SC::FindShader("Wall.ps", format),
                                    .label = "Wall", .depth = DepthMode::GreaterEqual};
        const std::array layout{BindingLayout{0, BindingType::ReadBuffer, 4},
                                BindingLayout{1, BindingType::ReadBuffer, 4},
                                BindingLayout{2, BindingType::WriteBuffer, 4}};
        const PipelineDesc testDesc{.compute = SC::FindShader("Test.cs", format), .bindings = layout, .label = "Cull"};
        Require(SC::ValidatePipeline(drawDesc, api));
        Require(SC::ValidatePipeline(testDesc, api));
        const auto wall = Require(device.CreatePipeline(drawDesc));
        const auto test = Require(device.CreatePipeline(testDesc));
        // Reuse the same buffers after cuts from solid wall to clear, odd last
        // column, one-pixel crack in the middle and solid wall again.
        std::optional<QueuePoint> transferDone;
        for (int frame = 0; frame < 5; ++frame)
        {
            RG::Graph graph;
            const auto hole = frame == 2 ? width - 1 : width / 2;
            const auto solid = frame == 0 || frame == 4;
            Require(graph.Import(upload, Access::CopySource));
            Require(graph.Import(indices, frame ? Access::IndexRead : Access::Undefined));
            Require(graph.Import(flags, frame ? Access::CopySource : Access::Undefined, transferDone));
            Require(graph.Import(read, frame ? Access::HostRead : Access::CopyDest));
            const auto color = Require(graph.CreateTexture({width, height, Format::RGBA8, "Color"}));
            const auto depth = Require(graph.CreateTexture({width, height, Format::D32Float, "Depth"}));
            if (chain->AddPasses(graph, color)) throw std::runtime_error("Accepted a color target");
            if (!frame)
                graph.Add({"Upload", Queue::Transfer, {{upload, Access::CopySource}, {indices, Access::CopyDest}},
                           [=](CommandRecorder& cmd, const RG::Resources&) {
                               return cmd.CopyBuffer(upload, 0, indices, 0, sizeof(triangle));
                           }});
            graph.Add({"Wall", Queue::Graphics, {{indices, Access::IndexRead}, {color, Access::ColorAttachment},
                                                  {depth, Access::DepthWrite}},
                       [=](CommandRecorder& cmd, const RG::Resources& resources) {
                           Require(cmd.BeginRendering(resources[color], {.clearDepth = 0.f}, resources[depth]));
                           Require(cmd.Bind(wall, {}));
                           Require(cmd.SetIndexBuffer(indices));
                           const auto draw = [&](std::uint32_t x, std::uint32_t w) {
                               if (!w) return;
                               Require(cmd.Scissor({x, 0, w, height}));
                               Require(cmd.DrawIndexed({3, 1, 0, 0, 0}));
                           };
                           if (solid) draw(0, width);
                           else if (frame != 1)
                           {
                               draw(0, hole);
                               draw(hole + 1, width - hole - 1);
                           }
                           return cmd.EndRendering();
                       }});
            Require(chain->AddPasses(graph, depth, frame ? Access::ComputeRead : Access::Undefined));
            graph.Add({"Test", Queue::Compute, {{chain->even, Access::ComputeRead}, {chain->odd, Access::ComputeRead},
                                               {flags, Access::ComputeWrite}},
                       [&](CommandRecorder& cmd, const RG::Resources&) {
                           const std::array bindings{Binding{chain->even}, Binding{chain->odd}, Binding{flags}};
                           Require(cmd.Bind(test, bindings));
                           return cmd.Dispatch((width + 7) / 8, (height + 7) / 8);
                       }});
            graph.Add({"Copy", Queue::Transfer, {{flags, Access::CopySource}, {read, Access::CopyDest}},
                       [=](CommandRecorder& cmd, const RG::Resources&) {
                           return cmd.CopyBuffer(flags, 0, read, 0, size);
                       }});
            graph.Add({"Host", Queue::Transfer, {{read, Access::HostRead}},
                       [](CommandRecorder&, const RG::Resources&) -> Result<void> { return {}; }, true});
            const auto points = Require(Require(graph.Compile()).Execute(device));
            transferDone = points.back();
            Require(device.Wait(points.back()));
            Require(device.Collect());
            std::vector<std::uint32_t> results(n + 6);
            Require(device.Read(read, 0, std::as_writable_bytes(std::span(results))));
            for (std::uint32_t i = 0; i < n; ++i)
            {
                if ((solid && results[i]) || (!solid && (frame == 1 || i % width == hole) && !results[i]))
                    throw std::runtime_error("Incorrect pixel visibility " + std::to_string(i));
            }
            if (results[n] != !solid || !results[n + 1] || !results[n + 2] || !results[n + 3] ||
                !results[n + 4] || (solid && results[n + 5]))
                throw std::runtime_error("Hole, depth bias or projection guard failed");
        }
        for (const auto b : {indices, upload, read, flags}) Require(device.Destroy(b));
        Require(device.Destroy(wall));
        Require(device.Destroy(test));
        std::cout << width << "x" << height << " passed, " << chain->Bytes() << " bytes per slot\n";
    }
}

int main(int argc, char** argv) try
{
    const DeviceDesc desc{.validation = true, .allowSoftware = true};
    std::unique_ptr<Device> device;
#ifdef _WIN32
    if (argc > 1 && std::string_view(argv[1]) == "d3d12") device = Require(D3D12::CreateDevice(desc));
#endif
    if (!device) device = Require(Vulkan::CreateDevice(desc));
    if (DepthPyramid::Create(*device, 0, 1)) throw std::runtime_error("Zero size should fail");
    Test(*device, 1, 1);
    Test(*device, 1, 33);
    Test(*device, 37, 19);
    Test(*device, 131, 57);
    Test(*device, 512, 288);
}
catch (const std::exception& e)
{
    std::cerr << e.what() << '\n';
    return 1;
}
