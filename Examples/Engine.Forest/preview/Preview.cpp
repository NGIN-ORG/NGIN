#include <NGIN/Editor/Preview.hpp>
#include "../src/Mesh.hpp"
#include "../src/Renderer.hpp"
#include <algorithm>
#include <cstdio>

namespace
{
    namespace G = NGIN::Graphics;
    using namespace Forest;
    using NGIN::Editor::PreviewFrame;

    struct Preview
    {
        Renderer renderer;
        G::Format format;
        NGIN::World::Snapshot snapshot;
        NGIN::Scene::Landscape landscape;
        std::array<LanternLight, 3> lights{};
        NGIN::Memory::Scoped<Grove> grove;

        Preview(G::Device& device, G::Format output) : renderer(device, 2048), format(output) {}

        void Draw(const PreviewFrame& source)
        {
            // Previous poses, clock, wind and camera edits never invalidate the static mesh.
            const auto same = [](const NGIN::World::Instance& a, const NGIN::World::Instance& b) {
                return a.id == b.id && a.mesh == b.mesh && a.current == b.current && a.tint == b.tint;
            };
            const bool terrain = !grove || !std::ranges::equal(landscape.strokes, source.landscape.strokes);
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
            const auto vector = [](auto a) { return Vec3{float(a[0]), float(a[1]), float(a[2])}; };
            Frame frame{vector(source.eye), vector(source.forward), float(source.seconds),
                        1.f, source.landscape.wind, float(source.tanHalfFov), true, {}, {}, {}};
            frame.lamps = lights;
            renderer.Preview(frame, {source.target, {source.width, source.height, format}, G::Access::ColorAttachment},
                             {source.left, source.top, source.viewWidth, source.viewHeight});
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
    static constexpr Provider provider{Provider::Version, Create, Draw, Destroy, Forest::Height};
    return &provider;
}
