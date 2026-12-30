#include "Shop.hpp"
#include "Player.hpp"
#include <NGIN/Graphics/Backend/Vulkan.hpp>
#ifdef _WIN32
#include <NGIN/Graphics/Backend/D3D12.hpp>
#endif
#include <NGIN/Platform/Window.hpp>
#include <NGIN/Renderer/FrameHud.hpp>
#include <NGIN/Scene/Document.hpp>
#include <algorithm>
#include <charconv>
#include <chrono>
#include <cmath>
#include <fstream>
#include <iostream>
#include <map>
#include <optional>
#include <stdexcept>
#include <thread>
#include <utility>
#include <vector>

namespace AfterHours
{
    namespace
    {
        namespace P = NGIN::Platform;
        namespace S = NGIN::Scene;
        using Key = P::Key;
        using Clock = std::chrono::steady_clock;
        using Path = std::filesystem::path;
        template <class T> auto Require(G::Result<T> result) -> T
        {
            if (!result)
                throw std::runtime_error(result.error().message);
            return std::move(result).value();
        }

        template <class T> auto Number(std::string_view text, T lo, T hi) -> T
        {
            const auto end = text.data() + text.size();
            T value{};
            const auto result = std::from_chars(text.data(), end, value);
            if (result.ec != std::errc{} || result.ptr != end || !(value >= lo && value <= hi))
                throw std::runtime_error("Invalid number " + std::string(text));
            return value;
        }

        struct Options : PlayOptions
        {
            G::DeviceDesc device{};
#ifdef _WIN32
            bool d3d{true};
#endif
            unsigned frames{};
            bool door{}, profile{}, sequence{}, ballPosition{};
            Path scene, capture, linear;
        };

        auto Load(const Path& path) -> S::Document
        {
            std::ifstream input(path, std::ios::binary);
            if (!input)
                throw std::runtime_error("Cannot open scene " + path.string());
            const std::string bytes{std::istreambuf_iterator<char>(input), {}};
            auto scene = S::Parse(bytes);
            if (!scene)
                throw std::runtime_error(scene.error().CStr());
            if (!scene->landscape.camera.Size())
                throw std::runtime_error("After Hours needs at least one camera key");
            return std::move(*scene);
        }

