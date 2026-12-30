#include "RunRecord.hpp"
#include "Ambience.hpp"
#include "Game.hpp"
#include "Mesh.hpp"
#include <NGIN/Renderer/Woodland/Renderer.hpp>

#include <NGIN/Platform/Window.hpp>
#include <NGIN/Renderer/FrameHud.hpp>
#include <NGIN/Time/MonotonicClock.hpp>
#include <NGIN/Graphics/Backend/Vulkan.hpp>
#ifdef NGIN_GRAPHICS_OPENGL
#include <NGIN/Graphics/Backend/OpenGL.hpp>
#include <unistd.h>
#endif
#ifdef _WIN32
#include <NGIN/Graphics/Backend/D3D12.hpp>
#endif

#include <charconv>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <optional>
#include <thread>

#include "Soak.hpp"

namespace Forest
{
    inline auto DiagnosticCameras() -> std::array<Diagnostics::Camera, Diagnostics::Shots.size()>
    {
        // Anchor to the unedited landscape. A sculpting change in a candidate
        // scene must move the ground, never the reference eye.
        const auto raised = [](float x, float z, float offset) {
            return Vec3{x, Height(x, z, {}) + offset, z};
        };
        const auto maple = raised(Trail(-3.f) + 3.3f, -3.f, 1.52f);
        return {{
            {maple + Vec3{-1.14f,-.2f,-1.15f}, {.87f,.095f,1}, .43f, .8f, .14f},
            {maple + Vec3{-.42f,.08f,2.38f}, {-.37f,.54f,-.82f}, .48f, .3f, .28f},
            {raised(144,-109,1.65f), {1,-.07f,0}, .59f, .81f, .84f},
            {{-.46f,2.33f,-16.4f}, {.15f,1.56f,-1}, .65f, .62f, .24f},
            {raised(-291,74,15.8f), {.965f,-.21f,-.257f}, .55f, .85f, 2.4f}
        }};
    }


    namespace
    {
        struct Options
        {
            unsigned width = 1280, height = 720, shadow = 2048, frames = 0, benchmark = 0, trailStep = 0;
            bool validation{}, software{}, verify{}, voxel{}, clean{}, dusk{}, stillAir{}, trace{}, expedition{}, mute{};
            const char *capture = nullptr, *record = nullptr, *scene = nullptr;
            std::span<char *const> arguments;
            bool explicitApi{};
            bool paced{}, stationary{}, freezeStream{}, serialStream{}, disableCull{};
            bool mesh{}, indexed{}, gpuTimings{}, hiz{}, cameraRoute{}, taa{}, probes{}, noProbes{}, hdr{};
            auto Bake(bool blocks) const -> bool { return probes || !(blocks || noProbes); }
            const char *sequence = nullptr;
            unsigned lookout{}, soakSeconds{}, memoryMiB{};
            const char *soakLog = nullptr, *diagnostics = nullptr;
#ifdef _WIN32
            G::Api api = G::Api::D3D12;
#else
            G::Api api = G::Api::Vulkan;
#endif
        };

