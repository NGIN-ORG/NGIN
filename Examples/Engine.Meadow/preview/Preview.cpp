#include "../src/Architecture.hpp"
#include "../src/Chapel.hpp"
#include "../src/Sponza.hpp"
#include "../src/Renderer.hpp"
#include "../src/Game.hpp"
#include "../src/Basin.hpp"
#include "../src/TileStream.hpp"
#include <NGIN/Editor/Preview.hpp>

#include <chrono>
#include <deque>
#include <cmath>
#include <cstdio>
#include <stdexcept>
#include <utility>

namespace
{
    namespace G = NGIN::Graphics;
    namespace R = NGIN::Renderer;
    using Meadow::Interior;
    using namespace NGIN::Editor;

    struct Preview
    {
        G::Device& gpu;
        Meadow::Renderer renderer;
        G::Format format;
        std::unique_ptr<Meadow::Game> game;
        std::string status;
        std::array<std::uint64_t, 14> faces{};
        std::uint64_t bytes{};
        PreviewLighting lighting{};
        Interior interior{};
        NGIN::World::Snapshot building;
        bool probes{};
        bool loaded{}, lift{}, jump{};
        std::chrono::steady_clock::time_point lastFrame{};

        Preview(G::Device& device, G::Format target) : gpu(device), renderer(device), format(target) {}

        struct Pending
        {
            PreviewDiagnostics sample;
            std::array<G::QueuePoint, 24> points{};
            unsigned remaining{};
        };
        std::deque<Pending> pending;
        PreviewDiagnostics complete;
        std::uint64_t serial{}, missed{};

        void Collect(PreviewDiagnostics& stats)
        {
            const auto passes = renderer.Timings();
            if (pending.size() == 32)
            {
                missed += pending.front().remaining;
                pending.pop_front();
            }
            if (!passes.empty() && passes.size() <= stats.passes.size())
            {
                auto& entry = pending.emplace_back();
                entry.sample.gpuFrame = serial;
                entry.sample.gpuUs = 0;
                entry.remaining = static_cast<unsigned>(passes.size());
                for (auto& pass : passes)
                {
                    const auto i = entry.sample.passCount++;
                    auto& sample = entry.sample.passes[i];
                    entry.points[i] = pass.point;
                    std::snprintf(sample.name, sizeof(sample.name), "%.*s", int(pass.label.size()), pass.label.data());
                    sample.queue = pass.point.queue;
                }
            }
            else missed += passes.size();
            const auto ready = gpu.DrainGpuTimings();
            if (!ready) throw std::runtime_error(ready.error().message);
            for (auto& sample : *ready)
                for (auto& entry : pending)
                    for (unsigned i = 0; i < entry.sample.passCount; ++i)
                        if (entry.points[i] == sample.point)
                        {
                            entry.points[i] = {};
                            entry.sample.passes[i].us = sample.nanoseconds * .001;
                            entry.sample.gpuUs += entry.sample.passes[i].us;
                            if (!--entry.remaining && entry.sample.gpuFrame > complete.gpuFrame)
                                complete = entry.sample;
                        }
            while (!pending.empty() && !pending.front().remaining) pending.pop_front();
            stats.gpuUs = complete.gpuUs;
            stats.gpuFrame = complete.gpuFrame;
            stats.passCount = complete.passCount;
            stats.passes = complete.passes;
            stats.missedTimings = missed;
        }