        auto Parse(int argc, char** argv, const Path& directory, S::Document& scene) -> Options
        {
            Options o;
            bool explicitAA{}, explicitGI{}, explicitSlices{}, explicitBatches{}, explicitSize{}, explicitBudget{}, explicitPolicy{};

            std::vector<std::pair<std::string_view, std::string_view>> overrides;
            for (int i = 1; i < argc; ++i)
            {
                const std::string_view flag = argv[i];
                auto next = [&]() -> std::string_view {
                    if (++i >= argc || !*argv[i])
                        throw std::runtime_error("Missing value after " + std::string(flag));
                    return argv[i];
                };
                explicitAA |= flag == "--aa" || flag == "--supersample";
                explicitGI |= flag == "--indirect";
                explicitSize |= flag == "--shadow-size";
                explicitBudget |= flag == "--shadow-budget" || flag == "--shadows";
                explicitPolicy |= flag == "--shadow-policy";
                if (flag == "--backend")
                {
                    const auto name = next();
#ifdef _WIN32
                    o.d3d = name == "d3d12";
                    if (!o.d3d && name != "vulkan")
#else
                    if (name != "vulkan")
#endif
                        throw std::runtime_error("Unsupported graphics backend " + std::string(name));
                }
                else if (flag == "--validation")
                    o.device.validation = true;
                else if (flag == "--scene")
                    o.scene = next();
                else if (flag == "--effects")
                    o.effects = next();
                else if (flag == "--bench")
                    o.bench = true;
                else if (flag == "--capture")
                    o.capture = next();
                else if (flag == "--linear")
                    o.linear = next();
                else if (flag == "--width")
                    o.width = Number(next(), 64u, 8192u);
                else if (flag == "--height")
                    o.height = Number(next(), 64u, 8192u);
                else if (flag == "--frames")
                    o.frames = Number(next(), 1u, 100000u);
                else if (flag == "--benchmark")
                    o.benchmark = Number(next(), 2u, 100000u);
                else if (flag == "--shot")
                    o.shot = Number(next(), 0u, 1000000000u);
                else if (flag == "--supersample")
                    o.frame.aa = Antialias::Supersample;
                else if (flag == "--aa")
                    o.frame.aa = NGIN::Renderer::ParseAntialias(next());
                else if (flag == "--traversal")
                    o.pipeline.traversal = NGIN::Renderer::ParseTraversal(next());
                else if (flag == "--indirect")
                {
                    o.pipeline.indirect = NGIN::Renderer::ParseIndirect(next());
                }
                else if (flag == "--local")
                {
                    o.pipeline.local = NGIN::Renderer::ParseLocal(next());
                    if (o.pipeline.local == NGIN::Renderer::LocalMode::Traced)
                        throw std::runtime_error("After Hours supports --local clustered or off");
                }
                else if (flag == "--switch-gi")
                    o.settings.switchable = true;
                else if (flag == "--patch-size")
                    o.settings.patchSize = Number(next(), .08f, .5f);
                else if (flag == "--lab")
                    o.settings.lab = true;
                else if (flag == "--neutral-ball")
                    o.settings.neutralBall = true;
                else if (flag == "--ball")
                {
                    o.ballX = Number(next(), -1.37f, 1.37f);
                    o.ballPosition = true;
                }
                else if (flag == "--sequence")
                    o.sequence = true;
                else if (flag == "--bounce-sampling")
                {
                    const auto method = next();
                    if (method != "all" && method != "reservoir")
                        throw std::invalid_argument("Choose --bounce-sampling all or reservoir");
                    o.frame.sampleBounceLight = method == "reservoir";
                }
                else if (flag == "--surface-slices")
                {
                    o.frame.surfaceSlices = Number(next(), 1u, 32u);
                    explicitSlices = true;
                }
                else if (flag == "--surface-limit")
                    o.frame.surfaceLimit = Number(next(), 1.f, 1024.f);
                else if (flag == "--surface-batches")
                {
                    explicitBatches = true;
                    o.frame.surfaceBatches = Number(next(), 1u, 256u);
                }
                else if (flag == "--bounces")
                    o.frame.bounces = Number(next(), 1u, 2u);
                else if (flag == "--profile")
                    o.profile = true;
                else if (flag == "--showcase")
                    o.showcase = o.tour = true;
                else if (flag == "--tour")
                    o.tour = true;
                else if (flag == "--shadow-policy")
                    o.pipeline.shadowPolicy = NGIN::Renderer::ParseShadowPolicy(next());
                else if (flag == "--shadow-size")
                    o.pipeline.shadowResolution = Number(next(), 512u, 2048u);
                else if (flag == "--fixed-shadows")
                    o.pipeline.softShadows = false;
                else if (flag == "--linear-probes")
                    o.settings.smoothProbes = false;
                else if (flag == "--reflection-size")
                {
                    const auto size = Number(next(), 128u, 256u);
                    if (size != 128 && size != 256)
                        throw std::runtime_error("Choose --reflection-size 128 or 256");
                    o.settings.reflectionSize = size;
                }
                else if (flag == "--shadows" || flag == "--shadow-budget")
                    o.pipeline.shadowBudget = Number(next(), 0u, unsigned(NGIN::Scene::MaxLights));
                else if (flag == "--bounce")
                    o.frame.bounceLights = Number(next(), 0u, 512u);
                else if (flag == "--gi")
                {
                    const auto mode = next();
                    if (mode != "off" && mode != "cached" && mode != "reference")
                        throw std::runtime_error("Choose --gi off, cached or reference");
                    o.frame.rays = mode == "off" ? 0u : (mode == "cached" ? 64u : 512u);
                }
                else if (flag == "--door")
                    o.door = true;
                else if (flag == "--lamp")
                    o.lamp = Number(next(), -1e6f, 1e6f);
                else if (flag == "--off")
                    o.off.push_back(Number(next(), 0u, 65535u));
                else if (flag == "--blackout" || flag == "--emergency")
                {
                    if (o.power != Power::Normal)
                        throw std::runtime_error("Choose one power mode");
                    o.power = flag == "--blackout" ? Power::Blackout : Power::Emergency;
                }
                else if (flag == "--no-gtao")
                    o.frame.gtao = false;
                else if (flag == "--no-glass")
                    o.frame.glass = false;
                else if (flag == "--no-reflections")
                    o.frame.reflections = false;
                else if (flag == "--no-fog")
                    o.frame.fog = false;
                else if (flag == "--stress")
                {
                    o.stress = Number(next(), 32u, 512u);
                    if (o.stress != 32 && o.stress != 128 && o.stress != 512)
                        throw std::runtime_error("Choose --stress 32, 128 or 512");
                }
                else if (flag == "--overlap")
                    o.overlap = true;
                else if (flag == "--brute")
                    o.frame.brute = true;
                else if (i + 1 < argc && o.frame.display.Option(flag, argv[i + 1]))
                    overrides.emplace_back(flag, next());
                else
                    throw std::runtime_error("Unknown or incomplete option " + std::string(flag));
            }
            using namespace NGIN::Renderer;
            o.device.presentation = o.capture.empty() && o.linear.empty();
            if (!explicitSlices && !o.device.presentation) o.frame.surfaceSlices = 1;
            if (o.profile && o.device.presentation)
                throw std::runtime_error("--profile requires a --capture or --linear path");
            if (o.benchmark && (o.frames || !o.device.presentation))
                throw std::runtime_error("Use --benchmark N without --frames or captures");
            if (!o.linear.empty() && o.linear == o.capture)
                throw std::runtime_error("Use separate paths for --capture and --linear");
            if (o.overlap && !o.stress)
                throw std::runtime_error("--overlap requires --stress");
            if (o.sequence && (o.capture.empty() || !o.frames || !o.linear.empty()))
                throw std::runtime_error("Use --sequence with --capture and --frames, without --linear");
            // An explicit scene is the same editable document used by F5.
            // Keep --bench without --effects as the no-arc control.
            const bool explicitScene = !o.scene.empty();
            if (!explicitScene)
                o.scene = directory / (o.settings.lab ? "bleed.scene.json"
                                      : o.bench || !o.effects.empty() ? "bench.scene.json" : "after-hours.scene.json");
            scene = Load(o.scene);
            if (const auto profile = scene.Rendering())
            {
                const auto surface = NGIN::Renderer::Interior::Providers.Resolve(profile->surface);
                if (!explicitBatches) o.frame.surfaceBatches = surface.batches;
                if (!explicitSlices && (o.device.presentation || profile->surface.model == NGIN::Scene::SurfaceModel::Atlas))
                    o.frame.surfaceSlices = surface.slices;
                if (!explicitGI) o.pipeline.indirect = ParseIndirect(profile->indirect);
                if (!explicitAA) o.frame.aa = ParseAntialias(profile->aa);
                if (!explicitSize) o.pipeline.shadowResolution = profile->shadowSize;
                if (!explicitBudget) o.pipeline.shadowBudget = profile->shadowBudget;
                if (!explicitPolicy) o.pipeline.shadowPolicy = profile->fixedResolution ? ShadowPolicy::Resolution : ShadowPolicy::Coverage;
            }
            if (!NGIN::Renderer::Interior::Providers.Supports(o.pipeline.indirect))
                throw std::invalid_argument("After Hours supports --indirect off, surface or probes");
            if (!o.frame.rays) o.pipeline.indirect = IndirectMode::Off;
            if (o.pipeline.indirect == IndirectMode::Off) o.frame.rays = 0;
            if (o.frame.sampleBounceLight && o.pipeline.indirect != IndirectMode::SurfaceCache)
                throw std::invalid_argument("Reservoir sampling requires surface GI");
            if (o.settings.patchSize && o.pipeline.indirect != IndirectMode::SurfaceCache)
                throw std::runtime_error("--patch-size needs --indirect surface");
            o.pipeline.traceReflections = o.settings.reflections = o.frame.reflections;
            o.settings.indirect = o.pipeline.indirect;
            o.settings.compute = o.pipeline.traversal == Traversal::Compute;
            o.frame.shadows = o.pipeline.ShadowSlots();
            o.frame.shadowResolution = o.pipeline.shadowResolution;
            o.frame.shadowPolicy = o.pipeline.shadowPolicy;
            o.frame.softShadows = o.pipeline.softShadows;
            const bool lab = scene.authoring.Annotation("afterHoursLab") == "true";
            const bool bench = scene.authoring.Annotation("afterHoursBench") == "true";
            if (o.settings.lab && !lab)
                throw std::runtime_error("--lab requires the colour lab document");
            o.settings.lab = lab;
            if (explicitScene && bench && !o.bench && o.effects.empty() &&
                std::filesystem::is_regular_file(directory / "programs" / "weld.fx"))
                o.effects = directory / "programs";
            if ((o.settings.lab || o.stress) && (o.bench || !o.effects.empty()))
                throw std::runtime_error("--bench and --effects require the workshop without --stress");
            if (o.bench && o.tour)
                throw std::runtime_error("--bench selects a fixed start instead of --tour or --showcase");
            if (!o.settings.lab && (o.settings.neutralBall || o.ballPosition))
                throw std::runtime_error("Ball controls require --lab");
            if (o.settings.lab)
            {
                if (o.showcase || o.lamp || o.door)
                    throw std::runtime_error("Workshop controls are unavailable in the lab");
                o.frame.fog = false;
                o.frame.glass = false;
            }
            o.frame.display.post = scene.postProcessing;
            for (auto [flag, value] : overrides)
                o.frame.display.Option(flag, value);
            if (!o.frame.display.post.Valid())
                throw std::runtime_error("Invalid post processing settings");
            if (!lab)
                o.frame.shutter = Lift;
            for (const auto& node : scene.objects)
                if (node.id == 9001)
                    o.frame.shutter = std::clamp(float(node.local.Translation().Y()), 0.f, Lift);
            if (o.door)
                o.frame.shutter = Lift;
            return o;
        }

