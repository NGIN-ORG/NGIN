#include "Frame.hpp"
#include <NGIN/Graphics/Backend/Vulkan.hpp>
#ifdef _WIN32
#include <NGIN/Graphics/Backend/D3D12.hpp>
#endif
#include <NGIN/IO/FileView.hpp>
#include <NGIN/Platform/Window.hpp>
#include <charconv>
#include <chrono>
#include <fstream>
#include <iostream>
#include <thread>

namespace Island
{
    namespace P = Platform;
    using K = P::Key;

    struct Options
    {
        G::DeviceDesc device{};
        Settings settings{};
        bool d3d{}, verify{};
        unsigned frames{};
        const char* capture{};
    };

    auto Parse(int argc, char** argv) -> Options
    {
        Options o;
        for (int i = 1; i < argc; ++i)
        {
            const std::string_view flag = argv[i];
            const auto next = [&] {
                if (++i >= argc || !*argv[i]) throw std::runtime_error("Missing option value");
                return argv[i];
            };
            if (flag == "--vulkan") o.d3d = false;
#ifdef _WIN32
            else if (flag == "--d3d12") o.d3d = true;
#endif
            else if (flag == "--allow-software") o.device.allowSoftware = true;
            else if (flag == "--validation") o.device.validation = true;
            else if (flag == "--capture") o.capture = next();
            else if (flag == "--verify") o.verify = true;
            else if (flag == "--inspect") o.settings.inspect = true;
            else if (flag == "--no-outline") o.settings.outline = false;
            else if (flag == "--no-sprites") o.settings.sprites = false;
            else if (flag == "--lit") o.settings.normals = false;
            else if (flag == "--meshlets") o.settings.meshlets = true;
            else if (flag == "--overdraw") o.settings.meshlets = o.settings.overdraw = true;
            else if (flag == "--no-lod-color") o.settings.showLevels = false;
            else if (flag == "--frames")
            {
                const std::string_view value = next();
                auto end = value.data() + value.size();
                const auto [p, ec] = std::from_chars(value.data(), end, o.frames);
                if (ec != std::errc{} || p != end || !o.frames) throw std::runtime_error("Expected a positive frame count");
            }
            else throw std::runtime_error("Unknown flag " + std::string(flag));
        }
        if (bool(o.capture) + o.verify + bool(o.frames) > 1)
            throw std::runtime_error("Choose capture, verify or window frames");
        o.device.presentation = !o.capture && !o.verify;
        return o;
    }

    auto Device(const Options& o) -> std::unique_ptr<G::Device>
    {
#ifdef _WIN32
        if (o.d3d) return Require(G::D3D12::CreateDevice(o.device));
#endif
        return Require(G::Vulkan::CreateDevice(o.device));
    }

    void Verify(Frame& frame, bool inspect)
    {
        const auto initial = frame.Capture({.inspect = inspect});
        const auto compare = [&](Settings variant, bool isolated, unsigned minimum) {
            const auto changed = frame.Capture(variant);
            unsigned left{}, right{};
            for (std::size_t i = 0; i < initial.size(); ++i)
                if (initial[i] != changed[i]) ++(i % (2 * Width) < Width ? left : right);
            if ((isolated ? left != 0 : left < minimum) || right < minimum)
                throw std::runtime_error("Unexpected changes between views");
        };
        compare({.normals = false}, true, 10000);
        compare({.outline = false}, true, 1000);
        compare({.sprites = false}, false, 1500);
        compare({.time = 1.5f}, false, 10000);
        compare({.meshlets = true}, true, 10000);
        compare({.meshlets = true, .overdraw = true}, true, 10000);
        const auto lit = frame.Capture({.normals = false, .outline = false, .sprites = false});
        const auto indirect = frame.Capture({.outline = false, .sprites = false, .inspect = inspect,
                                             .meshlets = true, .showLevels = false, .errorPixels = 0});
        if (lit != indirect) throw std::runtime_error("Shared depth meshlet rendering changed full-detail pixels");
        if (frame.Capture({}) != initial) throw std::runtime_error("Prior views leaked into a later frame");
        std::cout << "Verified independent lighting, outlines, sprite overlays and repeated frames\n";
    }