        auto Parse(int argc, char **argv) -> Options
        {
            Options o;
            o.arguments = {argv, std::size_t(argc)};
            for (int i = 1; i < argc; ++i)
            {
                const std::string_view flag(argv[i]);
                const auto next = [&] {
                    if (++i >= argc) throw std::runtime_error("Missing option value");
                    return argv[i];
                };
                const auto number = [&](unsigned low, unsigned high) {
                    const std::string_view text(next());
                    const auto end = text.data() + text.size();
                    unsigned n = 0;
                    const auto result = std::from_chars(text.data(), end, n);
                    if (result.ec != std::errc{} || result.ptr != end || n < low || n > high)
                        throw std::runtime_error("Invalid value for " + std::string(flag));
                    return n;
                };
                if (flag == "--width")
                    o.width = number(320, 8192);
                else if (flag == "--height")
                    o.height = number(240, 8192);
                else if (flag == "--shadow-size")
                    o.shadow = number(256, 4096);
                else if (flag == "--frames")
                    o.frames = number(1, 1000000);
                else if (flag == "--benchmark")
                    o.benchmark = number(1, 1000000);
                else if (flag == "--paced")
                    o.paced = true;
                else if (flag == "--stationary")
                    o.stationary = true;
                else if (flag == "--freeze-stream")
                    o.freezeStream = true;
                else if (flag == "--serial-stream")
                    o.serialStream = true;
                else if (flag == "--no-cull")
                    o.disableCull = true;
                else if (flag == "--soak-seconds")
                    o.soakSeconds = number(1, 86400);
                else if (flag == "--memory-mib")
                    o.memoryMiB = number(1, 6144);
                else if (flag == "--soak-log")
                    o.soakLog = next();
                else if (flag == "--record")
                    o.record = next();
                else if (flag == "--trace")
                    o.trace = true;
                else if (flag == "--gpu-timings")
                    o.gpuTimings = true;
                else if (flag == "--diagnostics")
                    o.diagnostics = next();
                else if (flag == "--capture")
                    o.capture = next();
                else if (flag == "--sequence")
                    o.sequence = next();
                else if (flag == "--camera-route")
                    o.cameraRoute = true;
                else if (flag == "--trail-step")
                    o.trailStep = number(1, 5184000);
                else if (flag == "--expedition")
                    o.expedition = true;
                else if (flag == "--lookout")
                    o.lookout = number(3, 7);
                else if (flag == "--mesh")
                    o.mesh = true;
                else if (flag == "--hiz")
                    o.hiz = true;
                else if (flag == "--taa")
                    o.taa = true;
                else if (flag == "--probes")
                    o.probes = true;
                else if (flag == "--no-probes")
                    o.noProbes = true;
                else if (flag == "--hdr")
                    o.hdr = true;
                else if (flag == "--indexed")
                    o.indexed = true;
                else if (flag == "--scene")
                    o.scene = next();
                else if (flag == "--allow-software")
                    o.software = true;
                else if (flag == "--validation")
                    o.validation = true;
                else if (flag == "--verify")
                    o.verify = true;
                else if (flag == "--voxel")
                    o.voxel = true;
                else if (flag == "--no-hud")
                    o.clean = true;
                else if (flag == "--still-air")
                    o.stillAir = true;
                else if (flag == "--mute")
                    o.mute = true;
                else if (flag == "--dusk")
                    o.dusk = true;
                else if (flag == "--vulkan" || flag == "--d3d12" || flag == "--opengl")
                {
                    if (o.explicitApi) throw std::runtime_error("Choose one graphics API");
                    o.explicitApi = true;
                    o.api = flag == "--vulkan" ? G::Api::Vulkan : flag == "--opengl" ? G::Api::OpenGL : G::Api::D3D12;
                }
                else if (flag == "--help")
                {
                    std::cout << "Briar | Engine.Forest [--vulkan | --d3d12 | --opengl] [--validation] [--allow-software]\n"
                                 "  [--mesh | --indexed] select the canopy geometry path. [--hiz] enable current-frame occlusion.\n"
                                 "  [--taa] enable temporal antialiasing with wind and camera motion.\n"
                                 "  [--probes | --no-probes] bake diffuse bounce. Defaults on in forest, off in voxels.\n"
                                 "  [--hdr] request a linear scRGB swapchain or check float readback with --verify.\n"
                                 "  [--mute] start without forest sound. M toggles ambience in interactive play.\n"
                                 "  [--scene briar.scene.json] [--voxel] [--dusk] [--still-air] [--no-hud] [--width N] [--height N] [--shadow-size N]\n"
                                 "  [--frames N | --benchmark N [--record run.json [--trace] [--gpu-timings]] | --capture image.ppm [--trail-step N] | --verify]\n"
                                 "  [--diagnostics DIR] export temporal forest review buffers offscreen.\n"
                                 "  Benchmark comparisons [--paced] [--no-cull] [--serial-stream] [--stationary [--freeze-stream]]\n"
                                 "  [--soak-seconds N --memory-mib N --soak-log file.csv] stress rapid reversals.\n"
                                 "  [--expedition] fly the long forest transect during capture or benchmark.\n"
                                 "  [--lookout 3..7] explore a wilderness location. R returns to the trail.\n"
                                 "  [--camera-route] follow the scene camera track. [--sequence DIR --frames N] export at 20 fps.\n"
                                 "WASD move, left drag look, Tab field guide, Escape exit.\n";
                    std::exit(0);
                }
                else
                    throw std::runtime_error("Unknown flag " + std::string(flag));
            }
            if (o.soakSeconds || o.memoryMiB || o.soakLog)
            {
                if (!o.soakSeconds || !o.memoryMiB || !o.soakLog || o.cameraRoute || o.voxel || o.expedition || o.lookout)
                    throw std::runtime_error("Forest soak requires duration, memory cap and log, and its own route");
                o.clean = true;
            }
            if (o.diagnostics && (o.voxel || o.sequence || o.expedition || o.cameraRoute || o.lookout || o.trailStep || o.hdr))
                throw std::runtime_error("--diagnostics requires the default forest camera and SDR presentation");
            if (bool(o.diagnostics) + bool(o.soakSeconds) + o.verify + bool(o.capture) + bool(o.frames) + bool(o.benchmark) > 1)
                throw std::runtime_error("Choose one output mode");
            if ((o.paced || o.disableCull || o.serialStream || o.freezeStream || o.stationary) && !o.benchmark)
                throw std::runtime_error("Comparison options require --benchmark");
            if ((o.freezeStream && !o.stationary) || (o.stationary && (o.cameraRoute || o.expedition)) ||
                (o.voxel && (o.serialStream || o.stationary)) || (o.disableCull && (o.mesh || o.hiz)))
                throw std::runtime_error("Invalid comparison route or rendering path");
            if (o.record && !o.benchmark) throw std::runtime_error("--record requires --benchmark");
            if (o.trace && !o.record) throw std::runtime_error("--trace requires --record");
            if (o.gpuTimings && !o.record) throw std::runtime_error("--gpu-timings requires --record");
            if (o.trailStep && !o.capture) throw std::runtime_error("--trail-step requires --capture");
            if (o.mesh && o.indexed) throw std::runtime_error("Choose one geometry path");
            if (o.probes && o.noProbes) throw std::runtime_error("Choose one indirect lighting path");
            if (o.hdr && (o.capture || o.sequence)) throw std::runtime_error("PPM export is SDR only");
            if (o.expedition && (o.voxel || !(o.capture || o.benchmark)))
                throw std::runtime_error("--expedition requires forest capture or benchmark");
            if (o.expedition) o.clean = true;
            if (o.lookout && (o.voxel || o.expedition || o.cameraRoute || o.trailStep || o.benchmark || o.verify))
                throw std::runtime_error("--lookout requires free forest exploration or capture");
            if (o.cameraRoute && (o.voxel || o.expedition || o.verify))
                throw std::runtime_error("--camera-route requires the forest and a single camera source");
            if (!o.cameraRoute && o.trailStep > 100000)
                throw std::runtime_error("Gameplay captures support up to 100000 steps");
            if (o.sequence && (!o.cameraRoute || !o.frames))
                throw std::runtime_error("--sequence requires --camera-route and --frames");
            if (o.cameraRoute) o.clean = true;
            return o;
        }

