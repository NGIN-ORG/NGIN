#include <NGIN/Math/Geometry.hpp>
#include <NGIN/ShaderCompiler/Graphics.hpp>
#ifdef NGIN_EXAMPLE_VULKAN
#include <NGIN/Graphics/Backend/Vulkan.hpp>
#endif
#ifdef NGIN_EXAMPLE_D3D12
#include <NGIN/Graphics/Backend/D3D12.hpp>
#endif
#ifdef NGIN_EXAMPLE_OPENGL
#include <NGIN/Graphics/Backend/OpenGL.hpp>
#endif

#include <algorithm>
#include <array>
#include <cmath>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <type_traits>

namespace
{
    using namespace NGIN::Graphics;
    using namespace NGIN::Math;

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
#ifdef NGIN_EXAMPLE_OPENGL
        if (api == "OpenGL") return Require(OpenGL::CreateDevice(desc));
#endif
        throw std::runtime_error("Unknown camera test provider");
    }

    struct Sample
    {
        Matrix4F matrix;
        Vector4F position;
    };
    static_assert(sizeof(Sample) == 80 && offsetof(Sample, position) == 64);
    static_assert(sizeof(Vector4F) == 16 && std::is_trivially_copyable_v<Sample>);

    void Test(Device& device)
    {
        namespace SC = NGIN::ShaderCompiler;
        constexpr auto right = Handedness::Right;
        constexpr auto reversed = ClipDepthRange::OneToZero;
        const auto finite = Perspective(1.f, 1.5f, .25f, 64.f, right, reversed);
        const auto infinite = Perspective(1.f, 1.5f, .25f, std::numeric_limits<float>::infinity(), right, reversed);
        const auto ortho = Orthographic(-2.f, 6.f, -3.f, 5.f, .25f, 64.f, right, reversed);
        const Vector3D origin{1e12, 0, -1e12};
        const AffineMatrix3D world{Matrix3D{-2, .5, 0, 0, 3, 0, 0, 0, 1}, origin + Vector3D{.125, -1, -5}};
        const auto model = ToMatrix4(RelativeToOrigin<float>(world, origin));
        const Vector4F point{.75f, .5f, .25f, 1};
        const std::array samples{
            Sample{finite, Vector4F{0, 0, -.25f, 1}}, Sample{finite, Vector4F{0, 0, -64, 1}},
            Sample{infinite, Vector4F{0, 0, -1e7f, 1}}, Sample{finite * model, point},
            Sample{infinite * model, point}, Sample{ortho * model, point}};
        std::array<Vector4F, samples.size()> results{};
        const auto buffer = [&](std::size_t size, Memory memory, const char* name) {
            return Require(device.CreateBuffer({size, memory, name}));
        };
        const auto upload = buffer(sizeof(samples), Memory::Upload, "Camera upload");
        const auto input = buffer(sizeof(samples), Memory::Device, "Camera samples");
        const auto output = buffer(sizeof(results), Memory::Device, "Clip coordinates");
        const auto readback = buffer(sizeof(results), Memory::Readback, "Camera readback");
        Require(device.Write(upload, 0, std::as_bytes(std::span(samples))));
        const std::array bindings{BindingLayout{0, BindingType::ReadBuffer, sizeof(Sample)},
                                  BindingLayout{1, BindingType::WriteBuffer, sizeof(Vector4F)}};
        const PipelineDesc desc{.compute = SC::FindShader("Camera.cs", SC::FormatFor(device.Info().api)),
                                .bindings = bindings, .label = "Camera packing"};
        Require(SC::ValidatePipeline(desc, device.Info().api));
        const auto pipeline = Require(device.CreatePipeline(desc));
        auto cmd = Require(device.Record());
        Require(cmd.Barrier(input, Access::Undefined, Access::CopyDest));
        Require(cmd.CopyBuffer(upload, 0, input, 0, sizeof(samples)));
        Require(cmd.Barrier(input, Access::CopyDest, Access::ComputeRead));
        Require(cmd.Barrier(output, Access::Undefined, Access::ComputeWrite));
        Require(cmd.Bind(pipeline, std::array{Binding{input}, Binding{output}}));
        Require(cmd.Dispatch(static_cast<std::uint32_t>(samples.size())));
        Require(cmd.Barrier(output, Access::ComputeWrite, Access::CopySource));
        Require(cmd.CopyBuffer(output, 0, readback, 0, sizeof(results)));
        Require(cmd.Barrier(readback, Access::CopyDest, Access::HostRead));
        Require(device.Wait(Require(device.Submit(Require(cmd.Close())))));
        Require(device.Read(readback, 0, std::as_writable_bytes(std::span(results))));
        for (std::size_t i = 0; i < samples.size(); ++i)
        {
            const auto expected = samples[i].matrix * samples[i].position;
            for (std::size_t j = 0; j < 4; ++j)
            {
                const float tolerance = 2e-6f * std::max(1.f, std::abs(expected[j]));
                if (!std::isfinite(results[i][j]) || std::abs(results[i][j] - expected[j]) > tolerance)
                    throw std::runtime_error("Camera packing mismatch at sample " + std::to_string(i) +
                                             ", component " + std::to_string(j));
            }
        }
        Require(device.Destroy(pipeline));
        for (auto handle : {upload, input, output, readback}) Require(device.Destroy(handle));
    }
}

int main(int argc, char** argv)
try
{
    DeviceDesc desc;
    if (argc < 2) throw std::runtime_error("Missing provider");
    for (int i = 2; i < argc; ++i)
    {
        const std::string_view arg(argv[i]);
        if (arg == "--validation") desc.validation = true;
        else if (arg == "--allow-software") desc.allowSoftware = true;
        else throw std::runtime_error("Unknown camera test flag");
    }
    auto device = Open(argv[1], desc);
    Test(*device);
    std::cout << device->Info().adapter << ": CPU and shader clip coordinates agree\n";
    return 0;
}
catch (const std::exception& error)
{
    std::cerr << error.what() << '\n';
    return 1;
}
