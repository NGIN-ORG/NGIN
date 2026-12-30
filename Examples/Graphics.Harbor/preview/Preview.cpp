#include "../src/Camera.hpp"
#include "../src/Layout.hpp"
#include "../src/Streaming.hpp"
#include <NGIN/Editor/Preview.hpp>
#include <NGIN/Platform/Input.hpp>
#include <NGIN/Renderer/Harbor.hpp>

#include <chrono>
#include <cstdio>
#include <limits>
#include <memory>

namespace
{
    namespace G = NGIN::Graphics;
    using namespace Harbor;
    using namespace NGIN::Editor;

    auto Vector(const std::array<double, 3>& a) -> Vec3 { return {float(a[0]), float(a[1]), float(a[2])}; }

    // Match the boat roll and heave from Inputs.hlsli at the last displayed
    // instant. Only clicks pay the cost of animating vertices on the CPU.
    auto Position(const Vertex& v, float seconds) -> Vec3
    {
        if (v.boatPhase <= 0) return v.position;
        const auto phase = seconds * 1.256637f + v.boatPhase;
        const auto angle = .024f * std::sin(phase) + .009f * std::sin(2 * phase);
        const auto c = std::cos(angle), s = std::sin(angle);
        const auto p = v.position - v.boatPivot;
        return {v.boatPivot.x + c * p.x - s * p.y,
                v.boatPivot.y + s * p.x + c * p.y + .052f * std::sin(phase + .4f), v.position.z};
    }

    struct Tour
    {
        float seconds{}, yaw{}, pitch{}, zoom{};
        bool paused{}, shadows{true}, streaming{true};

        void Step(PreviewStep& call)
        {
            using NGIN::Platform::Key;
            const auto& input = call.input;
            if (call.begin) *this = {};
            if (input.Pressed(Key::Space)) paused = !paused;
            if (input.Pressed(Key::H)) shadows = !shadows;
            if (input.Pressed(Key::T)) streaming = !streaming;
            if (input.Pressed(Key::R))
            {
                seconds = yaw = pitch = zoom = 0;
                paused = false;
            }
            else if (!paused) seconds += call.elapsed;
            yaw += input.dragX * .005f;
            pitch = std::clamp(pitch - input.dragY * .005f, -.5f, 1.1f);
            zoom = std::clamp(zoom - input.wheel * 2.f, -23.f, 35.f);
            const auto shot = Flythrough(seconds, yaw, pitch, zoom);
            const auto forward = Unit(shot.target - shot.eye);
            call.eye = {shot.eye.x, shot.eye.y, shot.eye.z};
            call.forward = {forward.x, forward.y, forward.z};
            call.fov = .82030474f;
            call.status = paused ? "Paused   Space resume   Drag orbit   Wheel zoom   R reset" :
                                   "Porto Lume   Space pause   Drag orbit   Wheel zoom   R reset   H shadows   T streaming";
        }
    };

    struct Preview
    {
        G::Device& gpu;
        G::Format format;
        Streaming stream{gpu, DefaultCache(), 3072 * 1024};
        std::unique_ptr<Renderer> renderer;
        Tour tour;
        Placements layout;
        Scene scene;
        Ranges ranges;
        std::uint64_t serial{}, revision{};
        float seconds{};

        void Draw(const PreviewFrame& source)
        {
            const auto start = std::chrono::steady_clock::now();
            if (!source.document || !IsHarbor(*source.document)) throw std::runtime_error("Expected a Porto Lume scene");
            if (!renderer || (!source.editing && !source.playing))
            {
                auto next = ReadLayout(source.objects);
                if (!renderer || layout != next)
                {
                    if (renderer) renderer->Drain();
                    ranges.clear();
                    scene = BuildScene(next, &ranges);
                    // The renderer partitions its copy into indirect draws. Keep
                    // the original index order so pick ranges remain stable.
                    renderer = std::make_unique<Renderer>(gpu, scene, 2048);
                    layout = std::move(next);
                    ++revision;
                }
            }
            const auto eye = Vector(source.eye);
            if (!source.playing || tour.streaming) stream.Update(eye, false);
            seconds = source.playing ? tour.seconds : float(source.seconds);
            const Frame frame{{eye, eye + Vector(source.forward)}, seconds, !source.playing || tour.shadows,
                              stream.Textures(), float(source.tanHalfFov)};
            renderer->DrawView(frame, source.target, format, {source.left, source.top, source.viewWidth, source.viewHeight});
            ++serial;
            if (auto* stats = source.diagnostics)
            {
                const auto resident = stream.Stats();
                stats->provider = "Porto Lume";
                stats->frame = serial;
                stats->revision = revision;
                stats->triangles = scene.indices.size() / 3;
                stats->arenaBytes = resident.residentBytes;
                stats->uploadBytes = resident.uploadedBytes;
                stats->pending = unsigned(resident.pending);
                stats->evictions = unsigned(resident.evicted);
                stats->cpuMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
            }
        }

        void Pick(const PreviewRay& ray, PreviewHit& hit) const noexcept
        {
            const auto dot = [](Vec3 a, Vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; };
            const auto eye = Vector(ray.origin), direction = Vector(ray.direction);
            float nearest = std::numeric_limits<float>::max();
            std::size_t index = scene.indices.size();
            for (std::size_t i = 0; i < scene.indices.size(); i += 3)
            {
                const auto& a = scene.vertices[scene.indices[i]];
                if (a.surface == Surface::Gull) continue;
                const auto origin = Position(a, seconds);
                const auto x = Position(scene.vertices[scene.indices[i + 1]], seconds) - origin;
                const auto y = Position(scene.vertices[scene.indices[i + 2]], seconds) - origin;
                const auto p = Cross(direction, y);
                const auto det = dot(x, p);
                if (std::abs(det) < 1.e-9f) continue;
                const auto local = eye - origin;
                const auto u = dot(local, p) / det;
                if (u < 0 || u > 1) continue;
                const auto q = Cross(local, x);
                const auto v = dot(direction, q) / det;
                if (v < 0 || u + v > 1) continue;
                const auto t = dot(y, q) / det;
                if (t <= 0 || t >= nearest) continue;
                nearest = t;
                index = i;
            }
            hit = {};
            for (const auto& range : ranges)
                if (index >= range.firstIndex && index - range.firstIndex < range.indexCount)
                {
                    hit.object = range.object;
                    for (unsigned j = 0; j < 3; ++j) hit.position[j] = ray.origin[j] + nearest * ray.direction[j];
                    return;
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
        catch (...) { return "Unknown Porto Lume preview error"; }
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
        .pick = [](void* ctx, const PreviewRay& ray, PreviewHit& hit) noexcept
        {
            static_cast<Preview*>(ctx)->Pick(ray, hit);
            return true;
        },
        .play = [](void* ctx, PreviewStep& step) noexcept
        { return Guard([&] { static_cast<Preview*>(ctx)->tour.Step(step); }); },
        .supportsLocalLandscape = false,
        .stop = [](void* ctx) noexcept { static_cast<Preview*>(ctx)->tour = {}; }};
    return &provider;
}
