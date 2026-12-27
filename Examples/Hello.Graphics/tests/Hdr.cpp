#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <NGIN/Graphics/Graphics.hpp>
#ifdef NGIN_EXAMPLE_VULKAN
#include <NGIN/Graphics/Backend/Vulkan.hpp>
#endif
#ifdef NGIN_EXAMPLE_D3D12
#include <NGIN/Graphics/Backend/D3D12.hpp>
#endif

#include <iostream>
#include <stdexcept>

namespace
{
    using namespace NGIN::Graphics;

    template<class T>
    auto Check(Result<T> result) -> T
    {
        if (!result) throw std::runtime_error(result.error().message);
        return std::move(result).value();
    }

    void LinearReadback(Device& device)
    {
        auto image = Check(device.CreateTexture({32, 1, Format::RGBA16Float, "scRGB swatch"}));
        auto data = Check(device.CreateBuffer({256, Memory::Readback, "scRGB values"}));
        auto cmd = Check(device.Record());
        Check(cmd.Barrier(image, Access::Undefined, Access::ColorAttachment));
        Check(cmd.BeginRendering(image, {{4.f, 1.f, -.25f, 1.f}}));
        Check(cmd.EndRendering());
        Check(cmd.Barrier(image, Access::ColorAttachment, Access::CopySource));
        Check(cmd.CopyTexture(image, data, 256, false));
        Check(cmd.Barrier(data, Access::CopyDest, Access::HostRead));
        Check(device.Wait(Check(device.Submit(Check(cmd.Close())))));
        std::array<std::uint16_t, 4> bits{};
        Check(device.Read(data, 0, std::as_writable_bytes(std::span(bits))));
        if (bits != std::array<std::uint16_t, 4>{0x4400, 0x3c00, 0xb400, 0x3c00})
            throw std::runtime_error("Linear FP16 color was clamped");
        Check(device.Destroy(data));
        Check(device.Destroy(image));
        std::cout << "FP16 readback preserved 4.0, 1.0, -0.25, 1.0\n";
    }

    void Output(Device& device)
    {
        std::unique_ptr<std::remove_pointer_t<HWND>, decltype(&DestroyWindow)> window{
            CreateWindowExW(0, L"STATIC", L"NGIN HDR probe", WS_POPUP, 0, 0, 64, 64,
                            nullptr, nullptr, GetModuleHandleW(nullptr), nullptr), DestroyWindow};
        if (!window) throw std::runtime_error("Cannot create hidden output probe");
        SwapchainDesc desc{{WindowSystem::Win32, nullptr, reinterpret_cast<std::uintptr_t>(window.get())},
                           64, 64, true, true};
        auto result = device.CreateSwapchain(desc);
        if (!result && result.error().code == ErrorCode::Unsupported)
        {
            std::cout << result.error().message << ", retrying SDR\n";
            desc.scRgb = false;
            result = device.CreateSwapchain(desc);
        }
        auto chain = Check(std::move(result));
        auto image = Check(chain->Acquire());
        if ((image.desc.format == Format::RGBA16Float) != desc.scRgb)
            throw std::runtime_error("Negotiated output format disagrees with request");
        auto cmd = Check(device.Record());
        Check(cmd.Barrier(image.texture, image.initial, Access::ColorAttachment));
        Check(cmd.BeginRendering(image.texture, {{desc.scRgb ? 4.f : 1.f, .25f, .5f, 1.f}}));
        Check(cmd.EndRendering());
        Check(cmd.Barrier(image.texture, Access::ColorAttachment, Access::Present));
        auto done = Check(device.Submit(Check(cmd.Close())));
        Check(chain->Present());
        Check(device.Wait(done));
        std::cout << (desc.scRgb ? "scRGB" : "SDR") << " hidden-window presentation passed\n";
    }
}

int main(int argc, char** argv)
{
    try
    {
        if (argc < 2) throw std::runtime_error("Missing provider");
        const DeviceDesc desc{.validation = argc > 2 && std::string_view(argv[2]) == "--validation", .presentation = true};
        std::unique_ptr<Device> device;
#ifdef NGIN_EXAMPLE_VULKAN
        if (std::string_view(argv[1]) == "Vulkan") device = Check(Vulkan::CreateDevice(desc));
#endif
#ifdef NGIN_EXAMPLE_D3D12
        if (std::string_view(argv[1]) == "D3D12") device = Check(D3D12::CreateDevice(desc));
#endif
        if (!device) throw std::runtime_error("Provider unavailable");
        LinearReadback(*device);
        Output(*device);
    }
    catch (const std::exception& e)
    {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
