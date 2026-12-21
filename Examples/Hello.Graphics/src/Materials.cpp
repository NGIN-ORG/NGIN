#include <NGIN/Graphics/Graphics.hpp>
#include <NGIN/ShaderCompiler/Graphics.hpp>

#include <array>
#include <iostream>
#include <stdexcept>

namespace
{
    using namespace NGIN::Graphics;
    template<class T>
    auto Require(Result<T> result) -> T
    {
        if (!result) throw std::runtime_error(result.error().message);
        return std::move(result).value();
    }
}

void TestMaterials(NGIN::Graphics::Device& device)
{
    namespace SC = NGIN::ShaderCompiler;
    constexpr std::uint32_t count = 4096;
    if (device.Info().maxSampledTextures < count)
        throw std::runtime_error("Material test requires 4096 non-uniform sampled textures");
    const auto format = device.Info().api == Api::Vulkan ? SC::Format::SpirV : SC::Format::Dxil;
    const std::array layout{BindingLayout{0, BindingType::SampledTexture, 0, count}};
    const PipelineDesc desc{.vertex = SC::FindShader("Fullscreen.vs", format),
                            .fragment = SC::FindShader("Materials.ps", format),
                            .bindings = layout, .label = "Material lookup"};
    Require(SC::ValidatePipeline(desc, device.Info().api));
    const auto pipeline = Require(device.CreatePipeline(desc));
    const auto indices = Require(device.CreateBuffer({12, Memory::Device, "Triangle"}));
    const auto upload = Require(device.CreateBuffer({12, Memory::Upload, "Triangle upload"}));
    constexpr std::array<std::uint32_t, 3> triangle{0, 1, 2};
    Require(device.Write(upload, 0, std::as_bytes(std::span(triangle))));
    constexpr std::array<std::uint32_t, 4> palette{0xff0000ff, 0xff00ff00, 0xffff0000, 0xffffffff};
    std::array<Buffer, palette.size()> colors{};
    for (std::size_t i = 0; i < palette.size(); ++i)
    {
        colors[i] = Require(device.CreateBuffer({256, Memory::Upload, "Material upload"}));
        Require(device.Write(colors[i], 0, std::as_bytes(std::span(&palette[i], 1))));
    }

    // One pixel per descriptor. Replace alternating pages while earlier draws
    // are still pending. A mutable binding table would corrupt their readbacks.
    std::vector<Texture> textures(count);
    std::array<QueuePoint, 3> points{};
    std::array<Buffer, 3> downloads{};
    for (std::uint32_t frame = 0; frame < points.size(); ++frame)
    {
        auto cmd = Require(device.Record());
        if (!frame)
        {
            Require(cmd.Barrier(indices, Access::Undefined, Access::CopyDest));
            Require(cmd.CopyBuffer(upload, 0, indices, 0, 12));
            Require(cmd.Barrier(indices, Access::CopyDest, Access::IndexRead));
        }
        for (std::uint32_t i = 0; i < count; ++i)
        {
            if (frame && ((i / 64) % 2 != frame - 1)) continue;
            if (textures[i].device) Require(device.Destroy(textures[i]));
            textures[i] = Require(device.CreateTexture({1, 1, Format::RGBA8, "Streamed texel"}));
            Require(cmd.Barrier(textures[i], Access::Undefined, Access::CopyDest));
            Require(cmd.CopyTexture(textures[i], colors[(i + frame) % 4], 256, true));
            Require(cmd.Barrier(textures[i], Access::CopyDest, Access::FragmentRead));
        }
        auto output = Require(device.CreateTexture({64, 64, Format::RGBA8, "Material IDs"}));
        downloads[frame] = Require(device.CreateBuffer({count * 4, Memory::Readback, "Material readback"}));
        Require(cmd.Barrier(output, Access::Undefined, Access::ColorAttachment));
        Require(cmd.BeginRendering(output));
        const std::array bindings{Binding{.textures = textures}};
        Require(cmd.Bind(pipeline, bindings));
        Require(cmd.SetIndexBuffer(indices));
        Require(cmd.DrawIndexed({3, 1, 0, 0, 0}));
        Require(cmd.EndRendering());
        Require(cmd.Barrier(output, Access::ColorAttachment, Access::CopySource));
        Require(cmd.CopyTexture(output, downloads[frame], 256, false));
        Require(cmd.Barrier(downloads[frame], Access::CopyDest, Access::HostRead));
        points[frame] = Require(device.Submit(Require(cmd.Close())));
        Require(device.Destroy(output));
    }
    for (auto handle : textures) Require(device.Destroy(handle));
    for (auto handle : colors) Require(device.Destroy(handle));
    Require(device.Destroy(upload));
    Require(device.Destroy(indices));
    Require(device.Destroy(pipeline));
    for (std::uint32_t frame = 0; frame < points.size(); ++frame)
    {
        Require(device.Wait(points[frame]));
        std::array<std::uint32_t, count> pixels{};
        Require(device.Read(downloads[frame], 0, std::as_writable_bytes(std::span(pixels))));
        for (std::uint32_t i = 0; i < count; ++i)
        {
            const auto update = 1 + (i / 64) % 2;
            const auto version = update <= frame ? update : 0;
            if (pixels[i] != palette[(i + version) % 4])
                throw std::runtime_error("Stale descriptor at material " + std::to_string(i));
        }
        Require(device.Destroy(downloads[frame]));
    }
    std::cout << "4096 material textures, three in-flight versions verified\n";
}