        auto ApiName(G::Api api) -> const char *
        {
            switch (api)
            {
            case G::Api::D3D12: return "D3D12";
            case G::Api::Vulkan: return "Vulkan";
            case G::Api::OpenGL: return "OpenGL";
            }
            throw std::runtime_error("Unknown graphics API");
        }

        auto CreateDevice(const Options &o, G::DeviceDesc desc) -> std::unique_ptr<G::Device>
        {
#ifdef NGIN_GRAPHICS_OPENGL
            const bool wsl = access("/dev/dxg", F_OK) == 0;
            if (o.api == G::Api::OpenGL || (!o.explicitApi && wsl))
            {
                // Pick Mesa's D3D12 driver before GLX loads Gallium. Respect
                // explicit driver choices and leave the parent shell alone.
                if (wsl && !std::getenv("LIBGL_ALWAYS_SOFTWARE") && !std::getenv("MESA_LOADER_DRIVER_OVERRIDE"))
                    setenv("GALLIUM_DRIVER", "d3d12", 0);
                if (o.explicitApi) return Require(G::OpenGL::CreateDevice(desc));

                // Prefer native hardware, then translated hardware. Only allow
                // a software Vulkan adapter after both hardware paths fail.
                auto hardware = desc;
                hardware.allowSoftware = false;
                auto vk = G::Vulkan::CreateDevice(hardware);
                if (vk) return std::move(*vk);
                auto gl = G::OpenGL::CreateDevice(hardware);
                if (gl) return std::move(*gl);
                const auto failure = "WSL hardware unavailable. Vulkan: " + vk.error().message +
                                     ". OpenGL: " + gl.error().message;
                if (!desc.allowSoftware) throw std::runtime_error(failure);
                std::cerr << failure << '\n';
            }
#endif
            if (o.api == G::Api::Vulkan) return Require(G::Vulkan::CreateDevice(desc));
#ifdef _WIN32
            if (o.api == G::Api::D3D12) return Require(G::D3D12::CreateDevice(desc));
#endif
            throw std::runtime_error(std::string(ApiName(o.api)) + " is unavailable in this build");
        }

        void Write(const Image &image, const char *path)
        {
            std::ofstream out(path, std::ios::binary);
            if (!out) throw std::runtime_error("Cannot open capture file");
            out << "P6\n" << image.width << ' ' << image.height << "\n255\n";
            NGIN::Containers::Vector<unsigned char> row;
            row.Reserve(3 * image.width);
            for (unsigned y = 0; y < image.height; ++y)
            {
                row.Clear();
                for (unsigned x = 0; x < image.width; ++x)
                    for (unsigned i = 0; i < 3; ++i)
                        row.PushBack(image.rgba[(y * image.width + x) * 4 + i]);
                out.write(reinterpret_cast<const char *>(row.data()), row.Size());
            }
            out.close();
            if (!out) throw std::runtime_error("Capture write failed");
            std::cout << path << " with " << image.visibleGroups << " submitted packets, " << image.hiddenGroups
                      << " clusters rejected by Hi-Z\n";
        }

        auto Changed(const Image &a, const Image &b) -> unsigned
        {
            unsigned changed = 0;
            for (size_t i = 0; i < a.rgba.Size(); i += 4)
            {
                int difference = 0;
                for (auto channel : {0, 1, 2})
                    difference += std::abs(int(a.rgba[i + channel]) - b.rgba[i + channel]);
                if (difference > 20) ++changed;
            }
            return changed;
        }