        auto AaName(Antialias aa) -> const char*
        {
            switch (aa)
            {
            case Antialias::Spatial:
                return "SPATIAL";
            case Antialias::Quality:
                return "150%";
            case Antialias::Supersample:
                return "200%";
            default:
                return "OFF";
            }
        }

        void Summary(const Stats& s, unsigned rebuilds)
        {
            const auto& l = s.local;
            std::cout << s.draws << " draws, " << s.triangles << " triangles, " << s.textureBytes / 1048576
                      << " MiB textures | " << l.lights << " lights, " << l.peak << " peak, " << l.memberships
                      << " memberships, " << l.occupied << " occupied, " << l.maskBytes << " mask bytes | "
                      << l.shadowed << " shadowed, " << l.unshadowed << " unshadowed, " << l.faces << " faces, "
                      << l.redrawn << " redrawn, " << l.draws << " shadow draws, " << l.triangles
                      << " shadow triangles, " << l.casterTests << " caster tests, "
                      << l.atlasBytes << " atlas bytes, " << l.shadowResolution
                      << " cube size | " << s.bounced << " indirect, " << s.rays << " rays, " << s.peakBounce
                      << " peak per cell, " << s.clippedCells << " clipped cells, " << rebuilds << " probe updates";
            if (s.patches) std::cout << " | " << s.patches << " surface patches | " << s.accumulatedBatches << " batches";
            std::cout << '\n';
        }

