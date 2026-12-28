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
#include <cstring>
#include <iostream>
#include <stdexcept>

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
#ifdef NGIN_EXAMPLE_OPENGL
        if (api == "OpenGL") return Require(OpenGL::CreateDevice(desc));
#endif
        throw std::runtime_error("Unknown texture provider");
    }

    void TestAttachments(Device& device)
    {
        const auto format = SC::FormatFor(device.Info().api);
        const std::array targets{ColorTarget{Format::RGBA8Srgb, true}};
        PipelineDesc draw{.vertex = SC::FindShader("Fullscreen.vs", format),
            .fragment = SC::FindShader("Pair.ps", format), .colorFormat = Format::RGBA8,
            .label = "Unblended color and blended light", .depth = DepthMode::GreaterEqual, .depthReadOnly = true};
        if (SC::ValidatePipeline(draw, device.Info().api))
            throw std::runtime_error("Shader validation accepted a missing target");
        draw.additionalColors = targets;
        Require(SC::ValidatePipeline(draw, device.Info().api));
        const auto pass = Require(device.CreatePipeline(draw));
        draw.depth = DepthMode::LessEqual;
        const auto fail = Require(device.CreatePipeline(draw));
        const auto color = Require(device.CreateTexture({8, 8, Format::RGBA8, "Color"}));
        const auto light = Require(device.CreateTexture({8, 8, Format::RGBA8Srgb, "Light"}));
        const auto depth = Require(device.CreateTexture({8, 8, Format::D32Float, "Depth"}));
        const auto output = Require(device.CreateBuffer({4096, Memory::Readback, "MRT values"}));
        constexpr std::array<std::uint32_t, 3> triangle{0, 1, 2};
        const auto upload = Require(device.CreateBuffer({sizeof(triangle), Memory::Upload, "Triangle"}));
        const auto index = Require(device.CreateBuffer({sizeof(triangle), Memory::Device, "Indices"}));
        Require(device.Write(upload, 0, std::as_bytes(std::span(triangle))));

        auto cmd = Require(device.Record());
        Require(cmd.Barrier(index, Access::Undefined, Access::CopyDest));
        Require(cmd.CopyBuffer(upload, 0, index, 0, sizeof(triangle)));
        Require(cmd.Barrier(index, Access::CopyDest, Access::IndexRead));
        Require(cmd.Barrier(depth, Access::Undefined, Access::DepthWrite));
        Require(cmd.Barrier(color, Access::Undefined, Access::ColorAttachment));
        Require(cmd.Barrier(light, Access::Undefined, Access::ColorAttachment));
        Require(cmd.BeginAttachments(std::array{ColorAttachment{color, {0, 0, 1, 1}},
                                               ColorAttachment{.target = light, .discard = true}},
                                     {depth, .25f}));
        Require(cmd.EndRendering());
        Require(cmd.Barrier(depth, Access::DepthWrite, Access::DepthRead));
        for (auto texture : {color, light})
            Require(cmd.Barrier(texture, Access::ColorAttachment, Access::ColorAttachment));
        Require(cmd.BeginAttachments(std::array{ColorAttachment{.target = color, .preserve = true},
                                               ColorAttachment{light, {0, 1, 0, 1}}},
                                     {.target = depth, .preserve = true, .readOnly = true}));
        Require(cmd.Scissor({0, 0, 4, 8}));
        Require(cmd.SetIndexBuffer(index));
        // At Z=0.5 only the first test passes against 0.25. An unintended write doubles the blend.
        for (auto pipeline : {pass, fail})
        {
            Require(cmd.Bind(pipeline, {}));
            Require(cmd.DrawIndexed({3, 1, 0, 0, 0}));
        }
        Require(cmd.EndRendering());
        Require(cmd.Barrier(color, Access::ColorAttachment, Access::CopySource));
        Require(cmd.Barrier(light, Access::ColorAttachment, Access::CopySource));
        Require(cmd.CopyTexture(color, output, 256, false));
        Require(cmd.CopyTexture(light, output, 256, false, {}, 2048));
        Require(cmd.Barrier(output, Access::CopyDest, Access::HostRead));
        Require(device.Wait(Require(device.Submit(Require(cmd.Close())))));
        std::array<std::uint8_t, 4096> values{};
        Require(device.Read(output, 0, std::as_writable_bytes(std::span(values))));
        for (int y = 0; y < 8; ++y)
            for (int x = 0; x < 8; ++x)
            {
                const auto p = y * 256 + x * 4;
                const auto q = p + 2048;
                if (values[p] != (x < 4 ? 255 : 0) || values[p + 1] || values[p + 2] != (x < 4 ? 0 : 255) ||
                    std::abs(values[p + 3] - (x < 4 ? 128 : 255)) > 1 ||
                    std::abs(values[q] - (x < 4 ? 137 : 0)) > 1 || std::abs(values[q + 1] - (x < 4 ? 207 : 255)) > 1 ||
                    values[q + 2] || values[q + 3] != 255)
                    throw std::runtime_error("Attachment mismatch at pixel " + std::to_string(y * 8 + x) +
                        " light " + std::to_string(values[q]) + " " + std::to_string(values[q + 1]));
            }
        Require(device.Destroy(pass));
        Require(device.Destroy(fail));
        for (auto texture : {depth, color, light}) Require(device.Destroy(texture));
        for (auto handle : {upload, index, output}) Require(device.Destroy(handle));
        std::cout << "Matched two color outputs, independent blending, preserve, clear and read-only depth\n";
    }

    void TestStorage(Device& device)
    {
        const auto format = SC::FormatFor(device.Info().api);
        const PipelineDesc depthPass{.vertex = SC::FindShader("Fullscreen.vs", format),
            .fragment = SC::FindShader("Mask.ps", format), .colorFormat = Format::NoColor,
            .label = "Masked shadow", .depth = DepthMode::GreaterEqual, .maskedDepth = true};
        const std::array layout{BindingLayout{0, BindingType::SampledTexture},
            BindingLayout{1, BindingType::StorageTexture, 0, 1, Format::RGBA32Float},
            BindingLayout{2, BindingType::StorageTexture, 0, 1, Format::R32Float}};
        const PipelineDesc compute{.compute = SC::FindShader("Storage.cs", format),
                                   .bindings = layout, .label = "Storage writes"};
        Require(SC::ValidatePipeline(depthPass, device.Info().api));
        Require(SC::ValidatePipeline(compute, device.Info().api));
        auto wrong = layout;
        wrong[1].storageFormat = Format::R32Float;
        auto mismatch = compute;
        mismatch.bindings = wrong;
        if (SC::ValidatePipeline(mismatch, device.Info().api))
            throw std::runtime_error("Shader validation accepted the wrong UAV component count");
        auto color = depthPass;
        color.maskedDepth = false;
        color.colorFormat = Format::RGBA8;
        if (SC::ValidatePipeline(color, device.Info().api))
            throw std::runtime_error("Coverage shader accepted for a color target");
        const auto mask = Require(device.CreatePipeline(depthPass));
        const auto store = Require(device.CreatePipeline(compute));
        const auto depth = Require(device.CreateTexture({8, 8, Format::D32Float, "Shadow"}));
        auto light = Require(device.CreateTextureSet({16, 16, Format::RGBA32Float, "Light", true}, 2));
        const auto scalar = Require(device.CreateTexture({8, 8, Format::R32Float, "Scalar", true}));
        constexpr std::array<std::uint32_t, 3> triangle{0, 1, 2};
        const auto upload = Require(device.CreateBuffer({sizeof(triangle), Memory::Upload, "Triangle"}));
        const auto index = Require(device.CreateBuffer({sizeof(triangle), Memory::Device, "Indices"}));
        const auto readback = Require(device.CreateBuffer({4096, Memory::Readback, "Storage values"}));
        Require(device.Write(upload, 0, std::as_bytes(std::span(triangle))));

        auto cmd = Require(device.Record());
        Require(cmd.Barrier(index, Access::Undefined, Access::CopyDest));
        Require(cmd.CopyBuffer(upload, 0, index, 0, sizeof(triangle)));
        Require(cmd.Barrier(index, Access::CopyDest, Access::IndexRead));
        Require(cmd.Barrier(depth, Access::Undefined, Access::DepthWrite));
        Require(cmd.BeginRendering({}, {.clearDepth = 0}, depth));
        Require(cmd.Bind(mask, {}));
        Require(cmd.SetIndexBuffer(index));
        Require(cmd.DrawIndexed({3, 1, 0, 0, 0}));
        Require(cmd.EndRendering());
        Require(cmd.Barrier(depth, Access::DepthWrite, Access::ComputeRead));
        Require(cmd.Barrier(light[1], Access::Undefined, Access::ComputeWrite));
        Require(cmd.Barrier(scalar, Access::Undefined, Access::ComputeWrite));
        Require(cmd.Bind(store, std::array{Binding{depth}, Binding{light[1]}, Binding{scalar}}));
        Require(cmd.Dispatch(1));
        Require(cmd.Barrier(light[1], Access::ComputeWrite, Access::CopySource));
        Require(cmd.Barrier(scalar, Access::ComputeWrite, Access::CopySource));
        Require(cmd.CopyTexture(light[1], readback, 256, false));
        Require(cmd.CopyTexture(scalar, readback, 256, false, {}, 2048));
        Require(cmd.Barrier(readback, Access::CopyDest, Access::HostRead));
        Require(device.Wait(Require(device.Submit(Require(cmd.Close())))));
        std::array<float, 1024> values{};
        Require(device.Read(readback, 0, std::as_writable_bytes(std::span(values))));
        for (int y = 0; y < 8; ++y)
            for (int x = 0; x < 8; ++x)
            {
                const auto p = y * 64 + x * 4;
                const auto z = x < 4 ? 0.f : .5f;
                if (values[p] != z || values[p + 1] != 2 * z || values[p + 2] != 3 * z || values[p + 3] != 1 ||
                    values[512 + y * 64 + x] != float(y * 8 + x) / 64)
                    throw std::runtime_error("Storage or masked depth mismatch at pixel " + std::to_string(y * 8 + x));
            }
        Require(device.Destroy(mask));
        Require(device.Destroy(store));
        for (auto texture : {depth, scalar, light[0], light[1]}) Require(device.Destroy(texture));
        for (auto handle : {upload, index, readback}) Require(device.Destroy(handle));
        std::cout << "Matched 64 masked depth samples and 128 typed storage writes\n";
    }

    void TestMips(Device& device, Format format)
    {
        const auto levels = Require(device.CreateTextureSet({8, 8, format, "Material"}, 4));
        const auto block = BlockExtent(format);
        std::array<std::byte, 8192> bytes{};
        // Solid red, green, blue and white mip levels. The sRGB red is intentionally midtone.
        constexpr std::array<std::uint32_t, 4> rgba{0xff000080u, 0xff00ff00u, 0xffff0000u, 0xffffffffu};
        constexpr std::array<std::uint16_t, 4> bc1{0xf800, 0x07e0, 0x001f, 0xffff};
        for (unsigned mip = 0; mip < levels.size(); ++mip)
            for (unsigned y = 0; y < (8u >> mip); y += block)
                for (unsigned x = 0; x < (8u >> mip); x += block)
                {
                    auto* dest = bytes.data() + mip * 2048 + y / block * 256 + x / block * BytesPerBlock(format);
                    if (block == 1) std::memcpy(dest, &rgba[mip], 4);
                    else if (format == Format::BC3 || format == Format::BC3Srgb)
                    {
                        dest[0] = std::byte{128};
                        std::memcpy(dest + 8, &bc1[mip], 2);
                    }
                    else if (format == Format::BC5)
                    {
                        // Two independent UNORM endpoints, selected by zero indices.
                        if (mip == 0 || mip == 3) dest[0] = std::byte{255};
                        if (mip == 1 || mip == 3) dest[8] = std::byte{255};
                    }
                    else if (format == Format::BC7 || format == Format::BC7Srgb)
                    {
                        // Mode 6, all indices zero. Give endpoint 0 a set P-bit and opaque alpha.
                        std::uint64_t first = 0x40u | (std::uint64_t{1} << 63);
                        for (unsigned c = 0; c < 4; ++c)
                            if (mip == c || mip == 3 || c == 3)
                                first |= std::uint64_t{127} << (7 + c * 14);
                        std::memcpy(dest, &first, 8);
                    }
                    else std::memcpy(dest, &bc1[mip], 2);
                }

        const auto upload = Require(device.CreateBuffer({bytes.size(), Memory::Upload, "Material upload"}));
        const auto copies = Require(device.CreateBuffer({bytes.size(), Memory::Readback, "Material blocks"}));
        std::array<std::array<float, 4>, 6> samples{};
        const auto gpu = Require(device.CreateBuffer({sizeof(samples) / 2, Memory::Device, "Samples"}));
        const auto result = Require(device.CreateBuffer({sizeof(samples), Memory::Readback, "Samples readback"}));
        Require(device.Write(upload, 0, bytes));
        const std::array layout{BindingLayout{0, BindingType::SampledTexture},
                                BindingLayout{1, BindingType::Sampler}, BindingLayout{2, BindingType::WriteBuffer, 16}};
        const PipelineDesc desc{.compute = SC::FindShader("Texture.cs", SC::FormatFor(device.Info().api)),
                                .bindings = layout, .label = "Mip sampler"};
        Require(SC::ValidatePipeline(desc, device.Info().api));
        const auto pipeline = Require(device.CreatePipeline(desc));
        auto cmd = Require(device.Record());
        for (unsigned i = 0; i < levels.size(); ++i)
        {
            Require(cmd.Barrier(levels[i], Access::Undefined, Access::CopyDest));
            Require(cmd.CopyTexture(levels[i], upload, 256, true, {}, i * 2048));
            Require(cmd.Barrier(levels[i], Access::CopyDest, Access::CopySource));
            Require(cmd.CopyTexture(levels[i], copies, 256, false, {}, i * 2048));
            Require(cmd.Barrier(levels[i], Access::CopySource, Access::ComputeRead));
        }
        Require(cmd.Barrier(copies, Access::CopyDest, Access::HostRead));
        for (unsigned i = 0; i < 2; ++i)
        {
            Require(cmd.Barrier(gpu, i ? Access::CopySource : Access::Undefined, Access::ComputeWrite));
            const auto sampling = i ? Sampling{std::min(4u, device.Info().maxAnisotropy), true, 1, 1} : Sampling{};
            const std::array bindings{Binding{.mipChain = std::span(levels).subspan(i)},
                                      Binding{.filter = Filter::Linear, .sampling = sampling}, Binding{gpu}};
            Require(cmd.Bind(pipeline, bindings));
            Require(cmd.Dispatch(1));
            Require(cmd.Barrier(gpu, Access::ComputeWrite, Access::CopySource));
            Require(cmd.CopyBuffer(gpu, 0, result, i * sizeof(samples) / 2, sizeof(samples) / 2));
        }
        Require(cmd.Barrier(result, Access::CopyDest, Access::HostRead));
        auto point = Require(device.Submit(Require(cmd.Close())));
        for (auto texture : levels) Require(device.Destroy(texture));
        Require(device.Wait(point));
        decltype(bytes) recovered{};
        Require(device.Read(copies, 0, recovered));
        for (unsigned mip = 0; mip < levels.size(); ++mip)
            for (unsigned y = 0; y < (8u >> mip); y += block)
            {
                const auto row = mip * 2048 + y / block * 256;
                const auto size = ((8u >> mip) + block - 1) / block * BytesPerBlock(format);
                if (std::memcmp(bytes.data() + row, recovered.data() + row, size))
                    throw std::runtime_error("Material row mismatch in mip " + std::to_string(mip));
            }
        Require(device.Read(result, 0, std::as_writable_bytes(std::span(samples))));
        const auto alpha = format == Format::BC3 || format == Format::BC3Srgb ? 128.f / 255 : 1.f;
        const auto blue = format == Format::BC5 ? 0.f : 1.f;
        const decltype(samples) expected{{{block == 1 ? .21586f : 1.f, 0, 0, alpha}, {0, .5f, blue * .5f, alpha},
                                         {1, 1, blue, alpha}, {0, 0, blue, alpha}, {0, 0, blue, alpha}, {0, 0, blue, alpha}}};
        for (unsigned i = 0; i < samples.size(); ++i)
            for (unsigned j = 0; j < 4; ++j)
                if (!(std::abs(samples[i][j] - expected[i][j]) < .005f))
                    throw std::runtime_error("Material sample " + std::to_string(i) + " channel " +
                                             std::to_string(j) + " gave " + std::to_string(samples[i][j]));
        Require(device.Destroy(pipeline));
        for (auto handle : {upload, copies, gpu, result}) Require(device.Destroy(handle));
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
        else throw std::runtime_error("Unknown texture flag");
    }
    auto device = Open(argv[1], desc);
    if (device->Info().maxColorAttachments >= 2 && device->Info().independentBlend) TestAttachments(*device);
    else std::cout << "Insufficient independent color targets for blend test\n";
    if (device->Info().maxStorageTextures >= 3) TestStorage(*device);
    else std::cout << "Insufficient typed storage texture slots for shadow test\n";
    TestMips(*device, Format::RGBA8Srgb);
    if (device->Info().bcTextures)
        for (auto format : {Format::BC1, Format::BC1Srgb, Format::BC3, Format::BC3Srgb,
                            Format::BC5, Format::BC7, Format::BC7Srgb})
            TestMips(*device, format);
    std::cout << argv[1] << " matched four levels, trilinear interpolation and clamped tail, BC "
              << device->Info().bcTextures << ", max anisotropy " << device->Info().maxAnisotropy << '\n';
    return 0;
}
catch (const std::exception& e)
{
    std::cerr << e.what() << '\n';
    return 1;
}