        void Draw(const PreviewFrame& source)
        {
            const auto begin = std::chrono::steady_clock::now();
            ++serial;
            if (!loaded)
            {
                if (!source.module)
                    throw std::runtime_error("Missing trusted preview location");
                const auto kit = source.module->parent_path().parent_path() / "trees.bin";
                renderer.SetDisplayDirectory(kit.parent_path());
                if (interior != Interior::None)
                {
                    const bool chapel = interior == Interior::Chapel;
                    auto models = chapel ? Meadow::BuildChapel(kit.parent_path(), .76f)
                                         : Meadow::LoadSponza(kit.parent_path() / "sponza.bin");
                    Meadow::PlaceArchitecture(building, models);
                    if (chapel)
                    {
                        Meadow::StreamSettings settings;
                        settings.chapel = true;
                        renderer.OpenWorld(kit, settings, &models);
                    }
                    else renderer.Load(models);
                    for (const auto& m : models.models)
                        bytes += m.vertices.size() * sizeof(Meadow::Vertex) + m.indices.size() * 4 +
                                 m.albedo.size() + m.normal.size();
                }
                else if (source.streamed)
                {
                    Meadow::StreamSettings settings;
                    settings.size = Meadow::LandscapeSize::Reach;
                    settings.authored = true;
                    renderer.OpenWorld(kit, settings);
                }
                else
                {
                    auto data = Meadow::LoadGeometry(kit);
                    renderer.Load(data);
                    for (const auto& m : data.models)
                    {
                        faces.at(m.id - 101) = m.indices.size() / 3;
                        bytes += m.vertices.size() * sizeof(Meadow::Vertex) + m.indices.size() * 4 + m.albedo.size() +
                                 m.normal.size();
                    }
                }
                loaded = true;
            }
            const bool room = interior != Interior::None;
            renderer.SetAntialias(R::Antialias(source.rendering.aa));
            if ((room || source.streamed) && (source.lighting != lighting || probes != source.rendering.probes))
            {
                using View = Meadow::LightingView;
                Meadow::Lighting settings;
                switch (source.lighting)
                {
                case PreviewLighting::Ambient: settings.view = View::Ambient; break;
                case PreviewLighting::Surface: settings.view = View::Surface; break;
                case PreviewLighting::Indirect: settings.view = View::Indirect; break;
                case PreviewLighting::Patches: settings.view = View::Patches; break;
                case PreviewLighting::Direct: settings.view = View::Direct; break;
                }
                probes = source.rendering.probes;
                settings.indirect = probes ? R::IndirectMode::IrradianceProbes : R::IndirectMode::SurfaceCache;
                renderer.SetLighting(settings);
                lighting = source.lighting;
            }
            auto vector = [](auto v) { return std::array<float, 3>{float(v[0]), float(v[1]), float(v[2])}; };
            Meadow::Frame frame{vector(source.eye),
                                vector(source.forward),
                                float(source.tanHalfFov),
                                float(source.seconds),
                                unsigned(source.view),
                                room ? building : source.snapshot,
                                source.pack};
            const auto& w = source.weather;
            frame.weather = {w.azimuth, w.elevation, w.intensity, w.cloud, w.fog, w.wetness,
                             w.exposure, w.wind * source.landscape.wind, w.quality};
            frame.weather.ravine = room || source.streamed;
            frame.weather.reflections = !room;
            frame.weather.localLights = source.lights;
            frame.weather.localMode = R::LocalMode::Clustered;
            if (interior == Interior::Sponza) frame.weather.sunMap = Meadow::SunMap::Split;
            auto& display = frame.weather.display;
            display.post = source.postProcessing;
            display.freeze = source.freezeExposure;
            display.view = NGIN::Renderer::PostView(source.postDebug);
            display.elapsed = std::min(.125f, std::chrono::duration<float>(begin - lastFrame).count());
            lastFrame = begin;
            frame.secondView = source.secondView;
            frame.secondEye = vector(source.secondEye);
            if (source.streamed) renderer.SetLandscape(source.landscape);
            const bool timed = source.diagnostics && gpu.Info().gpuTimestamps && bool(gpu.SetGpuTiming(true));
            struct Scope
            {
                G::Device& gpu;
                bool enabled;
                ~Scope() { if (enabled) (void)gpu.SetGpuTiming(false); }
            } scope{gpu, timed};
            renderer.Profile(timed);
            renderer.Preview(frame, {source.target, {source.width, source.height, format}, G::Access::ColorAttachment},
                             {source.left, source.top, source.viewWidth, source.viewHeight});
            if (source.diagnostics)
            {
                PreviewDiagnostics stats{};
                stats.frame = serial;
                stats.provider = room ? (interior == Interior::Sponza ? "Sponza" : "Woodland chapel") :
                                        (source.landscape.world.id ? "Directed landscape" :
                                         source.streamed ? "Alder Basin" : "Alder Reach");
                stats.hasGpuTimers = timed;
                stats.hasDraws = true;
                stats.draws = renderer.GeometryDraws();
                if (timed) Collect(stats);
                stats.cpuMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - begin).count();
                if (room)
                {
                    const auto local = renderer.LocalLighting();
                    stats.triangles = renderer.TriangleCount() / std::max<std::uint64_t>(1, renderer.ShadowUpdates()[0]);
                    stats.arenaBytes = bytes + local.atlasBytes + local.maskBytes + renderer.Streaming().resident;
                    *source.diagnostics = stats;
                    return;
                }
                if (source.streamed)
                {
                    const auto stream = renderer.Streaming();
                    stats.revision = stream.revision;
                    stats.cells = stream.visible;
                    stats.trees = stream.individual;
                    stats.proxies = stream.proxies;
                    stats.triangles = stream.submitted;
                    stats.arenaBytes = stream.resident;
                    stats.peakBytes = stream.peak;
                    stats.uploadBytes = stream.uploaded;
                    stats.missed = stream.fallback;
                    stats.pages = stream.pages;
                    stats.pending = stream.pending;
                    stats.evictions = stream.evictions;
                    stats.transitions = stream.transitions;
                    stats.selected = stream.selected;
                    stats.denied = stream.denied;
                    stats.levels = stream.levels;
                    *source.diagnostics = stats;
                    return;
                }
                for (const auto& item : source.snapshot.objects)
                {
                    const auto id = item.mesh.value;
                    if (id == 101 || id == 103)
                        ++stats.trees;
                    if (id >= 101 && id <= 114)
                        stats.triangles += faces[id - 101];
                }
                stats.arenaBytes = bytes;
                *source.diagnostics = stats;
            }
        }