        void Verify(Renderer &renderer, Game &game, const Options &o)
        {
            const auto reference = [&](const Frame& frame) {
                renderer.ResetHistory();
                return renderer.Capture(frame, o.width, o.height);
            };
            const auto render = [&] { return reference(game.Extract(o.width, o.height)); };
            const auto press = [&](P::Key key) {
                P::InputFrame input;
                input.Set(key, true);
                if (game.Update(input, 0))
                    renderer.Load(Mesh(game.World(), game.Voxel(), game.Landmarks()), o.Bake(game.Voxel()));
            };
            const auto initial = render();
            if (o.Bake(game.Voxel()))
            {
                auto unlit = game.Extract(o.width, o.height);
                unlit.indirect = false;
                const auto changed = Changed(initial, reference(unlit));
                std::cout << "Indirect lighting changed " << changed << " pixels\n";
                if (changed < o.width * o.height / 100)
                    throw std::runtime_error("Light probes did not affect the rendered terrain");
            }
            if (o.taa)
            {
                if (o.Bake(game.Voxel())) render();
                auto frame = game.Extract(o.width, o.height);
                const auto second = renderer.Capture(frame, o.width, o.height);
                const auto jitter = Changed(initial, second);
                // Repeat the exact sample after a full jitter cycle. If a
                // depth mismatch rejects every history tap, these match.
                for (unsigned i = 0; i < 7; ++i) renderer.Capture(frame, o.width, o.height);
                const auto accumulated = Changed(second, renderer.Capture(frame, o.width, o.height));
                frame.eye.x += 3;
                const auto cut = renderer.Capture(frame, o.width, o.height);
                const auto cutError = Changed(cut, reference(frame));
                const auto resetError = Changed(initial, render());
                std::cout << "Temporal jitter changed " << jitter << " pixels, accumulation " << accumulated
                          << ", cut error " << cutError
                          << ", reset error " << resetError << '\n';
                const auto threshold = o.width * o.height / 1000;
                if (jitter < threshold || accumulated < threshold || cutError > threshold || resetError > threshold)
                    throw std::runtime_error("Temporal history or camera-cut handling failed");
            }
            if (!game.Voxel())
            {
                // Change only wind. Throwing a projectile or changing HUD
                // elements must not mask a broken foliage animation.
                auto gust = game.Extract(o.width, o.height);
                gust.wind = 1 - gust.wind;
                const auto wind = Changed(initial, reference(gust));
                if (wind < o.width * o.height / 1000)
                    throw std::runtime_error("Wind did not move the grove");
                gust.wind = 2;
                gust.seconds = 8.37f;
                gust.forward = Unit({.84f, -.32f, -.68f});
                const auto turned = reference(gust);
                gust.culling = false;
                const auto difference = Changed(turned, reference(gust));
                if (difference > o.width * o.height / 1000)
                    throw std::runtime_error("Caster or camera culling lost moving foliage after a cut");
            }
            auto full = game.Extract(o.width, o.height);
            full.culling = false;
            const auto cullError = Changed(initial, reference(full));
            if (!game.Voxel())
            {
                auto lamp = game.Extract(o.width,o.height);
                lamp.lamps = {};
                const auto unlit = reference(lamp);
                const LanternLight light{lamp.eye + lamp.forward * 1.98f, {1,1,1}};
                lamp.lamps.front() = light;
                const auto first = reference(lamp);
                lamp.lamps.front() = {};
                lamp.lamps.back() = light;
                const auto last = reference(lamp);
                const auto error = Changed(first,last);
                const auto lit = Changed(unlit,last);
                std::cout << "Cluster light 32 changed " << lit << " pixels, light 1 difference " << error << '\n';
                if (!lit || error > o.width*o.height/1000)
                    throw std::runtime_error("Light grid lost a lantern or changed its influence");
            }
            if (!game.Voxel() && !o.taa && !o.hiz && !o.mesh)
            {
                // Force two independent cold populations, so the second view
                // cannot pass merely because its replacement jobs are late.
                auto edge = game.Extract(o.width, o.height);
                edge.wind = 0;
                edge.eye = {143.9999f, game.World().Ground(144, -109) + 1.65f, -109};
                edge.forward = Unit({1, -.07f, 0});
                edge.sprites = {};
                edge.hud = {};
                const auto left = reference(edge);
                render();
                edge.eye.x = 144.0001f;
                const auto right = reference(edge);
                const auto delta = Changed(left, right);
                std::cout << "Cold 0.2 mm cell crossing changed " << delta << " pixels\n";
                if (!left.visibleGroups || !right.visibleGroups || delta > o.width * o.height / 100)
                    throw std::runtime_error("Abrupt foliage transition across a stream boundary");
            }
            press(P::Key::C);
            const auto shadow = Changed(initial, render());
            press(P::Key::C);
            press(P::Key::Enter);
            for (int i = 0; i < 10; ++i)
                game.Update({}, .05f);
            const auto motion = Changed(initial, render());
            press(P::Key::V);
            const auto other = render();
            const auto world = Changed(initial, other);
            auto otherFull = game.Extract(o.width, o.height);
            otherFull.culling = false;
            const auto otherError = Changed(other, reference(otherFull));
            if (!game.Voxel()) press(P::Key::V);
            P::InputFrame look;
            look.dragY = 138;
            game.Update(look, 0);
            const auto before = render();
            press(P::Key::B);
            const auto edited = Changed(before, render());
            press(P::Key::Z);
            const auto restored = Changed(before, render());
            std::cout << "Voxel edit changed " << edited << " pixels, undo difference " << restored << '\n';
            std::cout << "Visible clusters " << initial.visibleGroups << " and " << other.visibleGroups
                      << ", changed pixels from shadows " << shadow << ", motion " << motion << ", world " << world
                      << '\n';
            std::cout << "Pixels differing from full geometry " << cullError << " and " << otherError << '\n';
            if (o.hiz)
            {
                std::cout << "Hi-Z rejected " << initial.hiddenGroups << " and " << other.hiddenGroups << " clusters\n";
                if (!initial.hiddenGroups && !other.hiddenGroups)
                    throw std::runtime_error("Hi-Z rejected no hidden geometry in either scene");
            }
            const auto count = o.width * o.height;
            // Atomic compaction may reorder coplanar faces at shared edges.
            if (!edited || restored > count / 1000)
                throw std::runtime_error("Voxel edit or undo did not reach the GPU");
            if (cullError > count / 1000 || otherError > count / 1000)
                throw std::runtime_error("Culled frame differs from full geometry");
            if (!initial.visibleGroups || !other.visibleGroups || shadow < count / 100 || motion < count / 1000 ||
                world < count / 3)
                throw std::runtime_error("Forest rendering verification failed");
        }

