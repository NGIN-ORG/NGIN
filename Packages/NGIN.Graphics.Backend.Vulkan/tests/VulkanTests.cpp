#include <NGIN/Graphics/Backend/Vulkan.hpp>

#include "../src/Native.hpp"

#include <algorithm>
#include <array>
#include <iostream>
#include <stdexcept>

namespace
{
    using namespace NGIN::Graphics;

    void FailedCreate()
    {
        std::uintptr_t handle{};
        const auto status = Vulkan::Detail::CreateHandle(handle, [](std::uintptr_t* output)
        {
            *output = UINTPTR_MAX;
            return VK_ERROR_OUT_OF_DEVICE_MEMORY;
        });
        if (status != VK_ERROR_OUT_OF_DEVICE_MEMORY || handle)
            throw std::runtime_error("A failed Vulkan call exposed an unowned handle to cleanup");
    }

    template<class T>
    auto Require(Result<T> result) -> T
    {
        if (!result)
            throw std::runtime_error(result.error().message);
        return std::move(result).value();
    }

    void ClearDepthAndHDR(Device& device)
    {
        const auto color = Require(device.CreateTexture({9, 7, Format::RGBA16Float, "HDR target"}));
        const auto depth = Require(device.CreateTexture({9, 7, Format::D32Float, "depth"}));
        const auto output = Require(device.CreateBuffer({7 * 256, Memory::Readback, "HDR readback"}));
        auto recorder = Require(device.Record());
        Require(recorder.Barrier(color, Access::Undefined, Access::ColorAttachment));
        Require(recorder.Barrier(depth, Access::Undefined, Access::DepthWrite));
        Require(recorder.BeginRendering(color, {.clearColor = {2, -1, 0.5f, 1}, .clearDepth = 0.25f}, depth));
        Require(recorder.EndRendering());
        Require(recorder.Barrier(color, Access::ColorAttachment, Access::ColorAttachment));
        Require(recorder.Barrier(depth, Access::DepthWrite, Access::DepthWrite));
        Require(recorder.BeginRendering(color, {.preserve = true}, depth));
        Require(recorder.EndRendering());
        Require(recorder.Barrier(depth, Access::DepthWrite, Access::FragmentRead));
        Require(recorder.Barrier(color, Access::ColorAttachment, Access::CopySource));
        Require(recorder.CopyTexture(color, output, 256, false));
        Require(recorder.Barrier(output, Access::CopyDest, Access::HostRead));
        auto done = Require(device.Submit(Require(recorder.Close())));
        Require(device.Destroy(depth));
        Require(device.Destroy(color));
        Require(device.Wait(done));
        std::array<std::uint16_t, 4> pixel{};
        Require(device.Read(output, 6 * 256 + 8 * 8, std::as_writable_bytes(std::span(pixel))));
        if (pixel != std::array<std::uint16_t, 4>{0x4000, 0xbc00, 0x3800, 0x3c00})
            throw std::runtime_error("Preserving the HDR attachment changed its half-float values");
        Require(device.Destroy(output));
    }

    void RoundTrip(Device& device, Format format)
    {
        constexpr std::uint32_t width = 17, height = 11, pitch = 256;
        const auto rowBytes = width * (format == Format::R8 ? 1u : 4u);
        std::array<std::byte, pitch * height> source{}, output{};
        for (std::size_t i = 0; i < source.size(); ++i)
            source[i] = static_cast<std::byte>(i % 251);
        auto upload = Require(device.CreateBuffer({source.size(), Memory::Upload, "upload"}));
        auto readback = Require(device.CreateBuffer({source.size(), Memory::Readback, "readback"}));
        auto texture = Require(device.CreateTexture({width, height, format, "texture"}));
        Require(device.Write(upload, 0, source));
        auto copy = Require(device.Record(Queue::Transfer));
        Require(copy.Barrier(texture, Access::Undefined, Access::CopyDest));
        Require(copy.CopyTexture(texture, upload, pitch, true));
        auto copied = Require(device.Submit(Require(copy.Close())));
        Require(device.Destroy(upload));

        auto draw = Require(device.Record());
        Require(draw.Barrier(texture, Access::CopyDest, Access::ColorAttachment));
        Require(draw.BeginRendering(texture, {.preserve = true}));
        Require(draw.Scissor({1, 2, 4, 5}));
        Require(draw.EndRendering());
        auto read = Require(device.Record());
        Require(read.Barrier(texture, Access::ColorAttachment, Access::CopySource));
        Require(read.CopyTexture(texture, readback, pitch, false));
        Require(read.Barrier(readback, Access::CopyDest, Access::HostRead));
        std::array lists{Require(draw.Close()), Require(read.Close())};
        const std::array dependencies{WaitPoint{copied, Access::ColorAttachment}};
        auto done = Require(device.Submit(lists, dependencies));
        Require(device.Destroy(texture));
        Require(device.Wait(done));
        if (!Require(device.Poll(done)))
            throw std::runtime_error("Completed timeline regressed");
        Require(device.Read(readback, 0, output));
        for (std::uint32_t y = 0; y < height; ++y)
            if (!std::equal(source.begin() + y * pitch, source.begin() + y * pitch + rowBytes, output.begin() + y * pitch))
                throw std::runtime_error("Pitched upload and preserved attachment changed pixels");
        Require(device.Destroy(readback));
        Require(device.Collect());
    }
}

