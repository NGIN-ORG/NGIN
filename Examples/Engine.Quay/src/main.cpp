#include "Player.hpp"
#include <NGIN/Renderer/FrameHud.hpp>
#include <NGIN/Graphics/Backend/Vulkan.hpp>
#ifdef _WIN32
#include <NGIN/Graphics/Backend/D3D12.hpp>
#endif
#include <NGIN/Platform/Window.hpp>
#include <algorithm>
#include <charconv>
#include <chrono>
#include <cmath>
#include <fstream>
#include <iostream>
#include <numbers>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <utility>

namespace Quay
{
    namespace
    {
        using Clock = std::chrono::steady_clock;
        constexpr float Pi = std::numbers::pi_v<float>;
        constexpr unsigned Ticks = 570;
        struct Options
        {
            G::DeviceDesc device{};
#ifdef _WIN32
            bool d3d{true};
#endif
            bool replay{}, verify{}, headless{}, positionExposure{true};
            unsigned width{1600}, height{900}, divisor{2}, benchmark{}, frames{};
            std::string capture, shot;
            NGIN::Scene::Document scene;
            Snapshot snapshot;
            NGIN::Renderer::DisplaySettings display{};
            float wetness{1}, exposure{1}, time{}, bounce{1};
        };

        template <class T> auto Number(std::string_view text, T lo, T hi) -> T
        {
            auto end = text.data() + text.size();
            T value{};
            auto result = std::from_chars(text.data(), end, value);
            if (result.ec != std::errc{} || result.ptr != end || !(value >= lo && value <= hi))
                throw std::runtime_error("Invalid number " + std::string(text));
            return value;
        }
        auto Parse(int argc, char** argv) -> Options
        {
            Options o;
            auto stage = std::filesystem::absolute(argv[0]).parent_path();
            if (stage.filename() == "bin") stage = stage.parent_path();
            auto scene = stage / "quay.scene.json";
            for (int i = 1; i + 1 < argc; ++i)
                if (std::string_view(argv[i]) == "--scene") scene = argv[i + 1];
            std::ifstream input(scene, std::ios::binary);
            if (!input || std::filesystem::file_size(scene) > 1024 * 1024)
                throw std::runtime_error("Missing or oversized quay scene");
            auto data = NGIN::Scene::Parse(std::string(std::istreambuf_iterator<char>(input), {}));
            if (!data) throw std::runtime_error(data.error().CStr());
            o.scene = std::move(*data);
            o.snapshot = NGIN::World::World(o.scene).Extract();
            o.display.post = o.scene.postProcessing;
            o.positionExposure = !o.display.post.automatic;
            for (int i = 1; i < argc; i++)
            {
                std::string_view flag = argv[i];
                auto next = [&] {
                    if (++i >= argc || !*argv[i])
                        throw std::runtime_error("Missing value after " + std::string(flag));
                    return argv[i];
                };
#ifdef _WIN32
                if (flag == "--d3d12")
                    o.d3d = true;
                else if (flag == "--vulkan")
                    o.d3d = false;
#else
                if (flag == "--vulkan")
                {
                }
#endif
                else if (flag == "--validation")
                    o.device.validation = true;
                else if (flag == "--allow-software")
                    o.device.allowSoftware = true;
                else if (flag == "--scene")
                    (void)next();
                else if (flag == "--shot")
                    o.shot = next();
                else if (flag == "--capture")
                    o.capture = next();
                else if (flag == "--width")
                    o.width = Number(next(), 64u, 8192u);
                else if (flag == "--height")
                    o.height = Number(next(), 64u, 8192u);
                else if (flag == "--reflection-divisor")
                    o.divisor = Number(next(), 1u, 4u);
                else if (flag == "--benchmark")
                    o.benchmark = Number(next(), 2u, 100000u);
                else if (flag == "--frames")
                    o.frames = Number(next(), 1u, 100000u);
                else if (flag == "--time")
                    o.time = Number(next(), 0.f, 86400.f);
                else if (flag == "--wetness")
                    o.wetness = Number(next(), 0.f, 1.f);
                else if (flag == "--bounce")
                    o.bounce = Number(next(), 0.f, 1.f);
                else if (flag == "--exposure")
                {
                    o.positionExposure = false;
                    o.exposure = Number(next(), .01f, 12.f);
                }
                else if (i + 1 < argc && o.display.Option(flag, argv[i + 1]))
                {
                    if (flag == "--auto-exposure") o.positionExposure = false;
                    ++i;
                }
                else if (flag == "--headless")
                    o.headless = true;
                else if (flag == "--verify")
                    o.verify = true;
                else if (flag == "--replay")
                    o.replay = true;
                else
                    throw std::runtime_error("Unknown Quay option " + std::string(flag));
            }
            if (!o.display.post.Valid())
                throw std::runtime_error("Invalid post processing settings");
            if (!o.shot.empty() && o.shot != "pier" && o.shot != "door" && o.shot != "bench" && o.shot != "threshold" &&
                o.shot != "water" && o.shot != "lane")
                throw std::runtime_error("Choose pier, door, bench, threshold, water or lane");
            if (o.benchmark && (o.frames || o.verify || o.replay || !o.capture.empty() || !o.shot.empty()))
                throw std::runtime_error("Benchmark requires a full camera route");
            if (o.replay && (!o.shot.empty() || o.frames > Ticks))
                throw std::runtime_error("Use --replay with an optional --frames limit");
            if (!o.replay && o.frames && (!o.capture.empty() || o.verify))
                throw std::runtime_error("Use --frames for windows or replay captures");
            if (o.headless &&
                (o.verify || !o.capture.empty() || o.benchmark || o.replay || o.frames || !o.shot.empty()))
                throw std::runtime_error("Use --headless alone");
            o.device.presentation = o.capture.empty() && !o.verify;
            return o;
        }
        auto Route(unsigned tick) -> Input
        {
            return {.forward = (tick < 179 || (tick >= 338 && tick < 510)) ? 1.f : 0.f,
                    .turn = (tick >= 214 && tick < 314) ? Pi / 100 : 0.f,
                    .look = (tick >= 161 && tick < 200)   ? -.145f / 39
                            : (tick >= 239 && tick < 298) ? .161f / 59
                                                          : 0.f,
                    .interact = tick == 75 || tick == 420};
        }
        auto VerifyWalk(const Snapshot& snapshot) -> std::vector<Pose>
        {
            std::vector<Pose> poses;
            Walk a = Player(snapshot, {}).walker, closed = a, returning = a;
            returning.door = 1;
            returning.z = .58f;
            for (unsigned i = 0; i < 48; i++)
                returning.Step({.forward = 1});
            if (!returning.open || returning.z > -.66f)
                throw std::runtime_error("Closing door trapped a returning player");
            for (unsigned i = 0; i < Ticks; i++)
            {
                a.Step(Route(i));
                closed.Step({.forward = 1});
                if (i == 199 && !(a.z < -1.83f && a.open && a.door > .99f && a.exposure > 1.31f))
                    throw std::runtime_error("Replay failed to enter workshop");
                poses.push_back(a.Camera());
            }
            if (!(closed.z > .34f && closed.z < .41f && a.z > 4.8f && a.door < .001f && a.exposure < 1.01f))
                throw std::runtime_error("Replay failed door, exit or exposure checks");
            auto blocked = closed;
            for (unsigned i = 0; i < 80; ++i)
                blocked.Step({.forward = 1, .interact = i == 0});
            if (!blocked.open || blocked.z > -.66f)
                throw std::runtime_error("Cannot open the door from the closed stop");
            std::cout << "Walk / closed z " << closed.z << ", indoor z " << poses[199].eye.Z() << ", outdoor z " << a.z
                      << ", exposure " << poses[199].exposure << " -> " << a.exposure << " at " << a.tick << " ticks\n";
            return poses;
        }
        auto Shot(std::string_view name) -> Pose
        {
            if (name == "bench")
                return {V{-1.756f, 1.58f, -1.069f}, .531f, -.176f, 0, 1, 1.57f};
            if (name == "threshold")
                return {V{-.517f, 1.58f, -1.932f}, 3.05f, -.021f, 0, 1, 1.52f};
            if (name == "water")
                return {V{2.742f, 1.545f, 4.946f}, 3.056f, -.043f};
            if (name == "lane")
                return {V{-8.379f, 1.44f, 2.62f}, 1.534f, -.08f, 0, 1};
            if (name == "door")
                return {V{0, 1.511f, 4.99f}, 0, .035f};
            return {V{6.48f, 1.411f, 4.83f}, -1.068f, -.019f, 0, 1};
        }
        auto Grade(Pose p, const Options& o) -> Pose
        {
            p.time += o.time;
            p.wetness = o.wetness;
            p.bounce = o.bounce;
            p.display = o.display;
            if (!o.positionExposure)
                p.exposure = o.exposure;
            return p;
        }
        template <class T> auto Require(G::Result<T> result) -> T
        {
            if (!result)
                throw std::runtime_error(result.error().message);
            return std::move(result).value();
        }
        void Offscreen(Renderer& r, const Options& o, const std::vector<Pose>& route)
        {
            const auto frame = Grade(o.replay ? route[o.frames ? o.frames - 1 : Ticks - 1] : Shot(o.shot), o);
            const auto grab = [&](Pose p) {
                Illuminate(p, {o.scene.lights.data(), o.scene.lights.Size()}, o.snapshot);
                return r.Capture(p, o.width, o.height);
            };
            const auto pixels = grab(frame);
            if (o.verify)
            {
                if (pixels != grab(frame))
                    throw std::runtime_error("Fixed pose did not repeat");
                auto check = [&](Pose a, Pose b, const char* label) {
                    const auto x = grab(a), y = grab(b);
                    unsigned changed = 0;
                    for (std::size_t i = 0; i < x.size(); i += 4)
                        if (std::abs(x[i] - y[i]) + std::abs(x[i + 1] - y[i + 1]) + std::abs(x[i + 2] - y[i + 2]) > 12)
                            ++changed;
                    std::cout << label << " changed " << changed << " of " << o.width * o.height << " pixels\n";
                    if (changed < o.width * o.height / 1000)
                        throw std::runtime_error("Expected visible change");
                };
                auto test = Shot("door"), control = test;
                test.opening = 1;
                check(control, test, "Door");
                control.wetness = 0;
                check(Shot("door"), control, "Wet stone");
                control = test = Shot("bench");
                test.time = 1;
                check(control, test, "Moving pendant");
                test = control;
                test.bounce = 0;
                check(control, test, "Indirect approximation");
                control = test = Shot("water");
                test.time = 1.94f;
                check(control, test, "Harbour motion");
            }
            if (!o.capture.empty())
            {
                std::ofstream out(o.capture, std::ios::binary);
                out.exceptions(std::ios::failbit | std::ios::badbit);
                out << "P6\n" << o.width << ' ' << o.height << "\n255\n";
                std::vector<char> row(o.width * 3);
                for (unsigned y = 0; y < o.height; ++y)
                {
                    for (unsigned x = 0; x < o.width; ++x)
                        std::copy_n(&pixels[4 * (y * o.width + x)], 3, &row[3 * x]);
                    out.write(row.data(), std::streamsize(row.size()));
                }
                out.close();
            }
        }