        void Play(PreviewStep& call)
        {
            if (call.begin)
            {
                game = std::make_unique<Meadow::Game>(call.snapshot, call.pack, call.scene, [&](std::uint64_t id) {
                    return call.collision ? call.collision(call.assets, id) : nullptr;
                });
                lift = jump = false;
            }
            if (!game || call.snapshot.tick < game->Snapshot().tick || call.snapshot.tick - game->Snapshot().tick > 8)
                throw std::runtime_error("Restart play after recreating the viewport");
            auto input = Meadow::ReadInput(call.input);
            lift |= input.lift;
            // Space belongs to the editor's pause command.
            using Key = NGIN::Platform::Key;
            jump |= call.input.focused && (call.input.Down(Key::J) || call.input.Pressed(Key::J));
            while (game->Snapshot().tick < call.snapshot.tick)
            {
                input.lift = std::exchange(lift, false);
                input.jump = std::exchange(jump, false);
                game->Step(input);
            }
            // The host retains its own allocation and ECS identity. Only
            // copy the simulated transforms for this particular fixed tick.
            const auto& src = game->Snapshot();
            if (call.snapshot.objects.Size() != src.objects.Size())
                throw std::runtime_error("Play object list changed");
            for (std::size_t i = 0; i < src.objects.Size(); ++i)
            {
                auto& dest = call.snapshot.objects[i];
                if (dest.id != src.objects[i].id)
                    throw std::runtime_error("Play object identity changed");
                dest.previous = src.objects[i].previous;
                dest.current = src.objects[i].current;
            }
            call.eye = game->Eye();
            call.forward = game->Forward();
            status = game->Status();
            call.status = status.c_str();
        }
    };

    auto Guard(auto op) noexcept -> const char*
    {
        try
        {
            op();
            return nullptr;
        }
        catch (const std::exception& e)
        {
            thread_local char message[512];
            std::snprintf(message, sizeof(message), "%s", e.what());
            return message;
        }
        catch (...)
        {
            return "Unknown Alder Reach preview error";
        }
    }

    auto Create(G::Device& device, G::Format format, void*& out) noexcept -> const char*
    {
        out = nullptr;
        return Guard([&] { out = new Preview(device, format); });
    }
    auto Draw(void* ctx, const PreviewFrame& frame) noexcept -> const char*
    {
        return Guard([&] { static_cast<Preview*>(ctx)->Draw(frame); });
    }
    bool Pick(void* ctx, const PreviewRay& ray, PreviewHit& hit) noexcept
    {
        try
        {
            hit.tree = static_cast<Preview*>(ctx)->renderer.PickTree(ray.origin, ray.direction, hit.position);
            return hit.tree != 0;
        }
        catch (...) { return false; }
    }
    auto Play(void* ctx, PreviewStep& call) noexcept -> const char*
    {
        return Guard([&] { static_cast<Preview*>(ctx)->Play(call); });
    }
    void Destroy(void* ctx) noexcept
    {
        auto* p = static_cast<Preview*>(ctx);
        if (p)
            Guard([&] { p->renderer.Drain(); });
        delete p;
    }
    template<Interior Kind>
    auto CreateInterior(G::Device& device, G::Format format, void*& out) noexcept -> const char*
    {
        if (auto error = Create(device, format, out)) return error;
        static_cast<Preview*>(out)->interior = Kind;
        return nullptr;
    }

    auto Select(const NGIN::Scene::Document& document) -> const PreviewProvider*;
} // namespace