        void Capture(G::Device& gpu, const Options& o, Player& player, const Path& directory)
        {
            Renderer renderer(gpu, G::Format::RGBA8, directory, o.settings,
                Shop(directory, o.settings, {player.scene.objects.data(), player.scene.objects.Size()}));
            const auto target =
                Require(gpu.CreateTexture({o.width, o.height, G::Format::RGBA8, "After Hours capture"}));
            const auto pitch = [&](unsigned bytes) { return (o.width * bytes + 255) & ~255u; };
            auto readback = [&](unsigned bytes) {
                return Require(
                    gpu.CreateBuffer({std::uint64_t(pitch(bytes)) * o.height, G::Memory::Readback, "Capture"}));
            };
            const auto rgb = o.capture.empty() ? G::Buffer{} : readback(4);
            const auto linear = o.linear.empty() ? G::Buffer{} : readback(8);
            const auto writeFrame = [&](std::ostream& out, G::Buffer data, unsigned bytes) {
                if (bytes == 4)
                    out << "P6\n" << o.width << ' ' << o.height << "\n255\n";
                std::vector<char> pixels(std::size_t(pitch(bytes)) * o.height);
                Require(gpu.Read(data, 0, std::as_writable_bytes(std::span(pixels))));
                for (unsigned y = 0; y < o.height; ++y)
                {
                    char* row = pixels.data() + std::size_t(y) * pitch(bytes);
                    if (bytes == 4)
                        for (unsigned x = 1; x < o.width; ++x)
                            for (unsigned c = 0; c < 3; ++c)
                                row[x * 3 + c] = row[x * 4 + c];
                    out.write(row, o.width * (bytes == 4 ? 3 : bytes));
                }
            };
            std::ofstream sequence;
            if (o.sequence)
            {
                sequence.exceptions(std::ios::failbit | std::ios::badbit);
                sequence.open(o.capture, std::ios::binary);
            }
            Stats stats;
            unsigned rebuilds{};
            const bool timed = o.profile && gpu.Info().gpuTimestamps;
            if (timed)
                Require(gpu.SetGpuTiming(true));
            const auto flush = [&] {
                if (timed)
                    for (const auto& sample : Require(gpu.DrainGpuTimings()))
                        std::cout << "GPU " << sample.label << " | " << sample.nanoseconds * 1e-6 << " ms\n";
            };
            const unsigned frames = std::max(1u, o.frames);
            for (unsigned i = 0; i < frames; ++i)
            {
                const bool last = i + 1 == frames;
                const auto frame = player.Next(1.f / 60, float(o.width) / o.height, i);
                stats = renderer.Draw(
                    frame, target, o.width, o.height, {0, 0, o.width, o.height},
                    i ? (o.sequence ? G::Access::CopySource : G::Access::ColorAttachment) : G::Access::Undefined,
                    (last || o.sequence) ? rgb : G::Buffer{}, pitch(4), false, last ? linear : G::Buffer{});
                if (o.sequence)
                {
                    renderer.Drain();
                    writeFrame(sequence, rgb, 4);
                }
                rebuilds += stats.rebuilt;
                flush();
            }
            renderer.Drain();
            if (timed)
                Require(gpu.SetGpuTiming(false));
            flush();
            auto save = [&](const Path& path, G::Buffer data, unsigned bytes) {
                if (path.empty())
                    return;
                std::ofstream out(path, std::ios::binary);
                out.exceptions(std::ios::failbit | std::ios::badbit);
                writeFrame(out, data, bytes);
                out.close();
                Require(gpu.Destroy(data));
            };
            if (o.sequence)
            {
                sequence.close();
                Require(gpu.Destroy(rgb));
            }
            else
                save(o.capture, rgb, 4);
            save(o.linear, linear, 8);
            Require(gpu.Destroy(target));
            Summary(stats, rebuilds);
        }

