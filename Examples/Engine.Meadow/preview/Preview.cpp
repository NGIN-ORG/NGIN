#include "../src/Rooms.hpp"
#include "RoomPicker.hpp"
#include <NGIN/Renderer/Terrain/Renderer.hpp>
#include "../src/PlayControls.hpp"
#include "../src/Basin.hpp"
#include "../src/WorldView.hpp"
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
        Meadow::RoomLayout layout;
        Meadow::RoomPicker picker;
        std::uint64_t roomRevision{};
        PreviewIndirect indirect{};
        NGIN::Scene::SurfaceQuality surface{};
        bool loaded{}, streamed{}, rowan{}, restoreLighting{};
        std::filesystem::path directory;
        Meadow::ReachControls controls;
        std::uint64_t started{};
        Meadow::Navigation navigation{};
        Meadow::Lighting playLighting;
        Meadow::Weather playWeather;
        unsigned overlay{};
        float door{.76f};
        double seconds{};
        NGIN::Scene::Landscape playLandscape;
        std::unique_ptr<Meadow::WorldEffects> effects;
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

        void LoadRoom(Meadow::RoomLayout next, bool doorOnly = false)
        {
            const bool sponza = interior == Interior::Sponza;
            Meadow::ArchitectureRanges ranges;
            auto models = next.Build(directory, sponza, door, &ranges);
            // Only a hinge animation can retain the chapel landscape and
            // selectively update the GI cache. Edits change static casters too.
            if (doorOnly)
                renderer.ReplaceArchitecture(models);
            else if (sponza)
                renderer.Load(models);
            else
            {
                Meadow::StreamSettings settings;
                settings.chapel = true;
                Meadow::OpenWorld(renderer, directory / "trees.bin", settings, &models);
            }
            bytes = 0;
            for (const auto& m : models.models)
                bytes += m.vertices.size() * sizeof(Meadow::Vertex) + m.indices.size() * 4 +
                         m.albedo.size() + m.normal.size();
            building = {};
            Meadow::PlaceArchitecture(building, models);
            picker.Adopt(std::move(models), std::move(ranges));
            layout = std::move(next);
            ++roomRevision;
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
                directory = kit.parent_path();
                streamed = source.streamed;
                rowan = streamed && source.document && source.document->authoring.Annotation("meadowEffects") == "true";
                renderer.SetDisplayDirectory(kit.parent_path());
                if (interior != Interior::None)
                {
                    if (!source.document) throw std::runtime_error("Missing scene document");
                    LoadRoom(Meadow::RoomLayout::Read(*source.document, source.objects));
                }
                else if (source.streamed)
                {
                    Meadow::StreamSettings settings;
                    settings.size = rowan ? Meadow::LandscapeSize::Sector : Meadow::LandscapeSize::Reach;
                    settings.authored = true;
                    Meadow::OpenWorld(renderer, kit, settings);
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
            if (room && !source.playing && !source.editing && source.document)
            {
                auto next = Meadow::RoomLayout::Read(*source.document, source.objects);
                if (layout != next) LoadRoom(std::move(next));
            }
            renderer.SetAntialias(R::Antialias(source.rendering.aa));
            if (restoreLighting && interior == Interior::Chapel && door != .76f)
            {
                door = .76f;
                LoadRoom(layout, true);
            }
            if ((room || source.streamed) && !source.playing &&
                (restoreLighting || source.lighting != lighting || indirect != source.rendering.indirect ||
                 surface != source.rendering.surface))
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
                indirect = source.rendering.indirect;
                settings.indirect = R::ParseIndirect(PreviewIndirectNames[unsigned(indirect)]);
                surface = source.rendering.surface;
                if (room) settings.SelectBudget({surface.rays, surface.history, surface.settle});
                renderer.SetLighting(settings);
                playLighting = settings;
                lighting = source.lighting;
                restoreLighting = false;
            }
            auto vector = [](auto v) { return std::array<float, 3>{float(v[0]), float(v[1]), float(v[2])}; };
            const auto time = source.playing && (room || streamed) ? seconds : source.seconds;
            Meadow::Frame frame{vector(source.eye),
                                vector(source.forward),
                                float(source.tanHalfFov),
                                float(time) * source.landscape.wind,
                                unsigned(source.view),
                                room ? building : source.snapshot,
                                source.pack};
            const auto& w = source.weather;
            frame.weather = {w.azimuth, w.elevation, w.intensity, w.cloud, w.fog, w.wetness,
                             w.exposure, w.wind, w.quality};
            frame.elapsed = time;
            frame.weather.ravine = room || source.streamed;
            frame.weather.reflections = !room;
            frame.weather.localLights = source.lights;
            frame.weather.localShadowSize = source.rendering.shadowSize;
            frame.weather.localShadowBudget = source.rendering.shadowBudget;
            frame.weather.shadowPolicy = source.rendering.fixedResolution ? R::ShadowPolicy::Resolution : R::ShadowPolicy::Coverage;
            frame.weather.localMode = R::LocalMode::Clustered;
            if (room && indirect == PreviewIndirect::Surface)
                frame.weather.surfaceFilter = surface.filter;
            if (source.playing && (room || streamed))
            {
                frame.weather.azimuth += playWeather.azimuth;
                frame.weather.contact = playWeather.contact;
                frame.weather.surfaceFilter = playWeather.surfaceFilter;
                frame.debug = overlay;
                if (interior == Interior::Chapel && !playLighting.lamps)
                    frame.weather.localMode = R::LocalMode::Off;
            }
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
                    stats.revision = roomRevision;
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

        auto Floor(float x, float z) const -> float
        {
            if (interior == Interior::Sponza) return 0.f;
            if (interior == Interior::Chapel)
                return Meadow::ChapelFootprint(x, z) ? Meadow::ChapelY : std::max(0.f, Meadow::BasinHeight(x, z));
            const auto height = Meadow::BasinHeight(x, z, playLandscape);
            return playLandscape.world.id ? height : std::max(0.f, height);
        }

        void Explore(PreviewStep& call)
        {
            using Key = NGIN::Platform::Key;
            const bool sponza = interior == Interior::Sponza, chapel = interior == Interior::Chapel;
            const auto floor = [this](float x, float z) { return Floor(x, z); };
            const auto& input = call.input;
            if (call.begin)
            {
                if (!call.document) throw std::runtime_error("Missing play document");
                playLandscape = call.document->landscape;
                playWeather = {};
                playWeather.azimuth = 0;
                if (sponza || chapel) playWeather.surfaceFilter = surface.filter;
                overlay = 0;
                if (rowan)
                {
                    effects = std::make_unique<Meadow::WorldEffects>(gpu, directory / "programs", floor, playLandscape.wind);
                    renderer.SetSceneLayer(effects.get());
                }
            }
            seconds += call.elapsed;
            if (call.begin || input.Pressed(Key::R))
            {
                seconds = 0;
                if (effects) effects->Reset();
                if (playLandscape.camera.Size()) navigation = {playLandscape.camera[0]};
                else if (chapel) navigation = {Meadow::ChapelCamera("sanctuary")};
                else if (sponza) navigation = {{0, 9.7f, 1.53f, -.5f, -1.55334f, .192f, 1.15f}};
                else navigation = {Meadow::BasinCamera("lookout", 0, !rowan)};
            }
            const auto changes = Meadow::AdjustLighting(input, call.elapsed, playLighting, playWeather,
                                                        overlay, sponza, chapel);
            if (changes.provider && (sponza || chapel))
                playLighting.SelectBudget({surface.rays, surface.history, surface.settle});
            if (changes.Rebind()) renderer.SetLighting(playLighting);
            if (chapel && input.Pressed(Key::O))
            {
                door = door > .5f ? 0.f : 1.f;
                LoadRoom(layout, true);
            }
            const bool large = streamed && !rowan;
            navigation.Move(input, call.elapsed, !sponza, sponza ? 127.f : large ? 1535.f : 511.f,
                            sponza ? 127.f : large ? 2559.f : 511.f, floor, effects.get(), seconds);
            const auto& pose = navigation.pose;
            call.eye = {pose.x, pose.y, pose.z};
            call.forward = navigation.Forward();
            call.fov = pose.fov;
            if (effects && input.Pressed(Key::Space))
                effects->Impact(seconds, pose.x + call.forward[0] * 3.5f, pose.z + call.forward[2] * 3.5f);
            call.status = chapel ? "Chapel   O door   L lamps   G walk   R reset" :
                          sponza ? "Sponza   P surface/probes   H hybrid   C DDGI   V Split RC   I lighting" :
                          rowan ? "Rowan Mere   G walk   Space impact   Q/E altitude   R reset" :
                                  "WASD move   G walk   Q/E altitude   Shift fast   R reset";
            if ((sponza || chapel) && playLighting.indirect == R::IndirectMode::SurfaceCache &&
                playLighting.view == Meadow::LightingView::Surface)
            {
                status = chapel ? "Chapel   O door   L lamps" : "Sponza   P probes   H hybrid   C DDGI   V Split RC";
                status += "   B filter   ";
                status += NGIN::Scene::SurfaceFilters[unsigned(playWeather.surfaceFilter)];
                status += playLighting.settle ? " / settle" : " / live";
                call.status = status.c_str();
            }
        }

        void Stop()
        {
            game.reset();
            restoreLighting = true;
            if (effects)
            {
                renderer.SetSceneLayer(nullptr);
                renderer.Drain();
                effects.reset();
            }
            playLandscape = {};
        }

        void Play(PreviewStep& call)
        {
            if (streamed || interior != Interior::None) return Explore(call);
            if (call.begin || call.input.Pressed(NGIN::Platform::Key::R))
            {
                game = std::make_unique<Meadow::Game>(call.snapshot, call.pack, call.scene, [&](std::uint64_t id) {
                    return call.collision ? call.collision(call.assets, id) : nullptr;
                });
                controls = {};
                started = call.snapshot.tick;
            }
            const auto tick = call.snapshot.tick - started;
            if (!game || tick < game->Snapshot().tick || tick - game->Snapshot().tick > NGIN::World::World::MaxCatchUpSteps)
                throw std::runtime_error("Restart play after recreating the viewport");
            controls.Read(call.input);
            while (game->Snapshot().tick < tick) game->Step(controls.Consume());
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
            call.fov = 1.04f;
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
            auto& view = *static_cast<Preview*>(ctx);
            if (view.interior != Interior::None)
            {
                hit.object = view.picker.Pick(ray.origin, ray.direction, hit.position);
                return true;
            }
            hit.tree = view.renderer.PickTree(ray.origin, ray.direction, hit.position);
            return hit.tree != 0;
        }
        catch (...) { return false; }
    }
    auto Play(void* ctx, PreviewStep& call) noexcept -> const char*
    {
        return Guard([&] { static_cast<Preview*>(ctx)->Play(call); });
    }
    void Stop(void* ctx) noexcept
    {
        Guard([&] { static_cast<Preview*>(ctx)->Stop(); });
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
        true, {}, {}, Select, Stop};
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
            p.pick = Pick;
            p.play = Play;
            p.stop = Stop;
            p.groundHeight = [](float, float, const NGIN::Scene::Landscape&) noexcept { return 0.f; };
            p.supportsLocalLandscape = false;
            p.supportsWeather = p.supportsSunViews = p.supportsPostProcessing = true;
            p.supportsSurfaceGI = p.supportsLights = p.supportsRendering = true;
            const auto providers = R::Terrain::Providers(true, chapel);
            p.indirectMask = providers.mask;
            p.defaults.surface = providers.surface;
            p.weather = {chapel ? 116.f : 78.f, chapel ? 32.f : 69.f, 1, .18f,
                         chapel ? .58f : 0.f, 0, chapel ? 1.55f : 1.95f};
            return p;
        };
        static constexpr auto chapel = room(true), sponza = room(false);
        if (document.authoring.Annotation("meadowEffects") == "true")
        {
            static const auto rowan = [] {
                auto p = *NGIN_GetPreviewProvider();
                p.streamExtent = {512.f, 512.f};
                p.supportsSurfaceGI = true;
                return p;
            }();
            return &rowan;
        }
        switch (Meadow::InteriorOf(document))
        {
        case Interior::Sponza: return &sponza;
        case Interior::Chapel: return &chapel;
        default: return NGIN_GetPreviewProvider();
        }
    }
}
