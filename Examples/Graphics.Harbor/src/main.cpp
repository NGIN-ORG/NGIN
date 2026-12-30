#include "Camera.hpp"
#include "Layout.hpp"
#include "Streaming.hpp"
#include "Window.hpp"

#include <NGIN/Renderer/Harbor.hpp>
#include <NGIN/Graphics/Backend/Vulkan.hpp>
#ifdef NGIN_GRAPHICS_OPENGL
#    include <NGIN/Graphics/Backend/OpenGL.hpp>
#endif
#ifdef _WIN32
#    include <NGIN/Graphics/Backend/D3D12.hpp>
#endif

#include <algorithm>
#include <charconv>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <sstream>
#include <thread>

namespace Harbor
{
    namespace fs = std::filesystem;
    namespace
    {
        struct Options
        {
            fs::path cache = DefaultCache(), capture, sequence, scene;
            std::uint32_t width = 1280, height = 720, shadowSize = 2048, frames = 0, budgetKiB = 3072;
            float time = 0, step = 1.f / 30;
            bool validation = false, software = false, verify = false, cook = false, shadows = true, stream = true;
#ifdef _WIN32
            G::Api api = G::Api::D3D12;
#else
            G::Api api = G::Api::Vulkan;
#endif
        };

        auto Parse(int argc, char** argv) -> Options
        {
            Options o;
            for (int i = 1; i < argc; ++i)
            {
                const std::string_view flag(argv[i]);
                const auto value = [&]() -> std::string_view {
                    if (++i >= argc) throw std::runtime_error("Missing value after " + std::string(flag));
                    return argv[i];
                };
                const auto number = [&](auto& target, auto low, auto high) {
                    const auto text = value();
                    const auto end = text.data() + text.size();
                    const auto result = std::from_chars(text.data(), end, target);
                    if (result.ec != std::errc{} || result.ptr != end || !(target >= low && target <= high))
                        throw std::runtime_error("Invalid value for " + std::string(flag));
                };
                if (flag == "--vulkan") o.api = G::Api::Vulkan;
                else if (flag == "--opengl") o.api = G::Api::OpenGL;
                else if (flag == "--d3d12") o.api = G::Api::D3D12;
                else if (flag == "--validation") o.validation = true;
                else if (flag == "--allow-software") o.software = true;
                else if (flag == "--no-shadows") o.shadows = false;
                else if (flag == "--no-streaming") o.stream = false;
                else if (flag == "--verify") o.verify = true;
                else if (flag == "--cook") o.cook = true;
                else if (flag == "--cache") o.cache = value();
                else if (flag == "--scene") o.scene = value();
                else if (flag == "--capture") o.capture = value();
                else if (flag == "--sequence") o.sequence = value();
                else if (flag == "--width") number(o.width, 128u, 8192u);
                else if (flag == "--height") number(o.height, 96u, 8192u);
                else if (flag == "--shadow-size") number(o.shadowSize, 256u, 8192u);
                else if (flag == "--frames") number(o.frames, 1u, 1000000u);
                else if (flag == "--budget-kib") number(o.budgetKiB, 128u, 1048576u);
                else if (flag == "--time") number(o.time, 0.f, 86400.f);
                else if (flag == "--step") number(o.step, 0.0001f, 40.f);
                else if (flag == "--help")
                {
                    std::cout << "Graphics.Harbor [--vulkan | --d3d12 | --opengl] [--validation] [--allow-software]\n"
                                 "  [--scene FILE.scene.json] [--width N] [--height N] [--shadow-size N] [--budget-kib N] [--cache DIR]\n"
                                 "  [--cook | --verify | --capture FILE.ppm | --sequence DIR --frames N]\n"
                                 "  [--time SECONDS] [--step SECONDS] [--frames N] [--no-shadows] [--no-streaming]\n"
                                 "Space pauses, drag orbits, wheel zooms, R resets, H toggles shadows,\n"
                                 "T toggles texture streaming and Escape exits.\n";
                    std::exit(0);
                }
                else throw std::runtime_error("Unknown flag " + std::string(flag));
            }
            if (o.cook + o.verify + !o.capture.empty() + !o.sequence.empty() > 1)
                throw std::runtime_error("Choose one output mode");
            if (!o.sequence.empty() && !o.frames) throw std::runtime_error("--sequence requires --frames");
            if (o.verify && (!o.shadows || !o.stream || o.budgetKiB != 3072))
                throw std::runtime_error("--verify needs shadows, streaming and the reference 3072 KiB budget");
            return o;
        }

        void Write(const Image& image, const fs::path& path)
        {
            if (path.has_parent_path()) fs::create_directories(path.parent_path());
            std::ofstream out(path, std::ios::binary);
            if (!out) throw std::runtime_error("Cannot write " + path.string());
            out << "P6\n" << image.width << ' ' << image.height << "\n255\n";
            std::vector<char> row(image.width * 3);
            for (std::size_t y = 0; y < image.height; ++y)
            {
                for (std::size_t x = 0; x < image.width; ++x)
                    std::copy_n(image.rgba.data() + (y * image.width + x) * 4, 3, row.data() + x * 3);
                out.write(row.data(), row.size());
            }
            out.close();
            if (!out) throw std::runtime_error("Failed to finish " + path.string());
        }