#if defined(_WIN32)
extern "C" __declspec(dllexport)
#else
extern "C" __attribute__((visibility("default")))
#endif
const NGIN::Editor::PreviewProvider* NGIN_GetPreviewProvider() noexcept
{
    using Provider = NGIN::Editor::PreviewProvider;
    static constexpr Provider provider{
        Provider::Version,
        Create,
        Draw,
        Destroy,
        [](float x, float z, const NGIN::Scene::Landscape&) noexcept { return Meadow::Ground(x, z); },
        Pick,
        Play,
        true,
        "meadowBasin",
        [](float x, float z, const NGIN::Scene::Landscape& edits) noexcept { return Meadow::BasinHeight(x, z, edits); },
        {1536.f, 2560.f},
        true,
        false,
        true,
        true,
        false,
        true,
        true, {}, {}, Select};
    return &provider;
}

namespace
{
    auto Select(const NGIN::Scene::Document& document) -> const PreviewProvider*
    {
        static constexpr auto room = [](bool chapel) {
            PreviewProvider p{};
            p.version = PreviewProvider::Version;
            p.create = chapel ? CreateInterior<Interior::Chapel> : CreateInterior<Interior::Sponza>;
            p.draw = Draw;
            p.destroy = Destroy;
            p.groundHeight = [](float, float, const NGIN::Scene::Landscape&) noexcept { return 0.f; };
            p.supportsLocalLandscape = false;
            p.supportsWeather = p.supportsSunViews = p.supportsPostProcessing = true;
            p.supportsSurfaceGI = p.supportsLights = p.supportsRendering = true;
            p.weather = {chapel ? 116.f : 78.f, chapel ? 32.f : 69.f, 1, .18f,
                         chapel ? .58f : 0.f, 0, chapel ? 1.55f : 1.95f};
            return p;
        };
        static constexpr auto chapel = room(true), sponza = room(false);
        switch (Meadow::InteriorOf(document))
        {
        case Interior::Sponza: return &sponza;
        case Interior::Chapel: return &chapel;
        default: return NGIN_GetPreviewProvider();
        }
    }
}
