#include <NGIN/Graphics/Backend/D3D12.hpp>

#include <array>
#include <cstdlib>
#include <iostream>
#include <type_traits>
#include <windows.h>

#include "Test_vs.hpp"
#include "Test_ps.hpp"

namespace
{
    using namespace NGIN::Graphics;

    template<class T>
    auto Require(Result<T> result) -> T
    {
        if (!result)
        {
            std::cerr << result.error().message << " (" << result.error().nativeCode << ")\n";
            std::exit(1);
        }
        return std::move(result).value();
    }

    auto CheckSwapchain() -> int
    {
        std::unique_ptr<std::remove_pointer_t<HWND>, decltype(&DestroyWindow)> window{
            CreateWindowExW(0, L"STATIC", L"NGIN D3D12", WS_POPUP, 0, 0, 64, 64,
                            nullptr, nullptr, GetModuleHandleW(nullptr), nullptr),
            DestroyWindow};
        if (!window)
        {
            std::cerr << "CreateWindowExW failed " << GetLastError() << '\n';
            return 1;
        }
        auto device = Require(D3D12::CreateDevice({.validation = true, .presentation = true}));
        const NativeWindow native{WindowSystem::Win32, nullptr, reinterpret_cast<std::uintptr_t>(window.get())};
        for (const auto extent : {64u, 32u, 64u})
        {
            const bool vsync = extent == 32;
            auto chain = Require(device->CreateSwapchain({native, extent, extent, vsync}));
            for (int frame = 0; frame < 5; ++frame)
            {
                const auto image = Require(chain->Acquire());
                if (chain->Acquire() || chain->Present() || device->Destroy(image.texture))
                {
                    std::cerr << "Invalid swapchain ownership was accepted\n";
                    return 1;
                }
                auto commands = Require(device->Record());
                Require(commands.Barrier(image.texture, image.initial, Access::ColorAttachment));
                Require(commands.BeginRendering(image.texture, {.clearColor = {1, 0, 0, 1}}));
                Require(commands.EndRendering());
                Require(commands.Barrier(image.texture, Access::ColorAttachment, Access::Present));
                const auto point = Require(device->Submit(Require(commands.Close())));
                Require(chain->Present());
                // Exercise retirement with and without a host wait on the
                // draw. Neither case waits for the subsequent DXGI present.
                if (!vsync)
                    Require(device->Wait(point));
            }
        }
        return 0;
    }
}