    void Play(G::Device& device, const Assets::PackView& pack, const Options& o)
    {
        P::Window window(Width * 2, Height, "Mosslight  |  N normals   O outline   M meshlets   D overdraw   I inspect");
        const auto native = window.Native();
        const G::NativeWindow handle{native.system == P::WindowSystem::Win32 ? G::WindowSystem::Win32
                                                                            : G::WindowSystem::Xcb,
                                     native.display, native.window};
        std::unique_ptr<G::Swapchain> chain;
        std::unique_ptr<Frame> frame;
        auto settings = o.settings;
        unsigned width{}, height{}, presented{}, retries{};
        using Clock = std::chrono::steady_clock;
        auto last = Clock::now();
        bool paused{};
        const auto recover = [&](const G::Error& e) {
            if (e.code != G::ErrorCode::SurfaceChanged) throw std::runtime_error(e.message);
            if (++retries > 12) throw std::runtime_error("Window surface did not stabilize");
            chain.reset();
        };
        while (!o.frames || presented < o.frames)
        {
            const auto input = window.Poll();
            if (input.quit || input.Pressed(K::Escape)) break;
            if (!input.width || !input.height)
            {
                std::this_thread::sleep_for(std::chrono::milliseconds(12));
                continue;
            }
            if (!chain || width != input.width || height != input.height)
            {
                chain.reset();
                width = input.width;
                height = input.height;
                chain = Require(device.CreateSwapchain({handle, width, height, true}));
            }
            auto image = chain->Acquire();
            if (!image)
            {
                if (image.error().code != G::ErrorCode::Timeout) recover(image.error());
                continue;
            }
            if (!frame) frame = std::make_unique<Frame>(device, image->desc.format, pack);
            if (input.Pressed(K::Space)) paused = !paused;
            if (input.Pressed(K::N))
            {
                settings.normals = settings.meshlets || !settings.normals;
                settings.meshlets = settings.overdraw = false;
            }
            if (input.Pressed(K::M))
            {
                settings.meshlets = settings.overdraw || !settings.meshlets;
                settings.overdraw = false;
            }
            if (input.Pressed(K::D))
            {
                settings.meshlets = true;
                settings.overdraw = !settings.overdraw;
            }
            if (input.Pressed(K::L)) settings.showLevels = !settings.showLevels;
            if (input.Pressed(K::Up)) settings.errorPixels = std::min(settings.errorPixels * 2, 256.f);
            if (input.Pressed(K::Down)) settings.errorPixels = std::max(settings.errorPixels * .5f, .125f);
            if (input.Pressed(K::O)) settings.outline = !settings.outline;
            if (input.Pressed(K::S)) settings.sprites = !settings.sprites;
            if (input.Pressed(K::I)) settings.inspect = true;
            const auto now = Clock::now();
            if (!paused) settings.time += std::min(.05f, std::chrono::duration<float>(now - last).count());
            last = now;
            frame->Present(*image, settings);
            settings.inspect = false;
            const auto presentedImage = chain->Present();
            if (!presentedImage) { recover(presentedImage.error()); continue; }
            retries = 0;
            ++presented;
        }
        std::cout << presented << " frames\n";
    }

    void Run(const Options& o)
    {
        IO::FileView storage;
        if (!storage.Open(IO::Path("content.ngap"))) throw std::runtime_error("Cannot open content.ngap");
        const auto pack = Assets::PackView::Open(storage.Data());
        if (!pack) throw std::runtime_error(std::string(pack.error()));
        auto device = Device(o);
        std::cout << "Engine.Mixed | " << device->Info().adapter << '\n';
        if (o.device.presentation) return Play(*device, *pack, o);
        Frame frame(*device, G::Format::RGBA8, *pack);
        if (o.verify) return Verify(frame, o.settings.inspect);
        const auto pixels = frame.Capture(o.settings);
        std::ofstream out(o.capture, std::ios::binary);
        out << "P6\n" << Width * 2 << " " << Height << "\n255\n";
        for (const auto& pixel : pixels) out.write(reinterpret_cast<const char*>(&pixel), 3);
        out.close();
        if (!out) throw std::runtime_error("Cannot write capture");
    }
}

int main(int argc, char** argv)
try
{
    Island::Run(Island::Parse(argc, argv));
    return 0;
}
catch (const std::exception& e)
{
    std::cerr << "Engine.Mixed: " << e.what() << '\n';
    return 1;
}
