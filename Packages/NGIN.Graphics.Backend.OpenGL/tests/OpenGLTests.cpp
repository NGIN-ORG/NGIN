#include <NGIN/Graphics/Backend/OpenGL.hpp>

#include <array>
#include <iostream>
#include <stdexcept>
#include <thread>

namespace
{
    using namespace NGIN::Graphics;

    template<class T>
    auto Require(Result<T> result) -> T
    {
        if (!result) throw std::runtime_error(result.error().message);
        return std::move(result).value();
    }

    void RoundTrip(Device& device, Format format, unsigned bytes)
    {
        constexpr auto pitch = 256u;
        constexpr auto rows = 3u;
        std::array<std::byte, pitch * rows> input{}, output{};
        for (unsigned y = 0; y < rows; ++y)
            for (unsigned x = 0; x < 13 * bytes; ++x)
                input[y * pitch + x] = std::byte(19 * y + x);
        const auto upload = Require(device.CreateBuffer({input.size(), Memory::Upload}));
        const auto download = Require(device.CreateBuffer({input.size(), Memory::Readback}));
        const auto texture = Require(device.CreateTexture({13, rows, format}));
        Require(device.Write(upload, 0, input));
        auto record = Require(device.Record(Queue::Transfer));
        Require(record.Barrier(texture, Access::Undefined, Access::CopyDest));
        Require(record.CopyTexture(texture, upload, pitch, true));
        Require(record.Barrier(texture, Access::CopyDest, Access::CopySource));
        Require(record.CopyTexture(texture, download, pitch, false));
        Require(record.Barrier(download, Access::CopyDest, Access::HostRead));
        auto list = Require(record.Close());
        Require(device.Destroy(upload));
        Require(device.Destroy(texture));
        const auto done = Require(device.Submit(std::move(list)));
        Require(device.Wait(done));
        if (!Require(device.Poll(done))) throw std::runtime_error("Retired GL fence is incomplete");
        Require(device.Read(download, 0, output));
        for (unsigned y = 0; y < rows; ++y)
            for (unsigned x = 0; x < 13 * bytes; ++x)
                if (input[y * pitch + x] != output[y * pitch + x])
                    throw std::runtime_error("Pixel transfer changed a channel or row");
        Require(device.Destroy(download));
    }

    void RecordOnWorker(Device& device)
    {
        const auto color = Require(device.CreateTexture({5, 3, Format::RGBA16Float}));
        const auto output = Require(device.CreateBuffer({768, Memory::Readback}));
        auto record = Require(device.Record());
        std::exception_ptr error;
        std::thread worker([&] {
            try
            {
                if (device.CreateBuffer({4})) throw std::runtime_error("Worker acquired the GL context");
                Require(record.Barrier(color, Access::Undefined, Access::ColorAttachment));
                Require(record.BeginRendering(color, {.clearColor = {2, -1, .5f, 1}}));
                Require(record.EndRendering());
                Require(record.Barrier(color, Access::ColorAttachment, Access::CopySource));
                Require(record.CopyTexture(color, output, 256, false));
                Require(record.Barrier(output, Access::CopyDest, Access::HostRead));
            }
            catch (...) { error = std::current_exception(); }
        });
        worker.join();
        if (error) std::rethrow_exception(error);
        const auto done = Require(device.Submit(Require(record.Close())));
        Require(device.Destroy(color));
        Require(device.Wait(done));
        std::array<unsigned short, 4> pixel{};
        Require(device.Read(output, 512 + 4 * 8, std::as_writable_bytes(std::span(pixel))));
        if (pixel != std::array<unsigned short, 4>{0x4000, 0xbc00, 0x3800, 0x3c00})
            throw std::runtime_error("Incorrect HDR clear");
        Require(device.Destroy(output));
    }

    void Test()
    {
        auto device = Require(OpenGL::CreateDevice({.validation = true, .allowSoftware = true}));
        const auto info = device->Info();
        if (info.api != Api::OpenGL || info.adapter.empty() || info.driver.empty() ||
            info.queues[0] != info.queues[1] || info.queues[1] != info.queues[2])
            throw std::runtime_error("Missing or inconsistent GL capabilities");
        if (OpenGL::CreateDevice()) throw std::runtime_error("Second device replaced the current GL context");
        std::cout << info.adapter << " | " << info.driver << '\n';
        RoundTrip(*device, Format::RGBA8, 4);
        RoundTrip(*device, Format::BGRA8, 4);
        RoundTrip(*device, Format::R8, 1);
        RecordOnWorker(*device);
        device.reset();
        auto again = OpenGL::CreateDevice();
        if (info.software == bool(again)) throw std::runtime_error("Software device policy mismatch");
    }
}

int main()
{
    try { Test(); }
    catch (const std::exception& error)
    {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
