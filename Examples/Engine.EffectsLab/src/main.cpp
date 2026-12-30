#include <NGIN/Renderer/EffectStage/Canvas.hpp>
#include "Shower.hpp"
#include <NGIN/Graphics/Backend/Vulkan.hpp>
#ifdef _WIN32
#include <NGIN/Graphics/Backend/D3D12.hpp>
#endif
#include <NGIN/Platform/Window.hpp>
#include <NGIN/Renderer/FrameHud.hpp>
#include <charconv>
#include <chrono>
#include <iostream>
#include <map>
#include <thread>

namespace Lab
{
    namespace P = NGIN::Platform;
    using Clock = std::chrono::steady_clock;
    using Key = P::Key;
    struct Options
    {
        Shot shot;
        Experiment experiment;
        unsigned width{1600}, height{900}, tick{67}, frames{}, benchmark{}, stride{1};
        Path capture, source, trace;
        bool vulkan{}, validation{}, tour{}, hold{};
    };

    auto Parse(int argc, char **argv) -> Options
    {
        Options o;
        for (int i = 1; i < argc; ++i)
        {
            std::string_view flag = argv[i];
            auto take = [&]() -> std::string_view
            {
                if (++i == argc || !*argv[i])
                {
                    throw std::runtime_error("Missing value after " + std::string(flag));
                }
                return argv[i];
            };
            auto number = [&]<class T>(T lo, T hi)
            {
                auto text = take();
                T n{};
                auto result = std::from_chars(text.data(), text.data() + text.size(), n);
                if (result.ec != std::errc{} || result.ptr != text.data() + text.size() || !(n >= lo && n <= hi))
                {
                    throw std::runtime_error("Out of range " + std::string(flag));
                }
                return n;
            };
            if (flag == "--scene")
            {
                auto name = take();
                auto it = std::ranges::find(Names, name);
                if (it == Names.end())
                {
                    throw std::runtime_error("Choose weld, spillway, seeds, dust or burst");
                }
                o.shot.scene = unsigned(it - Names.begin());
            }
            else if (flag == "--program")
            {
                o.source = take();
            }
            else if (flag == "--backend")
            {
                auto api = take();
                o.vulkan = api == "vulkan";
                if (!o.vulkan && api != "d3d12")
                {
                    throw std::runtime_error("Expected d3d12 or vulkan");
                }
            }
            else if (flag == "--validation")
            {
                o.validation = true;
            }
            else if (flag == "--width")
            {
                o.width = number(64u, 4096u);
            }
            else if (flag == "--height")
            {
                o.height = number(64u, 4096u);
            }
            else if (flag == "--tick")
            {
                o.tick = number(0u, 36000u);
            }
            else if (flag == "--frames")
            {
                o.frames = number(1u, 200000u);
            }
            else if (flag == "--benchmark")
            {
                o.benchmark = number(2u, 200000u);
            }
            else if (flag == "--stride")
            {
                o.stride = number(1u, 60u);
            }
            else if (flag == "--trace")
            {
                o.trace = take();
            }
            else if (flag == "--capture")
            {
                o.capture = take();
            }
            else if (flag == "--yaw")
            {
                o.shot.yaw = number(-7.f, 7.f);
            }
            else if (flag == "--pitch")
            {
                o.shot.pitch = number(-1.f, 1.f);
            }
            else if (flag == "--zoom")
            {
                o.shot.zoom = number(.35f, 3.f);
            }
            else if (flag == "--2d")
            {
                o.shot.flat = true;
            }
            else if (flag == "--split")
            {
                o.shot.split = true;
            }
            else if (flag == "--glass")
            {
                o.shot.glass = true;
            }
            else if (flag == "--pole")
            {
                o.shot.pole = true;
            }
            else if (flag == "--half")
            {
                o.shot.half = true;
            }
            else if (flag == "--volume")
            {
                constexpr std::array modes{"sprites", "grid", "baked", "flipbook"};
                auto mode = std::ranges::find(modes, take());
                if (mode == modes.end())
                {
                    throw std::invalid_argument("Expected sprites, grid, baked or flipbook");
                }
                o.shot.smoke = Smoke(mode - modes.begin());
            }
            else if (flag == "--hold")
            {
                o.hold = true;
            }
            else if (flag == "--sparks")
            {
                o.experiment.requests = number(1u, Fx::MaxCapacity);
            }
            else if (flag == "--emitters")
            {
                o.experiment.emitters = number(1u, 256u);
            }
            else if (flag == "--limit")
            {
                o.experiment.limit = number(1u, Fx::MaxCapacity);
            }
            else if (flag == "--no-compute")
            {
                o.experiment.noCompute = true;
            }
            else if (flag == "--check-gpu")
            {
                o.experiment.audit = true;
            }
            else if (flag == "--provider")
            {
                auto name = take();
                if (name != "analytic" && name != "compute")
                {
                    throw std::runtime_error("Expected compute or analytic");
                }
                o.experiment.compute = name == "compute";
            }
            else if (flag == "--off")
            {
                o.shot.off = true;
            }
            else if (flag == "--tour")
            {
                o.tour = true;
            }
            else if (flag == "--coverage")
            {
                o.shot.coverage = true;
            }
            else
            {
                throw std::runtime_error("Unknown flag " + std::string(flag));
            }
        }
        if (o.shot.smoke != Smoke::Sprites &&
            (o.shot.scene != 4 || !o.source.empty() || o.shot.half || o.shot.flat || o.shot.glass || o.shot.coverage))
        {
            throw std::invalid_argument(
                "Volume comparisons require the stock perspective burst without glass, half or coverage");
        }
        if (!o.trace.empty() && (!o.benchmark || o.shot.split))
        {
            throw std::invalid_argument("Trace requires a single-view benchmark");
        }
        if (!o.capture.empty() && o.benchmark)
        {
            throw std::runtime_error("Capture and benchmark separately");
        }
        if (o.experiment.audit && (!o.experiment.requests || o.benchmark || o.shot.off))
        {
            throw std::invalid_argument("Check an enabled spark workload outside benchmark mode");
        }
        return o;
    }

