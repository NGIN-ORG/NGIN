#include <NGIN/ShaderCompiler/Graphics.hpp>
#ifdef NGIN_EXAMPLE_VULKAN
#include <NGIN/Graphics/Backend/Vulkan.hpp>
#endif
#ifdef NGIN_EXAMPLE_D3D12
#include <NGIN/Graphics/Backend/D3D12.hpp>
#endif

#include <iostream>
#include <limits>

namespace
{
    using namespace NGIN::Graphics;
    namespace SC = NGIN::ShaderCompiler;

    template<class T>
    auto Require(Result<T> result) -> T
    {
        if (!result) throw std::runtime_error(result.error().message);
        return std::move(result).value();
    }

    auto Open(std::string_view api, const DeviceDesc& desc) -> std::unique_ptr<Device>
    {
#ifdef NGIN_EXAMPLE_VULKAN
        if (api == "Vulkan") return Require(Vulkan::CreateDevice(desc));
#endif
#ifdef NGIN_EXAMPLE_D3D12
        if (api == "D3D12") return Require(D3D12::CreateDevice(desc));
#endif
        throw std::runtime_error("Unknown ray provider");
    }
}

int main(int argc, char** argv)
try
{
    if (argc < 2) throw std::runtime_error("Missing provider");
    DeviceDesc desc;
    for (int i = 2; i < argc; ++i)
    {
        const std::string_view arg(argv[i]);
        if (arg == "--validation") desc.validation = true;
        else if (arg == "--allow-software") desc.allowSoftware = true;
        else throw std::runtime_error("Unknown ray flag");
    }
    auto device = Open(argv[1], desc);
    auto& gpu = *device;
    // Both rays hit the far triangle. The nearer triangle covers only x=1.
    using Point = std::array<float, 3>;
    std::array<Point, 6> vertices{Point{-1, -1, 3}, Point{2, -1, 3}, Point{.5f, 1, 3},
                                  Point{.5f, -1, 2}, Point{1, 1, 2}, Point{1.5f, -1, 2}};
    if (gpu.CreateAccelerationStructure({}) || gpu.CreateAccelerationStructure(std::span(vertices).first(4)))
        throw std::runtime_error("Accepted incomplete triangles");
    const auto api = gpu.Info().api;
    std::array layout{BindingLayout{0, BindingType::AccelerationStructure}, BindingLayout{1, BindingType::WriteBuffer, 8}};
    PipelineDesc compute{.compute = SC::FindShader("Triangles.ray.cs", SC::FormatFor(api)), .bindings = layout};
    Require(SC::ValidatePipeline(compute, api));
    layout[0].type = BindingType::SampledTexture;
    if (SC::ValidatePipeline(compute, api)) throw std::runtime_error("Acceleration structure treated as a texture");
    layout[0].type = BindingType::AccelerationStructure;
    if (!gpu.Info().rayQueries)
    {
        if (gpu.CreateAccelerationStructure(vertices) || gpu.CreatePipeline(compute))
            throw std::runtime_error("Unsupported ray query allowed");
        return 77;
    }
    auto invalid = vertices;
    invalid[1][2] = std::numeric_limits<float>::quiet_NaN();
    if (gpu.CreateAccelerationStructure(invalid)) throw std::runtime_error("Accepted non-finite vertex");
    auto pipeline = Require(gpu.CreatePipeline(compute));
    PipelineDesc clear{.compute = SC::FindShader("ClearHits.cs", SC::FormatFor(api)), .bindings = std::span(layout).last(1)};
    Require(SC::ValidatePipeline(clear, api));
    auto prepare = Require(gpu.CreatePipeline(clear));
    using Hits = std::array<std::uint32_t, 6>;
    std::array<Hits, 3> hits{};
    auto data = Require(gpu.CreateBuffer({sizeof(Hits), Memory::Device, "Ray hits"}));
    auto output = Require(gpu.CreateBuffer({sizeof(hits), Memory::Readback, "Ray readback"}));
    QueuePoint ready{};
    auto fixed = Require(gpu.CreateAccelerationStructure(vertices));
    if (gpu.RefitAccelerationStructure(fixed, vertices)) throw std::runtime_error("Accepted refit without opt-in");
    Require(gpu.Destroy(fixed));
    auto scene = Require(gpu.CreateAccelerationStructure(vertices, nullptr, true));
    if (gpu.RefitAccelerationStructure(scene, std::span(vertices).first(3)) || gpu.RefitAccelerationStructure(scene, invalid))
        throw std::runtime_error("Accepted changed topology or non-finite vertex");
    auto shifted = vertices;
    for (auto& vertex : std::span(shifted).last(3)) vertex[0] += 1;
    auto moved = Require(gpu.RefitAccelerationStructure(scene, shifted));
    auto restored = Require(gpu.RefitAccelerationStructure(moved, vertices, &ready));
    {
        auto invalidBinding = Require(gpu.Record());
        if (invalidBinding.Bind(pipeline, std::array{Binding{data}, Binding{data}}))
            throw std::runtime_error("Accepted a buffer in an acceleration structure slot");
    }
    auto cmd = Require(gpu.Record(Queue::Compute));
    if (cmd.Barrier(scene, Access::ComputeRead, Access::ComputeRead))
        throw std::runtime_error("Accepted transition of immutable geometry");
    Require(cmd.Barrier(data, Access::Undefined, Access::ComputeWrite));
    // The first pass has no ray descriptors. Its pool cannot serve the query pass.
    Require(cmd.Bind(prepare, std::array{Binding{data}}));
    Require(cmd.Dispatch(1));
    std::uint64_t offset{};
    for (auto geometry : {scene, moved, restored})
    {
        Require(cmd.Barrier(data, offset ? Access::CopySource : Access::ComputeWrite, Access::ComputeWrite));
        Require(cmd.Bind(pipeline, std::array{Binding{geometry}, Binding{data}}));
        Require(cmd.Dispatch(1));
        Require(cmd.Barrier(data, Access::ComputeWrite, Access::CopySource));
        Require(cmd.CopyBuffer(data, 0, output, offset, sizeof(Hits)));
        offset += sizeof(Hits);
    }
    Require(cmd.Barrier(output, Access::CopyDest, Access::HostRead));
    auto list = Require(cmd.Close());
    if (gpu.Info().queues[0] != gpu.Info().queues[1] && gpu.Submit(std::move(list)))
        throw std::runtime_error("Missing build dependency accepted");
    const auto done = Require(gpu.Submit(std::move(list), std::array{WaitPoint{ready, Access::ComputeRead}}));
    // Refit may overlap a read of its source on another queue.
    auto next = Require(gpu.RefitAccelerationStructure(restored, shifted, &ready));
    Require(gpu.Destroy(next));
    Require(gpu.Destroy(restored));
    Require(gpu.Destroy(moved));
    Require(gpu.Destroy(scene));
    if (gpu.RefitAccelerationStructure(scene, vertices)) throw std::runtime_error("Accepted stale refit source");
    {
        auto stale = Require(gpu.Record());
        if (stale.Bind(pipeline, std::array{Binding{scene}, Binding{data}}))
            throw std::runtime_error("Accepted a stale acceleration structure");
    }
    Require(gpu.Destroy(pipeline));
    Require(gpu.Destroy(prepare));
    Require(gpu.Destroy(data));
    Require(gpu.Wait(done));
    Require(gpu.Wait(ready));
    Require(gpu.Read(output, 0, std::as_writable_bytes(std::span(hits))));
    Require(gpu.Destroy(output));
    const Hits original{1, 300, 2, 200, 0, 0};
    if (hits[0] != original || hits[1] != Hits{1, 300, 1, 300, 2, 200} || hits[2] != original)
        throw std::runtime_error("Incorrect nearest hit, distance or miss across refits");
    std::cout << argv[1] << " matched triangle IDs, distances and miss across refits on " << gpu.Info().adapter << '\n';
    return 0;
}
catch (const std::exception& e)
{
    std::cerr << e.what() << '\n';
    return 1;
}
