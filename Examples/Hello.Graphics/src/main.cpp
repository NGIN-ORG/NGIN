#include <NGIN/RenderGraph/RenderGraph.hpp>
#include <NGIN/ShaderCompiler/Graphics.hpp>
#ifdef NGIN_GRAPHICS_OPENGL
#include <NGIN/Graphics/Backend/OpenGL.hpp>
#endif
#ifdef NGIN_EXAMPLE_VULKAN
#include <NGIN/Graphics/Backend/Vulkan.hpp>
#endif
#ifdef NGIN_EXAMPLE_D3D12
#include <NGIN/Graphics/Backend/D3D12.hpp>
#endif

#include <algorithm>
#include <array>
#include <cmath>
#include <future>
#include <iostream>
#include <stdexcept>

void TestMaterials(NGIN::Graphics::Device&);
void TestMeshlets(NGIN::Graphics::Device&);
void TestDepth(NGIN::Graphics::Device&);
void TestStreaming(NGIN::Graphics::Device&);
void TestLighting(NGIN::Graphics::Device&, bool timings);
void TestTransients(NGIN::Graphics::Device&);
#ifdef NGIN_EXAMPLE_WINDOW
void TestPresentation(NGIN::Graphics::Device&);
#endif

namespace
{
    using namespace NGIN::Graphics;
    using NGIN::RenderGraph::Graph;
    using NGIN::RenderGraph::Resources;

    template<class T>
    auto Require(Result<T> result) -> T
    {
        if (!result)
            throw std::runtime_error(result.error().message + " (" + std::to_string(result.error().nativeCode) + ")");
        return std::move(result).value();
    }

    auto Open(Api api, const DeviceDesc& desc) -> std::unique_ptr<Device>
    {
#ifdef NGIN_GRAPHICS_OPENGL
        if (api == Api::OpenGL) return Require(OpenGL::CreateDevice(desc));
#endif
#ifdef NGIN_EXAMPLE_D3D12
        if (api == Api::D3D12) return Require(D3D12::CreateDevice(desc));
#endif
#ifdef NGIN_EXAMPLE_VULKAN
        if (api == Api::Vulkan) return Require(Vulkan::CreateDevice(desc));
#endif
        throw std::runtime_error("Requested backend was not built");
    }

    struct Box { float x, y, rx, ry; };
    constexpr std::uint32_t Width = 1024, Height = 512, Pitch = Width * 4;
    constexpr std::array<std::uint32_t, 6> Indices{0, 1, 2, 2, 1, 3};
    constexpr std::size_t CounterBytes = sizeof(DrawIndexedArguments) + 4;

