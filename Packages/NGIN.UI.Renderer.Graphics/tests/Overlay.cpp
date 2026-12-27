#include <NGIN/Graphics/Backend/Vulkan.hpp>
#ifdef NGIN_UI_TEST_D3D12
#include <NGIN/Graphics/Backend/D3D12.hpp>
#endif
#include <NGIN/UI/Renderer/Graphics.hpp>

#include <array>
#include <iostream>
#include <limits>
#include <stdexcept>

namespace
{
    namespace G = NGIN::Graphics;
    using namespace NGIN::UI;

    template<typename T>
    auto Require(G::Result<T> result) -> T
    {
        if (!result) throw std::runtime_error(result.error().message);
        return std::move(result).value();
    }

    template<typename T>
    auto RequireUI(UIResult<T> result) -> T
    {
        if (!result) throw std::runtime_error(result.error().message.CStr());
        return std::move(result).value();
    }

    void Test(G::Device& device)
    {
        auto renderer = RequireUI(CreateGraphicsRenderer(device));
        auto other = RequireUI(CreateGraphicsRenderer(device));
        const auto mask = RequireUI(renderer->CreateTexture({{2, 1}, TextureFormat::R8, TextureFilter::Nearest}));
        const auto bgra = RequireUI(renderer->CreateTexture({{1, 1}, TextureFormat::BGRA8, TextureFilter::Nearest}));
        const auto linear = RequireUI(renderer->CreateTexture({{2, 1}, TextureFormat::RGBA8, TextureFilter::Linear}));
        const std::array coverage{std::byte{128}};
        const std::array blue{std::byte{255}, std::byte{}, std::byte{}, std::byte{255}};
        const std::array pair{std::byte{}, std::byte{255}, std::byte{}, std::byte{255},
                              std::byte{}, std::byte{}, std::byte{255}, std::byte{255}};
        if (other->DestroyTexture(mask) || renderer->UpdateTexture(mask, {{0, 0, 2, 1}, 1, coverage}) ||
            renderer->UpdateTexture(mask, {{2, 0, 1, 1}, 1, coverage}) || renderer->Present({}))
            throw std::runtime_error("invalid texture or presentation accepted");

        RequireUI(renderer->UpdateTexture(mask, {{1, 0, 1, 1}, 1, coverage}));
        RequireUI(renderer->UpdateTexture(linear, {{0, 0, 2, 1}, 8, pair}));
        const TextureUpdate updates[] = {{bgra, {{0, 0, 1, 1}, 4, blue}}};
        const auto target = Require(device.CreateTexture({32, 24, G::Format::RGBA8, "overlay target"}));
        constexpr std::uint32_t pitch = 256;
        const auto readback = Require(device.CreateBuffer({pitch * 24, G::Memory::Readback, "overlay readback"}));

        const RenderVertex vertices[] = {{0, 0, .5f, .5f, 0xffffffffu}, {32, 0, .5f, .5f, 0xffffffffu},
                                         {0, 24, .5f, .5f, 0xffffffffu}, {32, 24, .5f, .5f, 0xffffffffu}};
        const std::uint32_t indices[] = {0, 1, 2, 2, 1, 3};
        RenderBatch batches[] = {{{}, {-2, 0, 10, 8}, 0, 6, BlendMode::Opaque},
                                 {mask, {8, 0, 8, 8}, 0, 6},
                                 {bgra, {16, 0, 8, 8}, 0, 6},
                                 {linear, {24, 0, 8, 8}, 0, 6}};
        RenderPacket packet{vertices, indices, batches, updates, {32, 24}};
        {
            auto commands = Require(device.Record());
            if (renderer->Record(commands, target, packet))
                throw std::runtime_error("accepted a clearing overlay");
            packet.loadAction = RenderLoadAction::Preserve;
            batches[0].firstIndex = 99;
            if (renderer->Record(commands, target, packet))
                throw std::runtime_error("accepted a bad index range");
            batches[0].firstIndex = 0;
            packet.scaleFactor = std::numeric_limits<float>::quiet_NaN();
            if (renderer->Record(commands, target, packet))
                throw std::runtime_error("accepted an invalid scale");
            packet.scaleFactor = 1;
            Require(commands.Barrier(target, G::Access::Undefined, G::Access::ColorAttachment));
            RequireUI(renderer->Record(commands, target, packet));
            // No submission. Next recording must still upload every texture.
        }

        for (int frame = 0; frame < 2; ++frame)
        {
            auto commands = Require(device.Record());
            Require(commands.Barrier(target, frame ? G::Access::CopySource : G::Access::Undefined, G::Access::ColorAttachment));
            if (frame) Require(commands.Barrier(readback, G::Access::HostRead, G::Access::CopyDest));
            RenderPacket background{};
            background.targetSize = {32, 24};
            background.clearColor = {1, 0, 0, 1};
            RequireUI(renderer->RecordOffscreen(commands, target, background));
            RequireUI(renderer->Record(commands, target, packet));
            Require(commands.Barrier(target, G::Access::ColorAttachment, G::Access::CopySource));
            Require(commands.CopyTexture(target, readback, pitch, false));
            Require(commands.Barrier(readback, G::Access::CopyDest, G::Access::HostRead));
            if (!frame)
            {
                // A CPU edit after recording belongs to the next frame, even when
                // the recorded revision has yet to be acknowledged.
                const std::array nextCoverage{std::byte{64}};
                RequireUI(renderer->UpdateTexture(mask, {{1, 0, 1, 1}, 1, nextCoverage}));
            }
            auto point = Require(device.Submit(Require(commands.Close())));
            renderer->OnSubmitted();
            if (frame)
            {
                RequireUI(renderer->DestroyTexture(mask));
                auto invalid = Require(device.Record());
                if (renderer->Record(invalid, target, packet))
                    throw std::runtime_error("stale handle accepted");
                renderer.reset();
            }
            Require(device.Wait(point));

            std::array<std::byte, pitch * 24> pixels{};
            Require(device.Read(readback, 0, pixels));
            const auto check = [&](int x, int y, int r, int g, int b)
            {
                const auto* p = pixels.data() + pitch * y + x * 4;
                if (std::abs(int(p[0]) - r) > 1 || std::abs(int(p[1]) - g) > 1 ||
                    std::abs(int(p[2]) - b) > 1 || p[3] != std::byte{255})
                {
                    std::cerr << "at " << x << "," << y << " got " << int(p[0]) << "," << int(p[1]) << "," << int(p[2]) << '\n';
                    throw std::runtime_error("unexpected overlay color");
                }
            };
            check(4, 4, 255, 255, 255);
            check(12, 4, 255, frame ? 64 : 128, frame ? 64 : 128);
            check(20, 4, 0, 0, 255);
            check(28, 4, 0, 128, 128);
            check(4, 14, 255, 0, 0);
        }
        Require(device.Destroy(readback));
        Require(device.Destroy(target));
    }
}

auto main(int argc, char** argv) -> int
{
    try
    {
        auto create = G::Vulkan::CreateDevice;
#ifdef NGIN_UI_TEST_D3D12
        if (argc == 2 && std::string_view(argv[1]) == "--d3d12")
            create = G::D3D12::CreateDevice;
        else
#endif
        if (argc != 1)
            throw std::runtime_error("Unexpected overlay test option");
        auto device = create({.validation = true, .allowSoftware = argc == 1});
        if (!device && device.error().code == G::ErrorCode::Unavailable)
        {
            std::cerr << device.error().message << '\n';
            return 77;
        }
        auto selected = Require(std::move(device));
        std::cout << selected->Info().adapter << '\n';
        Test(*selected);
        return 0;
    }
    catch (const std::exception& error)
    {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