    struct Stats
    {
        std::map<std::string, std::vector<double>> samples;
        void Record(const std::string &label, Clock::time_point start)
        {
            samples[label].push_back(std::chrono::duration<double, std::milli>(Clock::now() - start).count());
        }
        void Report()
        {
            for (auto &[label, times] : samples)
            {
                std::ranges::sort(times);
                auto q = [&](double v) { return times[size_t(std::ceil(times.size() * v)) - 1]; };
                std::cout << label << " n=" << times.size() << " ms p50=" << q(.5) << " p95=" << q(.95)
                          << " p99=" << q(.99) << " max=" << times.back()
                          << " over33=" << std::ranges::count_if(times, [](double v) { return v > 33.3; }) << '\n';
            }
        }
    };

    class Player
    {
        Path m_root;
        Path m_override;
        std::unique_ptr<Fx::Instance> m_instance;
        Fx::Frame m_disabled;

      public:
        Fx::Program program;
        Shot shot;
        bool pause{}, tour{};
        explicit Player(Path root, const Options &o)
            : m_root(std::move(root)), m_override(o.source), shot(o.shot), tour(o.tour)
        {
            Select(shot.scene, o.tick);
        }
        void Select(unsigned n, unsigned tick)
        {
            m_instance.reset();
            shot.scene = n;
            program = Load(m_override.empty() ? m_root / (std::string(Names[n]) + ".fx") : m_override);
            Seek(std::min(tick, program.duration));
        }
        void Seek(unsigned tick)
        {
            if (shot.off)
            {
                m_disabled.tick = tick;
                m_instance.reset();
                return;
            }
            if (!m_instance)
            {
                m_instance = std::make_unique<Fx::Instance>(program);
            }
            m_instance->Seek(tick);
        }
        auto Frame() const -> const Fx::Frame & { return m_instance ? m_instance->State() : m_disabled; }
        void Advance(unsigned steps)
        {
            for (unsigned i = 0; i < steps; i++)
            {
                if (Frame().tick >= program.duration)
                {
                    Seek(0);
                }
                if (m_instance)
                {
                    m_instance->Step();
                }
                else
                {
                    ++m_disabled.tick;
                }
            }
            if (tour)
            {
                shot.yaw = .54f * std::sin(Frame().tick * .02618f);
            }
        }
        void Input(const P::InputFrame &input, float dt)
        {
            if (input.Pressed(Key::Space))
            {
                pause = !pause;
            }
            if (input.Pressed(Key::R))
            {
                Seek(0);
            }
            if (input.Pressed(Key::Left) || input.Pressed(Key::Right))
            {
                pause = true;
                Seek(unsigned(
                    std::clamp(int(Frame().tick) + (input.Pressed(Key::Right) ? 1 : -1), 0, int(program.duration))));
            }
            if (input.Pressed(Key::T))
            {
                tour = !tour;
            }
            if (input.Pressed(Key::H))
            {
                shot.half = !shot.half;
                shot.smoke = Smoke::Sprites;
            }
            if (input.Pressed(Key::B) && shot.scene == 4 && m_override.empty())
            {
                shot.half = shot.flat = shot.glass = shot.coverage = false;
                shot.smoke = Smoke((unsigned(shot.smoke) + 1) % 4);
            }
            if (input.Pressed(Key::G))
            {
                shot.glass = !shot.glass;
            }
            if (input.Pressed(Key::P))
            {
                shot.pole = !shot.pole;
            }
            if (input.Pressed(Key::V))
            {
                shot.split = !shot.split;
            }
            if (input.Pressed(Key::F))
            {
                shot.flat = !shot.flat;
            }
            if (input.Pressed(Key::C))
            {
                shot.coverage = !shot.coverage;
            }
            if (input.Pressed(Key::O))
            {
                unsigned tick = Frame().tick;
                shot.off = !shot.off;
                Seek(tick);
            }
            if (m_override.empty())
            {
                for (unsigned i = 0; i < Names.size(); i++)
                {
                    if (input.Pressed(Key(unsigned(Key::Digit1) + i)))
                    {
                        shot = Shot{};
                        Select(i, 1);
                        pause = false;
                    }
                }
            }
            if (input.Down(Key::MouseRight))
            {
                tour = false;
                shot.yaw += input.deltaX * .004f;
                shot.pitch = std::clamp(shot.pitch + input.deltaY * .004f, -.21f, 1.1f);
            }
            shot.pan = std::clamp(shot.pan + dt * (input.Down(Key::D) - input.Down(Key::A)) * 2, -3.f, 3.f);
            shot.zoom =
                std::clamp(shot.zoom * std::exp(-.10f * input.wheel + dt * (input.Down(Key::S) - input.Down(Key::W))),
                           .35f, 3.f);
        }
    };