        struct Timings
        {
            struct Pass
            {
                double total{}, minimum{}, peak{};
                unsigned samples{};
            };
            std::map<std::string, Pass> passes;
            std::vector<double> intervals;
            unsigned redraws{}, rebuilds{}, peak{};
            void Collect(G::Device& gpu)
            {
                for (auto& sample : Require(gpu.DrainGpuTimings()))
                {
                    auto& pass = passes[sample.label];
                    pass.total += sample.nanoseconds;
                    if (!pass.samples || sample.nanoseconds < pass.minimum)
                        pass.minimum = sample.nanoseconds;
                    pass.peak = std::max(pass.peak, sample.nanoseconds);
                    ++pass.samples;
                }
            }

            void Report()
            {
                double elapsed = 0;
                for (const double ms : intervals)
                    elapsed += ms;
                const auto worst = std::ranges::max_element(intervals) - intervals.begin() + 1;
                std::ranges::sort(intervals);
                auto at = [&](double p) { return intervals[std::size_t(std::ceil(p * intervals.size())) - 1]; };
                std::cout << Warmup << " warm-up, " << intervals.size() << " presents | "
                          << intervals.size() * 1000 / elapsed << " fps | p50 " << at(.5) << " ms, p95 " << at(.95)
                          << " ms, p99 " << at(.99) << " ms, worst " << intervals.back() << " ms at measured frame "
                          << worst << " | peak lights " << peak << ", shadow redraws " << redraws << '\n';
                if (passes.empty())
                    std::cout << "No GPU timestamps available\n";
                for (const auto& [label, pass] : passes)
                    std::cout << "GPU " << label << " | " << pass.samples << " samples, mean "
                              << pass.total * 1e-6 / pass.samples << " ms, min " << pass.minimum * 1e-6 << " ms, max "
                              << pass.peak * 1e-6 << " ms\n";
            }
        };