    void Run(Device& device, std::uint32_t candidates, std::uint32_t step, bool timings, bool clipped = false)
    {
        // Each live candidate occupies a distinct 4x4 pixel cell. Disabled
        // candidates are translated beyond the right edge of the clip volume.
        std::vector<Box> boxes(candidates);
        std::vector<std::uint32_t> expected;
        for (std::uint32_t i = 0; i < candidates; ++i)
        {
            const auto cell = i / step;
            const auto x = (cell % (Width / 4)) * 4 + 2;
            const auto y = (cell / (Width / 4)) * 4 + 2;
            boxes[i] = {!clipped && i % step == 0 ? 2.f * x / Width - 1 : 2.f,
                        1 - 2.f * y / Height, 3.5f / Width, 3.5f / Height};
            if (std::abs(boxes[i].x) <= 1 + boxes[i].rx && std::abs(boxes[i].y) <= 1 + boxes[i].ry)
                expected.push_back(i);
        }

        const auto boxBytes = boxes.size() * sizeof(Box);
        const auto idBytes = boxes.size() * sizeof(std::uint32_t);
        const auto buffer = [&](std::size_t bytes, Memory memory, std::string name) {
            return Require(device.CreateBuffer({bytes, memory, std::move(name)}));
        };
        auto upload = buffer(boxBytes + sizeof(Indices) + CounterBytes, Memory::Upload, "Frame upload");
        auto instances = buffer(boxBytes, Memory::Device, "Candidate boxes");
        auto indices = buffer(sizeof(Indices), Memory::Device, "Quad indices");
        auto visible = buffer(idBytes, Memory::Device, "Compacted IDs");
        auto args = buffer(sizeof(DrawIndexedArguments), Memory::Device, "Indirect arguments");
        auto count = buffer(4, Memory::Device, "Draw count");
        auto output = Require(device.CreateTexture({Width, Height, Format::RGBA8, "Scene"}));
        auto pixels = buffer(Pitch * Height, Memory::Readback, "Color readback");
        auto stats = buffer(CounterBytes + idBytes, Memory::Readback, "Cull readback");

        Require(device.Write(upload, 0, std::as_bytes(std::span(boxes))));
        Require(device.Write(upload, boxBytes, std::as_bytes(std::span(Indices))));
        std::array<std::byte, CounterBytes> zeros{};
        Require(device.Write(upload, boxBytes + sizeof(Indices), zeros));

        namespace SC = NGIN::ShaderCompiler;
        const auto format = SC::FormatFor(device.Info().api);
        const std::array cullLayout{BindingLayout{0, BindingType::ReadBuffer, sizeof(Box)},
                                    BindingLayout{1, BindingType::WriteBuffer, 4},
                                    BindingLayout{2, BindingType::WriteBuffer, 4},
                                    BindingLayout{3, BindingType::WriteBuffer, 4}};
        const std::array drawLayout{cullLayout[0], BindingLayout{1, BindingType::ReadBuffer, 4}};
        const std::array resolveLayout{BindingLayout{0, BindingType::SampledTexture},
                                       BindingLayout{1, BindingType::SampledTexture}};
        const PipelineDesc cullDesc{.compute = SC::FindShader("Cull.cs", format),
                                    .bindings = cullLayout, .label = "Cull"};
        const PipelineDesc drawDesc{.vertex = SC::FindShader("Scene.vs", format),
                                    .fragment = SC::FindShader("Scene.ps", format),
                                    .bindings = drawLayout, .colorFormat = Format::RGBA16Float,
                                    .label = "Scene", .depth = DepthMode::GreaterEqual};
        const PipelineDesc resolveDesc{.vertex = SC::FindShader("Fullscreen.vs", format),
                                       .fragment = SC::FindShader("Resolve.ps", format),
                                       .bindings = resolveLayout, .label = "Resolve"};
        Require(SC::ValidatePipeline(cullDesc, device.Info().api));
        Require(SC::ValidatePipeline(drawDesc, device.Info().api));
        Require(SC::ValidatePipeline(resolveDesc, device.Info().api));
        auto cull = Require(device.CreatePipeline(cullDesc));
        auto draw = Require(device.CreatePipeline(drawDesc));
        auto resolve = Require(device.CreatePipeline(resolveDesc));

        Graph graph;
        const auto hdr = Require(graph.CreateTexture({Width, Height, Format::RGBA16Float, "Scene HDR"}));
        const auto depth = Require(graph.CreateTexture({Width, Height, Format::D32Float, "Reversed depth"}));
        for (auto handle : {instances, indices, visible, args, count})
            Require(graph.Import(handle, Access::Undefined));
        Require(graph.Import(output, Access::Undefined));
        Require(graph.Import(upload, Access::CopySource));
        Require(graph.Import(pixels, Access::CopyDest));
        Require(graph.Import(stats, Access::CopyDest));
        graph.Add({"Upload", Queue::Transfer,
                   {{upload, Access::CopySource}, {instances, Access::CopyDest}, {indices, Access::CopyDest},
                    {args, Access::CopyDest}, {count, Access::CopyDest}},
                   [=](CommandRecorder& cmd, const Resources&) -> Result<void> {
                       Require(cmd.CopyBuffer(upload, 0, instances, 0, boxBytes));
                       Require(cmd.CopyBuffer(upload, boxBytes, indices, 0, sizeof(Indices)));
                       const auto start = boxBytes + sizeof(Indices);
                       Require(cmd.CopyBuffer(upload, start, args, 0, sizeof(DrawIndexedArguments)));
                       return cmd.CopyBuffer(upload, start + sizeof(DrawIndexedArguments), count, 0, 4);
                   }});
        graph.Add({"Cull", Queue::Compute,
                   {{instances, Access::ComputeRead}, {visible, Access::ComputeWrite},
                    {args, Access::ComputeWrite, true}, {count, Access::ComputeWrite, true}},
                   [=](CommandRecorder& cmd, const Resources&) -> Result<void> {
                       const std::array bindings{Binding{instances}, Binding{visible}, Binding{args}, Binding{count}};
                       Require(cmd.Bind(cull, bindings));
                       return cmd.Dispatch(candidates / 64);
                   }});
        graph.Add({"Opaque", Queue::Graphics,
                   {{visible, Access::VertexRead}, {instances, Access::VertexRead}, {indices, Access::IndexRead},
                    {count, Access::IndirectRead}, {args, Access::IndirectRead},
                    {hdr, Access::ColorAttachment}, {depth, Access::DepthWrite}},
                   [=](CommandRecorder& cmd, const Resources& resources) -> Result<void> {
                       const std::array bindings{Binding{instances}, Binding{visible}};
                       Require(cmd.BeginRendering(resources[hdr], {.clearDepth = 0.f}, resources[depth]));
                       Require(cmd.Bind(draw, bindings));
                       Require(cmd.SetIndexBuffer(indices));
                       Require(cmd.DrawIndexedIndirectCount(args, count, 1));
                       return cmd.EndRendering();
                   }});
        graph.Add({"Resolve", Queue::Graphics,
                   {{hdr, Access::FragmentRead}, {depth, Access::FragmentRead},
                    {indices, Access::IndexRead}, {output, Access::ColorAttachment}},
                   [=](CommandRecorder& cmd, const Resources& resources) -> Result<void> {
                       const std::array bindings{Binding{resources[hdr]}, Binding{resources[depth]}};
                       Require(cmd.BeginRendering(output));
                       Require(cmd.Bind(resolve, bindings));
                       Require(cmd.SetIndexBuffer(indices));
                       Require(cmd.DrawIndexed({3, 1, 0, 0, 0}));
                       return cmd.EndRendering();
                   }});
        graph.Add({"Readback", Queue::Transfer,
                   {{output, Access::CopySource}, {pixels, Access::CopyDest}, {stats, Access::CopyDest},
                    {visible, Access::CopySource}, {args, Access::CopySource}, {count, Access::CopySource}},
                   [=](CommandRecorder& cmd, const Resources&) -> Result<void> {
                       Require(cmd.CopyTexture(output, pixels, Pitch, false));
                       Require(cmd.CopyBuffer(args, 0, stats, 0, sizeof(DrawIndexedArguments)));
                       Require(cmd.CopyBuffer(count, 0, stats, sizeof(DrawIndexedArguments), 4));
                       return cmd.CopyBuffer(visible, 0, stats, CounterBytes, idBytes);
                   }});
        graph.Add({"Make host visible", Queue::Transfer, {{pixels, Access::HostRead}, {stats, Access::HostRead}},
                   [](CommandRecorder&, const Resources&) -> Result<void> { return {}; }, true});

        auto plan = Require(graph.Compile());
        auto resources = Require(plan.Allocate(device));
        std::vector<std::future<Result<CommandList>>> jobs;
        for (std::size_t i = 0; i < plan.Passes().size(); ++i)
            jobs.push_back(std::async(std::launch::async, [&, i] { return plan.Record(device, i, *resources); }));
        std::vector<CommandList> lists;
        for (auto& job : jobs) lists.push_back(Require(job.get()));
        // The recorded lists pin these resources even before submission.
        for (auto handle : {instances, indices, visible, args, count, upload}) Require(device.Destroy(handle));
        Require(device.Destroy(output));
        Require(device.Destroy(cull));
        Require(device.Destroy(draw));
        Require(device.Destroy(resolve));
        resources.reset();
        auto points = Require(plan.Submit(device, lists));
        Require(device.Wait(points.back()));
        auto samples = Require(device.DrainGpuTimings());
        if (samples.size() != (timings ? points.size() : 0))
            throw std::runtime_error("Unexpected GPU sample count");
        if (timings)
        {
            const auto report = Require(plan.Inspect(points, samples));
            bool advanced = false;
            for (const auto& duration : report.passNanoseconds)
            {
                if (!duration || !std::isfinite(*duration) || *duration < 0)
                    throw std::runtime_error("Missing or invalid pass timing");
                advanced |= *duration > 0;
            }
            if (!advanced) throw std::runtime_error("GPU timestamp counter did not advance");
            std::cout << report.text;
        }

        std::vector<std::uint32_t> result(CounterBytes / 4 + candidates);
        Require(device.Read(stats, 0, std::as_writable_bytes(std::span(result))));
        if (result[0] != 6 || result[1] != expected.size() || result[2] || result[3] || result[4] ||
            result[5] != (expected.empty() ? 0u : 1u))
            throw std::runtime_error("GPU indirect arguments disagree with CPU reference");
        auto ids = std::span(result).subspan(CounterBytes / 4, expected.size());
        std::ranges::sort(ids);
        if (!std::ranges::equal(ids, expected)) throw std::runtime_error("GPU visibility set mismatch");
        std::vector<std::uint32_t> image(Width * Height);
        Require(device.Read(pixels, 0, std::as_writable_bytes(std::span(image))));
        for (std::size_t i = 0; i < Width * Height / 16; ++i)
        {
            const auto x = (i % (Width / 4)) * 4 + 2;
            const auto y = (i / (Width / 4)) * 4 + 2;
            if (image[y * Width + x] != (i < expected.size() ? 0xff00ff00u : 0xff000000u))
                throw std::runtime_error("Unexpected scene pixel at cell " + std::to_string(i));
        }
        Require(device.Destroy(stats));
        Require(device.Destroy(pixels));
        std::cout << candidates << " candidates, " << expected.size() << " visible, "
                  << plan.Passes().size() << " passes, GPU IDs and pixels verified\n";
    }
}

