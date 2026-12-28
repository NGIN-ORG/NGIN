#include "Player.hpp"
#include "Game.hpp"
#include "Geometry.hpp"
#include "Renderer.hpp"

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
#include <stdexcept>
#include <thread>
#include <utility>

namespace Meadow
{
    namespace
    {
        namespace G = NGIN::Graphics;
        namespace P = NGIN::Platform;
        using Clock = std::chrono::steady_clock;
        using Key = P::Key;
        using Snapshot = NGIN::World::Snapshot;
        using Landscape = NGIN::Scene::Landscape;
        using Pack = NGIN::Assets::PackView;
        constexpr unsigned Warmup = 8;

        struct Options
        {
            G::DeviceDesc device{};
#ifdef _WIN32
            bool d3d{true};
#endif
            bool replay{}, verify{}, supersample{};
            std::filesystem::path scene, capture, save{"alder.save"};
            std::string_view shot;
            unsigned width{1600}, height{900}, frames{}, benchmark{}, shadow{2048};
            float time{};
        };

        template <class T> auto Number(std::string_view text, T minimum, T maximum) -> T
        {
            T value{};
            auto end = text.data() + text.size();
            const auto result = std::from_chars(text.data(), end, value);
            if (result.ec != std::errc{} || result.ptr != end || !(value >= minimum && value <= maximum))
                throw std::runtime_error("Invalid numeric option " + std::string(text));
            return value;
        }

        auto Parse(int argc, char** argv, const std::filesystem::path& directory) -> Options
        {
            Options o;
            o.scene = directory / "alder.scene.json";
            for (int i = 1; i < argc; ++i)
            {
                const std::string_view flag = argv[i];
                const auto next = [&] {
                    if (++i >= argc || !*argv[i])
                        throw std::runtime_error("Missing value for " + std::string(flag));
                    return argv[i];
                };
                if (flag == "--vulkan")
                {
#ifdef _WIN32
                    o.d3d = false;
#endif
                }
#ifdef _WIN32
                else if (flag == "--d3d12")
                    o.d3d = true;
#endif
                else if (flag == "--validation")
                    o.device.validation = true;
                else if (flag == "--allow-software")
                    o.device.allowSoftware = true;
                else if (flag == "--scene")
                    o.scene = next();
                else if (flag == "--pack")
                    (void)next();
                else if (flag == "--save")
                    o.save = next();
                else if (flag == "--capture")
                    o.capture = next();
                else if (flag == "--shot")
                    o.shot = next();
                else if (flag == "--time")
                    o.time = Number(next(), 0.f, 86400.f);
                else if (flag == "--width")
                    o.width = Number(next(), 64u, 8192u);
                else if (flag == "--height")
                    o.height = Number(next(), 64u, 8192u);
                else if (flag == "--shadow")
                    o.shadow = Number(next(), 256u, 8192u);
                else if (flag == "--supersample")
                    o.supersample = true;
                else if (flag == "--frames")
                    o.frames = Number(next(), 1u, 10000000u);
                else if (flag == "--benchmark")
                    o.benchmark = Number(next(), 1u, 1000000u);
                else if (flag == "--replay")
                    o.replay = true;
                else if (flag == "--verify")
                    o.verify = true;
                else
                    throw std::runtime_error("Unknown Alder Reach option " + std::string(flag));
            }
            if (!o.shot.empty() && o.shot != "meadow" && o.shot != "crown" && o.shot != "marker" &&
                o.shot != "flowers" && o.shot != "edge")
                throw std::runtime_error("Choose --shot meadow, crown, flowers, edge or marker");
            if (o.replay && (!o.shot.empty() || o.benchmark || o.verify || o.frames > ReplayTicks))
                throw std::runtime_error("Use --replay with an optional --frames limit and --capture");
            if ((o.benchmark && (o.verify || o.frames || !o.capture.empty())) ||
                (o.frames && !o.replay && (o.verify || !o.capture.empty())))
                throw std::runtime_error("Choose a capture, verification, window frame count or benchmark");
            o.device.presentation = o.capture.empty() && !o.verify;
            return o;
        }

        template <class T> auto Require(G::Result<T> result) -> T
        {
            if (!result)
                throw std::runtime_error(result.error().message);
            return std::move(result).value();
        }

        auto Device(const Options& o) -> std::unique_ptr<G::Device>
        {
#ifdef _WIN32
            if (o.d3d)
                return Require(G::D3D12::CreateDevice(o.device));
#endif
            return Require(G::Vulkan::CreateDevice(o.device));
        }