        void Settle(Streaming& stream, Vec3 eye)
        {
            for (unsigned i = 0; i < MapCount * 3; ++i)
            {
                stream.Update(eye, true);
                const auto stats = stream.Stats();
                if (stats.residentBytes > stats.budgetBytes) throw std::runtime_error("Residency budget exceeded");
                if (!stats.pending) return;
            }
            throw std::runtime_error("Texture residency did not converge");
        }

        auto Difference(const Image& a, const Image& b, int threshold) -> std::size_t
        {
            std::size_t changed = 0;
            for (std::size_t i = 0; i < a.rgba.size(); i += 4)
            {
                int difference = 0;
                for (auto channel : {0, 1, 2}) difference += std::abs(int(a.rgba[i + channel]) - b.rgba[i + channel]);
                if (difference > threshold) ++changed;
            }
            return changed;
        }

        void Verify(Renderer& renderer, Streaming& stream, const Options& o)
        {
            const auto render = [&](Shot shot, bool shadows, float seconds = 0.f) {
                return renderer.Capture({shot, seconds, shadows, stream.Textures()}, o.width, o.height);
            };
            const auto shot = Flythrough(10);
            const auto fallback = render(shot, true);
            Settle(stream, shot.eye);
            const auto detailed = render(shot, true);
            const auto unshadowed = render(shot, false);
            const auto animated = render(shot, true, 10.f);
            const auto far = Flythrough(20);
            const auto moved = render(far, true);
            Settle(stream, far.eye);
            const auto afterEviction = stream.Stats();
            Settle(stream, Flythrough(30).eye);
            const auto stats = stream.Stats();
            const auto count = std::size_t(o.width) * o.height;
            const auto surfacePixels = Difference(fallback, detailed, 2);
            const auto shadowPixels = Difference(detailed, unshadowed, 25);
            const auto animatedPixels = Difference(detailed, animated, 16);
            const auto motionPixels = Difference(detailed, moved, 32);
            std::cout << "Changed pixels from texture streaming " << surfacePixels << ", shadows " << shadowPixels
                      << ", animation " << animatedPixels << ", camera " << motionPixels << " of " << count << ". Visible groups "
                      << detailed.visibleGroups << " / " << moved.visibleGroups << '\n';
            if (!stats.readBytes || !afterEviction.evicted || stats.replaced <= afterEviction.replaced ||
                surfacePixels < count / 500 || shadowPixels < count / 100 || animatedPixels < count / 20 ||
                motionPixels < count / 4 ||
                detailed.visibleGroups == moved.visibleGroups)
                throw std::runtime_error("Harbor image, culling or residency check failed");
        }

        void Capture(Renderer& renderer, Streaming& stream, const Options& o)
        {
            const auto count = o.sequence.empty() ? 1u : o.frames;
            for (std::uint32_t frame = 0; frame < count; ++frame)
            {
                const auto time = o.time + frame * o.step;
                const auto shot = Flythrough(time);
                if (o.stream)
                {
                    if (!frame) Settle(stream, shot.eye);
                    else stream.Update(shot.eye, true);
                }
                auto image = renderer.Capture({shot, time, o.shadows, stream.Textures()}, o.width, o.height);
                const auto path = o.sequence.empty() ? o.capture :
                    o.sequence / ("harbor-" + std::to_string(1000000 + frame).substr(1) + ".ppm");
                Write(image, path);
                if (frame % 30 == 0) std::cout << path << " with " << image.visibleGroups << " visible groups\n";
            }
        }