int main(int argc, char** argv)
{
    try
    {
        DeviceDesc desc;
        bool materials = false;
        bool meshlets = false;
        bool depth = false;
        bool streaming = false;
        bool lighting = false;
        bool timings = false;
        bool transients = false;
#ifdef NGIN_EXAMPLE_D3D12
        Api api = Api::D3D12;
#elif defined(NGIN_GRAPHICS_OPENGL) && !defined(NGIN_EXAMPLE_VULKAN)
        Api api = Api::OpenGL;
#else
        Api api = Api::Vulkan;
#endif
        for (int i = 1; i < argc; ++i)
        {
            const std::string_view arg(argv[i]);
            if (arg == "--validation") desc.validation = true;
            else if (arg == "--transients") transients = true;
            else if (arg == "--materials") materials = true;
            else if (arg == "--meshlets") meshlets = true;
            else if (arg == "--depth") depth = true;
            else if (arg == "--streaming") streaming = true;
            else if (arg == "--lighting") lighting = true;
            else if (arg == "--timings") timings = true;
            else if (arg == "--allow-software") desc.allowSoftware = true;
#ifdef NGIN_EXAMPLE_WINDOW
            else if (arg == "--present") desc.presentation = true;
#endif
            else if (arg == "--opengl") api = Api::OpenGL;
            else if (arg == "--vulkan") api = Api::Vulkan;
            else if (arg == "--d3d12") api = Api::D3D12;
            else throw std::runtime_error("Unknown flag " + std::string(arg));
        }
        if (api == Api::OpenGL && desc.presentation)
            throw std::runtime_error("The Settings panel test requires Vulkan or D3D12");
        if (timings && (materials || transients || desc.presentation || meshlets || depth || streaming))
            throw std::runtime_error("--timings measures the visibility or lighting graphs only");
        auto device = Open(api, desc);
        const auto& info = device->Info();
        if (!info.maxTextureWidth || !info.maxTextureHeight ||
            (info.graphicsTimestampValidBits != 0) != (info.graphicsTimestampPeriodNs > 0) ||
            info.graphicsTimestampValidBits > 64)
            throw std::runtime_error("Invalid device limits or timestamp properties");
        std::cout << (api == Api::Vulkan ? "Vulkan " : api == Api::OpenGL ? "OpenGL " : "D3D12 ") << device->Info().adapter
                  << (device->Info().software ? " (software)" : "") << '\n';
        const auto feature = [](std::optional<bool> value) {
            return !value ? "unknown" : *value ? "yes" : "no";
        };
        std::cout << "Driver " << info.driver << ", queues " << info.queues[0] << "/" << info.queues[1]
                  << "/" << info.queues[2] << ", max draws " << info.maxDrawCount
                  << ", sampled textures " << info.maxSampledTextures << ", extent " << info.maxTextureWidth
                  << "x" << info.maxTextureHeight << ", graphics timestamp " << info.graphicsTimestampPeriodNs
                  << " ns (" << info.graphicsTimestampValidBits << " bits), native mesh " << feature(info.nativeMeshShader)
                  << ", task " << feature(info.nativeTaskShader) << ", ray query " << feature(info.nativeRayQuery) << '\n';
        if (const auto memory = device->Budget(); memory.available)
            std::cout << "Local usage / budget (bytes) " << memory.usage << " / " << memory.budget << '\n';
        if (lighting)
        {
            TestLighting(*device, timings);
            return 0;
        }
        if (streaming)
        {
            TestStreaming(*device);
            return 0;
        }
        if (depth)
        {
            TestDepth(*device);
            return 0;
        }
        if (meshlets)
        {
            TestMeshlets(*device);
            return 0;
        }
        if (transients)
        {
            TestTransients(*device);
            return 0;
        }
        if (materials)
        {
            TestMaterials(*device);
            return 0;
        }
        if (!info.gpuTimestamps)
        {
            const auto result = device->SetGpuTiming(true);
            if (result || result.error().code != ErrorCode::Unsupported)
                throw std::runtime_error("Unsupported GPU timing was not reported");
        }
        Require(device->SetGpuTiming(timings));
        Run(*device, 64, 1, timings, true);
        Run(*device, 64, 1, timings);
        Run(*device, 100032, 4, timings);
#ifdef NGIN_EXAMPLE_WINDOW
        if (desc.presentation) TestPresentation(*device);
#endif
    }
    catch (const std::exception& e)
    {
        std::cerr << "Hello.Graphics: " << e.what() << '\n';
        return 1;
    }
}
