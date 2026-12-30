#include "../src/Player.hpp"
#include <NGIN/Editor/Preview.hpp>
#include <NGIN/Renderer/EffectStage/Canvas.hpp>
#include <chrono>
#include <cstdio>

namespace
{
    using namespace Lab;
    using namespace NGIN::Editor;

    // The host supplies the edit camera. In Play the shared lab orbit also
    // handles orthographic, tour and split-view controls.
    auto EditorView(const PreviewFrame &source) -> Particles::View
    {
        const auto &f = source.forward;
        const auto &eye = source.eye;
        const float yaw = float(std::atan2(-f[0], -f[2]));
        const auto c = std::cos(yaw), s = std::sin(yaw);
        Particles::View view{};
        view.eyeTime = {float(eye[0]), float(eye[1]), float(eye[2]), 0};
        view.forwardTan = {float(f[0]), float(f[1]), float(f[2]), float(source.tanHalfFov)};
        view.rightAspect = {c, 0, -s, 0};
        view.upOrtho = {s * float(f[1]), float(std::hypot(f[0], f[2])), c * float(f[1]), 0};
        return view;
    }

    struct Preview
    {
        G::Device &gpu;
        Format format;
        Path root;
        Placement previous;
        std::unique_ptr<Player> player;
        std::unique_ptr<Shower> shower;
        std::unique_ptr<Canvas> canvas;
        unsigned width{}, height{};
        bool split{}, running{};
        std::uint64_t tick{}, serial{}, revision{};
        std::string status;

        void Drain()
        {
            if (canvas && canvas->Last().device) Check(gpu.Wait(canvas->Last()));
        }

        void LoadScene(const NGIN::Scene::Document &doc, const NGIN::World::Snapshot &snapshot)
        {
            if (root.empty()) throw std::runtime_error("Missing trusted effect program directory");
            Options options;
            Configure(options, doc, snapshot);
            Drain();
            canvas.reset();
            player = std::make_unique<Player>(root, options);
            shower = std::make_unique<Shower>(gpu, root, options.experiment, options.placement);
            previous = std::move(options.placement);
            ++revision;
        }

        void Step(PreviewStep &call)
        {
            if (call.begin)
            {
                if (!call.document) throw std::runtime_error("Missing effect scene at Play");
                LoadScene(*call.document, call.snapshot);
                tick = call.snapshot.tick;
                running = true;
            }
            if (!running || call.snapshot.tick < tick ||
                call.snapshot.tick - tick > NGIN::World::World::MaxCatchUpSteps)
                throw std::runtime_error("Unexpected effect timeline discontinuity");
            if (call.input.focused) player->Input(call.input, call.elapsed);
            if (!player->pause) player->Advance(unsigned(call.snapshot.tick - tick));
            tick = call.snapshot.tick;
            const auto view = MakeCamera(player->shot, 1, 1, player->Frame().tick).view;
            std::copy_n(view.eyeTime.begin(), 3, call.eye.begin());
            std::copy_n(view.forwardTan.begin(), 3, call.forward.begin());
            call.fov = 2 * std::atan(view.forwardTan[3]);
            status = "Effects Lab  /  Tick " + std::to_string(player->Frame().tick) +
                     (player->pause ? "  /  Space resume" : "  /  RMB orbit  /  R restart  /  V split");
            call.status = status.c_str();
        }

        void Draw(const PreviewFrame &source)
        {
            const auto start = std::chrono::steady_clock::now();
            if (!source.document || !source.module) throw std::runtime_error("Missing effect scene or module");
            if (root.empty()) root = source.module->parent_path().parent_path() / "effects";
            if (!source.playing)
            {
                // Replaying the clip and rebuilding a 65k spark stream during a
                // drag is expensive. Apply the edit on commit and on undo.
                if (!previous || running ||
                    (!source.editing && !std::ranges::equal(previous->objects, source.snapshot.objects)))
                    LoadScene(*source.document, source.snapshot);
                running = false;
            }
            if (!player || !shower) throw std::runtime_error("Start Effects Lab after opening its scene");
            const auto &shot = player->shot;
            if (!canvas || width != source.viewWidth || height != source.viewHeight || split != shot.split)
            {
                Drain();
                width = source.viewWidth;
                height = source.viewHeight;
                split = shot.split;
                canvas = std::make_unique<Canvas>(gpu, width, height, format, split);
            }
            const auto view = EditorView(source);
            const auto extra = shot.off ? Particles::Stream{} : shower->Evaluate(player->Frame().tick);
            canvas->Render(player->program, player->Frame(), shot, source.target, A::ColorAttachment, false, {}, 0,
                           extra, shower->Cpu(), {source.left, source.top, width, height}, running ? nullptr : &view);
            if (auto *stats = source.diagnostics)
            {
                stats->provider = "Effect stage";
                stats->frame = ++serial;
                stats->revision = revision;
                stats->cpuMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
            }
        }
    };

    auto Guard(auto op) noexcept -> const char *
    {
        try
        {
            op();
            return nullptr;
        }
        catch (const std::exception &error)
        {
            thread_local char message[512];
            std::snprintf(message, sizeof(message), "%s", error.what());
            return message;
        }
        catch (...) { return "Unknown effect stage error"; }
    }
}

#if defined(_WIN32)
extern "C" __declspec(dllexport)
#else
extern "C" __attribute__((visibility("default")))
#endif
const NGIN::Editor::PreviewProvider *NGIN_GetPreviewProvider() noexcept
{
    using Provider = NGIN::Editor::PreviewProvider;
    static constexpr Provider provider{
        .version = Provider::Version,
        .create = [](G::Device &gpu, Format format, void *&out) noexcept
        {
            out = nullptr;
            return Guard([&] { out = new Preview{gpu, format}; });
        },
        .draw = [](void *ctx, const PreviewFrame &frame) noexcept
        { return Guard([&] { static_cast<Preview *>(ctx)->Draw(frame); }); },
        .destroy = [](void *ctx) noexcept
        {
            auto *preview = static_cast<Preview *>(ctx);
            if (preview) Guard([&] { preview->Drain(); });
            delete preview;
        },
        .groundHeight = [](float, float, const NGIN::Scene::Landscape &) noexcept { return 0.f; },
        .play = [](void *ctx, PreviewStep &step) noexcept
        { return Guard([&] { static_cast<Preview *>(ctx)->Step(step); }); },
        .supportsLocalLandscape = false,
        .stop = [](void *ctx) noexcept
        {
            auto &preview = *static_cast<Preview *>(ctx);
            preview.running = false;
            preview.previous.reset();
        }};
    return &provider;
}