        auto Shot(const Options& o, const Snapshot& objects, const Pack& pack, const Landscape& scene, double progress,
                  float seconds) -> Frame
        {
            NGIN::Scene::CameraKey key{0, 0, 1.58f, 13, 0, -.055f, 1.04f};
            if (scene.camera.Size())
            {
                const double end = double(scene.camera[scene.camera.Size() - 1].tick);
                key = scene.CameraAt(o.benchmark && o.shot.empty() ? progress * end : 0);
                if (o.shot == "crown")
                    key = scene.CameraAt(260);
                if (o.shot == "marker")
                    key = scene.CameraAt(end);
            }
            if (o.shot == "flowers")
                key = {0, 1.54f, 0.64f, 11.8f, 0.63f, -0.175f, 0.89f};
            if (o.shot == "edge")
                key = {0, 11.f, Ground(11.f, -1.f) + 1.55f, -1.f, 1.44f, .05f, 1.f};
            const auto y = key.yaw, p = key.pitch;
            return {{key.x, key.y, key.z},
                    {std::sin(y) * std::cos(p), std::sin(p), -std::cos(y) * std::cos(p)},
                    std::tan(.5f * key.fov),
                    seconds * scene.wind,
                    0,
                    objects,
                    &pack};
        }

        auto Follow(const Game& game, const Pack& pack, float seconds) -> Frame
        {
            return {game.Eye(), game.Forward(), std::tan(.52f), seconds, 0, game.Snapshot(), &pack};
        }

        void Write(const Image& image, const std::filesystem::path& path)
        {
            std::ofstream file(path, std::ios::binary);
            file.exceptions(std::ios::badbit | std::ios::failbit);
            file << "P6\n" << image.width << ' ' << image.height << "\n255\n";
            std::vector<char> row(std::size_t(image.width) * 3);
            for (unsigned y = 0; y < image.height; ++y)
            {
                for (unsigned x = 0; x < image.width; ++x)
                    std::copy_n(image.rgba.data() + 4 * (y * image.width + x), 3, row.data() + 3 * x);
                file.write(row.data(), std::streamsize(row.size()));
            }
            file.close();
        }

        void Report(const Game& game, unsigned ticks)
        {
            std::cout << game.Summary() << '\n';
            if (ticks == ReplayTicks && !game.Won())
                throw std::runtime_error("Replay missed the survey marker");
        }

        void CheckSubpixel(Renderer& renderer, Frame frame, const Image& reference)
        {
            // Rotate the central ray to the right by a quarter of one output
            // pixel. Keep animation, exposure, pose and projection fixed. Away
            // from the image centre the displacement varies with perspective.
            auto& f = frame.forward;
            const float length = std::hypot(f[0], f[1], f[2]);
            const float horizontal = std::hypot(f[0], f[2]);
            if (horizontal < 1.e-5f)
                throw std::runtime_error("Subpixel probe requires a nonvertical shot");
            const float offset = .5f * frame.tanHalfFov * length / (reference.height * horizontal);
            const float x = f[0];
            f[0] -= f[2] * offset;
            f[2] += x * offset;
            const auto shifted = renderer.Capture(frame, reference.width, reference.height);

            std::array<unsigned, 256> histogram{};
            std::uint64_t sum{};
            unsigned outliers{};
            const auto count = reference.width * reference.height;
            for (std::size_t i = 0; i < reference.rgba.size(); i += 4)
            {
                const auto difference = [&](int c) { return int(shifted.rgba[i + c]) - int(reference.rgba[i + c]); };
                const double change = .2126 * difference(0) + .7152 * difference(1) + .0722 * difference(2);
                const auto delta = unsigned(std::lround(std::abs(change)));
                ++histogram[delta];
                sum += delta;
                if (delta > 32)
                    ++outliers;
            }
            const auto percentile = [&](double p) {
                unsigned accumulated = 0;
                for (unsigned i = 0; i < histogram.size(); ++i)
                    if ((accumulated += histogram[i]) >= std::ceil(p * count))
                        return i;
                return 255u;
            };
            // A comparative measurement, not an acceptance threshold. Real
            // features move too, so this alone cannot prove temporal quality.
            std::cout << "0.25 px centre-ray shift | absolute 8-bit luma delta | mean " << double(sum) / count
                      << ", p95 " << percentile(.95) << ", p99 " << percentile(.99) << ", >32 " << outliers << '/'
                      << count << '\n';
        }