    void Offscreen(G::Device &gpu, Player &player, const Options &o, Shower &shower)
    {
        Resources resources(gpu);
        Canvas canvas(gpu, o.width, o.height, Format::RGBA8, player.shot.split);
        auto image = resources.Keep(gpu.CreateTexture({o.width, o.height, Format::RGBA8, "Lab target"}));
        unsigned pitch = (o.width * 4 + 255) & ~255u;
        uint64_t bytes = uint64_t(pitch) * o.height;
        const bool capture = !o.capture.empty();
        auto readback =
            capture ? resources.Keep(gpu.CreateBuffer({bytes, G::Memory::Readback, "Capture"})) : G::Buffer{};
        std::ofstream output;
        if (capture)
        {
            output.exceptions(std::ios::failbit | std::ios::badbit);
            output.open(o.capture, std::ios::binary);
        }
        const unsigned warmup = o.benchmark ? 32 : 0;
        const unsigned count = o.benchmark ? o.benchmark : std::max(1u, o.frames);
        bool timed = o.benchmark && gpu.Info().gpuTimestamps;
        Stats stats;
        std::ofstream trace;
        if (!o.trace.empty())
        {
            trace.exceptions(std::ios::failbit | std::ios::badbit);
            trace.open(o.trace);
            trace << "frame,tick,wall_ms,sim_ms,submit_ms,gpu_scene_ms,gpu_particles_ms,gpu_display_ms,cpu_samples,"
                     "requested,rejected,rejected_events,budget_usage,budget_bytes\n";
        }
        G::MemoryBudget budget{};
        uint64_t peakBytes = 0;
        unsigned peakDraws = 0;
        auto initial = A::Undefined;
        for (unsigned i = 0; i < warmup + count; i++)
        {
            if (i == warmup && timed)
            {
                Check(gpu.SetGpuTiming(true));
            }
            if (i == warmup && i != 0)
            {
                player.Seek(std::min(o.tick, player.program.duration));
            }
            auto start = Clock::now();
            if (i == warmup && player.tour)
            {
                player.Advance(0);
            }
            if (i != warmup && !o.hold)
            {
                player.Advance(o.stride);
            }
            if (i >= warmup)
            {
                stats.Record("simulation", start);
            }
            if (capture && i)
            {
                auto barrier = Check(gpu.Record());
                Check(barrier.Barrier(readback, A::HostRead, A::CopyDest));
                Check(gpu.Submit(Check(barrier.Close())));
            }
            auto prepare = Clock::now();
            auto extra = player.shot.off ? Particles::Stream{} : shower.Evaluate(player.Frame().tick);
            canvas.Render(player.program, player.Frame(), player.shot, image, initial, false, readback, pitch, extra,
                          shower.Cpu());
            if (i >= warmup)
            {
                stats.Record("record", prepare);
            }
            Check(gpu.Wait(canvas.Last()));
            Check(gpu.Collect());
            if (i >= warmup)
            {
                stats.Record("frame", start);
            }
            initial = capture ? A::CopySource : A::ColorAttachment;
            if (timed && i >= warmup)
            {
                for (const auto &t : Check(gpu.DrainGpuTimings()))
                {
                    stats.samples["gpu." + t.label].push_back(t.nanoseconds / 1e6);
                }
            }
            if (o.benchmark && i >= warmup)
            {
                if ((i - warmup) % 120 == 0 || i + 1 == warmup + count)
                {
                    budget = gpu.Budget();
                    peakBytes = std::max(peakBytes, budget.usage);
                }
                peakDraws = std::max(peakDraws, canvas.Draws());
                if (trace.is_open())
                {
                    auto index = i - warmup;
                    auto latest = [&](const char *name)
                    {
                        auto it = stats.samples.find(name);
                        return it != stats.samples.end() && it->second.size() == index + 1 ? it->second.back() : -1.;
                    };
                    uint64_t requests = 0, drops = 0;
                    for (auto &e : player.Frame().emitters)
                    {
                        requests += e.requested;
                        drops += e.rejected;
                    }
                    trace << index << ',' << player.Frame().tick << ',' << latest("frame") << ','
                          << latest("simulation") << ',' << latest("record") << ',' << latest("gpu.Backdrop") << ','
                          << latest("gpu.Particles") << ',' << latest("gpu.Display") << ',' << canvas.Draws() << ','
                          << requests << ',' << drops << ',' << player.Frame().rejectedEvents << ',' << budget.usage
                          << ',' << budget.budget << '\n';
                }
            }
            if (capture)
            {
                std::vector<std::byte> data(bytes);
                Check(gpu.Read(readback, 0, data));
                output << "P6\n" << o.width << " " << o.height << "\n255\n";
                std::vector<char> row(o.width * 3);
                for (unsigned y = 0; y < o.height; ++y)
                {
                    for (unsigned x = 0; x < o.width; ++x)
                    {
                        for (unsigned j = 0; j < 3; j++)
                        {
                            row[x * 3 + j] = char(data[y * pitch + x * 4 + j]);
                        }
                    }
                    output.write(row.data(), row.size());
                }
            }
        }
        std::cout << Names[player.shot.scene] << " " << o.width << "x" << o.height << " tick=" << player.Frame().tick
                  << " samples=" << canvas.Draws() << '\n';
        if (o.benchmark)
        {
            stats.Report();
            std::cout << "peak_cpu_samples=" << peakDraws << " sampled_budget_usage=" << peakBytes
                      << " budget_bytes=" << budget.budget << '\n';
        }
    }

