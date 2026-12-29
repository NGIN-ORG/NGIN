#include "../src/Renderer.hpp"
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

        void Draw(const PreviewFrame& source)
        {
            const auto start = std::chrono::steady_clock::now();
            const auto mode = source.rendering.probes ? NGIN::Renderer::IndirectMode::IrradianceProbes
                                                       : NGIN::Renderer::IndirectMode::SurfaceCache;
            if (!renderer)
            {
                AfterHours::Settings settings;
                settings.switchable = true;
                settings.indirect = mode;
                if (!source.module) throw std::runtime_error("Missing trusted preview location");
                renderer = std::make_unique<AfterHours::Renderer>(gpu, format, source.module->parent_path().parent_path(), settings);
            }
            renderer->SelectIndirect(mode);
            AfterHours::Frame frame;
            for (unsigned i = 0; i < 3; ++i)
            {
                frame.eye[i] = float(source.eye[i]);
                frame.forward[i] = float(source.forward[i]);
            }
            frame.tanHalfFov = float(source.tanHalfFov);
            frame.time = float(source.seconds);
            frame.aa = AfterHours::Antialias(source.rendering.aa);
            frame.lights = source.lights;
            if (source.lighting == PreviewLighting::Direct) frame.rays = 0;
            for (const auto& object : source.objects)
                if (object.id == 9001) frame.shutter = std::clamp(float(object.local(1,3)), 0.f, 2.45f);
            frame.display.post = source.postProcessing;
            frame.display.freeze = source.freezeExposure;
            frame.display.view = NGIN::Renderer::PostView(source.postDebug);
            frame.display.cut = !serial || source.seconds < lastTime;
            frame.display.elapsed = float(std::clamp(source.seconds - lastTime, 0., .25));
            lastTime = source.seconds;
            const auto result = renderer->Draw(frame, source.target, source.width, source.height,
                                               {source.left, source.top, source.viewWidth, source.viewHeight});
            ++serial;
            if (result.rebuilt) ++revision;
            if (auto* stats = source.diagnostics)
            {
                stats->provider = "After Hours";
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
        .supportsLocalLandscape = false,
        .supportsPostProcessing = true,
        .supportsSurfaceGI = true,
        .supportsLights = true, .supportsRendering = true, .defaults = {.probes = true}
    };
    return &provider;
}
