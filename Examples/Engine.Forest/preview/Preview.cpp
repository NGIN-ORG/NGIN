#include <NGIN/Editor/Preview.hpp>
#include "../src/Ambience.hpp"
#include "../src/Game.hpp"
#include "../src/Mesh.hpp"
#include <NGIN/Renderer/Woodland/Renderer.hpp>
#include "../src/Selection.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <memory>
#include <string>

namespace
{
    namespace G = NGIN::Graphics;
    using namespace Forest;
    using NGIN::Editor::PreviewFrame;
    using NGIN::Editor::PreviewStep;

    struct Session
    {
        Route route;
        Game game;
        Ambience ambience;
        bool muted{}, listen{}, reload{}, replacedMesh{};
        std::string status;

        explicit Session(const PreviewStep& call)
            : route(call.snapshot, call.document->landscape), game(false, &route), ambience(route) {}

        void Step(PreviewStep& call)
        {
            reload |= game.Update(call.input, call.elapsed);
            if (call.input.Pressed(P::Key::M)) muted = !muted;
            // Headless verification and scripted input have no client extent.
            listen = !muted && call.input.focused && call.input.width && call.input.height &&
                     !game.Paused() && !game.Voxel() && !call.paused;
            if (!listen) ambience.Silence();
            const auto eye = game.Eye(), forward = game.Forward();
            call.eye = {eye.x, eye.y, eye.z};
            call.forward = {forward.x, forward.y, forward.z};
            call.fov = 2.f * std::atan(game.TanHalfFov());
            status = "Briar   Amber " + std::to_string(game.Collected()) + "/5   Tab guide   M sound";
            call.status = status.c_str();
        }
    };

    struct Preview
    {
        Renderer renderer;
        G::Device& gpu;
        G::Format format;
        NGIN::World::Snapshot snapshot;
        NGIN::Scene::Landscape landscape;
        Lanterns lights{};
        NGIN::Memory::Scoped<Grove> grove;
        std::unique_ptr<Session> play;

        void Play(PreviewStep& call)
        {
            if (call.begin)
            {
                if (!call.document) throw std::runtime_error("Missing Briar play document");
                play = std::make_unique<Session>(call);
            }
            if (!play) throw std::runtime_error("Missing Briar player");
            play->Step(call);
        }

        void Stop() noexcept
        {
            // Voxel edits belong to the game. Reload the authored forest if
            // the game switched away from the editor's landmark mesh.
            if (play && (play->replacedMesh || play->reload)) grove.Reset();
            play.reset();
        }

        Preview(G::Device& device, G::Format output) : renderer(device, 2048), gpu(device), format(output) {}

        static auto Vector(auto v) -> Vec3 { return {float(v[0]), float(v[1]), float(v[2])}; }

        auto Pick(const NGIN::Editor::PreviewRay& ray, NGIN::Editor::PreviewHit& hit) const -> bool
        {
            if (!grove) return false;
            const auto eye = Vector(ray.origin), direction = Vector(ray.direction);
            const auto at = Select(*grove, Route(snapshot, landscape), eye, direction);
            const auto p = eye + direction * at.distance;
            hit = {at.object, {p.x,p.y,p.z}, at.tree};
            return true;
        }