    void Interactive(G::Device &gpu, Player &player, const Options &o, Shower &shower)
    {
        P::Window::UseMonitorScale();
        P::Window window(o.width, o.height,
                         "NGIN Effects   /   1-5 scenes   RMB orbit   WASD move   Space pause   V split   F3 stats");
        auto native = window.Native();
        G::NativeWindow handle{native.system == P::WindowSystem::Win32 ? G::WindowSystem::Win32
                                                                       : G::WindowSystem::Xcb,
                               native.display, native.window};
        std::unique_ptr<G::Swapchain> swap;
        std::unique_ptr<Canvas> canvas;
        NGIN::Renderer::FrameHud hud(gpu);
        G::QueuePoint last{};
        unsigned w{}, h{}, frames{};
        bool split{};
        auto previous = Clock::now();
        double carry = 0;
        while (!o.frames || frames < o.frames)
        {
            auto input = window.Poll();
            if (input.quit || input.Pressed(Key::Escape))
            {
                break;
            }
            if (input.width < 4 || input.height < 4)
            {
                std::this_thread::sleep_for(std::chrono::milliseconds(20));
                continue;
            }
            if (last.device)
            {
                Check(gpu.Wait(last));
            }
            Check(gpu.Collect());
            auto now = Clock::now();
            float dt = std::min(.15f, std::chrono::duration<float>(now - previous).count());
            previous = now;
            if (input.focused)
            {
                player.Input(input, dt);
                if (input.Pressed(Key::F3))
                {
                    hud.Cycle();
                }
            }
            if (!player.pause)
            {
                carry += dt * 60;
                player.Advance(unsigned(carry));
                carry -= std::floor(carry);
            }
            if (w != input.width || h != input.height || !swap)
            {
                w = input.width;
                h = input.height;
                canvas.reset();
                swap.reset();
                swap = Check(gpu.CreateSwapchain({handle, w, h, true}));
            }
            auto image = swap->Acquire();
            if (!image && image.error().code == G::ErrorCode::SurfaceChanged)
            {
                swap.reset();
                continue;
            }
            if (!image)
            {
                throw std::runtime_error(image.error().message);
            }
            if (!canvas || split != player.shot.split)
            {
                split = player.shot.split;
                canvas = std::make_unique<Canvas>(gpu, w, h, image->desc.format, split);
            }
            auto extra = player.shot.off ? Particles::Stream{} : shower.Evaluate(player.Frame().tick);
            canvas->Render(player.program, player.Frame(), player.shot, image->texture, image->initial, true, {}, 0,
                           extra, shower.Cpu());
            std::array detail{std::to_string(canvas->Draws()) + " SAMPLES",
                              std::to_string(player.Frame().tick) + " TICK"};
            last = hud.Draw(*image, detail);
            if (!last.device)
            {
                last = canvas->Last();
            }
            auto presented = swap->Present();
            if (!presented && presented.error().code == G::ErrorCode::SurfaceChanged)
            {
                Check(gpu.Wait(last));
                swap.reset();
                continue;
            }
            Check(std::move(presented));
            hud.Presented();
            ++frames;
        }
        if (last.device)
        {
            Check(gpu.Wait(last));
        }
    }
} // namespace Lab

int main(int argc, char **argv)
try
{
    using namespace Lab;
    auto o = Parse(argc, argv);
    auto root = std::filesystem::absolute(argv[0]).parent_path();
    if (root.filename() == "bin")
    {
        root = root.parent_path();
    }
    Player player(root / "effects", o);
    G::DeviceDesc desc{.validation = o.validation, .presentation = !o.benchmark && o.capture.empty()};
#ifdef _WIN32
    auto gpu = o.vulkan ? Check(G::Vulkan::CreateDevice(desc)) : Check(G::D3D12::CreateDevice(desc));
#else
    auto gpu = Check(G::Vulkan::CreateDevice(desc));
#endif
    std::cout << gpu->Info().adapter << " " << gpu->Info().driver << '\n';
    if (o.shot.off && !desc.presentation)
    {
        o.experiment = {};
    }
    Shower shower(*gpu, root / "effects", o.experiment);
    if (desc.presentation)
    {
        Interactive(*gpu, player, o, shower);
    }
    else
    {
        Offscreen(*gpu, player, o, shower);
    }
}
catch (const std::exception &e)
{
    std::cerr << "EffectsLab: " << e.what() << '\n';
    return 1;
}
