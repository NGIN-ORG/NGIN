#include "../src/Geometry.hpp"
#include "../src/Renderer.hpp"
#include "../src/Game.hpp"
#include "../src/Basin.hpp"
#include "../src/TileStream.hpp"
#include <NGIN/Editor/Preview.hpp>

#include <cmath>
#include <cstdio>
#include <stdexcept>
#include <utility>

namespace
{
    namespace G = NGIN::Graphics;
    using namespace NGIN::Editor;

    struct Preview
    {
        Meadow::Renderer renderer;
        G::Format format;
        std::unique_ptr<Meadow::Game> game;
        std::string status;
        std::array<std::uint64_t, 14> faces{};
        std::uint64_t bytes{};
        PreviewLighting lighting{};
        bool loaded{}, lift{}, jump{};

        Preview(G::Device& device, G::Format target) : renderer(device), format(target) {}

        void Draw(const PreviewFrame& source)
        {
            if (!loaded)
            {
                if (!source.module)
                    throw std::runtime_error("Missing trusted preview location");
                const auto kit = source.module->parent_path().parent_path() / "trees.bin";
                if (source.streamed)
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
            if (source.streamed && source.lighting != lighting)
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
                renderer.SetLighting(settings);
                lighting = source.lighting;
            }
            auto vector = [](auto v) { return std::array<float, 3>{float(v[0]), float(v[1]), float(v[2])}; };
            Meadow::Frame frame{vector(source.eye),
                                vector(source.forward),
                                float(source.tanHalfFov),
                                float(source.seconds),
                                unsigned(source.view),
                                source.snapshot,
                                source.pack};
            const auto& w = source.weather;
            frame.weather = {w.azimuth, w.elevation, w.intensity, w.cloud, w.fog, w.wetness,
                             w.exposure, w.wind * source.landscape.wind, w.quality};
            frame.weather.ravine = source.streamed;
            frame.secondView = source.secondView;
            frame.secondEye = vector(source.secondEye);
            renderer.Preview(frame, {source.target, {source.width, source.height, format}, G::Access::ColorAttachment},
                             {source.left, source.top, source.viewWidth, source.viewHeight});
            if (source.diagnostics)
            {
                PreviewDiagnostics stats{};
                if (source.streamed)
                {
                    const auto stream = renderer.Streaming();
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
        nullptr,
        Play,
        true,
        "Alder Basin",
        [](float x, float z, const NGIN::Scene::Landscape&) noexcept { return Meadow::BasinHeight(x, z); },
        {1536.f, 2560.f},
        true};
    return &provider;
}
