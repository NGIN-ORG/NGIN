#include "../src/Shop.hpp"
#include "../src/Player.hpp"
#include <NGIN/Editor/Preview.hpp>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <stdexcept>

namespace
{
    namespace G = NGIN::Graphics;
    using namespace NGIN::Editor;

    struct Preview
    {
        G::Device& gpu;
        G::Format format;
        std::unique_ptr<AfterHours::Renderer> renderer;
        std::uint64_t serial{}, revision{};
        double lastTime{};
        AfterHours::ShopPicker picker;
        std::uint64_t geometry{};
        AfterHours::PlayOptions options;
        std::unique_ptr<AfterHours::Player> player;
        AfterHours::Frame current{};
        std::string status;

        static auto Lift(std::span<const NGIN::Scene::Object> objects) -> float
        {
            for (const auto& object : objects)
                if (object.id == 9001)
                    return std::clamp(float(object.local(1,3)), 0.f, AfterHours::Lift);
            return AfterHours::Lift;
        }

        void Play(PreviewStep& call)
        {
            if (call.begin)
            {
                if (!call.document) throw std::runtime_error("Missing play document");
                const auto& nodes = call.document->objects;
                options.frame.shutter = options.settings.lab ? 0.f : Lift({nodes.data(), nodes.Size()});
                player = std::make_unique<AfterHours::Player>(options, *call.document, gpu);
            }
            if (!player) throw std::runtime_error("Missing After Hours player");
            player->Input(call.input, call.elapsed);
            current = player->Next(call.elapsed, float(options.width) / options.height, unsigned(call.snapshot.tick));
            call.eye = current.eye;
            call.forward = current.forward;
            call.fov = player->camera.fov;
            status = options.settings.lab ? "Colour lab   L move ball" : "After Hours   O shutter   L cart";
            if (!player->active.empty())
            {
                const auto& light = player->active[player->selected];
                status += "   Tab light " + std::to_string(light.id) + (light.enabled ? " on" : " off");
            }
            call.status = status.c_str();
        }

        void Stop()
        {
            if (player && player->weld && renderer) renderer->Drain();
            current = {};
            player.reset();
        }

        void Draw(const PreviewFrame& source)
        {
            const auto start = std::chrono::steady_clock::now();
            const auto mode = NGIN::Renderer::ParseIndirect(
                NGIN::Editor::PreviewIndirectNames[unsigned(source.rendering.indirect)]);
            if (!source.document || !source.module) throw std::runtime_error("Missing trusted preview location");
            const auto directory = source.module->parent_path().parent_path();
            const auto& data = source.document->authoring;
            const bool lab = data.Annotation("afterHoursLab") == "true";
            const bool bench = data.Annotation("afterHoursBench") == "true";
            options.width = source.viewWidth;
            options.height = source.viewHeight;
            options.effects = bench ? directory / "programs" : std::filesystem::path{};
            auto& settings = options.settings;
            settings.lab = lab;
            settings.switchable = true;
            settings.indirect = mode;
            options.frame.aa = AfterHours::Antialias(source.rendering.aa);
            options.frame.fog = options.frame.glass = !lab;
            // A committed geometry edit invalidates both GPU assets and the hit
            // index. Keep the existing renderer throughout a tentative drag.
            const auto next = source.editing && renderer ? geometry : AfterHours::ShopRevision(source.objects);
            const bool rebuild = !renderer || geometry != next;
            if (rebuild)
            {
                if (renderer) renderer->Drain();
                renderer.reset();
                picker = {};
                if (!AfterHours::HasShopGeometry(source.objects)) return;
                renderer = std::make_unique<AfterHours::Renderer>(gpu, format, directory, settings,
                    AfterHours::Shop(directory, settings, source.objects, &picker));
                geometry = next;
            }
            renderer->SelectIndirect(mode);
            AfterHours::Frame frame = source.playing ? current : options.frame;
            frame.surfaceBatches = source.rendering.surface.batches;
            frame.surfaceSlices = source.rendering.surface.slices;
            if (!source.playing)
            {
                for (unsigned i = 0; i < 3; ++i)
                {
                    frame.eye[i] = float(source.eye[i]);
                    frame.forward[i] = float(source.forward[i]);
                }
                frame.tanHalfFov = float(source.tanHalfFov);
                frame.time = float(source.seconds);
                frame.lights = source.lights;
                frame.motion = AfterHours::Motion(lab, options.ballX, frame.lights);
                frame.shutter = lab ? 0.f : Lift(source.objects);
            }
            frame.shadowResolution = source.rendering.shadowSize;
            frame.shadows = source.rendering.shadowBudget;
            frame.shadowPolicy = source.rendering.fixedResolution ? NGIN::Renderer::ShadowPolicy::Resolution
                                                                  : NGIN::Renderer::ShadowPolicy::Coverage;
            if (source.lighting == PreviewLighting::Direct) frame.rays = 0;
            frame.display.post = source.postProcessing;
            frame.display.freeze = source.freezeExposure;
            frame.display.view = NGIN::Renderer::PostView(source.postDebug);
            frame.display.cut |= rebuild || source.seconds < lastTime;
            frame.display.elapsed = float(std::clamp(source.seconds - lastTime, 0., .25));
            lastTime = source.seconds;
            const auto result = renderer->Draw(frame, source.target, source.width, source.height,
                                               {source.left, source.top, source.viewWidth, source.viewHeight});
            picker.lift = frame.shutter;
            picker.cart = result.motion;
            ++serial;
            if (result.rebuilt) ++revision;
            if (auto* stats = source.diagnostics)
            {
                stats->provider = lab ? "Colour lab" : bench ? "Welding bench" : "After Hours";
                stats->frame = serial;
                stats->revision = revision;
                stats->hasDraws = true;
                stats->draws = result.draws;
                stats->triangles = result.triangles;
                stats->arenaBytes = result.textureBytes + result.local.atlasBytes + result.local.maskBytes;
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
        catch (const std::exception& e)
        {
            thread_local char message[512];
            std::snprintf(message, sizeof(message), "%s", e.what());
            return message;
        }
        catch (...) { return "Unknown After Hours preview error"; }
    }

    auto Create(G::Device& gpu, G::Format format, void*& out) noexcept -> const char*
    {
        out = nullptr;
        return Guard([&] { out = new Preview{gpu, format}; });
    }

    auto Draw(void* ctx, const PreviewFrame& frame) noexcept -> const char*
    {
        return Guard([&] { static_cast<Preview*>(ctx)->Draw(frame); });
    }

    auto Pick(void* ctx, const PreviewRay& ray, PreviewHit& hit) noexcept -> bool
    {
        hit.object = static_cast<Preview*>(ctx)->picker.Pick(ray.origin, ray.direction, hit.position);
        return true;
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
        auto* preview = static_cast<Preview*>(ctx);
        if (preview && preview->renderer) Guard([&] { preview->renderer->Drain(); });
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
        .groundHeight = [](float, float, const NGIN::Scene::Landscape&) noexcept { return 0.f; },
        .pick = Pick, .play = Play,
        .supportsLocalLandscape = false,
        .supportsPostProcessing = true,
        .supportsSurfaceGI = true,
        .supportsLights = true, .supportsRendering = true,
        .defaults = {.indirect = NGIN::Editor::PreviewIndirect::Probes,
                     .surface = NGIN::Renderer::Interior::Providers.surface},
        .stop = Stop, .indirectMask = NGIN::Renderer::Interior::Providers.mask
    };
    return &provider;
}