auto main() -> int
{
    using namespace NGIN::Graphics;
    try
    {
        FailedCreate();
        auto device = Require(Vulkan::CreateDevice({.validation = true, .allowSoftware = true}));
        std::cout << "Adapter " << device->Info().adapter << '\n';
        if (device->Info().software && Vulkan::CreateDevice({.allowSoftware = false}))
            throw std::runtime_error("Unexpected hardware selection after software fallback");
        const auto budget = device->Budget();
        if (budget.available)
            std::cout << "Device-local memory usage " << budget.usage << " bytes of " << budget.budget << '\n';
        auto cache = Require(device->PipelineCache());
        if (cache.empty() || !Require(Vulkan::CreateDevice({.validation = true, .allowSoftware = true, .pipelineCache = cache}))->Info().cacheRestored)
            throw std::runtime_error("Valid cache was rejected");
        cache.back() ^= std::byte{1};
        if (Require(Vulkan::CreateDevice({.validation = true, .allowSoftware = true, .pipelineCache = cache}))->Info().cacheRestored)
            throw std::runtime_error("Corrupted cache was accepted");
        const std::array<uint32_t, 6> malformed{0x07230203, 0x00010600, 0, 1, 0, 0};
        if (device->CreatePipeline({.compute = std::as_bytes(std::span(malformed))}))
            throw std::runtime_error("Malformed SPIR-V reached the driver");
        if (device->CreateBuffer({UINT64_MAX, Memory::Device, "invalid"}))
            throw std::runtime_error("Oversized Vulkan buffer accepted");
        for (auto format : {Format::RGBA8, Format::BGRA8, Format::R8})
            RoundTrip(*device, format);

        ClearDepthAndHDR(*device);

        // A memory page can contain several resources. Free the middle one and
        // allocate in the gap while the adjacent mapped slices are still alive.
        constexpr std::size_t size = 1024;
        std::array<std::byte, size> bytes{}, result{};
        auto first = Require(device->CreateBuffer({size, Memory::Upload, "first"}));
        auto gap = Require(device->CreateBuffer({size, Memory::Upload, "gap"}));
        auto last = Require(device->CreateBuffer({size, Memory::Upload, "last"}));
        bytes.fill(std::byte{23});
        Require(device->Write(last, 0, bytes));
        Require(device->Destroy(gap));
        auto replacement = Require(device->CreateBuffer({size, Memory::Upload, "replacement"}));
        Require(device->Write(replacement, 0, result));
        auto readback = Require(device->CreateBuffer({size, Memory::Readback, "readback"}));
        auto recorder = Require(device->Record());
        Require(recorder.CopyBuffer(last, 0, readback, 0, size));
        Require(recorder.Barrier(readback, Access::CopyDest, Access::HostRead));
        auto point = Require(device->Submit(Require(recorder.Close())));
        Require(device->Destroy(last));
        Require(device->Wait(point));
        Require(device->Read(readback, 0, result));
        if (bytes != result)
            throw std::runtime_error("Reallocating a gap corrupted an adjacent buffer");
        Require(device->Destroy(first));
        Require(device->Destroy(replacement));
        Require(device->Destroy(readback));
        return 0;
    }
    catch (const std::exception& e)
    {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