        void Window(G::Device& gpu, Renderer& renderer, const Options& o, const std::vector<Pose>& route)
        {
            P::Window::UseMonitorScale();
            P::Window window(o.width, o.height,
                             "Pier 07   /   WASD walk   Arrows or right drag to look   E slide door   R restart");
            const auto native = window.Native();
            G::NativeWindow handle{native.system == P::WindowSystem::Win32 ? G::WindowSystem::Win32
                                                                           : G::WindowSystem::Xcb,
                                   native.display, native.window};
            std::unique_ptr<G::Swapchain> chain;
            using NGIN::Renderer::StatsView;
            NGIN::Renderer::FrameHud hud(gpu, o.benchmark || o.replay ? StatsView::Off : StatsView::Compact);
            bool focused{};
            constexpr unsigned Warmup = 8;
            unsigned limit = o.benchmark ? o.benchmark + Warmup : (o.replay && !o.frames ? Ticks : o.frames);
            unsigned width = 0, height = 0, frames = 0, retries = 0;
            auto recover = [&](G::Error error) {
                if (o.benchmark || error.code != G::ErrorCode::SurfaceChanged || ++retries > 12)
                    throw std::runtime_error(error.message);
                renderer.Drain();
                chain.reset();
            };
            std::vector<double> intervals;
            intervals.reserve(o.benchmark);
            auto last = Clock::now(), previous = last, next = last;
            double remaining = 0, seconds = 0;
            Player player(o.snapshot, o.scene.landscape);
            while (!limit || frames < limit)
            {
                const auto keys = window.Poll();
                if (!o.benchmark && !o.replay && keys.Pressed(Key::F3)) hud.Cycle();
                if (focused != keys.focused || !keys.width || !keys.height || !chain) hud.Reset();
                focused = keys.focused;
                if (keys.quit || keys.Pressed(Key::Escape))
                {
                    if (o.benchmark)
                        throw std::runtime_error("Benchmark interrupted");
                    break;
                }
                if (keys.width < 4 || keys.height < 4)
                {
                    if (o.benchmark)
                        throw std::runtime_error("Invalid benchmark size");
                    std::this_thread::sleep_for(std::chrono::milliseconds(16));
                    continue;
                }
                if (!chain || width != keys.width || height != keys.height)
                {
                    if (frames && o.benchmark)
                        throw std::runtime_error("Benchmark window resized");
                    renderer.Drain();
                    chain.reset();
                    width = keys.width;
                    height = keys.height;
                    chain = Require(gpu.CreateSwapchain({handle, width, height, !o.benchmark}));
                }
                auto image = chain->Acquire();
                if (!image)
                {
                    recover(image.error());
                    continue;
                }
                auto now = Clock::now();
                const auto dt = std::clamp(std::chrono::duration<double>(now - last).count(), 0., .125);
                last = now;
                Pose pose;
                if (o.benchmark)
                {
                    const unsigned k = frames < Warmup ? 0 : ((frames - Warmup) * (Ticks - 1) / (o.benchmark - 1));
                    pose = route[k];
                }
                else if (o.replay)
                    pose = route[frames];
                else if (!o.shot.empty())
                {
                    seconds += dt;
                    pose = Shot(o.shot);
                    pose.time = float(seconds);
                }
                else
                {
                    remaining += keys.focused ? dt : 0.;
                    if (keys.Pressed(Key::R)) remaining = 0;
                    const auto steps = unsigned(remaining * 60);
                    remaining -= steps / 60.;
                    player.Advance(keys, steps);
                    pose = player.walker.Camera();
                }
                pose = Grade(pose, o);
                if (!o.replay && !o.benchmark)
                    pose.display.elapsed = float(dt);
                pose.display.cut = !o.replay && !o.benchmark && keys.focused && keys.Pressed(Key::R);
                Illuminate(pose, {o.scene.lights.data(), o.scene.lights.Size()}, o.snapshot);
                renderer.Draw(pose, *image);
                hud.Draw(*image);
                if (auto shown = chain->Present(); !shown)
                {
                    recover(shown.error());
                    continue;
                }
                const auto completed = Clock::now();
                hud.Presented(completed);
                if (o.benchmark && frames >= Warmup)
                    intervals.push_back(std::chrono::duration<double, std::milli>(completed - previous).count());
                if (o.replay)
                {
                    next = std::max(next + std::chrono::microseconds(16667), completed);
                    std::this_thread::sleep_until(next);
                }
                previous = completed;
                retries = 0;
                ++frames;
            }
            renderer.Drain();
            if (o.benchmark)
            {
                double elapsed = 0;
                for (double ms : intervals)
                    elapsed += ms;
                std::ranges::sort(intervals);
                auto at = [&](double p) { return intervals[std::size_t(std::ceil(p * intervals.size())) - 1]; };
                std::cout << width << "x" << height << " | " << Warmup << " warm-up, " << o.benchmark << " presents | "
                          << o.benchmark * 1000 / elapsed << " fps | p50 " << at(.50) << " ms, p95 " << at(.95)
                          << " ms, p99 " << at(.99) << " ms\n";
            }
        }
    } // namespace
    auto Run(int argc, char** argv) -> int
    {
        const Options o = Parse(argc, argv);
        const auto route = o.headless || o.replay || o.benchmark || o.verify
                               ? VerifyWalk(o.snapshot) : std::vector<Pose>{};
        if (o.headless)
            return 0;
#ifdef _WIN32
        auto gpu = o.d3d ? Require(G::D3D12::CreateDevice(o.device)) : Require(G::Vulkan::CreateDevice(o.device));
#else
        auto gpu = Require(G::Vulkan::CreateDevice(o.device));
#endif
        std::cout << "Pier 07 | " << gpu->Info().adapter << " | "
                  << (gpu->Info().api == G::Api::Vulkan ? "Vulkan" : "D3D12") << " | reflection divisor " << o.divisor
                  << '\n';
        Renderer renderer(*gpu, Build(o.snapshot, {o.scene.lights.data(), o.scene.lights.Size()}), o.divisor);
        const auto binary = std::filesystem::absolute(argv[0]).parent_path();
        renderer.SetDisplayDirectory(binary.filename() == "bin" ? binary.parent_path() : binary);
        if (o.device.presentation)
            Window(*gpu, renderer, o, route);
        else
            Offscreen(renderer, o, route);
        return 0;
    }
} // namespace Quay
int main(int argc, char** argv)
try
{
    return Quay::Run(argc, argv);
}
catch (const std::exception& e)
{
    std::cerr << "Pier 07: " << e.what() << '\n';
    return 1;
}