        void Window(G::Device& gpu, const Options& o, Player& player, const Path& directory)
        {
            P::Window::UseMonitorScale();
            P::Window window(o.width, o.height, "After Hours   /   WASD QE fly   RMB look   T tour   F3 stats   F4 AA");
            const auto native = window.Native();
            G::NativeWindow handle{native.system == P::WindowSystem::Win32 ? G::WindowSystem::Win32
                                                                           : G::WindowSystem::Xcb,
                                   native.display, native.window};
            std::unique_ptr<G::Swapchain> chain;
            std::unique_ptr<Renderer> renderer;
            using NGIN::Renderer::StatsView;
            NGIN::Renderer::FrameHud hud(gpu, o.benchmark ? StatsView::Off : StatsView::Compact);
            const unsigned limit = o.benchmark ? o.benchmark + Warmup : o.frames;
            unsigned width{}, height{}, frames{}, retries{};
            using NGIN::Renderer::IndirectMode;
            auto indirect = o.settings.indirect;
            auto recover = [&](G::Error error) {
                if (o.benchmark || error.code != G::ErrorCode::SurfaceChanged || ++retries > 12)
                    throw std::runtime_error(error.message);
                if (renderer)
                    renderer->Drain();
                chain.reset();
            };
            bool focused{}, timed{};
            Timings timings;
            timings.intervals.reserve(o.benchmark);
            Stats stats;
            auto last = Clock::now(), previous = last;
            while (!limit || frames < limit)
            {
                const auto keys = window.Poll();
                if (keys.quit || keys.Pressed(Key::Escape))
                {
                    if (o.benchmark)
                        throw std::runtime_error("Benchmark interrupted");
                    break;
                }
                if (!o.benchmark && keys.Pressed(Key::F3))
                    hud.Cycle();
                if (focused != keys.focused || !keys.width || !keys.height || !chain)
                    hud.Reset();
                focused = keys.focused;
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
                    if (renderer)
                        renderer->Drain();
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
                if (!renderer)
                {
                    renderer = std::make_unique<Renderer>(gpu, image->desc.format, directory, o.settings,
                Shop(directory, o.settings, {player.scene.objects.data(), player.scene.objects.Size()}));
                    last = Clock::now();
                }
                if (o.benchmark && frames == Warmup && gpu.Info().gpuTimestamps)
                {
                    Require(gpu.SetGpuTiming(true));
                    timed = true;
                }
                const auto now = Clock::now();
                const float dt =
                    limit ? 1.f / 60 : std::clamp(std::chrono::duration<float>(now - last).count(), 0.f, .1f);
                last = now;
                const bool switchGI = o.settings.switchable && focused && !o.benchmark && keys.Pressed(Key::P);
                if (switchGI)
                {
                    indirect = indirect == IndirectMode::SurfaceCache ? IndirectMode::IrradianceProbes
                                                                    : IndirectMode::SurfaceCache;
                    renderer->SelectIndirect(indirect);
                }
                if (!o.benchmark && focused)
                    player.Input(keys, dt);
                const auto frame = player.Next(dt, float(width) / height, frames);
                stats = renderer->Draw(frame, image->texture, width, height, {0, 0, width, height}, image->initial, {},
                                       0, true);
                if (!o.benchmark)
                {
                    if (!player.active.empty() &&
                        (!frames || switchGI || keys.Pressed(Key::Tab) || keys.Pressed(Key::Space) || keys.Pressed(Key::R) ||
                         keys.Pressed(Key::B) || keys.Pressed(Key::M) || keys.Pressed(Key::Digit1) ||
                         keys.Pressed(Key::Digit2) || keys.Pressed(Key::Digit3) || keys.Pressed(Key::Digit4) ||
                         keys.Pressed(Key::Digit5)))
                    {
                        const auto& light = player.active[player.selected];
                        const std::string title =
                            std::string(o.settings.lab ? "Colour lab   /   L move ball   Space lamp   F4 AA"
                                                       : "After Hours   /   T tour   O shutter   L cart   1-5 circuits "
                                                         "  Tab select   Space switch   F4 AA") +
                            (o.settings.switchable ? (indirect == IndirectMode::SurfaceCache ? "   P Surface" : "   P Probes") : "") +
                            "   /   Light " + std::to_string(light.id) + "   Circuit " + std::to_string(light.circuit) +
                            (light.enabled ? "   ON" : "   OFF");
                        window.SetTitle(title.c_str());
                    }
                    std::vector<std::string> details;
                    if (hud.Expanded())
                    {
                        const auto& l = stats.local;
                        details.push_back("LIGHTS " + std::to_string(l.lights) + "  PEAK " + std::to_string(l.peak));
                        details.push_back("SHADOWS " + std::to_string(l.shadowed) + "  REDRAW " +
                                          std::to_string(l.redrawn) + "  SIZE " + std::to_string(l.shadowResolution));
                        details.push_back("BOUNCE " + std::to_string(stats.bounced) + "  RAYS " +
                                          std::to_string(stats.rays) + "  BATCH " + std::to_string(stats.accumulatedBatches));
                        details.push_back(std::string("AA ") + AaName(frame.aa) +
                                          (o.settings.compute || !gpu.Info().rayQueries ? "  COMPUTE" : "  HW") +
                                          "  BOUNCES " + std::to_string(frame.bounces));
                        details.push_back("DRAWS " + std::to_string(stats.draws) + "  TRI " +
                                          std::to_string(stats.triangles));
                    }
                    hud.Draw(*image, details);
                }
                if (auto shown = chain->Present(); !shown)
                {
                    recover(shown.error());
                    continue;
                }
                const auto completed = Clock::now();
                if (!o.benchmark)
                {
                    timings.rebuilds += stats.rebuilt;
                    hud.Presented(completed);
                }
                else if (frames >= Warmup)
                {
                    timings.intervals.push_back(
                        std::chrono::duration<double, std::milli>(completed - previous).count());
                    timings.redraws += stats.local.redrawn;
                    timings.rebuilds += stats.rebuilt;
                    timings.peak = std::max(timings.peak, stats.local.peak);
                    if (timed)
                        timings.Collect(gpu);
                }
                previous = completed;
                ++frames;
                retries = 0;
            }
            if (renderer)
                renderer->Drain();
            if (timed)
            {
                Require(gpu.SetGpuTiming(false));
                timings.Collect(gpu);
            }
            if (frames)
            {
                std::cout << width << "x" << height << " | ";
                Summary(stats, timings.rebuilds);
                if (o.benchmark)
                    timings.Report();
            }
        }
    } // namespace

