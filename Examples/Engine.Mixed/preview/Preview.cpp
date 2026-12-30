#include "../src/Island.hpp"
#include <NGIN/Editor/Preview.hpp>
#include <NGIN/Math/Geometry.hpp>
#include <chrono>
#include <cmath>
#include <cstdio>

namespace
{
    using namespace Island;
    using namespace NGIN::Editor;

    struct Preview
    {
        G::Device& gpu;
        G::Format format;
        std::unique_ptr<Frame> renderer;
        Settings settings;
        bool paused{};
        float time{};
        std::uint64_t serial{};

        void Step(PreviewStep& call)
        {
            if (call.begin)
            {
                settings = {};
                paused = false;
                time = 0;
            }
            Control(settings, paused, call.input);
            if (!paused) time += call.elapsed;
            const float angle = .46f + .14f * std::sin(.63f * time);
            call.eye = {8 * std::sin(angle), 5, 8 * std::cos(angle)};
            call.forward = {-call.eye[0], -4.45f, -call.eye[2]};
            for (float& component : call.forward) component /= std::hypot(8.f, 4.45f);
            call.fov = .79f;
            call.status = paused ? "Island   /   Space resume" :
                          settings.overdraw ? "Overdraw   /   N normals   /   M meshlets" :
                          settings.meshlets ? "Meshlets   /   L levels   /   D overdraw" :
                          settings.normals ? "Normals   /   N lit   /   M meshlets   /   O outline" :
                                             "Lit   /   N normals   /   S sprites";
        }

        void Draw(const PreviewFrame& source)
        {
            const auto start = std::chrono::steady_clock::now();
            if (!renderer)
            {
                if (!source.pack) throw std::runtime_error("No island pack");
                renderer = std::make_unique<Frame>(gpu, format, *source.pack, Meshes, Sprites, Capacity);
            }
            const G::Rect viewport{source.left, source.top, source.viewWidth, source.viewHeight};
            if (source.playing)
            {
                renderer->DrawView(source.target, viewport, settings, Compose(source.snapshot, time));
                settings.inspect = false;
            }
            else
            {
                using namespace NGIN::Math;
                const auto& p = source.eye;
                const auto& f = source.forward;
                constexpr auto hand = Handedness::Right;
                const Vector3F eye{float(p[0]), float(p[1]), float(p[2])};
                const Vector3F forward{float(f[0]), float(f[1]), float(f[2])};
                const float aspect = float(viewport.width) / viewport.height;
                const auto projection = Perspective(float(2 * std::atan(source.tanHalfFov)), aspect,
                                                    .01f, 1000.f, hand, ClipDepthRange::OneToZero);
                const auto camera = projection * LookAt(eye, eye + forward, Vector3F{0, 1, 0}, hand);
                renderer->DrawView(source.target, viewport, {.singleView = true},
                                   Compose(source.snapshot, 0, &camera, float(Width) / Height / aspect));
            }
            if (auto* stats = source.diagnostics)
            {
                stats->provider = "Mosslight Island";
                stats->frame = ++serial;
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
        catch (...) { return "Unknown island preview error"; }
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
        .destroy = [](void* ctx) noexcept { delete static_cast<Preview*>(ctx); },
        .groundHeight = [](float, float, const NGIN::Scene::Landscape&) noexcept { return 0.f; },
        .play = [](void* ctx, PreviewStep& step) noexcept
        { return Guard([&] { static_cast<Preview*>(ctx)->Step(step); }); },
        .supportsLocalLandscape = false,
        .indirectMask = PreviewBit(PreviewIndirect::Off)};
    return &provider;
}