int main(int argc, char** argv)
{
    using namespace NGIN::Graphics;
    if (argc == 2 && std::string_view(argv[1]) == "--present")
        return CheckSwapchain();
    auto device = Require(D3D12::CreateDevice({.validation = true}));
    std::cout << device->Info().adapter << '\n';
    const auto budget = device->Budget();
    if (budget.available)
        std::cout << "Local bytes in use " << budget.usage << " of " << budget.budget << '\n';
    constexpr std::array layout{BindingLayout{0, BindingType::SampledTexture, 0, 2}, BindingLayout{2, BindingType::Sampler}};
    const PipelineDesc pipelineDesc{
        .vertex = std::as_bytes(std::span(s_vs)),
        .fragment = std::as_bytes(std::span(s_ps)),
        .bindings = layout,
        .label = "Descriptor rollover"
    };
    const auto pipeline = Require(device->CreatePipeline(pipelineDesc));
    auto cache = device->PipelineCache();
    if (cache)
    {
        if (cache->empty())
            return 1;
        auto restored = Require(D3D12::CreateDevice({.validation = true, .pipelineCache = *cache}));
        if (!restored->Info().cacheRestored)
        {
            std::cerr << "D3D12 rejected its own pipeline library\n";
            return 1;
        }
        // The driver must never retain the caller's span.
        cache->back() ^= std::byte{1};
        Require(restored->CreatePipeline(pipelineDesc));
        auto fallback = Require(D3D12::CreateDevice({.validation = true, .pipelineCache = *cache}));
        if (fallback->Info().cacheRestored)
        {
            std::cerr << "D3D12 accepted a damaged pipeline library\n";
            return 1;
        }
        Require(fallback->CreatePipeline(pipelineDesc));
    }
    else if (cache.error().code != ErrorCode::Unsupported)
    {
        std::cerr << cache.error().message << '\n';
        return 1;
    }

    constexpr std::uint32_t pitch = 256;
    const auto target = Require(device->CreateTexture({4, 1, Format::RGBA8, "Target"}));
    const auto pixels = Require(device->CreateBuffer({pitch, Memory::Readback, "Pixels"}));
    const auto indices = Require(device->CreateBuffer({12, Memory::Device, "Indices"}));
    const auto upload = Require(device->CreateBuffer({12, Memory::Upload, "Index upload"}));
    const std::array<std::uint32_t, 3> triangle{0, 1, 2};
    Require(device->Write(upload, 0, std::as_bytes(std::span(triangle))));

    auto transfer = Require(device->Record(Queue::Transfer));
    Require(transfer.Barrier(indices, Access::Undefined, Access::CopyDest));
    Require(transfer.CopyBuffer(upload, 0, indices, 0, 12));
    const auto uploaded = Require(device->Submit(Require(transfer.Close())));
    auto commands = Require(device->Record());
    Require(commands.Barrier(indices, Access::CopyDest, Access::IndexRead));

    const auto makeImage = [&](std::uint32_t color)
    {
        const auto texture = Require(device->CreateTexture({1, 1, Format::RGBA8, "Sampled texture"}));
        const auto staging = Require(device->CreateBuffer({pitch, Memory::Upload, "Texel upload"}));
        Require(device->Write(staging, 0, std::as_bytes(std::span(&color, 1))));
        Require(commands.Barrier(texture, Access::Undefined, Access::CopyDest));
        Require(commands.CopyTexture(texture, staging, pitch, true));
        Require(commands.Barrier(texture, Access::CopyDest, Access::FragmentRead));
        Require(device->Destroy(staging));
        return texture;
    };
    constexpr std::uint32_t red = 0xff0000ff, green = 0xff00ff00;
    const auto left = makeImage(red);
    const auto right = makeImage(green);
    auto depthDesc = pipelineDesc;
    depthDesc.colorFormat = Format::RGBA16Float;
    depthDesc.depth = DepthMode::GreaterEqual;
    const auto reversed = Require(device->CreatePipeline(depthDesc));
    const auto hdr = Require(device->CreateTexture({4, 1, Format::RGBA16Float, "Scene HDR"}));
    const auto depth = Require(device->CreateTexture({4, 1, Format::D32Float, "Scene depth"}));
    const auto hdrPixels = Require(device->CreateBuffer({pitch, Memory::Readback, "HDR pixels"}));
    // Sample into half floats to check 0.5 exactly (halfway between two
    // UNORM8 codes) and keep the unclamped HDR clear value of 2.
    auto compositeDesc = depthDesc;
    compositeDesc.depth = DepthMode::Disabled;
    const auto compositePipeline = Require(device->CreatePipeline(compositeDesc));
    const auto composite = Require(device->CreateTexture({4, 1, Format::RGBA16Float, "Composite"}));
    const auto compositePixels = Require(device->CreateBuffer({pitch, Memory::Readback, "Composite pixels"}));

    // The full-screen triangle writes depth 0.5 in the first two pixels.
    // The others retain a depth of 0.25 and an HDR value above one.
    Require(commands.Barrier(hdr, Access::Undefined, Access::ColorAttachment));
    Require(commands.Barrier(depth, Access::Undefined, Access::DepthWrite));
    Require(commands.BeginRendering(hdr, {.clearColor = {2, 0, 0, 1}, .clearDepth = 0.25f}, depth));
    Require(commands.SetIndexBuffer(indices));
    const std::array sceneTextures{left, right};
    const std::array sceneBindings{Binding{.textures = sceneTextures}, Binding{{}, Filter::Nearest}};
    Require(commands.Bind(reversed, sceneBindings));
    Require(commands.Scissor({0, 0, 2, 1}));
    Require(commands.DrawIndexed({3, 1, 0, 0, 0}));
    Require(commands.EndRendering());

    Require(commands.Barrier(hdr, Access::ColorAttachment, Access::CopySource));
    Require(commands.CopyTexture(hdr, hdrPixels, pitch, false));
    Require(commands.Barrier(hdrPixels, Access::CopyDest, Access::HostRead));
    Require(commands.Barrier(hdr, Access::CopySource, Access::FragmentRead));
    Require(commands.Barrier(depth, Access::DepthWrite, Access::FragmentRead));
    Require(commands.Barrier(composite, Access::Undefined, Access::ColorAttachment));
    Require(commands.BeginRendering(composite));
    Require(commands.SetIndexBuffer(indices));
    const std::array views{hdr, depth};
    const std::array compositeBindings{Binding{.textures = views}, Binding{{}, Filter::Nearest}};
    Require(commands.Bind(compositePipeline, compositeBindings));
    Require(commands.DrawIndexed({3, 1, 0, 0, 0}));
    Require(commands.EndRendering());
    Require(commands.Barrier(composite, Access::ColorAttachment, Access::CopySource));
    Require(commands.CopyTexture(composite, compositePixels, pitch, false));
    Require(commands.Barrier(compositePixels, Access::CopyDest, Access::HostRead));

    Require(commands.Barrier(target, Access::Undefined, Access::ColorAttachment));
    Require(commands.BeginRendering(target));
    Require(commands.SetIndexBuffer(indices));

    // The second half uses descriptors on a fresh page. The first draw must
    // still reference its original texture when the command list is executed.
    for (unsigned i = 0; i <= 256; ++i)
    {
        const bool first = i == 0;
        const auto images = first ? std::array{left, right} : std::array{right, left};
        const std::array bindings{Binding{.textures = images}, Binding{{}, Filter::Nearest}};
        Require(commands.Bind(pipeline, bindings));
        Require(commands.Scissor({first ? 0u : 2u, 0, 2, 1}));
        Require(commands.DrawIndexed({3, 1, 0, 0, 0}));
    }
    Require(commands.EndRendering());
    Require(commands.Barrier(target, Access::ColorAttachment, Access::CopySource));
    Require(commands.CopyTexture(target, pixels, pitch, false));
    Require(commands.Barrier(pixels, Access::CopyDest, Access::HostRead));
    auto list = Require(commands.Close());
    Require(device->Destroy(left));
    Require(device->Destroy(right));
    Require(device->Destroy(pipeline));
    if (device->Submit(std::move(list)))
    {
        std::cerr << "D3D12 accepted the cross-queue index read without its dependency\n";
        return 1;
    }
    const std::array waits{WaitPoint{uploaded, Access::IndexRead}};
    const auto point = Require(device->Submit(std::move(list), waits));
    Require(device->Wait(point));
    Require(device->Collect());
    std::array<std::uint16_t, 16> halves{};
    Require(device->Read(hdrPixels, 0, std::as_writable_bytes(std::span(halves))));
    if (halves[0] != 0x3c00 || halves[5] != 0x3c00 || halves[8] != 0x4000 || halves[12] != 0x4000)
    {
        std::cerr << "HDR render target or reversed depth test failed\n";
        return 1;
    }
    Require(device->Read(compositePixels, 0, std::as_writable_bytes(std::span(halves))));
    constexpr std::uint16_t one = 0x3c00, half = 0x3800, two = 0x4000, quarter = 0x3400;
    if (halves != std::array<std::uint16_t, 16>{one, 0, 0, one, half, 0, 0, one,
                                                two, 0, 0, one, quarter, 0, 0, one})
    {
        std::cerr << "HDR or depth sampling failed, RGBA16F components:";
        for (auto value : halves) std::cerr << " " << std::hex << value;
        std::cerr << '\n';
        return 1;
    }
    std::array<std::uint32_t, 4> result{};
    Require(device->Read(pixels, 0, std::as_writable_bytes(std::span(result))));
    if (result != std::array{red, green, green, red})
    {
        std::cerr << "D3D12 descriptor rollover or scissor produced incorrect pixels\n";
        return 1;
    }
}
