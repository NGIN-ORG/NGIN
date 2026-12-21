#include <NGIN/RenderGraph/RenderGraph.hpp>
#include <algorithm>
#include <iostream>
#include <stdexcept>

namespace
{
    using namespace NGIN::Graphics;
    using namespace NGIN::RenderGraph;

    template<class T>
    auto Require(Result<T> result) -> T
    {
        if (!result) throw std::runtime_error(result.error().message);
        return std::move(result).value();
    }

    auto Render(Device& device, bool reuse)
    {
        Graph graph;
        std::array<Buffer, 2> downloads;
        constexpr std::array colors{std::array{1.f, 0.f, 0.f, 1.f}, std::array{0.f, 0.f, 1.f, 1.f}};
        std::vector<std::size_t> after;
        for (std::size_t i = 0; i < downloads.size(); ++i)
        {
            const auto image = Require(graph.CreateTexture({64, 64, Format::RGBA8, "Temporary color"}));
            const auto buffer = Require(device.CreateBuffer({64 * 256, Memory::Readback, "Saved color"}));
            downloads[i] = buffer;
            Require(graph.Import(buffer, Access::CopyDest));
            graph.Add({"Clear", Queue::Graphics, {{image, Access::ColorAttachment}},
                       [image, color = colors[i]](CommandRecorder& cmd, const Resources& resources) -> Result<void> {
                           Require(cmd.BeginRendering(resources[image], {.clearColor = color}));
                           return cmd.EndRendering();
                       }, false, after});
            const auto copy = graph.Add({"Save", Queue::Transfer, {{image, Access::CopySource}, {buffer, Access::CopyDest}},
                                         [=](CommandRecorder& cmd, const Resources& resources) {
                                             return cmd.CopyTexture(resources[image], buffer, 256, false);
                                         }});
            // Only reuse the first target once the copy queue has consumed it.
            after = {copy};
        }
        graph.Add({"Read", Queue::Transfer, {{downloads[0], Access::HostRead}, {downloads[1], Access::HostRead}},
                   [](CommandRecorder&, const Resources&) -> Result<void> { return {}; }, true});
        auto plan = Require(graph.Compile({}, reuse));
        if (plan.PhysicalTextureCount() != (reuse ? 1u : 2u))
            throw std::runtime_error("Unexpected number of physical render targets");
        auto points = Require(plan.Execute(device));
        Require(device.Wait(points.back()));
        Require(device.Collect());

        std::array<std::array<std::uint32_t, 64 * 64>, 2> images{};
        for (std::size_t i = 0; i < downloads.size(); ++i)
        {
            Require(device.Read(downloads[i], 0, std::as_writable_bytes(std::span(images[i]))));
            Require(device.Destroy(downloads[i]));
            const auto expected = i ? 0xffff0000u : 0xff0000ffu;
            if (!std::ranges::all_of(images[i], [=](auto value) { return value == expected; }))
                throw std::runtime_error("Temporary render target contents lost");
        }
        return images;
    }
}

void TestTransients(NGIN::Graphics::Device& device)
{
    const auto reference = Render(device, false);
    if (Render(device, true) != reference)
        throw std::runtime_error("Transient texture reuse changed output");
    std::cout << "Two logical render targets, identical readback with one or two allocations\n";
}