        auto Expedition(Game &game, unsigned width, unsigned height, unsigned step, bool reverse = false) -> Frame
        {
            // A 900 m out-and-back transect. At 60 Hz the camera covers 90 m/s
            // and changes direction abruptly at each end. Keep simulation time
            // deterministic and omit trail-only sprites and objective lights.
            auto frame = game.Extract(width, height);
            const auto phase = step % 96;
            const auto leg = reverse ? (phase < 48 ? 260 + phase : 940 - (96 - phase)) : step % 1200;
            const auto x = -450.f + 1.5f * float(leg <= 600 ? leg : 1200 - leg);
            const auto direction = leg < 600 ? 1.f : -1.f;
            const auto z = -112.f + 21.f * std::sin(x * .011f);
            const auto altitude = 20.5f + 3.f * std::sin(x * .026f);
            frame.eye = {x, game.World().Ground(x, z) + altitude, z};
            frame.forward = Unit({direction, -.083f - .031f * altitude, direction * .231f * std::cos(x * .011f)});
            frame.seconds = float(step) / 60;
            frame.amber = {};
            frame.lamps = {};
            frame.hud = {};
            frame.sprites = {};
            return frame;
        }

        void Show(Renderer &renderer, Game &game, G::Device &device, const Options &o, NGIN::UInt64 start)
        {
            using Clock = std::chrono::steady_clock;
            P::Window window(o.width, o.height, "Briar | NGIN Engine");
            const auto native = window.Native();
            G::NativeWindow handle{native.system == P::WindowSystem::Win32 ? G::WindowSystem::Win32
                                                                           : G::WindowSystem::Xcb,
                                   native.display, native.window};
            std::unique_ptr<G::Swapchain> chain;
            bool scRgb = o.hdr;
            unsigned width = 0, height = 0, retries = 0, frames = 0, interval = 0;
            auto last = Clock::now(), report = last;
            constexpr unsigned warmup = 30;
            const auto limit = o.benchmark ? warmup + o.benchmark : o.frames;
            bool muted = o.mute;
            std::optional<Ambience> ambience;
            std::optional<Soak> soak;
            if (o.soakSeconds) soak.emplace(o.soakSeconds, o.memoryMiB, o.soakLog);
            using NGIN::Renderer::StatsView;
            NGIN::Renderer::FrameHud hud(device, o.benchmark || soak || o.clean ? StatsView::Off : StatsView::Compact);
            bool active{};
            unsigned settle = 0;
            if (!limit && !soak && game.Landmarks()) ambience.emplace(*game.Landmarks());
            NGIN::Containers::Vector<double> intervals;
            intervals.Reserve(o.benchmark);
            NGIN::Containers::Vector<HostInterval> trace;
            if (o.trace) trace.Reserve(o.benchmark);
            NGIN::Containers::Vector<PassCost> gpu;
            FrameClock gpuFrames;
            if (o.gpuTimings) gpuFrames.milliseconds.Reserve(o.benchmark);
            std::uint64_t firstPresentNs{}, peakWorkingSet{}, peakLocalUsage{}, minimumBudget{};
            const auto collect = [&] {
                for (auto& sample : Require(device.DrainGpuTimings()))
                {
                    gpuFrames.Observe(sample, device.Info().queues[0]);
                    auto match = std::find_if(gpu.begin(), gpu.end(), [&](const PassCost& pass) {
                        return pass.label == sample.label && pass.queue == sample.point.queue;
                    });
                    if (match == gpu.end())
                    {
                        gpu.PushBack({std::move(sample.label), sample.point.queue});
                        match = gpu.end() - 1;
                    }
                    ++match->samples;
                    match->totalNs += sample.nanoseconds;
                    match->peakNs = std::max(match->peakNs, sample.nanoseconds);
                }
            };
            const auto nanoseconds = [] { return NGIN::Time::MonotonicClock::Now().ToNanoseconds(); };
            NGIN::UInt64 previous = 0;
            double cameraTick = 0;
            while (!limit || frames < limit)
            {
                const auto input = window.Poll();
                if (input.quit || input.Pressed(P::Key::Escape)) break;
                if (input.Pressed(P::Key::M)) muted = !muted;
                if (!o.benchmark && !soak && input.Pressed(P::Key::F3)) hud.Cycle();
                const auto now = Clock::now();
                const auto dt = std::chrono::duration<float>(now - last).count();
                last = now;
                if (o.benchmark && frames && (width != input.width || height != input.height))
                    throw std::runtime_error("Window extent changed during benchmark");
                if (!input.width || !input.height)
                {
                    hud.Reset();
                    if (ambience) ambience->Silence();
                    std::this_thread::sleep_for(std::chrono::milliseconds(16));
                    continue;
                }
                if (!chain || input.width != width || input.height != height)
                {
                    hud.Reset();
                    renderer.Drain();
                    chain.reset();
                    width = input.width;
                    height = input.height;
                    auto result = device.CreateSwapchain({handle, width, height, !o.benchmark || o.paced, scRgb});
                    if (!result && scRgb && result.error().code == G::ErrorCode::Unsupported)
                    {
                        std::cout << "HDR unavailable (" << result.error().message << "), using SDR\n";
                        scRgb = false;
                        result = device.CreateSwapchain({handle, width, height, !o.benchmark || o.paced});
                    }
                    chain = Require(std::move(result));
                }
                const bool reload = !soak && !o.benchmark && !o.cameraRoute && game.Update(input, dt);
                if (active != (input.focused && !game.Paused()) || reload) hud.Reset();
                active = input.focused && !game.Paused();
                const bool listen = !muted && input.focused && !game.Paused() && !game.Voxel();
                if (ambience && !listen) ambience->Silence();
                if (reload)
                    renderer.Load(Mesh(game.World(), game.Voxel(), game.Landmarks()), o.Bake(game.Voxel()));
                const auto changed = [&](const G::Error &error) {
                    if (error.code != G::ErrorCode::SurfaceChanged) return false;
                    if (o.benchmark && frames) throw std::runtime_error("Surface changed during benchmark");
                    if (++retries > 12) throw std::runtime_error("Swapchain failed to stabilize");
                    renderer.Drain();
                    chain.reset();
                    return true;
                };
                auto acquired = chain->Acquire();
                if (!acquired && (acquired.error().code == G::ErrorCode::Timeout || changed(acquired.error())))
                    continue;
                const auto image = Require(std::move(acquired));
                if (scRgb && image.desc.format != G::Format::RGBA16Float)
                    throw std::runtime_error("HDR swapchain did not provide linear scRGB");
                if (scRgb && !frames) std::cout << "HDR active, linear scRGB\n";
                const auto afterAcquire = o.trace ? nanoseconds() : 0;
                if (o.benchmark && (image.desc.width != o.width || image.desc.height != o.height))
                    throw std::runtime_error("Benchmark requires the requested drawable extent, got " +
                                             std::to_string(image.desc.width) + "x" + std::to_string(image.desc.height));
                if (o.freezeStream && frames == warmup) renderer.FreezeStream();
                if (o.gpuTimings && frames == warmup) Require(device.SetGpuTiming(true));
                // Drain well before the device's 2,048-sample ring can wrap.
                if (o.gpuTimings && frames > warmup && (frames - warmup) % 64 == 0) collect();
                if (o.benchmark && !o.expedition && !o.cameraRoute && !o.stationary) game.Update(game.TrailInput(), 1.f / 60);
                if (o.cameraRoute && frames)
                {
                    if (o.benchmark || o.frames) cameraTick = frames;
                    else if (input.Pressed(P::Key::R)) cameraTick = 0;
                    else cameraTick += std::min(dt, .1f) * 60;
                }
                auto frame = soak ? Expedition(game, width, height, frames + 1 - settle, true)
                                 : o.expedition ? Expedition(game, width, height, frames + 1)
                                 : o.cameraRoute ? game.Camera(width, height, cameraTick)
                                                 : game.Extract(image.desc.width, image.desc.height);
                if (o.stationary) frame.seconds = float(frames) / 60;
                if (o.disableCull) frame.culling = false;
                if (ambience && listen) ambience->Listen(frame);
                renderer.Present(frame, image);
                hud.Draw(image);
                const auto beforePresent = o.trace ? nanoseconds() : 0;
                auto presented = chain->Present();
                if (!presented && changed(presented.error())) continue;
                Require(presented);
                if (!o.benchmark && !soak) hud.Presented();
                retries = 0;
                ++frames;
                if (soak)
                {
                    if (soak->Sample(frames, device.Budget(), renderer.Resident()))
                    {
                        if (!renderer.Resident().pending) break;
                        if (++settle > 240) throw std::runtime_error("Streaming failed to settle");
                    }
                    std::this_thread::sleep_until(now + std::chrono::milliseconds(50));
                }
                if (o.benchmark)
                {
                    const auto stamp = nanoseconds();
                    if (frames == 1) firstPresentNs = stamp - start;
                    if (o.record && (frames == 1 || frames % 120 == 0 || frames == limit))
                    {
                        peakWorkingSet = std::max(peakWorkingSet, WorkingSetBytes());
                        const auto budget = device.Budget();
                        if (budget.available)
                        {
                            peakLocalUsage = std::max(peakLocalUsage, budget.usage);
                            minimumBudget = minimumBudget ? std::min(budget.budget, minimumBudget) : budget.budget;
                        }
                    }
                    if (frames > warmup)
                    {
                        intervals.PushBack(double(stamp - previous) / 1e6);
                        if (o.trace)
                            trace.PushBack(HostInterval{afterAcquire - previous, beforePresent - afterAcquire,
                                                        stamp - beforePresent});
                    }
                    previous = stamp;
                    continue;
                }
                ++interval;
                const auto elapsed = std::chrono::duration<float>(now - report).count();
                if (elapsed >= 1)
                {
                    const auto title = std::string("Briar  |  NGIN Engine  |  ") + (game.Voxel() ? "Voxel" : "Forest") +
                                       "  |  " + std::to_string(std::lround(interval / elapsed)) +
                                       (o.hiz ? " fps  |  Hi-Z " + std::to_string(renderer.PyramidBytes() / 1024) + " KiB" : " fps") +
                                       "  |  Tab for controls";
                    window.SetTitle(title.c_str());
                    interval = 0;
                    report = now;
                }
            }
            renderer.Drain();
            if (soak) soak->Sample(frames, device.Budget(), renderer.Resident(), true);
            if (o.benchmark)
            {
                if (intervals.Size() != o.benchmark) throw std::runtime_error("Benchmark interrupted");
                if (o.gpuTimings)
                {
                    Require(device.SetGpuTiming(false));
                    collect();
                    const auto complete = std::find_if(gpu.begin(), gpu.end(), [&](const PassCost& pass) {
                        return pass.label == "Grove" && pass.samples == o.benchmark;
                    });
                    if (complete == gpu.end() || !gpuFrames.Complete(o.benchmark)) throw std::runtime_error("Incomplete GPU timing capture");
                }
                const auto stats = Summarize(intervals);
                const auto &info = device.Info();
                if (o.trace)
                    WriteTrace(std::string(o.record) + ".csv", {trace.data(), trace.Size()},
                               {gpuFrames.milliseconds.data(), gpuFrames.milliseconds.Size()});
                const auto graphicsP95 = o.gpuTimings ? Summarize(gpuFrames.milliseconds).p95 : 0;
                if (o.record)
                    WriteRunRecord(o.record, {ApiName(info.api), info, device.Budget(),
                                              width, height, o.shadow, o.voxel, !o.stillAir && !o.voxel,
                                              o.dusk, !o.clean, o.validation, warmup, o.benchmark, stats, o.arguments, o.trace,
                                              o.expedition, renderer.Resident(), renderer.MeshPath(),
                                              {gpu.data(), gpu.Size()}, renderer.PyramidBytes(), o.cameraRoute,
                                              renderer.TemporalBytes(), renderer.ProbeBytes(), renderer.ProbeBakeNs(),
                                              scRgb, o.paced, o.stationary, o.freezeStream,
                                              o.disableCull, firstPresentNs, peakWorkingSet, peakLocalUsage,
                                              minimumBudget, graphicsP95});
                std::cout << (o.stationary ? "Stationary" : o.expedition ? "Expedition" : o.cameraRoute ? "Camera" : "Trail") << " benchmark | " << ApiName(info.api)
                          << " | " << (o.voxel ? "voxel" : "forest") << " | " << width << "x" << height
                          << " | wind " << (!o.stillAir && !o.voxel ? "on" : "off")
                          << " | light " << (o.dusk ? "dusk" : "day") << (o.clean ? " | no HUD" : " | HUD")
                          << (o.validation ? " | validation" : "") << " | shadow " << o.shadow
                          << " | " << warmup << " warmup | " << o.benchmark
                          << " samples | " << stats.fps << " fps | present intervals (ms) p50 " << stats.p50
                          << " p95 " << stats.p95 << " p99 " << stats.p99 << " worst " << stats.worst << '\n';
            }
            std::cout << frames << " frames presented\n";
        }
    }