    auto Run(int argc, char** argv) -> int
    {
        const auto binary = std::filesystem::absolute(argv[0]).parent_path();
        const auto directory = binary.filename() == "bin" ? binary.parent_path() : binary;
        S::Document scene;
        const Options o = Parse(argc, argv, directory, scene);

#ifdef _WIN32
        auto gpu = o.d3d ? Require(G::D3D12::CreateDevice(o.device)) : Require(G::Vulkan::CreateDevice(o.device));
#else
        auto gpu = Require(G::Vulkan::CreateDevice(o.device));
#endif
        Player player(o, scene, *gpu);
        const bool hardware = NGIN::Renderer::UseRayQueries(o.pipeline.traversal, gpu->Info().rayQueries);
        std::cout << "After Hours | " << gpu->Info().adapter << " | "
                  << (gpu->Info().api == G::Api::Vulkan ? "Vulkan" : "D3D12") << " | "
                  << NGIN::Renderer::ToneName(o.frame.display.post.tone) << " | "
                  << (o.pipeline.local == NGIN::Renderer::LocalMode::Off ? "lights off" :
                      o.frame.brute ? "brute force" : "clustered")
                  << (!o.pipeline.NeedsRays() ? " | rays off" : hardware ? " | ray queries" : " | compute traversal")
                  << (o.settings.indirect == NGIN::Renderer::IndirectMode::SurfaceCache ? " | surface" :
                      o.frame.rays ? " | probes" : " | GI off")
                  << " | AA " << AaName(o.frame.aa) << " | " << o.frame.bounces << " diffuse passes" << '\n';
        if (o.device.presentation)
            Window(*gpu, o, player, directory);
        else
            Capture(*gpu, o, player, directory);
        return 0;
    }
} // namespace AfterHours

int main(int argc, char** argv)
try
{
    return AfterHours::Run(argc, argv);
}
catch (const std::exception& e)
{
    std::cerr << "After Hours: " << e.what() << '\n';
    return 1;
}