        void Show(Renderer& renderer, Streaming& stream, G::Device& device, const Options& o)
        {
            using Clock = std::chrono::steady_clock;
            Window window(o.width, o.height);
            std::unique_ptr<G::Swapchain> chain;
            std::uint32_t width = 0, height = 0, retries = 0, frames = 0, interval = 0;
            float time = o.time, yaw = 0, pitch = 0, zoom = 0;
            auto last = Clock::now(), report = last;
            while (!o.frames || frames < o.frames)
            {
                const auto input = window.Poll();
                if (input.quit) break;
                const auto now = Clock::now();
                const auto dt = std::chrono::duration<float>(now - last).count();
                last = now;
                if (!input.width || !input.height)
                {
                    std::this_thread::sleep_for(std::chrono::milliseconds(16));
                    continue;
                }
                if (!chain || input.width != width || input.height != height)
                {
                    renderer.Drain();
                    chain.reset();
                    width = input.width;
                    height = input.height;
                    chain = Require(device.CreateSwapchain({window.Native(), width, height}));
                }
                if (input.reset)
                {
                    time = o.time;
                    yaw = pitch = zoom = 0;
                }
                else if (!input.paused && frames) time += std::min(dt, 0.25f);
                yaw += input.yawDelta;
                pitch = std::clamp(pitch + input.pitchDelta, -0.5f, 1.1f);
                zoom = std::clamp(zoom + input.zoomDelta, -23.f, 35.f);
                const auto shot = Flythrough(time, yaw, pitch, zoom);
                if (o.stream && input.streaming) stream.Update(shot.eye, false);
                const auto changed = [&](const G::Error& error) {
                    if (error.code != G::ErrorCode::SurfaceChanged) return false;
                    if (++retries > 12) throw std::runtime_error("Swapchain failed to stabilize");
                    renderer.Drain();
                    chain.reset();
                    return true;
                };
                auto acquired = chain->Acquire();
                if (!acquired && (acquired.error().code == G::ErrorCode::Timeout || changed(acquired.error()))) continue;
                const auto image = Require(std::move(acquired));
                renderer.Present({shot, time, o.shadows && input.shadows, stream.Textures()}, image);
                auto presented = chain->Present();
                if (!presented && changed(presented.error())) continue;
                Require(presented);
                retries = 0;
                ++frames;
                ++interval;
                const auto elapsed = std::chrono::duration<float>(now - report).count();
                if (elapsed >= 1)
                {
                    const auto stats = stream.Stats();
                    std::ostringstream title;
                    title << "Porto Lume | NGIN.Graphics | " << (o.api == G::Api::Vulkan ? "Vulkan" : o.api == G::Api::OpenGL ? "OpenGL" : "D3D12")
                          << " | " << std::lround(interval / elapsed) << " fps | " << stats.residentBytes / 1024
                          << " KiB textures | " << stats.replaced << " updates";
                    if (input.paused) title << " | paused";
                    window.SetTitle(title.str());
                    interval = 0;
                    report = now;
                }
            }
            renderer.Drain();
            std::cout << frames << " frames presented\n";
        }
    }

    auto LoadHarbor(const fs::path& path) -> Scene
    {
        if (path.empty())
            return BuildScene();
        std::ifstream input(path, std::ios::binary);
        if (!input)
            throw std::runtime_error("Cannot open scene " + path.string());
        const auto doc = NGIN::Scene::Parse(std::string(std::istreambuf_iterator<char>(input), {}));
        if (!doc)
            throw std::runtime_error(doc.error().CStr());
        if (!IsHarbor(*doc))
            throw std::runtime_error("Expected a Porto Lume scene");
        return BuildScene(ReadLayout({doc->objects.data(), doc->objects.Size()}));
    }

    auto Run(int argc, char** argv) -> int
    {
        auto o = Parse(argc, argv);
        if (o.cook)
        {
            Streaming::Cook(o.cache);
            std::cout << "Cooked material levels in " << o.cache << '\n';
            return 0;
        }
        if (o.scene.empty())
        {
            const auto directory = fs::absolute(argv[0]).parent_path();
            const auto staged = (directory.filename() == "bin" ? directory.parent_path() : directory) / "harbor.scene.json";
            if (fs::exists(staged))
                o.scene = staged;
        }
        const bool window = !o.verify && o.capture.empty() && o.sequence.empty();
        G::DeviceDesc desc{.validation = o.validation, .allowSoftware = o.software, .presentation = window};
        std::unique_ptr<G::Device> device;
        if (o.api == G::Api::Vulkan) device = Require(G::Vulkan::CreateDevice(desc));
#ifdef _WIN32
        else if (o.api == G::Api::D3D12) device = Require(G::D3D12::CreateDevice(desc));
#endif
#ifdef NGIN_GRAPHICS_OPENGL
        else if (o.api == G::Api::OpenGL) device = Require(G::OpenGL::CreateDevice(desc));
#endif
        else throw std::runtime_error("Requested graphics backend was not built");
        std::cout << "Porto Lume | " << device->Info().adapter << (device->Info().software ? " (software)" : "") << '\n';
        Renderer renderer(*device, LoadHarbor(o.scene), o.shadowSize);
        Streaming stream(*device, o.cache, std::uint64_t(o.budgetKiB) * 1024);
        if (o.verify) Verify(renderer, stream, o);
        else if (window) Show(renderer, stream, *device, o);
        else Capture(renderer, stream, o);
        const auto stats = stream.Stats();
        std::cout << "Texture bytes " << stats.residentBytes << " / " << stats.budgetBytes << ", read "
                  << stats.readBytes << ", uploaded " << stats.uploadedBytes << ", replaced " << stats.replaced
                  << ", evicted " << stats.evicted << '\n';
        return 0;
    }
}

int main(int argc, char** argv)
{
    try { return Harbor::Run(argc, argv); }
    catch (const std::exception& e)
    {
        std::cerr << "Graphics.Harbor: " << e.what() << '\n';
        return 1;
    }
}
