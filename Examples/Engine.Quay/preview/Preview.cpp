#include "../src/Player.hpp"
#include <NGIN/Editor/Preview.hpp>
#include <chrono>
#include <cstdio>

namespace
{
    using namespace Quay;
    using namespace NGIN::Editor;

    struct Preview
    {
        G::Device& gpu;
        G::Format format;
        std::unique_ptr<Renderer> renderer;
        std::unique_ptr<Player> player;
        Snapshot placement;
        std::vector<NGIN::Scene::Light> fixtures;
        std::uint64_t tick{}, serial{}, revision{}, triangles{};
        double lastTime{};

        void Step(PreviewStep& call)
        {
            if (call.begin)
            {
                if (!call.document) throw std::runtime_error("Missing pier scene");
                player = std::make_unique<Player>(call.snapshot, call.document->landscape);
                tick = call.snapshot.tick;
            }
            if (!player || tick > call.snapshot.tick || call.snapshot.tick - tick > NGIN::World::World::MaxCatchUpSteps)
                throw std::runtime_error("Unexpected pier timeline discontinuity");
            player->Advance(call.input, unsigned(call.snapshot.tick - tick));
            tick = call.snapshot.tick;
            const auto pose = player->walker.Camera();
            call.eye = {pose.eye.X(), pose.eye.Y(), pose.eye.Z()};
            call.forward = {std::sin(pose.yaw) * std::cos(pose.pitch), std::sin(pose.pitch),
                            -std::cos(pose.yaw) * std::cos(pose.pitch)};
            call.fov = 2 * std::atan(pose.tanHalfFov);
            call.status = player->walker.Reach() ? (player->walker.open ? "Pier 07   /   E close" : "Pier 07   /   E open")
                                                : "Pier 07   /   WASD walk   /   RMB look   /   R restart";
        }

        void Draw(const PreviewFrame& source)
        {
            const auto start = std::chrono::steady_clock::now();
            const bool changed = !std::ranges::equal(placement.objects, source.snapshot.objects) ||
                                 !std::ranges::equal(fixtures, source.lights);
            if (!renderer || (changed && !source.editing))
            {
                if (!source.module) throw std::runtime_error("Missing trusted preview location");
                placement = source.snapshot;
                fixtures.assign(source.lights.begin(), source.lights.end());
                const auto model = Build(placement, fixtures);
                if (renderer) renderer->Drain();
                renderer = std::make_unique<Renderer>(gpu, model);
                renderer->SetDisplayDirectory(source.module->parent_path().parent_path());
                triangles = model.indices.size() / 3;
                ++revision;
            }
            Pose pose{};
            if (source.playing && player)
                pose = player->walker.Camera();
            else
            {
                const auto& f = source.forward;
                pose.eye = V{float(source.eye[0]), float(source.eye[1]), float(source.eye[2])};
                pose.yaw = float(std::atan2(f[0], -f[2]));
                pose.pitch = float(std::asin(std::clamp(f[1], -1., 1.)));
                pose.tanHalfFov = float(source.tanHalfFov);
                pose.time = float(source.seconds);
            }
            Illuminate(pose, source.lights, placement);
            pose.display.post = source.postProcessing;
            if (pose.display.post.automatic) pose.exposure = 1;
            pose.display.freeze = source.freezeExposure;
            pose.display.view = NGIN::Renderer::PostView(source.postDebug);
            pose.display.cut = !serial || pose.time < lastTime;
            pose.display.elapsed = float(std::clamp(pose.time - lastTime, 0., .25));
            lastTime = pose.time;
            renderer->DrawView(pose, source.target, format, {source.left, source.top, source.viewWidth, source.viewHeight});
            ++serial;
            if (auto* stats = source.diagnostics)
            {
                stats->provider = "Pier 07";
                stats->frame = serial;
                stats->revision = revision;
                stats->triangles = triangles;
                stats->cpuMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
            }
        }
    };

    auto Guard(auto op) noexcept -> const char*
    {
        try
        {
            op();
            return nullptr;
        }
        catch (const std::exception& error)
        {
            thread_local char message[512];
            std::snprintf(message, sizeof(message), "%s", error.what());
            return message;
        }
        catch (...) { return "Unknown pier preview error"; }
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
        .version = Provider::Version,
        .create = [](G::Device& gpu, G::Format format, void*& out) noexcept
        {
            out = nullptr;
            return Guard([&] { out = new Preview{gpu, format}; });
        },
        .draw = [](void* ctx, const PreviewFrame& frame) noexcept
        { return Guard([&] { static_cast<Preview*>(ctx)->Draw(frame); }); },
        .destroy = [](void* ctx) noexcept
        {
            auto* preview = static_cast<Preview*>(ctx);
            if (preview && preview->renderer) Guard([&] { preview->renderer->Drain(); });
            delete preview;
        },
        .groundHeight = [](float, float, const NGIN::Scene::Landscape&) noexcept { return 0.f; },
        .play = [](void* ctx, PreviewStep& step) noexcept
        { return Guard([&] { static_cast<Preview*>(ctx)->Step(step); }); },
        .supportsLocalLandscape = false,
        .supportsPostProcessing = true,
        .supportsLights = true,
        .stop = [](void* ctx) noexcept { static_cast<Preview*>(ctx)->player.reset(); }};
    return &provider;
}