        void Offscreen(Renderer& renderer, const Options& o, const Snapshot& objects, const Pack& pack,
                       const Landscape& scene)
        {
            std::unique_ptr<Game> game;
            const auto steps = o.frames ? o.frames : ReplayTicks;
            if (o.replay)
            {
                game = std::make_unique<Game>(objects, pack, o.scene);
                for (unsigned i = 0; i < steps; ++i)
                    game->Step(ReplayInput(i));
                Report(*game, steps);
            }
            auto frame = game ? Follow(*game, pack, (o.time + float(steps) / 60) * scene.wind)
                              : Shot(o, objects, pack, scene, 0, o.time);
            const auto image = renderer.Capture(frame, o.width, o.height);
            if (o.verify)
            {
                if (renderer.Capture(frame, o.width, o.height).rgba != image.rgba)
                    throw std::runtime_error("Identical Meadow input did not reproduce the image");
                CheckSubpixel(renderer, frame, image);
                frame.seconds += 0.85f;
                const auto moving = renderer.Capture(frame, o.width, o.height);
                unsigned changed = 0;
                for (std::size_t i = 0; i < moving.rgba.size(); i += 4)
                {
                    int delta = 0;
                    for (int j = 0; j < 3; ++j)
                        delta += std::abs(int(moving.rgba[i + j]) - int(image.rgba[i + j]));
                    if (delta > 12)
                        ++changed;
                }
                std::cout << "Identical repeat image, " << changed << " pixels changed with the animation clock\n";
                if (changed < o.width * o.height / 1000)
                    throw std::runtime_error("Meadow animation check failed");
            }
            if (!o.capture.empty())
                Write(image, o.capture);
        }

        void Timings(std::vector<double>& intervals, unsigned width, unsigned height)
        {
            double elapsed = 0;
            for (auto v : intervals)
                elapsed += v;
            std::ranges::sort(intervals);
            const auto percentile = [&](double p) {
                return intervals[std::size_t(std::ceil(intervals.size() * p)) - 1];
            };
            std::cout << "Alder Reach " << width << "x" << height << " | " << Warmup << " warm-up frames, "
                      << intervals.size() << " unpaced Present intervals | " << intervals.size() * 1000 / elapsed
                      << " fps | p50 " << percentile(.50) << " ms, p95 " << percentile(.95) << " ms, p99 "
                      << percentile(.99) << " ms, max " << intervals.back() << " ms\n";
        }