    auto Run(int argc, char **argv) -> int
    {
        const auto start = NGIN::Time::MonotonicClock::Now().ToNanoseconds();
        const auto o = Parse(argc, argv);
        G::DeviceDesc desc{
            .validation = o.validation, .allowSoftware = o.software, .presentation = !o.verify && !o.capture && !o.sequence && !o.diagnostics};
        auto device = CreateDevice(o, desc);
        const auto &info = device->Info();
        std::cout << "Briar | " << ApiName(info.api) << " | " << info.adapter << " | " << info.driver << '\n';
        if (info.software) std::cerr << "Warning: software rendering on the CPU. Expect low frame rates.\n";
        const auto binary = std::filesystem::path(argv[0]).parent_path();
        const auto staged = (binary.filename() == "bin" ? binary.parent_path() : binary) / "briar.scene.json";
        const Route route(o.scene ? o.scene : staged.string().c_str());
        Game game(o.voxel, &route);
        P::InputFrame settings;
        settings.Set(P::Key::H, o.clean);
        settings.Set(P::Key::N, o.dusk);
        settings.Set(P::Key::G, o.stillAir);
        if (o.lookout) settings.Set(P::Key(int(P::Key::Digit3) + o.lookout - 3), true);
        game.Update(settings, 0);
        for (unsigned i = 0; !o.expedition && !o.cameraRoute && i < o.trailStep; ++i)
            game.Update(game.TrailInput(), 1.f / 60);
        Renderer renderer(*device, o.shadow, o.mesh, o.hiz, o.taa || o.diagnostics, bool(o.diagnostics));
        if (o.serialStream) renderer.SetStreamWorkers(1);
        renderer.Load(Mesh(game.World(), game.Voxel(), game.Landmarks(), Mesh::Part::World, bool(o.diagnostics)),
                      o.Bake(game.Voxel()), o.cameraRoute && !o.capture ? game.FirstCameraCut() : std::nullopt);
        if (o.diagnostics)
            renderer.WriteDiagnostics(game.Extract(o.width, o.height), o.width, o.height, o.diagnostics, DiagnosticCameras());
        else if (o.verify)
        {
            if (o.hdr) renderer.VerifyHdr(game.Extract(o.width, o.height), o.width, o.height);
            Verify(renderer, game, o);
        }
        else if (o.capture)
        {
            if (o.taa)
                for (unsigned back = 8; back > 0; --back)
                {
                    if ((o.cameraRoute || o.expedition) && back > o.trailStep) continue;
                    const auto frame = o.cameraRoute ? game.Camera(o.width, o.height, o.trailStep - back)
                                       : o.expedition ? Expedition(game, o.width, o.height, o.trailStep - back)
                                                      : game.Extract(o.width, o.height);
                    renderer.Capture(frame, o.width, o.height);
                }
            Write(renderer.Capture(o.expedition ? Expedition(game, o.width, o.height, o.trailStep)
                                                : o.cameraRoute ? game.Camera(o.width, o.height, o.trailStep)
                                                : game.Extract(o.width, o.height), o.width, o.height), o.capture);
        }
        else if (o.sequence)
        {
            std::filesystem::create_directories(o.sequence);
            if (!std::filesystem::is_empty(o.sequence)) throw std::runtime_error("Sequence directory is not empty");
            for (unsigned i = 0; i < o.frames; ++i)
            {
                const auto name = std::to_string(i + 1000000).substr(1) + ".ppm";
                const auto file = (std::filesystem::path(o.sequence) / name).string();
                const auto frame = game.Camera(o.width, o.height, double(i) * 3);
                Write(renderer.Capture(frame, o.width, o.height), file.c_str());
            }
        }
        else
            Show(renderer, game, *device, o, start);
        if (o.hiz) std::cout << "Hi-Z ring | " << renderer.PyramidBytes() << " bytes\n";
        if (o.taa) std::cout << "Temporal history and motion | " << renderer.TemporalBytes() << " bytes\n";
        if (renderer.ProbeBytes())
            std::cout << "Route light probes | " << renderer.ProbeBytes() << " bytes | last bake "
                      << renderer.ProbeBakeNs() / 1e6 << " ms\n";
        const auto cells = renderer.Resident();
        if (o.cameraRoute)
            std::cout << "Camera cuts | " << cells.preparedCuts << " prepared, " << cells.coldCuts << " cold, "
                      << cells.preparedBytes << " reserved bytes\n";
        if (cells.active)
        {
            std::cout << "Wilderness | " << cells.active << " cells, " << cells.refined << " detailed, "
                      << cells.trees << " trees, " << cells.clumps << " clumps, " << cells.triangles
                      << " candidate triangles, " << cells.peakUpload << " peak update bytes, " << cells.missed
                      << " inner cell misses\n";
            if (cells.missed && o.benchmark) throw std::runtime_error("Forest stream fell behind the benchmark camera");
        }
        return 0;
    }
}

int main(int argc, char **argv)
{
    try
    {
        return Forest::Run(argc, argv);
    }
    catch (const std::exception &e)
    {
        std::cerr << "Engine.Forest: " << e.what() << '\n';
        return 1;
    }
}