        std::uint64_t serial{};
        void Draw(const PreviewFrame& source)
        {
            // Previous poses, clock, wind and camera edits never invalidate the static mesh.
            const auto same = [](const NGIN::World::Instance& a, const NGIN::World::Instance& b) {
                return a.id == b.id && a.mesh == b.mesh && a.current == b.current && a.tint == b.tint;
            };
            const bool terrain = !grove || !std::ranges::equal(landscape.strokes, source.landscape.strokes) ||
                                 !std::ranges::equal(landscape.trees, source.landscape.trees);
            if (terrain || !std::ranges::equal(snapshot.objects, source.snapshot.objects, same))
            {
                const Route route(source.snapshot, source.landscape);
                if (terrain) grove = NGIN::Memory::MakeScoped<Grove>(source.landscape);
                const Mesh landmarks(*grove, false, &route, Mesh::Part::Landmarks);
                if (terrain || !renderer.UpdateLandmarks(landmarks))
                {
                    Mesh world(*grove, false);
                    world.AppendLandmarks(landmarks);
                    renderer.Load(world, true);
                }
                snapshot = source.snapshot;
                landscape = source.landscape;
                lights = route.Lights();
            }
            Frame frame{Vector(source.eye), Vector(source.forward), float(source.seconds),
                        1.f, source.landscape.wind, float(source.tanHalfFov), true, {}, {}, {}};
            frame.lamps = lights;
            if (source.playing && play)
            {
                auto& game = play->game;
                if (play->reload)
                {
                    play->replacedMesh = true;
                    renderer.Load(Mesh(game.World(), game.Voxel(), game.Landmarks()), !game.Voxel());
                    play->reload = false;
                }
                frame = game.Extract(source.viewWidth, source.viewHeight);
                if (play->listen) play->ambience.Listen(frame);
            }
            frame.debug = unsigned(source.view);
            const bool timed = source.diagnostics && gpu.Info().gpuTimestamps && bool(gpu.SetGpuTiming(true));
            struct TimingScope
            {
                G::Device& gpu;
                bool enabled;
                ~TimingScope() { if (enabled) (void)gpu.SetGpuTiming(false); }
            } timing{gpu, timed};
            renderer.Preview(frame, {source.target, {source.width, source.height, format}, G::Access::ColorAttachment},
                             {source.left, source.top, source.viewWidth, source.viewHeight});
            if (source.diagnostics)
            {
                const auto stats = renderer.Resident();
                double us = -1;
                if (timed)
                {
                    const auto samples = gpu.DrainGpuTimings();
                    if (samples && !samples->empty())
                    {
                        us = 0;
                        for (const auto& sample : *samples)
                            if (sample.point == samples->back().point) us += sample.nanoseconds * .001;
                    }
                }
                *source.diagnostics = {stats.active,stats.refined,stats.trees,stats.triangles,
                                       stats.arenaBytes,stats.uploaded,stats.missed,us};
                source.diagnostics->provider = "Briar";
                source.diagnostics->frame = ++serial;
                source.diagnostics->hasGpuTimers = timed;
            }
        }
    };

    auto Guard(auto operation) noexcept -> const char*
    {
        try
        {
            operation();
            return nullptr;
        }
        catch (const std::exception& e)
        {
            thread_local char message[512];
            std::snprintf(message, sizeof(message), "%s", e.what());
            return message;
        }
        catch (...) { return "Unknown Briar renderer error"; }
    }

    auto Create(G::Device& device, G::Format format, void*& context) noexcept -> const char*
    {
        context = nullptr;
        return Guard([&] { context = new Preview(device, format); });
    }

    auto Draw(void* context, const PreviewFrame& frame) noexcept -> const char*
    {
        return Guard([&] { static_cast<Preview*>(context)->Draw(frame); });
    }

    auto Pick(void* context, const NGIN::Editor::PreviewRay& ray, NGIN::Editor::PreviewHit& hit) noexcept -> bool
    {
        try { return context && static_cast<Preview*>(context)->Pick(ray,hit); }
        catch (...) { return false; }
    }

    auto Play(void* context, PreviewStep& call) noexcept -> const char*
    {
        return Guard([&] { static_cast<Preview*>(context)->Play(call); });
    }

    void Stop(void* context) noexcept
    {
        static_cast<Preview*>(context)->Stop();
    }

    void Destroy(void* context) noexcept
    {
        auto* preview = static_cast<Preview*>(context);
        if (preview) Guard([&] { preview->renderer.Drain(); });
        delete preview;
    }
}

#if defined(_WIN32)
extern "C" __declspec(dllexport)
#else
extern "C" __attribute__((visibility("default")))
#endif
const NGIN::Editor::PreviewProvider* NGIN_GetPreviewProvider() noexcept
{
    using Provider = NGIN::Editor::PreviewProvider;
    static constexpr Provider provider{
        .version = Provider::Version, .create = Create, .draw = Draw, .destroy = Destroy,
        .groundHeight = Forest::Height, .pick = Pick, .play = Play, .stop = Stop, .originMesh = Forest::Woodland};
    return &provider;
}