        void Window(G::Device& gpu, Renderer& renderer, const Options& o, const Snapshot& objects, const Pack& pack,
                    const Landscape& scene)
        {
            P::Window::UseMonitorScale();
            P::Window window(o.width, o.height, "Alder Reach");
            const auto native = window.Native();
            const G::NativeWindow handle{native.system == P::WindowSystem::Win32 ? G::WindowSystem::Win32
                                                                                 : G::WindowSystem::Xcb,
                                         native.display, native.window};
            std::unique_ptr<G::Swapchain> chain;
            const auto start = [&] { return std::make_unique<Game>(objects, pack, o.scene); };
            auto game = o.benchmark || !o.shot.empty() ? std::unique_ptr<Game>{} : start();
            std::vector<double> intervals;
            intervals.reserve(o.benchmark);
            unsigned width{}, height{}, presented{}, retries{};
            unsigned limit = o.benchmark ? Warmup + o.benchmark : o.frames;
            if (o.replay && !limit)
                limit = ReplayTicks;
            const auto recover = [&](const G::Error& error) {
                if (error.code != G::ErrorCode::SurfaceChanged || o.benchmark || ++retries > 12)
                    throw std::runtime_error(error.message);
                renderer.Drain();
                chain.reset();
            };

            bool lift{}, jump{}, replayStepped{};
            float dragTurn{}, dragLook{};
            std::string title, notice;
            auto last = Clock::now(), previousPresent = last, noticeEnd = last;
            double remaining = 0, seconds = o.time;
            while (!limit || presented < limit)
            {
                const auto input = window.Poll();
                const auto now = Clock::now();
                const double dt = std::clamp(std::chrono::duration<double>(now - last).count(), 0., .125);
                last = now;
                if (input.quit || input.Pressed(Key::Escape))
                {
                    if (o.benchmark || o.replay)
                        throw std::runtime_error("Run interrupted");
                    break;
                }
                if (!input.width || !input.height)
                {
                    if (o.benchmark)
                        throw std::runtime_error("Benchmark window minimized");
                    std::this_thread::sleep_for(std::chrono::milliseconds(12));
                    continue;
                }
                if (!chain || width != input.width || height != input.height)
                {
                    if (o.benchmark && presented)
                        throw std::runtime_error("Benchmark window resized");
                    renderer.Drain();
                    chain.reset();
                    width = input.width;
                    height = input.height;
                    chain = Require(gpu.CreateSwapchain({handle, width, height, !o.benchmark}));
                }
                auto image = chain->Acquire();
                if (!image)
                {
                    recover(image.error());
                    continue;
                }

                const double progress = o.benchmark && presented >= Warmup
                                            ? double(presented - Warmup) / std::max(1u, o.benchmark - 1)
                                            : 0.;
                if (o.replay)
                {
                    // A lost surface can force a retry of the same simulation tick.
                    if (!replayStepped)
                        game->Step(ReplayInput(presented));
                    replayStepped = true;
                    seconds = o.time + (presented + 1) / 60.;
                }
                else if (o.benchmark)
                {
                    const double duration =
                        scene.camera.Size() ? double(scene.camera[scene.camera.Size() - 1].tick) / 60 : 1;
                    seconds = o.time + progress * duration;
                }
                else if (!game)
                    seconds += dt;
                else if (input.focused)
                {
                    if (input.Pressed(Key::R))
                    {
                        game = start();
                        remaining = 0;
                        dragTurn = dragLook = 0;
                        lift = jump = false;
                    }
                    if (input.Pressed(Key::F5) || input.Pressed(Key::F9))
                    {
                        try
                        {
                            const bool saving = input.Pressed(Key::F5);
                            if (saving)
                                game->Save(o.save);
                            else
                                game->Restore(o.save);
                            notice = saving ? "Saved" : "Restored";
                        }
                        catch (const std::exception& e)
                        {
                            notice = e.what();
                        }
                        noticeEnd = now + std::chrono::seconds(3);
                    }
                    auto controls = ReadInput(input);
                    // Integrate pointer motion once, including sub-tick input
                    // at high display rates. Held arrows apply every tick.
                    if (input.Down(Key::MouseRight))
                    {
                        dragTurn += input.deltaX * .09f;
                        dragLook -= input.deltaY * .13f;
                    }
                    lift |= controls.lift || input.Pressed(Key::E);
                    jump |= controls.jump || input.Pressed(Key::Space) || input.Pressed(Key::J);
                    remaining += dt;
                    while (remaining >= NGIN::World::World::FixedSeconds)
                    {
                        auto tick = controls;
                        tick.turn += std::exchange(dragTurn, 0.f);
                        tick.look += std::exchange(dragLook, 0.f);
                        tick.lift = std::exchange(lift, false);
                        tick.jump = std::exchange(jump, false);
                        game->Step(tick);
                        remaining -= NGIN::World::World::FixedSeconds;
                    }
                    seconds = o.time + game->Snapshot().tick * NGIN::World::World::FixedSeconds;
                }
                else
                {
                    remaining = 0;
                    dragTurn = dragLook = 0;
                    lift = jump = false;
                }

                if (game && !o.replay)
                {
                    auto label = "Alder Reach  |  " + game->Status() + "  |  F5 save   F9 load   R restart";
                    if (now < noticeEnd)
                        label += "  |  " + notice;
                    if (title != label)
                    {
                        window.SetTitle(label.c_str());
                        title = std::move(label);
                    }
                }
                const auto frame = game ? Follow(*game, pack, float(seconds) * scene.wind)
                                        : Shot(o, objects, pack, scene, progress, float(seconds));
                renderer.Present(frame, *image);
                if (auto shown = chain->Present(); !shown)
                {
                    recover(shown.error());
                    continue;
                }
                const auto completed = Clock::now();
                if (o.benchmark && presented >= Warmup)
                    intervals.push_back(std::chrono::duration<double, std::milli>(completed - previousPresent).count());
                previousPresent = completed;
                ++presented;
                retries = 0;
                replayStepped = false;
            }
            renderer.Drain();
            if (o.benchmark)
                Timings(intervals, width, height);
            if (o.replay)
                Report(*game, presented);
        }
    } // namespace

    int Player(int argc, char** argv, const std::filesystem::path& directory, const Snapshot& snapshot,
               const Pack& pack, const Landscape& landscape)
    {
        const auto options = Parse(argc, argv, directory);
        auto gpu = Device(options);
        std::cout << "Alder Reach | " << gpu->Info().adapter << " | "
                  << (gpu->Info().api == G::Api::Vulkan ? "Vulkan" : "D3D12") << " | " << snapshot.objects.Size()
                  << " instances\n";
        Renderer renderer(*gpu, options.shadow, options.supersample);
        renderer.Load(LoadGeometry(directory / "trees.bin"));
        if (options.device.presentation)
            Window(*gpu, renderer, options, snapshot, pack, landscape);
        else
            Offscreen(renderer, options, snapshot, pack, landscape);
        return 0;
    }
} // namespace Meadow
